# Crash reports

Read when touching `port/src/crash_report.c`, the crash handlers in
`port/src/main.c` (SEH, first-chance AV, stall watchdog, POSIX signals), or
`scripts/port/gen_syms.cmake`.

## What

Every crash, hang or fatal signal writes its own report:

| File | What |
|---|---|
| `Data/Logs/crash-<date>_<time>.log` | One report per crash. Never overwritten; a second crash in the same second gets `_2`. |
| `Data/Logs/crash-latest.txt` | The newest report's file name. |
| `ProjectMidas.syms` | Beside the exe. The function map the report names frames from. |

The oldest reports are deleted past 30.

A report has six parts:

| Section | Contents |
|---|---|
| Header | Build number, commit, branch, 32 or 64 bit. |
| Where the game was | Level and stage id, solo (with difficulty) or multiplayer (with player count), or the front end; menu, frame, game time; ROM file and CRC. |
| What the crash handler saw | The fault, a one-line plain explanation (for example "write to address 0x28, which is a NULL pointer"), registers on Windows, and the stack with function names. |
| System | CPU, cores, RAM, OS, GPU and driver, displays, video driver, renderer, audio device, controller, video config, `GE_*` environment variables. |
| midas.ini | The player's settings by section, as on disk at the crash. |
| Last log lines | The tail of `ge_direct.log`, or the last 64 console lines when output is not going to that file. |

Every line that comes from outside crash_report.c (the system lines, the
ini, the log tail, the ROM path) is written through
`port/src/logsanitize.c`, the same sanitizer the match log upload uses
(netplay.md "Match log upload"), so a posted report gives away no account,
secret or address:

- the player's home folder is written as `%USERPROFILE%` (Windows) or `~`,
  and any other `<drive>:\Users\<x>`, `/home/<x>`, `/Users/<x>` the same; a
  UNC server name as `\\x`;
- the value of any `key=value` whose key (any case, quoted or not, spaces
  around the `=`) names a password, secret, token or ends in `key` -
  `password=`, `log_collect_key =`, `GE_NET_PASSWORD=` - as `<redacted>`;
- IP addresses as `x.x.x.x` / `x:x::x` (127.0.0.1, 0.0.0.0, ::1 kept), and
  the host name of an address (`join_addr=`, `master=`, `*_url=`, "connecting
  to <host>") as `<host>`, its port kept;
- a log line longer than the buffer keeps its first 4 KB and ` [cut]` (the
  rest dropped, so nothing straddles a cut unmasked). The 64-line console
  ring keeps lines at its own width, so a line cut there can show a prefix
  of an address it did not finish.

## How

- `portConLogf` (port_console.c) and `sysLogPrintf` (sysstubs.c) pass every
  line to `portCrashCaptureLine`. Lines with a system prefix (`ge: sys:`, `GL: `,
  `SDL: `, `ge: romdata: ROM =` and others in `kBootPrefixes`) are kept for the
  System section; all lines go into a 64-line ring.
- main.c's `crashLogFile()` calls `portCrashReportFile()`, which opens the new
  report on first use and writes the header and context. The existing handler
  output follows unchanged, with ` in name+0xoff` added to each frame.
- `portCrashReportFinish()` appends System, midas.ini and the last lines. The
  first-chance AV handler finishes the report itself, because the CRT's
  SIGSEGV path can end the process before the SEH filter runs.
- `scripts/port/gen_syms.cmake` runs `nm -n --defined-only` on the linked game
  as a POST_BUILD step. The exe has no PDB (MinGW writes DWARF, which dbghelp
  cannot read), and the image base is fixed at 0x10000000, so the map's
  addresses match run-time addresses directly.
- `GE_CRASHTEST=<frame>` writes through a NULL pointer at that frame, to check
  a report end to end. With `GE_STAGE=dam` it crashes in a level.

## Branch hooks

The base build loads the stock cart only. A merged branch adds its state by
defining these weak functions:

| Hook | Use |
|---|---|
| `void portCrashExtraContext(FILE *f)` | Extra context lines (the Co-Op session). |

## Gotchas

- crash_report.c and logsanitize.c use no libc string functions. The game's `include/string.h`
  shadows the C library's for C files and declares only `memcpy`, `strchr`
  and `strlen`; an undeclared call would return a truncated int on 64-bit.
- Handlers run in a dying process: static buffers only, no heap.
- Frames in system libraries (ntdll, libc) keep their raw `module+offset`;
  only the game's own image is in the map. For file and line, run
  `addr2line -f -i -e ProjectMidas.exe <address>` on the same build.
- A release without `ProjectMidas.syms` still writes reports, with addresses
  only. `scripts/port/package_release.ps1` copies the map beside each binary.

## The stall watchdog (Windows)

`portStallWatchdog` in crash_handlers.c closes a game that pumps no frame for
about 4 s (or submits no gfx task for 16 s) and leaves the samples in a report.
What it must NOT treat as a hang, each from a real report of the 2026-12 beta:

- **A quit.** `g_PortExiting` is set by `portRenderThreadStopForExit` (every
  window quit path). The watchdog then only waits: 10 s for the atexit savers,
  after which it ends the process with no report (SDL closing a WASAPI device
  never returned). The last atexit handler (relaunch.c) calls
  `portExitFinish`, which ends the process with `TerminateProcess`, so no DLL
  detach runs: OBS game capture and Medal crashed in theirs at every quit.
- **A slow load.** `g_PortLoadProgress` is bumped by `osPiStartDma` and
  `portAllocHigh`; while it moves, a frame freeze is a load (waits up to 60 s).
- **A Windows modal loop** (window drag, caption, menu, message box), found
  anywhere in the first frames of the stack, not only at the top.
- The samples are taken with the thread suspended and printed after it runs
  again (`portStackShoot` / `portStackPrint`). Printing while it is suspended
  deadlocks on the stdio or heap lock it may hold, and froze the game for good.
- The task-frozen dump also samples the render thread (`STALL render thread`).

## Honest limits

- The watchdog rules above are compile-verified on Windows; none of them has
  been seen firing on a real machine yet.

- Tested with `GE_CRASHTEST` on Windows x64 (first-chance path) and on the
  Linux x64 headless build (SIGSEGV, with read or write taken from the x86
  page fault code). The Windows SEH-only path, the stall watchdog report and
  the 32-bit builds are compile-verified only.
- The headless build has no video, so its System section holds only the lines
  logged before video init.
- On Windows the first-chance handler writes the report before anything can
  handle the fault, so an access violation that a driver catches and recovers
  from would still leave a report (the old crash.log behaved the same).
