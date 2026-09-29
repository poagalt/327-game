#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#include <string.h>
// Before the game headers, deliberately: MapComponents.hpp's `#define COLS 150` would rewrite
// curses' own `extern int COLS` if curses came second. (b774 -- the screen-size line below.)
#include <ncurses.h>
#include "Platform.hpp"

#include "DebugLog.hpp"
#include "Sound.hpp"     // b775: soundWearLine() -- the pool's dropped/stolen tally at close
#include "Entities.hpp"
#include "Items.hpp"
#include "GameConstants.hpp"

// Build-time commit, injected by the Makefile (-DGIT_COMMIT). Falls back if built by hand.
#ifndef GIT_COMMIT
#define GIT_COMMIT "unknown"
#endif

static FILE* g_dbg = NULL;
static bool  g_on  = false;
static int   g_lastMapDepth = -1; // so the same level isn't re-dumped on every revisit turn

void debugSetEnabled(bool on) { g_on = on; }
bool debugEnabled() { return g_on && g_dbg; }
bool debugRequested() { return g_on; }

// Decodes a monster trait bitmask into a readable string (e.g. "SMART TELE").
static void traitsStr(int t, char* buf, size_t n) {
    snprintf(buf, n, "%s%s%s%s%s%s%s%s%s%s%s%s%s%s%s",
        (t & INTELLIGENCE) ? "SMART " : "",
        (t & TELEPATHY)    ? "TELE "  : "",
        (t & TUNNELING)    ? "TUNNEL ": "",
        (t & ERRATIC)      ? "ERRATIC ":"",
        (t & ARCHER)       ? "ARCHER ": "",
        (t & VENOMOUS)     ? "VENOM " : "",
        (t & REFLEX)       ? "REFLEX ": "",
        (t & SPECTRAL)     ? "SPECTRAL ": "",
        (t & CORROSIVE)    ? "CORROSIVE ": "",
        (t & VOLATILE)     ? "VOLATILE ": "",
        (t & PACK)         ? "PACK "  : "",
        (t & ASSASSIN)     ? "ASSASSIN ": "",
        (t & SKITTISH)     ? "SKITTISH ": "",
        (t & FRENZY)       ? "FRENZY ": "",
        t == 0 ? "(none)" : "");
}

void debugInit() {
    if(!g_on) return;
    time_t now = time(NULL);
    char dir[400], path[512];
    // Debug logs live in a dedicated "logs" folder alongside the project (one level above the
    // assignment code dir). Create it on first use; mkdir failing because it already exists is fine.
    // b773: the folder comes from Platform, never a hand-built $HOME path. b774: and it is
    // platformDocumentsDir(), not platformHomeDir() + "/Documents" -- on a Windows box with
    // OneDrive's folder redirection those are two DIFFERENT places, and the logs were landing
    // in the one the owner does not have the game in.
    snprintf(dir, sizeof(dir), "%s/327game/logs", platformDocumentsDir());
    platformMakeDirs(dir);
    // (long long) not (long): `long` is 32 bits on Windows, so a time_t cast to it is a
    // narrowing conversion that happens to still fit -- until 2038. The name is a timestamp;
    // let it be one.
    snprintf(path, sizeof(path), "%s/debug_%lld.log", dir, (long long) now);
    g_dbg = fopen(path, "w");
    if(!g_dbg) { g_on = false; return; }
    atexit(debugClose); // many exit paths call exit() directly; close+flush no matter what
    fprintf(g_dbg, "================ 327 DUNGEON DEBUG LOG ================\n");
    fprintf(g_dbg, "build commit : %s\n", GIT_COMMIT);
    fprintf(g_dbg, "session start: %s", ctime(&now)); // ctime ends with '\n'
    fprintf(g_dbg, "map size     : %d rows x %d cols (playable 1..%d / 1..%d)\n",
        ROWS, COLS, MAX_USE_ROW, MAX_USE_COL);
    // b774: the SCREEN, which is not the map. Anything the sidebar paints past the screen's
    // last column WRAPS onto column 0 of the next row -- the map's left border -- so a screen
    // narrower than SCREEN_MIN_COLS shows up as stray glyphs in the frame rather than as
    // anything that reads like a size problem. Record what the run actually got.
    {
        int sr, sc; getmaxyx(stdscr, sr, sc);
        fprintf(g_dbg, "screen size  : %d rows x %d cols (want >= %d x %d)%s\n",
            sr, sc, SCREEN_MIN_ROWS, SCREEN_MIN_COLS,
            (sr < SCREEN_MIN_ROWS || sc < SCREEN_MIN_COLS) ? "  ** TOO SMALL: text will wrap **" : "");
    }
    fprintf(g_dbg, "note         : levels are dumped once on entry (the run lives on depths 1..9).\n");
    fprintf(g_dbg, "======================================================\n\n");
    fflush(g_dbg);
}

// Structured, data-oriented dump of one dungeon layer. Rather than a human-oriented glyph
// map, this serializes the same fields DungeonWriter::writeDungeon does -- the player
// position, the full per-tile hardness grid, the room rectangles, and the stair coordinates
// -- as text. From this a reader can reconstruct the exact terrain (every tile's hardness:
// 00 = floor/corridor, ff = immutable border, 01..fe = diggable rock) and overall structure
// (room bounds + where the up/down stairs sit) of the floor, which a glyph picture can't
// convey. Dumped once per stint on a floor; the safe hub (depth 0) is never logged.
void debugLogLevelMap(const Dungeon& d) {
    if(!debugEnabled()) return;
    int depth = d.player->depth;
    if(depth < 1) return;            // never log the safe hub
    if(depth == g_lastMapDepth) return; // already dumped this stint on this floor
    g_lastMapDepth = depth;

    fprintf(g_dbg, "================ LEVEL %d STRUCTURE (entry) ================\n", depth);
    fprintf(g_dbg, "grid    : %d rows x %d cols   player @ (r%d,c%d)\n",
        ROWS, COLS, d.player->row, d.player->col);
    fprintf(g_dbg, "rooms   : %d   monsters: %d\n", d.numRooms, d.numMons);

    // Overall structure: each room's origin, size, and bounds.
    for(int i = 0; i < d.numRooms; i++) {
        const Room& rm = d.rooms[i];
        fprintf(g_dbg, "  room[%2d] origin(r%d,c%d) size %dx%d  rows %d..%d cols %d..%d\n",
            i, rm.startPos.row, rm.startPos.col, rm.numRows, rm.numCols,
            rm.startPos.row, rm.endPos.row, rm.startPos.col, rm.endPos.col);
    }

    // Overall structure: stair coordinates in row-major order (this is the order the 1:1
    // arrivalStairOrdinal indexing uses, so it doubles as the stair-ordinal table).
    fprintf(g_dbg, "  up-stairs  :");
    for(int i = 0; i < ROWS; i++) for(int j = 0; j < COLS; j++)
        if(d.map[i][j].type == '<') fprintf(g_dbg, " (r%d,c%d)", i, j);
    fprintf(g_dbg, "\n  down-stairs:");
    for(int i = 0; i < ROWS; i++) for(int j = 0; j < COLS; j++)
        if(d.map[i][j].type == '>') fprintf(g_dbg, " (r%d,c%d)", i, j);
    fprintf(g_dbg, "\n");

    // Per-tile data: the full hardness grid, two hex digits per cell, one map row per line --
    // the exact byte grid the renderer reads (hardness as uint8_t).
    fprintf(g_dbg, "hardness grid (hex, %d cells/row; 00=floor ff=border):\n", COLS);
    for(int i = 0; i < ROWS; i++) {
        char line[COLS * 2 + 2];
        int n = 0;
        for(int j = 0; j < COLS; j++)
            n += snprintf(line + n, 3, "%02x", (unsigned) (uint8_t) d.map[i][j].hardness);
        fprintf(g_dbg, "%s\n", line);
    }
    fprintf(g_dbg, "\n");
    fflush(g_dbg);
}

void debugLogTurn(const Dungeon& d, int turn, const char* action) {
    if(!debugEnabled()) return;
    const PC* pc = d.player;
    if(pc->depth < 1) return; // safe layer is not logged

    fprintf(g_dbg, "---- turn %d | depth %d | action: %s ----\n", turn, pc->depth,
        action ? action : "(none)");

    // melee / ranged / defense / accuracy totals (mirrors the sidebar math)
    int melee = pc->damage.avg(), ranged = 0, def = 0, acc = 0;
    int eqWgt = 0, carryWgt = 0;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc->equipment[i].type == NONE) continue;
        int dmg = pc->equipment[i].damage.avg();
        if(i != RANGED_SLOT) melee += dmg;
        // mirror the sidebar/combat math: melee-only gear never boosts a shot
        if(i == RANGED_SLOT || itemBoostsRanged(pc->equipment[i])) ranged += dmg;
        def += pc->equipment[i].defense.avg();
        acc += pc->equipment[i].accuracy.avg();
        eqWgt += pc->equipment[i].weight.get_base();
    }
    for(int i = 0; i < pc->itemCt; i++) carryWgt += pc->inventory[i].weight.get_base();
    fprintf(g_dbg, "PLAYER  pos(%d,%d) HP %d/%d speed %d vision %d gold %d kills %d evade %d%%\n",
        pc->row, pc->col, pc->HP, pc->maxHP, pc->speed, pc->visionDist, pc->gold, pc->kills,
        playerEvasionPct(*pc));
    fprintf(g_dbg, "        melee %d  ranged %d  def +%d  acc +%d  ammo[arrow %d bolt %d active %d]\n",
        melee, ranged, def, acc, pc->ammoByType[AMMO_ARROW], pc->ammoByType[AMMO_BOLT],
        pc->activeAmmo); // b245: the retired stone slot no longer clutters the dump
    fprintf(g_dbg, "        wgt[eq %d carry %d]  status[poison %d smoke %d haste %d fly %d stun %d chug %d slow %d shards %d]\n",
        eqWgt, carryWgt, pc->poisonTurns, pc->smokeTurns, pc->hasteTurns, pc->flying,
        pc->stunned, pc->chugging, pc->slowedTurns, pc->jewelShards);
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(pc->equipment[i].type != NONE)
            fprintf(g_dbg, "        equip[%-8s] %s\n", eqSlotToString(i).c_str(),
                cleanName(pc->equipment[i].name).c_str());
    for(int i = 0; i < pc->itemCt; i++)
        fprintf(g_dbg, "        pack[%d] %s\n", i, cleanName(pc->inventory[i].name).c_str());

    // every monster on the level (alive and dead), with stats and decoded traits
    for(int i = 0; i < d.numMons; i++) {
        const Monster& m = d.monsters[i];
        char tb[64]; traitsStr(m.traits, tb, sizeof(tb));
        fprintf(g_dbg, "MON[%2d] %c %-22s pos(%d,%d) HP %d speed %d dmg(%s) %s%s%s%s%s%s\n",
            i, m.symbol, cleanName(m.name).c_str(), m.row, m.col, m.HP, m.speed,
            m.damage.text().c_str(), tb,
            m.isBoss ? "[BOSS] " : "",
            m.artifactKind == AK_DUMMY ? "[COPY] " : m.artifactKind != AK_NONE ? "[GUARDIAN] " : "",
            m.disguised ? "[DISGUISED] " : "", m.pinned ? "[PINNED] " : "",
            m.dead ? "[DEAD]" : "");
    }
    fprintf(g_dbg, "\n");
    fflush(g_dbg);
}

// Free-form event line, interleaved with the per-turn snapshots so combat, pickups,
// deaths, dodges, and level-generation stats appear in the order they happened. Indented
// with a bullet so it stands out from the "---- turn ----" headers. No-op without -d.
void debugLogEvent(const char* fmt, ...) {
    if(!debugEnabled()) return;
    fprintf(g_dbg, "  * ");
    va_list ap; va_start(ap, fmt);
    vfprintf(g_dbg, fmt, ap);
    va_end(ap);
    fputc('\n', g_dbg);
    fflush(g_dbg);
}

void debugClose() {
    if(!g_dbg) { return; }
    // b775: the audio pool's wear, written here rather than from an atexit of its own -- this
    // close is itself an atexit registered by debugInit, so anything registered EARLIER in
    // main would run after it and find the file shut. "A sound got cut off" is now a number
    // in the log rather than something only the owner's ear knows.
    fprintf(g_dbg, "* %s\n", soundWearLine());
    fprintf(g_dbg, "==== session end ====\n");
    fclose(g_dbg); g_dbg = NULL;
}
