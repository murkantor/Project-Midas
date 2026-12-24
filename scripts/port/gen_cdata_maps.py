#!/usr/bin/env python3
"""gen_cdata_maps.py - field maps for the ROM's compiled data tables (romdata_cdata.c).

The cart's data segment ("21990" cdata) holds every compiled table the game reaches by
a fixed symbol address - MP weapon sets, level info, damage / explosion types, ... A
mod edits those in the ROM; port/src/romdata_tables.c serves the ROM's copy over the
compiled table at boot, scalar by scalar, leaving host pointers alone. This script
writes the per-table FIELD MAPS it needs, from the DWARF of the Debug objects, so no
struct offset is ever typed by hand (a wrong 4-byte shift is a week - romdata.md).

    python3 scripts/port/gen_cdata_maps.py [--build build_win32] [--build64 build_win]
                                           [--out port/generated/cdata_tables.h]

Run from WSL after a Debug build of BOTH widths (needs i686-/x86_64-w64-mingw32-objdump
for the PE objects, or objdump for Linux ones; --objdump overrides). The TABLES list
below is the serve list: (object, symbol, N64 address, description). Add a line, re-run,
rebuild.

TWO LAYOUTS. The 32-bit (--build) objects give the N64 layout: i686 and IDO agree for
every 4/2/1-byte-typed struct, so their offsets / sizes are the CART's. The 64-bit
(--build64) objects give the x64 HOST layout, where every pointer is 8 bytes and moves
what follows it. Each scalar is matched between the two by its member path; the header
carries both, the host one as CDATA_HOST(i686, x64) (romdata_cdata.h picks by width),
so one generated file serves both builds.

For every table it emits the element size and count the HOST array really has (so the
runtime never writes past it), and a map of every scalar in one element: base types and
enums by (N64 offset, width, host offset), nested structs / arrays flattened, unions by
their widest first member, POINTERS SKIPPED (they keep the compiled host value; listed
separately in cdataptrs_<map> for the hand-written sites that re-point them). An 8-byte
scalar is refused (IDO aligns f64 to 8, i686 to 4 - the layouts would differ). Each N64
address is cross-checked against the //D: comment above the symbol's definition.
"""
import argparse
import glob
import os
import re
import subprocess
import sys
from _binutils import open_if_changed  # noqa: E402

# (object basename under src/game, symbol, N64 RAM address, description)
TABLES = [
    # multiplayer weapon sets (mp_weapon.c) - the classic mod edit
    ("mp_weapon", "mp_weapon_set_slaps",     0x80048670, "MP weapon set: Slappers Only"),
    ("mp_weapon", "mp_weapon_set_pistols",   0x80048730, "MP weapon set: Pistols"),
    ("mp_weapon", "mp_weapon_set_knife",     0x800487F0, "MP weapon set: Throwing Knives"),
    ("mp_weapon", "mp_weapon_set_auto",      0x800488B0, "MP weapon set: Automatics"),
    ("mp_weapon", "mp_weapon_set_power",     0x80048970, "MP weapon set: Power Weapons"),
    ("mp_weapon", "mp_weapon_set_sniper",    0x80048A30, "MP weapon set: Sniper Rifles"),
    ("mp_weapon", "mp_weapon_set_grenade",   0x80048AF0, "MP weapon set: Grenades"),
    ("mp_weapon", "mp_weapon_set_remote_m",  0x80048BB0, "MP weapon set: Remote Mines"),
    ("mp_weapon", "mp_weapon_set_glaunch",   0x80048C70, "MP weapon set: Grenade Launchers"),
    ("mp_weapon", "mp_weapon_set_timed_m",   0x80048D30, "MP weapon set: Timed Mines"),
    ("mp_weapon", "mp_weapon_set_prox_m",    0x80048DF0, "MP weapon set: Proximity Mines"),
    ("mp_weapon", "mp_weapon_set_rockets",   0x80048EB0, "MP weapon set: Rockets"),
    ("mp_weapon", "mp_weapon_set_lasers",    0x80048F70, "MP weapon set: Lasers"),
    ("mp_weapon", "mp_weapon_set_golden",    0x80049030, "MP weapon set: Golden Gun"),
    ("mp_weapon", "mp_weapon_set_text_table", 0x800490F0, "MP weapon set names (text ids; the set pointers stay)"),
    # level info: scale / visibility per level (bg.c; the two filename pointers stay)
    # 38 cart rows: the PC array is PORT_LEVELS_CAP long for a cart's longer
    # list (romdata_tables.c cdataServeShortLevels serves that one)
    ("bg",        "levelinfotable",          0x8004448C, "level info (scale, visibility)", 38),
    # damage / flash types, intro anim table (bondview.c)
    ("bondview",  "g_DamageTypes",           0x80036634, "damage types (screen flash)"),
    ("bondview",  "stage_intro_anim_table",  0x80036518, "stage intro animation table"),
    # explosions (explosion.c) and per-prop explosion details (pobjdata.c)
    ("explosion", "g_SmokeTypes",            0x8004017C, "smoke types"),
    ("explosion", "g_ImpactTypes",           0x8004080C, "explosion types"),
    ("pobjdata",  "object_explosion_details", 0x8003B224, "per-prop explosion details"),
    # character head/hat offsets (cobjdata.c)
    ("cobjdata",  "headHat_array_8003E464",  0x8003E464, "head/hat offsets"),
    # the model records themselves (the header / filename pointers stay): a mod
    # that gives a body its own head flips hasHead, and makeonebody then must
    # not attach one (RickrollEye: 28 of 81 character records changed)
    ("cobjdata",  "c_item_entries",          0x8003DE10, "character records (scale, pov, isMale, hasHead)"),
    ("pobjdata",  "PitemZ_entries",          0x8003A228, "prop records (scale)"),
    # the random body / head pools (chr.c; -1 terminated - romdata_tables.c keeps
    # the host array's own terminator). A mod that turns head slots into whole
    # characters takes them out of these (RickrollEye: 54 and 72); the compiled
    # pools kept picking them and bolted a whole character onto a guard's neck
    ("chr",       "list_of_bodies",          0x8002CD0C, "random body pool"),
    ("chr",       "random_male_heads",       0x8002CDB8, "random male head pool"),
    ("chr",       "random_female_heads",     0x8002CE20, "random female head pool"),
    # the menus' text ids (front.c). A mod renames a mission or an MP stage by
    # pointing these at another string already in the bank, not by editing the
    # bank (Brandons Mod: 25 folder ids, Basement/Stack -> Statue Park/Cradle).
    # A 5th field = the CART's row count, for a host array the port appended
    # rows to (multi_stage_setups: 12 on the cart + the port's Statue/Cradle).
    ("front",     "mission_folder_setup_entries", 0x8002ABE4, "solo mission folders (text ids, stage, mission)"),
    ("front",     "multi_stage_setups",      0x8002B074, "MP stage list (text ids, photo, stage, unlock, players)", 12),
    ("front",     "legalpage_text_array",    0x8002A9CC, "legal screen (positions, text ids)"),
    ("front",     "multi_game_lengths",      0x8002AFF4, "MP game lengths (text ids, time, points)"),
    ("front",     "mp_player_counts",        0x8002B054, "MP scenarios (text ids, players)", 8),
    ("front",     "mp_chr_setup",            0x8002B198, "MP characters (text ids, photo, body, head, pov)", 64),
    ("front",     "MP_handicap_table",       0x8002B498, "MP handicaps (text ids, damage)"),
    ("front",     "MP_controller_configuration_table", 0x8002B4F0, "MP control styles (text ids)"),
    ("front",     "mp_sight_adjust_table",   0x8002B510, "MP sight/aim settings (text ids)"),
    ("front",     "solo_target_time_array",  0x8002B564, "solo cheat target times"),
    # music per stage and the random pool (music_0D2720.c; both 0-terminated -
    # romdata_tables.c keeps each host array's terminator). 11 of 19 test mods
    # remap music_setup_entries.
    # (PC arrays are 128 / 256 long for a cart's moved, longer tables -
    # romdata_tables.c cdataMusicTables; these rows serve the stock 24 / 44)
    ("music_0D2720", "music_setup_entries",  0x8004EB10, "stage music", 24),
    ("music_0D2720", "random_tracks",        0x8004EBD0, "random music pool", 44),
    # cheats (cheat.c): text ids, unlock rules, masks (the button-list pointer
    # stays). 74 cart rows (ids 1..0x4A); the port's PORT-tab cheats follow
    ("cheat",     "g_CheatInfo",             0x8003F80C, "cheat table (text ids, masks)", 74),
    # bullet-hit sounds and impact types per surface (tex.c). romdata_tables.c
    # clamps each image_sound's counts to its host arrays and each impact type
    # to g_ImpactTypes - the code indexes both with them
    ("tex", "default_hit_sfx", 0x8004E760, "hit sfx: default"),
    ("tex", "default_impact_types", 0x8004E764, "hit impacts: default"),
    ("tex", "isnd_default", 0x8004E768, "hit set: default"),
    ("tex", "stone_hit_sfx", 0x8004E774, "hit sfx: stone"),
    ("tex", "stone_impact_types", 0x8004E778, "hit impacts: stone"),
    ("tex", "isnd_stone", 0x8004E77C, "hit set: stone"),
    ("tex", "wood_hit_sfx", 0x8004E788, "hit sfx: wood"),
    ("tex", "wood_impact_types", 0x8004E78C, "hit impacts: wood"),
    ("tex", "isnd_wood", 0x8004E790, "hit set: wood"),
    ("tex", "metal_hit_sfx", 0x8004E79C, "hit sfx: metal"),
    ("tex", "metal_impact_types", 0x8004E7A4, "hit impacts: metal"),
    ("tex", "isnd_metal", 0x8004E7A8, "hit set: metal"),
    ("tex", "glass_hit_sfx", 0x8004E7B4, "hit sfx: glass"),
    ("tex", "glass_impact_types", 0x8004E7B8, "hit impacts: glass"),
    ("tex", "isnd_glass", 0x8004E7BC, "hit set: glass"),
    ("tex", "water_hit_sfx", 0x8004E7C8, "hit sfx: water"),
    ("tex", "water_impact_types", 0x8004E7CC, "hit impacts: water"),
    ("tex", "isnd_water", 0x8004E7D0, "hit set: water"),
    ("tex", "snow_hit_sfx", 0x8004E7DC, "hit sfx: snow"),
    ("tex", "snow_impact_types", 0x8004E7E0, "hit impacts: snow"),
    ("tex", "isnd_snow", 0x8004E7E4, "hit set: snow"),
    ("tex", "dirt_hit_sfx", 0x8004E7F0, "hit sfx: dirt"),
    ("tex", "dirt_impact_types", 0x8004E7F4, "hit impacts: dirt"),
    ("tex", "isnd_dirt", 0x8004E7F8, "hit set: dirt"),
    ("tex", "mud_hit_sfx", 0x8004E804, "hit sfx: mud"),
    ("tex", "mud_impact_types", 0x8004E80C, "hit impacts: mud"),
    ("tex", "isnd_mud", 0x8004E810, "hit set: mud"),
    ("tex", "tile_hit_sfx", 0x8004E81C, "hit sfx: tile"),
    ("tex", "tile_impact_types", 0x8004E820, "hit impacts: tile"),
    ("tex", "isnd_tile", 0x8004E824, "hit set: tile"),
    ("tex", "metal_object_hit_sfx", 0x8004E830, "hit sfx: metal object"),
    ("tex", "metal_object_impact_types", 0x8004E834, "hit impacts: metal object"),
    ("tex", "isnd_metalobj", 0x8004E838, "hit set: metal object"),
    ("tex", "character_hit_sfx", 0x8004E844, "hit sfx: character"),
    ("tex", "character_impact_types", 0x8004E848, "hit impacts: character"),
    ("tex", "isnd_chr", 0x8004E84C, "hit set: character"),
    ("tex", "translucent_glass_hit_sfx", 0x8004E858, "hit sfx: translucent glass"),
    ("tex", "translucent_glass_impact_types", 0x8004E85C, "hit impacts: translucent glass"),
    ("tex", "isnd_glass_xlu", 0x8004E860, "hit set: translucent glass"),
]

# Tables reached THROUGH A POINTER in a records table rather than by their own
# address: (object, records symbol, records N64 address, pointer member, description).
# The runtime reads the N64 pointer out of each ROM record and the host pointer
# out of the compiled record, and serves the pointed-at struct's scalars (once per
# distinct target). This is how the ~500 ModelFileHeader come across: a mod's
# changed numSwitches/numtextures then parse its model files right (romdata.md §12,
# "Mods (R3)" - the F3 item).
POINTED = [
    ("pobjdata", "PitemZ_entries",  0x8003A228, "header",      "prop model headers (via PitemZ_entries)"),
    ("cobjdata", "c_item_entries",  0x8003DE10, "header",      "character model headers (via c_item_entries)"),
    ("gun",      "gitem_structs",   0x80033924, "item_header", "gun model headers (via gitem_structs)"),
    # the four shell-casing models (gun.c); their FILENAMES come across in
    # romdata_tables.c (Tournament Edition renames them GcaZ/GcrZ/GcbZ/GcsZ)
    ("gun",      "ejected_cartridge", 0x8003246C, "header",    "cartridge model headers (via ejected_cartridge)"),
]

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

DIE_RE = re.compile(r'^\s*<(\d+)><([0-9a-f]+)>: Abbrev Number: (\d+)(?: \((DW_TAG_\w+)\))?')
ATTR_RE = re.compile(r'^\s*<[0-9a-f]+>\s+(DW_AT_\w+)\s*:\s*(.*)$')
REF_RE = re.compile(r'<0x([0-9a-f]+)>')
INDIRECT_RE = re.compile(r'\(indirect string, offset: 0x[0-9a-f]+\):\s*(.*)$')


class Die:
    __slots__ = ("off", "tag", "attrs", "children")

    def __init__(self, off, tag):
        self.off = off
        self.tag = tag
        self.attrs = {}
        self.children = []


def parse_dwarf(text):
    """objdump --dwarf=info text -> {offset: Die}; children linked by depth."""
    dies = {}
    stack = []  # (depth, die)
    cur = None
    for line in text.splitlines():
        m = DIE_RE.match(line)
        if m:
            depth, off, abbrev, tag = int(m.group(1)), int(m.group(2), 16), int(m.group(3)), m.group(4)
            if abbrev == 0:
                cur = None
                continue
            cur = Die(off, tag)
            dies[off] = cur
            while stack and stack[-1][0] >= depth:
                stack.pop()
            if stack:
                stack[-1][1].children.append(cur)
            stack.append((depth, cur))
            continue
        if cur is None:
            continue
        m = ATTR_RE.match(line)
        if m:
            name, val = m.group(1), m.group(2).strip()
            if name == "DW_AT_name":
                mi = INDIRECT_RE.search(val)
                val = mi.group(1) if mi else val
            cur.attrs[name] = val
    return dies


def attr_int(die, name):
    v = die.attrs.get(name)
    if v is None:
        return None
    m = re.match(r'^(-?\d+)', v)
    return int(m.group(1)) if m else None


def attr_ref(die, name):
    v = die.attrs.get(name)
    if v is None:
        return None
    m = REF_RE.search(v)
    return int(m.group(1), 16) if m else None


class Unsupported(Exception):
    pass


def strip(dies, t):
    """typedef / const / volatile -> the underlying type"""
    while t is not None and t.tag in ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type"):
        ref = attr_ref(t, "DW_AT_type")
        t = dies.get(ref) if ref is not None else None
    return t


def array_count(t):
    n = 1
    for c in t.children:
        if c.tag == "DW_TAG_subrange_type":
            ub = attr_int(c, "DW_AT_upper_bound")
            cnt = attr_int(c, "DW_AT_count")
            if cnt is not None:
                n *= cnt
            elif ub is not None:
                n *= ub + 1
            else:
                raise Unsupported("array without a bound")
    return n


def size_of(dies, t):
    t = strip(dies, t)
    if t is None:
        raise Unsupported("void")
    if t.tag == "DW_TAG_pointer_type":
        return attr_int(t, "DW_AT_byte_size") or 4   # 8 in the x64 objects
    if t.tag == "DW_TAG_array_type":
        return size_of(dies, dies[attr_ref(t, "DW_AT_type")]) * array_count(t)
    bs = attr_int(t, "DW_AT_byte_size")
    if bs is None:
        raise Unsupported("no byte size for %s" % t.tag)
    return bs


def flatten(dies, t, base, out, path="", ptrs=None):
    """every scalar of t as (offset, width, member path) into out; with ptrs,
    every pointer as (offset, member path) into ptrs"""
    t = strip(dies, t)
    if t is None:
        raise Unsupported("void member")
    tag = t.tag
    if tag in ("DW_TAG_base_type", "DW_TAG_enumeration_type"):
        w = attr_int(t, "DW_AT_byte_size")
        if w not in (1, 2, 4):
            raise Unsupported("%d-byte scalar %s (IDO/i686 layouts differ)" % (w, t.attrs.get("DW_AT_name", "?")))
        out.append((base, w, path))
    elif tag == "DW_TAG_pointer_type":
        if ptrs is not None:
            ptrs.append((base, path))   # keeps the compiled host value
    elif tag == "DW_TAG_structure_type":
        for k, m in enumerate(t.children):
            if m.tag != "DW_TAG_member":
                continue
            loc = attr_int(m, "DW_AT_data_member_location") or 0
            name = m.attrs.get("DW_AT_name") or ("#%d" % k)   # anonymous members by position
            flatten(dies, dies[attr_ref(m, "DW_AT_type")], base + loc, out, path + "." + name, ptrs)
    elif tag == "DW_TAG_union_type":
        best = None
        for k, m in enumerate(t.children):
            if m.tag != "DW_TAG_member":
                continue
            mt = dies[attr_ref(m, "DW_AT_type")]
            sz = size_of(dies, mt)
            if best is None or sz > best[0]:
                best = (sz, mt, m.attrs.get("DW_AT_name") or ("#%d" % k))
        if best is not None:
            flatten(dies, best[1], base, out, path + "." + best[2], ptrs)
    elif tag == "DW_TAG_array_type":
        et = dies[attr_ref(t, "DW_AT_type")]
        esz = size_of(dies, et)
        for i in range(array_count(t)):
            flatten(dies, et, base + i * esz, out, path + "[%d]" % i, ptrs)
    else:
        raise Unsupported("member of kind %s" % tag)


def var_name(dies, d):
    """a definition DIE may carry only DW_AT_specification -> the declaration holds the name"""
    n = d.attrs.get("DW_AT_name")
    if n is None:
        spec = attr_ref(d, "DW_AT_specification")
        if spec is not None and spec in dies:
            n = dies[spec].attrs.get("DW_AT_name")
    return n


def var_attr(dies, d, name):
    """an attribute of the definition, else of its declaration"""
    v = d.attrs.get(name)
    if v is None:
        spec = attr_ref(d, "DW_AT_specification")
        if spec is not None and spec in dies:
            v = dies[spec].attrs.get(name)
    return v


def find_variable(dies, sym):
    for d in dies.values():
        if d.tag == "DW_TAG_variable" and "DW_AT_location" in d.attrs \
                and "DW_AT_declaration" not in d.attrs and var_name(dies, d) == sym:
            return d
    return None


def type_name(dies, t):
    t = strip(dies, t)
    return t.attrs.get("DW_AT_name") if t is not None else None


_SRC_CACHE = {}


def _source_lines(path):
    """a source file's lines, read once (the tree is on /mnt/c from WSL: slow)"""
    if path not in _SRC_CACHE:
        try:
            _SRC_CACHE[path] = open(path, encoding="utf-8", errors="replace").read().splitlines()
        except OSError:
            _SRC_CACHE[path] = None
    return _SRC_CACHE[path]


def source_address(sym):
    """the //D:XXXXXXXX comment above the symbol's definition, or None"""
    files = glob.glob(os.path.join(ROOT, "src", "game", "*.c")) + \
        glob.glob(os.path.join(ROOT, "assets", "**", "*.inc.c"), recursive=True)
    pat = re.compile(r'//D:\s*([0-9A-Fa-f]{8})')
    decl = re.compile(r'\b' + re.escape(sym) + r'\b\s*(\[[^\]]*\])?\s*=')
    inc = re.compile(r'#include\s*[<"]([^>"]+)[>"]')

    def defines(path):
        lines = _source_lines(path)
        return lines is not None and any(decl.search(l) and not l.lstrip().startswith("//") for l in lines)

    for path in files:
        lines = _source_lines(path)
        if lines is None:
            continue
        for i, line in enumerate(lines):
            hit = decl.search(line) and not line.lstrip().startswith("//")
            if not hit:
                # a //D: above an #include of the asset file that defines it
                mi = inc.search(line)
                hit = mi is not None and mi.group(1).endswith(".inc.c") \
                    and defines(os.path.join(ROOT, mi.group(1)))
            if hit:
                for j in range(i - 1, max(-1, i - 4), -1):
                    m = pat.search(lines[j])
                    if m:
                        return int(m.group(1), 16), os.path.relpath(path, ROOT)
    return None, None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default="build_win32", help="32-bit Debug build: the N64 (= i686) layout")
    ap.add_argument("--build64", default="build_win", help="64-bit Debug build: the x64 host layout")
    ap.add_argument("--out", default=os.path.join("port", "generated", "cdata_tables.h"))
    ap.add_argument("--objdump", default=None, help="objdump binary (default: by the object format)")
    ap.add_argument("--dwarf-dir", default=None,
                    help="use pre-dumped <obj>.txt (32-bit) and <obj>.64.txt (64-bit) files instead of running objdump")
    args = ap.parse_args()

    maps = {}      # map name -> (fields, ptrs, size32, size64); fields (off, width, hostoff64), ptrs (off, hostoff64)
    entries = []   # (desc, vaddr, sym, esz, esz64, count, mapname)
    pointed = []   # (desc, rec_vaddr, rec_sym, rec_size, rec_size64, rec_count, ptr_off, ptr_off64, tgt_size, tgt_size64, mapname)
    problems = 0
    dwarf_cache = {}

    def load_dwarf(obj, wide):
        key = (obj, wide)
        if key not in dwarf_cache:
            if args.dwarf_dir:
                text = open(os.path.join(args.dwarf_dir, obj + (".64.txt" if wide else ".txt")),
                            encoding="utf-8", errors="replace").read()
            else:
                build = args.build64 if wide else args.build
                path = os.path.join(ROOT, build, "CMakeFiles", "ge.dir", "src", "game", obj + ".c.obj")
                if not os.path.exists(path):
                    path = path[:-4] + ".o"
                od = args.objdump or (("x86_64-w64-mingw32-objdump" if wide else "i686-w64-mingw32-objdump")
                                      if path.endswith(".obj") else "objdump")
                text = subprocess.run([od, "--dwarf=info", path], capture_output=True, text=True,
                                      errors="replace").stdout
            dwarf_cache[key] = parse_dwarf(text)
        return dwarf_cache[key]

    def defined_array(dies, obj, sym):
        """the definition's element type, element size, count - or None after printing why"""
        var = find_variable(dies, sym)
        if var is None:
            print("ERROR: %s: no defined variable %s in its DWARF (static? not a Debug build?)" % (obj, sym))
            return None
        if var_attr(dies, var, "DW_AT_external") is None:
            print("ERROR: %s: %s is not external - cannot be served from another TU" % (obj, sym))
            return None
        tref = attr_ref(var, "DW_AT_type")
        if tref is None:
            tref = attr_ref(dies[attr_ref(var, "DW_AT_specification")], "DW_AT_type")
        t = strip(dies, dies[tref])
        if t.tag == "DW_TAG_array_type":
            count = array_count(t)
            et = strip(dies, dies[attr_ref(t, "DW_AT_type")])
        else:
            count = 1
            et = t
        return et, size_of(dies, et), count

    def both_layouts(what, et32, d32, et64, d64):
        """(fields, ptrs, size32, size64) of one element type, the 32-bit and the
        64-bit DWARF matched member path by member path; Unsupported when they
        do not pair up (a union whose widest member differs, a width change)"""
        f32, p32, f64, p64 = [], [], [], []
        flatten(d32, et32, 0, f32, "", p32)
        flatten(d64, et64, 0, f64, "", p64)
        if [(w, p) for o, w, p in f32] != [(w, p) for o, w, p in f64]:
            raise Unsupported("%s: the 32- and 64-bit scalars do not pair up by member path" % what)
        if [p for o, p in p32] != [p for o, p in p64]:
            raise Unsupported("%s: the 32- and 64-bit pointers do not pair up by member path" % what)
        fields = [(a[0], a[1], b[0]) for a, b in zip(f32, f64)]
        ptrs = [(a[0], b[0]) for a, b in zip(p32, p64)]
        return fields, ptrs, size_of(d32, et32), size_of(d64, et64)

    def map_name_for(dies, et, sym, layout):
        name = type_name(dies, et) or sym
        name = re.sub(r'\W', '_', name)
        if name in maps and maps[name] != layout:
            name = name + "_" + sym
        maps[name] = layout
        return name

    def check_vaddr(obj, sym, vaddr):
        src_addr, src_file = source_address(sym)
        if src_addr is None:
            print("WARNING: %s: no //D: comment found above %s - address %08X unverified" % (obj, sym, vaddr))
        elif src_addr != vaddr:
            print("ERROR: %s: %s: //D:%08X in %s but the table says %08X" % (obj, sym, src_addr, src_file, vaddr))
            return False
        return True

    for row in TABLES:
        obj, sym, vaddr, desc = row[:4]
        cart_rows = row[4] if len(row) > 4 else None
        d32, d64 = load_dwarf(obj, False), load_dwarf(obj, True)
        r32, r64 = defined_array(d32, obj, sym), defined_array(d64, obj, sym)
        if r32 is None or r64 is None:
            problems += 1
            continue
        et32, esz, count = r32
        et64, esz64, count64 = r64
        if count64 != count:
            print("ERROR: %s: %s: %u elements in the 32-bit build, %u in the 64-bit one" % (obj, sym, count, count64))
            problems += 1
            continue
        try:
            layout = both_layouts(sym, et32, d32, et64, d64)
        except Unsupported as e:
            print("ERROR: %s: %s: %s - table NOT served" % (obj, sym, e))
            problems += 1
            continue
        if not layout[0]:
            print("WARNING: %s: %s has no scalar fields (all pointers?) - skipped" % (obj, sym))
            continue
        if cart_rows is not None:
            if cart_rows > count:
                print("ERROR: %s: %s: %u cart rows but the host array has %u" % (obj, sym, cart_rows, count))
                problems += 1
                continue
            count = cart_rows   # serve only the cart's rows; the port's own stay compiled
        mapname = map_name_for(d32, et32, sym, layout)
        if not check_vaddr(obj, sym, vaddr):
            problems += 1
            continue
        entries.append((desc, vaddr, sym, esz, esz64, count, mapname))
        print("%-28s %08X  %3u x %3u B (x64 %3u B)  %2u fields  map %s" % (sym, vaddr, count, esz, esz64, len(layout[0]), mapname))

    for obj, sym, vaddr, member, desc in POINTED:
        d32, d64 = load_dwarf(obj, False), load_dwarf(obj, True)
        r32, r64 = defined_array(d32, obj, sym), defined_array(d64, obj, sym)
        if r32 is None or r64 is None:
            problems += 1
            continue
        et32, esz, count = r32
        et64, esz64, count64 = r64
        if et32.tag != "DW_TAG_structure_type" or et64.tag != "DW_TAG_structure_type" or count64 != count:
            print("ERROR: %s: %s is not an array of structs (or its count differs by width)" % (obj, sym))
            problems += 1
            continue
        mems = []
        for et in (et32, et64):
            mem = None
            for m in et.children:
                if m.tag == "DW_TAG_member" and m.attrs.get("DW_AT_name") == member:
                    mem = m
            mems.append(mem)
        if None in mems:
            print("ERROR: %s: %s has no member %s" % (obj, sym, member))
            problems += 1
            continue
        ptr_off = attr_int(mems[0], "DW_AT_data_member_location") or 0
        ptr_off64 = attr_int(mems[1], "DW_AT_data_member_location") or 0
        pt32 = strip(d32, d32[attr_ref(mems[0], "DW_AT_type")])
        pt64 = strip(d64, d64[attr_ref(mems[1], "DW_AT_type")])
        if pt32.tag != "DW_TAG_pointer_type" or pt64.tag != "DW_TAG_pointer_type":
            print("ERROR: %s: %s.%s is not a pointer" % (obj, sym, member))
            problems += 1
            continue
        tt32 = strip(d32, d32[attr_ref(pt32, "DW_AT_type")])
        tt64 = strip(d64, d64[attr_ref(pt64, "DW_AT_type")])
        try:
            layout = both_layouts("%s.%s target" % (sym, member), tt32, d32, tt64, d64)
        except Unsupported as e:
            print("ERROR: %s: %s.%s target: %s" % (obj, sym, member, e))
            problems += 1
            continue
        if not layout[0]:
            print("WARNING: %s: %s.%s target has no scalar fields - skipped" % (obj, sym, member))
            continue
        mapname = map_name_for(d32, tt32, sym, layout)
        if not check_vaddr(obj, sym, vaddr):
            problems += 1
            continue
        pointed.append((desc, vaddr, sym, esz, esz64, count, ptr_off, ptr_off64, layout[2], layout[3], mapname))
        print("%-28s %08X  %3u x %3u B (x64 %3u B)  ->%s+0x%X (x64 +0x%X): %u B (x64 %u B), %u fields  map %s"
              % (sym, vaddr, count, esz, esz64, member, ptr_off, ptr_off64, layout[2], layout[3], len(layout[0]), mapname))

    if problems:
        print("%d problem(s) - header NOT written" % problems)
        return 1

    def host(v32, v64, fmt="0x%X"):
        """a host value: the plain number when both widths agree"""
        if v32 == v64:
            return fmt % v32
        return ("CDATA_HOST(" + fmt + ", " + fmt + ")") % (v32, v64)

    out = []
    out.append("/* GENERATED by scripts/port/gen_cdata_maps.py from the Debug objects' DWARF - do not edit.")
    out.append(" * Field maps + host sizes for the compiled data tables romdata_tables.c serves from the")
    out.append(" * ROM's data segment. Re-run after changing a served struct or the TABLES list.")
    out.append(" * Fields are {N64 offset, width, host offset}: the N64 side is the cart's layout (= the")
    out.append(" * 32-bit build's), the host side CDATA_HOST(i686, x64) where a pointer moves it")
    out.append(" * (romdata_cdata.h picks one by the build's width). */")
    out.append("#ifndef PORT_GENERATED_CDATA_TABLES_H")
    out.append("#define PORT_GENERATED_CDATA_TABLES_H")
    out.append("")
    for name, (fields, ptrs, s32, s64) in maps.items():
        body = ", ".join("{0x%X, %d, %s}" % (o, w, host(o, h)) for o, w, h in fields)
        out.append("static const struct cdataField cdatamap_%s[] = { %s };" % (name, body))
    out.append("")
    out.append("/* Each element's host size, and its POINTER members (never served - for the hand-written")
    out.append(" * sites that re-point one: its host offset by its N64 offset, romdata_tables.c cdataHostOff) */")
    for name, (fields, ptrs, s32, s64) in maps.items():
        out.append("#define CDATA_HOSTSIZE_%s %s" % (name, host(s32, s64, "%u")))
        if ptrs:
            body = ", ".join("{0x%X, 4, %s}" % (o, host(o, h)) for o, h in ptrs)
            out.append("static const struct cdataField cdataptrs_%s[] = { %s };" % (name, body))
    out.append("")
    for desc, vaddr, sym, esz, esz64, count, mapname in entries:
        out.append("extern u8 %s[];" % sym)
    out.append("")
    out.append("/* X(description, n64 address, host symbol, N64 element size, host element size, element count, map) */")
    out.append("#define CDATA_TABLE_LIST(X) \\")
    for desc, vaddr, sym, esz, esz64, count, mapname in entries:
        out.append('    X("%s", 0x%08Xu, %s, %u, %s, %u, cdatamap_%s) \\' % (desc, vaddr, sym, esz, host(esz, esz64, "%u"), count, mapname))
    out.append("    /* end */")
    out.append("")
    for p in pointed:
        if not any(e[2] == p[2] for e in entries):
            out.append("extern u8 %s[];" % p[2])
    out.append("")
    out.append("/* X(description, records n64 address, records host symbol, N64 record size, host record size,")
    out.append(" *   record count, N64 pointer offset in a record, host pointer offset, N64 target size,")
    out.append(" *   host target size, target map) - one target served per distinct pointer */")
    out.append("#define CDATA_VIA_LIST(X) \\")
    for desc, vaddr, sym, esz, esz64, count, ptr_off, ptr_off64, tsz, tsz64, mapname in pointed:
        out.append('    X("%s", 0x%08Xu, %s, %u, %s, %u, 0x%X, %s, %u, %s, cdatamap_%s) \\'
                   % (desc, vaddr, sym, esz, host(esz, esz64, "%u"), count, ptr_off, host(ptr_off, ptr_off64),
                      tsz, host(tsz, tsz64, "%u"), mapname))
    out.append("    /* end */")
    out.append("")
    # WHERE THE CODE FINDS EACH TABLE: the first lui/addiu pair in the stock
    # game code that builds its address. At boot romdata_tables.c decodes the
    # same pair on the cart - a mod that moved a table (Goldfinger: into the
    # expansion pak) has patched it to the new address.
    sites = reference_sites([(e[1], e[2]) for e in entries] + [(p[1], p[2]) for p in pointed])
    out.append("/* X(host symbol, stock n64 address, lui site, addiu site) - the stock code's reference */")
    out.append("#define CDATA_SITE_LIST(X) \\")
    for sym, vaddr, lui, addiu in sites:
        out.append("    X(%s, 0x%08Xu, 0x%08Xu, 0x%08Xu) \\" % (sym, vaddr, lui, addiu))
    out.append("    /* end */")
    out.append("")
    out.append("#endif")
    path = os.path.join(ROOT, args.out)
    with open_if_changed(path, encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    print("wrote %s: %d tables, %d maps" % (os.path.relpath(path, ROOT), len(entries), len(maps)))
    return 0


def reference_sites(tables):
    """(symbol, stock address, lui vaddr, addiu vaddr) for each table the stock
    game code (uncompressed at ROM 0x34B30, vaddr 0x7F000000) addresses with a
    lui/addiu pair on one register; tables with no such pair are left out."""
    import struct
    rom = open(os.path.join(ROOT, "baserom.u.z64"), "rb").read()
    lo_ofs, hi_ofs = 0x34B30, 0x117880
    n = (hi_ofs - lo_ofs) // 4
    w = struct.unpack(">%dI" % n, rom[lo_ofs:lo_ofs + n * 4])
    out, seen = [], set()
    for vaddr, sym in tables:
        if sym in seen:
            continue
        seen.add(sym)
        hi, lo = (vaddr + 0x8000) >> 16, vaddr & 0xFFFF
        for i, x in enumerate(w):
            if (x >> 26) != 0x0F or (x & 0xFFFF) != hi:
                continue
            rt = (x >> 16) & 31
            j = next((j for j in range(i + 1, min(i + 8, n))
                      if (w[j] >> 26) == 0x09 and ((w[j] >> 21) & 31) == rt and ((w[j] >> 16) & 31) == rt and (w[j] & 0xFFFF) == lo), None)
            if j is not None:
                out.append((sym, vaddr, 0x7F000000 + i * 4, 0x7F000000 + j * 4))
                break
    return out


if __name__ == "__main__":
    sys.exit(main())
