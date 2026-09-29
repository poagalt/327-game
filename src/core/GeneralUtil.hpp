#ifndef GENERALUTIL_H
#define GENERALUTIL_H

int generateValue(int min, int max);
// b555: reproducible world seed -- when set (via --seed N or a test harness), generateStart
// seeds the RNG with this instead of time(NULL) so a whole run/dungeon can be reproduced.
extern bool g_worldSeedSet;
extern unsigned long g_worldSeed;
void setWorldSeed(unsigned long s);
long nowMs(); // wall-clock milliseconds, for short real-time on-screen flash windows
int clamp(double val, double min, double max);
void* mallocPlus(int bytes);
// True for any key that means "yes" at a confirm prompt ('y'/'Y'/Enter).
bool isYesKey(int c);
int charToInt(char c);
int charToInt2(char c);
int max(int val1, int val2);
int min(int val1, int val2);

#endif