// THE ASCENT's turn-loop half (branch crown_ascent_v2): everything the climb VOICES or
// ANIMATES -- the threshold antechamber's inscription and its counterclockwise rite, the
// cleared-layer wall-stair beat, the collapse ending, and the bestiary's six bespoke verbs
// (AscentData.cpp holds the rows; DungeonGenerator.cpp builds the floors). Wired into
// runGame at three seams: ascentMonsterAct (monster branch, before the guardian blocks),
// ascentThresholdWalkTick / ascentTurnTick (player postlude), ascentOnKill (killEntity).
//
// Bespoke-state convention: every per-monster mechanic rides the long-serialized
// guardState / guardState2 / guardAimR / guardAimC scratch -- no new Monster fields, so
// the b226/b584 both-ctors class cannot fire and the save format only grows Dungeon-side.
// Special blows resolve through pokemonBlow (the one shield/bubble/death-save funnel).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ncurses.h>

#include "DungeonGenerator.hpp"
#include "GeneralUtil.hpp"
#include "Items.hpp"
#include "GameConstants.hpp"
#include "MonsterAI.hpp"
#include "Render.hpp"
#include "Sound.hpp"
#include "DebugLog.hpp"
#include "TurnInternal.hpp"
#include "Ascent.hpp"

// --- the Grief Echo's charge: one stolen blow, one drinker, a one-action window ---------
static int g_echoRoll = 0;     // the last player blow's final roll (0 = nothing stored)
static int g_echoTurn = -1000; // totalPlayerTurns when it was struck; drinkable while
                               // totalPlayerTurns - g_echoTurn <= 1 (the monster window
                               // between that action and the player's next)

void ascentEchoRecord(Dungeon* d, int dmg) {
    if(d->ascentPhase != ASCENT_CLIMB || dmg <= 0) return;
    g_echoRoll = dmg;
    g_echoTurn = d->totalPlayerTurns;
}

// =============================== THE THRESHOLD ==========================================

void thresholdInscription(Dungeon* d) {
    // the bump asks first -- reading is a choice, not a collision
    move(MESSAGE_ROW, 0);
    clrtobot();
    printw("There is writing carved into the stone. Read it? (y or Enter; any other key steps back)");
    refresh();
    int c = gameGetch();
    if(!isYesKey(c)) { clearMessage(); drawDungeon(*d, 1); return; }
    setMessage("There is a message inscribed in the stone in uneven scrawl, as if the writer were in a hurry");
    messageWaitMore();
    // the scrawl itself: BOLD RED, painted direct -- the message API carries no attributes
    // (the playerDeath idiom: clrtobot, attron, own keypress)
    move(MESSAGE_ROW, 0);
    clrtobot();
    attron(COLOR_PAIR(COLOR_RED) | A_BOLD);
    printw("\"The way up is too dangerous I cannot go I cannot stay I am trapped... . . . ...\"");
    attroff(COLOR_PAIR(COLOR_RED) | A_BOLD);
    move(STATUS_ROW, 0);
    printw("(press a key)");
    refresh();
    flushinp();
    gameGetch();
    d->thresholdRead = true;
    if(!d->thresholdStair) {
        setMessage("You see a crack in the stone above the message - you pull on it, and the wall swings away silently to reveal a staircase up.");
        messageWaitMore();
        thresholdRevealStair(d);
        updateVisible(d);
        drawDungeon(*d, 1);
        playSound(SFX_MAGIC);
        int r0, c0, r1, c1;
        thresholdRect(&r0, &c0, &r1, &c1);
        int sr = (r0 + r1) / 2, sc = c1 + 1;
        for(int b = 0; b < 3; b++) { // the revealed way blinks (the mkEntrance idiom)
            drawDungeon(*d, 1);
            napms(110);
            attron(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
            mvaddch(sr, sc, '<');
            attroff(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
            refresh();
            napms(150);
        }
        setMessageColor(COLOR_RED, "A sense of evil stronger than anything you've felt before is oozing from what lies ahead...");
        debugLogEvent("ASCENT inscription read -- the wall swung away");
    } else {
        clearMessage();
        drawDungeon(*d, 1);
    }
}

// The border ring of the antechamber's floor, counterclockwise from the tile at the
// message's foot (east-middle): up the east edge, west along the north, down the west,
// east along the south, and up to the start again. 2*(H+W)-4 = 46 tiles.
static void thresholdRing(int ring[][2], int* n) {
    int r0, c0, r1, c1;
    thresholdRect(&r0, &c0, &r1, &c1);
    int mid = (r0 + r1) / 2, k = 0;
    for(int i = mid; i > r0; i--) { ring[k][0] = i;  ring[k][1] = c1; k++; }
    for(int j = c1; j > c0; j--) { ring[k][0] = r0; ring[k][1] = j;  k++; }
    for(int i = r0; i < r1; i++) { ring[k][0] = i;  ring[k][1] = c0; k++; }
    for(int j = c0; j < c1; j++) { ring[k][0] = r1; ring[k][1] = j;  k++; }
    for(int i = r1; i > mid; i--) { ring[k][0] = i;  ring[k][1] = c1; k++; }
    *n = k;
}

// The rite: walk the whole border counterclockwise, starting at the message's foot,
// without a step off the path (waiting in place neither advances nor breaks it).
// thresholdWalkIdx = ring steps completed; the payout closes the circle exactly once.
void ascentThresholdWalkTick(Dungeon* d, int preR, int preC) {
    if(d->thresholdSecretDone) return;
    PC* pc = d->player;
    if(pc->row == preR && pc->col == preC) return;
    int ring[64][2], n = 0;
    thresholdRing(ring, &n);
    int expect = d->thresholdWalkIdx % n;
    if(d->thresholdWalkIdx > 0 && pc->row == ring[expect][0] && pc->col == ring[expect][1]) {
        d->thresholdWalkIdx++;
        if(d->thresholdWalkIdx >= n + 1) {
            d->thresholdSecretDone = true;
            d->thresholdWalkIdx = 0;
            pc->HP = pc->maxHP;
            playSound(SFX_HEAL);
            setMessageColor(COLOR_GREEN, "You feel a miraculous rush of energy");
            debugLogEvent("ASCENT the counterclockwise rite paid out (full heal)");
        }
    } else if(pc->row == ring[0][0] && pc->col == ring[0][1]) {
        d->thresholdWalkIdx = 1; // standing at the message's foot: the rite begins
    } else {
        d->thresholdWalkIdx = 0; // a step off the path; the stone forgets
    }
}

// =============================== THE CLIMB ==============================================

void ascentLayerCleared(Dungeon* d) {
    if(ascentSpawnWallStair(d)) {
        updateVisible(d);
        drawDungeon(*d, 1);
        playSound(SFX_DIG);
    }
    setMessageColor(COLOR_CYAN, "The wall gives way to another staircase. Onward, warrior; another step towards freedom.");
}

// --- the Wallwright's ledger ------------------------------------------------------------

// Drop wall slot i: the stone sighs back into the floor glyph it rose from. Compacts by
// swapping the last slot in (safe for the downward-iterating callers).
static void ascWallCrumbleAt(Dungeon* d, int i) {
    int r = d->ascWallR[i], c = d->ascWallC[i];
    if(r >= 1 && r <= MAX_USE_ROW && c >= 1 && c <= MAX_USE_COL
       && d->map[r][c].hardness > 0 && d->map[r][c].hardness < BORDER_HARDNESS) {
        d->map[r][c].hardness = 0;
        d->map[r][c].type = d->ascWallWas[i];
    }
    int last = d->ascWallCt - 1;
    d->ascWallR[i] = d->ascWallR[last]; d->ascWallC[i] = d->ascWallC[last];
    d->ascWallTtl[i] = d->ascWallTtl[last]; d->ascWallOwner[i] = d->ascWallOwner[last];
    d->ascWallWas[i] = d->ascWallWas[last];
    d->ascWallCt--;
}

// The mason's segment: the nearest corridor MOUTH to the player (a '#' cell touching room
// floor) within a short reach, extended up to 3 cells along the corridor's own run. The
// anchor + axis/dir/len ride guardAim + guardState2 (1 + axis*100 + dir*10 + len).
static bool wrightPickSegment(Dungeon* d, Monster* mon) {
    PC* pc = d->player;
    int br = -1, bc = -1, best = 99;
    for(int i = 1; i <= MAX_USE_ROW; i++)
        for(int j = 1; j <= MAX_USE_COL; j++) {
            if(d->map[i][j].type != '#' || d->map[i][j].hardness != 0) continue;
            if(d->map[i][j].entity || d->map[i][j].item) continue;
            int dist = max(abs(i - pc->row), abs(j - pc->col));
            if(dist < 1 || dist > 8) continue;
            bool mouth = false;
            for(int k = 0; k < 4 && !mouth; k++) {
                int rr = i + (k == 0 ? -1 : k == 1 ? 1 : 0);
                int cc = j + (k == 2 ? -1 : k == 3 ? 1 : 0);
                if(rr >= 1 && rr <= MAX_USE_ROW && cc >= 1 && cc <= MAX_USE_COL
                   && d->map[rr][cc].type == '.' && d->map[rr][cc].hardness == 0) mouth = true;
            }
            if(!mouth) continue;
            if(dist < best) { best = dist; br = i; bc = j; }
        }
    if(br < 0) return false;
    // extend along whichever axis continues as corridor, away from the room it mouths
    int axis = 0, dir = 0, len = 1; // axis 0 = cols (east/west), 1 = rows
    for(int a = 0; a < 2 && len == 1; a++)
        for(int s = 0; s < 2 && len == 1; s++) {
            int dr = a == 1 ? (s == 0 ? -1 : 1) : 0;
            int dc = a == 0 ? (s == 0 ? -1 : 1) : 0;
            int rr = br + dr, cc = bc + dc;
            if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
            if(d->map[rr][cc].type != '#' || d->map[rr][cc].hardness != 0) continue;
            axis = a; dir = s;
            len = 2;
            int r2 = rr + dr, c2 = cc + dc;
            if(r2 >= 1 && r2 <= MAX_USE_ROW && c2 >= 1 && c2 <= MAX_USE_COL
               && d->map[r2][c2].type == '#' && d->map[r2][c2].hardness == 0) len = 3;
        }
    mon->guardAimR = br;
    mon->guardAimC = bc;
    mon->guardState2 = 1 + axis * 100 + dir * 10 + len;
    return true;
}

// Decode the mason's marked cells from the anchor + encoding.
static void wrightDeriveCells(const Monster* mon, int cells[][2], int* n) {
    *n = 0;
    if(mon->guardAimR < 0 || mon->guardState2 <= 0) return;
    int v = mon->guardState2 - 1;
    int axis = v / 100, dir = (v % 100) / 10, len = v % 10;
    int dr = axis == 1 ? (dir == 0 ? -1 : 1) : 0;
    int dc = axis == 0 ? (dir == 0 ? -1 : 1) : 0;
    for(int k = 0; k < len && k < 3; k++) {
        cells[*n][0] = mon->guardAimR + dr * k;
        cells[*n][1] = mon->guardAimC + dc * k;
        (*n)++;
    }
}

static void bullDir(int enc, int* dr, int* dc) {
    *dr = enc == 1 ? -1 : enc == 2 ? 1 : 0;
    *dc = enc == 3 ? -1 : enc == 4 ? 1 : 0;
}

// The bestiary's bespoke verbs, resolved as a guardian special would be: return true and
// the caller re-enqueues the monster -- the whole action went to the verb.
bool ascentMonsterAct(Dungeon* d, Monster* mon) {
    PC* pc = d->player;
    int kind = ascentKindOf(*mon);
    if(kind == ASC_NONE) return false;
    int myIdx = (int) (mon - d->monsters);
    bool adj = max(abs(mon->row - pc->row), abs(mon->col - pc->col)) <= 1;

    if(kind == ASC_LEECH) {
        // b797 (owner round-76): the latch is the NOTICE now -- very long sight, and the
        // moment it sees the lamp the circle pulls in to a quarter, at any range, until it
        // DIES (ascentOnKill and the dead-check in ascentTurnTick are the only releases).
        // A second leech waits its turn: one throat at the flame at a time.
        if(pc->wickLeechIdx < 0 && mon->aware && monsterSeesPlayer(*mon, *d)) {
            pc->wickLeechIdx = myIdx;
            recomputeVision(pc);
            updateVisible(d);
            drawDungeon(*d, 1);
            playSound(SFX_FREEZE);
            sameTurnGate();
            setMessageColor(COLOR_BLUE,
                "somewhere out in the dark, something pale begins to drink at your light -- the circle pulls in TIGHT.");
            debugLogEvent("ASCENT leech %d latched from afar (vision cut to 1/%d)", myIdx, ASC_LEECH_LIGHT_DIV);
            return true; // fastening on is its whole action
        }
        return false; // latched or not, it otherwise hunts like anything else
    }

    if(kind == ASC_HAUNT) {
        // b797 (owner round-76): the wall-burster. It generates INSIDE a rock seam beside a
        // corridor (populateAscentMonsters relocates it; invisible=1, guardState 0 = buried)
        // and does nothing at all until footsteps pass ASC_HAUNT_TRIGGER close -- then the
        // wall is not a wall anymore. The burst is its whole action; from then on it is an
        // ordinary body. All state rides saved fields (row/col in rock, invisible, guardState).
        // b826 (owner round-80 #12): it no longer waits for the player to walk past the ONE seam
        // generation happened to pick -- that made the ambush a property of the map rather than
        // of the monster, and it is why the owner could see it coming. It counts down its own
        // patience (guardState2, seeded at burial), and when that runs out it takes whatever
        // wall the player is standing next to AT THAT MOMENT: the body moves through the stone
        // to that cell and bursts out of it. The seam it generated in is now only somewhere to
        // wait -- and the deadlock guard in ascentTurnTick still opens THAT one, so it must stay
        // a real, corridor-adjacent seam.
        if(mon->guardState == 0) {
            if(mon->guardState2 > 0) { mon->guardState2--; }
            if(mon->guardState2 <= 0) {
                int cr = -1, cc = -1, seen = 0;
                for(int dr = -1; dr <= 1; dr++) {
                    for(int dc = -1; dc <= 1; dc++) {
                        if(dr == 0 && dc == 0) continue;
                        int rr = pc->row + dr, ccx = pc->col + dc;
                        if(rr < 1 || rr > MAX_USE_ROW || ccx < 1 || ccx > MAX_USE_COL) continue;
                        if(d->map[rr][ccx].hardness <= 0
                           || d->map[rr][ccx].hardness >= BORDER_HARDNESS) continue; // diggable rock only
                        if(d->map[rr][ccx].entity) continue; // another haunt already has this one
                        // Reservoir pick, so it is not always the same corner of the ring.
                        if(generateValue(0, seen) == 0) { cr = rr; cc = ccx; }
                        seen++;
                    }
                }
                if(cr >= 0) {
                    d->map[mon->row][mon->col].entity = NULL; // out of the seam it waited in...
                    mon->row = cr; mon->col = cc;             // ...and into the wall at your elbow
                    d->map[cr][cc].entity = (Entity*) mon;
                    mon->guardState = 1;
                    mon->invisible = 0;
                    mon->aware = true;
                    d->map[cr][cc].hardness = 0;
                    d->map[cr][cc].type = '#';
                    refreshDistanceMaps(d);
                    updateVisible(d);
                    drawDungeon(*d, 1);
                    playSound(SFX_DIG);
                    sameTurnGate();
                    setMessageDramatic(COLOR_RED, "the wall beside you BURSTS -- something was folded into the seam!");
                    debugLogEvent("ASCENT seam haunt %d took the wall at (%d,%d) beside the player", myIdx, cr, cc);
                }
            }
            return true; // buried (or just burst): the action is spent either way
        }
        return false;
    }

    if(kind == ASC_ECHO) {
        if(adj && mon->aware && g_echoRoll > 0 && d->totalPlayerTurns - g_echoTurn <= 1) {
            int stolen = g_echoRoll;
            g_echoRoll = 0;
            StatRange od = mon->damage;
            mon->damage = StatRange(stolen, 0);
            int base = calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon));
            mon->damage = od;
            int landed = pokemonBlow(d, mon, base, false, false);
            drawDungeon(*d, 1);
            playSound(landed < 0 ? SFX_DODGE : SFX_HURT);
            sameTurnGate();
            if(landed < 0)
                setMessage("the echo spends your stolen blow wide -- it whistles past.");
            else
                setMessageColor(COLOR_RED, "the echo drinks the sound of your blow -- your own violence comes back for %d! (%d/%d HP)",
                                landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
            debugLogEvent("ASCENT echo returned a stolen blow (raw %d, landed %d)", stolen, landed);
            return true;
        }
        return false;
    }

    if(kind == ASC_WRIGHT) {
        if(!mon->aware) return false;
        if(mon->guardState < 0) { // the pour: dust settles into stone
            int cells[3][2], nc = 0, rose = 0;
            wrightDeriveCells(mon, cells, &nc);
            for(int k = 0; k < nc; k++) {
                int r = cells[k][0], c = cells[k][1];
                if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) continue;
                if(d->map[r][c].hardness != 0 || d->map[r][c].entity || d->map[r][c].item) continue;
                if(d->map[r][c].type != '.' && d->map[r][c].type != '#') continue; // stairs + gold spared
                if(r == pc->row && c == pc->col) continue; // standing on the dust spoils the pour
                if(d->ascWallCt >= ASC_WALL_MAX) ascWallCrumbleAt(d, 0); // the oldest stone yields
                int s = d->ascWallCt++;
                d->ascWallR[s] = r; d->ascWallC[s] = c;
                d->ascWallTtl[s] = ASC_WALL_TTL;
                d->ascWallOwner[s] = myIdx;
                d->ascWallWas[s] = d->map[r][c].type;
                d->map[r][c].type = ' ';
                d->map[r][c].hardness = 60; // diggable stone: a pick or the Maw still opens it
                rose++;
            }
            mon->guardState = 0;
            mon->guardState2 = 0;
            mon->guardAimR = mon->guardAimC = -1;
            if(rose > 0) {
                refreshDistanceMaps(d);
                updateVisible(d);
                drawDungeon(*d, 1);
                playSound(SFX_DIG);
                sameTurnGate();
                setMessageColor(COLOR_WHITE, "stone rises where the way out was.");
                debugLogEvent("ASCENT wallwright %d poured %d cell(s)", myIdx, rose);
            }
            return true;
        }
        mon->guardState++;
        if(mon->guardState >= ASC_WRIGHT_EVERY && monsterSeesPlayer(*mon, *d)) {
            if(wrightPickSegment(d, mon)) {
                mon->guardState = -1; // the pour lands on its next action; the marks pulse
                playSound(SFX_NOTICE);
                sameTurnGate();
                setMessageColor(COLOR_WHITE, "the mason drags its trowel through the air -- dust settles by the door.");
                debugLogEvent("ASCENT wallwright %d marked (%d,%d) enc %d", myIdx, mon->guardAimR, mon->guardAimC, mon->guardState2);
                return true;
            }
            mon->guardState = 0; // nothing worth walling from here; it advances instead
        }
        return false;
    }

    if(kind == ASC_BULL) {
        if(!mon->aware) return false;
        if(mon->guardState == 1) { // the charge, down the painted lane to the first thing
            int dr = 0, dc = 0;
            bullDir(mon->guardState2, &dr, &dc);
            int r = mon->row, c = mon->col, steps = 0;
            Entity* hit = NULL;
            while(steps < ASC_BULL_LANE) {
                int rr = r + dr, cc = c + dc;
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) break;
                if(d->map[rr][cc].hardness != 0) break;
                if(d->map[rr][cc].entity) { hit = d->map[rr][cc].entity; break; }
                r = rr; c = cc; steps++;
            }
            d->map[mon->row][mon->col].entity = NULL; // it ends where the lane ended
            mon->row = r; mon->col = c;
            d->map[r][c].entity = mon;
            mon->guardState = 0;
            mon->guardState2 = 0;
            mon->guardAimR = mon->guardAimC = -1;
            if(hit == (Entity*) pc) {
                StatRange od = mon->damage;
                mon->damage = StatRange(od.roll() * ASC_BULL_CHARGE_PCT / 100, 0);
                int base = calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon));
                mon->damage = od;
                int landed = pokemonBlow(d, mon, base, false, false);
                if(landed >= 0) { // the shove: on down the lane, as far as the floor allows
                    for(int s = 0; s < 2; s++) {
                        int rr = pc->row + dr, cc = pc->col + dc;
                        if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) break;
                        if(d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity) break;
                        d->map[pc->row][pc->col].entity = NULL;
                        pc->row = rr; pc->col = cc;
                        d->map[rr][cc].entity = pc;
                    }
                    updateVisible(d);
                }
                drawDungeon(*d, 1);
                playSound(landed < 0 ? SFX_DODGE : SFX_SHIELDBREAK);
                sameTurnGate();
                if(landed < 0)
                    setMessage("you throw yourself aside -- the bull thunders through the space you held!");
                else
                    setMessageColor(COLOR_RED, "stone hooves take the floor from you -- the charge lands for %d! (%d/%d HP)",
                                    landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
                debugLogEvent("ASCENT bull charge %s (%d)", landed < 0 ? "dodged" : "connected", landed);
            } else {
                staggerMonster(mon, STAGGER_TURNS, "the whiffed charge");
                drawDungeon(*d, 1);
                sameTurnGate();
                setMessageColor(COLOR_CYAN, "the bull ruins itself against the doorframe -- it reels.");
                debugLogEvent("ASCENT bull charge whiffed");
            }
            return true;
        }
        if(monsterSeesPlayer(*mon, *d) && mon->aware) { // eyeing a lane
            int dr = 0, dc = 0, dist = 0;
            if(mon->row == pc->row) { dc = pc->col > mon->col ? 1 : -1; dist = abs(pc->col - mon->col); }
            else if(mon->col == pc->col) { dr = pc->row > mon->row ? 1 : -1; dist = abs(pc->row - mon->row); }
            if((dr || dc) && dist >= 2 && dist <= ASC_BULL_LANE) {
                bool laneClear = true;
                int r = mon->row, c = mon->col;
                for(int s = 1; s < dist && laneClear; s++) {
                    r += dr; c += dc;
                    if(d->map[r][c].hardness != 0
                       || (d->map[r][c].entity && d->map[r][c].entity != (Entity*) pc)) laneClear = false;
                }
                if(laneClear) {
                    mon->guardState = 1;
                    mon->guardState2 = dr < 0 ? 1 : dr > 0 ? 2 : dc < 0 ? 3 : 4;
                    mon->guardAimR = mon->row; mon->guardAimC = mon->col; // lane anchor (render)
                    playSound(SFX_NOTICE);
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "the bull lowers its head -- the corridor is suddenly a chute.");
                    debugLogEvent("ASCENT bull painting a lane (%+d,%+d)", dr, dc);
                    return true;
                }
            }
        }
        return false;
    }

    if(kind == ASC_ANATHEMA) {
        mon->speed = max(6, (int) pc->speed); // lockstep: it moves when you move (the heel-pace idiom)
        if(!mon->aware) return false;
        if(mon->guardState2 == 1) { // the counted slam lands
            mon->guardState2 = 0;
            int ar = mon->guardAimR, ac = mon->guardAimC;
            mon->guardAimR = mon->guardAimC = -1;
            bool inCross = ar >= 0 && pc->flying == 0 // an erupting floor cannot reach the air (the Sturm rule)
                && ((pc->row == ar && abs(pc->col - ac) <= 1) || (pc->col == ac && abs(pc->row - ar) <= 1));
            if(inCross) {
                StatRange od = mon->damage;
                mon->damage = StatRange(ASC_ANATHEMA_SLAM_LO, ASC_ANATHEMA_SLAM_HI - ASC_ANATHEMA_SLAM_LO);
                int base = calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon));
                mon->damage = od;
                // the floor itself erupts: no shield arc, no dodge roll -- the telegraphed
                // beat was the answer, and it belonged to your feet
                int landed = pokemonBlow(d, mon, base, true, true);
                drawDungeon(*d, 1);
                playSound(SFX_SHIELDBREAK);
                sameTurnGate();
                setMessageColor(COLOR_RED, "the slam arrives -- the flagstones ERUPT beneath you for %d! (%d/%d HP)",
                                landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
                debugLogEvent("ASCENT anathema slam landed (%d)", landed);
            } else {
                drawDungeon(*d, 1);
                playSound(SFX_DIG);
                sameTurnGate();
                setMessage("the slam splits empty stone -- you were already elsewhere.");
                debugLogEvent("ASCENT anathema slam whiffed");
            }
            return true;
        }
        mon->guardState++;
        if(mon->guardState >= ASC_ANATHEMA_SLAM_EVERY && monsterSeesPlayer(*mon, *d)
           && d->player->flying == 0) { // no counting a slam at the empty air either
            mon->guardState = 0;
            mon->guardState2 = 1;
            mon->guardAimR = pc->row;
            mon->guardAimC = pc->col;
            playSound(SFX_NOTICE);
            sameTurnGate();
            setMessageColor(COLOR_RED, "the anathema raises both fists -- the stones beneath you flare.");
            debugLogEvent("ASCENT anathema counting a slam at (%d,%d)", pc->row, pc->col);
            return true;
        }
        return false;
    }

    // ---- b816 (owner round-79 #6): the five returning descent elites get their verbs --------
    // b797 brought them up the stairs with ascent-tier stats and nothing to DO. A body that only
    // hits hard is a stat stick, and b765 retired five of those for exactly that reason. Each of
    // these rides the guardState/guardState2/guardAim scratch -- no new Monster fields.

    if(kind == ASC_LICH) {
        // THE COURT ANSWERS. "The ascent parts around her like a court" -- so it does. Every
        // ASC_LICH_COURT_EVERY of her actions one of the layer's OWN dead stands up beside her,
        // in plain sight, which is the opposite of the restless clock's out-of-view rise and the
        // whole reason raiseShade takes a place now. Killing her way through the room is what
        // feeds her; leaving her for last means facing everything you already killed.
        if(!mon->aware || !monsterSeesPlayer(*mon, *d)) return false;
        mon->guardState++;
        if(mon->guardState < ASC_LICH_COURT_EVERY) return false;
        mon->guardState = 0;
        if(!raiseShade(d, mon->row, mon->col)) return false; // no room at her side: fight on
        drawDungeon(*d, 1);
        playSound(SFX_FREEZE);
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA,
            "the Queen lifts one hand and something you already killed stands up at her side.");
        debugLogEvent("ASCENT lich queen %d called a courtier", myIdx);
        return true; // the call IS her action
    }

    if(kind == ASC_BANE) {
        // THE WHIP OF FIRE. "It goes around, over, and through any guard you raise" -- a lash
        // down a straight line out to ASC_BANE_WHIP_RANGE that answers no shield arc and no
        // dodge roll (the telegraph-free reach IS the threat), and DRAGS the player one tile in
        // toward it. Backing off a corner is not an answer to this one; killing it is.
        if(!mon->aware || adj) return false; // in arm's reach it simply swings like anything else
        int dr = pc->row - mon->row, dc = pc->col - mon->col;
        int dist = max(abs(dr), abs(dc));
        bool aligned = (dr == 0 || dc == 0 || abs(dr) == abs(dc));
        if(!aligned || dist > ASC_BANE_WHIP_RANGE || !monsterSeesPlayer(*mon, *d)) return false;
        mon->guardState++;
        if(mon->guardState < ASC_BANE_WHIP_EVERY) return false;
        mon->guardState = 0;
        // the lane must be clear stone-wise; a body in the way eats nothing, the lash just fails
        int sr = (dr > 0) - (dr < 0), sc = (dc > 0) - (dc < 0);
        for(int k = 1; k < dist; k++) {
            int rr = mon->row + sr * k, cc = mon->col + sc * k;
            if(d->map[rr][cc].hardness != 0) return false;
        }
        StatRange od = mon->damage;
        mon->damage = StatRange(od.get_base() * ASC_BANE_WHIP_PCT / 100,
                                od.get_spread() * ASC_BANE_WHIP_PCT / 100);
        int base = calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon));
        mon->damage = od;
        int landed = pokemonBlow(d, mon, base, true, true); // no arc, no dodge: it goes AROUND
        // ...and hauls you in one tile, if the tile toward it is free
        int nr = pc->row - sr, nc = pc->col - sc;
        if(pc->HP > 0 && dist > 1 && nr >= 1 && nr <= MAX_USE_ROW && nc >= 1 && nc <= MAX_USE_COL
           && d->map[nr][nc].hardness == 0 && !d->map[nr][nc].entity) {
            d->map[pc->row][pc->col].entity = NULL;
            pc->row = nr; pc->col = nc;
            d->map[nr][nc].entity = pc;
            updateVisible(d);
        }
        drawDungeon(*d, 1);
        playSound(SFX_HURT);
        sameTurnGate();
        setMessageColor(COLOR_RED,
            "the whip of fire comes around your guard for %d and HAULS you in! (%d/%d HP)",
            landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
        debugLogEvent("ASCENT durin's bane %d whipped from %d tiles (%d dmg)", myIdx, dist, landed);
        return true;
    }

    if(kind == ASC_TITAN) {
        // THE VERDICT. The club goes up on one action and comes down on the next, on the tile it
        // was aimed at and everything touching it -- the Anathema's telegraph grammar, because a
        // beat that belongs to your feet should always read the same way. Sidestep and the floor
        // takes it. (guardState counts, guardState2 = the club is up, guardAim = where.)
        if(!mon->aware) return false;
        if(mon->guardState2 == 1) {
            mon->guardState2 = 0;
            int ar = mon->guardAimR, ac = mon->guardAimC;
            mon->guardAimR = mon->guardAimC = -1;
            bool caught = ar >= 0 && pc->flying == 0
                          && max(abs(pc->row - ar), abs(pc->col - ac)) <= 1;
            if(caught) {
                StatRange od = mon->damage;
                mon->damage = StatRange(od.get_base() * ASC_TITAN_SLAM_PCT / 100,
                                        od.get_spread() * ASC_TITAN_SLAM_PCT / 100);
                int base = calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon));
                mon->damage = od;
                int landed = pokemonBlow(d, mon, base, true, true);
                drawDungeon(*d, 1);
                playSound(SFX_SHIELDBREAK);
                sameTurnGate();
                setMessageColor(COLOR_RED, "the verdict comes down for %d -- braced steel was a suggestion. (%d/%d HP)",
                                landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
                debugLogEvent("ASCENT titan %d verdict landed (%d)", myIdx, landed);
            } else {
                drawDungeon(*d, 1);
                playSound(SFX_DIG);
                sameTurnGate();
                setMessage("the club splits the flagstones where you were standing.");
                debugLogEvent("ASCENT titan %d verdict whiffed", myIdx);
            }
            return true;
        }
        mon->guardState++;
        if(mon->guardState >= ASC_TITAN_SLAM_EVERY && monsterSeesPlayer(*mon, *d)
           && pc->flying == 0) {
            mon->guardState = 0;
            mon->guardState2 = 1;
            mon->guardAimR = pc->row;
            mon->guardAimC = pc->col;
            playSound(SFX_NOTICE);
            sameTurnGate();
            setMessageColor(COLOR_YELLOW, "the titan takes the club in both hands and raises it over you.");
            debugLogEvent("ASCENT titan %d raised the club at (%d,%d)", myIdx, pc->row, pc->col);
            return true;
        }
        return false;
    }

    if(kind == ASC_CPP) {
        // THE OPTIMIZER. "It finished compiling" -- and it keeps compiling. Every wound it takes
        // links a faster pass: +ASC_CPP_OPT_SPEED to its pace per stack, ASC_CPP_OPT_MAX stacks,
        // read off the HP it has lost rather than tracked separately (spawnHP is already saved,
        // so this survives a reload for free and no counter can drift out of step with the
        // wound). A long fight with this thing is a losing race; open hard or disengage.
        int lost = mon->spawnHP > 0 ? (mon->spawnHP - mon->HP) : 0;
        int want = mon->spawnHP > 0 ? clamp(lost * ASC_CPP_OPT_MAX / max(1, mon->spawnHP / 2),
                                            0, ASC_CPP_OPT_MAX) : 0;
        if(want > mon->guardState) {
            mon->guardState = want;
            mon->speed = mon->speed + ASC_CPP_OPT_SPEED;
            if(mon->aware && monsterSeesPlayer(*mon, *d)) {
                sameTurnGate();
                setMessageColor(COLOR_CYAN, "the program relinks around the wound and comes on FASTER.");
            }
            debugLogEvent("ASCENT c++ program %d optimized to stack %d (speed %d)",
                          myIdx, mon->guardState, (int) mon->speed);
        }
        return false; // it never spends an action on this -- it just gets better at spending them
    }

    if(kind == ASC_WILLIS) {
        // DIE HARD. Handled at death (ascentOnKill); nothing to do on his own beat. He is
        // deliberately trait-plain otherwise: the surprise IS the mechanic.
        return false;
    }

    return false; // every other species is trait composition -- the ordinary engine's business
}

// Telegraph cells for every pending ascent verb, rebuilt from live monster state each tick
// (render-only -- a save/load can never strand a stale warning).
static void ascentRebuildMarks(Dungeon* d) {
    d->ascMarkCt = 0;
    if(d->ascentPhase != ASCENT_CLIMB) return;
    for(int i = 0; i < d->numMons && d->ascMarkCt < ASC_MARK_MAX - 5; i++) {
        Monster& m = d->monsters[i];
        if(m.dead) continue;
        int kind = ascentKindOf(m);
        if(kind == ASC_WRIGHT && m.guardState < 0) {
            int cells[3][2], nc = 0;
            wrightDeriveCells(&m, cells, &nc);
            for(int k = 0; k < nc && d->ascMarkCt < ASC_MARK_MAX; k++) {
                d->ascMarkR[d->ascMarkCt] = cells[k][0];
                d->ascMarkC[d->ascMarkCt] = cells[k][1];
                d->ascMarkCt++;
            }
        } else if(kind == ASC_BULL && m.guardState == 1) {
            int dr = 0, dc = 0;
            bullDir(m.guardState2, &dr, &dc);
            int r = m.row, c = m.col;
            for(int s = 0; s < ASC_BULL_LANE && d->ascMarkCt < ASC_MARK_MAX; s++) {
                r += dr; c += dc;
                if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) break;
                if(d->map[r][c].hardness != 0) break;
                d->ascMarkR[d->ascMarkCt] = r;
                d->ascMarkC[d->ascMarkCt] = c;
                d->ascMarkCt++;
            }
        } else if(kind == ASC_ANATHEMA && m.guardState2 == 1 && m.guardAimR >= 0) {
            static const int cross[5][2] = { {0,0}, {-1,0}, {1,0}, {0,-1}, {0,1} };
            for(int k = 0; k < 5 && d->ascMarkCt < ASC_MARK_MAX; k++) {
                int r = m.guardAimR + cross[k][0], c = m.guardAimC + cross[k][1];
                if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) continue;
                d->ascMarkR[d->ascMarkCt] = r;
                d->ascMarkC[d->ascMarkCt] = c;
                d->ascMarkCt++;
            }
        } else if(kind == ASC_TITAN && m.guardState2 == 1 && m.guardAimR >= 0) {
            // b816: the raised club's whole 3x3. A telegraph with no marked ground is a
            // telegraph the player cannot answer (b790's lesson), and the Anathema's cross
            // is the wrong footprint for a club -- this one catches the diagonals too.
            for(int dr = -1; dr <= 1; dr++) {
                for(int dc = -1; dc <= 1 && d->ascMarkCt < ASC_MARK_MAX; dc++) {
                    int r = m.guardAimR + dr, c = m.guardAimC + dc;
                    if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) continue;
                    d->ascMarkR[d->ascMarkCt] = r;
                    d->ascMarkC[d->ascMarkCt] = c;
                    d->ascMarkCt++;
                }
            }
        }
    }
}

// Per-player-action climb upkeep (the postlude's seam).
void ascentTurnTick(Dungeon* d) {
    PC* pc = d->player;
    if(!d->ascNote.empty()) { // a death rider's line (killEntity is curses-silent)
        setMessageColor(COLOR_MAGENTA, "%s", d->ascNote.c_str());
        d->ascNote = "";
    }
    bool crumbled = false; // masonry stands only so long
    for(int i = d->ascWallCt - 1; i >= 0; i--) {
        if(--d->ascWallTtl[i] > 0) continue;
        ascWallCrumbleAt(d, i);
        crumbled = true;
    }
    if(crumbled) {
        refreshDistanceMaps(d);
        updateVisible(d);
        setMessagePassive("[old stone sighs back into rubble]");
    }
    // b816: DIE HARD is settled HERE, not in the death hook. Guardians.cpp:1312 states the rule
    // this walked into: killEntity's callers null the dead monster's map cell right after it
    // returns, so a body that stood back up inside the hook would be alive and OFF the entity
    // grid -- walkable through, invisible to EntityHere, a stale cell for everything else. The
    // hook only records the debt (guardState2 == 2); the postlude pays it, by which point every
    // caller has finished writing. Same shape as d->ascNote above: killEntity is silent, the
    // tick voices and enacts. He rises where he fell if that tile is free, else beside it.
    for(int i = 0; i < d->numMons; i++) {
        Monster& w = d->monsters[i];
        if(!w.dead || ascentKindOf(w) != ASC_WILLIS || w.guardState2 != 2) { continue; }
        int rr = -1, cc = -1;
        if(!d->map[w.row][w.col].entity && d->map[w.row][w.col].hardness == 0) { rr = w.row; cc = w.col; }
        for(int rad = 1; rad <= 3 && rr < 0; rad++) {
            for(int r = w.row - rad; r <= w.row + rad && rr < 0; r++) {
                for(int c = w.col - rad; c <= w.col + rad && rr < 0; c++) {
                    if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) { continue; }
                    if(d->map[r][c].hardness != 0 || d->map[r][c].entity) { continue; }
                    rr = r; cc = c;
                }
            }
        }
        if(rr < 0) { continue; } // nowhere to stand this action -- he waits; the debt stands
        w.guardState2 = 1;       // spent: he only ever gets up once
        w.dead = 0;
        d->deadMons--;
        w.row = rr; w.col = cc;
        w.HP = max(1, (w.spawnHP > 0 ? w.spawnHP : 1) * ASC_WILLIS_REVIVE_PCT / 100);
        w.aware = true;
        w.frozen = 0;
        w.dazzled = 0;
        w.invisible = 0;
        w.chargeStunned = false;
        w.lastAttackTurn = -1;
        d->map[rr][cc].entity = &w;
        if(g_events) {
            Event ev;
            ev.entity = &w;
            ev.turn = g_nowTurn + TURN_BASE / max(1, (int) w.speed);
            ev.nextLoc = d->map[rr][cc];
            enqueue(g_events, ev);
        }
        updateVisible(d);
        playSound(SFX_NOTICE);
        sameTurnGate();
        setMessageColor(COLOR_RED,
            "he coughs, rolls onto one elbow, and gets back up. \"Yippee ki-yay.\"");
        debugLogEvent("ASCENT bruce willis got back up at (%d,%d) with %d HP", rr, cc, w.HP);
    }
    if(pc->wickLeechIdx >= 0) { // b797: only a DEAD (or invalid) leech lets the light back
        bool holds = pc->wickLeechIdx < d->numMons
                     && !d->monsters[pc->wickLeechIdx].dead
                     && ascentKindOf(d->monsters[pc->wickLeechIdx]) == ASC_LEECH;
        if(!holds) {
            pc->wickLeechIdx = -1;
            recomputeVision(pc);
            updateVisible(d);
        }
    }
    // b797: a buried Seam Haunt must never DEADLOCK the clear -- the stair waits on every
    // live body, and a haunt whose corridor the player never walks is unfindable. The
    // moment it is the only thing left breathing, the seam gives it up and it comes looking.
    {
        bool otherAlive = false;
        for(int i = 0; i < d->numMons && !otherAlive; i++) {
            const Monster& m = d->monsters[i];
            if(m.dead || m.friendly) continue;
            if(ascentKindOf(m) == ASC_HAUNT && m.guardState == 0) continue; // still buried
            otherAlive = true;
        }
        if(!otherAlive) {
            int burst = 0;
            for(int i = 0; i < d->numMons; i++) {
                Monster& m = d->monsters[i];
                if(m.dead || ascentKindOf(m) != ASC_HAUNT || m.guardState != 0) continue;
                m.guardState = 1;
                m.invisible = 0;
                m.aware = true;
                d->map[m.row][m.col].hardness = 0;
                d->map[m.row][m.col].type = '#';
                burst++;
            }
            if(burst > 0) {
                refreshDistanceMaps(d);
                updateVisible(d);
                playSound(SFX_DIG);
                setMessageDramatic(COLOR_RED, "the layer has gone quiet -- and somewhere, a wall stops pretending.");
                debugLogEvent("ASCENT %d buried haunt(s) burst on their own (last things alive)", burst);
            }
        }
    }
    ascentRebuildMarks(d);
}

// Death riders (called from killEntity, which stays curses-silent: notes voice next tick).
void ascentOnKill(Dungeon* d, Monster* dead) {
    int kind = ascentKindOf(*dead);
    int idx = (int) (dead - d->monsters);
    if(kind == ASC_LEECH && d->player->wickLeechIdx == idx) {
        d->player->wickLeechIdx = -1;
        recomputeVision(d->player);
        d->ascNote = "the pale thing bursts -- the circle of light breathes back out.";
    }
    // b797 (owner round-76): on the climb the Buldak's bowl cannot drop (no loot, ever), so
    // the scald-lock's ONLY water was the next layer's stairs -- a whole layer fought with
    // two armor slots forcibly empty. The cook's own death dries the spice instead.
    if(dead->artifactKind == AK_BULDAK
       && (d->player->scaldLocked || d->player->pcBurnTurns > 0)) {
        d->player->scaldLocked = 0;
        d->player->pcBurnTurns = 0;
        d->ascNote = "with the cook gone the spice dries to nothing -- you shake it off and dress.";
        debugLogEvent("ASCENT buldak fell -- scald-lock lifted (no bowl on the climb)");
    }
    // b816 (owner round-79 #6): DIE HARD. He gets up. Once, at ASC_WILLIS_REVIVE_PCT of the HP
    // he rose with -- and only once, which guardState2 remembers (a saved field, so a reload
    // cannot hand the second wind back). No new species, no new spawn: the same body stands up
    // where it fell, so the layer's clear latch simply has not fired yet. Deliberately with no
    // tell beforehand; the surprise IS the mechanic, and it costs a player who walked away
    // early exactly what walking away early should cost.
    if(kind == ASC_WILLIS && dead->guardState2 == 0 && !dead->isShade) {
        dead->guardState2 = 2; // OWED a rise; ascentTurnTick performs it (see there for why)
        debugLogEvent("ASCENT bruce willis is owed a second wind at (%d,%d)", dead->row, dead->col);
    }
    if(kind == ASC_WRIGHT) {
        int fell = 0;
        for(int i = d->ascWallCt - 1; i >= 0; i--)
            if(d->ascWallOwner[i] == idx) { ascWallCrumbleAt(d, i); fell++; }
        if(fell > 0) {
            refreshDistanceMaps(d);
            d->ascNote = "the wright falls -- its masonry sighs back into rubble.";
            debugLogEvent("ASCENT wallwright %d fell; %d wall(s) crumbled", idx, fell);
        }
    }
    if(kind == ASC_LAMENT && dead->guardState2 > 0) {
        int p = dead->guardState2 - 1;
        if(p >= 0 && p < d->numMons) {
            Monster& w = d->monsters[p];
            if(!w.dead && ascentKindOf(w) == ASC_LAMENT && w.guardState == 0) {
                w.guardState = 1; // widowed, forever
                w.speed += ASC_WIDOW_SPEED_BONUS;
                StatRange od = w.damage;
                od.set_base(od.get_base() + max(1, (int) od.avg() * ASC_WIDOW_DMG_PCT / 100));
                w.damage = od;
                w.traits |= SPECTRAL;
                w.aware = true;
                d->ascNote = "a keening rises -- the survivor comes on faster than grief should allow.";
                debugLogEvent("ASCENT lament %d widowed (partner %d fell)", p, idx);
            }
        }
    }
}

// =============================== THE COLLAPSE ===========================================

// 8-connected BFS over open floor from the escape stair, for the sprint.
static void collapseFlood(const Dungeon* d, int sr, int sc, int dist[ROWS][COLS]) {
    static int q[ROWS * COLS][2];
    for(int i = 0; i < ROWS; i++)
        for(int j = 0; j < COLS; j++) dist[i][j] = 1 << 20;
    int qh = 0, qt = 0;
    dist[sr][sc] = 0;
    q[qt][0] = sr; q[qt][1] = sc; qt++;
    while(qh < qt) {
        int r = q[qh][0], c = q[qh][1];
        qh++;
        for(int dr = -1; dr <= 1; dr++)
            for(int dc = -1; dc <= 1; dc++) {
                if(!dr && !dc) continue;
                int rr = r + dr, cc = c + dc;
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if(d->map[rr][cc].hardness != 0) continue;
                if(dist[rr][cc] <= dist[r][c] + 1) continue;
                dist[rr][cc] = dist[r][c] + 1;
                q[qt][0] = rr; q[qt][1] = cc; qt++;
            }
    }
}

// Layer 1 cleared: the labyrinth has nothing left to hold itself with. The whole ending
// runs here -- the triumph lines, the collapse flashing, the scripted sprint (input is the
// game's own hands throughout), the desert, THE END. The caller returns out of runGame;
// Main's endwin/cleanup takes it from there.
void ascentVictory(Dungeon* d) {
    PC* pc = d->player;
    flushinp();
    std::string weapon = "your fists";
    if(pc->equipment[WEAPON_SLOT].type != NONE)
        weapon = "your " + cleanName(pc->equipment[WEAPON_SLOT].name);
    playSound(SFX_WIN);
    setMessageDramatic(COLOR_YELLOW, "The dungeon groans in fury as you raise %s in triumph.", weapon.c_str());
    setMessageDramatic(COLOR_YELLOW, "The whole layer shakes as the labyrinth begins to fall apart, the malice that held it together cleansed.");
    // the way out opens somewhere the player can see (never underfoot)
    int sr = -1, sc = -1;
    {
        int cand[512][2], n = 0;
        for(int i = 1; i <= MAX_USE_ROW && n < 512; i++)
            for(int j = 1; j <= MAX_USE_COL && n < 512; j++) {
                if(i == pc->row && j == pc->col) continue;
                if(pc->visible[i][j].hardness != LIT_HARDNESS) continue;
                if(d->map[i][j].hardness != 0 || d->map[i][j].entity || d->map[i][j].item) continue;
                if(d->map[i][j].type != '.' && d->map[i][j].type != '#') continue;
                cand[n][0] = i; cand[n][1] = j; n++;
            }
        if(n > 0) {
            // b797 (owner round-76): the escape stair prefers to stand ASC_EXIT_MIN_DIST+
            // paces off -- the whole ending is the SPRINT, and a stair at the player's
            // elbow made it one step long. Close candidates still serve in a tight room.
            int far[512][2], nf = 0;
            for(int k = 0; k < n; k++)
                if(max(abs(cand[k][0] - pc->row), abs(cand[k][1] - pc->col)) >= ASC_EXIT_MIN_DIST) {
                    far[nf][0] = cand[k][0]; far[nf][1] = cand[k][1]; nf++;
                }
            int(*pick)[2] = nf > 0 ? far : cand;
            int pn = nf > 0 ? nf : n;
            int k = generateValue(0, pn - 1);
            sr = pick[k][0]; sc = pick[k][1];
        }
        else { // nothing lit but the player's own tile: the nearest open cell
            int best = 1 << 20;
            for(int i = 1; i <= MAX_USE_ROW; i++)
                for(int j = 1; j <= MAX_USE_COL; j++) {
                    if(i == pc->row && j == pc->col) continue;
                    if(d->map[i][j].hardness != 0 || d->map[i][j].entity) continue;
                    int dd = abs(i - pc->row) + abs(j - pc->col);
                    if(dd < ASC_EXIT_MIN_DIST) dd += 1000; // b797: keep the drama gap here too
                    if(dd < best) { best = dd; sr = i; sc = j; }
                }
        }
    }
    if(sr >= 0) d->map[sr][sc].type = '<';
    updateVisible(d);
    drawDungeon(*d, 1);
    setMessageDramatic(COLOR_YELLOW, "As the cavern roof starts to give way to cracks of starlight, you see a stairway open up -- you sprint for it!");
    debugLogEvent("ASCENT VICTORY -- collapse begun; escape stair at (%d,%d)", sr, sc);
    // input is frozen from here: the collapse and the sprint belong to the game
    msgSetNoGate(true);
    clearMessage();
    if(sr >= 0) {
        static int dist[ROWS][COLS];
        collapseFlood(d, sr, sc, dist);
        // b804 (owner round-77 #5): hold on the opened stair for a beat before the run starts,
        // so the eye has somewhere to have been looking when the player leaves.
        refresh();
        napms(ASC_COLLAPSE_OPEN_MS);
        int beat = 0, guard = 0;
        while(!(pc->row == sr && pc->col == sc) && guard++ < 300) {
            int br = pc->row, bc = pc->col, best = dist[pc->row][pc->col];
            for(int dr = -1; dr <= 1; dr++)
                for(int dc = -1; dc <= 1; dc++) {
                    int rr = pc->row + dr, cc = pc->col + dc;
                    if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                    if(d->map[rr][cc].hardness != 0) continue;
                    if(dist[rr][cc] < best) { best = dist[rr][cc]; br = rr; bc = cc; }
                }
            if(br == pc->row && bc == pc->col) break; // no way closer: end the sprint
            d->map[pc->row][pc->col].entity = NULL;
            pc->row = br; pc->col = bc;
            d->map[br][bc].entity = pc;
            updateVisible(d);
            drawDungeon(*d, 1);
            if((beat++ & 1) == 0) // the whole screen shudders as the roof lets go
                for(int i = 0; i < ROWS; i++)
                    mvchgat(i, 0, MAX_USE_COL + 1, A_REVERSE, COLOR_RED, NULL);
            refresh();
            napms(ASC_COLLAPSE_STEP_MS);
        }
        debugLogEvent("ASCENT VICTORY -- sprint ran %d pace%s to the stair", beat, beat == 1 ? "" : "s");
    }
    drawDungeon(*d, 1);
    refresh();
    napms(650); // a breath at the stairs, dust settling behind
    msgSetNoGate(false);
    // the desert
    // b830 (owner round-80 #14): the Henrick coda is EARNED, not the default. "Where did
    // Henrick go?" only lands as a question if the old man's obsession was ever your business
    // -- and for a run that never found the Heart, or found it and never brought it to him, it
    // reads as the game asking about a stranger. The condition is the owner's, exactly: the
    // player must have OBTAINED the Heart and reached his offer; whether they traded it or
    // told him no does not matter. heartTradeState is precisely that latch and nothing else --
    // it is 0 until heartOfTheOceanTrade runs, which only happens with the Heart in the pack or
    // around the neck at his counter, and from there it is 1 (refused, he storms off) or 2
    // (traded). A Heart expunged, dropped, sold or left lying on its floor never sets it.
    clear();
    bool metHenricksHeart = d->heartTradeState != 0;
    const char* l1 = metHenricksHeart
        ? "As you walk towards the distant lights, reveling in the open expanse of the desert"
        : "As you revel in the starlight above and the sand below, you pause and glance back at the";
    const char* l2 = metHenricksHeart
        ? "and the beautiful night sky, you wonder... where did Henrick go?"
        : "cursed labyrinth, thinking about the trials you've overcome. After a moment you smile and";
    const char* l3 = metHenricksHeart ? NULL
        : "walk away towards the distant lights, never to look back again.";
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(ROWS / 2, (COLS - (int) strlen(l1)) / 2, "%s", l1);
    mvprintw(ROWS / 2 + 2, (COLS - (int) strlen(l2)) / 2, "%s", l2);
    if(l3) mvprintw(ROWS / 2 + 4, (COLS - (int) strlen(l3)) / 2, "%s", l3);
    attroff(COLOR_PAIR(COLOR_YELLOW));
    debugLogEvent("ASCENT VICTORY -- epilogue: %s (heartTradeState %d)",
                  metHenricksHeart ? "the Henrick coda" : "the default", d->heartTradeState);
    refresh();
    // b791 (owner round-76): a timed page read at the reader's OWN pace is a page some
    // readers lose -- hold for a silent keypress instead (no visible prompt; the whole
    // screen is the two lines and nothing else, on purpose).
    flushinp();
    getch();
    clear();
    attron(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
    mvprintw(ROWS / 2, (COLS - 7) / 2, "THE END");
    attroff(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
    refresh();
    flushinp();
    getch();
    debugLogEvent("ASCENT VICTORY -- THE END (kills %d, gold %d, turns %d)",
                  pc->kills, pc->gold, d->totalPlayerTurns);
}
