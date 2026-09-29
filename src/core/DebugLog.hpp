#ifndef DEBUGLOG_H
#define DEBUGLOG_H
#include "MapComponents.hpp"

// Optional play-by-play debug log, enabled with the "-d" CLI flag. When on, a single
// timestamped file is opened for the whole play session and appended to as the game runs:
// a header records the build commit and start time, each dungeon level is dumped the first
// time it is entered as a structured data record (player pos, per-tile hardness grid, room
// rectangles, stair coordinates -- the same fields DungeonWriter::writeDungeon serializes,
// not a glyph picture), and every player turn on a dungeon floor records the turn number,
// the full player state, every monster on the level, and the action taken.
// All calls are no-ops unless -d was passed, so they are cheap to leave in the hot path.

void debugSetEnabled(bool on);                 // remember the -d flag (call during arg parse)
bool debugEnabled();                           // true once -d is set and the file is open
bool debugRequested();                         // b833: -d was passed (even if the file failed to open)
void debugInit();                              // open the per-session file + write the header
void debugLogLevelMap(const Dungeon& d);       // dump the current level as a structured data record
void debugLogTurn(const Dungeon& d, int turn, const char* action); // per-turn state snapshot
void debugLogEvent(const char* fmt, ...);      // free-form event line (combat, pickups, deaths, gen)
void debugClose();                             // flush + close the file at exit

#endif
