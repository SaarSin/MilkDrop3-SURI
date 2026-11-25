// Headless Edge (no window on the desktop) -> one JPEG per preview frame.
// usage: node record.mjs <url> <label> <outDir> [maxFrames] [side]
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';

const [url, label, outDir, maxFramesArg, sideArg] = process.argv.slice(2);
const maxFrames = +(maxFramesArg || 1e9);
const side = sideArg === 'side';
const EDGE = 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe';
const port = 9300 + Math.floor(Math.random() * 500);
const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'rec-edge-'));
const edge = spawn(EDGE, ['--headless=new', `--remote-debugging-port=${port}`, `--user-data-dir=${profile}`,
  '--window-size=720,900', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--mute-audio',
  '--no-first-run', '--no-default-browser-check', 'about:blank'], { stdio: 'ignore' });

const sleep = ms => new Promise(r => setTimeout(r, ms));
async function json(p) {
  for (let i = 0; i < 100; i++) {
    try { const r = await fetch(`http://127.0.0.1:${port}${p}`); if (r.ok) return r.json(); } catch {}
    await sleep(200);
  }
  throw new Error('no DevTools on ' + port);
}
const pages = await json('/json/list');
const page = pages.find(p => p.type === 'page');
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((res, rej) => { ws.onopen = res; ws.onerror = rej; });
let id = 0; const pending = new Map();
ws.onmessage = ev => { const m = JSON.parse(ev.data); if (m.id && pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id); } };
const send = (method, params = {}) => new Promise(res => { const i = ++id; pending.set(i, res); ws.send(JSON.stringify({ id: i, method, params })); });
const evalJs = async expr => {
  const r = await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true });
  if (r.result.exceptionDetails) throw new Error(JSON.stringify(r.result.exceptionDetails).slice(0, 400));
  return r.result.result.value;
};

try {
  await send('Page.enable');
  await send('Page.navigate', { url });
  let ok = false;
  for (let i = 0; i < 300 && !ok; i++) { await sleep(200); ok = await evalJs('!!(window.__rec && window.__rec.ready())').catch(() => false); }
  if (!ok) throw new Error('page not ready');
  if (!(await evalJs(`__rec.select(${JSON.stringify(label)}, ${side})`))) throw new Error('no run ' + label + '; runs: ' + (await evalJs('__rec.labels().join(" | ")')));
  const n = Math.min(await evalJs('__rec.frames()'), maxFrames);
  const fps = await evalJs('__rec.fps()');
  fs.mkdirSync(outDir, { recursive: true });
  const captions = [];
  for (let f = 0; f < n; f++) {
    captions.push(await evalJs(`__rec.frame(${f})`));
    const shot = await send('Page.captureScreenshot', { format: 'jpeg', quality: 80 });
    fs.writeFileSync(path.join(outDir, `f${String(f).padStart(5, '0')}.jpg`), Buffer.from(shot.result.data, 'base64'));
  }
  fs.writeFileSync(path.join(outDir, 'captions.json'), JSON.stringify({ fps, captions }));
  console.log(`recorded ${n} frames at ${fps.toFixed(3)} fps -> ${outDir}`);
} finally {
  ws.close();
  edge.kill();
}
