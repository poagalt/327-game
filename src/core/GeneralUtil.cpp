#include <stdlib.h>
#include <stdio.h>
#include <string>
#include <stdexcept>
#include <chrono>
#include <ncurses.h>
#include "GeneralUtil.hpp"
#include "GameConstants.hpp"

// b555: reproducible world seed. Dormant by default (generateStart uses time(NULL)); set via
// --seed N or a test harness to reproduce a whole run/dungeon from a fixed seed.
bool g_worldSeedSet = false;
unsigned long g_worldSeed = 0;
void setWorldSeed(unsigned long s) { g_worldSeed = s; g_worldSeedSet = true; }

int generateValue(int min, int max) {
    return min + (rand() % ((max + 1) - min));
}

// Milliseconds since THIS PROCESS STARTED, for short on-screen flash windows (damage
// flashes, the monster "notice" alert, the Heart tale's ninety seconds). Used so those
// effects expire on a real wall clock, independent of how many turns or repaints happen in
// between; every one of the 40-odd callers reads a DIFFERENCE or sets a deadline, and no
// value derived from this clock is ever written to a save (SaveState zeroes the one flash
// field that survives a load), so the zero point is free to be process-local.
//
// b773 -- and it has to be. This used to be gettimeofday's ms since the UNIX epoch, ~1.7e12,
// which does not fit the `long` this returns on Windows (LLP64: long is 32 bits). Counting
// from process start keeps the value small -- 24 days of unbroken play before it could wrap
// an int32 -- and drops the last <sys/time.h> in the tree. steady_clock, not system_clock,
// so a clock adjustment mid-run cannot make a flash hang or expire early.
long nowMs() {
    using namespace std::chrono;
    static const steady_clock::time_point base = steady_clock::now();
    return (long) duration_cast<milliseconds>(steady_clock::now() - base).count();
}

int clamp(double val, double min, double max) { 
    return val < min ? min : val > max ? max : val; 
}

int max(int val1, int val2) {
    return val1 > val2 ? val1 : val2;
}

int min(int val1, int val2) {
    return val1 > val2 ? val2 : val1;
}

// A yes/no prompt accepts Enter as 'y': either newline code or the keypad Enter key.
// b774: ...and PADENTER, which is how PDCurses reports the NUMERIC KEYPAD's Enter -- a
// separate code from KEY_ENTER (0x1cb vs 0x157), not an alias for it. This game is played on
// the numpad, so the numpad's Enter is the one under the player's hand, and on Windows it was
// the one key that did nothing: terminfo folds it into KEY_ENTER on Unix and the split never
// showed. PDCurses-only, hence the guard -- ncurses has no such constant.
bool isYesKey(int c) {
    return c == 'y' || c == 'Y' || c == '\n' || c == '\r' || c == KEY_ENTER
#ifdef PADENTER
           || c == PADENTER
#endif
        ;
}

int charToInt(char c) {
    if(c == 'q' || c == '-') {
        return ESC_SENTINEL; // 'q' (or its '-' alias) cancels a menu (esc quits the game)
    }
    std::string str = ""; str += c;
    int ret = -1;
    try {
        ret = std::stoi(str);
    } catch(std::invalid_argument) {
        return -1;
    }
    return ret;
}

int charToInt2(char c) {
    if(c == 'q' || c == '-') {
        return ESC_SENTINEL; // 'q' (or its '-' alias) cancels a menu (esc quits the game)
    }
    switch(c) {
        case 'a':
            return 0;
        case 'b':
            return 1;
        case 'c':
            return 2;
        case 'd':
            return 3;
        case 'e':
            return 4;
        case 'f':
            return 5;
        case 'g':
            return 6;
        case 'h':
            return 7;
        case 'i':
            return 8;
        case 'j':
            return 9;
        case 'k':
            return 10;
        case 'l':
            return 11;
        case 'm':
            return 12; // extra ring slots opened by the One Ring
        case 'n':
            return 13;
    }
    return -1;
}

void* mallocPlus(int bytes) {
    void* ptr = malloc(bytes);
    if(!ptr) {
        perror("bad memory allocation");
        exit(1);
    }
    return ptr;
}