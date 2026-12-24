#!/usr/bin/env python3
"""Soft reset range table (docs/port/soft-reset.md).

Reads the linker map of ge.exe and writes ge.snap next to it: every .data /
.bss / COMMON input section that belongs to the GAME (src/**, assets/** and
the generated asset objects) - the globals a soft reset restores to their
boot values. Port objects (port/src, the renderer), the CRT and libraries are
left out: their state (window, GL, audio, input, settings) must survive.
port/src/menu_*.c, harness_*.c and game_*.c are game code and count as GAME.

The map names archive members by basename only ("objects.a(bg.c.obj)"), so an
object is classified by its basename against the source tree; a basename that
exists on both sides, or on neither, is reported and the table is NOT written
(soft reset then reports itself unavailable and the relaunch is used).

ge.snap is text:
    gesnap 1
    stamp <PE TimeDateStamp, hex>
    size <exe file size>
    r <start hex> <size hex> <object>     (one per merged range)

Usage: gen_softreset_ranges.py <ge.map> <ge.exe> <repo root> <out ge.snap>
"""
import os
import re
import struct
import sys

SECTIONS = ('.data', '.bss', 'COMMON')
# input section names that count as data: .data, .data$*, .bss, .bss$*, COMMON
SEC_RE = re.compile(r'^ (\.data(\$\S*)?|\.bss(\$\S*)?|COMMON)\s*(.*)$')
# Game code that lives under port/src: the menus, harnesses and game-side
# subsystems moved out of src/game (front.c, options.c, propobj.c ...). Their
# statics pair with game data a soft reset restores (a "done" latch beside
# the table it patched, a launch harness's state), so they are restored too.
GAME_IN_PORT_RE = re.compile(r'^(menu|harness|game)_[A-Za-z0-9_]+\.c$')
ADDR_RE = re.compile(r'^\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(\S.*)$')


def obj_basename(ref):
    m = re.search(r'\(([^)]+)\)\s*$', ref)   # objects.a(bg.c.obj)
    name = m.group(1) if m else os.path.basename(ref.strip())
    return name


def source_sets(root):
    game, port = set(), set()
    for top in ('src', 'assets'):
        for dp, _, files in os.walk(os.path.join(root, top)):
            for f in files:
                if f.endswith(('.c', '.s', '.S')):
                    game.add(f)
    for dp, _, files in os.walk(os.path.join(root, 'port')):
        for f in files:
            if f.endswith(('.c', '.cpp', '.s', '.S')):
                if GAME_IN_PORT_RE.match(f) and os.path.basename(dp) == 'src':
                    game.add(f)
                else:
                    port.add(f)
    return game, port


def classify(obj, game, port):
    """'game' / 'port' / 'sys' (CRT, libs) / 'unknown' / 'both'"""
    if '/usr/' in obj or obj.endswith('.o') and not obj.endswith('.c.o'):
        return 'sys'
    base = obj_basename(obj)
    if 'CMakeFiles' in obj and base.endswith('.o') and not re.search(r'\.(c|cpp|s|S)\.o$', base):
        return 'game'   # the asset manifest's objcopy'd objects (CarmourguardZ.o ...)
    for ext in ('.obj', '.o'):
        if base.endswith(ext):
            base = base[: -len(ext)]
    if base.startswith('lib') and '.a(' in obj and 'CMakeFiles' not in obj:
        return 'sys'
    if 'CMakeFiles' not in obj and '/' in obj:
        return 'sys'
    g = base in game
    p = base in port
    if g and p:
        return 'both'
    if g:
        return 'game'
    if p:
        return 'port'
    return 'unknown'


def pe_stamp(exe):
    with open(exe, 'rb') as f:
        data = f.read(4096)
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        raise SystemExit('not a PE file: ' + exe)
    return struct.unpack_from('<I', data, pe + 8)[0]


def main():
    mapf, exe, root, out = sys.argv[1:5]
    game, port = source_sets(root)
    ranges = []          # (start, size, obj)
    seen = {}            # obj -> class
    pending = None       # a long section name whose numbers are on the next line
    in_data = False
    with open(mapf, encoding='utf-8', errors='replace') as f:
        for line in f:
            line = line.rstrip('\n')
            if re.match(r'^\.(data|bss)\s', line):
                in_data = True
                continue
            if re.match(r'^\.\w', line):      # any other output section ends it
                in_data = False
                pending = None
                continue
            if not in_data:
                continue
            m = SEC_RE.match(line)
            if m:
                rest = m.group(4)
                am = re.match(r'(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(\S.*)$', rest)
                if am:
                    ranges.append((int(am.group(1), 16), int(am.group(2), 16), am.group(3)))
                    pending = None
                elif rest.strip() == '':
                    pending = True
                continue
            if pending:
                am = ADDR_RE.match(line)
                if am:
                    ranges.append((int(am.group(1), 16), int(am.group(2), 16), am.group(3)))
                pending = None

    keep = []
    others = []          # every non-game section: a merge may never cover one
    bad = []
    for start, size, obj in ranges:
        if size == 0:
            continue
        c = classify(obj, game, port)
        seen[obj] = c
        if c == 'game':
            keep.append((start, size, obj))
        else:
            others.append((start, start + size))
            if c in ('unknown', 'both'):
                bad.append((c, obj, start, size))

    if bad:
        for c, obj, start, size in bad:
            print('gen_softreset_ranges: %s object %s (0x%x, 0x%x bytes)' % (c, obj, start, size))
        print('gen_softreset_ranges: %d unclassified section(s) - ge.snap NOT written' % len(bad))
        if os.path.exists(out):
            os.remove(out)
        return 1

    keep.sort()
    others.sort()

    def gap_is_free(lo, hi):
        """no port / library section overlaps [lo, hi)"""
        for s, e in others:
            if s >= hi:
                break
            if e > lo:
                return False
        return True

    merged = []
    for start, size, obj in keep:
        if merged:
            s0, n0, o0 = merged[-1]
            end0 = s0 + n0
            # adjacent, or only alignment fill between (no foreign section in it)
            if start <= end0 or (start - end0 <= 0x40 and gap_is_free(end0, start)):
                merged[-1] = (s0, max(end0, start + size) - s0, o0)
                continue
        merged.append((start, size, obj_basename(obj)))

    total = sum(n for _, n, _ in merged)
    with open(out, 'w') as f:
        f.write('gesnap 1\n')
        f.write('stamp %08x\n' % pe_stamp(exe))
        f.write('size %d\n' % os.path.getsize(exe))
        for start, size, obj in merged:
            f.write('r %08x %x %s\n' % (start, size, obj))
    print('gen_softreset_ranges: %d range(s), %d bytes, from %d game section(s) -> %s'
          % (len(merged), total, len(keep), out))
    return 0


if __name__ == '__main__':
    sys.exit(main())
