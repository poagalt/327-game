#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>  // GetModuleFileNameA -- the running .exe's own path
#include <shlobj.h>   // SHGetFolderPathA / CSIDL_PERSONAL -- the REAL Documents folder
#include <direct.h>   // _mkdir (one argument -- no mode)
#include <io.h>       // _access
#define ACCESS   _access
#define MKDIR(p) _mkdir(p)
#define R_OK_BIT 4    // the Windows CRT spells R_OK as the literal 4; X_OK does not exist
#else
#include <unistd.h>
#include <sys/stat.h>
#define ACCESS   access
#define MKDIR(p) mkdir((p), 0755)
#define R_OK_BIT R_OK
#endif

#include "Platform.hpp"

const char* platformHomeDir() {
#ifdef _WIN32
    // %USERPROFILE% is what every Windows shell sets; %HOMEDRIVE%+%HOMEPATH% is the
    // fallback for the stripped environments (some service/scheduled-task contexts) that
    // set only those. Assembled once into a static buffer -- the callers snprintf straight
    // out of it and never free it, matching getenv's contract.
    const char* up = getenv("USERPROFILE");
    if(up && *up) return up;
    const char* drive = getenv("HOMEDRIVE");
    const char* path  = getenv("HOMEPATH");
    if(drive && *drive && path && *path) {
        static char joined[512];
        snprintf(joined, sizeof(joined), "%s%s", drive, path);
        return joined;
    }
#else
    const char* home = getenv("HOME");
    if(home && *home) return home;
#endif
    return "."; // the working directory: always writable enough to not lose a save
}

void platformMakeDirs(const char* path) {
    char buf[600];
    snprintf(buf, sizeof(buf), "%s", path);
    // Walk the string creating each prefix in turn. Start at 1 so a leading '/' (Unix root)
    // is never itself a target, and skip the "C:" of a Windows drive letter for the same
    // reason -- mkdir("C:") fails and would abort the walk before it began.
    size_t start = 1;
#ifdef _WIN32
    if(buf[0] && buf[1] == ':') start = 3; // "C:\" -- the drive root always exists
#endif
    for(size_t i = start; buf[i]; i++) {
        if(buf[i] != '/' && buf[i] != '\\') continue;
        char sep = buf[i];
        buf[i] = '\0';
        MKDIR(buf);   // EEXIST is the common case and is not an error here
        buf[i] = sep;
    }
    MKDIR(buf);       // and the leaf itself
}

bool platformFileReadable(const char* path) {
    return ACCESS(path, R_OK_BIT) == 0;
}

// b774: where the running binary lives. Resolved once into a static buffer (same contract as
// getenv: the callers snprintf straight out of it and never free it).
const char* platformExeDir() {
    static char dir[600];
    static bool resolved = false;
    if(resolved) { return dir; }
    resolved = true;
    dir[0] = '\0';
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(NULL, dir, (DWORD) sizeof(dir));
    if(n == 0 || n >= sizeof(dir)) { dir[0] = '\0'; }
#else
    ssize_t n = readlink("/proc/self/exe", dir, sizeof(dir) - 1);
    if(n > 0) { dir[n] = '\0'; } else { dir[0] = '\0'; }
#endif
    // Chop the basename. Both separators are checked because a Windows path may carry either.
    char* cut = NULL;
    for(char* p = dir; *p; p++) { if(*p == '/' || *p == '\\') { cut = p; } }
    if(cut) { *cut = '\0'; }
    if(!dir[0]) { snprintf(dir, sizeof(dir), "."); } // unknowable: behave exactly as before
    return dir;
}

// b779: fullscreen at launch. Two hosts matter on Windows and they need opposite tools --
// yet share one: Alt+Enter is the built-in fullscreen toggle of BOTH the classic conhost
// and Windows Terminal, and both consume the chord themselves (nothing lands in the game's
// input queue, which has not even been opened yet). What differs is finding the window:
// under conhost GetConsoleWindow() IS the visible window; under Windows Terminal (the
// Windows 11 default) it is a hidden ConPTY stub and the visible window belongs to another
// process, recognizable only by its class. Injection is gated on the FOREGROUND window
// being one of those two -- at process start ours is foreground in any normal launch, and
// an unrecognized foreground (an IDE's embedded terminal, where fullscreen would be wrong
// anyway) falls back to maximizing the console window, a no-op when that window is hidden.
// b791 (owner round-76): "when the game ends the powershell doesn't show tabs anymore -- it
// seems stuck in full screen." b779 toggled the HOST fullscreen and never toggled it back, so
// the shell the player returns to is still the game's window state. What EnterFullscreen did
// is remembered here and undone by an atexit handler -- atexit because the game quits through
// a dozen direct exit(0) sites (death screens, quit confirms, the collapse), and DebugLog.cpp
// already leans on the same guarantee. 0 = nothing to undo, 1 = fullscreen toggle, 2 = the
// Windows maximize fallback.
static int g_fsUndo = 0;

static void platformRestoreWindow() {
#ifdef _WIN32
    if(g_fsUndo == 0) { return; }
    HWND con = GetConsoleWindow();
    if(!con) { return; }
    if(g_fsUndo == 2) {
        if(IsZoomed(con)) { ShowWindow(con, SW_RESTORE); }
        return;
    }
    // The same foreground gate as entry: quitting is a keypress, so in any normal exit the
    // game's host IS the foreground window. An unrecognized foreground means the player
    // switched hosts on us -- injecting a chord there would toggle some other window.
    HWND fg = GetForegroundWindow();
    bool ours = fg && fg == con;
    if(fg && !ours) {
        char cls[64] = "";
        GetClassNameA(fg, cls, (int) sizeof(cls));
        ours = strcmp(cls, "CASCADIA_HOSTING_WINDOW_CLASS") == 0;
    }
    if(!ours) { return; }
    // Only if the window is still covering the monitor: if the player left fullscreen
    // themselves mid-game, a second Alt+Enter would put them BACK in.
    RECT wr = {};
    MONITORINFO mi; mi.cbSize = sizeof(mi);
    bool full = GetWindowRect(fg, &wr)
             && GetMonitorInfoA(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi)
             && wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top
             && wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
    if(!full) { return; }
    INPUT in[4] = {};
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_MENU;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_RETURN;
    in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = VK_RETURN; in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = VK_MENU;   in[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, in, sizeof(INPUT));
#else
    if(g_fsUndo == 0) { return; }
    if(!isatty(1)) { return; }
    // Entry ran maximize-then-fullscreen; leaving runs the same pair backward. An emulator
    // that ignored the entry escapes ignores these too. (The one edge accepted here: a
    // terminal the USER had fullscreened before launch gets windowed at exit -- entry cannot
    // read the prior state without a racy tty round-trip, so the undo cannot know either.)
    fputs("\x1b[10;0t\x1b[9;0t", stdout);
    fflush(stdout);
#endif
}

void platformEnterFullscreen() {
#ifdef _WIN32
    HWND con = GetConsoleWindow();
    if(!con) { return; }                    // no console attached: nothing to grow
    HWND fg = GetForegroundWindow();
    bool ours = fg && fg == con;            // classic conhost hosting us
    if(fg && !ours) {
        char cls[64] = "";
        GetClassNameA(fg, cls, (int) sizeof(cls));
        ours = strcmp(cls, "CASCADIA_HOSTING_WINDOW_CLASS") == 0; // Windows Terminal
    }
    bool acted = false;
    if(ours) {
        // Already covering the whole monitor? Then the toggle would leave fullscreen.
        RECT wr = {};
        MONITORINFO mi; mi.cbSize = sizeof(mi);
        bool full = GetWindowRect(fg, &wr)
                 && GetMonitorInfoA(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi)
                 && wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top
                 && wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
        if(!full) {
            INPUT in[4] = {};
            in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_MENU;
            in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_RETURN;
            in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = VK_RETURN; in[2].ki.dwFlags = KEYEVENTF_KEYUP;
            in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = VK_MENU;   in[3].ki.dwFlags = KEYEVENTF_KEYUP;
            acted = SendInput(4, in, sizeof(INPUT)) == 4;
        }
    } else if(IsWindowVisible(con)) {
        acted = ShowWindow(con, SW_MAXIMIZE) != 0; // some other visible host: at least maximize
    }
    // The host animates into fullscreen and only then grows the console grid; initscr must
    // not run until that has settled or curses sizes the screen off the OLD grid. Wait for
    // two consecutive reads to agree on a size that differs from the starting one -- capped,
    // because a host that refused the toggle never changes at all.
    HANDLE out = acted ? GetStdHandle(STD_OUTPUT_HANDLE) : INVALID_HANDLE_VALUE;
    CONSOLE_SCREEN_BUFFER_INFO first, prev, cur;
    if(out != INVALID_HANDLE_VALUE && out != NULL && GetConsoleScreenBufferInfo(out, &first)) {
        prev = first;
        for(int waited = 0; waited < 700; waited += 50) {
            Sleep(50);
            if(!GetConsoleScreenBufferInfo(out, &cur)) { break; }
            bool same    = cur.srWindow.Right  == prev.srWindow.Right
                        && cur.srWindow.Bottom == prev.srWindow.Bottom
                        && cur.srWindow.Left   == prev.srWindow.Left
                        && cur.srWindow.Top    == prev.srWindow.Top;
            bool changed = cur.srWindow.Right  != first.srWindow.Right
                        || cur.srWindow.Bottom != first.srWindow.Bottom;
            if(same && changed) { break; }  // grew, and held still for a beat: settled
            prev = cur;
        }
    }
#else
    // Only when stdout really is the terminal -- a redirected stream must not get escapes.
    if(!isatty(1)) { return; }
    // XTWINOPS: CSI 9;1 t = maximize, CSI 10;1 t = fullscreen, in that order so an emulator
    // honoring only one still grows and where both work the later (fullscreen -- the ask)
    // wins. Emulators that support neither, or ship with window ops disabled (stock xterm),
    // ignore them silently -- that is their user's configuration speaking, and the game
    // runs on at whatever size it has.
    fputs("\x1b[9;1t\x1b[10;1t", stdout);
    fflush(stdout);
    usleep(200 * 1000); // one beat for the WM, so ncurses reads the grown size
#endif
}

// b774: the user's Documents folder. See Platform.hpp for why Windows may NOT just glue
// "/Documents" onto the home directory.
const char* platformDocumentsDir() {
    static char dir[600];
    static bool resolved = false;
    if(resolved) { return dir; }
    resolved = true;
#ifdef _WIN32
    // SHGetFolderPathA is the compatibility shim over SHGetKnownFolderPath(FOLDERID_Documents);
    // it is present on every Windows the game can run on and needs only shell32, which the
    // Windows link line already carries. CSIDL_PERSONAL follows a OneDrive redirect.
    if(SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, 0, dir)) && dir[0]) { return dir; }
    // Redirection unreadable (a stripped service context): fall back to the old hand-built path
    // rather than refusing to save.
    snprintf(dir, sizeof(dir), "%s/Documents", platformHomeDir());
#else
    snprintf(dir, sizeof(dir), "%s/Documents", platformHomeDir());
#endif
    return dir;
}
