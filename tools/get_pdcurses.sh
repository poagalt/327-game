#!/bin/sh
# b773 -- fetch and cross/native-build PDCurses for the WINDOWS target, into a gitignored
# third_party/ tree. Invoked automatically by `make windows`; safe to re-run (it does nothing
# once the library is present).
#
# WHY PDCurses AND NOT NCURSES. MSYS2 does package a mingw ncurses, but a binary linked
# against it needs the MSYS2 runtime DLLs *and* an installed terminfo database beside it --
# it is not a thing you can hand someone. PDCurses' `wincon` port talks to the Windows
# console API directly, links STATICALLY, and needs no terminfo, so the whole game ships as
# one .exe plus the sfx/ folder and runs in cmd.exe, PowerShell or Windows Terminal.
#
# The game's curses usage is entirely baseline (attron/init_pair/napms/keypad/getmaxyx/
# A_BOLD/A_DIM/A_REVERSE/KEY_ENTER), so PDCurses is a drop-in -- no source file changes.
set -e

VERSION=3.9                                   # pinned: PDCurses is stable, surprises are not
REPO=https://github.com/wmcbrine/PDCurses.git
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
THIRD="$ROOT/third_party"
SRC="$THIRD/PDCurses"
OUT="$THIRD/pdcurses-win"

CROSS="${CROSS:-x86_64-w64-mingw32-}"
CC="${CROSS}gcc"
AR="${CROSS}ar"
# llvm-mingw ships llvm-ar rather than a prefixed ar; fall back to whatever is present.
command -v "$AR" >/dev/null 2>&1 || AR="$(command -v llvm-ar || command -v ar)"

if [ -f "$OUT/lib/libpdcurses.a" ]; then
    echo "PDCurses already built at $OUT -- nothing to do."
    exit 0
fi

command -v "$CC" >/dev/null 2>&1 || {
    echo "error: $CC not found." >&2
    echo "  Linux (cross-compile):  sudo apt install g++-mingw-w64-x86-64" >&2
    echo "  Windows (MSYS2 shell):  pacman -S mingw-w64-ucrt-x86_64-gcc make git" >&2
    exit 1
}

mkdir -p "$THIRD"
if [ ! -d "$SRC" ]; then
    echo "Fetching PDCurses $VERSION..."
    git clone --depth 1 --branch "$VERSION" "$REPO" "$SRC"
fi

echo "Building PDCurses ($CC)..."
mkdir -p "$OUT/objs" "$OUT/lib" "$OUT/include"
for f in "$SRC"/pdcurses/*.c "$SRC"/wincon/*.c; do
    "$CC" -O2 -I"$SRC" -I"$SRC/wincon" -c "$f" -o "$OUT/objs/$(basename "${f%.c}").o"
done
"$AR" rcs "$OUT/lib/libpdcurses.a" "$OUT"/objs/*.o

cp "$SRC/curses.h" "$SRC/panel.h" "$OUT/include/"
# The game says `#include <ncurses.h>` in fourteen files. Rather than edit all fourteen (and
# lose the include-ORDER comments that keep MapComponents' `#define COLS 150` from rewriting
# curses' `extern int COLS`), this shim sits on the Windows include path only and forwards.
cat > "$OUT/include/ncurses.h" <<'EOF'
/* b773: Windows compatibility shim -- PDCurses' header is curses.h. Present only on the
   Windows include path (third_party/pdcurses-win/include); the Linux build never sees it
   and keeps using the system ncurses.h. */
#ifndef NCURSES_H_PDCURSES_SHIM
#define NCURSES_H_PDCURSES_SHIM
#include <curses.h>
#endif
EOF

echo "PDCurses ready: $OUT/lib/libpdcurses.a"
