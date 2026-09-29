#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ncurses.h>
#include "DungeonGenerator.hpp"
#include "GeneralUtil.hpp"
#include "Entities.hpp"
#include "Items.hpp"
#include "GameData.hpp"
#include "PathFinding.hpp"
#include "GameConstants.hpp"
#include "DebugLog.hpp"
#include "Guardians.hpp"
#include "Ascent.hpp"

// b647: Meta Knight's bullet hell runs on the wall clock and lives in the turn-files seam
// (TurnInternal.hpp); forward-declare its shutdown here, the way playerCarriesBowl is done.
void mkCloseBulletHell(Dungeon *d, const char *why);

static void connectRooms(Dungeon* dungeon, Room rm1, Room rm2) {
    int down = rm2.centerPos.row - rm1.centerPos.row > 0;
    int right = rm2.centerPos.col - rm1.centerPos.col > 0;

    Cell currentPos = rm1.centerPos;
    while(currentPos.row != rm2.centerPos.row || currentPos.col != rm2.centerPos.col) {
        if (dungeon->map[currentPos.row][currentPos.col].type == ' ') {
            dungeon->map[currentPos.row][currentPos.col].type = '#';
            dungeon->map[currentPos.row][currentPos.col].hardness = 0;
        }
        int sideways = rand() % 2;
        if(currentPos.col == rm2.centerPos.col || (!sideways && currentPos.row != rm2.centerPos.row)) {
            currentPos.row += down ? 1 : -1;
        } else {
            currentPos.col += right ? 1 : -1;
        }
    }
}

// Connects each room to its nearest still-unconnected neighbour. Returns the
// longest corridor span (Manhattan distance between connected room centers), which
// the caller uses to keep early floors compact.
static int generateDungeonPath(Dungeon* dungeon) {
    int maxLen = 0;
    for(int i = 0; i < dungeon->numRooms; i++) {
        Room toConnect = dungeon->rooms[i];
        int closestDist = 999;
        Room closest;
        bool found = false;
        for(int j = 0; j < dungeon->numRooms; j++) {
            if(i == j || dungeon->rooms[j].isConnected) continue;
            int testDist = getRoomDistance(dungeon->rooms[j], toConnect);
            if(testDist < closestDist) {
                closestDist = testDist;
                closest = dungeon->rooms[j];
                found = true;
            }
        }
        dungeon->rooms[i].isConnected = 1;
        if(found) {
            connectRooms(dungeon, toConnect, closest);
            if(closestDist > maxLen) maxLen = closestDist;
        }
    }
    return maxLen;
}

static int isRoomLocationValid(Dungeon* dungeon, Room rm) {
    if(rm.endPos.row > MAX_USE_ROW - 1 || rm.endPos.col > MAX_USE_COL - 1) return 0;
    
    // -1 start and +1 end to make sure the "frame" bordering this room isn't part of another room
    // "<=" is because I'm using an end position, not a size, to iterate through array
    for(int i = rm.startPos.row - 1; i <= rm.endPos.row + 1; i++) {
        for(int j = rm.startPos.col - 1; j <= rm.endPos.col + 1; j++) {
            if(dungeon->map[i][j].type == '.') return 0;
        }
    }
    return 1;
}

static void insertRoom(Dungeon* dungeon, Room rm) {
    // "<=" in for loop because the end position isn't the size - it's literally the end position.
    // Stairs are placed deterministically per level (see generateDungeonLevel), not at random here.
    for(int i = rm.startPos.row; i <= rm.endPos.row; i++) {
        for(int j = rm.startPos.col; j <= rm.endPos.col; j++) {
            dungeon->map[i][j].hardness = 0;
            dungeon->map[i][j].type = '.';
        }
    }
}

// Rooms grow with depth: floor 1 stays small, deep floors get taller/wider rooms.
// Top-left placement is confined to [rowMin,rowMax] x [colMin,colMax] so callers can
// cluster early-floor rooms into a compact region (short corridors). (b345, owner: the
// old DEEP_ROOM_SHRINK claustrophobia -- shrunken max dimensions plus a min-of-two-rolls
// size skew at depth 8+ -- is REMOVED; deep floors roll the same open halls as mid floors.)
static bool makeRoom(Dungeon* dungeon, int depth, int rowMin, int rowMax, int colMin, int colMax, Room* out) {
    int maxH = clamp(ROOM_BASE_MAX_H + depth / 2, ROOM_MIN_H + 1, ROWS / 3);
    int maxW = clamp(ROOM_BASE_MAX_W + depth,     ROOM_MIN_W + 1, COLS / 4);
    if(depth <= COMPACT_DEPTH) { // early floors stay small so corridors don't sprawl
        maxH = min(maxH, COMPACT_ROOM_MAX_H);
        maxW = min(maxW, COMPACT_ROOM_MAX_W);
    }
    int pos[] = { generateValue(rowMin, rowMax), generateValue(colMin, colMax) };
    int sizeH = generateValue(ROOM_MIN_H, maxH);
    int sizeW = generateValue(ROOM_MIN_W, maxW);
    int size[] = { sizeH, sizeW };
    Room rm = init_room(init_cell(pos[0], pos[1], '.', 0, NULL), size[0], size[1]);

    int attempts = 0;
    while(!isRoomLocationValid(dungeon, rm)) {
        attempts++;
        updateRoomPos(&rm, generateValue(rowMin, rowMax), generateValue(colMin, colMax));
        if(attempts > 2000) return false; // give up on this slot: a phantom; caller stores nothing
    }
    insertRoom(dungeon, rm);
    *out = rm;
    return true;
}

static void generatePlayerLoc(Dungeon* dungeon) {
    int roomNum = generateValue(0, dungeon->numRooms - 1);
    Room rm = dungeon->rooms[roomNum];
    
    int row = (generateValue(rm.startPos.row, rm.endPos.row));
    int colol = generateValue(rm.startPos.col, rm.endPos.col);
    
    PC* player = (PC*) mallocPlus(sizeof(PC));
    *player = PC(row, colol, *dungeon); 
    dungeon->map[row][colol].entity = player;
    dungeon->player = player;
    dungeon->player->currentRoom = roomNum;
}


// The floor theme rolled for the level currently being generated (THEME_* in
// GameConstants.hpp). Set by generateDungeonLevel before it populates anything, read by
// populateMonsters / placeItems / placeGold to skew their mixes, cleared when done. Purely
// a generation-time bias -- its effects are baked into what spawned, so it is never saved.
static int g_theme = THEME_NONE;

// b799: the strongest danger score in THIS RUN's rolled catalog (monsterDanger reads the
// per-run HP/damage rolls, so it is not a compile-time constant). Computed once per run,
// the first time a floor is populated; maxMonsterDangerForDepth uses it to guarantee the
// deepest floor's ceiling admits the whole bestiary. 0 = not yet computed.
static int g_catalogTopDanger = 0;

// --- danger-budget helpers (defined further down, used by populateMonsters) ---
static int minMonstersForDepth(int depth);
int monsterDanger(const Monster& m); // exported (Guardians.cpp picks minions by danger band)
static int dangerCapForDepth(int depth);
static int maxMonsterDangerForDepth(int depth);
int monsterMinDepth(const Monster& m); // b799: exported (DungeonGenerator.hpp -- the monster page)

// The restless-shade grace period (batch 44): the player-action cost of the fastest route that
// visits the middle of every room, times SHADE_TRAVEL_MULT. "Fastest" = a greedy nearest-
// neighbour tour starting at the player's arrival cell, with each leg's length measured by an
// 8-directional BFS over walkable floor (one step = one player action). Approximate (NN, not
// exact TSP) but stable and cheap: numRooms BFS runs over the 30x150 grid.
static int shadeThresholdForFloor(Dungeon* d) {
    int nr = d->numRooms;
    if(nr <= 0) return RESTLESS_ACTION_MIN;
    static int dist[ROWS][COLS];
    static int qr[ROWS * COLS], qc[ROWS * COLS];
    bool visited[128] = {false};
    int nVisit = nr < 128 ? nr : 128;
    int curR = d->player->row, curC = d->player->col;
    long tour = 0;
    for(int leg = 0; leg < nVisit; leg++) {
        // 8-dir BFS from the current position across walkable floor.
        for(int r = 0; r < ROWS; r++) for(int c = 0; c < COLS; c++) dist[r][c] = -1;
        int head = 0, tail = 0;
        if(curR >= 1 && curR <= MAX_USE_ROW && curC >= 1 && curC <= MAX_USE_COL && d->map[curR][curC].hardness == 0) {
            dist[curR][curC] = 0; qr[tail] = curR; qc[tail] = curC; tail++;
        }
        while(head < tail) {
            int r = qr[head], c = qc[head]; head++;
            for(int dr = -1; dr <= 1; dr++) for(int dc = -1; dc <= 1; dc++) {
                if(dr == 0 && dc == 0) continue;
                int nrr = r + dr, ncc = c + dc;
                if(nrr < 1 || nrr > MAX_USE_ROW || ncc < 1 || ncc > MAX_USE_COL) continue;
                if(d->map[nrr][ncc].hardness != 0 || dist[nrr][ncc] >= 0) continue;
                dist[nrr][ncc] = dist[r][c] + 1;
                qr[tail] = nrr; qc[tail] = ncc; tail++;
            }
        }
        // Nearest unvisited room center reachable from here.
        int best = -1; long bestD = -1;
        for(int i = 0; i < nVisit; i++) {
            if(visited[i]) continue;
            int rr = d->rooms[i].centerPos.row, cc = d->rooms[i].centerPos.col;
            int dd = (rr >= 0 && rr < ROWS && cc >= 0 && cc < COLS) ? dist[rr][cc] : -1;
            if(dd < 0) continue; // unreachable center (occupied/rock) -- skip this leg
            if(best < 0 || dd < bestD) { best = i; bestD = dd; }
        }
        if(best < 0) break; // nothing reachable left
        tour += bestD;
        visited[best] = true;
        curR = d->rooms[best].centerPos.row;
        curC = d->rooms[best].centerPos.col;
    }
    // Post-clear grace (batch 45): the tour x MULT, clamped so a huge deep floor can't become a
    // safe HP farm and a tiny one still leaves room to loot. Anchored to the CLEAR event, not
    // entry (see the restless-clock tick in TurnHandler) -- so it no longer depends on how many
    // actions clearing took (which scaled with the player's light).
    int threshold = (int)(tour * SHADE_TRAVEL_MULT);
    return clamp(threshold, RESTLESS_ACTION_MIN, RESTLESS_ACTION_MAX);
}

// Fills the monster array from d->baddies (rarity-gated) until the floor's danger budget
// is spent, but never fewer than minMonstersForDepth. Monsters past the minimum are added
// only while they fit under the danger cap, so weak draws produce more monsters and strong
// draws fewer. On deep floors (depth >= DEEP_FLOOR_DEPTH) very common monsters (rarity > 60)
// are rerolled 70% of the time so the mix skews toward the harder creatures waiting on 7-9.
// dangerPct scales the cap: a floor with an artifact guardian is trimmed (the guardian IS
// part of the threat) and a Heart-of-the-Ocean floor is boosted (every monster is a shard).
// Returns the number placed; sets d->numMons, places them in rooms, and wires the map.
static int populateMonsters(Dungeon* d, int depth, int dangerPct) {
    // Both the cap AND the guaranteed minimum scale: on deep floors the minimum is what
    // actually binds, so an unscaled minimum would erase the guardian's -10% entirely
    // (and a Heart floor genuinely wants the extra shard-carrying bodies).
    int minCount = clamp(minMonstersForDepth(depth) * dangerPct / 100, 1, MONSTER_HARD_CAP);
    int cap = dangerCapForDepth(depth) * dangerPct / 100;
    // b386 (owner round-25, the "smooth the ramp" pick): the mid band measured 8-25
    // HP-lost/100 turns against d2's 31-42 and the d6+ spike where every death now lands
    // -- the cliff gets a staircase. ONE knob, the cap alone: the guaranteed body count
    // (and b77's d3 trim) stands; the floor just tolerates ~15% more total threat, which
    // in practice means one stronger body or one more past the minimum.
    if(depth >= MIDBAND_DANGER_MIN_DEPTH && depth <= MIDBAND_DANGER_MAX_DEPTH) {
        cap = cap * MIDBAND_DANGER_PCT / 100;
    }
    // Floor themes skew the population: an infested floor packs in more (weaker) bodies,
    // an armory keeps fewer, prouder keepers (the loot side pays it back).
    if(g_theme == THEME_INFESTED) minCount = clamp(minCount * 5 / 4, 1, MONSTER_HARD_CAP);
    if(g_theme == THEME_ARMORY) {
        minCount = clamp(minCount * 2 / 3, 1, MONSTER_HARD_CAP);
        cap = cap * THEME_ARMORY_DANGER_PCT / 100;
    }
    // b799: the run's strongest template, for the ceiling's newly-stated upper end. Computed
    // here (not at load) because it must see the rolled catalog, and refreshed whenever the
    // catalog itself changes underfoot -- the ascent swaps d->baddies wholesale.
    {
        int top = 0;
        for(size_t bi = 0; bi < d->baddies.size(); bi++) {
            int dz = monsterDanger(d->baddies.at(bi));
            if(dz > top) { top = dz; }
        }
        g_catalogTopDanger = top;
    }
    int ceil = maxMonsterDangerForDepth(depth);
    // b400 (owner: "remove the deep monster accuracy buff -- it's contrived and should be a
    // relic of when player got stacked late-game builds with all stats high"): the depth-
    // derived accuracy that every deep-floor monster used to get is gone. Monsters now carry
    // only their own catalog ACC (GameData's optional ACC die); nothing is added at spawn.
    int placed = 0, totalDanger = 0, fails = 0, guard = 0;
    int lastPick = -1; // template index of the last placed monster, for pack repeats
    int soakers = 0;   // HP-sponge chip-dealers placed on this floor (intro cap below)
    // Swarms may claim at most PACK_DANGER_BUDGET_PCT% of the floor's danger; the rest is reserved
    // for solitary variety. Once the pack share is spent, pack candidates and the pack-repeat pull
    // are both refused (below), so an INFESTED floor stops being 2-3 species of the same swarm.
    int packDanger = 0;
    int packDangerCap = cap * PACK_DANGER_BUDGET_PCT / 100;
    while(placed < MONSTER_HARD_CAP && guard < 100000) {
        guard++;
        int num = generateValue(0, d->baddies.size() - 1);
        // A placed PACK monster pulls packmates in behind it: repeat its template with
        // PACK_SPAWN_REPEAT_PCT% odds (all the usual budget/ceiling gates still apply);
        // an infested floor repeats far more aggressively.
        int repeatPct = g_theme == THEME_INFESTED ? THEME_INFESTED_REPEAT_PCT : PACK_SPAWN_REPEAT_PCT;
        // Deep floors calm the pack echo (an INFESTED theme keeps its swarm): rat/goblin
        // trains were crowding floors 6+ out of their own mid-tier roster (logged: goblin
        // skirmishers and giant rats outnumbered every real mid-tier monster on 5-7).
        if(depth >= 6 && g_theme != THEME_INFESTED) repeatPct /= 2;
        bool packRoom = packDanger < packDangerCap; // is there still swarm budget to fill?
        if(packRoom && lastPick >= 0 && (d->baddies.at(lastPick).traits & PACK)
           && generateValue(0, 99) < repeatPct)
            num = lastPick;
        const Monster& cand = d->baddies.at(num);
        // Swarm (PACK) monsters are the infestation itself: they only generate on INFESTED
        // floors at all now, where they arrive in numbers (and pay 1/4 bounty per body --
        // see killEntity). Everywhere else the roster belongs to the solitary monsters.
        if((cand.traits & PACK) && g_theme != THEME_INFESTED) continue;
        // ...and even on an infested floor they stop once the swarm has eaten its budget share,
        // so the remaining danger goes to solitary variety instead of a third dozen of one rat.
        if((cand.traits & PACK) && !packRoom) continue;
        // Theme bias: an infested floor rerolls most non-pack draws (only WHILE swarm budget
        // remains -- once it's spent, non-pack candidates pass freely to fill the floor out); a
        // haunted one rerolls most of the living (the depth gates below still apply, so the bias
        // only shifts odds toward templates the floor could hold anyway).
        if(g_theme == THEME_INFESTED && packRoom && !(cand.traits & PACK)
           && generateValue(0, 99) < THEME_INFESTED_BIAS_PCT) continue;
        if(g_theme == THEME_HAUNTED && !(cand.traits & SPECTRAL)
           && generateValue(0, 99) < THEME_HAUNTED_BIAS_PCT) continue;
        int rarity = generateValue(0, 99);
        // On deep floors, bias away from weak/common monsters (high rarity value = common);
        // the last third of the descent thins even the mid-common tier (rarity > 45).
        if(depth >= DEEP_FLOOR_DEPTH && cand.rarity > 60 && generateValue(0, 99) < 70) continue;
        if(depth >= 7 && cand.rarity > 45 && generateValue(0, 99) < 40) continue;
        if(rarity >= cand.rarity) continue; // rarity gate
        if(depth < monsterMinDepth(cand)) continue; // named heavy-hitters barred from the opening floors
        // Intro floors host at most ONE hp-sponge chip-dealer: a pair of Rorys/ghosts on
        // depth 1-2 ground a fresh, barely-armed player into a long chip-damage slog.
        if(depth <= 2) {
            std::string cn = cleanName(cand.name);
            if(cn == "Rory Gilmore" || cn == "Casper the Friendly Ghost") {
                if(soakers >= 1) continue;
                soakers++;
            }
        }
        int dz = monsterDanger(cand);
        // Per-monster danger CEILING -- enforced even for the guaranteed minimum, so a single
        // creature too strong for this depth (a C++ Program / Amazon Lich / Durin's Bane on an
        // early floor) is rerolled away rather than dropped on an underequipped player.
        if(dz > ceil) continue;
        // b747 (round 64) -- THE CEILING'S MISSING FLOOR. monsterMinDepth bars a species from
        // arriving too EARLY; nothing has ever retired one for arriving too LATE. Measured over
        // 50 generated runs, a cave bat (damage 4-5, a depth-1 body) was 5-6% of every floor from
        // 7 down, a burrowing grub 5% of depth 9, an Overhead Projector 10-12% of depths 5-6. The
        // floor's minimum body count was being met with creatures the player had outgrown four
        // floors earlier -- which is most of what makes the late game a long, safe grind: 23
        // bodies at triple HP, half of them no threat at all.
        //
        // This is the same architectural omission b745 found in Henrick's shelf (a life window
        // whose upper end nothing consulted), and it is fixed the same way: DERIVED, not tabulated.
        // A species retires from a floor once its danger falls under MONSTER_RETIRE_PCT% of that
        // floor's own per-monster ceiling -- so the gate re-tunes itself as the ceiling climbs and
        // any monster added later is covered for free (b721's lesson about written-out lists).
        // The escape valve keeps the guarantee honest: once the loop is genuinely struggling to
        // meet the floor's minimum, retirement stops applying rather than under-populate a floor.
        // The threshold RAMPS IN across the remaining floors rather than landing whole. Measured:
        // applied at full strength from depth 6 it removed that floor's entire weak tail in one
        // step and mean floor damage went 13.1 -> 26.3 between depths 5 and 6 -- a doubling, on the
        // floor that already carries more logged deaths than any other. Retiring the very weakest
        // first and the merely-outgrown later keeps the curve a curve.
        if(depth >= MONSTER_RETIRE_MIN_DEPTH && placed < minCount + MONSTER_HARD_CAP
           && guard < MONSTER_RETIRE_GIVE_UP) {
            int span = MAX_DEPTH - MONSTER_RETIRE_MIN_DEPTH + 1;
            int retirePct = MONSTER_RETIRE_PCT * (depth - MONSTER_RETIRE_MIN_DEPTH + 1) / span;
            if(dz * 100 < ceil * retirePct) continue;
        }
        // b795 (owner round-76): "make a pack of monsters represent only 3x danger of one pack
        // monster (still too few monsters on pack levels, gimmick should not represent most of
        // the level)". A pack fights as one thing, and billing every body at full freight let a
        // dozen rats eat the whole floor's budget. The first PACK_BUDGET_BODIES same-template
        // members bill the MAIN budget in full; the rest ride free on it -- while packDanger
        // still bills every body, so the swarm's own size cap (packDangerCap) binds exactly as
        // before. Net: same swarm, the floor's other slots come back. The per-monster ceiling,
        // retirement gate and danger color all keep the FULL dz: a rat's own menace is its own.
        int billDz = dz;
        if(cand.traits & PACK) {
            int kin = 0;
            for(int q = 0; q < placed; q++)
                if(d->monsters[q].name == cand.name) kin++;
            if(kin >= PACK_BUDGET_BODIES) billDz = 0;
        }
        // Danger-budget check. PAST the minimum we hard-stop over-budget adds (with a give-up
        // counter). For the guaranteed minimum we still PREFER monsters that fit the budget,
        // retrying a bounded number of times to find a small one before accepting an over-budget
        // draw -- this stops a few early big rolls from flooding a floor far past its cap (the
        // playtest logs showed depth-3 floors landing at 313/207 danger, ~+51%). The minimum is
        // always eventually met: after MIN_COUNT_FIT_TRIES misses we take the candidate anyway.
        if(totalDanger + billDz > cap) {
            if(placed >= minCount) {
                if(++fails > 40) break; // budget mostly spent -- stop hunting for a small one
                continue;
            }
            if(++fails <= MIN_COUNT_FIT_TRIES) continue; // still owe the minimum: seek a smaller fit first
        }
        d->monsters[placed] = cand; // b400: keeps only its catalog ACC -- no depth accuracy
        // A horde (PACK) monster holds inside its spawn room until the player strikes one of
        // its kind -- no stampeding out across the floor before the player engages (batch 44).
        if(cand.traits & PACK) { d->monsters[placed].hordeHeld = true; packDanger += dz; }
        // b787 (owner round-75 #17: "color code monsters by difficulty/archetype"): the glyph's
        // color now reads DIFFICULTY, relative to this floor's own per-monster ceiling -- green
        // is outgrown, yellow a real fight, orange dangerous, red near the ceiling. Species
        // identity survives where identity IS the read: guardians, the boss, bloons, shades and
        // the ascent bestiary never pass through this loop and keep their own paint. The color
        // is per-BODY and saved, so a reload keeps the grade.
        {
            int pct = ceil > 0 ? dz * 100 / ceil : 100;
            d->monsters[placed].color = pct < 35 ? COLOR_GREEN
                                      : pct < 60 ? COLOR_YELLOW
                                      : pct < 85 ? ORANGE_PAIR : COLOR_RED;
        }
        totalDanger += billDz; // b795: the 4th+ packmate of a template rides free (see above)
        lastPick = num;
        placed++;
        fails = 0;
    }
    d->numMons = placed;
    debugLogEvent("GEN depth %d monsters: placed %d (min %d) | danger %d/%d cap (%d%%) | perMonsterCeil %d | guard %d",
        depth, placed, minCount, totalDanger, cap, dangerPct, ceil, guard);
    placeMonsters(*d);
    for(int j = 0; j < placed; j++) {
        d->map[d->monsters[j].row][d->monsters[j].col].entity = &d->monsters[j];
        d->monsters[j].dead = 0;
    }
    return placed;
}

// True if (r,c) lies within the room's rectangular bounds.
static bool cellInRoom(const Room& rm, int r, int c) {
    return r >= rm.startPos.row && r <= rm.endPos.row
        && c >= rm.startPos.col && c <= rm.endPos.col;
}

// Index of the room containing (r,c), or -1 if the cell is in a corridor.
static int roomIndexAt(const Dungeon* d, int r, int c) {
    for(int i = 0; i < d->numRooms; i++)
        if(cellInRoom(d->rooms[i], r, c)) return i;
    return -1;
}

// The underlying floor glyph for a cell: '.' if it lies in a room, '#' if it is a
// corridor. Used to restore the correct floor after something on top of it (gold,
// an entity) is removed, so corridors don't get rewritten as room tiles.
char baseFloorGlyph(const Dungeon& d, int row, int col) {
    return roomIndexAt(&d, row, col) >= 0 ? '.' : '#';
}

// High-power items (artifacts, or combat power above the cap) are barred from
// the start room so the player can't grab something overpowered at spawn.
static bool isHighPower(const Item& it) {
    return it.isArtifact || itemPower(it) > START_ROOM_POWER_CAP;
}

// ---- the single gear algorithm's LIFE WINDOW (batch 370) ----
// Every non-artifact item lives in a depth window derived from its catalog StatRange ALONE --
// no hand-shift tables, no by-name forces, no junk-value floor. The knobs are the item's
// own VAL (and power/heal) dice: reprice the item to move it. See ITEM_DEPTH_* /
// PRIZE_INTRO_* / ITEM_WINDOW_SPAN in GameConstants.

// True for gear the prize slot rations: build-defining value, and NOT a utility category
// (utility has its own quotas -- a 350g lantern is a rare lantern, not a floor's prize).
bool itemIsPrizeGear(const Item& it) { // exported (b704): the odds harness classes items by the game's own rule
    return !it.isArtifact && itemValue(it) >= HIGH_VALUE_RRTY
        && it.type != Food && it.type != Light && it.type != Ammo && it.type != Flask;
}

// Earliest depth an item may spawn. Ordinary gear/utility: the MAX of a value gate, a
// power gate and (consumables) a heal gate. Prize gear rides a coarser value scale so the
// prize band SPREADS across depths 5-7 by worth instead of piling at the d7 cap.
int itemMinDepth(const Item& it) { // exported (b429): Henrick's shelf respects the same window
    // b732 (owner round-63 #9): AN ARTIFACT DOES NOT USE THIS WINDOW AT ALL. Every real caller --
    // placeItems, placeUtilityItems, redistributeItemPower, Henrick's shelf -- excludes artifacts
    // before it ever asks, because artifacts are drawn UNIFORMLY by planFloorArtifact from
    // ARTIFACT_MIN_DEPTH down. The only consumer that reached this line with an artifact was the
    // item page's generator, and it published the ordinary value gate as if it were the artifact's
    // life window: the Heart of the Ocean's 2000g value pinned it at "7-9" on the page, which is
    // what the owner read and reasonably objected to. The GAME has always allowed the Heart from
    // depth 5 (pickHeartFloor draws flat over the artifact-viable floors still ahead). Report the
    // truth instead, so the page stops describing a gate nothing enforces.
    if(it.isArtifact) { return ARTIFACT_MIN_DEPTH; }
    // b633: every prize opens on the same floor (see PRIZE_INTRO_DEPTH's note) -- the old
    // value ladder is what made a prize commonest on the floor it unlocked.
    if(itemIsPrizeGear(it)) { return PRIZE_INTRO_DEPTH; }
    if(itemSpelunkerTrio(it)) { return SPELUNKER_MIN_DEPTH; } // b637: gold gear, hand-placed window
    int byValue = 1 + (itemValue(it) - ITEM_DEPTH_FREE_VALUE) / ITEM_DEPTH_VALUE_PER;
    int byPower = 1 + (itemPower(it) - ITEM_DEPTH_FREE_POWER) / ITEM_DEPTH_POWER_PER;
    int d = byValue > byPower ? byValue : byPower;
    if(it.type == Food || it.type == Flask) { // gate consumables by heal magnitude (special die)
        int byHeal = 1 + (it.special.avg() - ITEM_DEPTH_FREE_HEAL) / ITEM_DEPTH_HEAL_PER;
        if(byHeal > d) d = byHeal;
    }
    return clamp(d, 1, ITEM_DEPTH_GATE_CAP);
}

// Deepest floor an item still spawns on. Ordinary gear ages out a span of floors past its
// intro (replacing the junk-value floor: a starter dagger stops littering d6). b623: that span
// SCALES WITH THE ITEM'S WORTH -- a starter piece is done in ITEM_WINDOW_SPAN floors, a
// mid-tier find keeps competing several floors longer (up to ITEM_WINDOW_SPAN_MAX). Measured,
// the flat span was the reason ANY deep-window item turned up in ~80% of runs: by floor 9 the
// pool had collapsed to 17 templates while the floor still dealt ~9 gear items, so more than
// half of everything still eligible landed no matter what its weight said. Keeping mid gear
// alive deeper widens that pool -- which is also what "a widening array of possibilities as
// the game progresses" asks for. Prize gear and utility never close: a run always needs food
// and light, and the prize catalog IS the deep game's reward pool.
int itemMaxDepth(const Item& it) { // exported (b704): the odds harness reads life windows from here
    // b732: an artifact never ages out -- and the HEART is the one artifact with a real ceiling,
    // because the story gate that is its only road in draws floors strictly BELOW MAX_DEPTH
    // (pickHeartFloor: the boss floor never hosts it). See itemMinDepth's note.
    if(it.isArtifact) {
        return artifactIsHeart(cleanName(it.name)) ? MAX_DEPTH - 1 : MAX_DEPTH;
    }
    if(itemIsPrizeGear(it) || it.type == Food || it.type == Light
       || it.type == Ammo || it.type == Flask) return MAX_DEPTH;
    if(itemSpelunkerTrio(it)) { return SPELUNKER_MAX_DEPTH; } // b637: d3-d6, the shop-heavy middle
    int span = clamp(ITEM_WINDOW_SPAN + itemValue(it) / ITEM_WINDOW_VALUE_PER,
                     ITEM_WINDOW_SPAN, ITEM_WINDOW_SPAN_MAX);
    return min(itemMinDepth(it) + span, MAX_DEPTH);
}

// Returns the coarse grid block (0..POWER_GRID_ROWS*POWER_GRID_COLS-1) a map cell falls in.
static int powerBlockOf(int r, int c) {
    int br = clamp((r - 1) * POWER_GRID_ROWS / MAX_USE_ROW, 0, POWER_GRID_ROWS - 1);
    int bc = clamp((c - 1) * POWER_GRID_COLS / MAX_USE_COL, 0, POWER_GRID_COLS - 1);
    return br * POWER_GRID_COLS + bc;
}

// True if (r,c) is open floor that can hold a re-scattered item (not rock, not occupied, not a
// stair, and -- for high-power gear -- not inside the player's start room).
static bool openForItem(Dungeon* d, int r, int c, const Room& startRoom, bool keepOutOfStart) {
    if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) return false;
    if(d->map[r][c].hardness != 0 || d->map[r][c].item || d->map[r][c].entity) return false;
    if(d->map[r][c].type == '<' || d->map[r][c].type == '>') return false;
    if(keepOutOfStart && cellInRoom(startRoom, r, c)) return false;
    return true;
}

// b796 (owner round-76): "gate the max amount of items that spawn in the spawn room of every
// floor to 2." Counted LIVE off the map so every placement path (budget loop, pity, utility,
// re-scatter -- the prize slot already bars the room outright) shares one rule instead of each
// keeping its own ledger. The depth-1 starter arms are laid out BEFORE any of these paths and
// deliberately overfill it: the trio IS that room's ration, and this count then bars anything
// further from piling on top of them.
static bool startRoomAtItemCap(Dungeon* d, const Room& startRoom) {
    int n = 0;
    for(int r = 1; r <= MAX_USE_ROW; r++)
        for(int c = 1; c <= MAX_USE_COL; c++)
            if(d->map[r][c].item && cellInRoom(startRoom, r, c) && ++n >= SPAWN_ROOM_ITEM_CAP)
                return true;
    return false;
}

// Item-power concentration check (replaces the old start-centered power gradient): split the
// level into a POWER_GRID_ROWS x POWER_GRID_COLS grid and sum the itemPower in each block. If one
// block hoards more than POWER_CONCENTRATION_PCT% of the floor's total item power (all the good
// loot piled in one corner), lift the gear and re-scatter it round-robin across the grid blocks
// so the power is spread out. High-power items stay out of the start room; utility/0-power items
// are ignored and left in place. Called at the end of placeItems on every floor.
// keepR/keepC is a cell whose item must NOT be lifted or moved (the depth-1 guaranteed
// starter weapon -- rescattering it defeated the whole "armed in the start room" guarantee;
// it was silently teleported to a random block every time redistribution fired). Pass -1,-1
// when there is nothing to pin.
static void redistributeItemPower(Dungeon* d, const Room& startRoom, bool haveStartRoom,
                                  const int keepR[], const int keepC[], int keepN) {
    Item* items[256]; int cellR[256], cellC[256]; int n = 0;
    long total = 0;
    int blockPow[POWER_GRID_ROWS * POWER_GRID_COLS] = {0};
    for(int r = 1; r <= MAX_USE_ROW && n < 256; r++)
        for(int c = 1; c <= MAX_USE_COL && n < 256; c++) {
            Item* it = d->map[r][c].item;
            if(!it) continue;
            bool pinned = false; // b762: the start room's laid-out starter arms stay put
            for(int k = 0; k < keepN; k++) { if(r == keepR[k] && c == keepC[k]) { pinned = true; } }
            if(pinned) continue;
            int p = itemPower(*it);
            if(p <= 0) continue; // utility/0-power items don't concentrate power and aren't moved
            items[n] = it; cellR[n] = r; cellC[n] = c; n++;
            total += p;
            blockPow[powerBlockOf(r, c)] += p;
        }
    if(n < 2 || total <= 0) return;
    int hottest = 0, nBlocks = POWER_GRID_ROWS * POWER_GRID_COLS;
    for(int b = 1; b < nBlocks; b++)
        if(blockPow[b] > blockPow[hottest]) hottest = b;
    if((long)blockPow[hottest] * 100 <= total * POWER_CONCENTRATION_PCT) return; // already well spread
    debugLogEvent("GEN power concentration: block %d holds %d of %ld total -> re-scattering %d items",
        hottest, blockPow[hottest], total, n);

    for(int i = 0; i < n; i++) d->map[cellR[i]][cellC[i]].item = NULL; // lift everything off the floor
    for(int i = 0; i < n; i++) {
        // b796: the re-scatter respects the spawn-room item cap (recounted per item -- the
        // lift may have emptied the room, and each landing can refill it toward the cap).
        bool keepOut = haveStartRoom
            && (isHighPower(*items[i]) || startRoomAtItemCap(d, startRoom));
        int tb = i % nBlocks, tbr = tb / POWER_GRID_COLS, tbc = tb % POWER_GRID_COLS;
        int r0 = 1 + tbr * MAX_USE_ROW / POWER_GRID_ROWS, r1 = clamp((tbr + 1) * MAX_USE_ROW / POWER_GRID_ROWS, r0, MAX_USE_ROW);
        int c0 = 1 + tbc * MAX_USE_COL / POWER_GRID_COLS, c1 = clamp((tbc + 1) * MAX_USE_COL / POWER_GRID_COLS, c0, MAX_USE_COL);
        bool placed = false;
        for(int tries = 0; tries < 400 && !placed; tries++) { // aim at the assigned block first
            int r = generateValue(r0, r1), c = generateValue(c0, c1);
            if(openForItem(d, r, c, startRoom, keepOut)) { d->map[r][c].item = items[i]; placed = true; }
        }
        for(int tries = 0; tries < 1000 && !placed; tries++) { // fall back to anywhere on the floor
            int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL);
            if(openForItem(d, r, c, startRoom, keepOut)) { d->map[r][c].item = items[i]; placed = true; }
        }
        for(int r = 1; r <= MAX_USE_ROW && !placed; r++) // last resort: first open cell (don't lose the item)
            for(int c = 1; c <= MAX_USE_COL && !placed; c++)
                if(openForItem(d, r, c, startRoom, false)) { d->map[r][c].item = items[i]; placed = true; }
    }
}

// Decides whether this floor gets an artifact -- and which one -- BEFORE monsters are
// placed, because the monster danger budget now depends on the answer (a guardian floor is
// trimmed by GUARD_DANGER_CUT_PCT, a Heart-of-the-Ocean floor boosted by HEART_DANGER_BOOST_PCT).
// The pity roll: at most ONE per floor, never above ARTIFACT_MIN_DEPTH, chance = the rung of
// ARTIFACT_PITY_LADDER the drought has climbed to (b805; the drought resets on a drop, which
// puts the next floor back on the first rung). The chosen artifact is
// retired for the rest of the run HERE, at selection. Returns its errorCheck index, or -1.
// Dev artifact-test knobs (Main.cpp sets these from --guardian / --artifact / --depth; see the header).
std::string g_forceArtifactByDepth[MAX_DEPTH + 1];
bool g_forceArtifactActive = false;

// b329 (owner): the collision classes a SECOND artifact should rarely land in when the
// player already holds the first -- two primary blades (Weapon/TwoHanded both count), two
// bows, a two-hander against a held board (either order), the Quartet's whirling halo
// against any off-hand board, and the One Ring against the Great Library's (the curse
// locks every finger the library needs).
bool artifactPairCollides(const Item& a, const Item& b) {
    // b686 (owner round-56 #13: "henrick offered me a copy of the one ring when I traded him the
    // heart of the ocean -- I already had it in my possession"). Nothing collides with an artifact
    // more thoroughly than a second copy of ITSELF, and that case was the one the class list never
    // stated: the classes below are all about SLOTS, and two Rings do not contest a slot, so the
    // One Ring passed the owned-collision test against the One Ring. Stated first, and stated here
    // rather than at Henrick's counter, so every caller (his three-treasure pick, planFloorArtifact)
    // inherits it.
    if(cleanName(a.name) == cleanName(b.name)) return true;
    bool aPrim = a.type == Weapon || a.type == TwoHanded;
    bool bPrim = b.type == Weapon || b.type == TwoHanded;
    if(aPrim && bPrim) return true;
    if(a.type == Ranged && b.type == Ranged) return true;
    if((itemTwoHanded(a) && b.type == OffHand) || (itemTwoHanded(b) && a.type == OffHand)) return true;
    std::string an = cleanName(a.name), bn = cleanName(b.name);
    bool aQ = an == "The Glaive Lord's Quartet", bQ = bn == "The Glaive Lord's Quartet";
    if((aQ && b.type == OffHand) || (bQ && a.type == OffHand)) return true;
    if((an == "The One Ring" && bn == "The Ring of the Great Library")
       || (bn == "The One Ring" && an == "The Ring of the Great Library")) return true;
    // b789 (owner round-75: "I got mike tyson's gloves and sensei's wraps in henrick['s] heart
    // of the ocean trade menu ... they are colliding (same slot)"). The class list above
    // enumerates slots BY NAME -- blades, bows, boards -- and the general rule it was circling
    // never got stated, so two Gloves-slot artifacts sailed straight through. State it: two
    // artifacts that dress the SAME equip slot contest it, whatever the slot is called.
    // Rings stay exempt (two fingers, by design -- the b686 copy rule above already bars twins).
    int as = typeToEqSlot(a.type), bs = typeToEqSlot(b.type);
    if(as >= 0 && as == bs && a.type != Ring) return true;
    return false;
}
bool artifactCollidesWithOwned(const Item& cand, const PC& pc) {
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(pc.equipment[i].type != NONE && pc.equipment[i].isArtifact
           && artifactPairCollides(cand, pc.equipment[i])) return true;
    for(int i = 0; i < pc.itemCt; i++)
        if(pc.inventory[i].isArtifact && artifactPairCollides(cand, pc.inventory[i])) return true;
    return false;
}

static int planFloorArtifact(Dungeon* d, int depth) {
    if(depth < ARTIFACT_MIN_DEPTH) return -1;
    // b796 (owner round-76): "shift artifacts to be able to spawn from depth 6-9, same odds."
    // The b280 boss-floor bar is GONE with the boss himself (b780 deleted him on this branch):
    // depth 9 rolls like any qualifying floor now, which also keeps the pity honest -- with
    // ARTIFACT_MIN_DEPTH at 6 there are exactly four rollable floors (6/7/8/9), and the
    // b805 pity ladder's last rung is certain, so every full descent still meets a guardian.
    // Dev artifact-test mode: force each requested guardian's artifact onto its assigned floor
    // (multiple names => consecutive floors) and keep every OTHER floor artifact-free, so a
    // normal roll can't retire a wanted one before the player arrives. Replaces the old "save
    // at d4, set chance 100, reset" dance.
    if(g_forceArtifactActive) {
        const std::string& query = (depth >= 0 && depth <= MAX_DEPTH) ? g_forceArtifactByDepth[depth] : std::string();
        if(query.empty()) return -1; // no guardian assigned to this floor -- keep it clean
        bool any = (query == "any" || query == "*");
        int cands[512], nc = 0;
        for(size_t i = 0; i < d->errorCheck.size() && nc < 512; i++) {
            Item& it = d->errorCheck.at(i);
            if(!it.isArtifact || !it.eligible) continue;
            if(any || artifactMatchesGuardianQuery(cleanName(it.name), query)) cands[nc++] = (int) i;
        }
        if(nc <= 0) {
            debugLogEvent("GEN depth %d: --artifact '%s' matched no eligible artifact", depth, query.c_str());
            return -1;
        }
        int match = any ? cands[generateValue(0, nc - 1)] : cands[0];
        d->errorCheck.at(match).eligible = 0;
        d->artifactDrought = 0;
        debugLogEvent("GEN depth %d: FORCED artifact %s (dev --artifact '%s', %d candidate%s)",
            depth, cleanName(d->errorCheck.at(match).name).c_str(), query.c_str(),
            nc, nc == 1 ? "" : "s");
        return match;
    }
    // b479 (owner round-36): the Heart of the Ocean is STORY-GATED now. It never rolls in the
    // ordinary draw (excluded below); the only way it appears is Henrick's tale (heartStoryTold),
    // which forces it onto the floor the tale committed (d->heartFloor -- b629: drawn flat from
    // the artifact-viable floors still ahead). Placed before the re-roll gates so a farmed/banned
    // Heart floor still delivers it -- the shard event isn't a guardian the player can flee.
    // The drought zeroes HERE, when the Heart actually lands, not when the tale is told: the
    // floors in between roll their own artifacts on the ordinary pity clock (owner round-51 #8).
    if(d->heartStoryTold && depth == d->heartFloor) {
        for(size_t i = 0; i < d->errorCheck.size(); i++) {
            Item& it = d->errorCheck.at(i);
            if(it.isArtifact && artifactIsHeart(cleanName(it.name))) {
                it.eligible = 0;
                d->artifactDrought = 0;
                debugLogEvent("GEN depth %d: FORCED Heart of the Ocean (Henrick's tale was told)", depth);
                return (int) i;
            }
        }
    }
    // Floor re-roll rules: a floor whose SEEN guardian the player fled never hosts an
    // artifact again (floorArtifactBanned), and a regeneration that isn't allowed to roll
    // one (farmed floor, no prior artifact) sets suppressArtifact for this call. Both
    // still count as an artifact-less qualifying floor for the pity clock.
    if(d->suppressArtifact || d->floorArtifactBanned[depth]) {
        d->artifactDrought++;
        debugLogEvent("GEN depth %d artifact: %s -> none", depth,
                      d->floorArtifactBanned[depth] ? "floor is banned (fled a seen guardian)"
                                                    : "re-roll not eligible");
        return -1;
    }
    // b805 (owner round-77 #6): the pity LADDER. artifactDrought indexes it directly (0 = the
    // floor after a placement), clamped to the last rung -- the ladder's own top rung is what
    // "forces" a drop now, so there is no separate force counter to keep in step with it.
    static const int pity[] = { ARTIFACT_PITY_LADDER };
    static const int pityRungs = (int) (sizeof(pity) / sizeof(pity[0]));
    int rung = d->artifactDrought < 0 ? 0
             : d->artifactDrought >= pityRungs ? pityRungs - 1 : d->artifactDrought;
    int chance = pity[rung];
    int chosen = -1;
    if(generateValue(0, 99) < chance) {
        // b329 (owner: "vastly decrease the odds" of doubled-up roles): a rarity-style
        // weighted draw -- 100 per candidate, ARTIFACT_COLLISION_WEIGHT for one that
        // collides with an artifact the player already owns (equipped or packed).
        int idxs[512], wts[512], n = 0;
        long total = 0;
        for(size_t i = 0; i < d->errorCheck.size() && n < 512; i++) {
            if(!d->errorCheck.at(i).isArtifact || !d->errorCheck.at(i).eligible) continue;
            if(artifactIsHeart(cleanName(d->errorCheck.at(i).name))) continue; // b479: Heart is story-gated only
            int wt = 100;
            if(d->player && artifactCollidesWithOwned(d->errorCheck.at(i), *d->player)) {
                wt = ARTIFACT_COLLISION_WEIGHT;
            }
            idxs[n] = (int) i; wts[n] = wt; total += wt; n++;
        }
        if(n > 0) {
            long pick = generateValue(0, (int) total - 1);
            for(int k = 0; k < n; k++) {
                pick -= wts[k];
                if(pick < 0) { chosen = idxs[k]; break; }
            }
            d->errorCheck.at(chosen).eligible = 0; // one appearance per run, decided here
        }
    }
    d->artifactDrought = chosen >= 0 ? 0 : d->artifactDrought + 1;
    debugLogEvent("GEN depth %d artifact: chance %d%% (drought now %d) -> %s",
        depth, chance, d->artifactDrought,
        chosen >= 0 ? cleanName(d->errorCheck.at(chosen).name).c_str() : "none");
    return chosen;
}

// b480 (owner round-36): lay the Heart floor's shards. ONE rides the strongest rabble body (the
// carriesShard flag -- killEntity drops it to the floor at the corpse); the remaining shards are
// HIDDEN on floor tiles, at most HEART_SHARD_PER_ROOM per room, invisible but for their occasional
// blue flash. Positions ride d->heartShardR/C[] (transient). HEART_SHARD_TOTAL all told.
static void placeHeartShards(Dungeon* d) {
    d->heartShardCt = 0;
    for(int i = 0; i < 16; i++) d->heartShardFlashed[i] = 0; // b482: fresh glint tallies
    int best = -1; long bestStrength = -1;
    for(int i = 0; i < d->numMons; i++) {
        Monster& m = d->monsters[i];
        if(m.dead || m.friendly || m.isBoss || m.artifactKind != AK_NONE) continue;
        long s = (long) m.HP * (m.damage.avg() + 1); // b622: the range's middle, not its floor
        if(s > bestStrength) { bestStrength = s; best = i; }
    }
    int toHide = HEART_SHARD_TOTAL;
    if(best >= 0) { d->monsters[best].carriesShard = true; toHide--; } // one rides the strongest body
    int cap = (int)(sizeof(d->heartShardR) / sizeof(d->heartShardR[0]));
    if(toHide > cap) toHide = cap;
    for(int r = 0; r < d->numRooms && d->heartShardCt < toHide; r++) {
        const Room& rm = d->rooms[r];
        int placedHere = 0;
        for(int tries = 0; tries < 60 && placedHere < HEART_SHARD_PER_ROOM && d->heartShardCt < toHide; tries++) {
            int rr = generateValue(rm.startPos.row, rm.endPos.row);
            int cc = generateValue(rm.startPos.col, rm.endPos.col);
            if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
            if(d->map[rr][cc].hardness != 0) continue;                     // bare floor only
            // b510 (owner round-40): a shard drawn from the room's bounding-box rectangle could
            // still land on a corridor cell that merely passes through that box -- require the
            // GLYPH itself to be genuine room floor, not just hardness==0 (which corridors share).
            if(d->map[rr][cc].type != '.') continue;
            if(d->map[rr][cc].item || d->map[rr][cc].entity) continue;
            bool dup = false;
            for(int k = 0; k < d->heartShardCt; k++)
                if(d->heartShardR[k] == rr && d->heartShardC[k] == cc) { dup = true; break; }
            if(dup) continue;
            d->heartShardR[d->heartShardCt] = rr; d->heartShardC[d->heartShardCt] = cc;
            d->heartShardCt++; placedHere++;
        }
    }
    d->heartShardsPlaced = true;
    debugLogEvent("GEN HEART shards: 1 on the strongest body (idx %d), %d hidden on the floor",
                  best, d->heartShardCt);
}

// The three depth-1 starter arms: what the intro guarantees, and exactly what the weapon
// pity does NOT accept as "armed" -- the pity owes a real weapon, not a second hatchet.
static bool isStarterArm(const std::string& nm) {
    return nm == "NERF(R) dagger" || nm == "Rusty shortsword" || nm == "Chipped hatchet";
}

// The pity picker (batch 103): a rarity-weighted draw among the floor-eligible templates
// of one TYPE -- artifacts, already-placed templates and (for weapons) the three starter
// arms excluded. Returns the errorCheck index, or -1 if the floor's gates leave nothing.
static int pickPityIdx(Dungeon* d, int depth, ItemType type, const std::vector<char>& placedHere) {
    long total = 0;
    for(int pass = 0; pass < 2; pass++) {
        long pick = pass == 0 ? 0 : generateValue(0, (int) total - 1);
        for(size_t i = 0; i < d->errorCheck.size(); i++) {
            Item& it = d->errorCheck.at(i);
            if(it.type != type || !it.eligible || it.isArtifact || placedHere[i]) continue;
            if(depth < itemMinDepth(it)) continue;
            if(type == Weapon && isStarterArm(cleanName(it.name))) continue;
            if(pass == 0) { total += it.rarity; continue; }
            pick -= it.rarity;
            if(pick < 0) return (int) i;
        }
        if(total <= 0) return -1;
    }
    return -1;
}

// b623 (owner round-50 #1): how many GEAR items a floor places, by depth -- the shape of
// the budget loop's output (measured over a 400-run generator sim). It is only ever used as a
// RATIO, so its absolute accuracy doesn't matter; what matters is that deep floors deal far
// more gear than shallow ones.
static const int GEAR_SLOTS_BY_DEPTH[MAX_DEPTH + 1] = { 0, 4, 4, 5, 6, 7, 8, 8, 9, 9 };

// ...how many gear templates are COMPETING on each floor (windows overlapping it), filled in
// once per placement pass. A floor deals from a small pool late and a large one early, so the
// same weight buys a much bigger share of floor 9 than of floor 3.
static void gearPoolSizes(Dungeon* d, int out[MAX_DEPTH + 1]) {
    for(int dpt = 0; dpt <= MAX_DEPTH; dpt++) { out[dpt] = 0; }
    for(size_t i = 0; i < d->errorCheck.size(); i++) {
        Item& it = d->errorCheck.at(i);
        if(it.isArtifact || it.rarity <= 0) { continue; }
        if(it.type == Food || it.type == Light || it.type == Ammo || it.type == Flask) { continue; }
        if(itemIsPrizeGear(it)) { continue; }
        for(int dpt = max(1, itemMinDepth(it)); dpt <= min(MAX_DEPTH, itemMaxDepth(it)); dpt++) {
            out[dpt]++;
        }
    }
}

// ...and the SHARE of a run's gear an item's LIFE WINDOW exposes it to: for each floor in the
// window, the dealing that floor does divided by the pool it deals from. This is the fix for
// the frequency INVERSION the owner reported ("why is solid suspenders seen less than elven
// cloak despite [the cloak] having much more value and also being stronger? This applies to
// many other item categories as well, like the heavy crossbow being seen more than the recurve
// bow"). Nothing about RRTY caused it: a window sitting on the deep floors got dealt from more
// often AND competed against fewer surviving templates, so window POSITION -- not the catalog's
// intent -- decided how often a run met the item. Dividing each template's weight by its own
// window's share cancels both halves, and RRTY means what it says again.
static long windowShare(const Item& it, const int pool[MAX_DEPTH + 1]) {
    long share = 0; // in thousandths of a slot
    for(int dpt = max(1, itemMinDepth(it)); dpt <= min(MAX_DEPTH, itemMaxDepth(it)); dpt++) {
        int n = pool[dpt] > 0 ? pool[dpt] : 1;
        share += 1000L * GEAR_SLOTS_BY_DEPTH[dpt] / n;
    }
    return share > 0 ? share : 1;
}

// b623: STRONGER AND DEARER MEANS RARER, by construction. A smooth decay in the item's own
// worth -- its power (which now includes its mechanic) plus its price on the same scale --
// rather than a tier cliff. The catalog RRTY still separates items WITHIN a band: it is the
// hand-tuning knob. This is the rule that keeps a build-definer from turning up as often as
// the starter gear it replaces, which is what put the Roman breastplate in 86% of runs.
static long powerScarcity(const Item& it) {
    int p = itemPower(it) + itemValue(it) / VALUE_TO_POWER_DIV;
    return 100L * POWER_SCARCITY_REF / (POWER_SCARCITY_REF + (p > 0 ? p : 0));
}

// The one gear draw (batch 370): an item's weight on a floor is its catalog RRTY (b633: the
// prize slot reads RRTY as well -- one rule for both draws), cooled by the run-wide repeat
// decay, and zero outside its life window.
// b623 adds the two corrections above -- window dealing and power scarcity -- so RRTY finally
// describes how often a run MEETS the item rather than how often one floor deals it.
// b632 (owner round-51 #11: "every layer past depth 5 forces at LEAST one; more than one can
// spawn, it'll just take from other items that would've spawned"): prize gear is no longer
// walled off from the ordinary draw. It competes in the budget loop like everything else --
// which is exactly how a second prize "takes from other items", since its power is charged to
// the same floor budget -- thinned by PRIZE_ORDINARY_WEIGHT_PCT on top of the worth curve that
// already makes it scarce. gateDepth (default: the floor itself) is the depth the LIFE WINDOW
// is tested against, so the depth-4 jackpot can reach the whole prize catalog.
static long gearDrawWeight(Dungeon* d, size_t i, int depth, const std::vector<char>& placedHere,
                           bool prizeDraw, const int pool[MAX_DEPTH + 1],
                           int gateDepth = -1, bool banPrize = false) {
    Item& it = d->errorCheck.at(i);
    if(placedHere[i] || it.isArtifact || !it.eligible) { return 0; }
    if(it.type == Food || it.type == Light || it.type == Ammo || it.type == Flask) { return 0; }
    bool prize = itemIsPrizeGear(it);
    if(prizeDraw && !prize) { return 0; } // the guaranteed slot draws from the band alone
    // b679 (owner round-56 #6: "artifact negating all prize items does not work -- I got the one
    // ring and stormcaller longbow on the same layer"). On an artifact floor the artifact IS the
    // reward: no prize-band gear is drawn beside it, by ANY route. b632 had dropped b453's
    // artifact-floor exemption from the forced prize SLOT, but the bonus prizes that ride the
    // ordinary budget at PRIZE_ORDINARY_WEIGHT_PCT were never gated at all -- so "the artifact
    // negates prizes" was true of one of the two doors prize gear comes through. Both, now.
    if(banPrize && prize) { return 0; }
    int gate = gateDepth < 0 ? depth : gateDepth;
    if(gate < itemMinDepth(it) || gate > itemMaxDepth(it)) { return 0; }
    long base = it.rarity;
    if(base > 0) {
        // RRTY 0 still means "never placed by the gear draw" (the fallen glaive, which only
        // exists as a thrown copy) -- the corrections below never lift a zero off the floor.
        // b633: the prize slot draws by RRTY and worth too, where it used to hand every prize a
        // flat 100. The band shares ONE window now, so windowShare would divide every prize by the
        // same number -- it is skipped there rather than cancelled. That makes RRTY the one dial
        // for how often a run meets a given prize (the owner's 15-25% band), instead of "one over
        // however many prizes exist", which no per-item tuning could reach.
        if(!prizeDraw) {
            base = base * GEAR_WEIGHT_NORM * 1000 / windowShare(it, pool); // normalize the window
        }
        base = base * powerScarcity(it) / 100;                          // then thin by worth
        if(prize && !prizeDraw) { base = base * PRIZE_ORDINARY_WEIGHT_PCT / 100; } // b632: a bonus prize is a treat
        if(base < 1) { base = 1; } // every template in its window keeps a real chance
    }
    // b579 (owner round-45 #1): the first REPEAT_DECAY_FREE copies of a template draw at full
    // weight; each copy past that cools the weight by ITEM_REPEAT_DECAY_PCT% (compounding -- a
    // true -15% per extra placement). Below that threshold the run has seen it too few times to
    // start suppressing it.
    long w = base;
    for(int over = it.genCount - REPEAT_DECAY_FREE; over > 0; over--)
        w = w * (100 - ITEM_REPEAT_DECAY_PCT) / 100;
    return w;
}

// One weighted draw-without-replacement from the floor's eligible gear (prizeDraw picks
// from the prize band instead). Returns the errorCheck index, or -1 if the window is empty.
static int drawGearIdx(Dungeon* d, int depth, const std::vector<char>& placedHere, bool prizeDraw,
                       const int pool[MAX_DEPTH + 1], int gateDepth = -1,
                       bool banPrize = false) {
    long total = 0;
    for(size_t i = 0; i < d->errorCheck.size(); i++) {
        total += gearDrawWeight(d, i, depth, placedHere, prizeDraw, pool, gateDepth, banPrize);
    }
    if(total <= 0) { return -1; }
    long pick = generateValue(0, (int) (total - 1));
    for(size_t i = 0; i < d->errorCheck.size(); i++) {
        pick -= gearDrawWeight(d, i, depth, placedHere, prizeDraw, pool, gateDepth, banPrize);
        if(pick < 0) { return (int) i; }
    }
    return -1;
}

// Scatters the floor's gear (batch 370: THE single algorithm -- life windows + one weighted
// draw + a power budget; the old exception pile of deep rarity bonuses, prize caps/bans/
// pity, mid-tier patch, junk-value floor, high-power allowance and per-name clamps is
// retired). At least minItems are placed, then more while their combined itemPower fits
// the level's budget. Every floor from DEEP_ITEM_LEVEL also owes exactly ONE prize-band
// find via its own draw -- see the prize slot below.
// artifactFloor marks a floor whose prize is an artifact (planFloorArtifact chose one).
// The artifact itself NEVER lies on the ground -- its guardian carries it (killEntity
// drops it on the guardian's corpse) and the Heart arrives as shards -- but an artifact
// floor still squeezes the ordinary-gear budget: the artifact is the floor's headline.
// Returns the number of prize-band finds committed (0 or 1).
static int placeItems(Dungeon* d, int depth, bool artifactFloor) {
    bool haveStartRoom = d->player->currentRoom >= 0 && d->player->currentRoom < d->numRooms;
    Room startRoom = d->rooms[haveStartRoom ? d->player->currentRoom : 0];

    bool placedArtifact = artifactFloor; // the squeeze applies to guardian and shard floors alike
    int starterR[3], starterC[3], starterN = 0; // depth-1 starter arms -- pinned against re-scatter

    // One copy of a gear template per floor. The depth gate leaves floors 1-2 only the junk
    // tier to draw from, so uniform picks doubled (up to quadrupled) the same cap or dagger
    // on half of all floors -- playtests read that as items "duplicating themselves".
    std::vector<char> placedHere(d->errorCheck.size(), 0);
    int gearPool[MAX_DEPTH + 1];
    gearPoolSizes(d, gearPool); // how many templates compete on each floor (b623's normalizer)

    // ---- the starter arms on depth 1, IN THE START ROOM: they lie within sight of where the
    // player wakes, so arming up is the intro's first step -- not a floor-wide scavenger hunt
    // fought bare-handed (playtest: players tanked chip damage while searching for the old
    // anywhere-on-the-floor spawn).
    //
    // b762 (round 66, owner: "a massive early game health crunch"): ALL THREE are laid out now,
    // where the floor used to draw ONE of them uniformly. The three are not close: they add
    // +1.5, +3.0 and +4.5 mean damage to the bare fist's 2.0, so the draw set the opening melee
    // at 3.5, 5.0 or 6.5 -- an 86% swing decided before the player touched a key. Against floor
    // 1's five 17 HP monsters that is 5 exchanges per kill or 3, and at ~3.4 damage taken per
    // exchange, roughly 85 HP to clear the floor or 45, out of 100. A third of runs opened one
    // bad coin flip down and never got the health back, because nothing gives it back.
    // Laying all three out costs the floor nothing it did not already spend (the budget loop
    // skips claimed templates either way, and all three together are 26 itemPower against the
    // start room's cap of START_ROOM_POWER_CAP) and it turns the swing into the opening CHOICE
    // it always looked like: quick and accurate, middling, or heavy.
    if(depth == 1) {
        int idxs[3], n = 0;
        for(size_t i = 0; i < d->errorCheck.size(); i++) {
            std::string nm = cleanName(d->errorCheck.at(i).name);
            if(nm == "NERF(R) dagger" || nm == "Rusty shortsword" || nm == "Chipped hatchet")
                idxs[n++] = (int) i;
            if(n == 3) break;
        }
        for(int s = 0; s < n && haveStartRoom; s++) {
            Item& starter = d->errorCheck.at(idxs[s]);
            int tries = 0, r = 0, c = 0;
            do {
                r = generateValue(startRoom.startPos.row, startRoom.endPos.row);
                c = generateValue(startRoom.startPos.col, startRoom.endPos.col);
                tries++;
            } while((d->map[r][c].hardness != 0 || d->map[r][c].item || d->map[r][c].entity
                     || d->map[r][c].type == '<' || d->map[r][c].type == '>') && tries < 1000);
            if(tries < 1000) {
                d->map[r][c].item = &starter;
                starterR[starterN] = r; starterC[starterN] = c; // pin: redistribution must not re-scatter
                starterN++;
                placedHere[idxs[s]] = 1; // claimed: no second dagger from the budget loop
                debugLogEvent("GEN depth 1 starter arm: %s at cell(%d,%d) (start room)",
                    cleanName(starter.name).c_str(), r, c);
            }
        }
        // Batch 119 (owner): the guaranteed start-room starter + the floor-2 weapon pity now
        // cover early arming, so the iron sword and steel mace no longer get a special floor-1
        // chance. They're simply barred from floor 1 (claimed so the budget loop skips them)
        // and first appear on floor 2 onward like any other gear.
        for(size_t i = 0; i < d->errorCheck.size(); i++) {
            std::string nm = cleanName(d->errorCheck.at(i).name);
            if(nm == "Iron sword" || nm == "Steel mace") {
                placedHere[i] = 1;
            }
        }
    }

    // Deep levels (5-9) get richer loot: a wider power budget and item ceiling. (b370: the
    // deep RARITY bonus is gone -- depth windows already decide who competes down here.)
    bool deep      = depth >= DEEP_ITEM_LEVEL;
    bool shallow   = depth <= SHALLOW_ITEM_LEVEL; // b649: the mirror tier -- the opening floors thin out
    int hardCap    = deep ? DEEP_ITEM_HARD_CAP : shallow ? SHALLOW_ITEM_HARD_CAP : ITEM_HARD_CAP;
    // Fewer-better: the minimum grows every OTHER floor; the per-item budget (raised in step)
    // spends the same total power on about half as many, individually stronger, items.
    int minItems   = BASE_ITEM_COUNT + (depth - 1) / ITEM_MIN_DEPTH_DIV;
    int powerCap   = minItems * (ITEM_BUDGET_BASE + depth * ITEM_BUDGET_PER_DEPTH);
    if(deep) powerCap += powerCap * DEEP_BUDGET_BONUS_PCT / 100;
    if(shallow) powerCap -= powerCap * SHALLOW_BUDGET_CUT_PCT / 100; // b649: the opening floors are lean
    // An old armory keeps its racks stocked: wider power budget, one extra strong find.
    if(g_theme == THEME_ARMORY) { powerCap = powerCap * THEME_ARMORY_POWER_PCT / 100; minItems++; }
    // An artifact on the floor is still the headline: squeeze the ordinary-gear budget so it
    // doesn't arrive alongside a full complement of extras. (b370 softens b221's TOTAL prize
    // ban to "the artifact plus at most the one prize slot" -- measured, the ban was the
    // single biggest reason the prize catalog never reached the player.)
    if(placedArtifact) { powerCap /= ARTIFACT_POWER_SQUEEZE_DIV; }
    int placed = 0, usedPower = 0;
    bool haveWeapon = false, haveTorso = false; // slot bookkeeping for the pity guarantee below
    int prizeCt = 0;
    // ---- ordinary gear: weighted draws without replacement until the budget is spent.
    while(placed < hardCap) {
        if(placed >= minItems && usedPower >= powerCap) { break; }
        int num = drawGearIdx(d, depth, placedHere, false, gearPool, -1, placedArtifact); // b679
        if(num < 0) { break; } // the floor's window is out of templates
        Item& it = d->errorCheck.at(num);
        int pw = itemPower(it);
        if(placed >= minItems && usedPower + pw > powerCap) { break; } // budget spent
        // Commit: find an open floor cell (strong items kept out of the start room; b796 --
        // a start room already holding SPAWN_ROOM_ITEM_CAP items takes nothing more).
        bool keepOutOfStart = haveStartRoom
            && (isHighPower(it) || startRoomAtItemCap(d, startRoom));
        int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL), tries = 0;
        while((d->map[r][c].hardness != 0 || d->map[r][c].item
               || (keepOutOfStart && cellInRoom(startRoom, r, c))) && tries < 1000) {
            r = generateValue(1, MAX_USE_ROW); c = generateValue(1, MAX_USE_COL); tries++;
        }
        if(tries >= 1000) { break; } // the floor is out of open cells -- stop, don't spin
        d->map[r][c].item = &it;
        placedHere[num] = 1;
        it.genCount++; // cools this template's weight for the rest of the run
        usedPower += pw; placed++;
        // A starter-tier arm doesn't count as "armed" -- the loop dealing the floor a
        // chipped hatchet was exactly the luck the pity exists to correct.
        if(it.type == Weapon && !isStarterArm(cleanName(it.name))) haveWeapon = true;
        if(it.type == Armor) haveTorso = true;
    }
    // Weapon/armor PITY (batch 103, from the b101 analysis: the budget guarantees each
    // floor's TOTAL power, never where it lands -- runs opened on three shields and gloves
    // and met depth 3 swordless). Mirror the depth-1 starter guarantee at the slot level:
    // floor WEAPON_PITY_DEPTH always holds at least one true weapon, floor ARMOR_PITY_DEPTH
    // at least one torso piece. Only tops up what the budget loop missed.
    if((depth == WEAPON_PITY_DEPTH && !haveWeapon) || (depth == ARMOR_PITY_DEPTH && !haveTorso)) {
        ItemType want = depth == WEAPON_PITY_DEPTH ? Weapon : Armor;
        int pi = pickPityIdx(d, depth, want, placedHere);
        if(pi >= 0) {
            Item& it = d->errorCheck.at(pi);
            // b796: the pity respects the spawn-room item cap like every other path.
            bool pityKeepOut = haveStartRoom && startRoomAtItemCap(d, startRoom);
            int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL), tries = 0;
            while((d->map[r][c].hardness != 0 || d->map[r][c].item || d->map[r][c].entity
                   || d->map[r][c].type == '<' || d->map[r][c].type == '>'
                   || (pityKeepOut && cellInRoom(startRoom, r, c))) && tries < 1000) {
                r = generateValue(1, MAX_USE_ROW); c = generateValue(1, MAX_USE_COL); tries++;
            }
            if(tries < 1000) {
                d->map[r][c].item = &it;
                placedHere[pi] = 1;
                it.genCount++;
                usedPower += itemPower(it); placed++;
                debugLogEvent("GEN depth %d PITY %s: %s at cell(%d,%d)", depth,
                    want == Weapon ? "weapon" : "armor", cleanName(it.name).c_str(), r, c);
            }
        }
    }
    // ---- ARCHETYPE SPREAD, observed only (b711, owner round-60 #2: "remove the artificial
    // filter for increasing item 'axis' variety -- I don't like how it forces the game to give
    // variety rather than it happening naturally").
    // b624 had a floor OWE a number of distinct build axes and force-placed a restricted draw
    // to reach it. That guarantee is gone: what the draw deals is what the floor offers, and a
    // floor that happens to say "hit harder" five times is now a floor that happens to say that.
    // The MEASUREMENT stays -- the axes are still counted and logged, because the question the
    // guarantee was invented to answer ("is the descent actually offering more than one way to
    // play?") is still worth being able to check off a real run's log instead of assuming.
    {
        bool haveArch[ARCH_COUNT] = { false };
        for(int r = 1; r <= MAX_USE_ROW; r++) {
            for(int c = 1; c <= MAX_USE_COL; c++) {
                Item* it = d->map[r][c].item;
                if(!it || it->isArtifact) { continue; }
                int a = itemArchetype(*it);
                if(a >= 0 && a < ARCH_COUNT) { haveArch[a] = true; }
            }
        }
        int have = 0;
        for(int a = 0; a < ARCH_COUNT; a++) { if(haveArch[a]) { have++; } }
        debugLogEvent("GEN depth %d archetypes: %d of %d offered (unforced)", depth, have, ARCH_COUNT);
    }
    // ---- THE PRIZE SLOT (batch 370, owner: "ensure that across runs, the player will
    // encounter a variety of prize-tier items, not just the same ones over and over").
    // Replaces the b173 pity, the b204 caps and the b221 artifact-floor ban whole: every
    // NON-ARTIFACT floor from DEEP_ITEM_LEVEL owes exactly ONE prize-band find (b633: drawn by
    // RRTY and worth, over the one shared prize window, cooled by the repeat decay so a run
    // rarely meets the same prize twice). b453 (owner round-34: "items may be overtuned ... tune down prize-class
    // GENERATION/power"): a d5-9 run was banking a prize EVERY floor -- ~5 build-definers plus
    // its artifacts, so a 3-artifact win barely got scratched. An artifact floor's reward is now
    // the artifact ALONE (no bonus ground prize beside it), cutting the run's prize count ~30%
    // while non-artifact deep floors keep the variety guarantee.
    // b632 (owner round-51 #11): "every layer past depth 5 forces at LEAST one" -- so the
    // artifact-floor exemption b453 added is gone: an artifact floor now owes its prize too
    // (the budget squeeze above still keeps the rest of that floor lean). And "a rare chance of
    // prize items appearing on depth 4 (jackpot)": PRIZE_JACKPOT_PCT of depth-4 floors force one
    // early, drawn against the WHOLE prize catalog (gateDepth = MAX_DEPTH opens every prize
    // window) -- an early jackpot should be able to hand out anything, which is what makes it one.
    // b679 (owner round-56 #6): and the artifact-floor exemption is BACK. The owner's report --
    // the One Ring and a stormcaller longbow on one layer -- is exactly b632's rule working as
    // written, and the owner's rule is the one that wins: an artifact floor's reward is the
    // artifact, alone. The forced slot is skipped here; the ordinary budget's bonus prizes are
    // shut off at the draw (banPrize above), which is the door b632 never closed.
    bool forcePrize = depth >= DEEP_ITEM_LEVEL && !placedArtifact;
    // b796 (owner round-76): "shift prize class items to be able to spawn from depth 5-9
    // (instead of 4-9), moving the slim odds of depth 4 now to depth 5." The d4 jackpot
    // leaves whole; in its place PRIZE_JACKPOT_PCT of depth-PRIZE_JACKPOT_DEPTH (5) floors
    // deal a SECOND prize beside the forced one. The old gateDepth = MAX_DEPTH trick is
    // moot -- d5 already opens the one shared prize window -- and an artifact floor still
    // deals neither (b679's rule: that floor's reward is the artifact, alone).
    bool jackpot = !placedArtifact && depth == PRIZE_JACKPOT_DEPTH
                   && generateValue(0, 99) < PRIZE_JACKPOT_PCT;
    int prizeDeals = (forcePrize ? 1 : 0) + (jackpot ? 1 : 0);
    for(int deal = 0; deal < prizeDeals; deal++) {
        int pi = drawGearIdx(d, depth, placedHere, true, gearPool, -1);
        if(pi >= 0) {
            Item& it = d->errorCheck.at(pi);
            int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL), tries = 0;
            while((d->map[r][c].hardness != 0 || d->map[r][c].item || d->map[r][c].entity
                   || d->map[r][c].type == '<' || d->map[r][c].type == '>'
                   || (haveStartRoom && cellInRoom(startRoom, r, c))) && tries < 1000) {
                r = generateValue(1, MAX_USE_ROW); c = generateValue(1, MAX_USE_COL); tries++;
            }
            if(tries < 1000) {
                d->map[r][c].item = &it;
                placedHere[pi] = 1;
                it.genCount++;
                usedPower += itemPower(it); placed++;
                prizeCt++;
                debugLogEvent("GEN depth %d PRIZE slot: %s at cell(%d,%d)%s%s", depth,
                              cleanName(it.name).c_str(), r, c,
                              placedArtifact ? " (beside the artifact)" : "",
                              deal == 1 ? " [DEPTH-5 DOUBLE]" : "");
            }
        }
    }
    // If the gear's power ended up piled into one corner of the floor, spread it back out
    // (but never move the pinned starter weapon out of the start room).
    redistributeItemPower(d, startRoom, haveStartRoom, starterR, starterC, starterN);
    debugLogEvent("GEN depth %d gear: placed %d (min %d) | power %d/%d cap | prize %d%s",
        depth, placed, minItems, usedPower, powerCap, prizeCt,
        placedArtifact ? " | artifact squeeze" : "");
    return prizeCt;
}

// Places the utility items (Food / Light / Ammo) that carry no itemPower, by a dedicated
// per-category COUNT quota instead of the gear power-budget loop -- so a floor holds a sane,
// tier-appropriate amount of each (one light, a lean ammo trickle, a healthy food supply)
// without the old "free slot" flooding or the band-aid skip gates. Selection within a
// category is rarity-weighted and respects the value depth gate; cells are random open floor.
// b623 (owner round-50 #1): "quiver of bolts should not be most common on early floors, skew
// them more towards later floors". Ammo carries no itemPower and its VALUE is small, so the
// gear machinery had nothing to hold a stack back: bolts turned up on ~20% of EVERY floor,
// floor 1 included, though the crossbows that give them their reason are a deep-floor find.
// Ammo intros by the ARM it belongs to instead -- arrows with the first bows, bolts with the
// crossbows -- and past its intro its weight RAMPS with depth, so the deep floors (where a
// ranged build is burning shots) are where the big stacks lie. (b784: knives left the game.)
static int ammoIntroDepth(const Item& it) {
    switch(ammoTypeOf(it)) {
        case AMMO_BOLT:  return AMMO_BOLT_INTRO_DEPTH;  // the crossbows' shot
        default:         return 1;                      // arrows (and the retired slots): from the start
    }
}

// Weight for one utility template on this floor: its RRTY, plus (for ammo past its intro) a
// per-floor ramp so late-arm stacks concentrate deep instead of spreading flat over the run.
static long utilityDrawWeight(const Item& it, int depth) {
    long w = it.rarity;
    if(it.type == Ammo) {
        int intro = ammoIntroDepth(it);
        if(depth < intro) { return 0; }
        if(intro > 1) { w = w * (100 + AMMO_LATE_RAMP_PCT * (depth - intro)) / 100; }
    }
    return w;
}

static Item* pickWeightedUtility(Dungeon* d, int depth, ItemType type) {
    // b370: the b204 noPrize filter is retired with the prize caps -- a high-VAL utility
    // piece (the lantern of revealing) is just a rare lantern, not part of the prize band.
    long total = 0;
    for(Item& it : d->errorCheck)
        if(it.type == type && it.eligible && !it.isArtifact && depth >= itemMinDepth(it))
            total += utilityDrawWeight(it, depth);
    if(total <= 0) return nullptr;
    long pick = generateValue(0, (int) total - 1);
    for(Item& it : d->errorCheck)
        if(it.type == type && it.eligible && !it.isArtifact && depth >= itemMinDepth(it)) {
            pick -= utilityDrawWeight(it, depth);
            if(pick < 0) return &it;
        }
    return nullptr;
}

// Dev artifact-test kit (batch 149): pick a realistic worn item for `type` that a player could
// plausibly have BY this depth -- rarity-weighted among eligible, non-artifact catalog pieces
// past their itemMinDepth gate, with prize/treasure-class loot (value >= HIGH_VALUE_RRTY)
// excluded so the kit never hands out build-defining rarities (the warlord's crown / ring of
// protection / elven cloak pile-up the owner flagged as far too strong -- and unobtainable -- at
// depth 5). Rarity-weighting also makes each slot roll independently, so no more full set of
// near-prizes at once. Falls back to the cheapest eligible piece if a slot has only prize loot.
// Dev-only (reached solely through Main.cpp devKitAndDrop). Returns nullptr if the slot is empty.
Item* devLoadoutPick(Dungeon* d, int depth, ItemType type) {
    // Three filters give a loadout that resembles a real player's at this depth: (1) OBTAINABLE
    // -- eligible, non-artifact, past its itemMinDepth gate; (2) NOT PRIZE -- value below the
    // treasure threshold, so the warlord's crown / near-prize rarities the owner flagged never
    // appear; (3) NOT JUNK -- power at/above the candidate midpoint, so the kit isn't the weakest
    // common starter gear (the NERF-dagger tier that rarity-weighting alone favours). Among
    // survivors, rarity-weight the pick so genuinely rare gear stays rare per slot (no full set
    // of scarce finds at once). Fallbacks keep every slot filled.
    Item* obtainableBest = nullptr; int obtainableBestPw = -1;
    int loPw = 1 << 30, hiPw = -1;
    for(Item& it : d->errorCheck) {
        if(it.type != type || !it.eligible || it.isArtifact || depth < itemMinDepth(it)) continue;
        int p = itemPower(it);
        if(p > obtainableBestPw) { obtainableBestPw = p; obtainableBest = &it; } // overall fallback
        if(itemValue(it) >= HIGH_VALUE_RRTY) continue; // prize loot stays out of the test kit
        if(p < loPw) loPw = p;
        if(p > hiPw) hiPw = p;
    }
    if(hiPw < 0) return obtainableBest; // only prize-class pieces exist -> best obtainable of them
    int thresh = loPw + (hiPw - loPw) / 2; // drop the weaker half of the non-prize band
    long total = 0;
    for(Item& it : d->errorCheck) {
        if(it.type != type || !it.eligible || it.isArtifact || depth < itemMinDepth(it)) continue;
        if(itemValue(it) >= HIGH_VALUE_RRTY || itemPower(it) < thresh) continue;
        total += it.rarity;
    }
    if(total <= 0) return obtainableBest;
    long pick = generateValue(0, (int) total - 1);
    for(Item& it : d->errorCheck) {
        if(it.type != type || !it.eligible || it.isArtifact || depth < itemMinDepth(it)) continue;
        if(itemValue(it) >= HIGH_VALUE_RRTY || itemPower(it) < thresh) continue;
        pick -= it.rarity;
        if(pick < 0) return &it;
    }
    return obtainableBest;
}

// b504 (owner round-38): a hidden Heart shard must never end up UNDER a floor item. placeHeartShards
// already skips existing items, but the utility scatter runs AFTER the shards -- this lets it steer
// clear of the shard tiles too (combat gear is placed BEFORE the shards, so those are safe already).
static bool cellHasShard(const Dungeon* d, int r, int c) {
    for(int k = 0; k < d->heartShardCt; k++)
        if(d->heartShardR[k] == r && d->heartShardC[k] == c) return true;
    return false;
}

static bool placeUtilityOnFloor(Dungeon* d, Item& it) {
    // b796: utility respects the spawn-room item cap too -- this path had NO start-room
    // rule at all, so a floor's whole larder could pile up around the arrival stair.
    bool haveStart = d->player && d->player->currentRoom >= 0 && d->player->currentRoom < d->numRooms;
    const Room& sroom = d->rooms[haveStart ? d->player->currentRoom : 0];
    bool keepOut = haveStart && startRoomAtItemCap(d, sroom);
    int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL), tries = 0;
    while((d->map[r][c].hardness != 0 || d->map[r][c].item || cellHasShard(d, r, c)
           || (keepOut && cellInRoom(sroom, r, c))) && tries < 1000) {
        r = generateValue(1, MAX_USE_ROW); c = generateValue(1, MAX_USE_COL); tries++;
    }
    if(tries >= 1000) return false;
    d->map[r][c].item = &it; it.genCount++;
    return true;
}

static void placeUtilityItems(Dungeon* d, int depth, bool guaranteeFood = false) {
    int lights = 0, ammo = 0, food = 0, dubious = 0, nutritious = 0;
    // LIGHT: at most one per floor (you only ever need one); weak torches dominate via RRTY,
    // so finds stay modest in power -- no more carpet of bright/phosphorescent lanterns.
    // b779: d1..LIGHT_GUARANTEE_DEPTH skip the miss roll -- the run must not OPEN blind
    // (see GameConstants; a 7/30 live run went dark d1-d3 and died).
    if(depth <= LIGHT_GUARANTEE_DEPTH || generateValue(0, 99) < LIGHT_FLOOR_PCT) {
        Item* lt = pickWeightedUtility(d, depth, Light);
        if(lt && placeUtilityOnFloor(d, *lt)) lights++;
    }
    // AMMO: most floors carry a stack so a ranged build is never starved (the old lean trickle
    // let a whole run go dry); the deep floors -- where ranged is a primary damage source -- can
    // carry a second. Shop still sells it as a reliable top-up.
    if(generateValue(0, 99) < AMMO_FLOOR_PCT) {
        Item* am = pickWeightedUtility(d, depth, Ammo);
        if(am && placeUtilityOnFloor(d, *am)) ammo++;
        if(ammo > 0 && depth >= AMMO_SECOND_DEPTH && generateValue(0, 99) < AMMO_SECOND_PCT) {
            Item* am2 = pickWeightedUtility(d, depth, Ammo);
            if(am2 && placeUtilityOnFloor(d, *am2)) ammo++;
        }
    }
    // FOOD -- the run's ONLY recovery channel (there is no passive regeneration; the shop's maxHP
    // upgrade is a CEILING and deliberately heals nothing). b761 (round 66, owner: "a massive early
    // game health crunch"): the supply used to be `FOOD_BASE_COUNT + depth/3 + (depth>=4)`, an
    // INTEGER STEP, and the thing it has to answer is not. Measured over 200 generated runs, floor
    // 1 and floor 2 carried the SAME healing -- 23.4 and 20.3 HP -- while floor 2's monsters carry
    // 3.7x floor 1's offensive load (18.8 -> 69.9 damage per turn of floor). Every three-floor
    // block had the same flat spot; the two curves only ever met by accident.
    //
    // A LINEAR ramp with a probabilistic remainder instead: the whole numbers land as before and
    // the fraction is paid as a chance, so the supply moves with EVERY floor rather than every
    // third one. FOOD_JITTER_PCT is retired -- the remainder IS the jitter now, and it means
    // something.
    int foodTenths = depth * FOOD_PER_DEPTH_PCT;
    int foodTarget = FOOD_BASE_COUNT + foodTenths / 100
                   + (generateValue(0, 99) < foodTenths % 100 ? 1 : 0);
    for(int guard = 0; food < foodTarget && guard < 100; guard++) {
        Item* fd = pickWeightedUtility(d, depth, Food);
        if(!fd) break;
        // b796 (owner round-76): the opening floors' scant ration is always REAL now -- the
        // b761 top-up loop that used to FORCE a nutritious ration onto d1-3 is gone (it was a
        // floor of 1 whole food under the target math, which is exactly the early skew the
        // owner asked cut), and in its place the early draw simply never deals the gamble.
        if(cleanName(fd->name) == "Dubious food"
           && (dubious >= DUBIOUS_FOOD_CAP || depth <= EARLY_NUTRITIOUS_DEPTH)) continue;
        if(!placeUtilityOnFloor(d, *fd)) continue;
        if(cleanName(fd->name) == "Dubious food") { dubious++; } else { nutritious++; }
        food++;
    }
    // b437 (owner round-33): the Final Wave floor guarantees real rations for its hungry
    // fight. Top up to FINAL_WAVE_FOOD_MIN NON-Dubious foods (the quota above usually meets
    // it on the deep floors, so this only bites when the roll came up lean or all-Dubious).
    if(guaranteeFood) {
        for(int guard = 0; nutritious < FINAL_WAVE_FOOD_MIN && guard < 200; guard++) {
            Item* fd = pickWeightedUtility(d, depth, Food);
            if(!fd) break;
            if(cleanName(fd->name) == "Dubious food") continue; // never guarantee a gamble
            if(!placeUtilityOnFloor(d, *fd)) continue;
            nutritious++; food++;
        }
    }
    debugLogEvent("GEN depth %d utility: lights %d | ammo %d | food %d (target %d, dubious %d/%d, nutritious %d%s)",
        depth, lights, ammo, food, foodTarget, dubious, DUBIOUS_FOOD_CAP, nutritious,
        guaranteeFood ? ", WAVE-guaranteed" : "");
}

// Scatters `count` gold piles ('$' floor cells) onto empty floor. The amount is
// rolled when the player steps on the pile, so nothing needs to be stored here.
static void placeGold(Dungeon* d, int count) {
    for(int i = 0; i < count; i++) {
        int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL), tries = 0;
        while((d->map[r][c].hardness != 0 || d->map[r][c].item || d->map[r][c].entity
               || d->map[r][c].type == '<' || d->map[r][c].type == '>'
               || d->map[r][c].type == GOLD_PILE_TYPE) && tries < 1000) {
            r = generateValue(1, MAX_USE_ROW); c = generateValue(1, MAX_USE_COL); tries++;
        }
        if(tries < 1000) d->map[r][c].type = GOLD_PILE_TYPE;
    }
}

// How many rooms a level of the given depth gets (more as you go deeper). (b345: the
// DEEP_EXTRA_ROOMS top-up existed to repay coverage the room shrink took away; both gone.)
static int roomsForDepth(int depth) {
    int n = BASE_ROOM_COUNT + (depth - 1) * ROOMS_PER_DEPTH;
    return clamp(n, BASE_ROOM_COUNT, MAX_ROOM_COUNT);
}

// Size of the largest 4-connected blob of corridor ('#') cells -- i.e. the longest
// stretch the player can walk without stepping into a room. Used to keep early floors
// from sprawling.
static int longestCorridorRun(const Dungeon* d) {
    static bool seen[ROWS][COLS];
    for(int i = 0; i < ROWS; i++) for(int j = 0; j < COLS; j++) seen[i][j] = false;
    static int stackR[ROWS * COLS], stackC[ROWS * COLS];
    int best = 0;
    for(int i = 1; i <= MAX_USE_ROW; i++) {
        for(int j = 1; j <= MAX_USE_COL; j++) {
            if(d->map[i][j].type != '#' || seen[i][j]) continue;
            int sp = 0, cnt = 0; stackR[sp] = i; stackC[sp] = j; sp++; seen[i][j] = true;
            while(sp > 0) {
                sp--; int r = stackR[sp], c = stackC[sp]; cnt++;
                static const int dr[4] = {-1, 1, 0, 0}, dc[4] = {0, 0, -1, 1};
                for(int k = 0; k < 4; k++) {
                    int nr = r + dr[k], nc = c + dc[k];
                    if(nr >= 1 && nr <= MAX_USE_ROW && nc >= 1 && nc <= MAX_USE_COL
                       && !seen[nr][nc] && d->map[nr][nc].type == '#') {
                        seen[nr][nc] = true; stackR[sp] = nr; stackC[sp] = nc; sp++;
                    }
                }
            }
            if(cnt > best) best = cnt;
        }
    }
    return best;
}

// Frees the grids of the rooms currently in d->rooms[0..numRooms) so a compact-floor
// retry can rebuild without leaking the (bulk) room allocations.
static void freeRoomGrids(Dungeon* d) {
    for(int i = 0; i < d->numRooms; i++) {
        if(!d->rooms[i].grid) continue;
        for(int j = 0; j < d->rooms[i].numRows; j++) free(d->rooms[i].grid[j]);
        free(d->rooms[i].grid);
        d->rooms[i].grid = NULL;
    }
}

// Carve a corridor SPUR from a chosen wall-exit cell (sr,sc) toward (tr,tc), opening only
// virgin rock (' '). Batch 148: the walk STOPS the instant it re-joins the existing network
// (steps onto any already-open cell) rather than pressing on to the target center. The old
// version walked the whole way, so a spur that ran near an existing corridor carved a SECOND
// parallel run beside it -- the ugly double-wide passages the owner spotted in the early game.
// Stopping at the first merge makes each four-way exit a short spur that ties into the nearest
// corridor; connectivity is already guaranteed by the spanning tree, so shorter spurs are safe.
static void carveFromTo(Dungeon* d, int sr, int sc, int tr, int tc) {
    int r = sr, c = sc;
    while(r != tr || c != tc) {
        if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) break;
        if(d->map[r][c].type == ' ') { d->map[r][c].type = '#'; d->map[r][c].hardness = 0; }
        else if(!(r == sr && c == sc)) break; // reached an existing open cell -> merged, done
        int sideways = rand() % 2;
        if(c == tc || (!sideways && r != tr)) r += (tr > r) ? 1 : -1;
        else                                  c += (tc > c) ? 1 : -1;
    }
}

// Batch 169 (owner: "lots of little paths on the outskirts of rooms which don't lead
// anywhere"): shave REDUNDANT corridor cells after all carving is done. The drunk walks
// (spanning tree, extra loops, four-way exits) braid when they run near existing open
// ground -- carveFromTo's merge-stop only fires when the walk STEPS ONTO an open cell, so
// a walk running parallel one tile away (or touching only diagonally) still carves comb
// teeth and parallel runs that read as dead-end stubs hugging rooms. One prune pass
// deletes a '#' cell when (a) it is a blind tip (<=1 open 8-neighbor), or (b) all its open
// 8-neighbors stay mutually reachable by CARDINAL steps inside the surrounding 5x5 window
// without it -- a local detour exists, so deleting it provably preserves global
// connectivity (any path through the cell reroutes along the detour). The cardinal-only
// detour check is deliberately stricter than the game's 8-way movement: it keeps L-corners
// and never leaves two corridors joined only corner-to-corner, so corridors stay visually
// contiguous. Iterated to fixpoint by the caller; verified over 72 generated floors
// (flood-fill all-connected, zero blind tips, braids/combs gone).
static bool pruneCorridorOnce(Dungeon* d) {
    bool removed = false;
    for(int i = 1; i <= MAX_USE_ROW; i++) {
        for(int j = 1; j <= MAX_USE_COL; j++) {
            if(d->map[i][j].type != '#') { continue; }
            // Batch 182: the prune can run POST-PLACEMENT now (the Final Wave's remodel) --
            // never seal a body, loot, or the player back into the rock.
            if(d->map[i][j].entity || d->map[i][j].item) { continue; }
            int nbr[8][2], nn = 0; // the open 8-neighbors that must survive the deletion
            for(int r = i - 1; r <= i + 1; r++) {
                for(int c = j - 1; c <= j + 1; c++) {
                    if(r == i && c == j) { continue; }
                    if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) { continue; }
                    if(d->map[r][c].hardness == 0) { nbr[nn][0] = r; nbr[nn][1] = c; nn++; }
                }
            }
            bool kill = false;
            if(nn <= 1) {
                kill = true; // a blind tip: the literal path to nowhere
            } else {
                // BFS from the first neighbor over open cells in the 5x5 window, with the
                // candidate cell itself treated as rock; cardinal steps only (see above).
                bool seen[5][5] = {{false}};
                int qs[25][2], qh = 0, qt = 0;
                qs[qt][0] = nbr[0][0]; qs[qt][1] = nbr[0][1]; qt++;
                seen[nbr[0][0] - i + 2][nbr[0][1] - j + 2] = true;
                static const int pdr[4] = {-1, 1, 0, 0}, pdc[4] = {0, 0, -1, 1};
                while(qh < qt) {
                    int r = qs[qh][0], c = qs[qh][1]; qh++;
                    for(int k = 0; k < 4; k++) {
                        int rr = r + pdr[k], cc = c + pdc[k];
                        if(rr - i < -2 || rr - i > 2 || cc - j < -2 || cc - j > 2) { continue; }
                        if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) { continue; }
                        if(rr == i && cc == j) { continue; }
                        if(seen[rr - i + 2][cc - j + 2]) { continue; }
                        if(d->map[rr][cc].hardness != 0) { continue; }
                        seen[rr - i + 2][cc - j + 2] = true;
                        qs[qt][0] = rr; qs[qt][1] = cc; qt++;
                    }
                }
                kill = true;
                for(int k = 1; k < nn; k++) {
                    if(!seen[nbr[k][0] - i + 2][nbr[k][1] - j + 2]) { kill = false; break; }
                }
            }
            if(kill) {
                d->map[i][j].type = ' ';
                d->map[i][j].hardness = generateValue(1, BORDER_HARDNESS - 1); // back to rock
                removed = true;
            }
        }
    }
    return removed;
}

// Batch 141 (owner): give every room a corridor out of EACH of its four walls (N/S/W/E) --
// carved from that wall's midpoint to the nearest OTHER room whose center lies that way, so
// each side gets its own distinct exit. The spanning tree (generateDungeonPath) already
// guarantees full connectivity; these are purely ADDITIVE four-way exits, so no room is left
// a single-throat dead end and rooms are reachable from every side (which also stops far-placed
// guardians from sitting behind one choke). Run AFTER the base layout is accepted so it never
// fights the corridor-length retry loop; edge/degenerate rooms simply skip a wall with no
// candidate room beyond it.
static void addFourSideCorridors(Dungeon* d) {
    for(int i = 0; i < d->numRooms; i++) {
        const Room& rm = d->rooms[i];
        int ir = rm.centerPos.row, ic = rm.centerPos.col;
        int midR = (rm.startPos.row + rm.endPos.row) / 2, midC = (rm.startPos.col + rm.endPos.col) / 2;
        for(int dir = 0; dir < 4; dir++) { // 0=N 1=S 2=W 3=E
            int best = -1, bestDist = 1 << 20;
            for(int j = 0; j < d->numRooms; j++) {
                if(j == i) continue;
                int jr = d->rooms[j].centerPos.row, jc = d->rooms[j].centerPos.col;
                bool inDir = (dir == 0 && jr < ir) || (dir == 1 && jr > ir)
                          || (dir == 2 && jc < ic) || (dir == 3 && jc > ic);
                if(!inDir) continue;
                int dist = abs(jr - ir) + abs(jc - ic);
                if(dist < bestDist) { bestDist = dist; best = j; }
            }
            if(best < 0) continue;
            int sr = midR, sc = midC; // the exit cell just outside this wall's midpoint
            if(dir == 0)      sr = rm.startPos.row - 1;
            else if(dir == 1) sr = rm.endPos.row + 1;
            else if(dir == 2) sc = rm.startPos.col - 1;
            else              sc = rm.endPos.col + 1;
            if(sr < 1 || sr > MAX_USE_ROW || sc < 1 || sc > MAX_USE_COL) continue;
            if(d->map[sr][sc].type != ' ') continue; // this side already opens onto the network
            carveFromTo(d, sr, sc, d->rooms[best].centerPos.row, d->rooms[best].centerPos.col);
        }
    }
}

// Batch 182 (owner: "there was a mix-up ... I requested that the ZOMBIE HORDE map generation
// have all rooms connected four-ways -- it's now the case on every layer"): the four-way pass
// above no longer runs in buildRoomsAndPaths. This wrapper packages it (plus the b169 prune,
// which shaves the stubs the pass leaves) for the Final Wave's waveCarve remodel -- the one
// floor that was ever meant to have it. It runs post-placement there; the prune's occupancy
// guard keeps bodies and loot out of the rock.
void fourWayConnectRooms(Dungeon* d) {
    addFourSideCorridors(d);
    while(pruneCorridorOnce(d)) {}
}

// Builds the room set and connecting corridors for a standard dungeon level, retrying the
// whole layout until NO corridor (4-connected '#' run) exceeds CORRIDOR_MAX_GLOBAL on ANY
// floor. Early floors cluster a few small rooms in a tight centered region; deep floors pack
// many rooms across the map and add a few SHORT loops -- so deep floors are complex (lots of
// rooms and alternate paths) without ever sprawling into a long hallway.
static void buildRoomsAndPaths(Dungeon* d, int depth) {
    int target = roomsForDepth(depth);
    bool compact = depth <= COMPACT_DEPTH;
    // Early floors cluster their (small) rooms into a tight centered region; deep floors
    // spread their (many) rooms across the whole map.
    int w = compact ? (COMPACT_REGION_BASE_W + (depth - 1) * COMPACT_REGION_STEP_W) : MAX_USE_COL;
    int h = compact ? (COMPACT_REGION_BASE_H + (depth - 1) * COMPACT_REGION_STEP_H) : MAX_USE_ROW;
    w = clamp(w, COMPACT_REGION_BASE_W, MAX_USE_COL);
    h = clamp(h, COMPACT_REGION_BASE_H, MAX_USE_ROW);
    int colMin = clamp((MAX_USE_COL - w) / 2 + 1, 1, MAX_USE_COL);
    int rowMin = clamp((MAX_USE_ROW - h) / 2 + 1, 1, MAX_USE_ROW);
    int colMax = clamp(colMin + w, 1, MAX_USE_COL);
    int rowMax = clamp(rowMin + h, 1, MAX_USE_ROW);

    for(int attempt = 0; ; attempt++) {
        int insertIdx = 0;
        for(int i = 0; i < target; i++) {
            Room rm;
            if(makeRoom(d, depth, rowMin, rowMax, colMin, colMax, &rm)) d->rooms[insertIdx++] = rm;
        }
        d->numRooms = insertIdx; // only successfully-placed rooms; phantoms are excluded
        generateDungeonPath(d);
        if(depth >= EXTRA_LOOP_DEPTH) {    // a few SHORT loops add complexity to deep floors
            int loops = clamp(depth - EXTRA_LOOP_DEPTH + 1, 1, MAX_EXTRA_LOOPS);
            for(int k = 0; k < loops && d->numRooms > 1; k++) {
                int a = generateValue(0, d->numRooms - 1), b = generateValue(0, d->numRooms - 1);
                if(a != b && getRoomDistance(d->rooms[a], d->rooms[b]) <= EXTRA_LOOP_MAX_SPAN)
                    connectRooms(d, d->rooms[a], d->rooms[b]); // only nearby rooms -> short corridor
            }
        }
        // Accept once no corridor anywhere exceeds the global cap (or we've tried enough).
        if(longestCorridorRun(d) <= CORRIDOR_MAX_GLOBAL || attempt + 1 >= CORRIDOR_RETRIES) break;
        freeRoomGrids(d);                  // a corridor sprawled: wipe and retry the layout
        resetMapAndRooms(d->map, d->rooms);
    }
    // Batch 182 (owner): the batch-141 four-way pass was a mix-up here -- it belongs to the
    // ZOMBIE HORDE's floor alone (fourWayConnectRooms, called from waveCarve). Ordinary
    // floors keep the spanning tree + deep loops, pruned to fixpoint as before.
    while(pruneCorridorOnce(d)) {} // batch 169: shave redundant braid/comb/stub cells to fixpoint
}

// Recomputes both distance maps for the current map, freeing any previous ones.
void refreshDistanceMaps(Dungeon* d) {
    freeDistMap(d->tunnelDists);
    d->tunnelDists = tunnelingDistanceMap(*d);
    freeDistMap(d->nonTunnelDists);
    d->nonTunnelDists = nonTunnelingDistanceMap(*d);
}

// --- forward declarations for the level-management statics below ---
static void generateDungeonLevel(Dungeon* d, int depth);
static void scaleMonsters(Dungeon* d, int count, int depth);
static void spawnBoss(Dungeon* d, int slot);
static int chooseBossProps(const PC* pc, Monster* boss);
static bool findStairByOrdinal(const Dungeon* d, char want, int ordinal, int* outR, int* outC);
static void clearFog(Dungeon* d);
static int floorWorthSum(const Dungeon* d);
static int floorLootSum(const Dungeon* d, int depth);

// Per-level MINIMUM monster count (the user-specified difficulty table). The danger cap
// bounds total threat; these guarantee a floor is never just a couple of big monsters.
// Deep minimums trimmed (16,20,20,20,30 -> 14,16,16,16,22): 20-30 same-y fights per floor
// was the core of the late-game slog AND the kill-bounty income flood. The per-monster
// danger budget was raised in step (DANGER_BUDGET_PER_DEPTH 3->4) so total floor threat
// stays close to the old cap -- fewer bodies, each one meaner.
static int minMonstersForDepth(int depth) {
    // Batch 77: depth 3 sheds two bodies (9 -> 7) -- the b72-76 logs put the MODAL death at
    // depth 3, a low-offense fresh character grinding down against a 9-monster swarm at ~43
    // damage/100 turns (this floor's count also scales its danger BUDGET, so the trim eases
    // the whole floor, not just the head count). d2 had zero logged deaths and is untouched,
    // as are the deep floors. Pairs with the cheaper maxHP ladder (SHOP_HP_COST) to shorten
    // the early exposure window without a blanket monster nerf.
    // b747: the deep minimums come down (16,22 -> 14,18 for depths 8-9). The comment above already
    // states the principle -- "fewer bodies, each one meaner" -- and the deep floors had drifted
    // back off it: depth 9 was overrunning its own danger CAP by 14% in the owner's logs purely to
    // meet a 22-body minimum, and it met it with retired trash (see the retirement gate in
    // populateMonsters). With that trash gone the same budget buys real monsters, so the minimum
    // has to come down or the cap overrun gets worse rather than better.
    // b790 (owner round-75: "depth 9 seems way too easy now" -- the boss-less final floor):
    // d9's minimum climbs 18 -> 20; the real weight of the fix is the FINAL_FLOOR_DANGER_PCT
    // budget uplift in dangerCapForDepth, which those bodies spend on the meanest tier.
    // b817 (owner round-79 #7: "there definitely should be at least one monster per room on most
    // floors"). The table above is HAND-TUNED and every row of it is a decision worth keeping --
    // but it was written against nothing, so it could drift under the room count without anyone
    // noticing, and it had: depth 8 asks for 14 bodies across 18 rooms, which is why d8 measured
    // 0.84 bodies per room and 46% of its rooms empty in the owner's own logs, the worst floor in
    // the game on both counts. The ROOM COUNT is the floor now -- the table is the tuning, one
    // body per room is the rule it may not tune below. Same shape as b745/b799: a bound that
    // means something has to be stated against the thing it bounds. This moves exactly two rows
    // (d3 7 -> 8, d8 14 -> 18); every other row already cleared its own rooms.
    static const int table[MAX_DEPTH + 1] = { 0, 4, 6, 7, 12, 14, 16, 16, 14, 20 };
    if(depth < 1) return 0;
    if(depth > MAX_DEPTH) depth = MAX_DEPTH;
    return max(table[depth], roomsForDepth(depth));
}

// A monster's intrinsic "danger level": damage output and durability and speed, amplified
// by the traits that make it hard to escape (intelligence/telepathy hunt you down,
// tunneling can't be walled off) and discounted slightly for erratic wandering. Computed
// from the monster's rolled base stats (before depth scaling). Used to budget a floor
// (and by Guardians.cpp to pick the Jabberwock's low-mid-tier minions -- hence exported).
int monsterDanger(const Monster& m) {
    // Damage output dominates, but durability matters a lot too (a high-HP monster the
    // player can't out-trade is exactly what overwhelms an early floor), and the traits
    // that make a monster impossible to flee/wall-off multiply the whole threat. This
    // weighting deliberately pushes the high-HP smart hunters (C++ Program, Amazon Lich
    // Queen, Durin's Bane, golems, Titans) to high danger so the depth ceiling keeps them
    // off the shallow floors.
    double score = m.damage.avg() * 2.0 + m.HP / (double) HP_DANGER_DIVISOR + m.speed / 4.0;
    // Bulk past the soft cap is disproportionately punishing -- a wall of HP the player can't
    // out-trade is what flattens an under-geared floor -- so it adds a steeper extra penalty.
    // This is what keeps the 130+ HP sponges (SpongeBob, golems, Titans) off the early floors.
    if(m.HP > HP_DANGER_SOFTCAP) score += (m.HP - HP_DANGER_SOFTCAP) / (double) HP_DANGER_OVER_DIVISOR;
    if(m.traits & INTELLIGENCE) score *= 1.6;  // hunts you down via the distance map
    if(m.traits & TELEPATHY)    score *= 1.35; // always knows where you are
    if(m.traits & TUNNELING)    score *= 1.25; // can't be walled off
    if(m.traits & ERRATIC)      score *= 0.9;  // wastes turns wandering
    if(m.traits & ARCHER)       score *= 1.3;  // strikes from outside melee reach
    if(m.traits & VENOMOUS)     score *= 1.2;  // its hits keep costing HP after the fight
    if(m.traits & SPECTRAL)     score *= 1.3;  // armor only partly counts against its blows
    if(m.traits & CORROSIVE)    score *= 1.2;  // every hit degrades the player's mitigation
    if(m.traits & VOLATILE)     score *= 1.05; // the death burst punishes point-blank kills
    if(m.traits & PACK)         score *= 1.1;  // flanking bonus when packmates close in
    if(m.traits & FRENZY)       score *= 1.1;  // batch 77: a wounded brute's rage adds real bite
    if(m.traits & SKITTISH)     score *= 0.85; // ...but a coward that flees when hurt is LESS threat
    if(m.traits & CRUSHER)      score *= 1.15; // batch 178: its blows tear a braced shield aside
    if(m.traits & OPPORTUNIST)  score *= 1.05; // batch 179: picks its moment; a knife you must track
    // b772 (owner round-67 #13). Both verbs cost the player real HP, so both are priced -- a trait
    // the budget cannot see is a trait that quietly makes deep floors harder than the cap says
    // they are, which is the whole reason this function amplifies rather than just summing stats.
    if(m.traits & FLANKER)      score *= 1.15; // it will not queue: you fight it and its ally at once
    if(m.traits & HERALD)       score *= 1.20; // it wakes the room -- most of its threat is other
                                               // bodies, and those bodies are budgeted separately,
                                               // so this prices the TEMPO it costs, not the horde
    return score < 1 ? 1 : (int) score;
}

// A few named monsters are simply too strong for the opening floors no matter how their
// StatRange roll: the C Program is far too fast (speed ~18) and SMART for a freshly-equipped
// player, and Tsukino Usagi packs far too much HP (55-85). Their base danger sits right at
// the depth-1/2 ceiling, so a low HP/speed roll slips them through -- the playtest logs show
// both repeatedly flattening the player on depth 1 with zero kills. Gate them by an explicit
// minimum depth so they never appear before the player has had a chance to gear up.
int monsterMinDepth(const Monster& m) { // b799: exported for the monster page
    std::string n = cleanName(m.name);
    if(n == "C Program")     return 3;
    if(n == "Tsukino Usagi") return 3;
    // Mid-high-tier additions designed for the late game: barred before depth 5 so they
    // populate levels 5-9 rather than slipping onto an early floor on a low StatRange roll.
    if(n == "a wraith knight")  return 5;
    if(n == "a hunting horror") return 5;
    if(n == "a basilisk")       return 5;
    if(n == "a cave troll")     return 5;
    if(n == "a dire shade")     return 5;
    if(n == "a will-o'-wisp")   return 5;
    // Frail, fast, hard-hitting strikers: glass cannons that punish running/kiting. Kept off the
    // opening floors so they arrive as a mid/deep threat (the danger ceiling also gates them).
    if(n == "a shadow assassin") return 4;
    if(n == "a razorfiend")      return 6;
    // Tactical additions: archers arrive once the player has gear enough to cross open ground
    // (or the sense to hug walls); the viper waits until floor food exists to cure its venom.
    if(n == "a skeletal archer")        return 3;
    if(n == "a dark elf sharpshooter")  return 6;
    if(n == "a pit viper")              return 2;
    // Batch 384 (round-25 mid-band trio): the burrower and the cutthroat open with the mid
    // game proper; the bear waits one more floor so its HP pool meets a grown arsenal.
    // (b387 renamed the ranged "goblin skirmisher" -> "goblin cutthroat" when its bow was
    // pulled; keying the NEW name here also reverts the b179 melee "goblin skirmisher" -- a
    // separate, common floor-1 monster -- to its original early-floor spawn, which the b384
    // shared-name key had accidentally shoved to depth 3.)
    if(n == "a marl burrower")     return 3;
    if(n == "a goblin cutthroat")  return 3;
    if(n == "a barrow bear")       return 4;
    // b427 (owner round-32, logged death: an infested DEPTH-2 floor rolled a three-goblin
    // band that camped the only doorway out, each blow riding the +40% PACK flank -- "there
    // was probably no way to fight them or bypass them without dying"). PACK species only
    // generate on infested floors, so this gate is exactly as narrow as the edge case:
    // shallow infestations draw rats; the goblin bands join at d3 with the other mid toys.
    if(n == "a goblin skirmisher") return 3;
    // Batch 35 pack/spectral additions: chain-bursting broods and archer gangs wait until
    // the player can absorb a bad turn; the anti-armor spectral pair are deep-game answers
    // to defense stacking and arrive with the rest of the undead bench.
    if(n == "a bloatling")      return 3;
    // Slinger gangs killed two logged runs at depth 3: ARCHER+PACK spawn-repeat put 3-4 of
    // them on one floor, and focus-fire from range ignores every melee counterplay a fresh
    // character has. They arrive mid-game (2 -> 5), where dodge/armor/own-ranged answers exist.
    if(n == "a kobold slinger") return 5;
    if(n == "a rust wight")     return 6;
    if(n == "a grave dancer")   return 7;
    // b772 (owner round-67 #13): both round-67 species are DEEP-ONLY, and the chanter's floor is
    // the higher of the two on purpose -- a call that wakes a room is the b427 goblin-band death
    // over again on any floor where the player cannot absorb a bad turn.
    if(n == "a bone chanter")   return 7;
    if(n == "a carrion lancer") return 7;
    // Mid-game bodies (batch 36c): the logs showed floors 5-7 still dominated by depth-1
    // trash -- these arrive exactly there. The lunging venomous spider needs floor food
    // (the antidote) and dodge answers to exist before it's fair.
    if(n == "an ogre bruiser")  return 5;
    if(n == "a widow stalker")  return 5;
    // Batch 180: the purpose-built lurkers. The gorecrow wake arrives once a bad turn is
    // survivable; the strangler's commit hits like a titan and waits for the late floors.
    if(n == "a gorecrow")       return 3;
    if(n == "a pale strangler") return 6;
    return 0;
}

// The most dangerous a single monster may be on a floor of the given depth. The ceiling
// rises steadily with depth so each tier of monster unlocks only once the player is plausibly
// equipped for it (e.g. the Amazon Lich ~depth 4, Durin's Bane ~depth 6, the C++ Program ~depth 7).
static int maxMonsterDangerForDepth(int depth) {
    if(depth < 1) depth = 1;
    int ceil = MONSTER_DANGER_CEIL_BASE + depth * MONSTER_DANGER_CEIL_PER_DEPTH;
    // b799 (found by the monster page's own data): the ramp had no guarantee that it ever
    // REACHES the catalog's strongest species. At MAX_DEPTH it stopped at 162 while Durin's
    // Bane scores ~168 -- so he was barred from every floor in the game and spawned 0 times
    // in 400 measured runs, even though the comment above this function has claimed since
    // batch 36 that he arrives around depth 6. The same shape as b745's shop window and
    // b747's monster retirement: a bound with only one end stated.
    //
    // Stated the other way round now: the DEEPEST floor's ceiling admits the whole catalog,
    // and the ramp interpolates to it. Derived, not tabulated (b721) -- a stronger species
    // added later is covered for free, and nothing shallow moves, because the interpolation
    // only lifts the last floors and only by what the catalog actually needs.
    if(g_catalogTopDanger > ceil && depth > MONSTER_RETIRE_MIN_DEPTH) {
        int span = MAX_DEPTH - MONSTER_RETIRE_MIN_DEPTH;
        int step = depth - MONSTER_RETIRE_MIN_DEPTH;
        if(span > 0) { ceil += (g_catalogTopDanger - ceil) * step / span; }
    }
    return ceil;
}

// Total danger a floor may hold: the per-monster budget rises with depth (deeper floors
// tolerate stronger average monsters), times the minimum count so meeting the minimum
// never wildly overshoots the budget. The boss is NOT counted toward this on MAX_DEPTH.
static int dangerCapForDepth(int depth) {
    int perMonster = DANGER_BUDGET_BASE + depth * DANGER_BUDGET_PER_DEPTH;
    // b747: past the retirement depth the CHEAPEST monster a floor may still field is a real one,
    // so the guaranteed minimum costs more danger than it used to and the cap was being overrun
    // 117-130% purely by meeting that minimum (it already ran 106-115% before this batch, for the
    // same reason). The minimum always wins over the cap by design -- so the cap is what has to
    // tell the truth, or the GEN log reports a bound nothing respects and the next person to tune
    // this reads a fiction. Raising it does not FORCE more danger; the minimum and the per-monster
    // ceiling still decide what actually lands.
    // Deliberately NOT keyed to MONSTER_RETIRE_MIN_DEPTH: at that first depth the retirement ramp
    // has almost no bite yet, so an uplifted budget there bought extra WEAK bodies instead of
    // stronger ones -- measured, depth 6 went from 18.9 to 23.0 bodies at unchanged mean damage,
    // which is the exact opposite of this batch's "fewer bodies, each one meaner" intent. The
    // uplift now arrives one floor later, where retirement is actually removing the cheap filler.
    if(depth >= DEEP_DANGER_CAP_MIN_DEPTH) { perMonster = perMonster * DEEP_DANGER_CAP_PCT / 100; }
    int cap = minMonstersForDepth(depth) * perMonster;
    // b763 (round 66, owner: "the game feels very hard now... a massive early game health crunch").
    // THE CAP IS A PRODUCT OF TWO STEP FUNCTIONS -- a hand-authored body-count table times a linear
    // per-monster budget -- so its own shape was never anyone's decision. Measured floor to floor
    // it steps 1.94x, 1.43x, 2.03x, 1.35x, 1.30x, ... : the two largest jumps in the whole descent
    // are floor 1 -> 2 and floor 3 -> 4, and the player's side of that trade does not step at all.
    // maxHP only moves when they BUY it, and healing (b761) is a ramp. Three of the owner's four
    // logged runs bottomed out at 1-6 HP on exactly floors 3-5.
    //
    // So bound the STEP rather than re-authoring the table: through EARLY_CAP_SMOOTH_MAX_DEPTH no
    // floor may carry more than EARLY_CAP_RAMP_PCT% of the floor above it. At 170 that clips only
    // the two outliers -- d2 132 -> 115 and d4 384 -> 321 -- and leaves d1, d3, d5 and everything
    // from d6 down (b747's work) exactly as they were. The guaranteed minimum still wins over the
    // cap, so floors keep their bodies; what comes off is the extra danger past the minimum.
    if(depth > 1 && depth <= EARLY_CAP_SMOOTH_MAX_DEPTH) {
        int ceiling = dangerCapForDepth(depth - 1) * EARLY_CAP_RAMP_PCT / 100;
        if(cap > ceiling) { cap = ceiling; }
    }
    // b790 (crown_ascent_v2; owner round-75: "depth 9 seems way too easy now"): with the
    // Dungeon Lord deleted (b780), the deepest floor lost its one danger-exempt,
    // scaled-to-the-player climax body and became just a bigger depth 8. The final floor
    // now carries a budget uplift of its own -- the rabble IS the climax, so there is
    // more of the meanest tier of it. The dial is FINAL_FLOOR_DANGER_PCT alone.
    if(depth == MAX_DEPTH) { cap = cap * FINAL_FLOOR_DANGER_PCT / 100; }
    return cap;
}

// Worst-case number of monster entities on any single level, including the boss and
// artifact-guardian slots. The danger-driven count is bounded by MONSTER_HARD_CAP, so the
// event queue (sized once in runGame and reused per level) MUST be at least this big or
// enqueue overflows. Mid-level spawns (the Jabberwock's minions, the doppelganger's
// copies) also gate on this before appending to d->monsters.
int maxMonsterSlots(const Dungeon* d) {
    (void) d;
    return MONSTER_HARD_CAP + 2; // +1 boss, +1 artifact guardian
}

// New-game entry point: loads the catalogs once, creates the PC, and drops them straight
// into dungeon level 1 -- there is no safe hub anymore (batch 36): the run starts in
// danger and the only way out is down. Deeper levels are generated on first visit.
void generateStart(Dungeon* d, int dungeonMons) {
    srand(g_worldSeedSet ? (unsigned) g_worldSeed : (unsigned) time(NULL)); // b555: --seed reproduces a run
    d->baddies = builtinMonsters();   // compiled-in catalogs (GameData.cpp); the template
    d->errorCheck = builtinItems();   // stat StatRange are rolled once per run right here
    d->dungeonMons = dungeonMons;
    if(!d->player) { // first launch: create the PC (placed by the generation below)
        d->player = new PC(1, 1, *d);
    }
    d->player->depth = 1;
    // Old Henrick lives on as a roaming merchant (the modal stair-side greets): his object
    // is born here now that the hub that used to create him is gone. Names keep a trailing
    // terminator byte -- cleanName() strips one everywhere.
    d->shopkeeperObj = Monster(0, 1, 1, 10, "the Shopkeeper ",
        "A cheerful merchant. Step into them to trade. ", COLOR_YELLOW, 9999, 0, SHOPKEEPER_SYMBOL, StatRange());
    d->shopkeeperObj.dead = 0;
    d->shopkeeperObj.friendly = true; // b618 (owner round-49 #8): a friend, never a target -- every
                                      // player-damage sweep (the Glaive Lord's halo included) skips friendlies
    d->shopkeeper = NULL;
    int cap = maxMonsterSlots(d);
    d->levels[1].rooms = (Room*) mallocPlus(100 * sizeof(Room));
    d->levels[1].monsters = new Monster[cap];
    d->rooms = d->levels[1].rooms;
    d->monsters = d->levels[1].monsters;
    d->arrivalStairOrdinal = 0;
    generateDungeonLevel(d, 1);
    clearFog(d);
    d->levels[1].generated = true;
    // First generation fixes floor 1's lifetime ledgers, exactly as changeDepth would.
    d->floorWorthLeft[1] = floorWorthSum(d);
    d->floorLootLeft[1] = floorLootSum(d, 1);
    debugLogEvent("GEN depth 1 ledgers fixed: worth %d, loot %d",
                  d->floorWorthLeft[1], d->floorLootLeft[1]);
    d->player->currentRoom = roomIndexAt(d, d->player->row, d->player->col);
    // b213: the run's first-light cell doubles as floor 1's "arrival" -- the anchor the
    // Pixilated Crossbow's enchanting table reads if the crossbow is first held here.
    d->player->arriveRow = d->player->row;
    d->player->arriveCol = d->player->col;
    refreshDistanceMaps(d);
}

// Drops a staircase of the given type onto a random floor cell of room `roomIdx`,
// avoiding entities and existing stairs. Reports the chosen cell via outR/outC.
static bool placeStairInRoom(Dungeon* d, int roomIdx, char type, int* outR, int* outC) {
    Room rm = d->rooms[roomIdx];
    int r, c, tries = 0;
    do {
        r = generateValue(rm.startPos.row, rm.endPos.row);
        c = generateValue(rm.startPos.col, rm.endPos.col);
        tries++;
    } while((d->map[r][c].entity || d->map[r][c].type == '<' || d->map[r][c].type == '>'
             || d->map[r][c].hardness != 0) && tries < 1000);
    if(tries < 1000) {
        d->map[r][c].type = type;
        if(outR) *outR = r;
        if(outC) *outC = c;
        return true;
    }
    return false;
}

// Counts the down-stairs ('>') on a generated level. Used so a level can be given exactly
// as many up-stairs as the level above has down-stairs (1:1 stair correspondence).
static int countDownStairs(const LevelState& L) {
    if(!L.generated) return 0;
    int n = 0;
    for(int i = 1; i <= MAX_USE_ROW; i++)
        for(int j = 1; j <= MAX_USE_COL; j++)
            if(L.map[i][j].type == '>') n++;
    return n;
}

// A fresh dungeon level: rooms, staircases, depth-scaled monsters, items, gold, and at
// MAX_DEPTH the boss. The arrival room always gets a guaranteed up-stair (the player's
// spawn). Down-stairs are random per-room (>=1 guaranteed on non-deepest levels); the
// number of UP-stairs is pinned to the down-stair count of the level directly above, so
// every down-stair leads to a distinct up-stair. Distance maps are recomputed afterward.
static void generateDungeonLevel(Dungeon* d, int depth) {
    resetMapAndRooms(d->map, d->rooms);
    d->shopkeeper = NULL; // Henrick only ever appears via the modal arrival greet
    buildRoomsAndPaths(d, depth);

    // The arrival room (room 0) is the player's spawn: guaranteed up-stair (except on
    // floor 1 -- nothing lies above it anymore, so the run just begins on open floor),
    // never a down-stair. currentRoom is set here (before placing things) so monsters and
    // high-power items stay off the spawn.
    int startRoom = 0;
    d->player->currentRoom = startRoom;
    int upR = -1, upC = -1;
    if(depth > 1) {
        placeStairInRoom(d, startRoom, '<', &upR, &upC);
        if(upR < 0) { upR = d->rooms[startRoom].centerPos.row; upC = d->rooms[startRoom].centerPos.col; d->map[upR][upC].type = '<'; }
    } else {
        upR = d->rooms[startRoom].centerPos.row; upC = d->rooms[startRoom].centerPos.col;
    }
    d->map[d->player->row][d->player->col].entity = NULL;
    d->player->row = upR; d->player->col = upC;
    d->map[upR][upC].entity = d->player;

    // 1:1 stairs: this level gets exactly as many up-stairs as the level directly above
    // has down-stairs, so every '>' leads to a distinct '<'. The arrival up-stair counts
    // as the first; place the remainder in other (non-spawn) rooms. Floor 1 has NO way
    // back up (the hub is gone) and therefore no up-stairs at all.
    int upStairsNeeded = (depth > 1) ? countDownStairs(d->levels[depth - 1]) : 0;
    if(depth > 1 && upStairsNeeded < 1) upStairsNeeded = 1;
    int upPlaced = 1; // the arrival up-stair above (floor 1: no-op, needed is 0)
    for(int guard = 0; upPlaced < upStairsNeeded && guard < 1000 && d->numRooms > 1; guard++) {
        int i = generateValue(0, d->numRooms - 1);
        if(i == startRoom) continue;
        if(placeStairInRoom(d, i, '<', NULL, NULL)) upPlaced++;
    }

    // Down-stairs stay random: each non-spawn room rolls STAIR_DOWN_PCT. Guarantee at
    // least one on non-deepest levels so the floor is never a dead end (the deepest level
    // has no down-stairs at all).
    bool canDescend = depth < MAX_DEPTH;
    int downCount = 0;
    for(int i = 0; i < d->numRooms; i++) {
        if(canDescend && i != startRoom && generateValue(0, 99) < STAIR_DOWN_PCT) {
            if(placeStairInRoom(d, i, '>', NULL, NULL)) downCount++;
        }
    }
    if(canDescend && downCount == 0 && d->numRooms > 1) {
        int idx;
        do { idx = generateValue(0, d->numRooms - 1); } while(idx == startRoom);
        placeStairInRoom(d, idx, '>', NULL, NULL);
    }
    // crown_ascent_v2: a regenerated, ALREADY-CLEARED depth 9 must keep the way down to
    // the threshold standing -- the clear that first opened it can never fire twice (the
    // levelCleared latch), so a player who wandered back up would otherwise find a floor
    // with no boss, no stairs, and no way into the ascent at all.
    if(depth == MAX_DEPTH && d->levelCleared[MAX_DEPTH] && d->ascentPhase == ASCENT_NONE) {
        bool laid = false;
        for(int tries = 0; tries < 60 && !laid; tries++)
            laid = placeStairInRoom(d, generateValue(0, d->numRooms - 1), '>', NULL, NULL);
        debugLogEvent("ASCENT regen of cleared depth 9: threshold '>' %s", laid ? "re-laid" : "FAILED");
    }

    // SAFE ARRIVAL ROOM: the player will not necessarily land on room 0's up-stair. When
    // descending, changeDepth lands them on the up-stair whose row-major ordinal matches the
    // down-stair they stepped through (d->arrivalStairOrdinal, set before changeDepth ran).
    // On a floor with several up-stairs that target stair can sit in a DIFFERENT room than
    // room 0, so protecting only room 0 left monsters in the room the player actually arrives
    // in. Resolve the real arrival up-stair now and make IT the current room, so monster
    // placement (which avoids d->player->currentRoom) keeps that room clear -- "the down-stair
    // you take first lands you in an empty room; the other up-stair rooms can hold monsters."
    {
        int ar = -1, ac = -1;
        if(findStairByOrdinal(d, '<', d->arrivalStairOrdinal, &ar, &ac)) {
            int arrRoom = roomIndexAt(d, ar, ac);
            if(arrRoom >= 0) {
                d->map[d->player->row][d->player->col].entity = NULL;
                d->player->row = ar; d->player->col = ac;
                d->map[ar][ac].entity = d->player;
                d->player->currentRoom = arrRoom;
            }
        }
        debugLogEvent("GEN depth %d: arrival up-stair ordinal %d -> cell(%d,%d) room %d (kept monster-free)",
            depth, d->arrivalStairOrdinal, ar, ac, d->player->currentRoom);
    }

    d->deadMons = 0;
    // Roll the floor's theme (a fresh roll every generation -- a re-rolled floor re-themes):
    // eligible themes gate on depth, then one is picked uniformly. The announcement surfaces
    // on the player's arrival (Dungeon::themeMsg, consumed by the turn loop).
    g_theme = THEME_NONE;
    if(generateValue(0, 99) < THEME_FLOOR_PCT) {
        int pool[4], n = 0;
        // No INFESTED on the boss floor: a swarm theme there buried the Dungeon Lord under a
        // pack (logged: depth-9 INFESTED spawned 33 kobold slingers alongside the boss).
        if(depth >= THEME_INFESTED_MIN_DEPTH && depth != MAX_DEPTH) pool[n++] = THEME_INFESTED;
        if(depth >= THEME_GOLDVEIN_MIN_DEPTH) pool[n++] = THEME_GOLDVEIN;
        if(depth >= THEME_ARMORY_MIN_DEPTH)   pool[n++] = THEME_ARMORY;
        if(depth >= THEME_HAUNTED_MIN_DEPTH)  pool[n++] = THEME_HAUNTED;
        if(n > 0) g_theme = pool[generateValue(0, n - 1)];
    }
    d->themeMsg = g_theme;
    if(g_theme != THEME_NONE)
        debugLogEvent("GEN depth %d theme: %s", depth,
            g_theme == THEME_INFESTED ? "INFESTED" : g_theme == THEME_GOLDVEIN ? "GOLDVEIN"
            : g_theme == THEME_ARMORY ? "ARMORY" : "HAUNTED");
    // The floor's artifact is decided FIRST: its guardian shaves GUARD_DANGER_CUT_PCT off the
    // monster danger budget, and a Heart-of-the-Ocean floor instead swells it (every monster carries a shard).
    int artIdx = planFloorArtifact(d, depth);
    bool heartFloor = artIdx >= 0 && artifactIsHeart(cleanName(d->errorCheck.at(artIdx).name));
    int guardKind = (artIdx >= 0 && !heartFloor)
                  ? guardianKindForArtifact(cleanName(d->errorCheck.at(artIdx).name)) : AK_NONE;
    int dangerPct = heartFloor          ? 100 + HEART_DANGER_BOOST_PCT
                  : guardKind != AK_NONE ? 100 - GUARD_DANGER_CUT_PCT : 100;
    int count = populateMonsters(d, depth, dangerPct); // danger-budgeted; sets d->numMons
    scaleMonsters(d, count, depth);
    // crown_ascent_v2: there is NO Dungeon Lord on this branch -- depth 9 is an ordinary
    // (if murderous) floor, and clearing it opens the way DOWN into the threshold
    // (TurnHandler's clear latch -> ascentSpawnDepth9Stair). spawnBoss stays compiled for
    // the day a variant wants it back, marked used so -Werror doesn't bite.
    (void) spawnBoss;
    placeItems(d, depth, artIdx >= 0); // no artifact ever lies on the ground -- see the guardian below
    if(heartFloor) {
        Item& heart = d->errorCheck.at(artIdx);
        d->heartDepth = depth;
        d->heartMonsTotal = HEART_SHARD_TOTAL; // b480: 1 on the strongest body + the rest hidden
        d->heartWeightBase = heart.weight.get_base();
        d->heartItemIdx = artIdx;
        d->heartAnnounce = true;
        placeHeartShards(d); // b480: mark the strongest body + scatter the hidden shards
        debugLogEvent("GEN depth %d: HEART floor -- %d shards total (+%d%% danger), heart weight %d",
            depth, d->heartMonsTotal, HEART_DANGER_BOOST_PCT, d->heartWeightBase);
    } else if(guardKind != AK_NONE) {
        spawnFloorGuardian(d, depth, guardKind, artIdx); // appends past the rabble (and boss); it CARRIES the prize
    }
    // b437 (owner round-33): the Final Wave (Spikeweed Shoes) floor guarantees rations.
    placeUtilityItems(d, depth, guardKind == AK_WAVE); // b370: quotas only -- the prize band no longer reaches into utility
    // (b385's HUNTED head stood here -- a d3-5 wanted bill that crowned the floor's biggest-worth
    // rabble body and handed it an extra in-window gear find to carry. REMOVED WHOLE at b778 on the
    // owner's ask. Note for anyone comparing generation against an older tip: this block also
    // consumed a drawGearIdx roll and bumped that template's genCount, so d3-5 loot volume and the
    // repeat-decay state both shift -- the difference is the event, not a regression in the draw.)
    placeGold(d, GOLD_PILE_COUNT * (g_theme == THEME_GOLDVEIN ? THEME_GOLDVEIN_PILES_MULT : 1));
    g_theme = THEME_NONE; // the bias must never leak into another floor's generation
    // Restless-spirit clock: the POST-CLEAR grace before this floor's dead rise as shades is
    // SHADE_TRAVEL_MULT x the fastest room-center tour (clamped to [MIN,MAX]). It's counted from
    // the CLEAR event (TurnHandler), not entry -- see shadeThresholdForFloor. A fresh generation
    // (including a re-roll) resets the clock and the clear-anchor.
    d->restlessThreshold[depth] = shadeThresholdForFloor(d);
    d->floorActions[depth] = 0;
    d->clearedAtAction[depth] = -1; // not yet cleared: no shades until the last real monster falls
    debugLogEvent("GEN depth %d restless threshold: %d post-clear actions (room-tour x%d over %d rooms)",
                  depth, d->restlessThreshold[depth], SHADE_TRAVEL_MULT, d->numRooms);
}

// Deeper monsters hit harder and soak more: +DEPTH_HP_BONUS_PCT% HP and
// +DEPTH_DMG_BONUS base damage per level of depth beyond the first. The damage bonus is
// CAPPED at the monster's own natural mean damage: uncapped, the flat ramp turned depth-9
// trash (giant rat, base 1) into base-25 hitters that all mitigated down to the same ~5
// chip damage as each other, flattening the tier gap the playtests complained about. Real
// bruisers, whose natural mean already exceeds the ramp, keep the full bonus. The applied
// bonus is recorded on the monster so killEntity can back it out of the bounty exactly.
static void scaleMonsters(Dungeon* d, int count, int depth) {
    for(int i = 0; i < count; i++) {
        Monster& m = d->monsters[i];
        // Bounty basis first, from the as-rolled NATURAL stats -- the depth ramp below
        // inflates both inputs and must not inflate the payout (see killEntity).
        m.worth = monsterEffort(m);
        if(depth <= 1) { m.spawnHP = m.HP; continue; }
        m.HP += m.HP * (depth - 1) * DEPTH_HP_BONUS_PCT / 100;
        StatRange dm = m.damage;
        int naturalMean = dm.avg(); // base + mean StatRange roll, pre-bonus
        // b747 -- THE DAMAGE RAMP SATURATED AND THE HP RAMP DID NOT. The bonus was capped at the
        // monster's OWN natural mean, which it reaches at depth 1 + mean/DEPTH_DMG_BONUS: measured
        // across the catalog, 78% of species stop gaining damage entirely BY DEPTH 6 and every one
        // of them by depth 9. HP meanwhile compounds uncapped to 3x. The result, measured over 50
        // generated runs, is a floor curve that stops threatening while it keeps taking longer:
        //   mean monster damage  d7 20.7 -> d8 21.0 -> d9 21.9   (+6% over the last three floors)
        //   mean monster HP      d7 106  -> d8 123  -> d9 144    (+35% over the same three)
        // and in the owner's own logs, 60% of all deaths fall on depths 5-6 against 9% on 7-8.
        // The player's curve does the opposite: artifacts open at ARTIFACT_MIN_DEPTH and the prize
        // band at PRIZE_INTRO_DEPTH, so their step-jumps land on exactly the floor where monster
        // damage flattens. Two curves diverging at the same depth.
        //
        // The cap is BACK-LOADED rather than removed: through DEEP_DMG_UNCAP_DEPTH nothing changes
        // at all (depths 1-5 are where the deaths already are and must not get harder), and past it
        // the cap itself grows, so the late floors keep climbing. HP is deliberately left alone --
        // the late game's problem is that it is safe, not that it is short, and more HP would only
        // lengthen the grind this batch exists to shorten.
        int dmgCap = naturalMean + max(0, depth - DEEP_DMG_UNCAP_DEPTH)
                                   * naturalMean * DEEP_DMG_UNCAP_PCT / 100;
        int bonus = min((depth - 1) * DEPTH_DMG_BONUS, dmgCap);
        dm.set_base(dm.get_base() + bonus);
        m.damage = dm;
        m.depthDmgApplied = bonus;
        m.speed += (depth - 1) / DEPTH_SPEED_PER; // deeper monsters keep pace with a geared player
        // b747: ...and the deep floors contest the player's EVASION, which nothing has ever done.
        // Entities.hpp described Monster::accuracy as "depth-scaled"; it was not -- b400 removed
        // the guardians' version by owner request and ordinary monsters never had one, so a build
        // that reached the EVASION_CAP_PCT neighbourhood (84% in one logged run) was untouchable by
        // rabble on every floor forever. A few points past DEEP_ACC_MIN_DEPTH, capped, so it reads
        // as deep monsters being harder to slip rather than as a stat tax. NOT applied to guardians
        // (they are spawned after this and b400's ruling stands for them).
        if(depth > DEEP_ACC_MIN_DEPTH) {
            m.accuracy += min((depth - DEEP_ACC_MIN_DEPTH) * DEEP_ACC_PER_DEPTH, DEEP_ACC_MAX);
        }
        m.spawnHP = m.HP; // what a shade of this monster would rise with (see raiseShade)
    }
}

// Tunes the depth-9 boss's raw stats to the player's build at first arrival so an over-geared
// player still faces a real fight. Speed scales toward BOSS_MAX_SPEED with the player's speed;
// HP gains up to BOSS_HP_ATK_CAP*BOSS_HP_ATK_MULT from the player's melee attack; and damage is
// solved AGAINST THE PLAYER'S MITIGATION -- the base is chosen so an average connecting hit
// costs ~BOSS_TARGET_HIT_PCT% of the player's max HP after roll*K/(K+DEF) (the old raw-defense
// formula left endgame tanks taking 6-12 per hit; every logged win was a 2-6 swing rout). The
// boss also gets a flat innate evasion (BOSS_BASE_EVASION) that ignores the player's accuracy.
// Called BEFORE chooseBossProps, whose ACCURACY_HP / COPY_BOOSTS bonuses stack on these bases.
static void scaleBossToPlayer(const PC* pc, Monster* boss) {
    int melee = pc->damage.avg() + pc->permaDamage; // player's melee attack power
    int def = pc->permaDefense;                             // player's total defense
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc->equipment[i].type == NONE) continue;
        if(i != RANGED_SLOT) melee += pc->equipment[i].damage.avg(); // melee ignores the bow
        def += pc->equipment[i].defense.avg();
    }
    if(def < 0) def = 0;

    boss->speed = clamp(pc->speed, BOSS_SPEED, BOSS_MAX_SPEED);
    boss->HP = BOSS_HP + clamp(melee, 0, BOSS_HP_ATK_CAP) * BOSS_HP_ATK_MULT;
    // Solve the raw roll whose mitigated value equals the target hit; that roll IS the mean
    // the boss's damage range must carry (b622: the range is base..base+BOSS_DMG_SPREAD, mean
    // base + half the spread -- it was base+2d6 before, same mean either way). The floor keeps
    // a naked speedrunner from trivializing it; the ceiling keeps a mid-fight armor swap survivable.
    int targetLanded = pc->maxHP * BOSS_TARGET_HIT_PCT / 100;
    int rollNeeded = targetLanded * (DEF_MITIGATION_K + def) / DEF_MITIGATION_K;
    int meanWanted = clamp(rollNeeded, BOSS_DMG_BASE + BOSS_DMG_SPREAD / 2,
                           BOSS_DMG_BASE_MAX + BOSS_DMG_SPREAD / 2);
    StatRange dm(meanWanted - BOSS_DMG_SPREAD / 2, BOSS_DMG_SPREAD);
    boss->damage = dm;
    boss->evasion = BOSS_BASE_EVASION;

    debugLogEvent("BOSS scaled to player: spd%d HP%d dmgMean%d eva%d (player melee%d def%d spd%d maxHP%d)",
        boss->speed, boss->HP, dm.avg(), boss->evasion, melee, def, pc->speed, pc->maxHP);
}

// Picks the depth-9 boss's special-property set from the player's build at first arrival, and
// applies the two stat-altering ones (bonus HP, copied damage boosts) to `boss`. The boss gets
// ONE property among those whose criterion the player meets (random if several qualify), plus
// one EXTRA random property for every artifact the player owns (equipped or carried). Returns
// the BOSS_* bitmask. Criteria thresholds live in GameConstants.
static int chooseBossProps(const PC* pc, Monster* boss) {
    int eva = playerEvasionPct(*pc);
    int acc = playerAccuracy(*pc);
    int melee = pc->damage.avg() + pc->permaDamage;
    int rangedBase = 0, def = pc->permaDefense;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc->equipment[i].type == NONE) continue;
        int dmg = pc->equipment[i].damage.avg();
        if(i != RANGED_SLOT) melee += dmg;                          // melee ignores the bow
        if(i == RANGED_SLOT || itemBoostsRanged(pc->equipment[i]))
            rangedBase += dmg; // a shot = the bow + rings/amulets only (matches combat calc)
        def += pc->equipment[i].defense.avg();
    }
    int ranged = 0;
    if(pc->equipment[RANGED_SLOT].type != NONE) {
        int mult = 100;
        if(pc->equipment[RANGED_SLOT].isArtifact) {
            for(int t = 0; t < AMMO_TYPE_COUNT; t++)
                if(pc->ammoByType[t] > 0 && ammoMultiplier(t) > mult) mult = ammoMultiplier(t);
        } else mult = ammoMultiplier(pc->activeAmmo);
        ranged = (rangedBase + pc->permaDamage) * mult / 100;
    }
    int combined = melee + ranged;

    int eligible[BOSS_PROP_COUNT], ne = 0;
    if(eva           >= BOSS_EVASION_THRESH)  eligible[ne++] = BOSS_BYPASS_EVASION;
    if(ranged        >= BOSS_RANGED_THRESH)   eligible[ne++] = BOSS_ENRAGE;
    if(acc           >= BOSS_ACCURACY_THRESH) eligible[ne++] = BOSS_ACCURACY_HP;
    if(combined      >= BOSS_COMBINED_THRESH) eligible[ne++] = BOSS_COPY_BOOSTS;
    if(pc->speed     >= BOSS_SPEED_THRESH)    eligible[ne++] = BOSS_COUNTERSTRIKE;
    if(pc->visionDist >= BOSS_VISION_THRESH)  eligible[ne++] = BOSS_INVIS;
    if(def           >= BOSS_DEFENSE_THRESH)  eligible[ne++] = BOSS_STUN;

    static const int all[BOSS_PROP_COUNT] = { BOSS_BYPASS_EVASION, BOSS_ENRAGE,
        BOSS_ACCURACY_HP, BOSS_COPY_BOOSTS, BOSS_COUNTERSTRIKE, BOSS_INVIS, BOSS_STUN };
    int props = 0;
    // One BASE property, always: pick among those the player's build qualifies for, or -- if the
    // build crossed no threshold at all (a slow, low-everything speedrun) -- a random one anyway.
    // This makes the boss ALWAYS at least mildly buffed, so the per-artifact bonuses below are
    // strictly ADDITIVE (playtest: a def-heavy build met no threshold, so its boss got ONLY the
    // single artifact property and read as under-buffed -- the player expected base + artifact).
    if(ne > 0) props |= eligible[generateValue(0, ne - 1)];
    else       props |= all[generateValue(0, BOSS_PROP_COUNT - 1)];

    int artifacts = 0; // +1 extra property per artifact owned (equipped or carried)
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(pc->equipment[i].type != NONE && pc->equipment[i].isArtifact) artifacts++;
    for(int i = 0; i < pc->itemCt; i++)
        if(pc->inventory[i].isArtifact) artifacts++;
    for(int a = 0; a < artifacts; a++) {
        int avail[BOSS_PROP_COUNT], na = 0;
        for(int j = 0; j < BOSS_PROP_COUNT; j++) if(!(props & all[j])) avail[na++] = all[j];
        if(na == 0) break; // already has every property
        props |= avail[generateValue(0, na - 1)];
    }

    // Apply the stat-altering properties immediately.
    if(props & BOSS_ACCURACY_HP) boss->HP += acc * BOSS_ACC_HP_MULT;
    if(props & BOSS_ENRAGE) boss->HP += BOSS_ENRAGE_HP; // one-time shadow-HP buffer to weather the volley
    if(props & BOSS_COPY_BOOSTS) {
        int copy = pc->permaDamage;
        for(int i = 0; i < EQUIP_SLOTS; i++)
            if(pc->equipment[i].type != NONE && i != WEAPON_SLOT && i != OFFHAND_SLOT && i != RANGED_SLOT)
                copy += pc->equipment[i].damage.avg();
        StatRange dm = boss->damage; dm.set_base(dm.get_base() + copy); boss->damage = dm;
    }
    debugLogEvent("BOSS build eva%d acc%d melee%d ranged%d combo%d spd%d vis%d def%d arts%d -> props 0x%02x",
        eva, acc, melee, ranged, combined, pc->speed, pc->visionDist, def, artifacts, props);
    return props;
}

// Places the boss in the room farthest from the player's spawn room so the player
// must explore the whole floor before the confrontation.
static void spawnBoss(Dungeon* d, int slot) {
    // Pick the room with the greatest Manhattan distance from the player's room.
    int idx = 0, farthestDist = -1;
    for(int i = 0; i < d->numRooms; i++) {
        if(i == d->player->currentRoom) continue;
        int dist = getRoomDistance(d->rooms[i], d->rooms[d->player->currentRoom]);
        if(dist > farthestDist) { farthestDist = dist; idx = i; }
    }
    // Fallback: if every room is the player's room (degenerate level), pick room 0.
    if(farthestDist < 0) idx = 0;
    Room rm = d->rooms[idx];
    int r, c, tries = 0;
    do {
        r = generateValue(rm.startPos.row, rm.endPos.row);
        c = generateValue(rm.startPos.col, rm.endPos.col);
        tries++;
    } while((d->map[r][c].entity || d->map[r][c].type == '<' || d->map[r][c].type == '>') && tries < 1000);
    d->monsters[slot] = Monster(INTELLIGENCE | TELEPATHY, r, c, BOSS_SPEED, "the Dungeon Lord ",
        "A towering boss wreathed in dread. Slay it to win. ", COLOR_RED, BOSS_HP, 0, BOSS_SYMBOL,
        StatRange(BOSS_DMG_BASE, BOSS_DMG_SPREAD)); // trailing space: cleanName() strips one terminator byte
    Monster& boss = d->monsters[slot];
    boss.isBoss = 1;
    boss.dead = 0;
    boss.worth = GOLD_KILL_EFFORT_CAP; // the boss kill ends the game; peg the bounty ceiling
    scaleBossToPlayer(d->player, &boss);          // tune raw stats to the player's build first...
    boss.bossProps = chooseBossProps(d->player, &boss); // ...then layer prop-based bonuses on top
    d->map[r][c].entity = &boss;
    d->numMons = slot + 1;
    debugLogEvent("BOSS spawned at (%d,%d) HP %d props 0x%02x", r, c, boss.HP, boss.bossProps);
}

// --- level persistence ---

// Resets the player's fog/memory to fully unseen (for a freshly generated level).
static void clearFog(Dungeon* d) {
    for(int i = 0; i < ROWS; i++)
        for(int j = 0; j < COLS; j++)
            d->player->visible[i][j] = init_cell(-1, -1, ' ', UNSEEN_HARDNESS, NULL);
}

// Copies the active working state into levels[depth] for later restoration.
void saveLevel(Dungeon* d, int depth) {
    if(depth < 0 || depth > MAX_DEPTH) return;
    LevelState& L = d->levels[depth];
    d->map[d->player->row][d->player->col].entity = NULL; // saved maps never hold the player
    memcpy(L.map, d->map, sizeof(d->map));
    for(int i = 0; i < ROWS; i++) // remember what the player had explored on this level
        memcpy(L.visible[i], d->player->visible[i], COLS * sizeof(Cell));
    L.rooms = d->rooms; L.numRooms = d->numRooms;          // already aliased; kept explicit
    L.monsters = d->monsters; L.numMons = d->numMons; L.deadMons = d->deadMons;
    L.generated = true;
}

// Restores levels[depth] into the active state. Entity pointers in the saved map
// still point into L.monsters (stable) and item pointers into errorCheck
// (stable), so both survive the round-trip. The caller places the player.
static void loadLevel(Dungeon* d, int depth) {
    LevelState& L = d->levels[depth];
    memcpy(d->map, L.map, sizeof(d->map));
    for(int i = 0; i < ROWS; i++) // restore the fog/memory the player left this level with
        memcpy(d->player->visible[i], L.visible[i], COLS * sizeof(Cell));
    d->rooms = L.rooms; d->numRooms = L.numRooms;
    d->monsters = L.monsters; d->numMons = L.numMons; d->deadMons = L.deadMons;
}

// Clears any stale player entity from the map and re-places the player at (r,c).
static void placePlayerAt(Dungeon* d, int r, int c) {
    for(int i = 0; i < ROWS; i++)
        for(int j = 0; j < COLS; j++)
            if(d->map[i][j].entity == d->player) d->map[i][j].entity = NULL;
    d->player->row = r; d->player->col = c;
    d->map[r][c].entity = d->player;
}

// Finds the `ordinal`-th stair of type `want` in a row-major scan; reports it via
// outR/outC. Returns false if there are no such stairs at all. Out-of-range ordinals
// clamp to the last stair, so travel never fails to land somewhere valid.
static bool findStairByOrdinal(const Dungeon* d, char want, int ordinal, int* outR, int* outC) {
    int seen = 0, lastR = -1, lastC = -1;
    for(int i = 1; i <= MAX_USE_ROW; i++)
        for(int j = 1; j <= MAX_USE_COL; j++)
            if(d->map[i][j].type == want) {
                if(seen == ordinal) { *outR = i; *outC = j; return true; }
                lastR = i; lastC = j; seen++;
            }
    if(lastR >= 0) { *outR = lastR; *outC = lastC; return true; } // ordinal past the end: last stair
    return false;
}

// Places the player on the stair matching their arrival: descend -> land on an up-stair
// ('<'), ascend -> land on a down-stair ('>'). The specific stair is chosen by the ordinal
// of the stair the player just stepped onto (d->arrivalStairOrdinal), so each down-stair
// leads to its own distinct up-stair (1:1 correspondence) rather than always the first one.
static void placeAtArrivalStair(Dungeon* d, bool descending) {
    char want = descending ? '<' : '>';
    int tr = -1, tc = -1;
    if(findStairByOrdinal(d, want, d->arrivalStairOrdinal, &tr, &tc)) { placePlayerAt(d, tr, tc); return; }
    // A re-rolled neighbor floor can change its stair count, so the remembered ordinal may
    // not exist here anymore: fall back to this floor's first stair of the right kind.
    if(findStairByOrdinal(d, want, 0, &tr, &tc)) placePlayerAt(d, tr, tc);
}

// Moves the player between levels: persists the level being left, then restores
// the destination (or generates it on first visit) and lands the player on the
// matching stair. Levels 1..MAX_DEPTH persist across visits.
// Sets Old Henrick up on the ACTIVE map near (r,c): scrubs any stale shopkeeper cell first
// (he may have moved since this map was snapshotted), then takes the closest open non-stair
// cell. ROOM cells are strongly preferred -- a keeper parked in a 1-wide corridor bricked
// the passage (playtest report) -- and if only corridor ground exists, an alcove is carved
// into the corridor's flank so the player can always squeeze past him.
void placeShopkeeperNear(Dungeon* d, int r, int c) {
    d->shopkeeperObj.friendly = true; // b618 (owner round-49 #8): keep him a friendly on every
                                      // appearance (survives the -l load-only path too) so nothing damages him
    for(int i = 0; i < ROWS; i++)
        for(int j = 0; j < COLS; j++)
            if(d->map[i][j].entity == (Entity*) &d->shopkeeperObj) d->map[i][j].entity = NULL;
    int corrR = -1, corrC = -1; // best corridor fallback found while hunting a room cell
    for(int rad = 1; rad <= 6; rad++) {
        for(int rr = r - rad; rr <= r + rad; rr++) {
            for(int cc = c - rad; cc <= c + rad; cc++) {
                if(max(abs(rr - r), abs(cc - c)) != rad) continue; // the ring only
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if(d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity) continue;
                if(d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>') continue;
                if(roomIndexAt(d, rr, cc) < 0) { // corridor: remember, keep hunting
                    if(corrR < 0) { corrR = rr; corrC = cc; }
                    continue;
                }
                d->shopkeeperObj.row = rr; d->shopkeeperObj.col = cc;
                d->map[rr][cc].entity = &d->shopkeeperObj;
                d->shopkeeper = &d->shopkeeperObj;
                return;
            }
        }
    }
    if(corrR < 0) return; // nowhere at all to stand
    // Corridor-only ground: carve a one-cell alcove into the corridor's flank and tuck him
    // in it, so his cart never plugs the passage. If no wall will yield, he stands in the
    // corridor as a last resort (better a squeeze than no shop).
    static const int dr[4] = {-1, 1, 0, 0}, dc[4] = {0, 0, -1, 1};
    for(int k = 0; k < 4; k++) {
        int ar = corrR + dr[k], ac = corrC + dc[k];
        if(ar < 1 || ar > MAX_USE_ROW || ac < 1 || ac > MAX_USE_COL) continue;
        if(d->map[ar][ac].hardness <= 0 || d->map[ar][ac].hardness >= BORDER_HARDNESS) continue;
        d->map[ar][ac].hardness = 0;
        d->map[ar][ac].type = '#';
        corrR = ar; corrC = ac;
        break;
    }
    d->shopkeeperObj.row = corrR; d->shopkeeperObj.col = corrC;
    d->map[corrR][corrC].entity = &d->shopkeeperObj;
    d->shopkeeper = &d->shopkeeperObj;
}

// Rolls up Old Henrick's dungeon-floor stall: scrubs his cell(s) from the active map and
// clears the greet state. Exported: the turn loop calls it the moment the player walks
// out of the arrival room (and the save loader calls it -- he never waits around).
void shopkeeperPackUp(Dungeon* d) {
    for(int i = 0; i < ROWS; i++)
        for(int j = 0; j < COLS; j++)
            if(d->map[i][j].entity == (Entity*) &d->shopkeeperObj) d->map[i][j].entity = NULL;
    d->shopkeeper = NULL;
}

// Expected gold in one '$' pile at this depth (mirrors the pickup roll's bounds).
static int goldPileExpected(int depth) {
    int dep = depth < 1 ? 1 : depth;
    return (2 + (dep - 1) + 8 + (dep - 1) * 3) / 2;
}

// The disguised mimic's bait cell must never be counted or trimmed as loot.
static bool isMimicBaitCell(const Dungeon* d, int r, int c) {
    for(int i = 0; i < d->numMons; i++)
        if(d->monsters[i].disguised && !d->monsters[i].dead
           && d->monsters[i].row == r && d->monsters[i].col == c) return true;
    return false;
}

// Total worth of the floor's live rabble (guardians/boss excluded -- the artifact rules
// and the boss's own scaling govern those).
static int floorWorthSum(const Dungeon* d) {
    int sum = 0;
    for(int i = 0; i < d->numMons; i++) {
        const Monster& m = d->monsters[i];
        if(m.dead || m.isBoss || m.artifactKind != AK_NONE) continue;
        sum += m.worth;
    }
    return sum;
}

// Total value of the floor's ground loot: items at shop value plus '$' piles at their
// expected roll (artifacts and the mimic's bait never count).
static int floorLootSum(const Dungeon* d, int depth) {
    int sum = 0;
    for(int r = 1; r <= MAX_USE_ROW; r++) {
        for(int c = 1; c <= MAX_USE_COL; c++) {
            if(d->map[r][c].item && !d->map[r][c].item->isArtifact && !isMimicBaitCell(d, r, c))
                sum += itemValue(*d->map[r][c].item);
            if(d->map[r][c].type == GOLD_PILE_TYPE)
                sum += goldPileExpected(depth);
        }
    }
    return sum;
}

// A re-rolled floor only refills up to its ledgers: surplus monsters are removed (marked
// dead, off the grid) and surplus loot is deleted, both in random sweeps, until the fresh
// roll fits what the player has left unspent here.
static void trimToLedgers(Dungeon* d, int depth) {
    int worth = floorWorthSum(d), guard = 0;
    while(worth > d->floorWorthLeft[depth] && guard++ < 10000) {
        int i = generateValue(0, d->numMons - 1);
        Monster& m = d->monsters[i];
        if(m.dead || m.isBoss || m.artifactKind != AK_NONE) continue;
        worth -= m.worth;
        m.dead = 1;
        d->deadMons++;
        d->map[m.row][m.col].entity = NULL;
    }
    int loot = floorLootSum(d, depth);
    guard = 0;
    while(loot > d->floorLootLeft[depth] && guard++ < 10000) {
        int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL);
        if(d->map[r][c].item && !d->map[r][c].item->isArtifact && !isMimicBaitCell(d, r, c)) {
            loot -= itemValue(*d->map[r][c].item);
            d->map[r][c].item = NULL;
        } else if(d->map[r][c].type == GOLD_PILE_TYPE) {
            loot -= goldPileExpected(depth);
            d->map[r][c].type = baseFloorGlyph(*d, r, c);
        }
    }
    debugLogEvent("GEN depth %d re-roll trimmed to ledgers: worth %d/%d, loot %d/%d",
                  depth, worth, d->floorWorthLeft[depth], loot, d->floorLootLeft[depth]);
}

// Frees one level's owned allocations so it can be regenerated (mirrors freeMemory's
// per-level block).
static void freeLevelState(Dungeon* d, int depth) {
    LevelState& L = d->levels[depth];
    if(!L.generated) return;
    if(L.rooms) {
        for(int i = 0; i < L.numRooms; i++) {
            for(int j = 0; j < L.rooms[i].numRows; j++) free(L.rooms[i].grid[j]);
            free(L.rooms[i].grid);
        }
        free(L.rooms);
        L.rooms = NULL;
    }
    if(L.monsters) { delete[] L.monsters; L.monsters = NULL; }
    L.generated = false;
}

// Everything floor-local that must not follow the player through a floor change -- shared
// verbatim by changeDepth AND the ascent's travel functions (crown_ascent_v2), so a
// transient added here covers every road off a floor (the "rule enforced on some paths
// and not its siblings" class).
static void departFloorTransients(Dungeon* d) {
    // Partner Pikachu travels with the player, not with the floor (batch 107): fold him
    // into the ball before the departing level is snapshotted; the arrival's pikachuSync
    // sends him back out beside the stairs. PC::pikaHP stays canonical across the trip.
    for(int i = 0; i < d->numMons; i++)
        if(d->monsters[i].friendly && !d->monsters[i].dead) {
            d->player->pikaHP = d->monsters[i].HP > 0 ? d->monsters[i].HP : 0;
            d->map[d->monsters[i].row][d->monsters[i].col].entity = NULL;
            d->monsters[i].dead = 1;
            d->deadMons++;
        }
    // Batch 127: attack mode never crosses floors -- the target belonged to the old level.
    d->player->pikaAttacking = 0;
    // Batch 187: the evade-counter's mark belonged to the old level too (dangling otherwise).
    d->player->evadePrimeMon = NULL;
    d->player->evadePrimeLeft = 0;
    d->player->overwatchArmed = false; // b382: the stairs are a step -- the watch stands down
    d->player->pikaTarget = NULL;
    // Batch 112 (Spikeweed Shoes): the ground cover is floor-local and transient --
    // whatever was planted stays behind and withers unseen. The mine goes with it.
    spikeClearAll(d);
    // b645: the same is true of the Buldak's spilled ramen and of Meta Knight's knives --
    // both are floor-local, both are coordinates into a map that is about to be replaced.
    d->ramenFieldCt = 0;
    d->mkKnifeCt = 0;
    mkCloseBulletHell(d, "the stairs"); // b647: the barrage does not follow him up the stairs
    // b663: and the arena's bounds are coordinates into that same doomed map. The floor being
    // left has no Meta Knight until one is spawned onto the floor being made.
    d->mkArenaR0 = d->mkArenaC0 = d->mkArenaR1 = d->mkArenaC1 = -1;
    d->mkArenaEntered = false;
    d->evilFieldCt = 0; // (the soup fields were already floor-local in spirit; make it so)
    // Batch 116: the stairs douse the Buldak's spice -- a fled fight must not brick
    // the loadout forever (the bowl's water is the in-fight answer).
    if(d->player && (d->player->pcBurnTurns > 0 || d->player->scaldLocked)) {
        d->player->pcBurnTurns = 0;
        d->player->scaldLocked = 0;
        debugLogEvent("BULDAK spice dried on the stairs");
    }
    // Batch 261: the doppelganger's gilding is floor-bound illusion -- the stairs clear it.
    if(d->player && d->player->goldWarp > 0) {
        d->player->goldWarp = 0;
        debugLogEvent("GOLDWARP cleared on the stairs");
    }
}

void changeDepth(Dungeon* d, int newDepth, bool descending) {
    int oldDepth = d->player->depth;
    departFloorTransients(d);
    // Leaving the unfused shard floor forfeits the Heart event: the shards crumble (the
    // arrival message surfaces on the next action), the Heart returns to the artifact pool
    // for a later floor, and this floor is artifact-banned (the ominous arrival text made
    // the player aware of the prize -- fleeing it is the same as fleeing a seen guardian).
    if(oldDepth >= 1 && oldDepth == d->heartDepth && !d->heartFused && oldDepth != newDepth) {
        if(d->player->jewelShards > 0) {
            d->player->jewelShards = 0;
            d->player->shardWeight = 0;
            recomputePlayerSpeed(d->player);
            d->shardVanishMsg = true;
        }
        if(d->heartItemIdx >= 0) d->errorCheck.at(d->heartItemIdx).eligible = 1;
        d->floorArtifactBanned[oldDepth] = true;
        debugLogEvent("HEART forfeited at depth %d (left the shard floor)", oldDepth);
        d->heartDepth = -1; d->heartMonsTotal = 0; d->heartItemIdx = -1; d->heartAnnounce = false;
    }
    // THE DUNGEON SEALS BEHIND YOU: leaving a CLEARED floor forfeits whatever still lies
    // on it -- ground items crumble (an unclaimed artifact returns to the pool for a later
    // floor) and gold sinks back into the stone. What the player carries off a cleared
    // floor IS that floor's total yield: one pack-load per clear, chosen deliberately.
    // (PlayerInput warns before the stair is taken; this is the enforcement.)
    if(oldDepth >= 1 && oldDepth != newDepth && d->levelCleared[oldDepth]) {
        int sweptItems = 0, sweptPiles = 0;
        for(int r = 1; r <= MAX_USE_ROW; r++) {
            for(int c = 1; c <= MAX_USE_COL; c++) {
                Item* it = d->map[r][c].item;
                if(it) {
                    if(it->isArtifact)
                        for(size_t k = 0; k < d->errorCheck.size(); k++)
                            if(&d->errorCheck.at(k) == it) d->errorCheck.at(k).eligible = 1;
                    d->map[r][c].item = NULL;
                    sweptItems++;
                }
                if(d->map[r][c].type == GOLD_PILE_TYPE) {
                    d->map[r][c].type = baseFloorGlyph(*d, r, c);
                    sweptPiles++;
                }
            }
        }
        d->floorLootLeft[oldDepth] = 0;
        if(sweptItems + sweptPiles > 0) { // b202: warned on the cleared banner, not here
            debugLogEvent("SEAL depth %d: floor sealed behind the player -- %d item%s and %d pile%s reclaimed",
                          oldDepth, sweptItems, sweptItems == 1 ? "" : "s",
                          sweptPiles, sweptPiles == 1 ? "" : "s");
        }
    }
    d->floorLeftAtTurn[oldDepth] = d->totalPlayerTurns;
    saveLevel(d, oldDepth);
    d->player->depth = newDepth;
    d->chimeBlipR = -1; // b505: the chime radar re-pings against the new floor's monsters
    // --- floor re-roll: EVERY staircase opens onto a NEWLY GENERATED floor (b620, owner
    // round-50 #4: "no matter if it's the up-stair paired with the down-stair you just went
    // down"). The b?? away gate (FLOOR_REROLL_MIN_AWAY) used to restore the old snapshot for
    // a quick bounce; the dungeon never repeats itself now. What keeps that from being a
    // farm is unchanged: the per-floor worth/loot LEDGERS are lifetime totals, so a re-rolled
    // floor only refills what the player left unspent there (trimToLedgers), and a CLEARED
    // floor -- ledgers at zero -- comes back as bare geography.
    // b212/b213 (owner: the enchanting table broke under --artifact warps): while the table
    // STANDS (tableState 1), ITS floor never re-rolls -- a regen would replace the layout
    // under the recorded table cell.
    if(newDepth >= 1 && newDepth != oldDepth && d->levels[newDepth].generated
       && !(d->player->tableState == 1 && newDepth == d->player->tableDepth)) {
        // b620: a BOUNCE (back through the same stair inside FLOOR_REROLL_MIN_AWAY actions)
        // gets fresh geography but no fresh ARTIFACT roll -- otherwise the two-action stair
        // loop becomes an artifact fishing rod. Longer trips roll normally.
        bool bounced = d->totalPlayerTurns - d->floorLeftAtTurn[newDepth] < FLOOR_REROLL_MIN_AWAY;
        LevelState& L = d->levels[newDepth];
        // Artifact rules for the snapshot being thrown away:
        //   - a LIVE guardian's prize returns to the pool; if the player was AWARE of the
        //     guardian (banner shown; the lidless eye's burn counts), the floor is banned
        //     -- fleeing a seen prize can't be re-rolled into a fresh chance at it.
        //   - an artifact left lying on the ground (guardian slain, prize not taken) also
        //     returns to the pool rather than vanishing.
        //   - a floor with NO artifact may only roll one now if the player never killed
        //     anything here (no farm-and-re-roll artifact scumming).
        bool hadArtifact = false;
        for(int i = 0; i < L.numMons; i++) {
            Monster& g = L.monsters[i];
            if(g.dead || g.artifactKind == AK_NONE || g.artifactKind == AK_DUMMY) continue;
            hadArtifact = true;
            bool aware = g.guardHintShown || (g.artifactKind == AK_TORCH && g.guardState2 > 0)
                         || g.artifactKind == AK_ARCHIVES; // b113: announced on arrival, always "seen"
            if(g.guardItemIdx >= 0) d->errorCheck.at(g.guardItemIdx).eligible = 1;
            if(aware) d->floorArtifactBanned[newDepth] = true;
            debugLogEvent("GEN depth %d re-roll: fled guardian (kind %d, %s) -- prize repooled%s",
                          newDepth, g.artifactKind, aware ? "SEEN" : "unseen",
                          aware ? ", floor banned" : "");
            break;
        }
        for(int r = 1; r <= MAX_USE_ROW && !hadArtifact; r++)
            for(int c = 1; c <= MAX_USE_COL && !hadArtifact; c++)
                if(L.map[r][c].item && L.map[r][c].item->isArtifact) {
                    hadArtifact = true;
                    for(size_t k = 0; k < d->errorCheck.size(); k++)
                        if(&d->errorCheck.at(k) == L.map[r][c].item) d->errorCheck.at(k).eligible = 1;
                    debugLogEvent("GEN depth %d re-roll: dropped artifact repooled", newDepth);
                }
        d->suppressArtifact = d->floorArtifactBanned[newDepth] || bounced
                              || (!hadArtifact && d->floorKilledOn[newDepth]);
        // Restless shades left alive in the abandoned snapshot fold back into the floor:
        // their worth (retained from their living selves; a shade's own death never spends
        // the ledger) refunds the worth ledger, so the regeneration below re-materializes
        // that danger as ordinary monsters redistributed across the new map.
        {
            int shadeWorth = 0, shadeCt = 0;
            for(int i = 0; i < L.numMons; i++)
                if(!L.monsters[i].dead && L.monsters[i].isShade) { shadeWorth += L.monsters[i].worth; shadeCt++; }
            if(shadeWorth > 0) {
                d->floorWorthLeft[newDepth] += shadeWorth;
                debugLogEvent("GEN depth %d re-roll: %d live shade%s redistributed (+%d worth to ledger)",
                              newDepth, shadeCt, shadeCt == 1 ? "" : "s", shadeWorth);
            }
        }
        freeLevelState(d, newDepth);
        debugLogEvent("GEN depth %d RE-ROLL (away %d actions%s, ledgers worth %d loot %d)",
                      newDepth, d->totalPlayerTurns - d->floorLeftAtTurn[newDepth],
                      bounced ? ", BOUNCE -- no artifact roll" : "",
                      d->floorWorthLeft[newDepth], d->floorLootLeft[newDepth]);
    }
    if(d->levels[newDepth].generated) {
        loadLevel(d, newDepth);
    } else {
        int cap = maxMonsterSlots(d); // worst-case incl. boss; danger-driven count <= this
        bool firstRoll = newDepth >= 1 && d->floorWorthLeft[newDepth] < 0;
        d->levels[newDepth].rooms = (Room*) mallocPlus(100 * sizeof(Room));
        d->levels[newDepth].monsters = new Monster[cap];
        d->rooms = d->levels[newDepth].rooms;
        d->monsters = d->levels[newDepth].monsters;
        generateDungeonLevel(d, newDepth); // depth is always 1..MAX_DEPTH (no hub anymore)
        d->suppressArtifact = false; // the transient gate only covers the generation above
        clearFog(d); // a brand-new level starts fully unexplored
        d->levels[newDepth].generated = true;
        if(newDepth >= 1) {
            if(firstRoll) {
                // First generation fixes the floor's lifetime ledgers: this is ALL the
                // bounty-worth and loot value the floor will ever hold across re-rolls.
                d->floorWorthLeft[newDepth] = floorWorthSum(d);
                d->floorLootLeft[newDepth] = floorLootSum(d, newDepth);
                debugLogEvent("GEN depth %d ledgers fixed: worth %d, loot %d",
                              newDepth, d->floorWorthLeft[newDepth], d->floorLootLeft[newDepth]);
            } else {
                trimToLedgers(d, newDepth); // a re-roll only refills what's left unspent
            }
        }
    }
    placeAtArrivalStair(d, descending);
    d->player->currentRoom = roomIndexAt(d, d->player->row, d->player->col);
    // OLD HENRICK MEETS YOU AT THE STAIRS: on arrival at an UNCLEARED floor of depth 2+
    // he appears beside the player for ONE modal offer (turn loop) and vanishes after --
    // selling therefore happens once per arrival, BEFORE the floor's loot is in hand,
    // and there is never a standing stall to wait-farm beside. Floor 1 is the intro
    // (nothing worth trading yet); cleared floors (barren, sealed on exit) get no visit.
    shopkeeperPackUp(d); // scrub any stale keeper cell in the freshly loaded snapshot
    // b481 (owner round-36): if the player refused to trade the Heart, Henrick stormed off up the
    // stairs for good (heartTradeState 1) -- he never greets on any later floor.
    if(newDepth >= 2 && !d->levelCleared[newDepth] && !d->greetDone[newDepth]
       && d->player->currentRoom >= 0 && d->heartTradeState != 1) {
        placeShopkeeperNear(d, d->player->row, d->player->col);
        if(d->shopkeeper) {
            d->greetMsg = true; // TurnHandler runs the modal offer, then he vanishes
            debugLogEvent("SHOP keeper greets the player at depth %d (%d,%d)",
                          newDepth, d->shopkeeperObj.row, d->shopkeeperObj.col);
        }
    }
    // b213: remember where the player ENTERED this floor -- the "spawn room" anchor the
    // Pixilated Crossbow's enchanting table reads if the crossbow is first held here.
    d->player->arriveRow = d->player->row;
    d->player->arriveCol = d->player->col;
    refreshDistanceMaps(d);
}

void freeMemory(Dungeon& d) {
    // Each generated level owns its rooms/monsters; the active d.rooms/d.monsters
    // just alias the current level's, so free per-level and don't double-free.
    for(int lvl = 0; lvl <= MAX_DEPTH; lvl++) {
        LevelState& L = d.levels[lvl];
        if(!L.generated) continue;
        if(L.rooms) {
            for(int i = 0; i < L.numRooms; i++) {
                for(int j = 0; j < L.rooms[i].numRows; j++) free(L.rooms[i].grid[j]);
                free(L.rooms[i].grid);
            }
            free(L.rooms);
            L.rooms = NULL;
        }
        if(L.monsters) { delete[] L.monsters; L.monsters = NULL; }
    }
    d.rooms = NULL; d.monsters = NULL; // aliased a levels[] entry just freed
    freeDistMap(d.tunnelDists); d.tunnelDists = NULL;
    freeDistMap(d.nonTunnelDists); d.nonTunnelDists = NULL;
}

// ====================== THE ASCENT (branch crown_ascent_v2) ======================
// Forward decl into the turn seam (the SaveState mkCloseBulletHell precedent): arrival
// must let a leech-shrunk lamp back out, and the radius math lives with the lights.
void recomputeVision(PC *pc);
// The climb out. Everything here BUILDS or TRAVELS; the turn loop's half (theater,
// the rite, the collapse) lives in turn/AscentTurn.cpp; the bestiary in
// entities/AscentData.cpp. Design contract (see Ascent.hpp + the GameConstants block):
// no items, no gold, no bounty, no shades, no Henrick; one unmet guardian per layer
// carrying nothing; difficulty keys off ARTIFACTS HELD, never off the layer number.

int countPlayerArtifacts(const PC& pc) {
    int held = 0;
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(pc.equipment[i].type != NONE && pc.equipment[i].isArtifact) held++;
    for(int i = 0; i < pc.itemCt; i++)
        if(pc.inventory[i].isArtifact) held++;
    return held;
}

void thresholdRect(int* r0, int* c0, int* r1, int* c1) {
    *r0 = (MAX_USE_ROW - THRESH_ROOM_H) / 2 + 1;
    *c0 = (MAX_USE_COL - THRESH_ROOM_W) / 2 + 1;
    *r1 = *r0 + THRESH_ROOM_H - 1;
    *c1 = *c0 + THRESH_ROOM_W - 1;
}

// The antechamber: one hand-laid 20x5 chamber in solid BORDER-hard rock (the miner's
// pick digs anything softer -- this room must have exactly the exits the story gives it).
// The trapped climber's scrawl spans the east wall's middle three tiles; the player
// arrives at the west end, the whole far wall in front of them.
static void generateThresholdRoom(Dungeon* d) {
    resetMapAndRooms(d->map, d->rooms);
    int r0, c0, r1, c1;
    thresholdRect(&r0, &c0, &r1, &c1);
    // Mutate the cells resetMapAndRooms just initialized -- NEVER rebuild them with
    // init_cell here: init_cell does not touch Cell::item (every caller that lays a
    // real map follows it with an explicit item = NULL, see resetMapAndRooms), so a
    // whole-cell assignment plants a garbage item pointer in all 4500 cells, and the
    // first updateVisible dereferences one in its ground-light scan (the owner's
    // second threshold crash -- game.exe+0x94dea, it = 0xd).
    for(int i = 0; i < ROWS; i++)
        for(int j = 0; j < COLS; j++) {
            bool floor = i >= r0 && i <= r1 && j >= c0 && j <= c1;
            d->map[i][j].type = floor ? '.' : ' ';
            d->map[i][j].hardness = floor ? 0 : BORDER_HARDNESS;
            d->map[i][j].entity = NULL;
        }
    int mid = (r0 + r1) / 2;
    for(int i = mid - 1; i <= mid + 1; i++)
        d->map[i][c1 + 1].type = ASCENT_MSG_TILE; // inscribed rock: seen, bumped, never walked
    if(d->thresholdStair) { // a reload keeps the revealed stair standing (saved latch)
        d->map[mid][c1 + 1].type = '<';
        d->map[mid][c1 + 1].hardness = 0;
    }
    d->rooms[0] = init_room(init_cell(r0, c0, '.', 0, NULL), THRESH_ROOM_H, THRESH_ROOM_W);
    d->numRooms = 1;
    d->numMons = 0;
    d->deadMons = 0;
    placePlayerAt(d, mid, c0);
    d->player->currentRoom = 0;
    d->thresholdWalkIdx = 0; // the rite starts fresh on every entry
    // No spirits stir here, and the empty room can never "clear" (allRealMonstersDead
    // refuses numMons == 0); the clocks are parked all the same.
    d->restlessThreshold[MAX_DEPTH] = 0;
    d->floorActions[MAX_DEPTH] = 0;
    d->clearedAtAction[MAX_DEPTH] = -1;
    debugLogEvent("ASCENT threshold antechamber carved (rows %d..%d cols %d..%d)", r0, r1, c0, c1);
}

// The inscribed wall swings away: the message's CENTER tile becomes the way up.
void thresholdRevealStair(Dungeon* d) {
    int r0, c0, r1, c1;
    thresholdRect(&r0, &c0, &r1, &c1);
    int mid = (r0 + r1) / 2;
    d->map[mid][c1 + 1].type = '<';
    d->map[mid][c1 + 1].hardness = 0;
    d->thresholdStair = true;
    debugLogEvent("ASCENT threshold stair revealed at (%d,%d)", mid, c1 + 1);
}

// b798 (owner round-76): "more creative terrain generation that synergizes with the
// monsters placed on the ascent." A layer's SHAPE is a rolled theme now; the shape also
// leans the body draw (populateAscentMonsters) toward the species built for it.
//   ASC_SHAPE_CLASSIC -- the b780 organic bones, unchanged.
//   ASC_SHAPE_RING    -- every room on ONE closed loop (a greedy nearest tour, joined end
//                        to end): there is always a way BEHIND you, which is exactly the
//                        gift the flankers and the Grudge Sapper were waiting for.
//   ASC_SHAPE_HUB     -- one crossroads room; every other room's only road runs to it.
//                        Long straight approaches (the Bull's lane, the Howler's watch),
//                        and crossing the middle is never free.
//   ASC_SHAPE_WARREN  -- the corridors run TWO WIDE: the packs come abreast (the Mortar
//                        Husk's whole flavor line), and a doorway is no longer a cork.
static void ascentWidenCorridors(Dungeon* d) {
    // One pass, seeded only from ORIGINAL corridor tiles (collected first), so the
    // widening never cascades: each '#' opens at most one parallel neighbor.
    static int seedR[ROWS * COLS], seedC[ROWS * COLS];
    int n = 0;
    for(int r = 1; r <= MAX_USE_ROW; r++)
        for(int c = 1; c <= MAX_USE_COL; c++)
            if(d->map[r][c].type == '#' && d->map[r][c].hardness == 0 && n < ROWS * COLS) {
                seedR[n] = r; seedC[n] = c; n++;
            }
    int opened = 0;
    for(int k = 0; k < n; k++) {
        int r = seedR[k], c = seedC[k];
        // Prefer the side that continues the run's own axis: a vertical run widens east,
        // a horizontal one widens south; either way exactly one twin tile.
        bool vertical = (r > 1 && d->map[r - 1][c].hardness == 0 && d->map[r - 1][c].type == '#')
                     || (r < MAX_USE_ROW && d->map[r + 1][c].hardness == 0 && d->map[r + 1][c].type == '#');
        int rr = vertical ? r : r + 1, cc = vertical ? c + 1 : c;
        if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
        if(d->map[rr][cc].hardness <= 0 || d->map[rr][cc].hardness >= BORDER_HARDNESS) continue;
        d->map[rr][cc].hardness = 0;
        d->map[rr][cc].type = '#';
        opened++;
    }
    debugLogEvent("ASCENT warren: %d corridor tiles twinned", opened);
}
// b814: a greedy nearest-neighbour tour over room centres, written into `order`. The RING has
// wanted this since b798 and the SPINE and the WARDS both want it too, so it is one function --
// three copies of a tour is three chances for them to disagree about what "next" means.
static void ascentTourRooms(const Dungeon* d, int* order, int start) {
    bool used[100] = { false };
    int n = min(d->numRooms, 100), on = 0, cur = clamp(start, 0, max(0, n - 1));
    used[cur] = true; order[on++] = cur;
    for(int step = 1; step < n; step++) {
        int bi = -1, bd = 1 << 20;
        for(int i = 0; i < n; i++) {
            if(used[i]) { continue; }
            int dist = getRoomDistance(d->rooms[cur], d->rooms[i]);
            if(dist < bd) { bd = dist; bi = i; }
        }
        if(bi < 0) { break; }
        used[bi] = true; order[on++] = bi; cur = bi;
    }
}

static int buildAscentRoomsAndPaths(Dungeon* d) {
    // b814: the layer's theme is rolled FIRST, because three of the four new ones decide the
    // room count and the room size themselves -- a great hall is not a classic layer with big
    // rooms bolted on, it is six rooms and no corridors worth the name.
    int shape = generateValue(0, ASC_SHAPE_COUNT - 1);
    int target = generateValue(ASC_ROOMS_MIN, ASC_ROOMS_MAX);
    int sizeFeel = generateValue(ASC_ROOM_FEEL_MIN, ASC_ROOM_FEEL_MAX);
    if(shape == ASC_SHAPE_HALLS) { target = ASC_HALLS_ROOMS; sizeFeel = ASC_ROOM_FEEL_MAX; }
    if(shape == ASC_SHAPE_CELLS) { target = ASC_CELLS_ROOMS; sizeFeel = ASC_ROOM_FEEL_MIN; }
    int w = generateValue(ASC_REGION_MIN_W, MAX_USE_COL - 1);
    int h = generateValue(ASC_REGION_MIN_H, MAX_USE_ROW - 1);
    int colMin = clamp((MAX_USE_COL - w) / 2 + 1, 1, MAX_USE_COL);
    int rowMin = clamp((MAX_USE_ROW - h) / 2 + 1, 1, MAX_USE_ROW);
    int colMax = clamp(colMin + w, 1, MAX_USE_COL);
    int rowMax = clamp(rowMin + h, 1, MAX_USE_ROW);
    for(int attempt = 0; ; attempt++) {
        int insertIdx = 0;
        for(int i = 0; i < target; i++) {
            Room rm;
            if(makeRoom(d, sizeFeel, rowMin, rowMax, colMin, colMax, &rm)) d->rooms[insertIdx++] = rm;
        }
        d->numRooms = insertIdx;
        int order[100];
        if(shape == ASC_SHAPE_RING && d->numRooms >= 4) {
            // The loop: a greedy nearest tour over room centers, joined end to end.
            ascentTourRooms(d, order, 0);
            for(int i = 0; i < d->numRooms; i++)
                connectRooms(d, d->rooms[order[i]], d->rooms[order[(i + 1) % d->numRooms]]);
        } else if(shape == ASC_SHAPE_SPINE && d->numRooms >= 4) {
            // b814 THE SPINE: the same tour, joined end to end but NOT closed -- one thread
            // through the whole layer, west to east. There is exactly one way on and one way
            // back, which is the layer where the Grudgestone Maw's "outpace it forever, outwait
            // it nowhere" is a real problem and the Sapper's dig-in-behind is a real threat.
            int westmost = 0;
            for(int i = 1; i < d->numRooms; i++)
                if(d->rooms[i].centerPos.col < d->rooms[westmost].centerPos.col) westmost = i;
            ascentTourRooms(d, order, westmost);
            for(int i = 0; i + 1 < d->numRooms; i++)
                connectRooms(d, d->rooms[order[i]], d->rooms[order[i + 1]]);
        } else if(shape == ASC_SHAPE_WARDS && d->numRooms >= 6) {
            // b814 THE TWO WARDS: split the rooms at the region's midline, thread each side on
            // its own tour, and join the halves with ONE bridge -- the nearest cross-pair. A
            // whole layer with a single doorway in the middle of it: the fight you can hold, and
            // the fight you cannot leave.
            int mid = (colMin + colMax) / 2;
            int westN = 0, eastN = 0, west[100], east[100];
            for(int i = 0; i < d->numRooms; i++) {
                if(d->rooms[i].centerPos.col < mid) { west[westN++] = i; } else { east[eastN++] = i; }
            }
            if(westN < 2 || eastN < 2) { // the split degenerated: fall through to the bones
                shape = ASC_SHAPE_CLASSIC;
                generateDungeonPath(d);
            } else {
                for(int i = 0; i + 1 < westN; i++) connectRooms(d, d->rooms[west[i]], d->rooms[west[i + 1]]);
                for(int i = 0; i + 1 < eastN; i++) connectRooms(d, d->rooms[east[i]], d->rooms[east[i + 1]]);
                int ba = west[0], bb = east[0], bd = 1 << 20;
                for(int a = 0; a < westN; a++)
                    for(int b = 0; b < eastN; b++) {
                        int dist = getRoomDistance(d->rooms[west[a]], d->rooms[east[b]]);
                        if(dist < bd) { bd = dist; ba = west[a]; bb = east[b]; }
                    }
                connectRooms(d, d->rooms[ba], d->rooms[bb]); // the one bridge
            }
        } else if(shape == ASC_SHAPE_HUB && d->numRooms >= 4) {
            // The crossroads: the room nearest the region's middle takes every road.
            int mr = (rowMin + rowMax) / 2, mc = (colMin + colMax) / 2, hub = 0, hd = 1 << 20;
            for(int i = 0; i < d->numRooms; i++) {
                int dist = abs(d->rooms[i].centerPos.row - mr) + abs(d->rooms[i].centerPos.col - mc);
                if(dist < hd) { hd = dist; hub = i; }
            }
            for(int i = 0; i < d->numRooms; i++)
                if(i != hub) connectRooms(d, d->rooms[hub], d->rooms[i]);
        } else {
            // Any themed shape whose room count came out too small to carry it degrades to the
            // bones rather than half-building itself -- and SAYS so, by taking the classic
            // label, so the draw below is not leaning toward a theme that isn't on the floor.
            if(shape != ASC_SHAPE_WARREN && shape != ASC_SHAPE_HALLS && shape != ASC_SHAPE_CELLS) {
                shape = ASC_SHAPE_CLASSIC;
            }
            generateDungeonPath(d);
            // b814: the CELL BLOCK braids hard (every door is a corner only if there are lots of
            // doors); the great HALLS stay a clean thread between few big rooms.
            int loops = shape == ASC_SHAPE_CELLS ? generateValue(4, 8)
                      : shape == ASC_SHAPE_HALLS ? generateValue(0, 1)
                                                 : generateValue(0, 3);
            for(int k = 0; k < loops && d->numRooms > 1; k++) {
                int a = generateValue(0, d->numRooms - 1), b = generateValue(0, d->numRooms - 1);
                if(a != b && getRoomDistance(d->rooms[a], d->rooms[b]) <= EXTRA_LOOP_MAX_SPAN)
                    connectRooms(d, d->rooms[a], d->rooms[b]);
            }
        }
        // The long-corridor retry contract holds for the classic bones; a ring's arc, a hub's
        // spokes, a spine's whole length and a ward bridge ARE long runs on purpose -- retrying
        // them away would retry the theme away (and 250 futile rebuilds with it).
        if(shape == ASC_SHAPE_RING || shape == ASC_SHAPE_HUB
           || shape == ASC_SHAPE_SPINE || shape == ASC_SHAPE_WARDS) break;
        if(longestCorridorRun(d) <= CORRIDOR_MAX_GLOBAL || attempt + 1 >= CORRIDOR_RETRIES) break;
        freeRoomGrids(d);
        resetMapAndRooms(d->map, d->rooms);
    }
    while(pruneCorridorOnce(d)) {}
    if(shape == ASC_SHAPE_WARREN) ascentWidenCorridors(d); // after the prune: twins are not stubs
    // b814: sized off ASC_SHAPE_COUNT and indexed with a real bound. The old form was
    // `SHAPES[shape & 3]` against a four-entry table, which silently relabels every shape
    // added after it -- the exact "a list that goes stale" shape this repo keeps paying for.
    static const char* SHAPES[ASC_SHAPE_COUNT] = { "classic", "RING", "HUB", "WARREN",
                                                   "GREAT HALLS", "CELL BLOCK", "SPINE", "TWO WARDS" };
    debugLogEvent("ASCENT bones: %d rooms, region %dx%d, feel %d, shape %s",
                  d->numRooms, h, w, sizeFeel,
                  shape >= 0 && shape < ASC_SHAPE_COUNT ? SHAPES[shape] : "?");
    return shape;
}

// The layer's bodies, drawn from the ascent-only catalog (d->baddies after the swap in
// ascentEnterClimb). The count and the budget grow with ARTIFACTS HELD, never with the
// layer number: the climb changes composition (ascentIntroLayer gates), not math.
// b798: `shape` leans the draw toward the species the layer's bones were built for.
static void populateAscentMonsters(Dungeon* d, int layer, int arts, int shape) {
    int minCount = ASCENT_BODIES_BASE + arts * ASCENT_BODIES_PER_ART;
    if(minCount > MONSTER_HARD_CAP - 8) minCount = MONSTER_HARD_CAP - 8; // guardian + split headroom
    int cap = minCount * ASCENT_DANGER_BASE * (100 + arts * ASCENT_DANGER_PER_ART_PCT) / 100;
    int placed = 0, totalDanger = 0, fails = 0, guard = 0;
    int lastPick = -1;
    int packDanger = 0, packDangerCap = cap * PACK_DANGER_BUDGET_PCT / 100;
    // b798: the warren's wide halls pull the packs harder; the other shapes lean the draw.
    int repeatPct = shape == ASC_SHAPE_WARREN ? ASC_WARREN_REPEAT_PCT : PACK_SPAWN_REPEAT_PCT;
    while(placed < MONSTER_HARD_CAP - 8 && guard < 100000) {
        guard++;
        int num = generateValue(0, (int) d->baddies.size() - 1);
        if(lastPick >= 0 && (d->baddies.at(lastPick).traits & PACK)
           && packDanger < packDangerCap && generateValue(0, 99) < repeatPct)
            num = lastPick; // a placed swarm body pulls packmates in behind it
        const Monster& cand = d->baddies.at(num);
        int kind = ascentKindOf(cand);
        if(layer > ascentIntroLayer(cand)) continue; // not yet introduced this high up
        if((cand.traits & PACK) && packDanger >= packDangerCap) continue;
        // b798: the shape's lean -- the INFESTED-bias idiom, against the theme's own picks.
        // A ring is flanker country (and the Sapper's); a hub is lane-and-watch country.
        if(shape == ASC_SHAPE_RING && !(cand.traits & FLANKER) && kind != ASC_SAPPER
           && generateValue(0, 99) < ASC_SHAPE_BIAS_PCT) continue;
        if(shape == ASC_SHAPE_HUB && !(cand.traits & (CRUSHER | HERALD))
           && generateValue(0, 99) < ASC_SHAPE_BIAS_PCT) continue;
        // b814: the four new themes lean the same way -- each toward what its bones make hard.
        // GREAT HALLS is open ground with nothing to funnel: the chargers and the crushers own
        // it. The CELL BLOCK is all doorways and corners: ambushers and packs. The SPINE is one
        // thread you must walk twice: the things that follow, dig, and cannot be outrun. TWO
        // WARDS is a held doorway: the ones that go around it, over it, or through the wall.
        if(shape == ASC_SHAPE_HALLS && !(cand.traits & CRUSHER)
           && kind != ASC_BULL && generateValue(0, 99) < ASC_SHAPE_BIAS_PCT) continue;
        if(shape == ASC_SHAPE_CELLS && !(cand.traits & (PACK | ASSASSIN | OPPORTUNIST))
           && kind != ASC_HAUNT && generateValue(0, 99) < ASC_SHAPE_BIAS_PCT) continue;
        if(shape == ASC_SHAPE_SPINE && !(cand.traits & (TUNNELING | TELEPATHY))
           && generateValue(0, 99) < ASC_SHAPE_BIAS_PCT) continue;
        if(shape == ASC_SHAPE_WARDS && !(cand.traits & (TUNNELING | SPECTRAL | ARCHER | FLANKER))
           && generateValue(0, 99) < ASC_SHAPE_BIAS_PCT) continue;
        if(generateValue(0, 99) >= cand.rarity) continue; // rarity gate (high = common)
        // The capstone stands alone: at most ONE Anathema, ever (layer 1 guarantees its
        // one below the loop). The Twinned Lament is always a bonded PAIR -- both bodies
        // or neither, cross-linked so the widow's keen can find its partner.
        bool isPair = kind == ASC_LAMENT;
        if(kind == ASC_ANATHEMA) {
            bool have = false;
            for(int j = 0; j < placed && !have; j++)
                have = ascentKindOf(d->monsters[j]) == ASC_ANATHEMA;
            if(have) continue;
        }
        if(isPair && placed + 2 > MONSTER_HARD_CAP - 8) continue;
        int dz = monsterDanger(cand) * (isPair ? 2 : 1);
        // b813 gave the draw both ends of a window, stated against the layer's own budget.
        // b818 (owner round-80 #1) DELETES THE UPPER END: "the ascent should have no
        // single-body danger limit -- it's meant to have all the hardest monsters." No body is
        // too big for a climb layer now; the only thing that decides what fits is the layer's
        // TOTAL budget below, and the only thing that decides when a species may appear at all
        // is its INTRO BAND. What survives here is the LOWER end -- the artifact ramp made a
        // COMPOSITION ramp, so a loaded run meets a different climb rather than the same one
        // with fatter HP bars.
        int share = cap / max(1, minCount); // the size of body this layer is shopping for
        if(arts > 0 && monsterDanger(cand) < share
           && generateValue(0, 99) < min(ASC_ELITE_PULL_MAX_PCT,
                                         arts * ASC_ELITE_PULL_PER_ART_PCT)) continue;
        // ...and once the layer HAS its bodies, the rest of the budget may only buy SIZE. This
        // is what stops a rising cap from simply becoming a bigger crowd: the first minCount
        // draws are the roster (anything may come, so the cheap species with mechanics keep
        // their place), and every draw after that must be at or above the layer's own per-body
        // share. Heavies are expensive, so the count self-limits while the danger keeps rising
        // -- which is the shape the owner asked for: "more STRONG monsters to fill the cap".
        if(placed >= minCount && monsterDanger(cand) < share * ASC_LATE_FILL_PCT / 100) continue;
        if(totalDanger + dz > cap) {
            if(placed >= minCount) { if(++fails > 40) break; continue; }
            if(++fails <= MIN_COUNT_FIT_TRIES) continue; // owe the minimum: seek a smaller fit
        }
        for(int copy = 0; copy < (isPair ? 2 : 1); copy++) {
            d->monsters[placed] = cand;
            Monster& m = d->monsters[placed];
            m.worth = monsterEffort(m); // pre-scaling, like the descent -- though no bounty is paid here
            if(arts > 0) { // the artifact-menace ramp, flat across every layer of the climb
                m.HP += m.HP * ASCENT_HP_PCT_PER_ART * arts / 100;
                int bump = m.damage.avg() * ASCENT_DMG_PCT_PER_ART * arts / 100;
                m.damage = StatRange(m.damage.get_base() + bump, m.damage.get_spread());
            }
            m.spawnHP = m.HP;
            if(cand.traits & PACK) m.hordeHeld = true;
            placed++;
        }
        if(isPair) { // the bond: each holds the other's slot + 1 (0 = unbonded)
            d->monsters[placed - 2].guardState2 = placed;     // partner is slot placed-1
            d->monsters[placed - 1].guardState2 = placed - 1; // partner is slot placed-2
        }
        if(cand.traits & PACK) packDanger += dz;
        totalDanger += dz;
        lastPick = num;
        fails = 0;
    }
    // Layer 1 always holds its capstone: the Anathema of Egress bars the last door even
    // if the rarity dice never surfaced it (replace the last common if the array is full).
    if(layer <= 1) {
        bool have = false;
        for(int j = 0; j < placed && !have; j++)
            have = ascentKindOf(d->monsters[j]) == ASC_ANATHEMA;
        if(!have) {
            int slot = placed < MONSTER_HARD_CAP - 8 ? placed : placed - 1;
            for(size_t i = 0; i < d->baddies.size(); i++)
                if(ascentKindOf(d->baddies.at(i)) == ASC_ANATHEMA) {
                    d->monsters[slot] = d->baddies.at(i);
                    d->monsters[slot].worth = monsterEffort(d->monsters[slot]);
                    d->monsters[slot].spawnHP = d->monsters[slot].HP;
                    if(slot == placed) placed++;
                    debugLogEvent("ASCENT layer 1: the Anathema forced into slot %d", slot);
                    break;
                }
        }
    }
    d->numMons = placed;
    d->deadMons = 0;
    placeMonsters(*d);
    for(int j = 0; j < placed; j++)
        d->map[d->monsters[j].row][d->monsters[j].col].entity = &d->monsters[j];
    debugLogEvent("ASCENT layer %d bodies: %d placed (min %d) | danger %d/%d | %d artifact(s) held",
                  layer, placed, minCount, totalDanger, cap, arts);
}

// The layer's warden: a guardian the run has NOT yet stood a floor with (guardiansMet,
// stamped in spawnFloorGuardian), carrying nothing. Tuned as a depth-ASCENT_GUARD_EFF_DEPTH
// fight on every layer; the b469 artifact-menace scaling inside spawnFloorGuardian does the
// per-player sharpening. The WAVE stays out (its remodel + horde are the descent's), as
// does the dormant relic keeper (no fight in it) and Majora's mimic (its whole ambush is a
// prize-tier bait ITEM -- a lie the no-loot ascent would give away, and a real item it
// would leave behind on a floor that must not hold one).
// b797: `noLaneUsers` bars the eye's scorch and the wraith's smear from the draw -- those
// two share ONE Dungeon cell-list on the strength of the <=1-artifact-guardian-per-floor
// invariant, and the second-warden roll below is exactly the door that invariant guards.
static int ascentPickGuardian(Dungeon* d, bool noLaneUsers = false) {
    static const int pool[] = { AK_VORPAL, AK_AEGIS, AK_CLOAK, AK_ONE_RING, AK_TORCH,
                                AK_BOOTS, AK_GLOVES, AK_CHUG, AK_INFINITY, AK_KAPPALA,
                                AK_CHAINMAIL, AK_DAISHO, AK_GUTSU, AK_METAKNIGHT,
                                AK_ARCHIVES, AK_STURM, AK_GARY, AK_ZOMG, AK_BULDAK, AK_LEO };
    const int poolN = (int) (sizeof(pool) / sizeof(pool[0]));
    int cands[32], n = 0;
    for(int i = 0; i < poolN; i++) {
        if(noLaneUsers && (pool[i] == AK_TORCH || pool[i] == AK_ONE_RING)) continue;
        if(!(d->guardiansMet & (1u << pool[i]))) cands[n++] = pool[i];
    }
    if(n == 0) // the run has faced every warden there is: any of them returns
        for(int i = 0; i < poolN; i++) {
            if(noLaneUsers && (pool[i] == AK_TORCH || pool[i] == AK_ONE_RING)) continue;
            cands[n++] = pool[i];
        }
    return cands[generateValue(0, n - 1)];
}

// Maybe ONE dish lies somewhere on the layer -- the climb's only supply line.
static void ascentPlaceHealingItem(Dungeon* d) {
    if(generateValue(0, 99) >= ASCENT_HEAL_PCT) return;
    int roll = generateValue(0, 99);
    const char* want = roll < ASCENT_HEAL_SOUP_PCT ? "Chicken noodle soup"
                     : roll < ASCENT_HEAL_SOUP_PCT + ASCENT_HEAL_STEAK_PCT ? "Porterhouse steak"
                     : "Filet mignon pho";
    int idx = -1;
    for(size_t i = 0; i < d->errorCheck.size(); i++)
        if(cleanName(d->errorCheck.at(i).name) == want) { idx = (int) i; break; }
    if(idx < 0) { debugLogEvent("ASCENT heal dish '%s' missing from the catalog!", want); return; }
    for(int tries = 0; tries < 3000; tries++) {
        int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL);
        if(d->map[r][c].hardness != 0 || d->map[r][c].item || d->map[r][c].entity) continue;
        if(d->map[r][c].type != '.' && d->map[r][c].type != '#') continue;
        d->map[r][c].item = &d->errorCheck.at(idx);
        d->errorCheck.at(idx).genCount++;
        debugLogEvent("ASCENT layer %d: one %s laid at (%d,%d)", d->player->depth, want, r, c);
        return;
    }
}

// b797 (owner round-76): fold every placed Seam Haunt INTO a wall beside a corridor. The
// candidate is diggable rock (never the border) with a 4-adjacent '#' corridor tile --
// exactly the seam its whole identity waits in. Buried = invisible + guardState 0, all
// saved fields, so a reload keeps it waiting; the burst (AscentTurn) opens the rock. A
// haunt with no seam to take stays on its floor tile, sprung from the start (guardState 1).
static void ascentBuryHaunts(Dungeon* d) {
    for(int i = 0; i < d->numMons; i++) {
        Monster& m = d->monsters[i];
        if(m.dead || ascentKindOf(m) != ASC_HAUNT) continue;
        int br = -1, bc = -1;
        for(int tries = 0; tries < 4000 && br < 0; tries++) {
            int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL);
            if(d->map[r][c].hardness <= 0 || d->map[r][c].hardness >= BORDER_HARDNESS) continue;
            if(d->map[r][c].entity) continue;
            static const int DR[4] = { -1, 1, 0, 0 }, DC[4] = { 0, 0, -1, 1 };
            for(int k = 0; k < 4; k++) {
                int rr = r + DR[k], cc = c + DC[k];
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if(d->map[rr][cc].hardness == 0 && d->map[rr][cc].type == '#') { br = r; bc = c; break; }
            }
        }
        if(br < 0) { m.guardState = 1; continue; } // no seam on this layer: it walks instead
        d->map[m.row][m.col].entity = NULL;
        m.row = br; m.col = bc;
        d->map[br][bc].entity = &m;
        m.invisible = 1;
        m.guardState = 0;
        // b826: its PATIENCE -- the number of its own actions it waits before taking whatever
        // wall the player is standing next to. A range so a layer's haunts spring at staggered
        // times rather than in one volley, and so no run learns the beat.
        m.guardState2 = generateValue(ASC_HAUNT_WAIT_MIN, ASC_HAUNT_WAIT_MAX);
        debugLogEvent("ASCENT seam haunt %d folded into the wall at (%d,%d), patience %d",
                      i, br, bc, m.guardState2);
    }
}

// One climb layer, whole: randomized bones, ascent bodies + an unmet warden, maybe one
// dish, NO stairs at all -- the way up opens only when the last real monster falls
// (TurnHandler's clear latch -> ascentLayerCleared -> ascentSpawnWallStair).
static void generateAscentLayer(Dungeon* d, int layer) {
    resetMapAndRooms(d->map, d->rooms);
    d->shopkeeper = NULL; // Henrick does not walk these halls
    // b816: ...and neither does his PENDING OFFER. Clearing the keeper POINTER while leaving
    // greetMsg armed is the some-paths-not-its-siblings shape again: the modal offer is a
    // separate latch that TurnHandler runs on the player's next action, so a greet armed on
    // the way down survived the whole threshold and opened the shop counter on a climb layer.
    // Reachable today only through the --ascent dev warp (real play arrives from a depth 9
    // whose greet has long since fired), which is exactly the kind of "harmless" that stops
    // being harmless the moment another path arms it.
    d->greetMsg = false;
    int shape = buildAscentRoomsAndPaths(d); // b798: the layer's theme leans the draw below
    d->player->currentRoom = 0;
    placePlayerAt(d, d->rooms[0].centerPos.row, d->rooms[0].centerPos.col);
    int arts = countPlayerArtifacts(*d->player);
    populateAscentMonsters(d, layer, arts, shape);
    ascentBuryHaunts(d); // b797: fold the Seam Haunts into the walls they wait in
    int gk = ascentPickGuardian(d);
    if(gk != AK_NONE) spawnFloorGuardian(d, ASCENT_GUARD_EFF_DEPTH, gk, -1); // carries NOTHING
    // b797 (owner round-76): the last four layers can wake a SECOND unmet warden. The first
    // spawn already stamped guardiansMet, so this pick naturally never repeats it; the
    // lane-sharing pair (scorch/smear -- one cell list, safe only alone) is barred from the
    // second slot outright.
    if(layer <= ASC_SECOND_GUARD_MAX_LAYER && gk != AK_NONE
       && generateValue(0, 99) < ASC_SECOND_GUARD_PCT) {
        int gk2 = ascentPickGuardian(d, true);
        if(gk2 != AK_NONE && gk2 != gk) {
            spawnFloorGuardian(d, ASCENT_GUARD_EFF_DEPTH, gk2, -1);
            debugLogEvent("ASCENT layer %d: a SECOND warden walks (kind %d beside %d)", layer, gk2, gk);
        }
    }
    ascentPlaceHealingItem(d);
    // Ledgers and clocks: nothing to extract, nothing refills, no spirits ever stir,
    // and the clear latch must be able to fire fresh on this layer.
    d->levelCleared[layer] = false;
    d->restlessThreshold[layer] = 0;
    d->floorActions[layer] = 0;
    d->clearedAtAction[layer] = -1;
    d->floorLootLeft[layer] = 0;
    d->floorWorthLeft[layer] = 0;
    d->greetDone[layer] = true;
    d->themeMsg = THEME_NONE;
}

// Shared arrival plumbing for the threshold and every climb layer: tear down the
// destination's old snapshot, stand fresh arrays, generate, and sync the levels[] slot
// (counts only -- saveGameState's own saveLevel folds the map in at save time, exactly
// as generateStart leaves floor 1).
static void ascentArriveAt(Dungeon* d, int layer, bool threshold) {
    departFloorTransients(d);
    d->chimeBlipR = -1; // the radar re-pings against the new floor's bodies
    // The climb's own floor-local state: the leech's latch indexes a monster array about
    // to be freed, the telegraph marks and the Wallwright ledger are coordinates into a
    // map about to be replaced (the same doomed-coordinates rule departFloorTransients
    // enforces for the arena) -- and the latch shrank the lamp, so the light comes back.
    if(d->player->wickLeechIdx >= 0) {
        d->player->wickLeechIdx = -1;
        recomputeVision(d->player);
    }
    d->ascMarkCt = 0;
    d->ascWallCt = 0;
    d->ascNote = "";
    d->player->depth = layer;
    freeLevelState(d, layer);
    d->levels[layer].rooms = (Room*) mallocPlus(100 * sizeof(Room));
    d->levels[layer].monsters = new Monster[maxMonsterSlots(d)];
    d->rooms = d->levels[layer].rooms;
    d->monsters = d->levels[layer].monsters;
    d->numRooms = 0; d->numMons = 0; d->deadMons = 0;
    if(threshold) generateThresholdRoom(d);
    else          generateAscentLayer(d, layer);
    clearFog(d);
    d->levels[layer].generated = true;
    d->levels[layer].numRooms = d->numRooms;
    d->levels[layer].numMons = d->numMons;
    d->levels[layer].deadMons = d->deadMons;
    d->player->arriveRow = d->player->row; // the standing spawn-room anchor (b213)
    d->player->arriveCol = d->player->col;
    refreshDistanceMaps(d);
}

void ascentEnterThreshold(Dungeon* d) {
    d->ascentPhase = ASCENT_THRESHOLD;
    ascentArriveAt(d, MAX_DEPTH, true);
    debugLogEvent("ASCENT entered the threshold antechamber");
}

void ascentEnterClimb(Dungeon* d) {
    d->ascentPhase = ASCENT_CLIMB;
    d->baddies = ascentMonsters(); // EVERY template draw from here on -- the layer rosters
                                   // AND the guardians' own minion calls -- is ascent-born
    ascentArriveAt(d, MAX_DEPTH, false);
    debugLogEvent("ASCENT the climb begins at layer %d", MAX_DEPTH);
}

void ascentClimbTo(Dungeon* d, int layer) {
    ascentArriveAt(d, layer, false);
    debugLogEvent("ASCENT climbed to layer %d", layer);
}

// Depth 9 cleared (descent side): the ground opens somewhere the player can SEE --
// a random lit open tile, never underfoot. Fallback: nearest open tile to the player
// (a floor is never without one).
void ascentSpawnDepth9Stair(Dungeon* d) {
    PC* pc = d->player;
    int cand[512][2], n = 0;
    for(int i = 1; i <= MAX_USE_ROW && n < 512; i++)
        for(int j = 1; j <= MAX_USE_COL && n < 512; j++) {
            if(i == pc->row && j == pc->col) continue;
            if(pc->visible[i][j].hardness != LIT_HARDNESS) continue;
            if(d->map[i][j].hardness != 0 || d->map[i][j].item || d->map[i][j].entity) continue;
            if(d->map[i][j].type != '.' && d->map[i][j].type != '#') continue; // spare gold + stairs
            cand[n][0] = i; cand[n][1] = j; n++;
        }
    int r = -1, c = -1;
    if(n > 0) { int k = generateValue(0, n - 1); r = cand[k][0]; c = cand[k][1]; }
    else { // nothing lit but the player's own tile: take the nearest open cell instead
        int best = 1 << 20;
        for(int i = 1; i <= MAX_USE_ROW; i++)
            for(int j = 1; j <= MAX_USE_COL; j++) {
                if(i == pc->row && j == pc->col) continue;
                if(d->map[i][j].hardness != 0 || d->map[i][j].item || d->map[i][j].entity) continue;
                if(d->map[i][j].type != '.' && d->map[i][j].type != '#') continue;
                int dist = abs(i - pc->row) + abs(j - pc->col);
                if(dist < best) { best = dist; r = i; c = j; }
            }
    }
    if(r < 0) { debugLogEvent("ASCENT depth-9 stair found NO open tile!"); return; }
    d->map[r][c].type = '>';
    debugLogEvent("ASCENT depth-9 clear: the ground opened at (%d,%d)%s", r, c,
                  n > 0 ? "" : " (fallback -- nothing lit)");
}

// A climb layer cleared: a WALL the player can see gives way to the stair up. Candidates
// are lit rock tiles (diggable-hard, not the border) 4-adjacent to open floor, so the
// stair is always steppable. Fallback: the nearest such wall anywhere on the map.
bool ascentSpawnWallStair(Dungeon* d) {
    PC* pc = d->player;
    int cand[512][2], n = 0;
    for(int i = 1; i <= MAX_USE_ROW && n < 512; i++)
        for(int j = 1; j <= MAX_USE_COL && n < 512; j++) {
            if(pc->visible[i][j].hardness != LIT_HARDNESS) continue;
            if(d->map[i][j].hardness <= 0 || d->map[i][j].hardness >= BORDER_HARDNESS) continue;
            bool besideFloor = false;
            for(int k = 0; k < 4 && !besideFloor; k++) {
                int rr = i + (k == 0 ? -1 : k == 1 ? 1 : 0);
                int cc = j + (k == 2 ? -1 : k == 3 ? 1 : 0);
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if(d->map[rr][cc].hardness == 0) besideFloor = true;
            }
            if(!besideFloor) continue;
            cand[n][0] = i; cand[n][1] = j; n++;
        }
    int r = -1, c = -1;
    if(n > 0) {
        // b797 (owner round-76): the stair prefers to stand at least ASC_EXIT_MIN_DIST paces
        // off -- an opening at the player's elbow spends the beat the walk was for. Filter
        // first; if every seen wall is close (a small room), the close ones still serve.
        int far[512][2], nf = 0;
        for(int k = 0; k < n; k++)
            if(max(abs(cand[k][0] - pc->row), abs(cand[k][1] - pc->col)) >= ASC_EXIT_MIN_DIST) {
                far[nf][0] = cand[k][0]; far[nf][1] = cand[k][1]; nf++;
            }
        int(*pick)[2] = nf > 0 ? far : cand;
        int pn = nf > 0 ? nf : n;
        int k = generateValue(0, pn - 1);
        r = pick[k][0]; c = pick[k][1];
    }
    else { // no wall in sight (mid-room clear): the nearest qualifying wall anywhere
        int best = 1 << 20;
        for(int i = 1; i <= MAX_USE_ROW; i++)
            for(int j = 1; j <= MAX_USE_COL; j++) {
                if(d->map[i][j].hardness <= 0 || d->map[i][j].hardness >= BORDER_HARDNESS) continue;
                bool besideFloor = false;
                for(int k = 0; k < 4 && !besideFloor; k++) {
                    int rr = i + (k == 0 ? -1 : k == 1 ? 1 : 0);
                    int cc = j + (k == 2 ? -1 : k == 3 ? 1 : 0);
                    if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                    if(d->map[rr][cc].hardness == 0) besideFloor = true;
                }
                if(!besideFloor) continue;
                int dist = abs(i - pc->row) + abs(j - pc->col);
                // b797: same preference in the fallback -- among walls, the nearest one that
                // still keeps the drama gap; a close wall only wins when nothing farther exists.
                if(dist < ASC_EXIT_MIN_DIST) dist += 1000;
                if(dist < best) { best = dist; r = i; c = j; }
            }
    }
    if(r < 0) { debugLogEvent("ASCENT wall stair found NO candidate wall!"); return false; }
    d->map[r][c].type = '<';
    d->map[r][c].hardness = 0;
    debugLogEvent("ASCENT layer %d clear: the wall gave way at (%d,%d)%s", d->player->depth, r, c,
                  n > 0 ? "" : " (fallback -- no wall in sight)");
    return true;
}

