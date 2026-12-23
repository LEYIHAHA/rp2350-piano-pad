# -*- coding: utf-8 -*-
"""Generate a couple of demo .mid files (format 1, melody + chord track) for testing MIDI import."""
import os, struct

NOTE_BASE = {'C': 0, 'D': 2, 'E': 4, 'F': 5, 'G': 7, 'A': 9, 'B': 11}

def n2m(name):
    name = name.strip()
    base = NOTE_BASE[name[0]]
    rest = name[1:]
    if rest[0] == '#':
        base += 1; rest = rest[1:]
    elif rest[0] == 'b':
        base -= 1; rest = rest[1:]
    return 12 * (int(rest) + 1) + base

def seq_to_events(s, bpm, div=480):
    """Returns list of (tick, on, midi) for a 'C4:1 E4:0.5 ...' string."""
    beat_ticks = div
    ev = []
    pos = 0.0
    for tok in s.split():
        nm, b = tok.split(':')
        beats = float(b)
        if nm != '-':
            on_tick = int(round(pos * beat_ticks))
            off_tick = int(round((pos + beats) * beat_ticks)) - 10
            for part in nm.split('+'):
                ev.append((on_tick, True, n2m(part)))
                ev.append((off_tick, False, n2m(part)))
        pos += beats
    return ev

def vlq(v):
    out = [v & 0x7F]
    v >>= 7
    while v:
        out.append((v & 0x7F) | 0x80)
        v >>= 7
    return bytes(reversed(out))

def track_bytes(events, channel, tempo_us=None):
    """events: sorted list of (tick, kind, midi)"""
    data = bytearray()
    last_tick = 0
    if tempo_us is not None:
        data += vlq(0) + b'\xFF\x51\x03' + struct.pack('>I', tempo_us)[1:]
    for tick, on, midi in sorted(events, key=lambda e: (e[0], e[1])):
        dt = tick - last_tick
        last_tick = tick
        data += vlq(dt)
        status = (0x90 if on else 0x80) | channel
        vel = 96 if on else 0
        data += bytes([status, midi, vel])
    data += vlq(240) + b'\xFF\x2F\x00'
    return b'MTrk' + struct.pack('>I', len(data)) + bytes(data)

def write_midi(path, bpm, melody, chords=None):
    div = 480
    tempo = int(round(60000000 / bpm))
    tracks = [track_bytes(seq_to_events(melody, bpm), 0, tempo)]
    if chords:
        tracks.append(track_bytes(seq_to_events(chords, bpm), 1))
    header = b'MThd' + struct.pack('>IHHH', 6, 1, len(tracks), div)
    with open(path, 'wb') as f:
        f.write(header + b''.join(tracks))
    print('wrote', path, os.path.getsize(path), 'bytes')

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'host', 'samples')
os.makedirs(out, exist_ok=True)

write_midi(os.path.join(out, 'xiaoxingxing.mid'), 96,
    'C4:1 C4:1 G4:1 G4:1 A4:1 A4:1 G4:2 F4:1 F4:1 E4:1 E4:1 D4:1 D4:1 C4:2 '
    'G4:1 G4:1 F4:1 F4:1 E4:1 E4:1 D4:2 G4:1 G4:1 F4:1 F4:1 E4:1 E4:1 D4:2 '
    'C4:1 C4:1 G4:1 G4:1 A4:1 A4:1 G4:2 F4:1 F4:1 E4:1 E4:1 D4:1 D4:1 C4:2',
    'C3+E3+G3:4 C3+E3+G3:4 F3+A3+C4:4 C3+E3+G3:4 F3+A3+C4:4 C3+E3+G3:4 G3+B3+D4:4 C3+E3+G3:4 '
    'C3+E3+G3:4 C3+E3+G3:4 F3+A3+C4:4 C3+E3+G3:4')

write_midi(os.path.join(out, 'huanlesong.mid'), 112,
    'E4:1 E4:1 F4:1 G4:1 G4:1 F4:1 E4:1 D4:1 C4:1 C4:1 D4:1 E4:1 E4:1.5 D4:0.5 D4:2 '
    'E4:1 E4:1 F4:1 G4:1 G4:1 F4:1 E4:1 D4:1 C4:1 C4:1 D4:1 E4:1 D4:1.5 C4:0.5 C4:2',
    'C3+E3+G3:4 G3+B3+D4:4 C3+E3+G3:4 G3+B3+D4:4 C3+E3+G3:4 G3+B3+D4:4 C3+E3+G3:4 C3+E3+G3:4')
