#!/usr/bin/env bash
# 把 C 游戏编译成浏览器可直接运行的单文件 WASM 胶水脚本（public/game.js）。
# 用法：先激活 emsdk（source /e/rabbish/emsdk/emsdk_env.sh），再执行 ./build_wasm.sh
set -e
cd "$(dirname "$0")"
emcc -O2 -std=c11 \
  -sENVIRONMENT=worker \
  -sSINGLE_FILE=1 \
  -sMODULARIZE=1 \
  -sEXPORT_NAME=GameModule \
  -sEXPORTED_RUNTIME_METHODS=FS \
  -sFORCE_FILESYSTEM=1 \
  -sALLOW_MEMORY_GROWTH=1 \
  -sEXIT_RUNTIME=1 \
  xueyuan_diary_deepseek.c -o public/game.js
echo "已生成 public/game.js"
