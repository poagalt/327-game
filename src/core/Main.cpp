#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <locale.h>
#include <fstream>
#include <iostream>
#include <vector>
#include <string>
#include <ncurses.h>

#include "PathFinding.hpp"
#include "DungeonGenerator.hpp"
#include "TurnHandler.hpp"
#include "Sound.hpp"
#include "Render.hpp"
#include "GameConstants.hpp"
#include "GeneralUtil.hpp"
#include "DebugLog.hpp"
#include "SaveState.hpp"
#include "Platform.hpp" // b779: platformEnterFullscreen -- must fire before initscr
#include "Ascent.hpp"   // crown_ascent_v2: the --ascent dev warp

// Dev artifact-test kit (batch 140): --guardian / --depth drops you onto a guardian floor,
// so also arm the player for the fight and stand them right next to the forced guardian --
// no more warping in naked and hiking across the floor to find it. A depth-appropriate
// loadout (power in [floor, ceil] for the depth, random within the band for variety) fills
// every worn slot; then the player is teleported to open ground a couple tiles off the
// guardian. Dev-only: reached solely through the --guardian/--depth path.
static void devKitAndDrop(Dungeon* dungeon, bool standByGuardian) {
    PC* pc = dungeon->player;
    int depth = pc->depth;
    // Arm every worn slot with a realistic, depth-appropriate (non-artifact, non-prize) catalog
    // item -- devLoadoutPick rarity-weights the same pool real placement draws from, so the kit
    // now resembles what a player would actually carry at this depth instead of a full set of
    // top-shelf rarities (the b140 kit grabbed the strongest in-band piece per slot, which handed
    // out the warlord's crown / ring of protection / elven cloak the owner flagged as too strong).
    ItemType slots[] = { Weapon, OffHand, Ranged, Armor, Helmet, Cloak, Gloves, Boots, Amulet, Ring, Light };
    for(size_t s = 0; s < sizeof(slots) / sizeof(slots[0]); s++) {
        Item* pick = devLoadoutPick(dungeon, depth, slots[s]);
        if(!pick) continue;
        int slot = typeToEqSlot(pick->type);
        if(slot < 0) continue;
        pc->equipment[slot] = *pick;
    }
    pc->ammoByType[AMMO_ARROW] = 40; // so a bow-slot pick is actually usable
    pc->ammoByType[AMMO_BOLT]  = 30;
    // The fire gate ('r') checks the AGGREGATE pc->ammo, not the per-type array the sidebar shows;
    // the b140 kit set only the per-type counts, so ranged fire claimed "out of ammunition" with a
    // full quiver on display. Keep the running total in sync with what we just handed out.
    pc->ammo = pc->ammoByType[AMMO_ARROW] + pc->ammoByType[AMMO_BOLT];
    pc->gold += 800;                 // enough to exercise Henrick's shop too
    recomputePlayerSpeed(pc);
    // Stand the player a couple tiles off the forced guardian (the prize carrier, else any).
    if(standByGuardian) {
        Monster* g = NULL;
        for(int i = 0; i < dungeon->numMons; i++) {
            Monster& m = dungeon->monsters[i];
            if(m.dead || m.artifactKind == AK_NONE || m.artifactKind == AK_DUMMY) continue;
            if(m.guardItemIdx >= 0) { g = &m; break; }
            if(!g) g = &m;
        }
        if(g) {
            int br = -1, bc = -1;
            // b695 (owner round-57): Meta Knight gets a wider berth. b692 has him STAND until the
            // player closes to MK_ENGAGE_DIST, and a warp that lands two tiles off him satisfies
            // that before the entrance has finished playing -- so the one behaviour a --guardian
            // run exists to exercise could never be seen from one. The drop starts outside his
            // engage ring instead, leaving the approach to be walked.
            // ...and it must still land INSIDE the arena, or the entrance never plays and the
            // duel doesn't start at all -- the drop is meant to open the fight, not park the
            // player in the corridor outside it.
            bool mk = g->artifactKind == AK_METAKNIGHT;
            int minRad = mk ? MK_ENGAGE_DIST + 1 : 2;
            for(int rad = minRad; rad <= 7 && br < 0; rad++)
                for(int i = g->row - rad; i <= g->row + rad && br < 0; i++)
                    for(int j = g->col - rad; j <= g->col + rad && br < 0; j++) {
                        if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                        if(dungeon->map[i][j].hardness != 0 || dungeon->map[i][j].entity) continue;
                        if(max(abs(i - g->row), abs(j - g->col)) < minRad) continue;
                        if(mk && dungeon->mkArenaR0 >= 0 && !mkArenaHoldsAt(*dungeon, i, j)) continue;
                        br = i; bc = j;
                    }
            if(br >= 0) {
                dungeon->map[pc->row][pc->col].entity = NULL;
                pc->row = br; pc->col = bc;
                dungeon->map[br][bc].entity = pc;
                pc->currentRoom = roomIndexOf(*dungeon, br, bc);
                updateVisible(dungeon);
                debugLogEvent("DEV kit-and-drop: player at (%d,%d), %d tiles off %s",
                              br, bc, max(abs(br - g->row), abs(bc - g->col)),
                              cleanName(g->name).c_str());
            }
        }
    }
    debugLogEvent("DEV loadout: depth %d (rarity-weighted, prize loot excluded), ammo %d, gold %d",
                  depth, pc->ammo, pc->gold);
}

// CLI flags -> a ready-to-play Dungeon. (Folded in from the deleted DungeonWriter.cpp,
// whose .rlg327 terrain serializer was a course-assignment relic; SaveState.cpp is the
// real persistence now.) NB: ncurses already owns the screen here, so no printf.
static Dungeon* setupGame(int argc, char* argv[]) {
    (void) argc;
    Dungeon* dungeon = new Dungeon(); // new, not malloc: Dungeon owns std::vector members
    int numMons = 0;
    bool loadState = false; // -l: restore the most recent whole-game save (see SaveState)
    int forceDepth = 0;         // --depth N: dev warp -- start on floor N instead of 1
    int forceAscent = -1;       // --ascent [N]: dev warp into the climb (-1 = off, 0 = threshold)
    // --guardian / --artifact NAME...: dev -- force each named guardian's artifact. Multiple
    // names land on consecutive floors (gary tablecloth hotpot -> floors 5,6,7); "any"/"*" = random.
    std::vector<std::string> forceGuardians;
    for(int i = 1; argv[i]; i++) {
        if(!strcmp(argv[i], "--nummon")) {
            if(argv[i + 1]) { numMons = atoi(argv[++i]); numMons = clamp(numMons, 1, 100); }
        } else if(!strcmp(argv[i], "-d") || !strcmp(argv[i], "--debug")) {
            debugSetEnabled(true); // open a per-session debug log (see DebugLog)
        } else if(!strcmp(argv[i], "-l") || !strcmp(argv[i], "--load-state")) {
            loadState = true; // resolved below, after the catalogs are built
        } else if(!strcmp(argv[i], "--guardian") || !strcmp(argv[i], "--artifact")) {
            // Consume every following token up to the next flag: each names a guardian/artifact.
            while(argv[i + 1] && argv[i + 1][0] != '-') forceGuardians.push_back(argv[++i]);
        } else if(!strcmp(argv[i], "--depth") || !strcmp(argv[i], "--start-depth")) {
            if(argv[i + 1]) forceDepth = atoi(argv[++i]);
        } else if(!strcmp(argv[i], "--seed")) { // b555: reproducible dungeon from a fixed seed
            if(argv[i + 1]) setWorldSeed(strtoul(argv[++i], NULL, 10));
        } else if(!strcmp(argv[i], "--ascent")) { // crown_ascent_v2 DEV: jump to the climb.
            // Bare --ascent = the threshold antechamber; --ascent N = climb layer N (9..1),
            // every layer above it treated as already climbed. Resolved below, post-warp.
            forceAscent = 0; // 0 = threshold
            if(argv[i + 1] && argv[i + 1][0] != '-') forceAscent = clamp(atoi(argv[++i]), 1, MAX_DEPTH);
        }
    }
    // b833: save states are a testing tool, so -l answers only alongside -d (the in-game p/n keys
    // are gated the same way). Resolved here, after the loop, because the flags come in any order.
    if(!debugRequested()) {
        loadState = false;
    }
    debugInit(); // no-op unless -d was passed
    // b774: initSound ran before the log existed, and audio fails OPEN -- so a silent run and a
    // working one looked identical from in here. Its one-line verdict goes in first.
    debugLogEvent("%s", soundStatus());
    if(!numMons) numMons = DEFAULT_DUNGEON_MONS; // first dungeon floor's monster count
    generateStart(dungeon, numMons); // the run begins on dungeon level 1 (no hub anymore)
    // -l: overwrite the fresh run with the most recent whole-game save. Must happen AFTER
    // generateStart (the save stores ground items as indices into the item catalog).
    // A missing/stale save silently falls through to the fresh run (the debug log
    // carries the diagnostics).
    if(loadState) {
        char path[600];
        if(findLatestSave(path, sizeof(path)) && loadGameState(dungeon, path))
            debugLogEvent("LOAD -l restored %s at startup", path);
        else
            debugLogEvent("LOAD -l: no usable save found; starting fresh");
    }
    // Dev artifact-test warp (--guardian / --depth): drop straight onto a guardian floor
    // instead of the run-to-d4-then-reset-until-the-right-guardian dance. A named guardian
    // defaults the warp to the shallowest artifact floor; g_force* tell planFloorArtifact to
    // spawn ONLY that artifact, ONLY there. Skipped when -l restored a real save.
    if(!loadState && (!forceGuardians.empty() || forceDepth > 0)) {
        // Base floor: --depth if given, else the shallowest artifact floor. Named guardians never
        // spawn above ARTIFACT_MIN_DEPTH, so a forced set is nudged down to floor 5 at minimum.
        int base = forceDepth > 0 ? forceDepth : ARTIFACT_MIN_DEPTH;
        if(!forceGuardians.empty() && base < ARTIFACT_MIN_DEPTH) base = ARTIFACT_MIN_DEPTH;
        base = clamp(base, 1, MAX_DEPTH);
        // Lay the named guardians onto consecutive floors from `base`; anything past floor 9 is dropped.
        for(size_t k = 0; k < forceGuardians.size(); k++) {
            int dd = base + (int) k;
            if(dd > MAX_DEPTH) break; // ignore extra guardians beyond the deepest floor
            g_forceArtifactByDepth[dd] = forceGuardians[k];
            g_forceArtifactActive = true;
        }
        for(int dd = dungeon->player->depth + 1; dd <= base; dd++)
            changeDepth(dungeon, dd, true);
        debugLogEvent("DEV warp to depth %d (%zu guardian%s forced)", base,
                      forceGuardians.size(), forceGuardians.size() == 1 ? "" : "s");
        devKitAndDrop(dungeon, !forceGuardians.empty()); // arm the player + stand them by the guardian
    }
    // crown_ascent_v2 DEV (--ascent [N]): walk the whole descent as cleared, arm the player,
    // and step straight into the threshold -- or on down the climb to layer N, every layer
    // above N counted as already conquered (its clear latch spent). Skipped under -l.
    if(!loadState && forceAscent >= 0) {
        for(int dd = dungeon->player->depth + 1; dd <= MAX_DEPTH; dd++)
            changeDepth(dungeon, dd, true);
        devKitAndDrop(dungeon, false); // arm the player for an endgame fight
        // depth 9 counted as cleared: silence its bodies so the latch can't re-fire oddly
        for(int i = 0; i < dungeon->numMons; i++)
            if(!dungeon->monsters[i].dead) {
                dungeon->map[dungeon->monsters[i].row][dungeon->monsters[i].col].entity = NULL;
                dungeon->monsters[i].dead = 1;
                dungeon->deadMons++;
            }
        dungeon->levelCleared[MAX_DEPTH] = true;
        ascentEnterThreshold(dungeon);
        if(forceAscent >= 1) {
            ascentEnterClimb(dungeon); // layer 9
            for(int layer = MAX_DEPTH; layer > forceAscent; layer--) {
                dungeon->levelCleared[layer] = true; // counted as climbed
                ascentClimbTo(dungeon, layer - 1);
            }
        }
        debugLogEvent("DEV --ascent warp: %s",
                      forceAscent == 0 ? "the threshold antechamber" : "the climb");
    }
    return dungeon;
}

int main(int argc, char *argv[]) {
    setlocale(LC_ALL, ""); // UTF-8 item text (e.g. the daisho's "niten ichi-ryū") renders intact
    platformEnterFullscreen(); // b779 (owner): open fullscreen -- before initscr, which sizes off the tty
    initscr();
#ifdef _WIN32
    // b773: a fresh Windows console is 120x30. The board alone is COLS(150) wide with the
    // status line under it at MESSAGE_ROW(30), so a double-clicked game.exe would open on a
    // wrapped, unreadable map and say nothing about why. PDCurses' wincon resize_term drives
    // the REAL console buffer, so ask for the size the game is drawn at. A refusal (a window
    // the user has pinned smaller, or a screen that cannot hold it) is not fatal -- the game
    // runs on, wrapped, exactly as it does on a too-small Unix terminal today.
    // The CELL-GRID resize stays Windows only, deliberately: on Unix the terminal belongs
    // to the user's shell, and a program that redefines its rows x cols out from under them
    // is a nuisance, not a convenience. (b779's fullscreen-at-launch is the WINDOW STATE,
    // owner-asked on both OSes, and lives in platformEnterFullscreen above initscr.)
    //
    // The size is read with getmaxyx, NOT the curses globals: MapComponents.hpp's
    // `#define COLS 150` reaches this file, so a bare COLS here is the map width, not the
    // terminal's -- `COLS < 150` would be `150 < 150`, false forever. Render.cpp dodges the
    // same collision the same way.
    //
    // b774 -- ...but COLS is the MAP's width, and the map is not the whole screen. The sidebar
    // is drawn to the right of it and its longest line runs past column 150, so asking for
    // exactly COLS pinned the screen one column too narrow and the overflow wrapped onto the
    // map's left border (see SCREEN_MIN_COLS). Ask for the width the UI is really drawn at,
    // and if the console cannot give it, step down to the map's own width rather than leaving
    // the player on the 120-column default -- a partial fix beats no fix.
    int termRows, termCols; getmaxyx(stdscr, termRows, termCols);
    if(termCols < SCREEN_MIN_COLS || termRows < SCREEN_MIN_ROWS) {
        int wantRows = termRows > SCREEN_MIN_ROWS ? termRows : SCREEN_MIN_ROWS;
        int wantCols = termCols > SCREEN_MIN_COLS ? termCols : SCREEN_MIN_COLS;
        if(resize_term(wantRows, wantCols) == ERR && termCols < COLS)
            resize_term(wantRows, COLS);
    }
#endif
    start_color(); init_pair(COLOR_RED, COLOR_RED, COLOR_BLACK); init_pair(COLOR_GREEN, COLOR_GREEN, COLOR_BLACK);
    init_pair(COLOR_BLUE, COLOR_BLUE, COLOR_BLACK); init_pair(COLOR_CYAN, COLOR_CYAN, COLOR_BLACK);
    init_pair(COLOR_YELLOW, COLOR_YELLOW, COLOR_BLACK); init_pair(COLOR_MAGENTA, COLOR_MAGENTA, COLOR_BLACK);
    init_pair(COLOR_BLACK, COLOR_WHITE, COLOR_BLACK); init_pair(COLOR_WHITE, COLOR_WHITE, COLOR_BLACK);
    // Orange for the 'l' vision-range tint: redefine a spare color slot if the terminal
    // allows it, otherwise fall back to yellow so the pair is always valid.
    if(can_change_color() && COLORS > ORANGE_COLOR_IDX) {
        init_color(ORANGE_COLOR_IDX, 1000, 550, 0);
        init_pair(ORANGE_PAIR, ORANGE_COLOR_IDX, COLOR_BLACK);
    } else {
        init_pair(ORANGE_PAIR, COLOR_YELLOW, COLOR_BLACK);
    }
    // Gray for the restless shades, same fallback strategy (white if colors are fixed).
    if(can_change_color() && COLORS > GRAY_COLOR_IDX) {
        init_color(GRAY_COLOR_IDX, 500, 500, 500);
        init_pair(GRAY_PAIR, GRAY_COLOR_IDX, COLOR_BLACK);
    } else {
        init_pair(GRAY_PAIR, COLOR_WHITE, COLOR_BLACK);
    }
    // Pink for prize-band gear (batch 205, owner); magenta if colors are fixed.
    if(can_change_color() && COLORS > PINK_COLOR_IDX) {
        init_color(PINK_COLOR_IDX, 1000, 450, 700);
        init_pair(PINK_PAIR, PINK_COLOR_IDX, COLOR_BLACK);
    } else {
        init_pair(PINK_PAIR, COLOR_MAGENTA, COLOR_BLACK);
    }
    raw(); keypad(stdscr, TRUE); noecho();
    // Batch 236 (owner, with screenshot): the terminal's hardware cursor sat as an
    // insert-style block beside every animation glyph and targeting '*' -- wherever the
    // last draw left it. Nothing in the game takes visible typed input, so the cursor
    // is hidden for the whole session (curs_set(0); endwin() restores the terminal's own).
    curs_set(0);
    initSound();
    bool skipIntro = false;
    for(int i = 1; i < argc; i++) {
        if(!strcmp(argv[i], "--skip-intro")) skipIntro = true;
    }
    if(!skipIntro && showStartScreen() == 'q') {
        endwin();
        return 0;
    }
    Dungeon* dungeon = setupGame(argc, argv);
    runGame(*dungeon);
    endwin();
    freeMemory(*dungeon);
    delete dungeon;
    return 0;
}