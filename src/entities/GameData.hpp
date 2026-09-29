#ifndef GAMEDATA_H
#define GAMEDATA_H

#include <vector>
#include "Entities.hpp"
#include "Items.hpp"

// The compiled-in monster and item catalogs (GameData.cpp). generateStart copies these
// into Dungeon::baddies / Dungeon::errorCheck once per run; monster SPEED/HP/DODGE/ACC
// StatRange are rolled at that moment (one roll per template per run, as the old file parser
// did). Hand-tune stats in GameData.cpp.
std::vector<Monster> builtinMonsters();
std::vector<Item> builtinItems();

// b269 (owner): the doppelganger's gold-warp lies wear REAL faces -- every (glyph, color)
// pair a NON-SPECIAL catalog monster or item actually renders with, so a lie is always
// something that could legitimately be standing there. Artifacts are excluded (their
// glyphs -- the glaive's '*' among them -- must never be faked), and the boss/guardian
// bestiary never enters (they live outside the builtin catalog). Built once, cheap, no
// StatRange rolled (unlike builtinMonsters/builtinItems this never touches the RNG).
struct WarpFace { char glyph; int color; };
const std::vector<WarpFace>& goldWarpFaces();

#endif
