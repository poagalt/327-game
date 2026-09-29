#ifndef DUNGEONGENERATOR_H
#define DUNGEONGENERATOR_H
#include "MapComponents.hpp"

void generateStart(Dungeon* d, int dungeonMons);   // new-game entry: load data + build hub
void changeDepth(Dungeon* d, int newDepth, bool descending); // persist/restore on stairs

// Dev artifact-test mode (Main.cpp --guardian / --artifact / --depth). When g_forceArtifactActive
// is set, planFloorArtifact forces g_forceArtifactByDepth[depth]'s guardian onto that floor and
// keeps EVERY other floor artifact-free so a normal roll can't raid the pool first. Multiple
// names on the flag land on CONSECUTIVE floors (e.g. "--artifact gary tablecloth hotpot" ->
// floors 5,6,7). "any"/"*" forces a random eligible artifact on that floor. Off by default.
extern std::string g_forceArtifactByDepth[]; // indexed by depth (1..MAX_DEPTH); "" = no force there
extern bool g_forceArtifactActive;
// Dev kit (Main.cpp devKitAndDrop): a realistic worn item of `type` that a player could
// plausibly own by `depth` -- rarity-weighted, depth-gated, prize loot excluded. Dev-only.
Item* devLoadoutPick(Dungeon* d, int depth, ItemType type);
int maxMonsterSlots(const Dungeon* d); // worst-case monster entities on any level (+boss): event-queue sizing
char baseFloorGlyph(const Dungeon& d, int row, int col); // '.' inside a room, '#' in a corridor
void placeShopkeeperNear(Dungeon* d, int r, int c); // set Old Henrick up on the active map
void shopkeeperPackUp(Dungeon* d); // roll up his dungeon stall (scrub cells, clear greet state)
int monsterDanger(const Monster& m); // intrinsic threat score (Guardians.cpp uses it to pick minions)
int monsterMinDepth(const Monster& m); // b799: exported for the monster page's odds harness
int itemMinDepth(const Item& it); // b370 life window's intro floor (b429: the shop shelf obeys it too)
// b704: the life window's CLOSING floor and the prize-band test, exported for the odds harness
// (tools/item_odds.cpp). The published item page must read every window and class from the
// generator itself -- a second copy of these rules in the tool is a page that lies as soon as
// anyone retunes the catalog.
int itemMaxDepth(const Item& it);
bool itemIsPrizeGear(const Item& it);
void fourWayConnectRooms(Dungeon* d); // batch 182: four-way room exits + prune -- the ZOMBIE
                                      // HORDE's remodel only (waveCarve); no longer general gen
// Exported for SaveState: snapshot the ACTIVE level into d->levels[depth] (clears the player
// off the copied entity grid -- re-place them afterwards!), and rebuild both pathfinding maps.
void saveLevel(Dungeon* d, int depth);
void refreshDistanceMaps(Dungeon* d);
void freeMemory(Dungeon&);

// b481 (owner round-36): artifact collision tests, exported so the Heart-of-the-Ocean trade can
// offer three MUTUALLY non-colliding artifacts that also don't clash with what the player owns.
bool artifactPairCollides(const Item& a, const Item& b);
bool artifactCollidesWithOwned(const Item& cand, const PC& pc);

# endif