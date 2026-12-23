/*
 * PianoPad Studio - 上位机软件 (纯静态 HTML + JS，无需安装任何依赖)
 * 功能：
 *   - 通过 Web Serial 连接核心板（USB CDC 虚拟串口）
 *   - 音符下落演示 / 琴键按下提示 / 物理琴键高亮
 *   - 音量滑块：控制上位机音量并通过 USB 同步核心板 8 颗 LED 音量条
 *   - 内置曲库 + 导入 MIDI + 自定义歌曲编辑器（localStorage 保存）
 */
'use strict';

/* ==========================================================================
 * 0. 基础工具
 * ========================================================================== */
const $ = (id) => document.getElementById(id);
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));

let toastTimer = null;
function toast(msg, ms = 1900) {
  const el = $('toast');
  el.textContent = msg;
  el.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove('show'), ms);
}

/* ==========================================================================
 * 1. 常量 / 全局状态
 * ========================================================================== */
const LOOKAHEAD = 3.4;          // 音符提前可见时间（秒）
const HINT_WINDOW = 0.55;       // 琴键提示提前量（秒）
const DEVICE_OCT_SHIFT_DEFAULT = 0;

const state = {
  connected: false,
  device: { mode: 'SPK', oct: 0, base: 60, vol: 6, recState: 'IDLE', recCount: 0, fw: '--' },
  volume: 75,                    // 0..100 上位机音量滑块
  hostSound: true,
  deviceSound: true,
  currentSong: null,
  builtinSongs: [],
  customSongs: [],               // 自定义（localStorage）
  importedSongs: [],             // 本次会话导入的 MIDI
  deviceKeys: new Map(),         // midi -> 按下时间（物理琴键）
  devicePlayNotes: new Map(),    // midi -> 时间（核心板回放录音时发出的音）
  mouseKeys: new Set(),          // 上位机屏幕琴键被按下
  ripples: [],                   // {midi, t0, color}
};

/* 本地上传曲库存储 */
const LS_KEY = 'pianopad.customSongs.v1';
function loadCustomSongs() {
  try {
    const raw = localStorage.getItem(LS_KEY);
    if (raw) {
      const arr = JSON.parse(raw);
      if (Array.isArray(arr)) return arr;
    }
  } catch (e) { /* ignore */ }
  return [];
}
function saveCustomSongs() {
  try { localStorage.setItem(LS_KEY, JSON.stringify(state.customSongs)); } catch (e) { /* ignore */ }
}

/* ==========================================================================
 * 4. 音频引擎（Web Audio，为主机播放/伴奏合成音色）
 * ========================================================================== */
let audioCtx = null, hostMaster = null, hostWave = null;
const HARM_AMPS = [1, 0.34, 0.102, 0.085, 0.07, 0.065, 0.028, 0.085, 0.011, 0.03, 0.01, 0.014, 0.012, 0.013, 0.004];
const manualVoices = new Map();   // midi -> {osc, gain, released}
let hostVoices = [];
let deviceActive = new Set();      // midis currently sounding on the board (driven by host)
const deviceKeys = new Map();      // midi -> host voice, mirrors physical keys played on the board
const devicePlayVoices = new Map(); // midi -> host voice, mirrors recorder playback on the board

function ensureAudio() {
  if (!audioCtx) {
    const AC = window.AudioContext || window.webkitAudioContext;
    if (!AC) return false;
    audioCtx = new AC();
    hostMaster = audioCtx.createGain();
    hostMaster.connect(audioCtx.destination);
    const real = new Float32Array(HARM_AMPS.length + 1);
    const imag = new Float32Array(HARM_AMPS.length + 1);
    for (let i = 0; i < HARM_AMPS.length; i++) imag[i + 1] = HARM_AMPS[i];
    hostWave = audioCtx.createPeriodicWave(real, imag, { disableNormalization: false });
    applyMasterGain();
  }
  if (audioCtx.state === 'suspended') audioCtx.resume().catch(() => {});
  return true;
}
function volToGain(v) { return Math.pow(clamp(v, 0, 100) / 100, 1.55) * 0.62; }
function applyMasterGain() {
  if (hostMaster) hostMaster.gain.setTargetAtTime(volToGain(state.volume), audioCtx.currentTime, 0.02);
}

function makeVoice(midi) {
  const t = audioCtx.currentTime + 0.003;
  const osc = audioCtx.createOscillator();
  osc.setPeriodicWave(hostWave);
  osc.frequency.value = midiToFreq(midi);
  const g = audioCtx.createGain();
  g.gain.setValueAtTime(0.0001, t);
  g.gain.linearRampToValueAtTime(0.85, t + 0.007);
  g.gain.setTargetAtTime(0.34, t + 0.04, 0.42);
  osc.connect(g);
  g.connect(hostMaster);
  osc.start(t);
  return { osc, gain: g, released: false };
}
function releaseVoice(v) {
  if (!v || v.released) return;
  v.released = true;
  const t = audioCtx.currentTime;
  try {
    if (v.gain.gain.cancelAndHoldAtTime) v.gain.gain.cancelAndHoldAtTime(t);
    else v.gain.gain.cancelScheduledValues(t);
    v.gain.gain.setTargetAtTime(0.0001, t, 0.035);
    v.osc.stop(t + 0.3);
  } catch (e) { /* ignore */ }
}

function spawnHostVoice(note) {
  if (!ensureAudio()) return;
  const v = makeVoice(note.midi);
  note.voice = v;
  hostVoices.push(v);
}
function releaseHostVoice(note) {
  if (note.voice) {
    releaseVoice(note.voice);
    hostVoices = hostVoices.filter(x => x !== note.voice);
    note.voice = null;
  }
}
function stopAllHostVoices() {
  for (const v of hostVoices) releaseVoice(v);
  hostVoices = [];
  deviceKeys.clear();
  devicePlayVoices.clear();
}
/* 把板子上发出的音（实体琴键 / 板载回放录音）镜像到电脑声卡 */
function deviceMirrorOn(map, midi) {
  if (!state.hostSound || !ensureAudio()) return;
  const old = map.get(midi);
  if (old) { releaseVoice(old); hostVoices = hostVoices.filter(x => x !== old); }
  const v = makeVoice(midi);
  map.set(midi, v);
  hostVoices.push(v);
}
function deviceMirrorOff(map, midi) {
  const v = map.get(midi);
  if (v) {
    releaseVoice(v);
    hostVoices = hostVoices.filter(x => x !== v);
    map.delete(midi);
  }
}

/* 屏幕琴键点奏 */
function manualDown(midi) {
  if (state.mouseKeys.has(midi)) return;
  state.mouseKeys.add(midi);
  addRipple(midi, 'violet');
  if (state.hostSound && ensureAudio()) {
    const old = manualVoices.get(midi);
    if (old) releaseVoice(old);
    manualVoices.set(midi, makeVoice(midi));
  }
  if (state.connected && state.deviceSound) {
    deviceActive.add(midi);
    sendRaw('ON ' + midi);
  }
}
function manualUp(midi) {
  if (!state.mouseKeys.has(midi)) return;
  state.mouseKeys.delete(midi);
  const v = manualVoices.get(midi);
  if (v) { releaseVoice(v); manualVoices.delete(midi); }
  if (state.connected && state.deviceSound) {
    deviceActive.delete(midi);
    sendRaw('OFF ' + midi);
  }
}
function manualAllUp() {
  for (const m of Array.from(state.mouseKeys)) manualUp(m);
}

/* ==========================================================================
 * 5. Web Serial 连接与协议
 * ========================================================================== */
let serialPort = null, serialWriter = null, serialReader = null;
let txChain = Promise.resolve();
const textEncoder = new TextEncoder();

function sendRaw(line) {
  if (!serialWriter) return false;
  const data = textEncoder.encode(line + '\n');
  txChain = txChain.then(() => serialWriter.write(data)).catch(() => {});
  return true;
}

async function connectDevice() {
  if (serialPort) { await disconnectDevice(); return; }
  if (!('serial' in navigator)) {
    toast('当前浏览器不支持 Web Serial，请使用 Chrome 或 Edge 打开本页面', 3200);
    return;
  }
  try {
    const port = await navigator.serial.requestPort();
    await port.open({ baudRate: 115200, bufferSize: 8192 });
    serialPort = port;
    serialWriter = port.writable.getWriter();
    state.connected = true;
    updateConnectionUI();
    sendRaw('HELLO');
    applyVolumeToDevice();
    toast('已连接核心板，等待设备握手…');
    serialReadLoop(port);
  } catch (e) {
    console.warn('serial open failed', e);
    serialPort = null; serialWriter = null; serialReader = null;
    state.connected = false;
    updateConnectionUI();
  }
}

async function serialReadLoop(port) {
  const decoder = new TextDecoder();
  let buf = '';
  try {
    const reader = port.readable.getReader();
    serialReader = reader;
    while (true) {
      const { value, done } = await reader.read();
      if (done) break;
      buf += decoder.decode(value, { stream: true });
      let idx;
      while ((idx = buf.indexOf('\n')) >= 0) {
        const line = buf.slice(0, idx).replace(/\r$/, '').trim();
        buf = buf.slice(idx + 1);
        if (line) handleDeviceLine(line);
      }
      if (buf.length > 4096) buf = '';
    }
  } catch (e) {
    /* port closed / device unplugged */
  } finally {
    if (serialPort === port) cleanupSerial();
  }
}

async function disconnectDevice() {
  const port = serialPort;
  cleanupSerial();
  toast('已断开连接');
  void port;
}

function cleanupSerial() {
  const port = serialPort, reader = serialReader, writer = serialWriter;
  serialPort = null; serialReader = null; serialWriter = null;
  state.connected = false;
  txChain = Promise.resolve();
  updateConnectionUI();
  (async () => {
    try { if (reader) { await reader.cancel(); reader.releaseLock(); } } catch (e) {}
    try { if (writer) { await writer.close(); writer.releaseLock(); } } catch (e) {}
    try { if (port) await port.close(); } catch (e) {}
  })();
  /* 清理按键/回放状态 */
  state.deviceKeys.clear();
  state.devicePlayNotes.clear();
  stopAllHostVoices();
}

function updateConnectionUI() {
  const btn = $('btnConnect');
  btn.textContent = state.connected ? '断开连接' : '连接核心板';
  btn.classList.toggle('primary', !state.connected);
  $('connHint').textContent = state.connected ? '核心板已连接 (USB CDC)' : '未连接';
  if (!state.connected) {
    state.device.mode = 'SPK'; state.device.oct = DEVICE_OCT_SHIFT_DEFAULT;
    state.device.base = 60; state.device.recState = 'IDLE'; state.device.recCount = 0;
  }
  updateChips();
}

/* ---------------- 协议解析（设备 -> 上位机） ---------------- */
function handleDeviceLine(line) {
  const p = line.split(/\s+/);
  const cmd = p[0];
  switch (cmd) {
    case 'HELLO': {
      for (const tok of p.slice(1)) {
        const kv = tok.split('=');
        if (kv.length !== 2) { if (tok[0] === 'v' || /^\d/.test(tok)) state.device.fw = tok; continue; }
        const k = kv[0], v = kv[1];
        if (k === 'MODE') state.device.mode = v;
        else if (k === 'OCT') state.device.oct = parseInt(v, 10) || 0;
        else if (k === 'VOL') state.device.vol = parseInt(v, 10) || 0;
        else if (k === 'STATE') state.device.recState = v;
        else if (k === 'N') state.device.recCount = parseInt(v, 10) || 0;
      }
      updateChips();
      applyVolumeToDevice();     /* 以主机音量为准同步给核心板 */
      break;
    }
    case 'K': {
      const on = p[2] === '1';
      const midi = parseInt(p[3], 10);
      if (!isFinite(midi)) break;
      if (on) {
        state.deviceKeys.set(midi, performance.now());
        addRipple(midi, 'amber');
        deviceMirrorOn(deviceKeys, midi);
        $('lastKey').textContent = `物理琴键  ${midiToName(midi)}  (MIDI ${midi}) 按下`;
      } else {
        state.deviceKeys.delete(midi);
        deviceMirrorOff(deviceKeys, midi);
      }
      break;
    }
    case 'OCT': {
      state.device.oct = parseInt(p[1], 10) || 0;
      state.device.base = parseInt(p[2], 10) || (60 + state.device.oct * 12);
      updateChips();
      break;
    }
    case 'MODE': {
      state.device.mode = p[1] || 'SPK';
      updateChips();
      break;
    }
    case 'ST': {
      state.device.recState = p[1] || 'IDLE';
      updateChips();
      break;
    }
    case 'VOL': {
      const lv = clamp(parseInt(p[1], 10) || 0, 0, 8);
      setVolume(Math.round(lv * 100 / 8));
      break;
    }
    case 'P': {
      const midi = parseInt(p[1], 10);
      const on = p[2] === '1';
      if (!isFinite(midi)) break;
      if (on) {
        state.devicePlayNotes.set(midi, performance.now());
        addRipple(midi, 'violet');
        deviceMirrorOn(devicePlayVoices, midi);
      } else {
        state.devicePlayNotes.delete(midi);
        deviceMirrorOff(devicePlayVoices, midi);
      }
      break;
    }
    case 'MSG': {
      const rest = p.slice(1);
      const code = rest[0];
      if (code === 'SAVED') {
        state.device.recCount = parseInt(rest[1], 10) || 0;
        updateChips();
        toast(`录音已保存到 Flash（${state.device.recCount} 个事件）`);
      } else if (code === 'CLEARED') {
        state.device.recCount = 0; updateChips(); toast('录音已清空');
      } else if (code === 'EMPTY') {
        toast('还没有录音：先按 KEY1 录一段吧');
      } else if (code === 'REC') {
        toast('开始录音… 再按一次 KEY1 结束并保存');
      } else if (code === 'PLAY') {
        toast('开始回放录音（再次按 KEY2 可停止）');
      } else if (code === 'SAVEERR') {
        toast('保存失败：Flash 写入错误', 2600);
      } else if (code === 'SAVEFULL') {
        toast('录音缓冲区已满，自动停止并保存', 2600);
      } else if (code === 'MODE') {
        toast(rest[1] === 'SPK' ? '输出切换：扬声器（谐波音色）' : '输出切换：蜂鸣器（单音方波）');
      } else if (code === 'VOL') {
        toast('核心板调节音量：' + (rest[1] || '?') + ' / 8');
      }
      break;
    }
    case 'PONG': break;
    default: break;
  }
}

function updateChips() {
  const d = state.device;
  const modeTxt = d.mode === 'BUZ' ? '蜂鸣器' : '扬声器';
  const stateMap = { IDLE: '空闲', REC: '录音中', PLAY: '回放中' };
  const cMode = $('chipMode'), cOct = $('chipOct'), cState = $('chipState'), cRec = $('chipRec');
  cMode.innerHTML = `模式 <b>${state.connected ? modeTxt : '--'}</b>`;
  cOct.innerHTML = `八度 <b>${state.connected ? 'C' + (4 + d.oct) : '--'}</b>`;
  cState.innerHTML = `录音 <b>${state.connected ? (stateMap[d.recState] || d.recState) : '--'}</b>`;
  cRec.innerHTML = `记录 <b>${state.connected ? d.recCount : 0}</b>`;
  cState.classList.toggle('rec', state.connected && d.recState === 'REC');
  cState.classList.toggle('warn', state.connected && d.recState === 'PLAY');
  cMode.classList.toggle('good', state.connected);
}

/* ==========================================================================
 * 6. 音量 & LED 灯条
 * ========================================================================== */
function volumeLevel(v = state.volume) { return Math.round(clamp(v, 0, 100) / 100 * 8); }

function applyVolumeToDevice() {
  if (state.connected) sendRaw('VOL ' + volumeLevel());
}

function setVolume(v, fromSlider) {
  state.volume = clamp(Math.round(v), 0, 100);
  $('volNum').textContent = state.volume;
  if (!fromSlider) $('volSlider').value = state.volume;
  applyMasterGain();
  updateLedBar();
  applyVolumeToDevice();
}

function updateLedBar() {
  const row = $('ledBar');
  if (!row.children.length) {
    for (let i = 0; i < 8; i++) {
      const d = document.createElement('div');
      d.className = 'led-seg';
      row.appendChild(d);
    }
  }
  const lvl = volumeLevel();
  for (let i = 0; i < 8; i++) {
    const el = row.children[i];
    el.classList.toggle('on', i < lvl);
    el.classList.toggle('warm', i >= 4 && i < 6);
    el.classList.toggle('hot', i >= 6);
  }
}

/* ==========================================================================
 * 7. 舞台渲染（音符下落 + 琴键）
 * ========================================================================== */
const stageCanvas = $('stage');
const stageCtx = stageCanvas.getContext('2d');
const L = {
  W: 0, H: 0, keyH: 112, rollTop: 12, hitY: 0,
  low: 48, high: 83, keys: [], keyMap: new Map(), whiteW: 30,
};

function levelOfMidi(m) { return Math.floor(m / 12); }

function computeViewRange(song) {
  let lo = 48, hi = 83;
  if (song && song.notes && song.notes.length) {
    let mn = Infinity, mx = -Infinity;
    for (const n of song.notes) { if (n.midi < mn) mn = n.midi; if (n.midi > mx) mx = n.midi; }
    lo = Math.floor(Math.min(mn, 60) / 12) * 12;
    if (lo > 48) lo = 48;
    if (lo < 24) lo = 24;
    hi = lo + 35;
    while (hi < mx) hi += 12;
    while (hi - lo > 59) lo += 12;
  }
  L.low = lo; L.high = hi;
}

function layoutStage() {
  const wrap = stageCanvas.parentElement;
  const cssW = Math.max(300, wrap.clientWidth);
  const cssH = stageCanvas.clientHeight || 560;
  const dpr = window.devicePixelRatio || 1;
  stageCanvas.width = Math.round(cssW * dpr);
  stageCanvas.height = Math.round(cssH * dpr);
  stageCtx.setTransform(dpr, 0, 0, dpr, 0, 0);
  L.W = cssW; L.H = cssH;
  L.keyH = Math.round(clamp(cssH * 0.23, 92, 136));
  L.rollTop = 12;
  L.hitY = cssH - L.keyH - 8;

  const keys = [];
  const map = new Map();
  let whiteIdx = 0;
  const whitesBefore = [];
  for (let m = L.low; m <= L.high; m++) {
    if (!isBlack(m)) { whitesBefore[m] = whiteIdx; whiteIdx++; } else { whitesBefore[m] = whiteIdx; }
  }
  const whiteCount = whiteIdx;
  const wk = cssW / whiteCount;
  L.whiteW = wk;
  for (let m = L.low; m <= L.high; m++) {
    let k;
    if (!isBlack(m)) {
      const idx = whitesBefore[m];
      k = { midi: m, white: true, x: idx * wk, y: L.hitY + 8, w: wk, h: L.keyH, label: midiToName(m) };
    } else {
      const bw = wk * 0.62;
      const x = whitesBefore[m] * wk - bw / 2;
      k = { midi: m, white: false, x, y: L.hitY + 8, w: bw, h: L.keyH * 0.62, label: midiToName(m) };
    }
    keys.push(k);
    map.set(m, k);
  }
  L.keys = keys;
  L.keyMap = map;
}

function keyRect(midi, keyboardOnly) {
  const m = clamp(midi, L.low, L.high);
  const k = L.keyMap.get(m);
  return k || L.keys[0];
}

function addRipple(midi, color) {
  state.ripples.push({ midi, t0: performance.now(), color });
  if (state.ripples.length > 40) state.ripples.shift();
}

function drawRoundRect(ctx, x, y, w, h, r) {
  r = Math.min(r, Math.abs(w) / 2, Math.abs(h) / 2);
  ctx.beginPath();
  ctx.moveTo(x + r, y);
  ctx.arcTo(x + w, y, x + w, y + h, r);
  ctx.arcTo(x + w, y + h, x, y + h, r);
  ctx.arcTo(x, y + h, x, y, r);
  ctx.arcTo(x, y, x + w, y, r);
  ctx.closePath();
}

/* 当前播放时间 */
function currentElapsed() {
  if (!play.playing) return play.offset;
  return play.offset + (performance.now() - play.t0) / 1000;
}
function inActiveSong(midi) { return (songActive.get(midi) || 0) > 0; }

function drawStage() {
  const ctx = stageCtx;
  const W = L.W, H = L.H;
  const now = performance.now();
  if (!W || !H) return;

  ctx.clearRect(0, 0, W, H);

  /* 背景 */
  const bgGrad = ctx.createLinearGradient(0, 0, 0, H);
  bgGrad.addColorStop(0, '#091120');
  bgGrad.addColorStop(0.6, '#0c162c');
  bgGrad.addColorStop(1, '#0a1326');
  ctx.fillStyle = bgGrad;
  ctx.fillRect(0, 0, W, H);

  /* 八度竖向分隔 & 中央轨道亮度 */
  ctx.save();
  for (let m = L.low; m <= L.high; m++) {
    if (m % 12 === 0) {
      const k = L.keyMap.get(m);
      if (k) {
        ctx.strokeStyle = 'rgba(125,160,255,0.07)';
        ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(k.x + 0.5, L.rollTop); ctx.lineTo(k.x + 0.5, L.hitY); ctx.stroke();
      }
    }
  }
  ctx.restore();

  const t = currentElapsed();
  const duration = state.currentSong ? state.currentSong.duration : 0;
  const pps = (L.hitY - L.rollTop) / LOOKAHEAD;

  /* ---- 落下音符 ---- */
  const idlePreview = (!play.playing && play.offset <= 0.001);
  if (state.currentSong && rt.length) {
    for (let i = 0; i < rt.length; i++) {
      const n = rt[i];
      if (idlePreview && n.start <= 0.001 && n.dur > 0.9) continue;
      if (n.start + n.dur < t - 0.02) continue;
      if (n.start > t + LOOKAHEAD) continue;
      const k = keyRect(n.midi, false);
      const x = k.x + 1.5, w = Math.max(4, k.w - 3);
      const yBottomRaw = L.hitY - (n.start - t) * pps;
      const yTopRaw = L.hitY - (n.start + n.dur - t) * pps;
      if (yBottomRaw < L.rollTop - 8) continue;
      const yBottom = Math.min(yBottomRaw, L.hitY);
      const yTop = Math.max(yTopRaw, L.rollTop - 12);
      const h = yBottom - yTop;
      if (h <= 1) continue;

      const active = (t >= n.start && t < n.start + n.dur);
      const black = isBlack(n.midi);
      const g = ctx.createLinearGradient(x, yTop, x, yBottom);
      if (black) {
        g.addColorStop(0, active ? '#d8b4fe' : '#b69cff');
        g.addColorStop(1, active ? '#8b5cf6' : '#6d4bd8');
      } else {
        g.addColorStop(0, active ? '#bae6fd' : '#67d6fb');
        g.addColorStop(1, active ? '#0ea5e9' : '#0284c7');
      }
      ctx.save();
      if (active) {
        ctx.shadowColor = black ? 'rgba(167,139,250,0.9)' : 'rgba(56,189,248,0.9)';
        ctx.shadowBlur = 16;
      } else {
        ctx.shadowColor = 'rgba(0,0,0,0.4)';
        ctx.shadowBlur = 6;
        ctx.shadowOffsetY = 2;
      }
      ctx.fillStyle = g;
      drawRoundRect(ctx, x, yTop, w, h, Math.min(7, w / 2));
      ctx.fill();
      ctx.restore();

      /* 高光条 */
      ctx.save();
      ctx.globalAlpha = 0.28;
      ctx.fillStyle = '#ffffff';
      drawRoundRect(ctx, x + 2, yTop + 2, Math.max(1, w * 0.26), Math.max(1, h - 4), 2);
      ctx.fill();
      ctx.restore();

      /* 起始线（音符底部边缘亮线） */
      if (yBottomRaw <= L.hitY) {
        ctx.fillStyle = 'rgba(255,255,255,0.55)';
        ctx.fillRect(x + 2, yBottom - 1.5, w - 4, 1.5);
      }
    }
  }

  /* ---- 音符区顶部渐隐 ---- */
  const fade = ctx.createLinearGradient(0, L.rollTop, 0, L.rollTop + 40);
  fade.addColorStop(0, 'rgba(10,17,33,0.95)');
  fade.addColorStop(1, 'rgba(10,17,33,0)');
  ctx.fillStyle = fade;
  ctx.fillRect(0, 0, W, L.rollTop + 40);

  /* ---- 判定线 ---- */
  const hy = L.hitY;
  const lineGrad = ctx.createLinearGradient(0, 0, W, 0);
  lineGrad.addColorStop(0, 'rgba(56,189,248,0)');
  lineGrad.addColorStop(0.5, 'rgba(125,211,252,0.85)');
  lineGrad.addColorStop(1, 'rgba(167,139,250,0)');
  ctx.save();
  ctx.fillStyle = lineGrad;
  ctx.shadowColor = 'rgba(56,189,248,0.85)';
  ctx.shadowBlur = 12;
  ctx.fillRect(0, hy - 1, W, 2);
  ctx.restore();

  /* ---- 键盘 ---- */
  const kTop = hy + 8;
  const hitLine = L.hitY;

  /* 白键 */
  for (const k of L.keys) {
    if (!k.white) continue;
    const base = ctx.createLinearGradient(0, k.y, 0, k.y + k.h);
    base.addColorStop(0, '#f8fbff');
    base.addColorStop(0.82, '#e6edf9');
    base.addColorStop(1, '#cfdaee');
    ctx.fillStyle = base;
    drawRoundRect(ctx, k.x + 0.8, k.y, k.w - 1.6, k.h, 5);
    ctx.fill();
    ctx.strokeStyle = 'rgba(120,140,180,0.55)';
    ctx.lineWidth = 1;
    ctx.stroke();
  }

  /* 黑键基底 */
  for (const k of L.keys) {
    if (k.white) continue;
    const base = ctx.createLinearGradient(0, k.y, 0, k.y + k.h);
    base.addColorStop(0, '#2b3a55');
    base.addColorStop(0.55, '#141e32');
    base.addColorStop(1, '#0a1120');
    ctx.fillStyle = base;
    drawRoundRect(ctx, k.x, k.y, k.w, k.h, 4);
    ctx.fill();
    ctx.strokeStyle = 'rgba(90,110,150,0.5)';
    ctx.stroke();
  }

  /* 琴键高亮：函数式叠加 */
  function paintKey(k, style) {
    ctx.save();
    drawRoundRect(ctx, k.x + 1, k.y, k.w - 2, k.h, 5);
    if (style === 'hint') {
      const pulse = 0.35 + 0.35 * Math.sin(now / 110);
      ctx.shadowColor = k.white ? 'rgba(56,189,248,0.8)' : 'rgba(167,139,250,0.85)';
      ctx.shadowBlur = 16;
      ctx.strokeStyle = k.white
        ? `rgba(14,165,233,${0.55 + 0.3 * pulse})`
        : `rgba(196,181,253,${0.6 + 0.3 * pulse})`;
      ctx.lineWidth = 2.5;
      ctx.stroke();
      ctx.fillStyle = k.white ? `rgba(56,189,248,${0.10 + 0.08 * pulse})` : `rgba(167,139,250,${0.16 + 0.08 * pulse})`;
      ctx.fill();
    } else if (style === 'song') {
      const g = ctx.createLinearGradient(0, k.y, 0, k.y + k.h);
      if (k.white) { g.addColorStop(0, '#7dd3fc'); g.addColorStop(1, '#0284c7'); }
      else { g.addColorStop(0, '#c4b5fd'); g.addColorStop(1, '#6d28d9'); }
      ctx.shadowColor = k.white ? 'rgba(56,189,248,0.85)' : 'rgba(167,139,250,0.9)';
      ctx.shadowBlur = 18;
      ctx.fillStyle = g;
      ctx.fill();
    } else if (style === 'amber') {
      const g = ctx.createLinearGradient(0, k.y, 0, k.y + k.h);
      g.addColorStop(0, '#fde68a');
      g.addColorStop(0.5, '#fbbf24');
      g.addColorStop(1, '#ea580c');
      ctx.shadowColor = 'rgba(251,191,36,0.95)';
      ctx.shadowBlur = 22;
      ctx.fillStyle = g;
      ctx.fill();
    } else if (style === 'violet') {
      const g = ctx.createLinearGradient(0, k.y, 0, k.y + k.h);
      g.addColorStop(0, '#f5d0fe');
      g.addColorStop(1, '#a855f7');
      ctx.shadowColor = 'rgba(192,132,252,0.95)';
      ctx.shadowBlur = 20;
      ctx.fillStyle = g;
      ctx.fill();
    }
    ctx.restore();
  }

  /* 提示（即将到达的音符） */
  if (state.currentSong && rt.length) {
    for (let i = 0; i < rt.length; i++) {
      const n = rt[i];
      const dt = n.start - t;
      if (dt > 0 && dt <= HINT_WINDOW) {
        const k = L.keyMap.get(n.midi);
        if (k) paintKey(k, 'hint');
      }
    }
  }
  /* 当前播放音（主持人声/主旋律） */
  for (const m of songActive.keys()) {
    const k = L.keyMap.get(m);
    if (k) paintKey(k, 'song');
  }
  /* 核心板回放录音时发出的音（紫色） */
  for (const m of state.devicePlayNotes.keys()) {
    const k = L.keyMap.get(m);
    if (k) paintKey(k, 'violet');
  }
  /* 物理琴键按下（橙色） */
  for (const m of state.deviceKeys.keys()) {
    const k = L.keyMap.get(m);
    if (k) paintKey(k, 'amber');
  }
  /* 屏幕鼠标点按（紫色） */
  for (const m of state.mouseKeys) {
    const k = L.keyMap.get(m);
    if (k) paintKey(k, 'violet');
  }

  /* 涟漪 */
  const rippleLife = 420;
  state.ripples = state.ripples.filter(r => now - r.t0 < rippleLife);
  for (const r of state.ripples) {
    const k = L.keyMap.get(r.midi);
    if (!k) continue;
    const p = (now - r.t0) / rippleLife;
    const grow = 4 + p * 16;
    ctx.save();
    ctx.globalAlpha = (1 - p) * 0.75;
    ctx.strokeStyle = r.color === 'amber' ? '#fbbf24' : r.color === 'violet' ? '#c084fc' : r.color === 'cyan' ? '#38bdf8' : '#f38ba8';
    ctx.lineWidth = 2;
    ctx.shadowColor = ctx.strokeStyle;
    ctx.shadowBlur = 10;
    drawRoundRect(ctx, k.x - grow * 0.4, k.y - grow * 0.25, k.w + grow * 0.8, k.h + grow * 0.5, 8);
    ctx.stroke();
    ctx.restore();
  }

  /* 琴键文字 */
  ctx.save();
  ctx.textAlign = 'center';
  ctx.textBaseline = 'alphabetic';
  for (const k of L.keys) {
    if (!k.white) continue;
    if (k.midi % 12 === 0) {
      ctx.fillStyle = 'rgba(71,85,105,0.95)';
      ctx.font = '600 11px "Segoe UI", "Microsoft YaHei", sans-serif';
      ctx.fillText(midiToName(k.midi), k.x + k.w / 2, k.y + k.h - 8);
    } else if (state.deviceKeys.has(k.midi) || state.mouseKeys.has(k.midi) || inActiveSong(k.midi)) {
      ctx.fillStyle = 'rgba(255,255,255,0.92)';
      ctx.font = '700 11px "Segoe UI", sans-serif';
      ctx.fillText(midiToName(k.midi), k.x + k.w / 2, k.y + k.h - 8);
    } else {
      ctx.fillStyle = 'rgba(100,116,139,0.45)';
      ctx.font = '10px "Segoe UI", sans-serif';
      ctx.fillText(midiToName(k.midi), k.x + k.w / 2, k.y + k.h - 8);
    }
  }
  ctx.restore();

  /* 键盘上沿阴影 */
  const shade = ctx.createLinearGradient(0, hitLine, 0, kTop + 16);
  shade.addColorStop(0, 'rgba(0,0,0,0.5)');
  shade.addColorStop(1, 'rgba(0,0,0,0)');
  ctx.fillStyle = shade;
  ctx.fillRect(0, hitLine, W, 18);
}

/* ---------------- 屏幕琴键交互 ---------------- */
function pickKeyAt(x, y) {
  if (y < L.hitY + 8) return null;
  /* 黑键优先 */
  for (const k of L.keys) {
    if (!k.white && x >= k.x && x <= k.x + k.w && y >= k.y && y <= k.y + k.h) return k;
  }
  for (const k of L.keys) {
    if (k.white && x >= k.x && x <= k.x + k.w && y >= k.y && y <= k.y + k.h) return k;
  }
  return null;
}
let stagePointerActive = false;
stageCanvas.addEventListener('pointerdown', (e) => {
  const rect = stageCanvas.getBoundingClientRect();
  const x = (e.clientX - rect.left) * (L.W / rect.width);
  const y = (e.clientY - rect.top) * (L.H / rect.height);
  const k = pickKeyAt(x, y);
  if (!k) return;
  stagePointerActive = true;
  try { stageCanvas.setPointerCapture(e.pointerId); } catch (err) {}
  manualDown(k.midi);
});
stageCanvas.addEventListener('pointermove', (e) => {
  if (!stagePointerActive && !state.mouseKeys.size) return;
  const rect = stageCanvas.getBoundingClientRect();
  const x = (e.clientX - rect.left) * (L.W / rect.width);
  const y = (e.clientY - rect.top) * (L.H / rect.height);
  const k = pickKeyAt(x, y);
  const target = k ? k.midi : null;
  for (const m of Array.from(state.mouseKeys)) if (m !== target) manualUp(m);
  if (target !== null && !state.mouseKeys.has(target)) manualDown(target);
});
function endPointer(e) {
  stagePointerActive = false;
  try { stageCanvas.releasePointerCapture(e.pointerId); } catch (err) {}
  manualAllUp();
}
stageCanvas.addEventListener('pointerup', endPointer);
stageCanvas.addEventListener('pointercancel', endPointer);

/* ==========================================================================
 * 8. 播放控制
 * ========================================================================== */
const play = { playing: false, t0: 0, offset: 0 };
let rt = [];                    // runtime notes
const songActive = new Map();   // midi -> count

function prepareRuntime() {
  songActive.clear();
  rt = state.currentSong ? state.currentSong.notes.map(n => ({
    midi: n.midi, start: n.start, dur: n.dur, on: false, done: false, voice: null,
  })) : [];
}

function triggerNoteStart(n) {
  n.on = true;
  const cnt = songActive.get(n.midi) || 0;
  songActive.set(n.midi, cnt + 1);
  if (state.hostSound) spawnHostVoice(n);
  addRipple(n.midi, 'cyan');
}
function triggerNoteEnd(n) {
  if (!n.on) return;
  n.on = false;
  releaseHostVoice(n);
  const cnt = (songActive.get(n.midi) || 1) - 1;
  if (cnt <= 0) songActive.delete(n.midi);
  else songActive.set(n.midi, cnt);
}
function silenceAll(sendDevice = true) {
  for (const n of rt) triggerNoteEnd(n);
  stopAllHostVoices();
  if (sendDevice && state.connected && state.deviceSound) sendRaw('ALLOFF');
  deviceActive.clear();
}

function updateTransportUI() {
  const btn = $('btnPlay');
  btn.classList.toggle('active', play.playing);
  if (play.playing) btn.textContent = '⏸ 暂停';
  else if (play.offset > 0.01) btn.textContent = '▶ 继续';
  else btn.textContent = '▶ 播放';
  $('idleHint').classList.toggle('hidden', play.playing || play.offset > 0.01 || !state.currentSong);
}

function startPlayback() {
  if (!state.currentSong) return;
  if (!rt.length) prepareRuntime();
  ensureAudio();
  play.playing = true;
  play.t0 = performance.now();
  /* 若从暂停处继续：把此刻正跨越的音符补上 */
  if (play.offset > 0) {
    for (const n of rt) {
      if (!n.done && n.start <= play.offset && play.offset < n.start + n.dur && !n.on) {
        triggerNoteStart(n);
      }
    }
  }
  updateTransportUI();
}

function pausePlayback() {
  if (!play.playing) return;
  play.offset = currentElapsed();
  play.playing = false;
  silenceAll(true);
  updateTransportUI();
}

function stopPlayback() {
  play.playing = false;
  play.offset = 0;
  silenceAll(true);
  if (state.currentSong) prepareRuntime();
  updateTransportUI();
  $('progressFill').style.width = '0%';
  $('timeLabel').textContent = '0:00 / ' + fmtTime(state.currentSong ? state.currentSong.duration : 0);
}

function finishPlayback() {
  play.playing = false;
  play.offset = 0;
  silenceAll(true);
  prepareRuntime();
  updateTransportUI();
  $('progressFill').style.width = '0%';
  $('timeLabel').textContent = '0:00 / ' + fmtTime(state.currentSong ? state.currentSong.duration : 0);
}

$('btnPlay').addEventListener('click', () => {
  if (play.playing) pausePlayback();
  else startPlayback();
});
$('btnStop').addEventListener('click', stopPlayback);

$('chkHost').addEventListener('change', (e) => {
  state.hostSound = e.target.checked;
  if (!state.hostSound) {
    stopAllHostVoices();
    if (play.playing) { /* 后续音不再发声，已发声音符由 triggerNoteEnd 清理 */ }
    manualAllUp();
  }
});
$('chkDevice').addEventListener('change', (e) => {
  state.deviceSound = e.target.checked;
  if (!state.deviceSound && state.connected) sendRaw('ALLOFF');
  deviceActive.clear();
});

/* ==========================================================================
 * 9. 主循环（rAF）
 * ========================================================================== */
function frame() {
  if (play.playing && state.currentSong) {
    const t = currentElapsed();
    const dur = state.currentSong.duration;
    if (t >= dur) {
      finishPlayback();
    } else {
      for (let i = 0; i < rt.length; i++) {
        const n = rt[i];
        if (n.done) continue;
        if (!n.on && t >= n.start) {
          if (t - n.start < 0.35) {
            triggerNoteStart(n);
          } else {
            /* 卡顿/切后台后错过的音符：永久跳过，绝不能再触发结束事件 */
            n.done = true;
            continue;
          }
        }
        if (n.on && t >= n.start + n.dur) {
          triggerNoteEnd(n);
          n.done = true;
        }
      }
      /* 设备端按“此刻应发声的音高集合”做差分下发：和弦、同音重叠、
       * 暂停继续、卡顿恢复都能自愈，也不会再刷屏重复的 OFF */
      if (state.connected && state.deviceSound) {
        const want = new Set();
        for (let i = 0; i < rt.length; i++) if (rt[i].on) want.add(rt[i].midi);
        for (const m of want) {
          if (!deviceActive.has(m)) { deviceActive.add(m); sendRaw('ON ' + m); }
        }
        for (const m of Array.from(deviceActive)) {
          if (!want.has(m) && !state.mouseKeys.has(m)) { deviceActive.delete(m); sendRaw('OFF ' + m); }
        }
      } else {
        deviceActive.clear();
      }
      $('progressFill').style.width = (clamp(t / dur, 0, 1) * 100).toFixed(1) + '%';
      $('timeLabel').textContent = fmtTime(t) + ' / ' + fmtTime(dur);
    }
  }
  drawStage();
  requestAnimationFrame(frame);
}

/* ==========================================================================
 * 10. 曲库 UI
 * ========================================================================== */
function rebuildSongList() {
  const box = $('songList');
  box.innerHTML = '';
  const groups = [
    { title: '内置', items: state.builtinSongs, icon: '🎵', removable: false },
    { title: '自定义', items: state.customSongs, icon: '✏️', removable: true, custom: true },
    { title: '导入', items: state.importedSongs, icon: '📥', removable: true, custom: false },
  ];
  for (const g of groups) {
    if (!g.items.length) continue;
    const h = document.createElement('div');
    h.style.cssText = 'font-size:11px;color:#5d6c8f;margin:6px 2px 2px;letter-spacing:1px;';
    h.textContent = g.title + ' (' + g.items.length + ')';
    box.appendChild(h);
    for (const s of g.items) {
      const item = document.createElement('div');
      item.className = 'song-item' + (state.currentSong && state.currentSong.id === s.id ? ' active' : '');
      item.dataset.id = s.id;
      const ic = document.createElement('span'); ic.className = 'icon'; ic.textContent = g.icon;
      const meta = document.createElement('div'); meta.className = 'meta';
      const nm = document.createElement('div'); nm.className = 'nm'; nm.textContent = s.name;
      const sub = document.createElement('div'); sub.className = 'sub';
      sub.textContent = `${s.notes.length} 个音符 · ${fmtTime(s.duration)}` + (s.desc ? ' · ' + s.desc : '');
      meta.appendChild(nm); meta.appendChild(sub);
      item.appendChild(ic); item.appendChild(meta);
      if (g.removable) {
        const del = document.createElement('button');
        del.className = 'del'; del.textContent = '✕'; del.title = '删除';
        del.addEventListener('click', (ev) => {
          ev.stopPropagation();
          if (g.custom) {
            state.customSongs = state.customSongs.filter(x => x !== s);
            saveCustomSongs();
          } else {
            state.importedSongs = state.importedSongs.filter(x => x !== s);
          }
          if (state.currentSong === s) {
            stopPlayback();
            selectSong(state.builtinSongs[0]);
          }
          rebuildSongList();
        });
        item.appendChild(del);
      }
      item.addEventListener('click', () => { selectSong(s); });
      box.appendChild(item);
    }
  }
}

function selectSong(song, opts = {}) {
  if (!song) return;
  stopPlayback();
  state.currentSong = song;
  computeViewRange(song);
  prepareRuntime();
  layoutStage();
  $('songTitle').textContent = song.name;
  $('songSub').textContent = `${song.kind === 'builtin' ? '内置曲目' : song.kind === 'midi' ? 'MIDI 导入' : '自定义'} · ${song.notes.length} 个音符 · ${fmtTime(song.duration)}`;
  $('timeLabel').textContent = '0:00 / ' + fmtTime(song.duration);
  $('progressFill').style.width = '0%';
  if (!$('editorCard').hidden && song.kind === 'custom' && song.grid && !opts.fromEditor) {
    loadSongIntoEditor(song);
  }
  rebuildSongList();
  updateTransportUI();
}

/* ==========================================================================
 * 11. 自定义歌曲编辑器
 * ========================================================================== */
const ED = {
  canvas: $('editor'), ctx: null,
  grid: new Set(),          // "row:midi"
  lowMidi: 48, cols: 36, rows: 32,
  bpm: 100, stepBeats: 0.5,
  gutter: 34, headH: 42, colW: 26, rowH: 22,
  editingId: null,
};
ED.ctx = ED.canvas.getContext('2d');

function edStepDur() { return (60 / ED.bpm) * ED.stepBeats; }

function layoutEditor() {
  const W = ED.gutter + ED.cols * ED.colW;
  const H = ED.headH + ED.rows * ED.rowH;
  const dpr = window.devicePixelRatio || 1;
  ED.canvas.width = Math.round(W * dpr);
  ED.canvas.height = Math.round(H * dpr);
  ED.canvas.style.width = W + 'px';
  ED.canvas.style.height = H + 'px';
  ED.ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ED.W = W; ED.H = H;
}

function drawEditor() {
  const ctx = ED.ctx, W = ED.W, H = ED.H;
  if (!W || !H) return;
  ctx.clearRect(0, 0, W, H);
  const { gutter, headH, colW, rowH, cols, rows, lowMidi } = ED;

  /* 背景 */
  ctx.fillStyle = '#0a1122';
  ctx.fillRect(0, 0, W, H);

  /* 行底色（每 4 行一组深浅交替） */
  for (let r = 0; r < rows; r++) {
    ctx.fillStyle = (Math.floor(r / 4) % 2 === 0) ? 'rgba(20,32,58,0.55)' : 'rgba(14,24,46,0.55)';
    ctx.fillRect(gutter, headH + r * rowH, cols * colW, rowH);
    if (r % 4 === 0) {
      ctx.fillStyle = 'rgba(125,160,255,0.28)';
      ctx.font = '10px Consolas, monospace';
      ctx.textAlign = 'right';
      ctx.textBaseline = 'middle';
      ctx.fillText(String(r + 1), gutter - 6, headH + r * rowH + rowH / 2);
    }
  }
  /* 黑键列阴影 */
  for (let c = 0; c < cols; c++) {
    const midi = lowMidi + c;
    if (isBlack(midi)) {
      ctx.fillStyle = 'rgba(0,0,0,0.34)';
      ctx.fillRect(gutter + c * colW, headH, colW, rows * rowH);
    }
    if (midi % 12 === 0) {
      ctx.fillStyle = 'rgba(125,160,255,0.22)';
      ctx.fillRect(gutter + c * colW, headH, 1.5, rows * rowH);
    }
  }
  /* 网格线 */
  ctx.strokeStyle = 'rgba(125,160,255,0.09)';
  ctx.lineWidth = 1;
  for (let c = 0; c <= cols; c++) {
    const x = gutter + c * colW + 0.5;
    ctx.beginPath(); ctx.moveTo(x, headH); ctx.lineTo(x, H); ctx.stroke();
  }
  for (let r = 0; r <= rows; r++) {
    const y = headH + r * rowH + (r % 4 === 0 ? 0.5 : 0.0);
    ctx.strokeStyle = r % 4 === 0 ? 'rgba(125,160,255,0.22)' : 'rgba(125,160,255,0.06)';
    ctx.beginPath(); ctx.moveTo(gutter, y); ctx.lineTo(W, y); ctx.stroke();
  }

  /* 表头（音名） */
  ctx.fillStyle = '#0d1730';
  ctx.fillRect(0, 0, W, headH);
  ctx.strokeStyle = 'rgba(125,160,255,0.25)';
  ctx.beginPath(); ctx.moveTo(0, headH - 0.5); ctx.lineTo(W, headH - 0.5); ctx.stroke();
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  for (let c = 0; c < cols; c++) {
    const midi = lowMidi + c;
    const x = gutter + c * colW + colW / 2;
    const black = isBlack(midi);
    ctx.fillStyle = black ? '#8b9bc4' : '#dbe6ff';
    ctx.font = (midi % 12 === 0 ? '700 ' : '') + '10px "Segoe UI", sans-serif';
    const nm = midiToName(midi);
    ctx.save();
    ctx.translate(x, headH - 13);
    ctx.rotate(-Math.PI / 2);
    ctx.fillText(nm, 0, 0);
    ctx.restore();
  }

  /* 已放置的音符 */
  for (const key of ED.grid) {
    const [rStr, mStr] = key.split(':');
    const r = parseInt(rStr, 10), midi = parseInt(mStr, 10);
    const c = midi - lowMidi;
    if (c < 0 || c >= cols || r < 0 || r >= rows) continue;
    const x = gutter + c * colW + 2, y = headH + r * rowH + 2;
    const w = colW - 4, h = rowH - 4;
    const g = ctx.createLinearGradient(x, y, x, y + h);
    if (isBlack(midi)) { g.addColorStop(0, '#d8b4fe'); g.addColorStop(1, '#7c3aed'); }
    else { g.addColorStop(0, '#7dd3fc'); g.addColorStop(1, '#0284c7'); }
    ctx.fillStyle = g;
    drawRoundRect(ctx, x, y, w, h, 4);
    ctx.fill();
  }
  /* 光标列提示 */
  if (ED.hover) {
    const { c, r } = ED.hover;
    if (c >= 0 && c < cols && r >= 0 && r < rows) {
      ctx.strokeStyle = 'rgba(255,255,255,0.75)';
      ctx.lineWidth = 1.5;
      ctx.strokeRect(gutter + c * colW + 1, headH + r * rowH + 1, colW - 2, rowH - 2);
    }
  }
}

function editorHit(e) {
  const rect = ED.canvas.getBoundingClientRect();
  const x = (e.clientX - rect.left) * (ED.W / rect.width);
  const y = (e.clientY - rect.top) * (ED.H / rect.height);
  const c = Math.floor((x - ED.gutter) / ED.colW);
  const r = Math.floor((y - ED.headH) / ED.rowH);
  if (c < 0 || c >= ED.cols || r < 0 || r >= ED.rows) return null;
  return { c, r, midi: ED.lowMidi + c };
}

ED.canvas.addEventListener('pointermove', (e) => {
  const h = editorHit(e);
  ED.hover = h;
  drawEditor();
});
ED.canvas.addEventListener('pointerleave', () => { ED.hover = null; drawEditor(); });
ED.canvas.addEventListener('pointerdown', (e) => {
  const h = editorHit(e);
  if (!h) return;
  const key = h.r + ':' + h.midi;
  if (ED.grid.has(key)) ED.grid.delete(key);
  else ED.grid.add(key);
  drawEditor();
});

function currentEditorSong() {
  const name = ($('edName').value || '我的曲子').trim() || '我的曲子';
  return editorGridToSong(ED.grid, {
    id: ED.editingId || ('c_' + Date.now()),
    name, bpm: ED.bpm, stepBeats: ED.stepBeats,
  });
}

function syncEditorSettingsFromUI() {
  ED.bpm = clamp(parseFloat($('edBpm').value) || 100, 40, 220);
  ED.stepBeats = parseFloat($('edStep').value) || 0.5;
  ED.rows = parseInt($('edRows').value, 10) || 32;
}

$('edBpm').addEventListener('change', () => { syncEditorSettingsFromUI(); layoutEditor(); drawEditor(); });
$('edStep').addEventListener('change', () => { syncEditorSettingsFromUI(); layoutEditor(); drawEditor(); });
$('edRows').addEventListener('change', () => {
  syncEditorSettingsFromUI();
  for (const key of Array.from(ED.grid)) {
    if (parseInt(key.split(':')[0], 10) >= ED.rows) ED.grid.delete(key);
  }
  layoutEditor(); drawEditor();
});

$('btnEdClear').addEventListener('click', () => {
  ED.grid.clear(); ED.editingId = null; drawEditor();
  toast('编辑器已清空');
});

$('btnEdTest').addEventListener('click', () => {
  const song = currentEditorSong();
  if (!song.notes.length) { toast('先在网格里点几个音符吧'); return; }
  song.grid = { notes: Array.from(ED.grid), bpm: ED.bpm, stepBeats: ED.stepBeats, rows: ED.rows };
  selectSong(song, { fromEditor: true });
  startPlayback();
  window.scrollTo({ top: 0, behavior: 'smooth' });
});

$('btnEdSave').addEventListener('click', () => {
  const song = currentEditorSong();
  if (!song.notes.length) { toast('空曲子不能保存哦'); return; }
  const meta = {
    id: song.id, name: song.name, bpm: ED.bpm, stepBeats: ED.stepBeats, rows: ED.rows,
    grid: Array.from(ED.grid), updated: Date.now(),
  };
  const existing = state.customSongs.findIndex(s => s.id === meta.id);
  const entry = {
    id: meta.id, kind: 'custom', name: meta.name, desc: '自定义 · ' + meta.bpm + ' BPM',
    notes: song.notes, duration: song.duration,
    grid: meta.grid, bpm: meta.bpm, stepBeats: meta.stepBeats, rows: meta.rows,
  };
  if (existing >= 0) state.customSongs[existing] = entry;
  else state.customSongs.push(entry);
  saveCustomSongs();
  ED.editingId = meta.id;
  rebuildSongList();
  selectSong(entry, { fromEditor: true });
  toast(`已保存到曲库：${song.name}`);
});

function loadSongIntoEditor(song) {
  ED.editingId = song.id;
  ED.grid = new Set(song.grid || []);
  ED.bpm = song.bpm || 100;
  ED.stepBeats = song.stepBeats || 0.5;
  ED.rows = song.rows || 32;
  $('edName').value = song.name;
  $('edBpm').value = ED.bpm;
  $('edStep').value = String(ED.stepBeats);
  $('edRows').value = String(ED.rows);
  layoutEditor();
  drawEditor();
}

/* ==========================================================================
 * 12. 曲目导入 / 初始化
 * ========================================================================== */
$('btnImportMidi').addEventListener('click', () => $('fileMidi').click());
$('fileMidi').addEventListener('change', async (e) => {
  const f = e.target.files && e.target.files[0];
  e.target.value = '';
  if (!f) return;
  try {
    const buf = await f.arrayBuffer();
    const res = parseMidiFile(buf);
    const song = {
      id: 'm_' + Date.now(), kind: 'midi',
      name: f.name.replace(/\.(mid|midi)$/i, ''),
      desc: 'MIDI 导入',
      notes: res.notes.map(n => ({ midi: n.midi, start: n.start, dur: n.dur })),
      duration: res.duration,
    };
    state.importedSongs.push(song);
    selectSong(song);
    toast(`已导入 MIDI：${song.name}（${song.notes.length} 个音符）`, 2400);
  } catch (err) {
    console.error(err);
    toast('MIDI 解析失败：' + (err && err.message ? err.message : '未知错误'), 3000);
  }
});

$('btnNewSong').addEventListener('click', () => {
  ED.grid.clear();
  ED.editingId = null;
  $('edName').value = '我的曲子 ' + (state.customSongs.length + 1);
  syncEditorSettingsFromUI();
  layoutEditor();
  drawEditor();
  $('editorCard').scrollIntoView({ behavior: 'smooth', block: 'start' });
  toast('已新建空白曲谱：在下方网格点击添加音符');
});

$('btnConnect').addEventListener('click', connectDevice);

$('volSlider').addEventListener('input', (e) => setVolume(parseInt(e.target.value, 10), true));

/* 键盘快捷键：空格 播放/暂停，Esc 停止 */
window.addEventListener('keydown', (e) => {
  if (e.target && ['INPUT', 'SELECT', 'TEXTAREA'].includes(e.target.tagName)) return;
  if (e.code === 'Space') { e.preventDefault(); $('btnPlay').click(); }
  else if (e.code === 'Escape') { $('btnStop').click(); }
});

window.addEventListener('resize', () => {
  layoutStage();
  layoutEditor();
  drawEditor();
});

/* 禁止触摸屏滚动干扰琴键 */
stageCanvas.style.touchAction = 'none';

/* ---------------- 启动 ---------------- */
function boot() {
  state.builtinSongs = buildBuiltinSongs();
  state.customSongs = loadCustomSongs();
  /* 把自定义曲目的 grid 转成可播放歌曲 */
  state.customSongs = state.customSongs.map(c => (c.grid && Array.isArray(c.grid.notes))
    ? c
    : (c.grid && Array.isArray(c.grid)
        ? Object.assign({}, c, { grid: c.grid })
        : c));
  /* 重新计算自定义歌曲（保证数据一致） */
  state.customSongs = state.customSongs.map(c => {
    if (Array.isArray(c.grid)) {
      const g = new Set(c.grid);
      const song = editorGridToSong(g, { id: c.id, name: c.name, bpm: c.bpm || 100, stepBeats: c.stepBeats || 0.5 });
      return Object.assign({}, c, { notes: song.notes, duration: song.duration, kind: 'custom', desc: '自定义 · ' + (c.bpm || 100) + ' BPM' });
    }
    return c;
  });

  syncEditorSettingsFromUI();
  layoutEditor();
  drawEditor();

  updateLedBar();
  $('volNum').textContent = state.volume;
  setVolume(state.volume, false);
  updateConnectionUI();

  if (!('serial' in navigator)) {
    $('btnConnect').title = '请使用 Chrome / Edge 浏览器以启用 Web Serial';
  }

  selectSong(state.builtinSongs[0]);
  layoutStage();
  requestAnimationFrame(frame);

  /* 可选：URL 加 ?autoplay=1 打开后自动播放当前曲目（方便演示/录屏） */
  try {
    const q = new URLSearchParams(location.search);
    if (q.get('autoplay') === '1') setTimeout(() => { startPlayback(); }, 200);
  } catch (e) { /* ignore */ }
}

boot();
