#ifndef PLATFORM_HPP
#define PLATFORM_HPP

// b773 -- THE ONE PLACE THE GAME ASKS THE OPERATING SYSTEM A QUESTION.
//
// The Windows build (mingw-w64 + PDCurses, `make windows`) needs no #ifdef anywhere in the
// game proper: curses is swapped at link time, sound has its own back end inside Sound.cpp,
// and every remaining POSIX call -- the home directory, creating the save/log folder -- is
// behind the three functions below. If a new call reaches for <unistd.h>, <dirent.h> or
// <sys/stat.h>, it belongs here instead, or the port quietly grows a second front.

// The user's home directory: $HOME on Unix, %USERPROFILE% (else %HOMEDRIVE%%HOMEPATH%) on
// Windows. NEVER NULL -- falls back to "." exactly as the old inline `home ? home : "."`
// guards at each call site did, so a stripped environment still writes somewhere valid.
const char* platformHomeDir();

// mkdir -p: creates every missing component of `path`, and treats "it already exists" as
// success. The POSIX code this replaces created only the LEAF (`mkdir(dir, 0755)`), which
// worked solely because the owner runs from ~/Documents/327game so the parent always
// existed. A Windows player unzipping the game anywhere else has no such luck -- saving
// would have failed silently, since neither call site checks the return.
void platformMakeDirs(const char* path);

// True if the file exists and can be opened for reading. (POSIX access(path, R_OK); the
// Windows CRT's _access has no X_OK, so "can I execute this" is not offered here -- the one
// caller that wanted it was the Unix-only sound-player probe.)
bool platformFileReadable(const char* path);

// b774 -- the directory the RUNNING EXECUTABLE sits in, with no trailing separator. NEVER
// NULL (falls back to "."). b773 looked for sfx/ relative to the WORKING directory only, so
// the sound system went silent the moment the .exe was launched any way other than from the
// repo root -- double-clicked in Explorer, or run after a `cd build\win`, both of which are
// the natural things to do with a shipped game.exe. An asset path anchored to the binary is
// launch-method-proof; the cwd candidates stay first so a dev tree still wins.
const char* platformExeDir();

// b779 (owner: "make the game open in a fullscreen terminal on windows or linux") -- ask the
// TERMINAL to go fullscreen, once, at launch. Must run BEFORE initscr: curses reads the
// screen size when it takes the tty, so the growing has to be over by then (this call also
// waits out the resize). On Windows it only ever acts on a window it can PROVE is hosting
// the game (the classic conhost window, or a Windows Terminal window in the foreground) --
// the fullscreen toggle is a synthesized Alt+Enter, which both hosts consume themselves, and
// an unrecognized host (an IDE's embedded terminal) gets at most a harmless maximize of the
// hidden console window. On Unix it emits the XTWINOPS maximize+fullscreen escapes and lets
// emulators that disable window ops ignore them. Best-effort by design: a refusal anywhere
// leaves the terminal exactly as it was and the game runs on at whatever size it has.
void platformEnterFullscreen();

// b774 -- the user's DOCUMENTS folder (saves and debug logs live under it). On Unix this is
// plain $HOME/Documents, exactly what the two call sites spelled out by hand before. On
// Windows it is the SHELL's answer, not $USERPROFILE/Documents: with OneDrive's Known Folder
// Move on -- which is the default on a new Windows 11 box, and IS on the owner's -- the real
// Documents folder is %USERPROFILE%\OneDrive\Documents, and the hand-built path pointed at an
// empty sibling that nothing else on the machine uses. Saves written there are invisible to
// `-l` from the game the owner actually plays. NEVER NULL.
const char* platformDocumentsDir();

#endif
