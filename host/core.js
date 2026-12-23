/*
 * core.js - 与界面无关的纯逻辑：音名/频率换算、内置曲库、网格->歌曲、MIDI 文件解析
 * 同时支持浏览器（全局函数）与 Node（module.exports，便于单元测试）
 */
'use strict';

const NOTE_BASE = { C: 0, D: 2, E: 4, F: 5, G: 7, A: 9, B: 11 };
const NAMES_SHARP = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];

function midiToName(m) {
  const pc = ((m % 12) + 12) % 12;
  const oct = Math.floor(m / 12) - 1;
  return NAMES_SHARP[pc] + oct;
}
function midiToFreq(m) { return 440 * Math.pow(2, (m - 69) / 12); }
function isBlack(m) { return [1, 3, 6, 8, 10].includes(((m % 12) + 12) % 12); }
function nameToMidi(s) {
  const mm = /^([A-G])([#b]?)(-?\d)$/.exec(String(s).trim());
  if (!mm) throw new Error('bad note ' + s);
  const v = NOTE_BASE[mm[1]] + (mm[2] === '#' ? 1 : mm[2] === 'b' ? -1 : 0);
  return 12 * (parseInt(mm[3], 10) + 1) + v;
}
function fmtTime(sec) {
  sec = Math.max(0, sec || 0);
  const m = Math.floor(sec / 60);
  const s = Math.floor(sec % 60);
  return m + ':' + String(s).padStart(2, '0');
}

/* ==========================================================================
 * 内置曲库
 * ========================================================================== */
function parseSeq(str, bpm, offsetBeats = 0, gate = 0.9) {
  const beat = 60 / bpm;
  const notes = [];
  let pos = offsetBeats;
  for (const tok of str.trim().split(/\s+/)) {
    if (!tok) continue;
    const parts = tok.split(':');
    const names = parts[0];
    const beats = parts[1] !== undefined ? parseFloat(parts[1]) : 1;
    if (names !== '-') {
      const dur = Math.max(0.05, beats * beat * gate);
      for (const nm of names.split('+')) {
        notes.push({ midi: nameToMidi(nm), start: pos * beat, dur });
      }
    }
    pos += beats;
  }
  return notes;
}

function makeSong(name, bpm, melody, chords = null, desc = '内置曲目') {
  let notes = parseSeq(melody, bpm, 0, 0.9);
  if (chords) notes = notes.concat(parseSeq(chords, bpm, 0, 0.97));
  notes.sort((a, b) => a.start - b.start || a.midi - b.midi);
  const duration = notes.reduce((mx, n) => Math.max(mx, n.start + n.dur), 0) + 0.35;
  return { id: 'b_' + name, kind: 'builtin', name, desc, notes, duration };
}

function buildBuiltinSongs() {
  const list = [];

  // 小星星（带左手和弦）
  list.push(makeSong(
    '小星星', 96,
    'C4:1 C4:1 G4:1 G4:1 A4:1 A4:1 G4:2 F4:1 F4:1 E4:1 E4:1 D4:1 D4:1 C4:2 ' +
    'G4:1 G4:1 F4:1 F4:1 E4:1 E4:1 D4:2 G4:1 G4:1 F4:1 F4:1 E4:1 E4:1 D4:2 ' +
    'C4:1 C4:1 G4:1 G4:1 A4:1 A4:1 G4:2 F4:1 F4:1 E4:1 E4:1 D4:1 D4:1 C4:2',
    'C3+E3+G3:4 C3+E3+G3:4 F3+A3+C4:4 C3+E3+G3:4 F3+A3+C4:4 C3+E3+G3:4 G3+B3+D4:4 C3+E3+G3:4 ' +
    'C3+E3+G3:4 C3+E3+G3:4 F3+A3+C4:4 C3+E3+G3:4',
    '经典入门曲 · 含和弦伴奏'
  ));

  // 欢乐颂
  list.push(makeSong(
    '欢乐颂', 112,
    'E4:1 E4:1 F4:1 G4:1 G4:1 F4:1 E4:1 D4:1 C4:1 C4:1 D4:1 E4:1 E4:1.5 D4:0.5 D4:2 ' +
    'E4:1 E4:1 F4:1 G4:1 G4:1 F4:1 E4:1 D4:1 C4:1 C4:1 D4:1 E4:1 D4:1.5 C4:0.5 C4:2',
    'C3+E3+G3:4 G3+B3+D4:4 C3+E3+G3:4 G3+B3+D4:4 C3+E3+G3:4 G3+B3+D4:4 C3+E3+G3:4 C3+E3+G3:4',
    '贝多芬 · 欢乐颂主题'
  ));

  // 生日快乐
  list.push(makeSong(
    '生日快乐', 108,
    'G4:0.5 G4:0.5 A4:1 G4:1 C5:1 B4:2 ' +
    'G4:0.5 G4:0.5 A4:1 G4:1 D5:1 C5:2 ' +
    'G4:0.5 G4:0.5 G5:1 E5:1 C5:1 D5:1 C5:2 ' +
    'F5:0.5 F5:0.5 E5:1 C5:1 D5:1 C5:2',
    null, '3/4 拍圆舞曲感觉'
  ));

  // 铃儿响叮当
  list.push(makeSong(
    '铃儿响叮当', 126,
    'E4:1 E4:1 E4:2 E4:1 E4:1 E4:2 E4:1 G4:1 C4:1.5 D4:0.5 E4:4 ' +
    'F4:1 F4:1 F4:1.5 F4:0.5 F4:1 E4:1 E4:1 E4:0.5 E4:0.5 E4:1 D4:1 D4:1 E4:1 D4:2 G4:2',
    null, 'Jingle Bells'
  ));

  // 超级马里奥（主题旋律简化版）
  list.push(makeSong(
    '超级马里奥', 150,
    'E5:0.5 E5:0.5 -:0.5 E5:0.5 -:0.5 C5:0.5 E5:0.5 G5:1 -:0.5 G4:1 -:1 ' +
    'C5:0.75 G4:0.75 E4:0.75 -:0.25 A4:0.5 B4:0.5 Bb4:0.5 A4:0.5 ' +
    'G4:0.5 E5:0.5 G5:0.5 A5:0.5 F5:0.5 G5:0.5 E5:0.5 C5:0.5 D5:0.5 B4:1 -:1',
    null, '游戏音乐 · 八分音符密集'
  ));

  // 两只老虎
  list.push(makeSong(
    '两只老虎', 112,
    'C4:1 D4:1 E4:1 C4:1 C4:1 D4:1 E4:1 C4:1 ' +
    'E4:1 F4:1 G4:2 E4:1 F4:1 G4:2 ' +
    'G4:0.5 A4:0.5 G4:0.5 F4:0.5 E4:1 C4:1 G4:0.5 A4:0.5 G4:0.5 F4:0.5 E4:1 C4:1 ' +
    'C4:1 G3:1 C4:2 C4:1 G3:1 C4:2',
    null, '轮唱儿歌'
  ));

  return list;
}

/* 把自定义编辑器里的网格数据转成歌曲 */
function editorGridToSong(grid, meta) {
  const stepDur = (60 / meta.bpm) * meta.stepBeats;
  const notes = [];
  grid.forEach((key) => {
    const [rowStr, midiStr] = key.split(':');
    const row = parseInt(rowStr, 10), midi = parseInt(midiStr, 10);
    notes.push({ midi, start: row * stepDur, dur: Math.max(0.05, stepDur * 0.94) });
  });
  notes.sort((a, b) => a.start - b.start || a.midi - b.midi);
  const duration = notes.length ? notes.reduce((mx, n) => Math.max(mx, n.start + n.dur), 0) + 0.35 : 4;
  return { id: meta.id, kind: 'custom', name: meta.name, desc: '自定义 · ' + meta.bpm + ' BPM', notes, duration };
}

/* ==========================================================================
 * MIDI 文件解析（SMF format 0/1）
 * ========================================================================== */
function parseMidiFile(arrayBuffer) {
  const dv = new DataView(arrayBuffer);
  let pos = 0;
  const u8 = () => dv.getUint8(pos++);
  const u16 = () => { const v = dv.getUint16(pos); pos += 2; return v; };
  const u32 = () => { const v = dv.getUint32(pos); pos += 4; return v; };
  const str4 = () => String.fromCharCode(u8(), u8(), u8(), u8());
  const vlq = () => { let v = 0, b; do { b = u8(); v = (v << 7) | (b & 0x7f); } while (b & 0x80); return v; };

  if (pos + 4 > dv.byteLength || str4() !== 'MThd') throw new Error('不是标准 MIDI 文件 (缺少 MThd)');
  const hlen = u32();
  const format = u16();
  const ntracks = u16();
  const division = u16();
  pos += Math.max(0, hlen - 6);
  if (division & 0x8000) throw new Error('暂不支持 SMPTE 时间格式的 MIDI');

  const tracks = [];
  const tempos = [{ tick: 0, us: 500000 }];

  for (let t = 0; t < ntracks && pos + 8 <= dv.byteLength; t++) {
    const id = str4();
    const len = u32();
    const end = Math.min(dv.byteLength, pos + len);
    if (id !== 'MTrk') { pos = end; continue; }
    let tick = 0, running = 0;
    const evts = [];
    while (pos < end) {
      tick += vlq();
      let b = dv.getUint8(pos);
      if (b & 0x80) {
        pos++;
        if (b < 0xF0) running = b; else running = 0;
      } else {
        b = running;
        if (!b) { pos++; continue; }
      }
      if (b === 0xFF) {
        const type = u8();
        const l = vlq();
        if (type === 0x51 && l === 3) {
          const us = (u8() << 16) | (u8() << 8) | u8();
          tempos.push({ tick, us });
        } else {
          pos += l;
        }
      } else if (b === 0xF0 || b === 0xF7) {
        const l = vlq();
        pos += l;
      } else {
        const hi = b & 0xF0, ch = b & 0x0F;
        if (hi === 0xC0 || hi === 0xD0) {
          pos += 1;
        } else {
          const d1 = dv.getUint8(pos), d2 = dv.getUint8(pos + 1);
          pos += 2;
          if (hi === 0x90 && d2 > 0) evts.push({ tick, on: true, ch, pitch: d1, vel: d2 });
          else if (hi === 0x80 || (hi === 0x90 && d2 === 0)) evts.push({ tick, on: false, ch, pitch: d1 });
        }
      }
    }
    pos = end;
    tracks.push(evts);
  }

  /* tempo map */
  tempos.sort((a, b) => a.tick - b.tick);
  const tm = [];
  for (const x of tempos) {
    if (tm.length && tm[tm.length - 1].tick === x.tick) tm[tm.length - 1] = x;
    else tm.push(x);
  }
  const tt = [], ts = [], tu = [];
  {
    let lastTick = 0, sec = 0, prevUs = 500000;
    for (const x of tm) {
      sec += ((x.tick - lastTick) / division) * (prevUs / 1e6);
      tt.push(x.tick); ts.push(sec); tu.push(x.us);
      lastTick = x.tick; prevUs = x.us;
    }
  }
  function tickToSec(tick) {
    let lo = 0, hi = tt.length - 1, ans = 0;
    while (lo <= hi) {
      const mid = (lo + hi) >> 1;
      if (tt[mid] <= tick) { ans = mid; lo = mid + 1; } else hi = mid - 1;
    }
    return ts[ans] + ((tick - tt[ans]) / division) * (tu[ans] / 1e6);
  }

  const notes = [];
  const open = new Map();   // "ch:pitch" -> array of {tick, vel}
  for (const evts of tracks) {
    for (const e of evts) {
      if (e.pitch === undefined) continue;
      const key = e.ch + ':' + e.pitch;
      if (e.on) {
        if (!open.has(key)) open.set(key, []);
        open.get(key).push({ tick: e.tick, vel: e.vel });
      } else {
        const arr = open.get(key);
        if (arr && arr.length) {
          const st = arr.shift();
          const start = tickToSec(st.tick);
          const end = tickToSec(e.tick);
          notes.push({ midi: e.pitch, start, dur: Math.max(0.04, end - start), vel: st.vel });
        }
      }
    }
  }
  notes.sort((a, b) => a.start - b.start || a.midi - b.midi);
  if (!notes.length) throw new Error('MIDI 中没有可用的音符');
  const duration = notes.reduce((mx, n) => Math.max(mx, n.start + n.dur), 0) + 0.35;
  return { notes, duration };
}

if (typeof module !== 'undefined' && module.exports) {
  module.exports = {
    midiToName, midiToFreq, isBlack, nameToMidi, fmtTime, parseSeq, makeSong,
    buildBuiltinSongs, editorGridToSong, parseMidiFile,
  };
}
