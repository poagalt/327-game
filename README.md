# 327game

**The 327 Dungeon**, a terminal roguelike in C++ and curses. It started life as an Iowa State
COM S 327 assignment and went feral.

Nine floors down, each one rebuilt every time you arrive. A shopkeeper who meets you at the
stairs. Artifact guardians on the deep floors, each with its own way of fighting. Bows, crossbows,
and slings with their own ammo, off-hand weapons, and gear that does something rather than adding
a number. Then, once the ninth floor is clear, the Ascent: nine layers back up, and the more
artifacts you carry, the harder they get. Death is permanent.

## Download (Windows)

Download the `-windows-x64.zip` from the latest
[release](https://github.com/poagalt/327-game/releases), unzip it, and run `game.exe` from
Windows Terminal, PowerShell, or cmd. It is one static exe with no installer and no DLLs. Keep
the `sfx` folder beside it, or the game plays without sound.

**Windows will warn that the publisher cannot be verified.** The exe is not code-signed. Every
line of it is in this repo if you would rather build it yourself, and each release carries a
`SHA256SUMS.txt` to check the download against:

```powershell
Get-FileHash .\327game-*-windows-x64.zip -Algorithm SHA256
```

## Playing

Give it a big terminal: at least **172 columns by 37 rows**, or text wraps onto the map. It asks
for fullscreen when it starts.

The title screen shows the basic keys, and `?` lists every control during a run. Movement is the
numpad, or the arrow keys with Home, PgUp, End, and PgDn for the diagonals. `esc` quits.

`--skip-intro` starts a run without the title screen.

## Building from source

**Linux and macOS** need g++ and curses:

```sh
make
./build/game
```

Sound plays through `aplay` (alsa-utils on Linux). Without it the game falls back to the
terminal bell.

**Windows**: `make windows` builds `build/win/game.exe`. The first time, it fetches and builds
PDCurses into `third_party/`, which needs `git` and a network connection once. Any mingw-w64
toolchain works:

* **Cross-compile from Linux**: `sudo apt install g++-mingw-w64-x86-64`, then `make windows`.
* **Natively on Windows**, in an MSYS2 UCRT64 shell (`pacman -S mingw-w64-ucrt-x86_64-gcc make
  git`) or in [w64devkit](https://github.com/skeeto/w64devkit): `make windows CROSS=`.

Either build finds `sfx/` from the checkout, so you can play it in place. The two targets keep
separate object directories (`build/` and `build/win/`), so one checkout can build both without
a `make clean` in between.

## Where things are

    src/entities/GameData.cpp    the monster and item catalogs; stats are tuned here
    src/entities/Guardians.cpp   the artifact guardians
    src/entities/AscentData.cpp  the Ascent's bestiary
    src/core/GameConstants.hpp   every other tunable number
    sfx/                         the sound effects (sfx/muffled/ plays while you are invisible)

Catalog stats are ranges written `"lo..hi"` and rolled on every use. A bare `"12"` is fixed.

## Licence

MIT. See [LICENSE](LICENSE).

Plenty of items and monsters are named after other games, books, and films. Those names belong to
their owners, and this game is not affiliated with or endorsed by any of them.
