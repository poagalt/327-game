#ifndef GUARDIANS_H
#define GUARDIANS_H

#include <string>
#include "MapComponents.hpp"

// Artifact guardians (Batch 28): every artifact that spawns on a floor arrives with a themed
// guardian monster (Monster::artifactKind = AK_*). This module owns the bestiary and the
// spawn/relocation plumbing; the per-kind combat behaviors are wired in TurnHandler.

// AK_* kind for a (cleanName'd) artifact name; AK_NONE for the Heart of the Ocean (its
// "guardian" is the whole floor -- see the heart fields on Dungeon) or an unknown name.
int guardianKindForArtifact(const std::string& artifactName);
bool artifactIsHeart(const std::string& artifactName);

// The effect-hint line shown after "This is a fearsome enemy..." on first sighting.
// The lidless eye's hint is dynamic (has it burned the player yet?) -- hence the flag.
std::string guardianHint(const Monster& m);

// Dev artifact-test support (--guardian): true if `query` (case-insensitive substring)
// names this (cleanName'd) artifact OR the guardian that carries it -- so --guardian wave,
// --guardian spikeweed, --guardian sturm, --guardian pokeball all resolve. See planFloorArtifact.
bool artifactMatchesGuardianQuery(const std::string& artifactCleanName, const std::string& query);

// Creates the floor's guardian CARRYING the artifact (errorCheck index artIdx -- it drops
// where the guardian dies; the floor never spawns the artifact itself) and wires it into
// d->monsters / the entity grid, in a room far from the player's arrival. The mimic
// instead spawns DISGUISED: lying on a random floor cell as a prize-tier decoy item, off
// the entity grid. No-op if kind == AK_NONE or the monster array is full.
void spawnFloorGuardian(Dungeon* d, int depth, int kind, int artIdx);

// The Jabberwock's call: spawns up to GUARD_VORPAL_MINIONS low-mid-tier monsters (depth
// scaled, already hostile) near the guardian. Returns how many were placed and reports
// them via `out` so the caller can enqueue their turn events.
int spawnVorpalMinions(Dungeon* d, Monster* guard, Monster** out, int maxOut);

// Batch 114: Gary sends out Blastoise (mewtwo=false) or Mewtwo (true) beside himself.
// Fixed owner-spec stats; the caller enqueues the returned monster (NULL = no room).
Monster* garySendOut(Dungeon* d, Monster* gary, bool mewtwo);

// Batch 115: a popped ZOMG/BFB spills its children (spawned, gridded, and enqueued
// here); the artifact rides d->bloonPrizeIdx escrow. Called from killEntity.
void bloonSplit(Dungeon* d, Monster* popped);

// b470 (owner round-35): the MULTI-CELL bloon body -- a ZOMG fills a 2x3 block, a BFB a 1x2,
// corking (and widening) the corridor so the player can't slip past. restampAllBloons re-lays
// every bloon's footprint around its anchor each event (turn loop top); clearBloonBody drops one
// bloon's cells (killEntity/leak); bloonBodyGlyphAt returns the char a body cell draws (render).
void restampAllBloons(Dungeon* d);
void clearBloonBody(Dungeon* d, Monster* m);
char bloonBodyGlyphAt(const Monster& m, int r, int c);

// b477 (owner round-36): the 8-direction locomotion the TurnHandler move intercept drives.
// Facing 0=N 1=NE 2=E 3=SE 4=S 5=SW 6=W 7=NW. bloonFacingFromDelta maps a unit step to a facing
// (-1 if it isn't one of the 8); bloonDirVec gives a facing's travel vector; bloonDirAllowed is
// true if `desired` is the facing or +/- 45 degrees (a free step); bloonPivotStep rotates one 45
// toward `desired`; bloonStampActive re-lays a bloon that just moved/pivoted (shoving intruders,
// breaking walls) and reports back what it broke/shoved (the BFB's half-turn costs).
int  bloonFacingFromDelta(int dr, int dc);
void bloonDirVec(int facing, int* dr, int* dc);
bool bloonDirAllowed(int facing, int desired);
int  bloonPivotStep(int facing, int desired);
// b522 (owner round-41): hitPlayer (if given) reports whether the active re-lay's footprint swept
// OVER the player's own tile -- stampBloonBody never stamps atop the player (leaves a gap), so the
// caller must shove them clear or the player ends up embedded INSIDE a turning blimp.
void bloonStampActive(Dungeon* d, Monster* m, bool* brokeWall, bool* shoved, bool* hitPlayer = NULL);
// b492: lay a newly-spawned bloon's body and evict any rabble caught inside it (no birth damage).
void bloonClearBirthFootprint(Dungeon* d, Monster* m);

// Batch 120: a BFB that grinds the player into a wall LEAKS -- it vanishes (no MOAB pop);
// if it was the family's last, the escrowed Quartet drops where it leaked. From TurnHandler.
void bloonLeaked(Dungeon* d, Monster* bfb);

// The gilded doppelganger's flash: splits off 1-2 one-HP inert copies adjacent to the
// guardian (capped at GUARD_CHAINMAIL_DUMMY_CAP standing) and randomly swaps the real
// one into the pack. Returns the number of copies created (0 = no room / at cap).
int spawnChainmailCopies(Dungeon* d, Monster* guard);

// The mimic slipped out of the player's sight: relocate it to the nearest OTHER room and
// lay it back down as a fresh decoy item. Silently stays revealed if no cell fits.
void mimicRedisguise(Dungeon* d, Monster* m);
Monster* findDisguisedMimic(const Dungeon& d);

// A monster killed by another monster (the bloated hoarder's meal): removed from play with NO bounty, NO player kill credit, NO shard.
void monsterKillsMonster(Dungeon* d, Monster* victim);

// True while the marble gargoyle is in the airborne half of its cycle (melee can't reach it).
bool guardianAirborne(const Monster& m);

#endif
