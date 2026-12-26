'use strict';
/* 浏览器里的游戏引擎：C 游戏编译成 WASM，在本 Worker 内直接运行。
 * 输入通过 SharedArrayBuffer 阻塞等待（不卡主界面），输出实时回传主线程。
 */
let ctl = null;
let inputQueue = [];
let lineDone = false;
let outBytes = [];
let decoder = new TextDecoder('utf-8');
let initialized = false;

function flushOutput() {
  if (!outBytes.length) return;
  const text = decoder.decode(new Uint8Array(outBytes), { stream: true });
  outBytes = [];
  self.postMessage({ type: 'output', text });
  if (text.includes('已保存到 xueyuan_diary.sav')) {
    try {
      const data = self.FS.readFile('/xueyuan_diary.sav');
      let bin = '';
      for (let i = 0; i < data.length; i++) bin += String.fromCharCode(data[i]);
      self.postMessage({ type: 'save', data: btoa(bin) });
    } catch (e) {
      /* 尚未生成存档文件 */
    }
  }
}

function inputCb() {
  /* Emscripten 的 read() 会连续取字节直到 null 才结束一次读取，
   * 因此一行末尾要返回一次 null，C 的 fgets 才能拿到完整的一行。 */
  if (lineDone) {
    lineDone = false;
    return null;
  }
  if (!inputQueue.length) {
    flushOutput();
    Atomics.wait(ctl, 0, 0);
    const sig = Atomics.load(ctl, 0);
    if (sig === 2) return null;
    const len = Math.min(Atomics.load(ctl, 1), ctl.length - 2);
    for (let i = 0; i < len; i++) inputQueue.push(ctl[2 + i]);
    Atomics.store(ctl, 0, 0);
    Atomics.store(ctl, 1, 0);
  }
  const byte = inputQueue.shift();
  if (byte === 10) lineDone = true;
  return byte;
}

function outputCb(code) {
  const byte = code & 0xff;
  outBytes.push(byte);
  if (byte === 10 || outBytes.length >= 256) flushOutput();
}

self.onmessage = (event) => {
  const msg = event.data;
  if (msg.type !== 'start' || initialized) return;
  initialized = true;
  ctl = new Int32Array(msg.sab);
  inputQueue = [];
  outBytes = [];
  decoder = new TextDecoder('utf-8');
  let saveBytes = null;
  if (msg.save) {
    try {
      saveBytes = Uint8Array.from(atob(msg.save), c => c.charCodeAt(0));
    } catch (e) {
      saveBytes = null;
    }
  }
  try {
    importScripts('game.js');
    const mod = {
      preRun: [() => {
        const efs = mod.FS;
        efs.init(inputCb, outputCb, outputCb);
        self.FS = efs;
        if (saveBytes) efs.writeFile('/xueyuan_diary.sav', saveBytes);
      }],
      onExit: () => {
        flushOutput();
        self.postMessage({ type: 'exit' });
      }
    };
    const instance = GameModule(mod);
    if (instance && typeof instance.catch === 'function') {
      instance.catch(err => self.postMessage({ type: 'error', message: String(err) }));
    }
  } catch (err) {
    self.postMessage({ type: 'error', message: String(err) });
  }
};
