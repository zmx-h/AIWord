# 《学院日记》浏览器版部署说明（Netlify 纯静态）

## 原理

游戏已经不需要服务器：C 源码 `xueyuan_diary_deepseek.c` 编译成 WebAssembly，直接在访问者的浏览器里跑。

```
public/
  index.html        页面界面
  game-worker.js    Web Worker：运行 WASM，接管 stdin / stdout
  game.js           emcc 编译产物（内含 wasm 二进制）
serve_local.py      本地预览服务器（带 COOP/COEP 响应头）
build_wasm.sh       一键重新编译 C 源码的脚本
netlify.toml        Netlify 配置（发布目录 + COOP/COEP 响应头）
```

- **输入**：主线程和 Worker 共享一小块 `SharedArrayBuffer`，玩家点选项时写入字节并通知 Worker；Worker 里的 C 代码 blocking 读 `stdin` 时不会冻结网页。
- **输出**：C 的 `printf` 实时回传主线程，界面沿用原来的剧情渲染、选项提取、角色状态与好感度解析。
- **存档**：按 `S` 后，C 把存档写进虚拟文件系统，Worker 读出并保存到本浏览器的 `localStorage`；按 `L` 或点「读取存档」即可恢复。
- **跨源隔离**：`SharedArrayBuffer` 要求页面带 `COOP: same-origin` 和 `COEP: require-corp` 两个响应头，`netlify.toml` 和 `serve_local.py` 都已配好。

## 本地运行

```bash
python serve_local.py
# 打开 http://127.0.0.1:8765
```

不要直接双击 `index.html`（`file://` 协议下无法启用 SharedArrayBuffer），必须通过上面的本地服务器或 Netlify 访问。

## 部署到 Netlify

- **最简单**：把 `public` 整个文件夹拖到 Netlify Drop，得到链接即可打开游玩。
- **Git 导入**：连接本仓库，Build command 留空，Publish directory 填 `public`。`netlify.toml` 已自动配置发布目录和必需的两个响应头。

部署后无需配置后端地址、无需填写口令、无需内网穿透；每个访问者都在自己的浏览器里独立运行一局游戏，互不干扰。

## 修改 C 游戏后重新编译

```bash
# 先安装并激活 Emscripten（首次需要，约 700MB）
git clone https://github.com/emscripten-core/emsdk.git
cd emsdk && ./emsdk install latest && ./emsdk activate latest
source ./emsdk_env.sh

# 回到项目目录重新编译
cd /path/to/AIWORD
./build_wasm.sh
```

编译产物 `public/game.js` 已提交在仓库中，只改前端界面时不需要重编译。

## 当前限制

- **AI 续写**：浏览器版目前编译的是离线内置剧情（WASM 里不带 libcurl）。若以后要接 DeepSeek，可加一个 Netlify Function 作为密钥代理，再让 C 代码在 WASM 下通过 JS 桥接调用，这样密钥不会暴露到网页里。
- **存档位置**：存档保存在每个访问者自己浏览器的 `localStorage`，换设备或清理浏览器数据会丢失；跨设备同步需要额外接入云存储。
- **旧后端文件**：`web_server.py`、`Dockerfile` 是之前的「前后端分离」版本，浏览器版不需要运行它们，保留仅作备选。
