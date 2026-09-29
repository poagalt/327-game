# ---- target selection (b773) ----------------------------------------------
# `make`          -> the host build (Linux/macOS, system ncurses)      -> build/game
# `make windows`  -> a native Windows .exe (mingw-w64 + PDCurses)      -> build/win/game.exe
#
# `make windows` re-enters this Makefile with TARGET_OS=windows, which swaps the compiler,
# the curses library and the sound library, and -- importantly -- gives the Windows build its
# OWN object directory. Sharing build/ would let a Linux .o satisfy a Windows link (or the
# reverse) and produce a binary that is half one platform: the .d files carry no target, so
# make cannot tell the two apart on its own.
TARGET_OS ?= host

ifeq ($(TARGET_OS),windows)
  # The mingw-w64 prefix. Override for a 32-bit or differently-named toolchain, e.g.
  #   make windows CROSS=i686-w64-mingw32-
  CROSS ?= x86_64-w64-mingw32-
  CC     = $(CROSS)g++
  BUILD  = build/win
  EXEC   = game.exe
  PDC    = third_party/pdcurses-win
  # -static: libstdc++/libgcc/winpthread go INSIDE the exe, so the thing that lands on the
  # Windows box is one file with no DLLs to chase. -lwinmm is the waveOut sound back end;
  # -lshell32 is b774's SHGetFolderPathA, which is how you ask Windows where "Documents"
  # actually is when OneDrive has redirected it (both are in-box system DLLs, so the binary
  # stays dependency-free).
  LDLIBS         = -L$(PDC)/lib -lpdcurses -lwinmm -lshell32 -static
  EXTRA_INCLUDES = -I$(PDC)/include
else
  CC             = g++
  BUILD          = build
  EXEC           = game
  LDLIBS         = -lcurses
  EXTRA_INCLUDES =
endif

# -MMD -MP makes the compiler emit a .d file of every header each .o depends on
# (including transitive includes), so editing any header rebuilds exactly what
# needs it. The old hand-written dependency lists were incomplete, which left
# stale objects with a mismatched sizeof(Dungeon) -> crashes.
# Embed the current git commit so the -d debug log can record exactly which build a
# playtest ran on (falls back to "unknown" outside a git checkout).
GITVER := $(shell git rev-parse --short HEAD 2>/dev/null || echo unknown)
# NB: deliberately the SAME flags on both targets (no -O2 on Windows). The owner balances this
# game by feel off the host build; a differently-optimised Windows binary is a second thing to
# have to trust.
CFLAGS=-g -MMD -MP -DGIT_COMMIT='"$(GITVER)"'

# Ensure the build output directory exists (runs at Makefile parse time).
$(shell mkdir -p $(BUILD))

# Every .cpp anywhere under src/ is part of the game -- new files, and new SUBFOLDERS, join
# the build automatically (b709 grouped the tree into core/ world/ entities/ turn/ ui/ save/).
# Every source directory is also an include directory, so the bare `#include "Items.hpp"`
# style used throughout keeps working and no source file had to change to be moved.
SRCS = $(shell find src -name '*.cpp')
SRCDIRS = $(shell find src -type d)
# EXTRA_INCLUDES first: on the Windows target it holds PDCurses' headers plus the ncurses.h
# shim that forwards to curses.h, so the fourteen `#include <ncurses.h>` lines resolve there.
INCLUDES = $(EXTRA_INCLUDES) $(addprefix -I,$(SRCDIRS))
# Object files stay FLAT in $(BUILD) (basenames are unique across the tree); vpath is what lets
# the one pattern rule below find a .cpp in whichever subfolder it now lives in.
vpath %.cpp $(SRCDIRS)
OBJECTS = $(addprefix $(BUILD)/,$(notdir $(SRCS:.cpp=.o)))

all: $(BUILD)/$(EXEC)

$(BUILD)/$(EXEC): $(OBJECTS)
	$(CC) $(CFLAGS) $(OBJECTS) -o $@ $(LDLIBS)

$(BUILD)/%.o: %.cpp
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

# Pull in the auto-generated header dependencies (silently absent on a clean build).
-include $(OBJECTS:.o=.d)

# ---- the Windows build (b773) ---------------------------------------------
# Fetches + builds PDCurses on first use (into the gitignored third_party/), then re-enters
# with the Windows toolchain. Works BOTH ways round: cross-compiling here on Linux
# (apt install g++-mingw-w64-x86-64) and natively in an MSYS2 shell on the Windows box
# (pacman -S mingw-w64-ucrt-x86_64-gcc make git, then `make windows CROSS=`).
# Ship build/win/game.exe together with the sfx/ folder beside it.
windows:
	@./tools/get_pdcurses.sh
	@$(MAKE) --no-print-directory TARGET_OS=windows all
	@echo "Built build/win/game.exe -- copy it and the sfx/ folder to the Windows machine."

# ---- tools/ (batch 704) ---------------------------------------------------
# The item page's data generator links every game object EXCEPT Main.o (it brings its own
# main) so its numbers are the shipped generator's own output. `make tools`, or just run
# ./tools/regen_item_page.sh which does the build, the sim and the HTML in one step.
TOOL_OBJECTS = $(filter-out $(BUILD)/Main.o,$(OBJECTS))

$(BUILD)/item_odds: tools/item_odds.cpp $(TOOL_OBJECTS)
	$(CC) $(CFLAGS) $(INCLUDES) $< $(TOOL_OBJECTS) -o $@ $(LDLIBS)

tools: $(BUILD)/item_odds

.PHONY: clean all tools windows
clean:
	rm -f build/$(EXEC) build/item_odds build/*.o build/*.d
	rm -rf build/win
