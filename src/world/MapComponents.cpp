#include <stdio.h>
#include <stdlib.h>

#include "MapComponents.hpp"
#include "GeneralUtil.hpp"
#include "Entities.hpp"
#include "Items.hpp"
#include "GameConstants.hpp"

Cell init_cell(int r, int c, char s, int hard, Entity* ent) {
    Cell tile; tile.row = r; tile.col = c; tile.type = s; tile.hardness = hard; tile.entity = ent;
    return tile;
};

Room init_room(Cell pos, int rows, int cols) {
    Room rm;
    rm.startPos.row = pos.row; rm.startPos.col = pos.col;
    rm.numRows = rows; rm.numCols = cols;
    rm.endPos.row = (pos.row + rows) - 1; rm.endPos.col = (pos.col + cols) - 1;
    rm.centerPos.row = rm.startPos.row + ((rm.endPos.row - rm.startPos.row) / 2);
    rm.centerPos.col = rm.startPos.col + ((rm.endPos.col - rm.startPos.col) / 2);
    rm.grid = (Cell**) mallocPlus(rows * sizeof(Cell*)); // TODO: FIND OUT IF THIS IS EFFICIENT
    for(int i = 0; i < rows; i++) {
        rm.grid[i] = (Cell*) mallocPlus(cols * sizeof(Cell)); 
        for(int j = 0; j < cols; j++) {
            rm.grid[i][j] = init_cell(i, j, '.', 0, NULL);
        }
    }
    rm.isConnected = 0;
    return rm;
}

// Resets the whole map to solid rock with a bordered wall, and the first 10
// room slots to empty placeholders. Shared by the constructor and staircase
// regeneration so the two can't drift apart.
void resetMapAndRooms(Cell map[][COLS], Room* rooms) {
    for (int i = 0; i < ROWS; i++) {
        for (int j = 0; j < COLS; j++) {
            if(i == 0 || i == ROWS - 1) {
                map[i][j] = init_cell(i, j, '-', BORDER_HARDNESS, NULL);
            } else if(j == 0 || j == COLS - 1) {
                map[i][j] = init_cell(i, j, '|', BORDER_HARDNESS, NULL);
            } else {
                map[i][j] = init_cell(i, j, ' ', generateValue(1, BORDER_HARDNESS - 1), NULL);
            }
            map[i][j].item = NULL;
        }
    }
    for(int i = 0; i < MAX_ROOM_COUNT; i++) { // dungeons start with room placeholders
        rooms[i] = init_room(init_cell(1, 1, '!', 300, NULL), 1, 1);
    }
}

Dungeon::Dungeon() {
    rooms = (Room*) mallocPlus(100 * sizeof(Room));
    resetMapAndRooms(map, rooms);
    tunnelDists = NULL;
    nonTunnelDists = NULL;
    monsters = NULL;
    player = NULL; // generateHub creates the PC on first launch -- an uninitialized pointer
                   // here crashed any SECOND Dungeon built on a dirty heap (test harnesses)
    numRooms = 0; numMons = 0; deadMons = 0;
    dungeonMons = 0; shopkeeper = NULL;
    bossDefeated = false;
    shopStockCt = 0; shopNeedsRestock = true;
    shopSalt = 0; // b745: drawn on the first restock (generateStart has seeded rand by then, and
                  // a load overwrites it from the save's reserved long)
    arrowBuysLeft = SHOP_ARROW_MAX_BUYS; // the first crate is full (AMMO shelf, batch 60)
    boltBuysLeft = SHOP_BOLT_MAX_BUYS;   // ...as is the bolt crate (batch 94)
    specialSold = 0;                     // ...and every special variety is in stock (batch 61)
    heartTradeDeclined = false;
    bossAnnounced = false;
    layersCleared = 0;
    artifactDrought = 0;
    for(int i = 0; i <= MAX_DEPTH; i++) {
        levelCleared[i] = false;
        floorWorthLeft[i] = -1; floorLootLeft[i] = -1; // -1 = ledger not yet set (first gen)
        floorKilledOn[i] = false; floorArtifactBanned[i] = false; floorLeftAtTurn[i] = 0;
        floorActions[i] = 0; restlessThreshold[i] = 0; clearedAtAction[i] = -1; greetDone[i] = false;
    }
    totalPlayerTurns = 0; maxClearedDepth = 0;
    chimeBlipR = -1; chimeBlipC = -1; chimeBlipGlyph = ' '; chimeBlipMonIdx = -1; // b505: chime radar (transient)
    suppressArtifact = false; shardVanishMsg = false; themeMsg = THEME_NONE;
    greetMsg = false; // (sealMsg removed b202)
    fullMapLit = false;
    arrivalStairOrdinal = 0;
    heartDepth = -1; heartMonsTotal = 0; heartWeightBase = 0; heartItemIdx = -1;
    heartAnnounce = false; heartFused = false; heartShardProc = 0; guardDropIdx = -1;
    heartShopActions = 0; heartStoryTold = false; heartFloor = 0; heartShardsPlaced = false;
    heartIntroShown = false; heartShardCt = 0; heartTradeState = 0; // b479/b480 (owner round-36)
    henrickTraded = false; // b534 (owner round-42): chime radar gate
    for(int i = 0; i < 16; i++) heartShardFlashed[i] = 0; // b482: per-shard glint tally
    lastKillArtifactKind = AK_NONE; // b495: no kill yet
    ascentPhase = ASCENT_NONE; guardiansMet = 0; // crown_ascent_v2: the climb has not begun
    thresholdRead = false; thresholdStair = false; thresholdSecretDone = false;
    thresholdWalkIdx = 0;
    for(int i = 0; i < ASC_WALL_MAX; i++) {
        ascWallR[i] = ascWallC[i] = -1; ascWallTtl[i] = 0; ascWallOwner[i] = -1; ascWallWas[i] = '#';
    }
    ascWallCt = 0;
    ascMarkCt = 0;
    ascNote = "";
    evilFieldCt = 0; // b496: no super-evil-soup fields laid yet
    ramenFieldCt = 0; // b645: no spilled ramen yet
    mkKnifeCt = 0;    // b645: no knives in the air (transient -- never saved)
    mkHellUntilMs = 0; mkHellNextVolleyMs = 0; mkHellKnivesLeft = 0; // b647: the barrage is shut
    mkHellFreezePending = false; // b670: ...and owes no hands-off beat
    mkEruptCt = 0; mkHellBeat = 0; // b671: no tile of the floor is fusing
    mkRampPct = 0;                 // b691: ...and nothing has ramped up to speed
    beamWardCt = 0; beamWardTurns = 0; // b702: no bar of light on the floor
    eyeLaneCt = 0; eyeLaneTurns = 0;   // b756: no gaze burning across the floor
    mkArenaR0 = mkArenaC0 = mkArenaR1 = mkArenaC1 = -1; mkArenaEntered = false; // b663: no arena yet
    burstDmg = 0; burstBlocked = false;
    libCatalogNote = ""; libMasterNote = ""; coReady = false; leoCrowdGone = 0; archivesAnnounce = false; inspectFoe = NULL;
    bloonPrizeIdx = -1; bloonPop = 0; bloonPopCount = 0;
    smokeRow = -1; smokeCol = -1;
    for(int i = 0; i < ROWS; i++)
        for(int j = 0; j < COLS; j++) { spikeKind[i][j] = SPIKE_NONE; spikeTTL[i][j] = 0; }
    spikeStillR = -1; spikeStillC = -1; spikeStillN = 0;
    mineRow = -1; mineCol = -1; mineArm = 0;
    for(int i = 0; i < KAPPALA_STAIN_MAX; i++) { stainRow[i] = -1; stainCol[i] = -1; stainTurns[i] = 0; }
    for(int i = 0; i < SHOP_ITEM_SLOTS; i++) shopStock[i] = -1;
    for(int i = 0; i <= MAX_DEPTH; i++) {
        levels[i].generated = false;
        levels[i].rooms = NULL;
        levels[i].monsters = NULL;
        levels[i].numRooms = 0; levels[i].numMons = 0; levels[i].deadMons = 0;
    }
}

void spikeClearAll(Dungeon* d) {
    for(int i = 0; i < ROWS; i++)
        for(int j = 0; j < COLS; j++) { d->spikeKind[i][j] = SPIKE_NONE; d->spikeTTL[i][j] = 0; }
    d->spikeStillR = -1; d->spikeStillC = -1; d->spikeStillN = 0;
    d->mineRow = -1; d->mineCol = -1; d->mineArm = 0;
    // b328: the Kappala's bloodstains are ground cover too -- stairs and loads wipe them
    for(int i = 0; i < KAPPALA_STAIN_MAX; i++) { d->stainRow[i] = -1; d->stainCol[i] = -1; d->stainTurns[i] = 0; }
}

void updateRoomPos(Room *rm, int newRow, int newCol) {
    rm -> startPos.row = newRow; rm -> startPos.col = newCol;
    rm -> endPos.row = (newRow + rm -> numRows) - 1; rm -> endPos.col = (newCol + rm -> numCols) - 1;
    rm -> centerPos.row = rm -> startPos.row + ((rm -> endPos.row - rm -> startPos.row) / 2);
    rm -> centerPos.col = rm -> startPos.col + ((rm -> endPos.col - rm -> startPos.col) / 2);
}

// The smoke bomb's two-way blindness: while the player's smokeTurns run, the cloud centered
// where the bomb went off hides everything within SMOKE_CLOUD_RADIUS (Chebyshev) from the
// PLAYER as well (the global monster-blindness is handled in updateMonsterAwareness). Render
// paints these tiles blue and suppresses their contents; targeting skips monsters inside.
bool inSmokeCloud(const Dungeon& d, int row, int col) {
    if(!d.player || d.player->smokeTurns <= 0 || d.smokeRow < 0) return false;
    int cheb = abs(row - d.smokeRow) > abs(col - d.smokeCol)
             ? abs(row - d.smokeRow) : abs(col - d.smokeCol);
    return cheb <= SMOKE_CLOUD_RADIUS;
}

Entity* EntityHere(const Dungeon& d, int row, int col) {
    // Check the player independently of the monster loop: the old version nested
    // the player check inside the loop, so it never fired when numMons == 0 and
    // could be skipped past dead monsters -- letting things land on the player.
    if(d.player && d.player->row == row && d.player->col == col) return d.player;
    for(int i = 0; i < d.numMons; i++) {
        if(d.monsters[i].dead) continue;
        if(d.monsters[i].row == row && d.monsters[i].col == col) return &d.monsters[i];
    }
    // b506 (owner round-39): a multi-cell bloon (ZOMG/BFB) occupies far more than its anchor.
    // The old collision only knew the anchor cell, so the player walked straight THROUGH the
    // trailer of the blimp's body -- "collision is broken." Its whole stamped footprint counts
    // as occupied. Checked after the anchors so a real anchor on a shared cell always wins.
    for(int i = 0; i < d.numMons; i++) {
        if(d.monsters[i].dead) { continue; }
        for(int b = 0; b < d.monsters[i].bodyCt; b++) {
            if(d.monsters[i].bodyR[b] == row && d.monsters[i].bodyC[b] == col) { return &d.monsters[i]; }
        }
    }
    return NULL;
}

// gets Manhattan distance
int getRoomDistance(const Room& rm1, const Room& rm2) {
    return abs(rm2.centerPos.row - rm1.centerPos.row) + abs(rm2.centerPos.col - rm1.centerPos.col);
}

int roomIndexOf(const Dungeon& d, int row, int col) {
    for(int i = 0; i < d.numRooms; i++) {
        const Room& rm = d.rooms[i];
        if(row >= rm.startPos.row && row <= rm.endPos.row
           && col >= rm.startPos.col && col <= rm.endPos.col) return i;
    }
    return -1;
}