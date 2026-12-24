#!/usr/bin/env python3
"""Derive 32-bit -> 64-bit struct layout maps for the port's 64-bit loaders.

The game's file-overlay structs (model nodes and rodata records, setup records,
the bg room and portal tables) declare real pointer members, so a 64-bit build
lays them out differently from the N64 image the ROM files carry (the 32-bit
build's layout IS the N64 layout, which is what every romfile_*.c pass
produces). The 64-bit loaders therefore copy each such record into a host-layout
block (docs/port/sdl3-x64-migration.md section 1.6), field by field.

Rather than transcribe ~60 struct layouts by hand, this script derives them
from the compiler: it builds a probe TU that instantiates every listed struct
at -m32 and at -m64 with -g, reads both DWARF trees (readelf) and maps every
byte of the 32-bit record to its 64-bit offset. A pointer member maps its 4
bytes to the low half of the 8-byte slot (the loaders zero the block first, so
the value zero-extends, which is what pinning below 2 GB needs). Padding is not
copied. Unions: every alternative is mapped; a byte two alternatives would send
to different places is reported and keeps the first.

Output: port/generated/layout64.h (committed; regenerate after editing any of
the listed structs in src/bondtypes.h or src/game/bg.h):

    python3 scripts/port/gen_layout64.py [--cc gcc] [--out port/generated/layout64.h]
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from _binutils import open_if_changed  # noqa: E402

STRUCTS = [
    # model files (romfile_model.c)
    "ModelNode", "ModelRoData_Child",
    "ModelRoData_HeaderRecord", "ModelRoData_GroupRecord", "ModelRoData_DisplayListRecord",
    "ModelRoData_Op05Record", "ModelRoData_Op06Record", "ModelRoData_Op07Record",
    "ModelRoData_LODRecord", "ModelRoData_BSPRecord", "ModelRoData_BoundingBoxRecord",
    "ModelRoData_Op11Record", "ModelRoData_GunfireRecord", "ModelRoData_ShadowRecord",
    "ModelRoData_Op14Record", "ModelRoData_InterlinkageRecord", "ModelNode_Op16Record",
    "ModelRoData_Op17Record", "ModelRoData_SwitchRecord", "ModelRoData_GroupSimpleRecord",
    "ModelRoData_DisplayListPrimaryRecord", "ModelRoData_HeadPlaceholderRecord",
    "ModelRoData_DisplayList_CollisionRecord",
    # setup files (romfile_setup.c)
    "stagesetup", "PadRecord", "BoundPadRecord", "waypoint", "waygroup", "PathRecord",
    "AIListRecord", "pname", "SetupIntroCamera",
    "GuardRecord", "DoorRecord", "ObjectRecord", "KeyRecord", "CCTVRecord", "AmmoCrateRecord",
    "WeaponObjRecord", "MonitorObjRecord", "MultiMonitorObjRecord", "AutogunRecord",
    "LinkRecord", "HatRecord", "SafeObjectRecord", "MultiAmmoCrateRecord", "BodyArmourRecord",
    "TagObjectRecord", "RenameObjectRecord", "MissionObjectiveRecord", "PhotographObjectRecord",
    "LockDoorRecord", "VehichleRecord", "AircraftRecord", "TankRecord", "GlassRecord",
    "SafeRecord", "TintedGlassRecord",
    # bg files (romfile_bg.c)
    "bg_room_data", "bg_portal_data_entry",
]

CFLAGS = ("-g -O0 -w -DVERSION_US -DLANG_US -DREFRESH_NTSC -DLEFTOVERDEBUG -DLEFTOVERSPECTRUM "
          "-DBUGFIX_R0 -DNONMATCHING -DAVOID_UB -D_LANGUAGE_C -DGE_VIDEO=1 "
          "-I. -Iinclude -Iinclude/ultra64 -Iinclude/PR -Isrc -Isrc/game -Isrc/inflate "
          "-Iport/include -Isrc/libultra -std=gnu11 -fms-extensions -fcommon -funsigned-char").split()


class Die:
    __slots__ = ("off", "tag", "attrs", "children", "parent")

    def __init__(self, off, tag, parent):
        self.off, self.tag, self.attrs, self.children, self.parent = off, tag, {}, [], parent


DIE_RE = re.compile(r"^ <(\d+)><([0-9a-f]+)>: Abbrev Number: (\d+)(?: \((\w+)\))?")
ATTR_RE = re.compile(r"^    <[0-9a-f]+>\s+(DW_AT_\w+)\s*:\s*(.*)$")


def parse_dwarf(path):
    """readelf --debug-dump=info -> {offset: Die}"""
    out = subprocess.run(["readelf", "--debug-dump=info", path], check=True,
                         capture_output=True, text=True).stdout
    dies = {}
    stack = []
    cur = None
    for line in out.splitlines():
        m = DIE_RE.match(line)
        if m:
            depth, off, abbrev, tag = int(m.group(1)), int(m.group(2), 16), int(m.group(3)), m.group(4)
            if abbrev == 0:
                cur = None
                while len(stack) > depth:
                    stack.pop()
                continue
            while len(stack) > depth:
                stack.pop()
            parent = stack[-1] if stack else None
            cur = Die(off, tag, parent)
            if parent is not None:
                parent.children.append(cur)
            dies[off] = cur
            stack.append(cur)
            continue
        m = ATTR_RE.match(line)
        if m and cur is not None:
            name, val = m.group(1), m.group(2).strip()
            cur.attrs[name] = val
    return dies


def attr_int(die, name, default=None):
    v = die.attrs.get(name)
    if v is None:
        return default
    v = v.split()[0]
    if v.startswith("<0x"):
        return int(v[3:-1], 16)
    try:
        return int(v, 0)
    except ValueError:
        return default


def attr_name(die):
    v = die.attrs.get("DW_AT_name")
    if v is None:
        return None
    if "): " in v:
        v = v.split("): ", 1)[1]
    return v.strip()


def type_of(dies, die):
    t = attr_int(die, "DW_AT_type")
    return dies.get(t) if t is not None else None


def strip(dies, die):
    while die is not None and die.tag in ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type"):
        die = type_of(dies, die)
    return die


def byte_size(dies, die):
    die = strip(dies, die)
    if die is None:
        return 0
    if die.tag == "DW_TAG_array_type":
        n = 1
        for c in die.children:
            if c.tag == "DW_TAG_subrange_type":
                cnt = attr_int(c, "DW_AT_count")
                if cnt is None:
                    ub = attr_int(c, "DW_AT_upper_bound")
                    cnt = ub + 1 if ub is not None else 0
                n *= cnt
        return n * byte_size(dies, type_of(dies, die))
    return attr_int(die, "DW_AT_byte_size", 0)


def leaves(dies, die, base, path, out, depth=0):
    """append (path, offset, size, kind) for every scalar byte-run of the type"""
    die = strip(dies, die)
    if die is None or depth > 16:
        return
    tag = die.tag
    if tag in ("DW_TAG_base_type", "DW_TAG_enumeration_type"):
        out.append((path, base, attr_int(die, "DW_AT_byte_size", 0), "s"))
    elif tag == "DW_TAG_pointer_type":
        out.append((path, base, attr_int(die, "DW_AT_byte_size", 0), "p"))
    elif tag == "DW_TAG_array_type":
        elem = type_of(dies, die)
        esz = byte_size(dies, elem)
        dims = []
        for c in die.children:
            if c.tag == "DW_TAG_subrange_type":
                cnt = attr_int(c, "DW_AT_count")
                if cnt is None:
                    ub = attr_int(c, "DW_AT_upper_bound")
                    cnt = ub + 1 if ub is not None else 0
                dims.append(cnt)
        n = 1
        for d in dims:
            n *= d
        for i in range(n):
            leaves(dies, elem, base + i * esz, "%s[%d]" % (path, i), out, depth + 1)
    elif tag in ("DW_TAG_structure_type", "DW_TAG_union_type"):
        idx = 0
        for m in die.children:
            if m.tag != "DW_TAG_member":
                continue
            nm = attr_name(m) or ("<anon%d>" % idx)
            idx += 1
            mt = type_of(dies, m)
            bits = attr_int(m, "DW_AT_bit_size")
            if bits is not None:
                # a bit-field: map its whole storage unit (the base type's
                # size at the unit-aligned offset); the unit is copied as is
                st = strip(dies, mt)
                usz = attr_int(st, "DW_AT_byte_size", 4)
                boff = attr_int(m, "DW_AT_data_bit_offset")
                if boff is None:
                    loc = attr_int(m, "DW_AT_data_member_location", 0)
                    bo = attr_int(m, "DW_AT_bit_offset", 0)
                    boff = loc * 8 + (usz * 8 - bo - bits)
                unit = (boff // (usz * 8)) * usz
                out.append((path + "." + nm + "(bits)", base + unit, usz, "s"))
                continue
            loc = attr_int(m, "DW_AT_data_member_location", 0)
            leaves(dies, mt, base + loc, path + "." + nm, out, depth + 1)
    else:
        sys.exit("unhandled DWARF tag %s at %s" % (tag, path))


def find_struct(dies, name):
    for d in dies.values():
        if d.tag in ("DW_TAG_structure_type", "DW_TAG_union_type") and attr_name(d) == name \
                and "DW_AT_declaration" not in d.attrs:
            return d
    # typedef'd anonymous struct
    for d in dies.values():
        if d.tag == "DW_TAG_typedef" and attr_name(d) == name:
            t = strip(dies, d)
            if t is not None and t.tag in ("DW_TAG_structure_type", "DW_TAG_union_type"):
                return t
    sys.exit("struct %s not found in DWARF" % name)


def build_map(name, d32, d64, warn):
    s32 = find_struct(d32, name)
    s64 = find_struct(d64, name)
    size32 = attr_int(s32, "DW_AT_byte_size", 0)
    size64 = attr_int(s64, "DW_AT_byte_size", 0)
    l32, l64 = [], []
    leaves(d32, s32, 0, name, l32)
    leaves(d64, s64, 0, name, l64)
    if [x[0] for x in l32] != [x[0] for x in l64]:
        sys.exit("%s: member lists differ between -m32 and -m64" % name)
    bmap = {}
    for (p, o32, sz32, k), (_, o64, sz64, _) in zip(l32, l64):
        n = min(sz32, sz64)
        if k == "p" and (sz32 != 4 or sz64 != 8):
            sys.exit("%s: pointer %s is %d/%d bytes" % (name, p, sz32, sz64))
        if k == "s" and sz32 != sz64:
            sys.exit("%s: scalar %s is %d/%d bytes" % (name, p, sz32, sz64))
        for i in range(n):
            src, dst = o32 + i, o64 + i
            if src in bmap and bmap[src] != dst:
                warn.append("%s: byte %d (%s) already mapped to %d, alternative wants %d - keeping the first"
                            % (name, src, p, bmap[src], dst))
                continue
            bmap[src] = dst
    spans = []
    for src in sorted(bmap):
        dst = bmap[src]
        if spans and spans[-1][0] + spans[-1][2] == src and spans[-1][1] + spans[-1][2] == dst:
            spans[-1][2] += 1
        else:
            spans.append([src, dst, 1])
    return size32, size64, spans


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="gcc")
    ap.add_argument("--out", default="port/generated/layout64.h")
    args = ap.parse_args()
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    os.chdir(root)
    with tempfile.TemporaryDirectory() as td:
        probe = os.path.join(td, "probe.c")
        with open(probe, "w") as f:
            f.write("#include <ultra64.h>\n#include \"bondtypes.h\"\n#include \"bg.h\"\n")
            for i, s in enumerate(STRUCTS):
                f.write("%s v%d;\n" % (s, i))
        objs = {}
        for bits in (32, 64):
            o = os.path.join(td, "probe%d.o" % bits)
            subprocess.run([args.cc, "-m%d" % bits] + CFLAGS + ["-c", probe, "-o", o], check=True)
            objs[bits] = parse_dwarf(o)
    warn = []
    maps = [(s, build_map(s, objs[32], objs[64], warn)) for s in STRUCTS]
    for w in warn:
        print("warning: " + w, file=sys.stderr)
    with open_if_changed(args.out) as f:
        f.write("/* GENERATED by scripts/port/gen_layout64.py - do not edit.\n"
                " * 32-bit (= N64 image) to 64-bit host layout maps for the file-overlay structs,\n"
                " * derived from the compiler's DWARF at -m32 and -m64. Each span copies len bytes\n"
                " * from off32 of the N64-layout record to off64 of the zeroed host record; a\n"
                " * pointer's 4 bytes land in the low half of its 8-byte slot (zero-extension,\n"
                " * which pinning below 2 GB makes exact). Used by the romfile_*.c 64-bit passes. */\n"
                "#ifndef PORT_LAYOUT64_H\n#define PORT_LAYOUT64_H\n"
                "struct portLayoutSpan { unsigned short off32, off64, len; };\n"
                "struct portLayout { const char *name; unsigned short size32, size64, nspans; "
                "const struct portLayoutSpan *spans; };\n")
        for s, (size32, size64, spans) in maps:
            f.write("static const struct portLayoutSpan kSpans_%s[] = {" % s)
            f.write(", ".join("{%d,%d,%d}" % tuple(sp) for sp in spans))
            f.write("};\n")
            f.write("static const struct portLayout kLayout_%s = { \"%s\", %d, %d, %d, kSpans_%s };\n"
                    % (s, s, size32, size64, len(spans), s))
        f.write("#endif\n")
    print("%s: %d structs" % (args.out, len(maps)))


if __name__ == "__main__":
    main()
