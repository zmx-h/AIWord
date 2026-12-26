#!/usr/bin/env python3
"""本地预览服务器：提供与 Netlify 相同的 COOP/COEP 响应头，用于测试浏览器 WASM 版。"""
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import functools
import os
import sys

PORT = int(os.environ.get('PORT', '8765'))
ROOT = Path(__file__).resolve().parent / 'public'


class Handler(SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
        self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        self.send_header('Cache-Control', 'no-store')
        super().end_headers()


if __name__ == '__main__':
    handler = functools.partial(Handler, directory=str(ROOT))
    server = ThreadingHTTPServer(('127.0.0.1', PORT), handler)
    print(f'《学院日记》浏览器版已启动：http://127.0.0.1:{PORT}')
    print('按 Ctrl+C 关闭。')
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
