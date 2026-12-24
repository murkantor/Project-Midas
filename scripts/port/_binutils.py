"""Shared by the port's probe / lint / generator scripts (model_probe.py,
bg_probe.py, ai_lint.py, gen_setup_kinds.py): running the MinGW binutils and
reading an object file's .data. Each script used to carry its own copy.
"""
import contextlib
import io
import os
import re
import struct
import subprocess

OBJD = "i686-w64-mingw32-objdump"
NM = "i686-w64-mingw32-nm"


def wslpath(p):
    r"""C:\dir\file -> /mnt/c/dir/file (only WSL sees the MinGW binutils here)."""
    if len(p) > 2 and p[1] == ":":
        return "/mnt/" + p[0].lower() + p[2:].replace(chr(92), "/")
    return p


def run(cmd):
    """MinGW binutils live in WSL on this machine; fall back to it."""
    try:
        return subprocess.check_output(cmd, text=True, stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError):
        return subprocess.check_output(["wsl"] + [wslpath(c) for c in cmd], text=True)


def obj_data(obj):
    out = run([OBJD, "-s", "-j", ".data", obj])
    data = bytearray()
    for line in out.splitlines():
        m = re.match(r"\s([0-9a-f]+) ((?:[0-9a-f]{2,8} ?){1,4})\s", line)
        if not m:
            continue
        off = int(m.group(1), 16)
        if off != len(data):
            data.extend(b"\0" * (off - len(data)))
        data.extend(bytes.fromhex(m.group(2).replace(" ", "")))
    return bytes(data)


def obj_relocs(obj):
    r = set()
    insec = None
    for line in run([OBJD, "-r", obj]).splitlines():
        m = re.match(r"RELOCATION RECORDS FOR \[(\S+)\]", line)
        if m:
            insec = m.group(1)
            continue
        m = re.match(r"([0-9a-f]+)\s+dir32", line)
        if m and insec == ".data":
            r.add(int(m.group(1), 16))
    return r


def be32(b, o):
    return struct.unpack(">I", b[o:o + 4])[0]


@contextlib.contextmanager
def open_if_changed(path, encoding=None, newline=None):
    """open(path, "w", encoding=..., newline=...) for a generated file, but the
    file is only touched when its content changes: re-running a generator then
    does not bump the mtime of a checked-in header and force a recompile of
    everything that includes it. Nothing is written if the block raises."""
    buf = io.StringIO()
    yield buf
    text = buf.getvalue()
    if newline is None:  # text mode's default: "\n" becomes the platform's line end
        text = text.replace("\n", os.linesep)
    try:
        with open(path, "r", encoding=encoding, newline="") as f:
            if f.read() == text:
                return
    except (OSError, UnicodeError):
        pass
    with open(path, "w", encoding=encoding, newline="") as f:
        f.write(text)
