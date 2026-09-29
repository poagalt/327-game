#ifndef SAVESTATE_H
#define SAVESTATE_H

#include <stddef.h>
#include "MapComponents.hpp"

// Whole-game snapshots for TESTING: 'p' in-game writes one file capturing everything --
// the player (gear, pack, statuses, upgrades), every generated level (terrain, fog,
// monsters with all guardian state, items on the ground), and the run-wide dungeon
// bookkeeping (shop stock, artifact drought, heart floor, cleared layers). 'n' in-game
// (with confirmation) or the -l launch flag restores the most recent one. Files live in
// ~/Documents/327game/saves/save_<epoch>.sav. NOT savescumming-proof and NOT versioned
// across data-file edits: loading validates only the object count, so keep saves and
// data files in step.

// Snapshots the whole game into a fresh save file. Reports the path written via
// outPath (for the status message). Returns false on any I/O failure.
bool saveGameState(Dungeon* d, char* outPath, size_t outLen);

// Restores a save file over a post-generateStart dungeon (the data files must already be
// parsed -- items on the ground are stored as indices into d->errorCheck). Frees every
// generated level's arrays first. Returns false (dungeon untouched or partially freed --
// abort to a fresh run) on a bad/missing/mismatched file.
bool loadGameState(Dungeon* d, const char* path);

// Finds the newest save file. Returns false if there are none.
bool findLatestSave(char* outPath, size_t outLen);

#endif
