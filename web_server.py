#!/usr/bin/env python3
"""《学院日记》网页桥接服务（本地 / 云端通用）。

前端是纯静态页面（public/index.html），可以单独部署到 Netlify 等静态托管；
本服务负责拉起游戏进程、转发输入输出，并允许跨域访问。

环境变量：
    XY_HOST          监听地址，默认 127.0.0.1；容器/云端填 0.0.0.0
    XY_PORT          监听端口，默认 8765
    XY_GAME_BIN      游戏可执行文件路径，默认自动查找 xueyuan_diary.exe / xueyuan_diary
    XY_CORS_ORIGIN   允许的前端来源，默认 *；可填 https://your-site.netlify.app（逗号分隔多个）
    XY_ACCESS_TOKEN  可选访问口令；设置后 /api/* 请求需带 X-Game-Token 头
    XY_POLL_TIMEOUT  /api/state 长轮询最长等待秒数，默认 12
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse, parse_qs
import atexit
import codecs
import hmac
import json
import os
import re
import signal
import subprocess
import threading
import time

ROOT = Path(__file__).resolve().parent
PUBLIC = ROOT / 'public'
HTML = PUBLIC / 'index.html'
CONFIG_JS = PUBLIC / 'config.js'

HOST = os.environ.get('XY_HOST', '0.0.0.0' if os.environ.get('PORT') else '127.0.0.1')
PORT = int(os.environ.get('XY_PORT') or os.environ.get('PORT') or '8765')
CORS_ORIGIN = os.environ.get('XY_CORS_ORIGIN', '*').strip() or '*'
ACCESS_TOKEN = os.environ.get('XY_ACCESS_TOKEN', '').strip()
POLL_TIMEOUT = float(os.environ.get('XY_POLL_TIMEOUT', '12'))
MAX_OUTPUT = 300_000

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

PAUSE_TOKEN = '@@WEB_PAUSE@@'
STATUS_RE = re.compile(r'@@STATUS@@(\{[^\r\n]*\})')
PROMPT_RE = re.compile(r'(?m)^>\s*$')


def _game_bin():
    env_path = os.environ.get('XY_GAME_BIN', '').strip()
    if env_path:
        return Path(env_path).expanduser().resolve()
    names = ('xueyuan_diary.exe', 'xueyuan_diary') if os.name == 'nt' else ('xueyuan_diary', 'xueyuan_diary.exe')
    for name in names:
        candidate = ROOT / name
        if candidate.exists():
            return candidate
    return ROOT / names[0]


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
    exe = _game_bin()
    if not exe.exists():
        raise FileNotFoundError(f'缺少游戏可执行文件 {exe.name}。请先编译（见 README），或设置 XY_GAME_BIN 指向它。')
    with condition:
        if proc is not None and proc.poll() is None:
            raise RuntimeError('当前已有游戏正在运行。请先结束当前会话。')
        try:
            child = subprocess.Popen(
                [str(exe)], cwd=str(exe.parent), stdin=subprocess.PIPE,
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                bufsize=0, env=os.environ.copy()
            )
        except OSError as exc:
            raise RuntimeError(f'无法启动游戏进程：{exc}') from exc
        output = ''
        base_offset = 0
        absolute_offset = 0
        waiting = 'starting'
        control_floor = 0
        status = {}
        last_error = ''
        proc = child
        threading.Thread(target=_reader, args=(child,), daemon=True).start()
        threading.Thread(target=_boot_sequence, args=(load,), daemon=True).start()
    return True


def _stop_game():
    global proc
    with condition:
        current = proc
        if current is not None and current.poll() is None:
            try:
                current.terminate()
            except OSError:
                pass
        condition.notify_all()


def _handle_term(_signum, _frame):
    raise KeyboardInterrupt


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *_args):
        pass

    # ---------- 响应工具 ----------
    def _cors_headers(self):
        origin = self.headers.get('Origin', '')
        if CORS_ORIGIN == '*':
            allow = '*'
        else:
            allowed = [item.strip() for item in CORS_ORIGIN.split(',') if item.strip()]
            allow = origin if origin in allowed else (allowed[0] if allowed else '')
        headers = [('Access-Control-Allow-Methods', 'GET, POST, OPTIONS'),
                   ('Access-Control-Allow-Headers', 'Content-Type, X-Game-Token'),
                   ('Access-Control-Max-Age', '86400')]
        if allow:
            headers.append(('Access-Control-Allow-Origin', allow))
            if allow != '*':
                headers.append(('Vary', 'Origin'))
        return headers

    def _json(self, payload, code=200):
        raw = json.dumps(payload, ensure_ascii=False).encode('utf-8')
        try:
            self.send_response(code)
            self.send_header('Content-Type', 'application/json; charset=utf-8')
            self.send_header('Content-Length', str(len(raw)))
            self.send_header('Cache-Control', 'no-store')
            for key, value in self._cors_headers():
                self.send_header(key, value)
            self.end_headers()
            self.wfile.write(raw)
        except OSError:
            pass

    def _empty(self, code=204):
        try:
            self.send_response(code)
            self.send_header('Content-Length', '0')
            for key, value in self._cors_headers():
                self.send_header(key, value)
            self.end_headers()
        except OSError:
            pass

    def _send_file(self, path, content_type):
        if not path.exists():
            self._json({'error': f'缺少前端文件 public/{path.name}，请确认部署完整。'}, 404)
            return
        raw = path.read_bytes()
        try:
            self.send_response(200)
            self.send_header('Content-Type', content_type)
            self.send_header('Content-Length', str(len(raw)))
            self.send_header('Cache-Control', 'no-store')
            for key, value in self._cors_headers():
                self.send_header(key, value)
            self.end_headers()
            self.wfile.write(raw)
        except OSError:
            pass

    def _authorized(self):
        if not ACCESS_TOKEN:
            return True
        provided = self.headers.get('X-Game-Token', '')
        return hmac.compare_digest(provided.encode('utf-8'), ACCESS_TOKEN.encode('utf-8'))

    def _require_auth(self):
        if self._authorized():
            return True
        self._json({'error': '访问口令无效（X-Game-Token）。请检查 config.js 的 XY_TOKEN 与后端 XY_ACCESS_TOKEN 是否一致。'}, 401)
        return False

    # ---------- 路由 ----------
    def do_OPTIONS(self):
        self._empty(204)

    def do_GET(self):
        parsed = urlparse(self.path)
        path = parsed.path

        if path in ('/', '/index.html'):
            self._send_file(HTML, 'text/html; charset=utf-8')
            return
        if path == '/config.js':
            self._send_file(CONFIG_JS, 'application/javascript; charset=utf-8')
            return
        if path == '/favicon.ico':
            self._empty(204)
            return
        if path == '/api/health':
            self._json({
                'ok': True,
                'running': bool(proc is not None and proc.poll() is None),
                'waiting': (waiting if proc and proc.poll() is None else ('idle' if proc is None else 'ended')),
                'ai_enabled': bool(os.environ.get('DEEPSEEK_API_KEY')),
                'token_required': bool(ACCESS_TOKEN),
            })
            return
        if path == '/api/state':
            if not self._require_auth():
                return
            qs = parse_qs(parsed.query)
            try:
                since = max(0, int(qs.get('since', ['0'])[0]))
            except (TypeError, ValueError):
                since = 0
            with condition:
                if since >= absolute_offset and proc is not None and proc.poll() is None:
                    condition.wait_for(
                        lambda: absolute_offset > since or proc is None or proc.poll() is not None,
                        timeout=POLL_TIMEOUT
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
        if not self._require_auth():
            return
        path = urlparse(self.path).path
        try:
            length = int(self.headers.get('Content-Length', '0') or '0')
            if length > 1_000_000:
                raise ValueError('请求体过大。')
            try:
                body = json.loads(self.rfile.read(length) or b'{}')
            except ValueError as exc:
                raise ValueError('请求体不是合法的 JSON。') from exc
            if not isinstance(body, dict):
                raise ValueError('请求体格式不正确。')
            if path == '/api/start':
                start_game(False)
                self._json({'ok': True})
                return
            if path == '/api/load':
                start_game(True)
                self._json({'ok': True})
                return
            if path == '/api/input':
                value = str(body.get('value', ''))
                allowed = {'continue'} if value == '' else ({'choice', 'continue'} if value.upper() in {'S', 'L', 'B'} else {'choice'})
                _write_input(value, allowed)
                self._json({'ok': True})
                return
            if path == '/api/stop':
                _stop_game()
                self._json({'ok': True})
                return
            self._json({'error': 'not found'}, 404)
        except Exception as exc:
            self._json({'error': str(exc)}, 400)


def main():
    print('《学院日记》网页服务已启动。')
    print(f'本地访问：http://127.0.0.1:{PORT}' if HOST in ('127.0.0.1', 'localhost') else f'监听地址：http://{HOST}:{PORT}')
    print(f'前端目录：{PUBLIC}')
    print('提示：前端部署到 Netlify 后，在 public/config.js 填写本服务的公网地址（或页面加 ?api= 参数）。')
    print('保持此窗口开启；按 Ctrl+C 可关闭网页服务。')
    server = ThreadingHTTPServer((HOST, PORT), Handler)
    server.daemon_threads = True
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        _stop_game()
        server.server_close()
        print('\n网页服务已关闭。')


if __name__ == '__main__':
    signal.signal(signal.SIGTERM, _handle_term)
    atexit.register(_stop_game)
    main()
