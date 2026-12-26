#!/usr/bin/env python3
"""《学院日记》本地网页桥接服务。单游戏会话、事件驱动等待、结构化状态。"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse, parse_qs
import codecs
import json
import os
import re
import subprocess
import threading
import time

ROOT = Path(__file__).resolve().parent
EXE = ROOT / 'xueyuan_diary.exe'
HTML = ROOT / 'index.html'

proc = None
lock = threading.RLock()
condition = threading.Condition(lock)
input_lock = threading.Lock()
output = ''
base_offset = 0
absolute_offset = 0
waiting = 'stopped'
control_floor = 0
status = {}
last_error = ''
MAX_OUTPUT = 300_000

PAUSE_TOKEN = '@@WEB_PAUSE@@'
STATUS_RE = re.compile(r'@@STATUS@@(\{[^\r\n]*\})')
PROMPT_RE = re.compile(r'(?m)^>\s*$')


def _update_protocol_state():
    """只根据最后出现的控制标记更新等待状态，绝不被旧标记覆盖。"""
    global waiting, status
    scan_start = max(control_floor, base_offset)
    tail = output[scan_start - base_offset:]
    marker_at = tail.rfind(PAUSE_TOKEN)
    prompt_matches = list(PROMPT_RE.finditer(tail))
    prompt_at = prompt_matches[-1].start() if prompt_matches else -1
    if marker_at > prompt_at:
        waiting = 'continue'
    elif prompt_at >= 0:
        waiting = 'choice'
    # 新输出尚未到达明确停顿点时，保持 processing，不猜测。
    for match in STATUS_RE.finditer(tail):
        try:
            status = json.loads(match.group(1))
        except (ValueError, TypeError):
            continue


def _append(text):
    global output, base_offset, absolute_offset
    if not text:
        return
    with condition:
        output += text
        absolute_offset += len(text)
        _update_protocol_state()
        if len(output) > MAX_OUTPUT:
            cut = len(output) - 220_000
            output = output[cut:]
            base_offset += cut
        condition.notify_all()


def _reader(p):
    decoder = codecs.getincrementaldecoder('utf-8')(errors='replace')
    try:
        while True:
            chunk = os.read(p.stdout.fileno(), 4096)
            if not chunk:
                break
            _append(decoder.decode(chunk, final=False))
        _append(decoder.decode(b'', final=True))
    except Exception as exc:
        _append(f'\n[游戏输出读取异常：{exc}]\n')
    finally:
        with condition:
            condition.notify_all()


def _wait_for(target, timeout=15):
    deadline = time.monotonic() + timeout
    with condition:
        while time.monotonic() < deadline:
            if proc is None or proc.poll() is not None:
                return False
            if waiting == target:
                return True
            condition.wait(timeout=min(0.25, deadline - time.monotonic()))
    return False


def _write_input(value, allowed=None):
    global waiting, control_floor
    if proc is None or proc.poll() is not None:
        raise RuntimeError('游戏尚未运行，请先开始新游戏。')
    with input_lock:
        with condition:
            current = waiting
            if allowed and current not in allowed:
                raise RuntimeError('游戏正在处理上一条指令，请稍候。')
            waiting = 'processing'
            control_floor = absolute_offset
        try:
            proc.stdin.write((str(value) + '\n').encode('utf-8'))
            proc.stdin.flush()
        except (BrokenPipeError, OSError) as exc:
            raise RuntimeError('游戏进程已结束，请重新开始。') from exc


def _boot_sequence(load):
    """等待真实菜单和剧情停顿，再逐步发送启动输入，避免向管道抢先塞入回车。"""
    global last_error
    try:
        if not _wait_for('choice', 15):
            raise RuntimeError('游戏启动菜单未能及时出现。请检查编译文件。')
        _write_input('2' if load else '1', {'choice'})
        if not _wait_for('continue', 15):
            raise RuntimeError('游戏没有进入开场剧情。')
        _write_input('', {'continue'})
    except Exception as exc:
        with condition:
            last_error = str(exc)
            condition.notify_all()


def start_game(load=False):
    global proc, output, base_offset, absolute_offset, waiting, control_floor, status, last_error
    if not EXE.exists():
        raise FileNotFoundError('缺少 xueyuan_diary.exe。请先按说明重新编译。')
    with condition:
        if proc is not None and proc.poll() is None:
            raise RuntimeError('当前已有游戏正在运行。请先结束当前会话。')
        output = ''
        base_offset = 0
        absolute_offset = 0
        waiting = 'starting'
        control_floor = 0
        status = {}
        last_error = ''
        env = os.environ.copy()
        proc = subprocess.Popen(
            [str(EXE)], cwd=str(ROOT), stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            bufsize=0, env=env
        )
        threading.Thread(target=_reader, args=(proc,), daemon=True).start()
        threading.Thread(target=_boot_sequence, args=(load,), daemon=True).start()
    return True


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def _json(self, payload, code=200):
        raw = json.dumps(payload, ensure_ascii=False).encode('utf-8')
        self.send_response(code)
        self.send_header('Content-Type', 'application/json; charset=utf-8')
        self.send_header('Content-Length', str(len(raw)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(raw)

    def do_GET(self):
        if self.path == '/' or self.path.startswith('/index.html'):
            raw = HTML.read_bytes()
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(raw)))
            self.send_header('Cache-Control', 'no-store')
            self.end_headers()
            self.wfile.write(raw)
            return
        if self.path.startswith('/api/state'):
            qs = parse_qs(urlparse(self.path).query)
            try:
                since = max(0, int(qs.get('since', ['0'])[0]))
            except (TypeError, ValueError):
                since = 0
            with condition:
                if since >= absolute_offset and proc is not None and proc.poll() is None:
                    condition.wait_for(
                        lambda: absolute_offset > since or proc is None or proc.poll() is not None,
                        timeout=18
                    )
                if since < base_offset:
                    text = output
                    snapshot = True
                else:
                    start = min(len(output), since - base_offset)
                    text = output[start:]
                    snapshot = False
                current = proc
                state = waiting if current and current.poll() is None else ('idle' if current is None else 'ended')
                payload = {
                    'text': text, 'cursor': absolute_offset, 'snapshot': snapshot,
                    'running': bool(current and current.poll() is None),
                    'waiting': state, 'status': status,
                    'ai_enabled': bool(os.environ.get('DEEPSEEK_API_KEY')),
                    'error': last_error
                }
            self._json(payload)
            return
        self._json({'error': 'not found'}, 404)

    def do_POST(self):
        try:
            length = int(self.headers.get('Content-Length', '0'))
            body = json.loads(self.rfile.read(length) or b'{}')
            if self.path == '/api/start':
                start_game(False)
                self._json({'ok': True})
                return
            if self.path == '/api/load':
                start_game(True)
                self._json({'ok': True})
                return
            if self.path == '/api/input':
                value = str(body.get('value', ''))
                allowed = {'continue'} if value == '' else ({'choice', 'continue'} if value.upper() in {'S', 'L', 'B'} else {'choice'})
                _write_input(value, allowed)
                self._json({'ok': True})
                return
            if self.path == '/api/stop':
                if proc and proc.poll() is None:
                    proc.terminate()
                self._json({'ok': True})
                return
            self._json({'error': 'not found'}, 404)
        except Exception as exc:
            self._json({'error': str(exc)}, 400)


if __name__ == '__main__':
    print('《学院日记》网页服务已启动。')
    print('请在浏览器打开：http://127.0.0.1:8765')
    print('保持此终端窗口开启；按 Ctrl+C 可关闭网页服务。')
    ThreadingHTTPServer(('127.0.0.1', 8765), Handler).serve_forever()
