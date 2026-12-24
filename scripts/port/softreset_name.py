#!/usr/bin/env python3
"""Name the addresses in `ge: softreset verify:` lines (docs/port/soft-reset.md).

Usage: softreset_name.py <ge.nm> <run log>
<ge.nm> is `i686-w64-mingw32-nm -n ge.exe` (it carries the static variables
the linker map does not). Prints, per symbol, the bytes that differed from the
cold boot - the state a soft reset did not put back.
"""
import bisect
import re
import sys

NM_RE = re.compile(r'^([0-9a-fA-F]{8}) ([bBdDcC]) (\S+)$')
DIFF_RE = re.compile(r'softreset verify: ([0-9a-fA-F]{8}) \+(\d+) bytes')


def main():
    syms = []
    with open(sys.argv[1], encoding='utf-8', errors='replace') as f:
        for line in f:
            m = NM_RE.match(line.strip())
            if m:
                syms.append((int(m.group(1), 16), m.group(3)))
    syms.sort()
    addrs = [s[0] for s in syms]
    seen = {}
    with open(sys.argv[2], encoding='utf-8', errors='replace') as f:
        for line in f:
            m = DIFF_RE.search(line)
            if not m:
                continue
            a = int(m.group(1), 16)
            i = bisect.bisect_right(addrs, a) - 1
            if i < 0:
                continue
            base, name = syms[i]
            e = seen.setdefault(name, [base, 0, 0])
            e[1] += int(m.group(2))
            e[2] += 1
    for name, (base, n, runs) in sorted(seen.items(), key=lambda kv: kv[1][0]):
        print('%08x %-44s %7d byte(s) in %4d run(s)' % (base, name, n, runs))


if __name__ == '__main__':
    main()
