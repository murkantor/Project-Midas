# package_release.ps1 - assemble the platform release folders under ./releases
#
# Usage (from the repo root):  powershell -File scripts\port\package_release.ps1 [-Name <folder>]
#
# Layout, the same one the earlier GE-menu-overhaul-*.7z drops used, once per
# pointer width (64-bit is the release; the -x86 set is the 32-bit A/B build):
#   releases\<name>\windows\    ProjectMidas.exe SDL3.dll gamecontrollerdb.txt gamecontrollerdefault.txt midas_ini_help.txt Data\
#   releases\<name>\linux\      ProjectMidas (build_deck) libSDL3.so.0 gamecontrollerdb.txt gamecontrollerdefault.txt midas_ini_help.txt Data\
#   releases\<name>\steamdeck\  the linux set + libSDL3.so.0 + run.sh
#   releases\<name>\{windows,linux,steamdeck}-x86\  the same from the 32-bit builds
#   releases\<name>\ProjectMidas-<name>-{windows,linux,steamdeck}[-x86].zip
#
# Name it after the version for a release, e.g. -Name v1.1.0 gives
# ProjectMidas-v1.1.0-windows.zip. Zips, not 7z: some players could not open 7z.
#
# RUNTIME payload only: never a ROM, midas.ini, eeprom.bin, gamecontrolleruser.txt
# or logs. The launcher is NOT bundled. Build first - this
# does not compile:
#   wsl -e bash -lc "cmake --build build_win -j 8"      (ProjectMidas.exe, mingw x86_64)
#   wsl -e bash -lc "cmake --build build_win32 -j 8"    (ProjectMidas.exe, mingw i686, GE_32BIT)
#   wsl -e bash -lc "cmake --build build_deck -j 8"     (ge, Linux x86_64 + RUNPATH $ORIGIN, so it
#                                                         finds the bundled SDL however it is started; G220)
#   wsl -e bash -lc "cmake --build build_deck32 -j 8"   (ge, Linux i686, GE_32BIT=ON, same RUNPATH)
# The Linux trees need a self-built SDL3 of their width (no libsdl3-dev on
# Ubuntu 24.04); configure them with it, e.g.
#   cmake -B build_deck -DCMAKE_BUILD_TYPE=Release -DGE_VIDEO=ON -DSDL3_LINUX_ROOT=$HOME/sdl3deck64/inst
#   cmake -B build_deck32 -DCMAKE_BUILD_TYPE=Release -DGE_VIDEO=ON -DGE_32BIT=ON -DSDL3_LINUX_ROOT=$HOME/sdl3deck/inst
# That branch copies libSDL3.so.0 beside the exe and keeps $ORIGIN in the RUNPATH.
# build_win and build_deck trees from before the 64-bit switch are i686 (CMake
# keeps the cached toolchain and SDL root): delete them and reconfigure from
# scratch with cmake/mingw-x86_64.cmake / the 64-bit SDL root. The width check
# below refuses to package a tree of the wrong width.
param(
    [string]$Name = ""
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if ($Name -eq "") {
    $branch = (git -C $root rev-parse --abbrev-ref HEAD).Trim()
    $Name = (Get-Date -Format "yyyy-MM-dd") + "-" + $branch
}
$out = Join-Path (Join-Path $root "releases") $Name
$hash = (git -C $root rev-parse --short HEAD).Trim()
# tracked files only: build folders and other untracked files are not part of the build
$dirty = if ((git -C $root status --porcelain --untracked-files=no).Length -gt 0) { " (+ uncommitted changes)" } else { "" }
$stamp = "built from $hash$dirty on $(Get-Date -Format 'yyyy-MM-dd HH:mm')"

foreach ($f in @("build_win\ProjectMidas.exe", "build_win\SDL3.dll", "build_deck\ProjectMidas",
                 "build_win32\ProjectMidas.exe", "build_win32\SDL3.dll", "build_deck32\ProjectMidas",
                 "tools\gamecontrollerdb.txt", "tools\gamecontrollerdefault.txt",
                 "tools\Data_README.txt", "tools\midas_ini_help.txt", "tools\shaders_base.txt",
                 "LICENSE", "tools\THIRD_PARTY_NOTICES.txt")) {
    if (-not (Test-Path (Join-Path $root $f))) { throw "missing $f - build first" }
}
# G138: the README stamp below names HEAD, so every binary must have been built
# at HEAD. Each build dir's generated stamp says which commit it was built from
# (PORT_BUILD_COMMIT; older stamps only have the commit count).
$wantCount = (git -C $root rev-list --count HEAD).Trim()
foreach ($b in @("build_win", "build_deck", "build_win32", "build_deck32")) {
    $hdr = Join-Path $root "$b\generated\port_buildinfo.h"
    if (-not (Test-Path $hdr)) { throw "$b has no generated\port_buildinfo.h - rebuild it first" }
    $txt = Get-Content -Raw $hdr
    if ($txt -match '#define PORT_BUILD_COMMIT "([0-9a-f]+)"') {
        if (-not "$(git -C $root rev-parse HEAD)".StartsWith($Matches[1])) { throw "$b was built at commit $($Matches[1]), HEAD is $hash - rebuild it first" }
    } elseif ($txt -match '#define PORT_BUILD_NUMBER ([0-9]+)') {
        if ($Matches[1] -ne $wantCount) { throw "$b was built at build $($Matches[1]), HEAD is $wantCount - rebuild it first" }
    }
}
# Pointer width of each binary, from the file header: a stale i686 build_win
# passes every check above, and would ship as the 64-bit release.
function ArchCheck([string]$path, [bool]$want64, [string]$hint) {
    $b = [IO.File]::ReadAllBytes($path)
    $name = Split-Path -Leaf $path
    if ($b[0] -eq 0x4D -and $b[1] -eq 0x5A) {
        $pe = [BitConverter]::ToInt32($b, 0x3C)
        $machine = [BitConverter]::ToUInt16($b, $pe + 4)
        $is64 = ($machine -eq 0x8664)
        if ($machine -ne 0x8664 -and $machine -ne 0x014C) { throw "$path has PE machine 0x$($machine.ToString('x4')) - not x86-64 or i386" }
    } elseif ($b[0] -eq 0x7F -and $b[1] -eq 0x45 -and $b[2] -eq 0x4C -and $b[3] -eq 0x46) {
        $is64 = ($b[4] -eq 2)
    } else {
        throw "$path is neither a PE nor an ELF file"
    }
    if ($is64 -ne $want64) {
        $have = if ($is64) { "64-bit" } else { "32-bit (i686)" }
        $want = if ($want64) { "64-bit" } else { "32-bit" }
        throw "$path is $have, the $want set needs it $want - $hint"
    }
}
$reconf64 = "delete the tree and reconfigure with cmake/mingw-x86_64.cmake (Windows) or the 64-bit SDL3 root (Linux)"
$reconf32 = "delete the tree and reconfigure with cmake/mingw-i686.cmake (Windows) or -DGE_32BIT=ON (Linux)"
ArchCheck (Join-Path $root "build_win\ProjectMidas.exe")   $true  "build_win is i686 - $reconf64"
ArchCheck (Join-Path $root "build_win\SDL3.dll")           $true  "build_win carries the i686 SDL3.dll - $reconf64"
ArchCheck (Join-Path $root "build_deck\ProjectMidas")      $true  "build_deck is i386 - $reconf64"
ArchCheck (Join-Path $root "build_win32\ProjectMidas.exe") $false "build_win32 is x86-64 - $reconf32"
ArchCheck (Join-Path $root "build_win32\SDL3.dll")         $false "build_win32 carries the x86-64 SDL3.dll - $reconf32"
ArchCheck (Join-Path $root "build_deck32\ProjectMidas")    $false "build_deck32 is x86-64 - $reconf32"
# the SDL3 the Linux bundles carry: the PORTABLE self-built one (2026-10-14,
# SDL2 days: Ubuntu's hard-links libsamplerate, libdecor, wayland... that SteamOS
# lacks in 32-bit - "error loading shared library libsamplerate.so.0"). On 64-bit
# that reason is gone, but bundling keeps glibc the only floor. SDL3 3.4.18
# with X11/Wayland/libdecor/ALSA/PulseAudio/D-Bus dlopen'd; it NEEDS only libc + libm.
# Built in WSL at ~/sdl3deck64 (x86_64) and ~/sdl3deck (i686, -m32; the recipe
# is the CI's SDL3 step with SDL_PULSEAUDIO(_SHARED)=ON, and for i686
# PKG_CONFIG_LIBDIR=/usr/lib/i386-linux-gnu/pkgconfig, or D-Bus is silently
# left out and the audio thread stays at normal priority). The CI step's apt
# line has the Wayland dev packages (libwayland-dev libxkbcommon-dev
# wayland-protocols libdecor-0-dev libegl-dev; :i386 for the -m32 build), and
# WaylandCheck below refuses a bundle SDL without the Wayland driver.
function FetchSdl([string]$wslPrefix, [string]$name) {
    $so = Join-Path $env:TEMP $name
    $wslso = ($so -replace '\\','/') -replace '^C:','/mnt/c'
    wsl -e bash -lc "cp `$(readlink -f $wslPrefix/lib/libSDL3.so.0) '$wslso' && strip --strip-unneeded '$wslso'"
    if (-not (Test-Path $so)) { throw "could not fetch $wslPrefix/lib/libSDL3.so.0 from WSL - build the portable SDL3 first" }
    return $so
}
$sdlso64 = FetchSdl "~/sdl3deck64/inst" "libSDL3.so.0"
$sdlso32 = FetchSdl "~/sdl3deck/inst" "libSDL3-x86.so.0"
# desktop Linux sessions are Wayland now (the Deck's desktop mode too): an SDL
# built without it falls back to XWayland, or fails where there is none
function WaylandCheck([string]$sdlso, [string]$wslPrefix) {
    $wslso = ($sdlso -replace '\\','/') -replace '^C:','/mnt/c'
    $n = "$(wsl -e bash -lc "strings '$wslso' | grep -c '^libwayland-client.so.0`$'")".Trim()
    if ($n -eq "" -or [int]$n -lt 1) { throw "$wslPrefix SDL3 has no Wayland driver - rebuild it with -DSDL_WAYLAND=ON -DSDL_WAYLAND_LIBDECOR=ON (and the Wayland dev packages)" }
}
WaylandCheck $sdlso64 "~/sdl3deck64/inst"
WaylandCheck $sdlso32 "~/sdl3deck/inst"
ArchCheck $sdlso64 $true  "~/sdl3deck64/inst holds an i386 SDL3 - rebuild it without -m32"
ArchCheck $sdlso32 $false "~/sdl3deck/inst holds an x86-64 SDL3 - rebuild it with -m32"
# G288: ge and that SDL need the BUILD host's glibc (2.38 on Ubuntu 24.04), not
# "any Linux" - read the real floor from their imports and say it in the bundles
function GlibcNote([string]$buildDir, [string]$sdlso) {
    $wslge = ((Join-Path $root "$buildDir\ProjectMidas") -replace '\\','/') -replace '^C:','/mnt/c'
    $wslso = ($sdlso -replace '\\','/') -replace '^C:','/mnt/c'
    $glibc = "$(wsl -e bash -lc "objdump -T '$wslge' '$wslso' 2>/dev/null | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1")".Trim() -replace '^GLIBC_',''
    if ($glibc -ne "") { return "glibc $glibc or newer" } else { return "the build machine's glibc or newer" }
}

if (Test-Path $out) { Remove-Item -Recurse -Force $out }

function Common([string]$dir) {
    New-Item -ItemType Directory -Force (Join-Path $dir "Data\Textures\Base") | Out-Null
    New-Item -ItemType Directory -Force (Join-Path $dir "Data\Textures\Options") | Out-Null
    Copy-Item (Join-Path $root "tools\gamecontrollerdb.txt")      $dir
    Copy-Item (Join-Path $root "tools\gamecontrollerdefault.txt") $dir
    Copy-Item (Join-Path $root "tools\Data_README.txt") (Join-Path $dir "Data\README.txt")
    Copy-Item (Join-Path $root "tools\shaders_base.txt") (Join-Path $dir "Data\shaders_base.txt")   # shader prewarm list (scripts/port/record_shaders.sh)
    Copy-Item (Join-Path $root "tools\midas_ini_help.txt")  $dir
    Copy-Item (Join-Path $root "LICENSE") (Join-Path $dir "LICENSE.txt")
    Copy-Item (Join-Path $root "tools\THIRD_PARTY_NOTICES.txt") $dir
    "Project Midas - $Name`r`n$stamp`r`n`r`nProject Midas is a PC port of GoldenEye 007. It needs your own GoldenEye 007 (USA) cart image.`r`n`r`n1. Put the cart image in the Data folder (see Data/README.txt).`r`n2. Run the game.`r`n`r`nSettings are in midas.ini, written on first run. Delete it to restore the defaults. See midas_ini_help.txt for every setting.`r`n`r`nLICENSE.txt covers the Project Midas code. Third-party code keeps its own license; see THIRD_PARTY_NOTICES.txt.`r`n" |
        Set-Content -Encoding ASCII (Join-Path $dir "README.txt")
}

# One set per pointer width: $suffix "" is the 64-bit release, "-x86" the
# 32-bit A/B build (G220 RUNPATH $ORIGIN exe + portable SDL3 in both).
function PlatformSet([string]$suffix, [string]$winDir, [string]$deckDir, [string]$sdlso, [string]$arch, [string]$sysSdl) {
    $glibcNote = GlibcNote $deckDir $sdlso

    $win = Join-Path $out "windows$suffix"; Common $win
    Copy-Item (Join-Path $root "$winDir\ProjectMidas.exe") $win
    Copy-Item (Join-Path $root "$winDir\SDL3.dll") $win
    if (Test-Path (Join-Path $root "$winDir\ProjectMidas.syms")) { Copy-Item (Join-Path $root "$winDir\ProjectMidas.syms") $win }   # crash reports name frames from it
    # the soft reset's range table for THIS exe (docs/port/soft-reset.md);
    # without it soft reset is unavailable
    if (Test-Path (Join-Path $root "$winDir\ge.snap")) {
        Copy-Item (Join-Path $root "$winDir\ge.snap") $win
    } else {
        Write-Warning "$winDir\ge.snap missing - this package has no soft reset"
    }

    $lin = Join-Path $out "linux$suffix"; Common $lin
    # 2026-10-18: a Linux user got 'libSDL2-2.0.so.0 missing' (a 64-bit distro has no
    # i386 SDL). Ship the deck's RUNPATH $ORIGIN exe and the portable SDL3 here too.
    Copy-Item (Join-Path $root "$deckDir\ProjectMidas") $lin
    if (Test-Path (Join-Path $root "$deckDir\ProjectMidas.syms")) { Copy-Item (Join-Path $root "$deckDir\ProjectMidas.syms") $lin }   # crash reports name frames from it
    Copy-Item $sdlso (Join-Path $lin "libSDL3.so.0")
    "Needs a $arch Linux with $glibcNote. SDL3 is bundled.`r`nIf ./ProjectMidas says 'Permission denied': chmod +x ProjectMidas (the archive does not keep the exec bit).`r`n" | Add-Content -Encoding ASCII (Join-Path $lin "README.txt")

    $deck = Join-Path $out "steamdeck$suffix"; Common $deck
    Copy-Item (Join-Path $root "$deckDir\ProjectMidas") $deck
    if (Test-Path (Join-Path $root "$deckDir\ProjectMidas.syms")) { Copy-Item (Join-Path $root "$deckDir\ProjectMidas.syms") $deck }   # crash reports name frames from it
    Copy-Item $sdlso (Join-Path $deck "libSDL3.so.0")
    "Needs $glibcNote (an older SteamOS fails with 'GLIBC_... not found').`r`nStart it with: sh run.sh  (or chmod +x run.sh ProjectMidas once - the archive does not keep the exec bit).`r`n" | Add-Content -Encoding ASCII (Join-Path $deck "README.txt")
    # LF line endings: this runs on the deck
    [IO.File]::WriteAllText((Join-Path $deck "run.sh"),
        "#!/bin/sh`n# Steam Deck / $arch Linux with ${glibcNote}: run the game with the bundled SDL.`n# If the bundled SDL needs a library this system lacks, fall back to the`n# system SDL3 ($sysSdl) if it has one.`ncd `"`$(dirname `"`$0`")`"`nchmod +x ./ProjectMidas 2>/dev/null`nif LD_LIBRARY_PATH=. ldd ./ProjectMidas 2>/dev/null | grep -q `"not found`"; then`n    echo `"run.sh: bundled SDL3 is missing a dependency here; using the system SDL3`" >&2`n    exec ./ProjectMidas `"`$@`"`nfi`nLD_LIBRARY_PATH=.; export LD_LIBRARY_PATH`nexec ./ProjectMidas `"`$@`"`n")
}
PlatformSet "" "build_win" "build_deck" $sdlso64 "64-bit" "sdl3"
PlatformSet "-x86" "build_win32" "build_deck32" $sdlso32 "32-bit-capable" "lib32-sdl3"

# each zip holds one top folder named like the zip; entry names use '/' so
# Linux unzip sees folders (Compress-Archive on PowerShell 5 writes '\')
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
foreach ($p in @("windows", "linux", "steamdeck", "windows-x86", "linux-x86", "steamdeck-x86")) {
    $base = "ProjectMidas-$Name-$p"
    $arc = Join-Path $out "$base.zip"
    $src = Join-Path $out $p
    $zip = [IO.Compression.ZipFile]::Open($arc, [IO.Compression.ZipArchiveMode]::Create)
    try {
        Get-ChildItem -Recurse $src | ForEach-Object {
            $rel = $_.FullName.Substring($src.Length + 1) -replace '\\', '/'
            if ($_.PSIsContainer) {
                [void]$zip.CreateEntry("$base/$rel/")
            } else {
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, "$base/$rel", [IO.Compression.CompressionLevel]::Optimal)
            }
        }
    } finally {
        $zip.Dispose()
    }
}

Get-ChildItem -Recurse $out | Where-Object { -not $_.PSIsContainer } |
    ForEach-Object { "{0,10}  {1}" -f $_.Length, $_.FullName.Substring($out.Length + 1) }
"-> $out"
