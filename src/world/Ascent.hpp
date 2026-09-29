#ifndef ASCENT_H
#define ASCENT_H
#include "MapComponents.hpp"
#include <vector>

// THE ASCENT (branch crown_ascent_v2). There is no Dungeon Lord: clearing depth 9 opens a
// way DOWN into the THRESHOLD antechamber, and behind its inscribed wall the climb begins --
// nine regenerated layers of ascent-only monsters (entities/AscentData.cpp), one unmet
// guardian per layer carrying nothing, no loot, no gold, no shades, difficulty keyed to the
// artifacts the player holds. Phase state lives on the Dungeon (ascentPhase + the threshold
// latches, saved); the constants live in GameConstants.hpp's ASCENT block.
//
// Split of responsibilities:
//   world/DungeonGenerator.cpp -- everything below that BUILDS or TRAVELS (it owns the
//     level-persistence statics those need); entities/AscentData.cpp -- the bestiary;
//   turn/AscentTurn.cpp -- everything the turn loop voices or animates.

// --- generation / travel (DungeonGenerator.cpp) ---
void ascentEnterThreshold(Dungeon* d);      // depth 9's opened '>' -> the antechamber
void ascentEnterClimb(Dungeon* d);          // the revealed '<' -> climb layer 9 (swaps d->baddies)
void ascentClimbTo(Dungeon* d, int layer);  // a cleared layer's wall-stair -> the next layer up
void ascentSpawnDepth9Stair(Dungeon* d);    // depth-9 clear: the ground opens in the player's sight
bool ascentSpawnWallStair(Dungeon* d);      // climb clear: a seen wall becomes the '<' (true = placed)
void thresholdRevealStair(Dungeon* d);      // the message's center tile becomes the way up
int  countPlayerArtifacts(const PC& pc);    // worn + packed isArtifact count (the b469 read)
void thresholdRect(int* r0, int* c0, int* r1, int* c1); // the antechamber's floor rect (inclusive)

// --- turn-loop side (turn/AscentTurn.cpp) ---
void thresholdInscription(Dungeon* d);      // bump on the scrawl: prompt -> read -> the wall swings away
void ascentThresholdWalkTick(Dungeon* d, int preR, int preC); // the counterclockwise rite
void ascentLayerCleared(Dungeon* d);        // climb clear: wall-stair message, or (layer 1) the collapse
void ascentVictory(Dungeon* d);             // collapse cutscene + desert epilogue + THE END (returns to quit)
bool ascentMonsterAct(Dungeon* d, Monster* mon); // bespoke ascent specials, pre-move; true = action consumed
void ascentTurnTick(Dungeon* d);            // per-player-action ascent upkeep (hazard fields etc.)
void ascentOnKill(Dungeon* d, Monster* dead); // death riders for ascent species (killEntity is silent)

// --- the ascent bestiary (entities/AscentData.cpp) ---
std::vector<Monster> ascentMonsters();      // per-run catalog (speed/HP rolled once, like builtinMonsters)
int ascentIntroLayer(const Monster& m);     // highest climb layer a species walks (9 = from the start);
                                            // eligible on every layer <= its intro (the climb counts DOWN)

// The species key, resolved from the name in ONE place (the b766 lesson: a name compare
// is a load-bearing key -- every mechanic switches on this enum, never on a literal).
enum AscentKind { ASC_NONE = 0, ASC_HOUND, ASC_HUSK, ASC_HOWLER, ASC_LEECH, ASC_ECHO,
                  ASC_WRIGHT, ASC_MAW, ASC_SPITE, ASC_BULL, ASC_RANCOR, ASC_LAMENT,
                  ASC_COURT, ASC_ANATHEMA,
                  // b797 (owner round-76): the wall-burster, the ankle-chain, the trail-digger
                  ASC_HAUNT, ASC_FETTER, ASC_SAPPER,
                  // b816 (owner round-79 #6: "they need stronger, more special mechanics"): the
                  // five returning descent elites were pure trait composition -- b797 gave them
                  // ascent stats and nothing to DO. One verb each now.
                  ASC_LICH, ASC_BANE, ASC_TITAN, ASC_CPP, ASC_WILLIS };
int ascentKindOf(const Monster& m);         // AscentData.cpp -- the one name->kind map

// The Grief Echo's charge: applyPlayerAttackMods reports every player blow's final roll
// here (climb only); the first Echo to reach the player inside the window drinks it.
void ascentEchoRecord(Dungeon* d, int dmg);
#endif
