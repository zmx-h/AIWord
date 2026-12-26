# 后端服务镜像：在 Linux 里编译 C 游戏，再和 Python 桥接服务一起运行。
# 构建：docker build -t xueyuan-backend .
# 运行：docker run -p 8765:8765 -e XY_CORS_ORIGIN=https://your-site.netlify.app -e DEEPSEEK_API_KEY=sk-xxx xueyuan-backend
FROM debian:bookworm-slim

RUN apt-get update \
 && apt-get install -y --no-install-recommends gcc libc6-dev libcurl4-openssl-dev python3 ca-certificates \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY xueyuan_diary_deepseek.c web_server.py ./
COPY public ./public
RUN gcc -O2 -std=c11 -DENABLE_AI xueyuan_diary_deepseek.c -o xueyuan_diary -lcurl

ENV XY_HOST=0.0.0.0 \
    XY_CORS_ORIGIN=* \
    XY_POLL_TIMEOUT=12

EXPOSE 8765
CMD ["python3", "web_server.py"]
