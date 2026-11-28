#include <stdlib.h>
#include <limits.h>       // INT_MAX: unreachable cells in the smart-flee distance climb
#include <ncurses.h>      // COLOR_RED: the mask-stare reveal paints its warning

#include "MonsterAI.hpp"
#include "Entities.hpp"
#include "GeneralUtil.hpp"
#include "MapComponents.hpp"
#include "Items.hpp"
#include "Sound.hpp"
#include "Render.hpp" // setMessage: the smoke-dispersal notice in maskAttackReveal
#include "DebugLog.hpp" // the mask-stare reveal logs its own event line
#include "TurnInternal.hpp" // findPikachu: the ally-aggro pursuit needs the partner (b107)
#include "GameConstants.hpp"
#include "Ascent.hpp" // b797: the Grudge Sapper's dig-behind route (ascentKindOf)

// Ground lights (batch 47): a light source lying on the floor still burns where it lies.
// A monster standing in (or right at the border of) its glow can see ANYTHING inside the
// lit pool, however dim its own eyes -- so a player loitering beside a dropped lantern is
// exposed to every grub at its rim. Returns true when a ground light connects this monster
// to the player (the caller still runs the wall-occlusion ray). Lights are rare (<= one
// spawned per floor plus player drops), so the map scan is cheap.
static int groundLightConnects(const Monster& m, const Dungeon& d) {
    for(int r = 1; r <= MAX_USE_ROW; r++)
        for(int c = 1; c <= MAX_USE_COL; c++) {
            const Item* it = d.map[r][c].item;
            if(!it || it->type != Light) continue;
            int rad = it->special.get_base();
            if(rad < 1) rad = 1;
            int pd = max(abs(d.player->row - r), abs(d.player->col - c));
            int md = max(abs(m.row - r), abs(m.col - c));
            if(pd <= rad && md <= rad + 1) return 1; // player in the pool, monster touching it
        }
    return 0;
}

// True if the monster has line of sight to the player. Checks shared-room first
// (open space), then traces a Bresenham line in any of the 8 directions. Vision
// is limited to the monster's own visionRange (MONSTER_VISION_RANGE for everything
// but the artifact guardians: the lidless eye sees across the floor, the elven
// deadeye exactly as far as the player does) -- UNLESS a ground light's pool holds
// the player and this monster touches its border (then only walls can hide them).
// b373: the crimson war-cloak is a shouted challenge -- worn, every monster notices the
// player CRIMSON_NOTICE_BONUS tiles farther out than it would anyone else. Raw-name
// compare on the equip scan (no cleanName allocs -- this runs per monster per sighting
// check, the b368 per-cell-alloc lesson; catalog names carry one trailing space).
static int crimsonNoticeBonus(const PC& pc) {
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc.equipment[i].type == Cloak && pc.equipment[i].name == "Crimson war-cloak ") {
            return CRIMSON_NOTICE_BONUS;
        }
    }
    return 0;
}

static int canSeePlayer(const Monster& m, const Dungeon& d) {
    int dr = d.player->row - m.row, dc = d.player->col - m.col;
    int reach = m.visionRange + crimsonNoticeBonus(*d.player);
    // b748 (owner round-65): two of the six lights are rules about being SEEN, so they belong
    // here rather than in a per-action pass -- carrying a flame is a standing fact about how
    // visible you are, and it has to hold for an already-aware hunter too, not just for the
    // opening (b636's soft-soled boots buy only the opening, and say so).
    //
    // THE BRIGHT LANTERN: a lamp in a dark room. Its generous pool cuts both ways -- anything
    // with a clear line to the bearer picks them out as far off as the bearer could pick IT out,
    // however dim its own eyes. The player's own sight radius becomes the floor on everyone's.
    if(playerHasEquipped(*d.player, "Bright lantern") && reach < d.player->visionDist) {
        reach = d.player->visionDist;
    }
    // THE GHOSTFLAME CANDLE (the owner's own example): base vision +1 and no more -- and
    // whatever the little pool does not reach cannot find you either. A HARD bound, ahead of the
    // same-room rule below, which otherwise ignores distance entirely: stepping past the edge of
    // the candlelight is the whole mechanic, and a shared room may not undo it. Telepathy is
    // still telepathy (see the caller) -- a mind that never needed eyes is unmoved by a candle.
    if(playerHasEquipped(*d.player, "Ghostflame candle")
       && max(abs(dr), abs(dc)) > d.player->visionDist) {
        return 0;
    }
    if((abs(dr) > reach || abs(dc) > reach) && !groundLightConnects(m, d))
        return 0;

    for(int i = 0; i < d.numRooms; i++) { // same room -> always visible
        const Room& cur = d.rooms[i];
        if(m.row >= cur.startPos.row && m.row <= cur.endPos.row &&
            m.col >= cur.startPos.col && m.col <= cur.endPos.col) {
                if(d.player->row >= cur.startPos.row && d.player->row <= cur.endPos.row &&
                    d.player->col >= cur.startPos.col && d.player->col <= cur.endPos.col) {
                    return 1;
                }
        }
    }

    // Bresenham's line from monster to player (handles all 8 compass directions and
    // true diagonals).  Walk each grid cell on the path; any solid rock blocks LoS.
    int x0 = m.col, y0 = m.row, x1 = d.player->col, y1 = d.player->row;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int x = x0, y = y0;
    while(!(x == x1 && y == y1)) {
        int e2 = 2 * err;
        if(e2 >= dy) { err += dy; x += sx; }
        if(e2 <= dx) { err += dx; y += sy; }
        if(d.map[y][x].hardness != 0) return 0; // rock blocks the ray
    }
    return 1;
}

// Exported LoS check (the REFLEX lunge in TurnHandler needs the same sight rule the AI uses).
bool monsterSeesPlayer(const Monster& m, const Dungeon& d) {
    return canSeePlayer(m, d) != 0;
}

// Moves toward the player: intelligent monsters follow the precomputed distance
// map, others take a greedy step (and respect rock unless they can tunnel).
// b378 (owner: "make zomg, bfb, and moab telepathic"): the bloons ride the distance map
// too. They carried TELEPATHY all along, but the greedy step jammed them against walls --
// a logged ZOMG dithered on one cell for 57 turns, which reads as a blimp with no idea
// where you are. Mass flows downhill; it does not bump into corners.
static Cell telepathicNextCell(const Monster& m, const Dungeon& d) {
    Cell ret = d.map[m.row][m.col]; // default: stay put if no better cell found
    int** dists = (m.traits & TUNNELING) ? d.tunnelDists : d.nonTunnelDists;
    if((m.traits & INTELLIGENCE) || monsterIsBloon(m)) {
        int minCost = dists[m.row][m.col];
        for(int i = m.row - 1; i <= m.row + 1; i++) {
            for(int j = m.col - 1; j <= m.col + 1; j++) {
                // Batch 195 (owner): telepaths no longer sense the spikeweed (the b112 rule
                // quietly voided the shoes against exactly the smart monsters worth slowing) --
                // everything walks the garden and pays for it.
                // Batch 253 (owner): a smart hunter PATHS AROUND a body in its way instead of
                // queuing up behind it -- a cell held by a live hostile is no step at all, so
                // the descent (and its equal-cost coin flip) flows onto the open lane beside
                // the blocker. The player's cell stays valid (that IS the attack step), and a
                // FRIENDLY blocker stays valid too (the bump is how Pikachu gets attacked).
                Entity* e = d.map[i][j].entity;
                if(e && e != (Entity*) &m && e != (Entity*) d.player
                   && !e->dead && !((Monster*) e)->friendly) {
                    continue;
                }
                int prospect = dists[i][j];
                if(prospect < minCost || (prospect == minCost && generateValue(0, 1))) {
                    minCost = prospect;
                    ret = d.map[i][j];
                }
            }
        }
        return ret;
    } else {
        int down = d.player->row - m.row > 0;
        int right = d.player->col - m.col > 0;

        int row = m.row, col = m.col;
        if(col == d.player->col || (row != d.player->row && generateValue(0, 1))) {
            row += down ? 1 : -1;
        } else {
            col += right ? 1 : -1;
        }

        // (Batch 195: the b112 dim-telepath spike-slide is gone with the smart one above.)
        if(d.map[row][col].hardness == 0 || (m.traits & TUNNELING)) {
            return d.map[row][col];
        }
        // b792 (owner round-76, the parked Trump): a blocked sign-step used to be a FULL
        // STOP -- any wall between a dim telepath and the player parked it at full HP for
        // hundreds of turns (the owner mined a diagonal gap to a speed-15 elite and it
        // never found the opening; b378 logged the same shape on the ZOMG). The contract
        // stays: an OPEN line is still walked straight (jukeable, wrong-headed, dumb) --
        // only the step the rock refuses flows downhill on the distance map instead of
        // standing. A truly sealed-off player still reads as unreachable (all INF).
        int minCost = dists[m.row][m.col];
        Cell flow = d.map[m.row][m.col];
        for(int i = m.row - 1; i <= m.row + 1; i++) {
            for(int j = m.col - 1; j <= m.col + 1; j++) {
                Entity* e = d.map[i][j].entity;
                if(e && e != (Entity*) &m && e != (Entity*) d.player
                   && !e->dead && !((Monster*) e)->friendly) {
                    continue;
                }
                int prospect = dists[i][j];
                if(prospect < minCost || (prospect == minCost && generateValue(0, 1))) {
                    minCost = prospect;
                    flow = d.map[i][j];
                }
            }
        }
        return flow;
    }
}

// Random adjacent step. Tunneling monsters can step into rock only when canTunnel is
// set; otherwise (and for non-tunnelers) the step re-rolls until it lands on floor.
static Cell erraticNextCell(const Monster& m, const Dungeon& d, bool canTunnel) {
    int row = generateValue(clamp(m.row - 1, 1, MAX_USE_ROW), clamp(m.row + 1, 1, MAX_USE_ROW));
    int col = generateValue(clamp(m.col - 1, 1, MAX_USE_COL), clamp(m.col + 1, 1, MAX_USE_COL));
    if((m.traits & TUNNELING) && canTunnel) {
        // b795 (owner round-76): "make erratic tunneling monsters bias their tunneling
        // slightly towards the center of the map." A pure random walk through rock drifts
        // to the borders and gnaws there forever, where nothing it does is ever heard;
        // ERRATIC_CENTER_PULL_PCT of these steps aim at the map's middle instead, so the
        // wandering digger keeps crossing ground the run actually uses. Slight on purpose:
        // most steps stay drunk.
        if(generateValue(0, 99) < ERRATIC_CENTER_PULL_PCT) {
            int cr = (1 + MAX_USE_ROW) / 2, cc = (1 + MAX_USE_COL) / 2;
            row = clamp(m.row + (cr > m.row) - (cr < m.row), 1, MAX_USE_ROW);
            col = clamp(m.col + (cc > m.col) - (cc < m.col), 1, MAX_USE_COL);
        }
        return d.map[row][col];
    } else {
        while(d.map[row][col].hardness != 0) {
            row = generateValue(clamp(m.row - 1, 1, MAX_USE_ROW), clamp(m.row + 1, 1, MAX_USE_ROW));
            col = generateValue(clamp(m.col - 1, 1, MAX_USE_COL), clamp(m.col + 1, 1, MAX_USE_COL));
        }
        return d.map[row][col];
    }
}

// A smart monster that has lost sight of the player sweeps fresh ground: it gathers its
// open adjacent floor cells and, WANDER_AVOID_PCT% of the time, steps onto one it has NOT
// recently covered (tracked in its trail). Falls back to any open neighbour, or staying
// put if boxed in. This keeps hunting monsters from pacing back and forth in one spot.
static Cell wanderNextCell(const Monster& m, const Dungeon& d) {
    Cell fresh[8]; int nf = 0;
    Cell any[8];   int na = 0;
    for(int i = m.row - 1; i <= m.row + 1; i++) {
        for(int j = m.col - 1; j <= m.col + 1; j++) {
            if(i == m.row && j == m.col) continue;
            if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
            if(d.map[i][j].hardness != 0) continue; // smart wanderers keep to the floor
            any[na++] = d.map[i][j];
            if(!monsterTrailHas(m, i, j)) fresh[nf++] = d.map[i][j];
        }
    }
    if(na == 0) return d.map[m.row][m.col]; // boxed in: stay put
    if(nf > 0 && generateValue(0, 99) < WANDER_AVOID_PCT) return fresh[generateValue(0, nf - 1)];
    return any[generateValue(0, na - 1)];
}

// b326 (owner): the club of things Majora's Mask cannot fool. A shade reads the living
// straight through the illusion (the original b-era exemption); the Keeper of the Archives,
// the elven deadeye, and Sturm join it -- sight turns them aware instantly and they always
// notice a masked attack (maskAttackReveal). Shared by both mask seams in this file.
// b378: the bloon family joins -- they are mass, not eyes (they already track the FLIER,
// b323: "the bloons never lose anyone"), so a wooden mask means nothing to a zeppelin.
// b405 (owner): the lidless eye joins too -- an all-seeing eye that reads the whole floor is
// not fooled by a wooden face, so the mask no longer shutters its long-range burn (the burn
// keys off aware; the mask used to drop that and stop the heat -- the "protection" removed).
static bool monsterPiercesMask(const Monster& m) {
    return m.isShade || m.artifactKind == AK_ARCHIVES
        || m.artifactKind == AK_INFINITY || m.artifactKind == AK_STURM
        || m.artifactKind == AK_TORCH
        || monsterIsBloon(m)
        || monsterSeesInvisible(m); // b838: Mewtwo
}

// b838 (owner round-81 #5: "mewtwo should be able to see through any kind of invisibility"). A
// genetically engineered psychic regards you the way you regard an insect -- a painted face, a
// fold of ethereal cloth and a step into the wraith-world are all the same to that mind. Live and
// hostile only (a dead body sees nothing; a friendly one has nothing to see through).
bool monsterSeesInvisible(const Monster& m) {
    return m.artifactKind == AK_MEWTWO && !m.dead && !m.friendly;
}

bool monsterPlacesVeiled(const Monster& m) {
    return m.knowsVeiled || monsterSeesInvisible(m);
}

// b676 (owner round-56 #3): the club the REAPER'S SHROUD cannot blind. The Witch-King of Angmar
// is a spirit himself -- an ethereal cloak is his own country, and it hides nothing from him --
// and what he sees, every mind he holds sees: his thralls (preBentSpeed > 0, the gray husks the
// owner calls his shades) look through it with him. Only while he STANDS, and only if a live
// Witch-King is actually on the floor: his death cuts every thread (killEntity restores each
// thrall and zeroes preBentSpeed), and the shroud hides the player from this floor again.
// (Sturm shares the preBent fields but is no Nazgul -- the live-wraith test is what tells them
// apart, exactly as the gray-husk render does.)
bool monsterPiercesShroud(const Monster& m, const Dungeon& d) {
    if(m.dead || m.friendly) { return false; }
    if(m.artifactKind == AK_ONE_RING) { return true; }
    if(monsterSeesInvisible(m)) { return true; } // b838: no Nazgul, but the cloth hides nothing from Mewtwo
    if(m.preBentSpeed <= 0) { return false; }
    for(int i = 0; i < d.numMons; i++) {
        if(!d.monsters[i].dead && d.monsters[i].artifactKind == AK_ONE_RING) { return true; }
    }
    return false;
}

// b677 (owner round-56 #4): "one ring has special effect where shades do not ever come for the
// player - this is a shadow buff, never displayed to the player." A restless spirit risen from a
// cleared floor's dead will not come for whoever carries Sauron's ring -- worn or merely packed,
// there is nothing it can say about the bearer that it wants to say. It never turns aware and
// never hunts: it just mills, exactly like a foe that has lost the player. Silent by design --
// no notice, no sidebar line, no feed. (The Witch-King's bent thralls are NOT this: they are
// living minds on a leash, not risen dead, and the Ring's own guardian is dead by the time the
// player could carry it anyway.)
static bool monsterShunsRingBearer(const Monster& m, const Dungeon& d) {
    return m.isShade && d.player && playerCarriesOneRing(*d.player);
}

// b505 (owner round-39): the full compass word for a bearing given as (drow, dcol) from the
// player to the thing -- rows grow south, cols grow east. The chime's out-of-sight notice names
// it in words ("...to the Northeast!") instead of the terse N/S/E/W the sidebar radar uses.
static const char* compassWord(int dr, int dc) {
    int sr = (dr > 0) - (dr < 0), sc = (dc > 0) - (dc < 0);
    if(sr < 0 && sc < 0) { return "Northwest"; }
    if(sr < 0 && sc > 0) { return "Northeast"; }
    if(sr > 0 && sc < 0) { return "Southwest"; }
    if(sr > 0 && sc > 0) { return "Southeast"; }
    if(sr < 0) { return "North"; }
    if(sr > 0) { return "South"; }
    if(sc < 0) { return "West"; }
    if(sc > 0) { return "East"; }
    return "nearby";
}

// b777 (owner round-71 #1): cancel the red '!' -- see the header for why there are two of these.
// Zeroing the deadline (rather than letting it expire) is what makes the cancel immediate: every
// reader is a `nowMs() < noticeFlashUntil` test.
void clearNoticeFlash(Monster& m) { m.noticeFlashUntil = 0; }
void clearAllNoticeFlashes(Dungeon& d) {
    for(int i = 0; i < d.numMons; i++) { d.monsters[i].noticeFlashUntil = 0; }
}

// Updates a monster's hostile-awareness for this turn (see header). Fires the notice alert
// (red '!' + sound) on the unaware->aware transition.
static void heraldCall(Monster& m, Dungeon& d); // b772: defined below, used at both awareness exits

void updateMonsterAwareness(Monster& m, Dungeon& d) {
    if(m.dead) return;
    if(m.friendly) return; // Partner Pikachu neither notices nor forgets -- he just heels
    // b677: a restless shade will not come for the bearer of the One Ring. Above EVERY other
    // read -- sight, telepathy, the mask-piercer club a shade normally belongs to -- because
    // this is not a failure to perceive, it is a refusal to approach. Silent, always.
    if(monsterShunsRingBearer(m, d)) { m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0; return; }
    // The Cloak of Levitation: an airborne player is GONE to anything that didn't catch on.
    // b323 (owner): a monster that KNOWS the flier -- it watched the liftoff (INTELLIGENCE +
    // sight) or got hit from the air -- keeps the thread (an intelligent knower FLEES, see
    // calculateNextCell); the bloons never lose anyone. Everything else forgets and wanders,
    // and a monster that only comes into view mid-flight does not notice until struck.
    if(d.player->flying > 0) {
        if(m.knowsFlier || monsterIsBloon(m)) {
            // b442 (owner round-34): a knower that keeps the player through the sight-break of
            // liftoff says so, once per flight (rememberTold, re-armed on landing back in view).
            if(m.knowsFlier && !m.rememberTold) {
                m.rememberTold = true;
                setMessageColor(COLOR_YELLOW, "%s remembers your presence!", cleanName(m.name).c_str());
                debugLogEvent("FLIER %s remembers the airborne player", cleanName(m.name).c_str());
            }
            m.aware = true; return;
        }
        m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0; return;
    }
    // b324: the One Ring's veil -- nothing SEES the player (sight, and even telepathy, read
    // only the wraith-world's gray), but the Ring BROADCASTS: everything within
    // ONE_RING_PRESENCE_RADIUS feels the presence and turns restless-aware, silently -- no
    // notice alert, because there is nothing to point at (movement is handled by
    // calculateNextCell's veil branch: a drift, never a lock). A monster the player's own
    // attack has pinned (knowsVeiled, set in maskAttackReveal/applyPlayerAttackMods) hunts
    // for real. Ahead of the smoke block: Sauron's magic outranks a smoke bomb.
    // b838: Mewtwo never enters -- the veil and its deep layer both hide nothing from him, so he
    // falls through to the ordinary read below (a smoke bomb still blinds him: that is no veil).
    if(d.player->ringVeil && !monsterSeesInvisible(m)) {
        // b684: the DEEP veil -- a kill taken under the Ring while wearing a reaper's shroud.
        // Above the knowsVeiled pin, because "nothing can even sense you now" has to outrank the
        // one thing that normally survives the Ring: a watcher who saw where the blow came from.
        if(d.player->deepVeil) { m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0; return; }
        if(m.knowsVeiled) { m.aware = true; return; }
        // b329: worn WITH Majora's Mask the broadcast is MUFFLED -- the mask hides the
        // presence, the Ring the place. Nothing short of a mask-piercer feels the player
        // at all (full ghost: unaware monsters even give the sneak bonus back), bought at
        // two artifact slots and the Ring's drink.
        if(playerMaskInvisible(*d.player) && !monsterPiercesMask(m)) {
            m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0;
            return;
        }
        int cheb = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
        m.aware = cheb <= ONE_RING_PRESENCE_RADIUS;
        m.sawMaskedPlayer = false; m.maskStare = 0;
        return;
    }
    // b664 (owner round-54): Meta Knight held off-stage is not on the floor yet -- he cannot
    // notice anything, and nothing about him may change before his entrance.
    if(mkHeldOffstage(d, &m)) { m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0; return; }
    // A smoke bomb blinds everything the same way for its duration (the player's own attack
    // disperses it early -- see maskAttackReveal).
    if(d.player->smokeTurns > 0) { m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0; return; }
    // b564 (owner round-45 #27): the reaper's shroud melts the wearer out of sight after a kill --
    // nothing can find the player while its invisibility runs (the next landed blow breaks it).
    // b676: nothing EXCEPT the Witch-King and the minds he holds -- see monsterPiercesShroud.
    if(d.player->reaperTurns > 0 && !monsterPiercesShroud(m, d)) {
        m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0; return;
    }
    // b838: Mewtwo's tell, b356's rule for the whole of his gift -- the one mind every kind of
    // invisibility fails against says so ONCE, the first time he is in the player's sight while
    // they are hidden (mask, shroud, or veil). It waits for his introduction (the "You sense:"
    // banner latches guardHintShown) so it is never the line that names him, and it takes the
    // perceptTold latch, so the generic mask line below never doubles it.
    if(monsterSeesInvisible(m) && !m.perceptTold && m.guardHintShown
       && (playerMaskInvisible(*d.player) || d.player->reaperTurns > 0 || d.player->ringVeil)
       && d.player->visible[m.row][m.col].hardness == LIT_HARDNESS) {
        m.perceptTold = true;
        setMessageColor(COLOR_RED, "%s looks straight at you -- nothing you wear hides you from that mind.",
                        cleanName(m.name).c_str());
        debugLogEvent("SEER %s sees through the player's invisibility", cleanName(m.name).c_str());
    }
    // b356 (owner): a mask-piercer announces itself the first time a MASKED player has it
    // in sight -- the mask's whole plan needs its exceptions named on sight, not on the
    // first ruined ambush. Once per monster (perceptTold; transient -- a reload may
    // harmlessly re-warn once). Keyed on the PLAYER's sight, before this monster's own
    // sees/aware early-outs can swallow the moment.
    if(playerMaskInvisible(*d.player) && monsterPiercesMask(m) && !m.perceptTold
       && d.player->visible[m.row][m.col].hardness == LIT_HARDNESS) {
        m.perceptTold = true;
        setMessageColor(COLOR_RED, "This foe is especially perceptive - Majora's Mask does not fool it.");
        debugLogEvent("MASK %s named a piercer on sight", cleanName(m.name).c_str());
    }
    // b607 (owner round-48 #6): an ERRATIC mind can't hold a masked quarry -- while the player wears
    // the mask, an already-aware erratic foe has MASK_ERRATIC_FORGET_PCT chance EACH of its turns to
    // lose the thread and wander off, whatever it can see (the mask keeps confusing it). It re-notices
    // like anything else afterward -- the '?' double-take and the stare-count re-arm. Mask-piercers,
    // never fooled, are immune. Ahead of the sight recompute so a foe currently in view can still drop it.
    if(m.aware && playerMaskInvisible(*d.player) && (m.traits & ERRATIC) && !monsterPiercesMask(m)
       && generateValue(0, 99) < MASK_ERRATIC_FORGET_PCT) {
        m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0;
        debugLogEvent("MASK %s (erratic) loses the masked player", cleanName(m.name).c_str());
        return;
    }
    bool sees = (m.traits & TELEPATHY) || canSeePlayer(m, d);
    // b636 (owner round-52): a pair of SOFT-SOLED BOOTS. Sight is not the only way a floor
    // notices someone -- most of it is the noise of walking. A foe that has not yet noticed the
    // player only catches on inside SOFTSOLE_NOTICE_RANGE, however far it can see and whatever
    // room it shares (canSeePlayer's same-room rule ignores distance entirely, which is where
    // most encounters begin). Deliberately NOT inside canSeePlayer: an ALREADY-aware hunter
    // tracks exactly as before -- these boots buy the opening, not an escape mid-fight.
    // Telepathy doesn't listen for footsteps, so it is unaffected.
    if(sees && !m.aware && !(m.traits & TELEPATHY)
       && playerHasEquipped(*d.player, "Pair of soft-soled boots")
       && max(abs(m.row - d.player->row), abs(m.col - d.player->col)) > SOFTSOLE_NOTICE_RANGE) {
        sees = false;
    }
    if(!sees) {
        // b402 (owner): the Cloak-of-Levitation idea, for the mask. An INTELLIGENCE foe the
        // masked player has HIT (maskMemory) keeps hunting for MASK_MEMORY_TURNS of its own
        // actions after losing sight instead of forgetting at once -- so a bow shot, a step
        // behind a wall, and a lean-out no longer farm free sneakstrikes. The trail finally
        // goes cold (and the sneak bonus returns) only if the player stays hidden the whole time.
        if(playerMaskInvisible(*d.player) && (m.traits & INTELLIGENCE) && m.maskMemory > 0) {
            // b442 (owner round-34): it holds the scent through the sight-break -- say so once.
            if(!m.rememberTold) {
                m.rememberTold = true;
                setMessageColor(COLOR_YELLOW, "%s remembers your presence!", cleanName(m.name).c_str());
                debugLogEvent("MASK %s remembers (memory %d)", cleanName(m.name).c_str(), m.maskMemory);
            }
            m.maskMemory--;
            m.aware = true;
            return;
        }
        m.aware = false; m.sawMaskedPlayer = false; m.maskStare = 0; return; // lost the player: forgets (re-grants stealth/sneak)
    }
    if(m.aware) {
        // b442: re-acquired the player in direct view -- re-arm the "remembers" line for the
        // NEXT sight-break (so backing away and returning fires it again).
        if(canSeePlayer(m, d)) { m.rememberTold = false; }
        return;                             // already hostile -- nothing to announce
    }
    // Majora's Mask: sight alone never reveals the player. A masked, not-yet-aware monster stays
    // unaware (and keeps wandering) no matter how long it sees the player -- only the player's own
    // attacks can give them away (see applyMaskSneak). The FIRST moment a masked player wanders into
    // its view, though, it does a confused double-take: a blue '?' flashes over it and a questioning
    // chirp plays. sawMaskedPlayer gates this to the rising edge so it fires once, not every turn.
    // ...EXCEPT a shade, which is never fooled by the mask at all (player request): a restless
    // spirit reads the living straight through the illusion, so it falls through and turns aware.
    // b326 (owner) widens the club: the Keeper of the Archives has read every disguise in the
    // stacks, the elven deadeye's eyes count your fingers from across the floor, and Sturm's
    // storm-mind doesn't use eyes at all -- all three fall through and turn aware on sight.
    if(playerMaskInvisible(*d.player) && !monsterPiercesMask(m)) {
        if(!m.sawMaskedPlayer) {
            m.sawMaskedPlayer = true;
            m.questionFlashUntil = nowMs() + NOTICE_FLASH_MS;
            playSound(SFX_QUESTION);
        }
        // ...but a watcher isn't fooled forever (batch 105, owner): let it keep the masked player
        // in unbroken view long enough and it puts the walk, the pack, and the plushie face together
        // -- and turns aware. A THINKING creature at MASK_STARE_ACTIONS; b607 (owner round-48 #5): a
        // DULL one takes longer, MASK_STARE_DUMB_ACTIONS. Every sight-break path above resets the
        // count (line of sight IS the stare). Only a direct sightline counts: a telepath's blind
        // sense can't study a disguise.
        int stareThresh = (m.traits & INTELLIGENCE) ? MASK_STARE_ACTIONS : MASK_STARE_DUMB_ACTIONS;
        if(canSeePlayer(m, d) && ++m.maskStare >= stareThresh) {
            m.aware = true;
            heraldCall(m, d); // b772: seeing through the mask is seeing the player
            m.maskStare = 0;
            m.noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
            playSound(SFX_NOTICE);
            if(d.player->visible[m.row][m.col].hardness == LIT_HARDNESS)
                setMessageColor(COLOR_RED, "%s stares a moment too long -- it sees through the mask!",
                                cleanName(m.name).c_str());
            debugLogEvent("MASK %s stared through the disguise", cleanName(m.name).c_str());
        }
        return;
    }
    // Unmasked: seeing the player reveals instantly. A TELEPATH skips the alert entirely --
    // it always knew where the player was, so there is no "noticing" moment to announce
    // (and a floor full of telepaths used to fire the notice chord in unison on arrival).
    // The masked branch above still applies to them: Majora's Mask is the one thing that
    // actually defeats telepathy, so noticing a masked player stays meaningful.
    m.aware = true;
    heraldCall(m, d); // b772: it has the player -- and now so does the room
    if(m.traits & TELEPATHY) return;
    m.noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
    playSound(SFX_NOTICE);
    // b383 (a chime of warning): a notice OUT OF YOUR SIGHT normally tells you nothing --
    // the '!' flash renders only on visible tiles, so a mid-floor archer's first arrow was
    // the first news. Worn, the chime names the bearing the moment the scent is caught.
    if(d.player->visible[m.row][m.col].hardness != LIT_HARDNESS
       && playerHasEquipped(*d.player, "Chime of warning")) {
        const char* dir = compassWord(m.row - d.player->row, m.col - d.player->col);
        // b505 (owner round-39): the out-of-sight notice speaks plainly in RED -- "<foe> noticed
        // you to the <bearing>!". A guardian or a disguised mimic stays vague ("something") so the
        // chime doesn't pre-empt the fearsome banner (b424) or unmask a lurking bait.
        if(m.artifactKind == AK_NONE && !m.disguised) {
            setMessageColor(COLOR_RED, "%s noticed you to the %s!", cleanName(m.name).c_str(), dir);
        } else if(!m.disguised && m.artifactKind != AK_DUMMY && !m.friendly) {
            // b591 (owner round-46 #9): a GUARDIAN catching your scent before you ever see it is a
            // special dread -- the chime shivers and names the bearing of the fearsome thing (still
            // without naming WHAT it is, so the reveal banner keeps its punch). A disguised guardian
            // falls through to the vague line so the chime never blows its cover.
            setMessageColor(COLOR_RED, "The chime of warning shivers on your neck... something fearsome has noticed you to the %s!", dir);
        } else {
            setMessageColor(COLOR_RED, "something noticed you to the %s!", dir);
        }
        debugLogEvent("CHIME warned of %s to the %s", cleanName(m.name).c_str(), dir);
    }
}

// b772 (owner round-67 #13): A HERALD CALLS THE ROOM. The deep floors' complaint was that foes
// "don't work together... and they tend to fall one by one in duels" -- so one of them is the
// reason a duel stops being a duel. The first time a herald has the player, it wakes every hostile
// within HERALD_CALL_RADIUS and hands them the player's position, once per LIFE.
//
// What the player can do about it is the whole point, and all three answers already exist in their
// kit: kill the herald before it finishes (it is fragile and it announces itself), reach the floor
// unseen (every stealth item on the belt suddenly has a job on d7-9), or choose ground before the
// shout so the room that arrives arrives through a doorway. It negates nothing the player owns.
//
// Deliberately NOT a mind-bend: the ringwraith already owns that (AK_ONE_RING, whole floor, minds
// bound). A herald's call is radius-limited, ordinary awareness, and the woken foes still have to
// walk. Guardians, the boss, friendlies and shades neither call nor answer a call -- a set-piece
// arrives on its own terms, and an ally is not part of the floor's alarm.
static void heraldCall(Monster& m, Dungeon& d) {
    if(m.heraldCalled || !(m.traits & HERALD)) { return; }
    if(m.friendly || m.isBoss || m.artifactKind != AK_NONE || m.disguised) { return; }
    m.heraldCalled = true;
    int woke = 0;
    for(int i = 0; i < d.numMons; i++) {
        Monster& o = d.monsters[i];
        if(&o == &m || o.dead || o.aware) { continue; }
        if(o.friendly || o.isBoss || o.artifactKind != AK_NONE || o.disguised) { continue; }
        if(max(abs(o.row - m.row), abs(o.col - m.col)) > HERALD_CALL_RADIUS) { continue; }
        o.aware = true;
        o.noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
        woke++;
    }
    debugLogEvent("HERALD %s called at (%d,%d) -- woke %d", cleanName(m.name).c_str(), m.row, m.col, woke);
    if(woke <= 0) { return; }
    playSound(SFX_NOTICE);
    // b734: say that it happened, not what it was worth -- no count, no radius. The player hears a
    // floor answer, which is the information that matters and the only information they would have.
    if(d.player->visible[m.row][m.col].hardness == LIT_HARDNESS) {
        setMessageColor(COLOR_RED, "%s throws back its head and CALLS -- the dark answers it.",
                        cleanName(m.name).c_str());
    } else {
        setMessageColor(COLOR_RED, "Something calls out in the dark, and the dark answers it.");
    }
}

// Majora's Mask: the player's attacks are the only thing that can blow their cover. Call this ONCE
// per player attack action -- every monster that can see the player (not just the one struck) and
// isn't already hostile rolls a MASK_NOTICE_PERMILLE chance to notice the commotion and turn aware.
// A no-op while the player isn't masked (ordinary sight already reveals them every turn).
void maskAttackReveal(Dungeon& d, bool silentSteel) {
    // b684 (owner round-56 #11): striking spends the deep veil -- it drops back to an ordinary
    // Ring veil and the world can sense the player again. ABOVE the silentSteel return: a thrown
    // knife whispers past the ordinary veil's pins, but "nothing can even sense you now" is not a
    // thing a whisper should be able to hold onto indefinitely. The turn stamp spares the very
    // blow that BOUGHT the layer -- the grant runs before this call, in applyPlayerAttackMods.
    if(d.player->deepVeil && d.player->deepVeilTurn != d.totalPlayerTurns) {
        d.player->deepVeil = 0;
        debugLogEvent("DEEPVEIL spent -- the player struck; the ordinary Ring veil resumes");
    }
    // b330 (owner: knives reforged): a thrown knife is a WHISPER -- no smoke scattered, no
    // onlooker notice rolls, no One-Ring-veil pins on the watchers. Only the struck survivor
    // learns anything (set at the throw site), which keeps a knifed foe from being farmed
    // for endless sneak bonuses while everything around it stays deaf.
    if(silentSteel) return;
    // Any attack disperses a smoke bomb's cover -- it is an escape tool, not a stealth-strike
    // engine (Majora's Mask owns that niche). Checked here because every player attack action
    // (all melee modes, ranged, airborne) already funnels through this call.
    if(d.player->smokeTurns > 0) {
        d.player->smokeTurns = 0;
        setMessage("your attack scatters the smoke!");
    }
    // b324: the One Ring's veil -- the player's own strike pins them: every onlooker with a
    // sightline to the commotion (within its own vision) learns EXACTLY where the invisible
    // thing stands (knowsVeiled) and hunts for real until the veil drops. Deterministic, no
    // notice roll -- a blow out of empty air is not a thing a watcher second-guesses. (The
    // STRUCK monster itself learns in applyPlayerAttackMods, sightline or not.)
    if(d.player->ringVeil) {
        for(int i = 0; i < d.numMons; i++) {
            Monster& m = d.monsters[i];
            if(m.dead || m.knowsVeiled || m.friendly) continue;
            if(max(abs(m.row - d.player->row), abs(m.col - d.player->col)) > m.visionRange)
                continue;
            if(!canSeePlayer(m, d)) continue;
            m.knowsVeiled = true;
            m.aware = true;
            debugLogEvent("VEIL %s pinned the veiled player (watched the strike)", cleanName(m.name).c_str());
        }
    }
    if(!playerMaskInvisible(*d.player)) return;
    bool anyNoticed = false;
    bool telepathSensed = false; // b462 (owner round-35): a telepath's no-LoS 1/10 lock
    for(int i = 0; i < d.numMons; i++) {
        Monster& m = d.monsters[i];
        if(m.dead || m.aware) continue;
        // Only monsters that could SEE the commotion -- within their own visionRange tiles --
        // get a notice roll at all (batch 47, player request). A telepath used to lock onto a
        // masked attacker from clear across the floor; now even a telepath must be close
        // enough that its eyes (not just its mind) could have caught the movement.
        if(max(abs(m.row - d.player->row), abs(m.col - d.player->col)) > m.visionRange)
            continue;
        bool los = canSeePlayer(m, d) != 0;          // direct line of sight to the player
        bool telepath = (m.traits & TELEPATHY) != 0;
        if(!los && !telepath) continue;              // can neither see nor sense the commotion
        // A telepath that only SENSES the attack (no direct sightline) barely places it: just a
        // TELEPATH_NO_LOS_NOTICE_PERMILLE (1/10) chance to lock onto a masked player. With a clear
        // sightline it notices like anyone else. Shades are never fooled -- they always notice.
        int chance = MASK_NOTICE_PERMILLE;
        if(telepath && !los) chance = TELEPATH_NO_LOS_NOTICE_PERMILLE;
        if(monsterPiercesMask(m)) chance = 10000; // b326: the mask-piercers always notice
        if(generateValue(0, 9999) < chance) {
            m.aware = true;
            m.noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
            anyNoticed = true;
            // b462 (owner round-35): a telepath that only SENSED the strike (no sightline)
            // just beat its 1/10 lock -- the player never saw it, so it registers only as a
            // cold prickle at the back of the neck.
            if(telepath && !los && !monsterPiercesMask(m)) telepathSensed = true;
        }
    }
    if(anyNoticed) playSound(SFX_NOTICE); // one alert for the whole reveal, not one per monster
    if(telepathSensed) {
        // Hold the attack's own line first, then warn -- something out of sight now knows.
        sameTurnGate();
        setMessage("Something with a keen mind has detected your trickery...");
    }
}

// b512 (owner round-40): a REFLEX ambusher's flat arrow-dodge is a conscious read of the shot,
// not blind luck -- flowing around a masked player's arrow means it just placed exactly where
// that shooter stands. Ordinary sight never reveals a masked player (updateMonsterAwareness),
// but this is not sight -- it is proof the mask's invisibility didn't stop the arrow from being
// tracked in flight, so it breaks cover the same way a landed sneak-hit does.
void reflexArrowDodgeReveal(Dungeon& d, Monster& m) {
    if(!playerMaskInvisible(*d.player) || m.aware) return;
    m.aware = true;
    m.noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
    playSound(SFX_NOTICE);
    sameTurnGate();
    setMessageColor(COLOR_RED, "%s noticed you!", cleanName(m.name).c_str());
    debugLogEvent("MASK %s noticed the masked player by dodging its arrow", cleanName(m.name).c_str());
}

// Batch 123 (owner): a fleeing monster IN A ROOM makes for the nearest corridor MOUTH
// rather than the room's far corner (where a pure distance-from-player climb strands it and
// the player pins it). BFS from the monster through open floor -- never through the player's
// tile or another body -- to the first cell that lies in a CORRIDOR (roomIndexOf < 0), and
// returns the FIRST step of that path. Returns (m.row,m.col) unchanged if it is already in
// the halls or no exit is reachable, so the caller keeps its old flee for those cases.
static Cell nearestExitStep(const Monster& m, const Dungeon& d) {
    if(roomIndexOf(d, m.row, m.col) < 0) {
        return d.map[m.row][m.col]; // already out in the corridors -- nothing to escape
    }
    static bool seen[ROWS][COLS];
    static short prevR[ROWS][COLS], prevC[ROWS][COLS];
    static int qr[ROWS * COLS], qc[ROWS * COLS];
    for(int i = 0; i < ROWS; i++) {
        for(int j = 0; j < COLS; j++) {
            seen[i][j] = false;
        }
    }
    int head = 0, tail = 0;
    qr[tail] = m.row; qc[tail] = m.col; tail++;
    seen[m.row][m.col] = true;
    prevR[m.row][m.col] = -1; prevC[m.row][m.col] = -1;
    int goalR = -1, goalC = -1;
    while(head < tail) {
        int cr = qr[head], cc = qc[head]; head++;
        if(roomIndexOf(d, cr, cc) < 0) { goalR = cr; goalC = cc; break; } // a corridor: the exit
        for(int dr = -1; dr <= 1; dr++) {
            for(int dc = -1; dc <= 1; dc++) {
                if(dr == 0 && dc == 0) { continue; }
                int nr = cr + dr, nc = cc + dc;
                if(nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL) { continue; }
                if(seen[nr][nc]) { continue; }
                if(d.map[nr][nc].hardness != 0) { continue; }
                if(nr == d.player->row && nc == d.player->col) { continue; } // never route through the player
                if(d.map[nr][nc].entity && !(nr == m.row && nc == m.col)) { continue; } // nor through a body
                seen[nr][nc] = true;
                prevR[nr][nc] = (short) cr; prevC[nr][nc] = (short) cc;
                qr[tail] = nr; qc[tail] = nc; tail++;
            }
        }
    }
    if(goalR < 0) {
        return d.map[m.row][m.col]; // boxed in (player blocks the door): caller falls back
    }
    int wr = goalR, wc = goalC; // walk the parent chain back to the first step off the start
    while(!(prevR[wr][wc] == m.row && prevC[wr][wc] == m.col)) {
        if(prevR[wr][wc] < 0) {
            return d.map[m.row][m.col]; // degenerate (goal was the start) -- shouldn't happen
        }
        int pr = prevR[wr][wc], pc = prevC[wr][wc];
        wr = pr; wc = pc;
    }
    return d.map[wr][wc];
}

// b581 (owner round-45 #15): the Witch-King is a coward who fights through his thralls. He is
// "shielded" only while a mind-bent mind (a live thrall, preBentSpeed > 0) stands on the straight
// line between him and the player -- a meat shield he can hide behind. Bresenham-trace wraith->player
// (excluding both endpoints) and report the first live thrall found on the lane.
static bool wraithShielded(const Monster& m, const Dungeon& d) {
    int x0 = m.col, y0 = m.row, x1 = d.player->col, y1 = d.player->row;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for(;;) {
        int e2 = 2 * err;
        if(e2 >= dy) { err += dy; x0 += sx; }
        if(e2 <= dx) { err += dx; y0 += sy; }
        if(x0 == x1 && y0 == y1) { break; }
        Entity* e = d.map[y0][x0].entity;
        if(e && e != (Entity*)d.player) {
            const Monster* t = (const Monster*)e;
            if(!t->dead && t->preBentSpeed > 0) { return true; }
        }
    }
    return false;
}

// b678 (owner round-56 #5): the two things that end the Witch-King's cowardice. He fights when
// there are NO thralls left to hide behind, and he fights when he senses the player is engaged
// with one -- telepathically, from anywhere on the map, because the thread runs both ways: he is
// in every bent mind, so a blade landing on one lands in his own head. No sightline, no range
// gate; the only precondition is that the bend has actually fired (guardState >= 1, the wet
// snapping). A thrall is a live mind he holds (preBentSpeed > 0), the same mark the gray husks
// draw by. "Engaged" is contact -- the player standing next to one, either side about to swing.
bool wraithThrallStands(const Dungeon& d) {
    for(int i = 0; i < d.numMons; i++) {
        const Monster& t = d.monsters[i];
        if(!t.dead && !t.friendly && t.preBentSpeed > 0) { return true; }
    }
    return false;
}
bool wraithThrallEngaged(const Dungeon& d) {
    if(!d.player) { return false; }
    for(int i = 0; i < d.numMons; i++) {
        const Monster& t = d.monsters[i];
        if(t.dead || t.friendly || t.preBentSpeed <= 0) { continue; }
        if(max(abs(t.row - d.player->row), abs(t.col - d.player->col)) <= 1) { return true; }
    }
    return false;
}

// The thinking-runner flee (batch 105/123): head for the nearest corridor mouth out of a room;
// if boxed (the player blocks the door) climb the player's non-tunneling distance map, stepping
// to the reachable neighbour FARTHEST from the player along real floor -- never into a dead wall.
// Shared by the mimic's rout and (batch 156) Sturm's meteor-caller kite, so both back off through
// real corridors instead of pinning themselves against a wall. Flee steps are rare, so the
// per-step BFS flood is cheap.
static Cell smartFleeStep(const Monster& m, const Dungeon& d) {
    Cell exitStep = nearestExitStep(m, d);
    if(!(exitStep.row == m.row && exitStep.col == m.col)) {
        return exitStep;
    }
    int** away = d.nonTunnelDists; // the player-anchored map, already maintained
    int bestR = m.row, bestC = m.col;
    int bestPath = (away[m.row][m.col] == INT_MAX) ? -1 : away[m.row][m.col];
    int bestCheb = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
    for(int i = m.row - 1; i <= m.row + 1; i++) {
        for(int j = m.col - 1; j <= m.col + 1; j++) {
            if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
            if(d.map[i][j].hardness != 0 || d.map[i][j].entity) continue;
            if(i == d.player->row && j == d.player->col) continue;
            if(away[i][j] == INT_MAX) continue;
            int cheb = max(abs(i - d.player->row), abs(j - d.player->col));
            // farther down the real floor wins; straight-line distance breaks ties
            if(away[i][j] > bestPath || (away[i][j] == bestPath && cheb > bestCheb)) {
                bestPath = away[i][j]; bestCheb = cheb; bestR = i; bestC = j;
            }
        }
    }
    return d.map[bestR][bestC];
}

// Batch 228 (owner: "sturm did not attack me at all, he kept running away even when there
// were no monsters around to attack for him"): the b156 test scanned the whole FLOOR, so one
// live straggler three rooms away kept him fleeing forever. The commander now draws his own
// blade when the player is ON him (adjacent -- engaged personally) or when no living hostile
// stands within STURM_GUARD_RADIUS of him (no screen left NEARBY to command).
static bool sturmFightsBack(const Dungeon& d, const Monster& sturm) {
    if(max(abs(sturm.row - d.player->row), abs(sturm.col - d.player->col)) <= 1) {
        return true; // engaged personally: he answers steel with steel
    }
    for(int i = 0; i < d.numMons; i++) {
        const Monster& o = d.monsters[i];
        if(&o == &sturm || o.dead || o.friendly || o.artifactKind == AK_DUMMY) continue;
        if(max(abs(o.row - sturm.row), abs(o.col - sturm.col)) <= STURM_GUARD_RADIUS) {
            return false; // a bodyguard still screens him -- keep commanding from range
        }
    }
    return true;
}

// A Final Wave FLANKER (guardState 1, batch 165 owner: the flanking run "does not work" -- the
// zombies single-filed down one corridor). It descends the player-distance map like any smart
// zombie, but among its NON-RETREATING steps it takes the cell FARTHEST from the rest of the
// horde -- so at a room or a junction it peels onto the emptier opening (the 2nd/3rd most efficient
// route) and the swarm SURROUNDS the player instead of stacking up single-file. Never steps to a
// tile farther from the player than it already stands, so it always closes in (no wandering off).
static Cell flankerNextCell(const Monster& m, const Dungeon& d) {
    // Adjacent to the player: that IS the attack step. The player's own cell has distance 0 but
    // carries an entity, so the spread scan below would skip it -- take it directly.
    if(max(abs(m.row - d.player->row), abs(m.col - d.player->col)) <= 1)
        return d.map[d.player->row][d.player->col];
    int** dists = d.nonTunnelDists;
    int curDist = dists[m.row][m.col];
    // Batch 254 (owner: "the flanking run zombies never reach the player since they always
    // take the second best path"): the flank is a ROUTE preference, not a fighting style.
    // Once the run has brought it near the player it drops the spread scan and closes like
    // any smart zombie -- otherwise the emptiest-step rule kept it orbiting the melee,
    // forever one corridor away from actually arriving.
    if(curDist != INT_MAX && curDist <= WAVE_FLANK_JOIN_DIST) {
        return telepathicNextCell(m, d);
    }
    // b342 (owner: one wave zombie "seemed to never leave its room" -- log slot 27 danced
    // between two wave-room cells for ~70 turns): when the horde poured down the very route
    // this flanker would take, EVERY forward step shrank its separation and the sideways
    // shuffle (nd == curDist is legal below) kept winning -- an indefinite far-field orbit
    // b254's join rule never reaches. If the nearest packmate is already
    // WAVE_FLANK_SPREAD_MAX away, the flank is achieved: close like a smart zombie. The
    // spread scan resumes by itself if the routes converge again.
    {
        int mySep = 9999;
        for(int z = 0; z < d.numMons; z++) {
            const Monster& o = d.monsters[z];
            if(&o == &m || o.dead || o.artifactKind != AK_WAVE) continue;
            int od = max(abs(o.row - m.row), abs(o.col - m.col));
            if(od < mySep) mySep = od;
        }
        if(mySep >= WAVE_FLANK_SPREAD_MAX)
            return telepathicNextCell(m, d);
    }
    Cell best = d.map[m.row][m.col];
    int bestSep = -1, bestNd = INT_MAX;
    for(int i = m.row - 1; i <= m.row + 1; i++) {
        for(int j = m.col - 1; j <= m.col + 1; j++) {
            if(i == m.row && j == m.col) continue;
            if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
            if(d.map[i][j].hardness != 0 || d.map[i][j].entity) continue;
            // (batch 195: flankers no longer route around spikeweed either)
            int nd = dists[i][j];
            if(nd == INT_MAX || nd > curDist) continue; // never retreat from the player
            // spread: Chebyshev to the nearest OTHER live wave zombie (bigger = emptier route)
            int sep = 9999;
            for(int z = 0; z < d.numMons; z++) {
                const Monster& o = d.monsters[z];
                if(&o == &m || o.dead || o.artifactKind != AK_WAVE) continue;
                int od = max(abs(o.row - i), abs(o.col - j));
                if(od < sep) sep = od;
            }
            // the emptier route wins; the more-forward step (lower distance) breaks ties
            if(sep > bestSep || (sep == bestSep && nd < bestNd)) {
                bestSep = sep; bestNd = nd; best = d.map[i][j];
            }
        }
    }
    return best;
}

// b738 (owner round-63 #15): a flood fill from a target tile over open floor, and the step off
// `m` that reduces it most. Used only by Partner Pikachu in attack mode, and only when NO cell he
// can reach this turn has a firing lane to his mark -- then he has to WALK, and walking toward a
// thing you cannot see needs a map rather than a heading. (b686's lesson: a greedy "step that
// shortens the straight-line distance" degenerates the instant a wall shares a row or column with
// the destination, which is precisely the geometry that trapped him.)
//
// The fill is bounded to cells the player has at least SEEN, so the partner never goes exploring
// on his own -- but unlike the firing scan above it accepts REMEMBERED tiles as well as lit ones,
// because rounding a corner means briefly stepping out of the lit pool. He holds if there is no
// route at all.
static Cell allyStepToward(const Dungeon& d, const Monster& m, int tr, int tc) {
    static int dist[ROWS][COLS];
    static int qr[ROWS * COLS], qc[ROWS * COLS];
    for(int i = 0; i < ROWS; i++) { for(int j = 0; j < COLS; j++) { dist[i][j] = INT_MAX; } }
    int head = 0, tail = 0;
    dist[tr][tc] = 0; qr[tail] = tr; qc[tail] = tc; tail++;
    while(head < tail) {
        int r = qr[head], c = qc[head]; head++;
        for(int i = r - 1; i <= r + 1; i++) {
            for(int j = c - 1; j <= c + 1; j++) {
                if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                if(dist[i][j] != INT_MAX) continue;
                if(d.map[i][j].hardness != 0) continue; // rock stops the flood
                int seen = d.player->visible[i][j].hardness;
                if(seen != LIT_HARDNESS && seen != REMEMBERED_HARDNESS) continue; // no exploring
                dist[i][j] = dist[r][c] + 1;
                qr[tail] = i; qc[tail] = j; tail++;
            }
        }
    }
    int bestR = m.row, bestC = m.col;
    int best = dist[m.row][m.col];
    for(int i = m.row - 1; i <= m.row + 1; i++) {
        for(int j = m.col - 1; j <= m.col + 1; j++) {
            if(i == m.row && j == m.col) continue;
            if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
            if(d.map[i][j].hardness != 0 || d.map[i][j].entity) continue;
            if(i == d.player->row && j == d.player->col) continue; // never onto his trainer
            if(dist[i][j] < best) { best = dist[i][j]; bestR = i; bestC = j; }
        }
    }
    return d.map[bestR][bestC];
}

static Cell nextCellUnfiltered(const Monster& m, const Dungeon& d) {
    // (b382: the b207 crossbow-nail hold -- a pinned body fighting where it stands --
    // lived here. Retired with the OVERWATCH rework; the crossbow now punishes movement
    // instead of forbidding it.)
    // Partner Pikachu (batch 107): a FRIENDLY body never hunts the player -- it HEELS.
    // Batch 126 (owner): he follows DIRECTLY BEHIND -- into the tile the player just stepped
    // off (prevRow/prevCol), so a diagonal move never leaves him sitting askew. If that wake
    // tile isn't set or he can't reach it this step, he closes the gap on the player's own
    // non-tunneling distance map (real corridors), never onto a body or onto his trainer.
    if(m.friendly) {
        // Batch 127: ATTACK MODE -- kite pikaTarget at range PIKA_ZAP_RANGE. The main-loop
        // preamble fires the bolt when in range; here he only POSITIONS. guardState==1 means
        // "retreat this step" (open one extra tile, preferably toward the player); he never
        // leaves the player's sight, never steps onto the player or onto the foe itself.
        if(d.player->pikaAttacking && d.player->pikaTarget && !d.player->pikaTarget->dead) {
            const Monster* tgt = d.player->pikaTarget;
            int standoff = (m.guardState == 1) ? PIKA_ZAP_RANGE + 1 : PIKA_ZAP_RANGE;
            // b738 (owner round-63 #15): "now that pikachu cannot attack through walls it
            // sometimes gets stuck trying to attack an enemy through a wall because it doesn't
            // know to route around it." Exactly right, and the stall was total. b653 gave the
            // bolt a LANE requirement (clearLineOfSight) but this positioner scored candidate
            // cells on ONE thing: |Chebyshev distance to the mark - standoff|. Standing at
            // exactly PIKA_ZAP_RANGE with a wall in between, his current cell scores a perfect
            // 0, every neighbour scores >= 0, and the comparison is strict -- so he never moved
            // and never fired, forever, until the mark left the player's sight.
            //
            // The lane is now the FIRST thing the score asks. A cell he could actually shoot
            // from beats one he could not, whatever the distance; among cells that can shoot,
            // the old standoff rule decides exactly as before, so nothing changes in the open.
            bool curLane = clearLineOfSight(d, m.row, m.col, tgt->row, tgt->col);
            int bestR = m.row, bestC = m.col;
            bool bestLane = curLane;
            int bestScore = abs(max(abs(m.row - tgt->row), abs(m.col - tgt->col)) - standoff);
            int bestDp = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
            for(int i = m.row - 1; i <= m.row + 1; i++) {
                for(int j = m.col - 1; j <= m.col + 1; j++) {
                    if(i == m.row && j == m.col) continue;
                    if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                    if(d.map[i][j].hardness != 0 || d.map[i][j].entity) continue;
                    if(i == d.player->row && j == d.player->col) continue; // never onto his trainer
                    if(i == tgt->row && j == tgt->col) continue;           // nor onto the foe (zaps from range)
                    if(d.player->visible[i][j].hardness != LIT_HARDNESS) continue; // stay in the player's sight
                    bool lane = clearLineOfSight(d, i, j, tgt->row, tgt->col);
                    int dt = max(abs(i - tgt->row), abs(j - tgt->col));
                    int dp = max(abs(i - d.player->row), abs(j - d.player->col));
                    int score = abs(dt - standoff);
                    bool better = lane != bestLane ? lane                 // a firing position wins outright
                                : score != bestScore ? score < bestScore  // then the standoff
                                                     : dp < bestDp;       // then stay near the trainer
                    if(better) { bestLane = lane; bestScore = score; bestDp = dp; bestR = i; bestC = j; }
                }
            }
            if(bestLane) { return d.map[bestR][bestC]; }
            // No step from here can see the mark. Walk the REAL map toward it rather than
            // guessing: a greedy Chebyshev step degenerates the moment a wall shares a row or a
            // column with the target (the b686 lesson), which is the very shape that stalled him
            // in the first place. allyStepToward runs a flood fill from the mark and takes the
            // neighbour that is genuinely closer along open floor, so he rounds the corner.
            return allyStepToward(d, m, tgt->row, tgt->col);
        }
        int wr = d.player->prevRow, wc = d.player->prevCol; // the player's freshly-vacated tile
        if(wr >= 1 && wr <= MAX_USE_ROW && wc >= 1 && wc <= MAX_USE_COL
           && !(wr == m.row && wc == m.col) && !(wr == d.player->row && wc == d.player->col)
           && d.map[wr][wc].hardness == 0 && d.map[wr][wc].entity == NULL
           && max(abs(m.row - wr), abs(m.col - wc)) <= 1) {
            return d.map[wr][wc]; // tuck in directly behind
        }
        if(max(abs(m.row - d.player->row), abs(m.col - d.player->col)) <= 1)
            return d.map[m.row][m.col]; // already at the heel: hold
        int** dist = d.nonTunnelDists; // the player-anchored map the smart hunters use
        int best = dist[m.row][m.col];
        int bestR = m.row, bestC = m.col;
        for(int i = m.row - 1; i <= m.row + 1; i++)
            for(int j = m.col - 1; j <= m.col + 1; j++) {
                if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                if(d.map[i][j].hardness != 0 || d.map[i][j].entity) continue;
                if(i == d.player->row && j == d.player->col) continue;
                if(dist[i][j] < best) { best = dist[i][j]; bestR = i; bestC = j; }
            }
        return d.map[bestR][bestC];
    }
    // A zapped monster hunts the ALLY that zapped it (batch 107): while the grudge lasts
    // and the partner stands, it closes on HIM -- stepping onto his cell is the attack
    // (resolved in the main loop). The player's stealth is no cover for the mouse.
    if(m.allyAggro > 0) {
        Monster* pika = findPikachu(const_cast<Dungeon&>(d));
        if(pika && !pika->dead) {
            int curDist = max(abs(m.row - pika->row), abs(m.col - pika->col));
            int bestR = m.row, bestC = m.col, bestDist = curDist;
            for(int i = m.row - 1; i <= m.row + 1; i++)
                for(int j = m.col - 1; j <= m.col + 1; j++) {
                    if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                    if(d.map[i][j].hardness != 0) continue;
                    if(d.map[i][j].entity && d.map[i][j].entity != (Entity*) pika) continue;
                    if(i == d.player->row && j == d.player->col) continue;
                    int dst = max(abs(i - pika->row), abs(j - pika->col));
                    if(dst < bestDist) { bestDist = dst; bestR = i; bestC = j; }
                }
            // Batch 134 (owner): only chase Pikachu if this step actually CLOSES on him.
            // Boxed out -- the classic 1-wide corridor with the player standing between them,
            // where Pikachu is unreachable -- the grudge can't be paid, so fall through to
            // hunting the PLAYER instead of freezing in place for a free kill.
            if(bestDist < curDist)
                return d.map[bestR][bestC];
        }
    }
    // Dazzled (the Gold-Laced Chainmail's blinding flash): this action is a blind erratic
    // stumble, whatever the monster's nature -- and it can never land on the player (it
    // can't see anything, so there is no "stumble attack"). The main loop consumes the
    // dazzle counter after this action resolves.
    if(m.dazzled > 0) {
        Cell next = erraticNextCell(m, d, true);
        if(next.row == d.player->row && next.col == d.player->col) return d.map[m.row][m.col];
        return next;
    }
    // Routed (the bronze warhorn, branch offhand_mechanics): a feared monster spends the
    // action putting ground between itself and the player -- the deadeye's retreat step,
    // for anything with legs. Boxed in, it cowers where it stands (and a flee step never
    // lands on the player, so a routed monster cannot attack).
    if(m.fearTurns > 0) {
        // Batch 254 (owner: "make fire arrows have monsters move erratically, not directly
        // away"): a BURNING panicker doesn't coolly open the range like a warhorn rout --
        // it FLAILS. While the flames still bite, every panic step is an erratic stumble
        // in any direction (tunnelers may even claw into rock; never onto the player --
        // panic is not an attack). Smart or dumb, fire un-thinks everything alike.
        if(m.burnTurns > 0) {
            Cell next = erraticNextCell(m, d, m.traits & TUNNELING);
            if(next.row == d.player->row && next.col == d.player->col) return d.map[m.row][m.col];
            return next;
        }
        // A THINKING runner (batch 105, owner: the mimic's flee ran it "into a wall like
        // some dumb fleeing bat") reads the floor, not the compass: it climbs the player's
        // own non-tunneling distance map, so its escape follows real corridors around
        // corners instead of pressing into the nearest dead wall. Dumb things still flee
        // by straight-line panic below. Flee steps are rare (routs and the mimic's run),
        // so the per-step BFS flood is cheap.
        if(m.traits & INTELLIGENCE) {
            // Batch 123 (owner): boxed in a room with the player, a smart runner (the mimic) used
            // to sprint to the room's FAR CORNER and pin itself. It now bolts for the nearest
            // corridor MOUTH first, then the far side of the real floor -- the shared smartFleeStep
            // (batch 156 extracted it so Sturm's kite reuses the same anti-wall pathing).
            return smartFleeStep(m, d);
        }
        int curDist = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
        int bestR = m.row, bestC = m.col, bestDist = curDist;
        for(int i = m.row - 1; i <= m.row + 1; i++)
            for(int j = m.col - 1; j <= m.col + 1; j++) {
                if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                if(d.map[i][j].hardness != 0 || d.map[i][j].entity) continue;
                int dist = max(abs(i - d.player->row), abs(j - d.player->col));
                if(dist > bestDist) { bestDist = dist; bestR = i; bestC = j; }
            }
        return d.map[bestR][bestC];
    }
    // Cloak of Levitation flight: an airborne player can't be tracked, so everything just
    // wanders. The player is off the entity grid, so a wanderer may even drift onto the
    // tile beneath them -- it has no idea anyone is overhead. b323 (owner): the exceptions --
    // a bloon simply keeps coming (falls through to the ordinary hunt); an INTELLIGENT
    // monster that KNOWS the flier runs AWAY from it while it hangs overhead.
    if(d.player->flying > 0 && !monsterIsBloon(m)) {
        if(m.knowsFlier && (m.traits & INTELLIGENCE)) {
            return smartFleeStep(m, d);
        }
        if(m.knowsFlier) {
            // an unintelligent knower (struck from the air): it mills beneath, unable to answer
            return erraticNextCell(m, d, m.traits & ERRATIC);
        }
        return (m.traits & INTELLIGENCE) ? wanderNextCell(m, d)
                                         : erraticNextCell(m, d, m.traits & ERRATIC);
    }
    // b324: the One Ring's veil (see updateMonsterAwareness). A monster the player's strike
    // has pinned (knowsVeiled) falls through and hunts normally. The rest feel a PRESENCE,
    // not a place: far out the pull gives a heading -- fall through to the ordinary hunt,
    // which reads as a drift toward the feeling -- but inside ONE_RING_SENSE_RADIUS the
    // wrongness is EVERYWHERE and the trail dissolves: they mill, and (blind) must never
    // blunder onto the player's cell ("no wander attack", same rule as the mask's).
    // b838: nor does a mind that sees through the veil (monsterPlacesVeiled).
    if(d.player->ringVeil && !monsterPlacesVeiled(m)) {
        int cheb = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
        if(!m.aware || cheb <= ONE_RING_SENSE_RADIUS) {
            Cell next = (m.traits & INTELLIGENCE) ? wanderNextCell(m, d)
                                                  : erraticNextCell(m, d, m.traits & ERRATIC);
            if(next.row == d.player->row && next.col == d.player->col) return d.map[m.row][m.col];
            return next;
        }
    }
    // Majora's Mask -- and a smoke bomb's cover -- hide the player: a monster that hasn't
    // NOTICED them has no idea where they are. It just wanders, and must never step onto the
    // player ("no wander attack"). Awareness (set by updateMonsterAwareness) is what lifts this.
    // b596 (owner round-47 #9): the reaper's shroud belongs on this list too. updateMonsterAwareness
    // forces every foe unaware while reaperTurns runs, but WITHOUT this the movement below still
    // reads canSeePlayer and walks a sighted foe straight at the "invisible" player -- so only the
    // sneakstrike ever fired, never the vanishing. reaperTurns hides the place the same as the mask.
    // b677: a restless shade will not come for the Ring's bearer. updateMonsterAwareness already
    // refuses it awareness, but b596's lesson is that the awareness gate alone does not govern
    // the walk -- the hunt below reads canSeePlayer directly, and a sighted shade would have
    // strolled up to the "shunned" player regardless. It mills instead, and never onto their cell.
    if(monsterShunsRingBearer(m, d)) {
        Cell next = (m.traits & INTELLIGENCE) ? wanderNextCell(m, d)
                                              : erraticNextCell(m, d, m.traits & ERRATIC);
        if(next.row == d.player->row && next.col == d.player->col) return d.map[m.row][m.col];
        return next;
    }
    // b676: a shroud-piercer never enters this branch -- updateMonsterAwareness leaves it AWARE,
    // and the `!m.aware` guard already lets it through, but spell the exemption out so the
    // shroud's own clause can never blind a Nazgul's hunt the way b596 found it blinding sight.
    if((playerMaskInvisible(*d.player) || d.player->smokeTurns > 0
        || (d.player->reaperTurns > 0 && !monsterPiercesShroud(m, d))) && !m.aware) {
        Cell next = (m.traits & INTELLIGENCE) ? wanderNextCell(m, d)
                                              : erraticNextCell(m, d, m.traits & ERRATIC);
        if(next.row == d.player->row && next.col == d.player->col) return d.map[m.row][m.col];
        return next;
    }
    // A Final Wave FLANKER (batch 165): once released, it approaches from a different opening than
    // the main horde (flankerNextCell). Non-flanker zombies fall through to the ordinary hunt and
    // take the efficient route -- the flankers are the ones that peel off to surround.
    if(m.artifactKind == AK_WAVE && m.guardState == 1 && m.aware && !m.hordeHeld) {
        return flankerNextCell(m, d);
    }
    // MkLeo (batch 117): ROOM-BOUND -- he fights only on stage, never a foot into a corridor. In
    // a room he hunts the player down. Batch 157 (owner): a player OFF-stage (in a corridor) can no
    // longer just bow-spam him from the doorway -- if Leo can be seen from the corridor he slips a
    // step DEEPER into his room to break the sightline (out of view already, he simply waits for
    // the player to come back and play). He never leaves the room to do it.
    if(m.artifactKind == AK_LEO && m.aware) {
        int pcRoom = roomIndexOf(d, d.player->row, d.player->col);
        int myRoom = roomIndexOf(d, m.row, m.col);
        if(pcRoom != myRoom) {
            // b449 (owner round-34: "instead of making leo run from the player when the player is
            // not in the room yet, simply make leo invincible"): off his stage the player can't
            // touch him (leoUntouchable in applyPlayerAttackMods), so Leo has no reason to slip
            // away or break sightline. He plants himself and watches -- exactly like Gary while his
            // Pokemon fight -- until the player steps onto the stage. (Replaces the b157/b222
            // slip-deeper reposition, which the owner found unsatisfying.)
            return d.map[m.row][m.col];
        }
        Cell next = telepathicNextCell(m, d);
        if(!(next.row == d.player->row && next.col == d.player->col)
           && roomIndexOf(d, next.row, next.col) < 0)
            return d.map[m.row][m.col]; // that step leaves the stage: he declines
        return next;
    }
    // Gary the champion (batch 114; batch 164 owner: "he should not run away until he is
    // vulnerable"). While his Pokemon fight he is UNTOUCHABLE, so he has no reason to flee -- he
    // plants himself and watches, never backing off, never keep-distancing his way clean out of
    // the room (a logged run had him do exactly that). Only once BEATEN (guardState 3) do his
    // refreshed fearTurns route him through the flee path above ("GET HIM!").
    if(m.artifactKind == AK_GARY && m.guardState < 3 && m.aware) {
        return d.map[m.row][m.col]; // stand and watch -- no backing off until beaten
    }
    // b581 (owner round-45 #15): the Witch-King never faces the player himself if he can help it.
    // Once he has bent a mind (guardState 1, the mask-lift latch), he RUNS -- smartFleeStep, real
    // corridors, never a wall -- unless a thrall he controls stands between him and the player
    // (wraithShielded). While a meat shield screens him he falls through to the ordinary hunt and
    // presses in behind it. His mind-bending itself lives in TurnHandler; here he only skulks.
    if(m.artifactKind == AK_ONE_RING && m.aware && m.guardState == 1 && !wraithShielded(m, d)) {
        // b585 (owner round-46: "his fleeing isn't intelligent -- he got stuck against a wall and
        // didn't fight back"): a coward who CANNOT run makes his stand. If smartFleeStep can give no
        // ground (returns his own cell -- cornered) or the player is already on him (adjacent), he
        // stops cowering and falls through to the ordinary hunt (which attacks an adjacent player).
        Cell flee = smartFleeStep(m, d);
        bool cornered = (flee.row == m.row && flee.col == m.col);
        bool adjacent = max(abs(m.row - d.player->row), abs(m.col - d.player->col)) <= 1;
        if(!cornered && !adjacent) {
            return flee;
        }
    }
    // Batch 256 (owner): the Samyang Buldak SAVORS its work. While the player is on fire,
    // half its actions it backs off (MkLeo's patience, borrowed) and just watches the
    // flames do the cooking; the other half it presses in as usual. The burn guttering
    // out puts it straight back to business. (b645: its ranged CURTAIN -- which no longer
    // needs the player alight -- lives in applyPlayerAttackMods.)
    if(m.artifactKind == AK_BULDAK && m.aware && d.player->pcBurnTurns > 0
       && generateValue(0, 99) < BULDAK_WATCH_PCT) {
        // Announce the savoring once per life (guardState bit 1 -- bit 0 is the dump latch).
        if(!(m.guardState & 2) && d.player->visible[m.row][m.col].hardness == LIT_HARDNESS) {
            const_cast<Monster&>(m).guardState |= 2;
            setMessageColor(COLOR_RED, "the Buldak draws back to watch you burn...");
            debugLogEvent("BULDAK burn-watch begins");
        }
        int cur = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
        if(cur < BULDAK_WATCH_DIST) {
            int bestR = m.row, bestC = m.col, bestDist = cur;
            for(int i = m.row - 1; i <= m.row + 1; i++) {
                for(int j = m.col - 1; j <= m.col + 1; j++) {
                    if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) { continue; }
                    if(d.map[i][j].hardness != 0 || d.map[i][j].entity) { continue; }
                    int dist = max(abs(i - d.player->row), abs(j - d.player->col));
                    if(dist > bestDist) { bestDist = dist; bestR = i; bestC = j; }
                }
            }
            return d.map[bestR][bestC]; // give ground (or hold, if boxed in), watching
        }
        return d.map[m.row][m.col]; // far enough back -- it stands and watches you cook
    }
    // Sturm the Meteor Caller (batch 139/156, b228 rework): he bombards from range, he does NOT
    // brawl -- UNTIL the player engages him personally (adjacent) or his nearby screen is gone
    // (sturmFightsBack), at which point he turns and fights (falls through to the ordinary hunt
    // below and closes for melee). While his troops still screen him he keeps at
    // least STURM_KEEP_DIST away, backing off with mimic-style pathing (smartFleeStep: real
    // corridors and the far side of the floor, never jamming into a dead wall -- owner: "he backs
    // himself into walls"). Telepathic, so he kites even without line of sight; the meteors
    // (TurnHandler) are the fight, and the player has to cross his crater field to reach him.
    if(m.artifactKind == AK_STURM && m.aware && !sturmFightsBack(d, m)) {
        int cur = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
        if(cur < STURM_KEEP_DIST) {
            return smartFleeStep(m, d);
        }
        return d.map[m.row][m.col]; // far enough back -- he commands, watching
    }
    // The Keeper of the Archives (batch 113): a stationary sentry. It holds its ground and
    // works the ledger-bow until the player closes to ARCHIVE_MELEE_DIST -- only then does
    // it walk them down (falls through to the ordinary hunt below).
    // b759: ...unless it is holding THE CLOSE, the card it files against a bow build. Then it does
    // not hold ground at all -- it falls through to the ordinary hunt and walks the player down.
    if(m.artifactKind == AK_ARCHIVES && m.aware && canSeePlayer(m, d)
       && !archivesHolds(m, ARCHIVE_CARD_CLOSE)
       && max(abs(m.row - d.player->row), abs(m.col - d.player->col)) > ARCHIVE_MELEE_DIST) {
        return d.map[m.row][m.col];
    }
    // The elven deadeye (Infinity-Enchanted Bow guardian) is a fleeing sniper: while it has
    // the player in sight it NEVER closes the gap -- half the time it backs away (opening
    // the range its bow covers), otherwise it holds its ground with the bow trained. Its
    // shot itself is handled by archerTryShoot before movement is ever consulted.
    if(m.artifactKind == AK_INFINITY && m.aware && canSeePlayer(m, d)) {
        int curDist = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
        int bestR = m.row, bestC = m.col, bestDist = curDist;
        for(int i = m.row - 1; i <= m.row + 1; i++) {
            for(int j = m.col - 1; j <= m.col + 1; j++) {
                if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) { continue; }
                if(d.map[i][j].hardness != 0 || d.map[i][j].entity) { continue; }
                int dist = max(abs(i - d.player->row), abs(j - d.player->col));
                if(dist > bestDist) { bestDist = dist; bestR = i; bestC = j; }
            }
        }
        // Batch 255 (owner: "when elven deadeye is backed against a wall it cannot
        // attack"): pinned INSIDE the bow's minimum with no step that opens the range,
        // the sniper stops being a sniper -- it does NOT return here, falling through
        // to the ordinary hunt to fight at hand-strokes rather than stand and be carved.
        if(!(bestDist == curDist && curDist < ARCHER_MIN_RANGE)) {
            if(generateValue(0, 99) < GUARD_INFINITY_RETREAT_PCT && bestDist > curDist) {
                return d.map[bestR][bestC];
            }
            return d.map[m.row][m.col]; // hold position -- it will not approach
        }
    }
    // Batch 179 (owner spec): an OPPORTUNIST picks its moment. Aware but uncommitted, it
    // hangs OPP_LURK_DIST out of reach and watches ("...lurks just out of reach...", once,
    // when the player can see it). It COMMITS the moment the player is ENGAGED (a live
    // hostile adjacent to them), bloodied below half, or has wounded IT (a lurker you shoot
    // doesn't keep posing for target practice). Cornered -- no step that opens the gap --
    // it turns and FIGHTS (owner spec: falls through to the ordinary hunt below).
    if((m.traits & OPPORTUNIST) && m.aware) {
        bool engaged = false;
        for(int i = d.player->row - 1; i <= d.player->row + 1 && !engaged; i++) {
            for(int j = d.player->col - 1; j <= d.player->col + 1 && !engaged; j++) {
                if(i == d.player->row && j == d.player->col) { continue; }
                if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) { continue; }
                Entity* e = d.map[i][j].entity;
                if(e && e != (Entity*) &m && !e->dead && e != (Entity*) d.shopkeeper
                   && !((Monster*) e)->friendly) {
                    engaged = true; // the player's hands are full -- the moment has come
                }
            }
        }
        bool committed = engaged
                      || d.player->HP * 2 < d.player->maxHP
                      || (m.spawnHP > 0 && m.HP < m.spawnHP);
        // b837 (owner round-81 #4: "lurking enemies (intelligent ones, at least) should be aware
        // of the player's attack range -- right now if the player has a halberd they can just
        // repeatedly use the ranged attack and kill it without it ever attacking back. Lurking
        // enemies should stay exactly one tile further than the player's max melee range"). The
        // ring was a flat OPP_LURK_DIST 3, and b820's halberd thrust reaches exactly 3: the lurker
        // stood in the one spot the haft could reach and posed. A THINKING lurker now reads the
        // weapon (playerMeleeReach -- the thrust, the Soulsword's wave, the gauntlets' extra row,
        // the same number Meta Knight's bullet hell keeps clear of) and hangs one tile past it.
        // A dull one keeps the old flat ring: it has no idea what a halberd is.
        int lurkDist = (m.traits & INTELLIGENCE) ? playerMeleeReach(d.player) + 1 : OPP_LURK_DIST;
        if(!committed) {
            int cur = max(abs(m.row - d.player->row), abs(m.col - d.player->col));
            if(cur <= lurkDist) {
                // Announce the lurk ONCE per life (guardState bit 4 -- bits 1/2 belong to
                // the SKITTISH/FRENZY latches; opportunists are plain AK_NONE monsters).
                if(!(m.guardState & 4)
                   && d.player->visible[m.row][m.col].hardness == LIT_HARDNESS) {
                    const_cast<Monster&>(m).guardState |= 4;
                    setMessageColor(COLOR_YELLOW, "%s lurks just out of reach...",
                                    cleanName(m.name).c_str());
                    debugLogEvent("OPPORTUNIST %s lurks at range %d",
                                  cleanName(m.name).c_str(), cur);
                }
                if(cur == lurkDist) {
                    return d.map[m.row][m.col]; // the watching distance: hold here
                }
                // Too close: open the gap back to the lurk ring.
                int bestR = m.row, bestC = m.col, bestDist = cur;
                for(int i = m.row - 1; i <= m.row + 1; i++) {
                    for(int j = m.col - 1; j <= m.col + 1; j++) {
                        if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) { continue; }
                        if(d.map[i][j].hardness != 0 || d.map[i][j].entity) { continue; }
                        int dist = max(abs(i - d.player->row), abs(j - d.player->col));
                        if(dist > bestDist) { bestDist = dist; bestR = i; bestC = j; }
                    }
                }
                if(bestDist > cur) {
                    return d.map[bestR][bestC]; // slip back out of reach
                }
                // Cornered: nowhere to give ground -- it turns and fights (fall through).
            }
            // Farther than the ring: the ordinary hunt below closes it to the ring one
            // step at a time (the cur == lurkDist hold above stops it there).
        }
    }
    if(m.traits & ERRATIC && generateValue(0, 1)) {
        return erraticNextCell(m, d, true); // an erratic lunge may dig through rock
    }
    // b797 (owner round-76): the GRUDGE SAPPER digs to where you WERE, then hunts. On first
    // awareness it snapshots the player's tile (guardAim -- ground the player has certainly
    // just seen and will not long occupy) and sign-steps toward it, digging (TUNNELING
    // resolves the rock in TurnHandler). Arriving beside the anchor -- or running out of
    // ASC_SAPPER_PATIENCE -- latches guardState2 and it chases like any telepath from then
    // on: the b254/b342 zombie-flanker lesson, a route preference with a hard commit, so it
    // always eventually ARRIVES. State rides the saved guardState scratch (ascent verbs'
    // contract); the const_cast is the b772 opportunist-latch precedent one screen up.
    if(m.aware && !(m.guardState2 & 1) && ascentKindOf(m) == ASC_SAPPER) {
        Monster& mm = const_cast<Monster&>(m);
        if(mm.guardAimR < 1) { mm.guardAimR = d.player->row; mm.guardAimC = d.player->col; }
        mm.guardState++;
        bool arrived = max(abs(m.row - m.guardAimR), abs(m.col - m.guardAimC)) <= 1;
        if(arrived || m.guardState > ASC_SAPPER_PATIENCE) {
            mm.guardState2 |= 1; // the flank is achieved (or abandoned): hunt, forever
            debugLogEvent("ASCENT sapper commits to the hunt (%s after %d actions)",
                          arrived ? "arrived behind" : "patience out", m.guardState);
        } else {
            int rr = m.row + ((m.guardAimR > m.row) - (m.guardAimR < m.row));
            int cc = m.col + ((m.guardAimC > m.col) - (m.guardAimC < m.col));
            if(rr >= 1 && rr <= MAX_USE_ROW && cc >= 1 && cc <= MAX_USE_COL
               && d.map[rr][cc].hardness != BORDER_HARDNESS) {
                return d.map[rr][cc]; // rock is fine: the dig machinery eats it
            }
            mm.guardState2 |= 1; // wedged against the frame: give up the route, hunt
        }
    }
    if(m.traits & TELEPATHY || canSeePlayer(m, d)) {
        // Batch 74 (owner spec): a SMART monster doesn't beat on a raised shield -- standing
        // at the braced facing, it spends its step CIRCLING to an open tile that still touches
        // the player but sits outside the arc, and swings from there next action. The player
        // answers by re-facing ('s'), a real duel of footwork; the mirrored greatshield leaves
        // nothing to circle to, dumb brutes never think of it -- and since batch 111 the
        // TOWER's one hinge-gap (directly behind the facing) is exactly what a thinker
        // circles to: the arc test below finds it without any special case.
        if((m.traits & INTELLIGENCE) && m.aware && d.player->blocking
           && max(abs(m.row - d.player->row), abs(m.col - d.player->col)) == 1
           && attackerInBlockArc(*d.player, m.row, m.col)) {
            Cell flank[8]; int nf = 0;
            for(int i = d.player->row - 1; i <= d.player->row + 1; i++)
                for(int j = d.player->col - 1; j <= d.player->col + 1; j++) {
                    if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                    if(i == d.player->row && j == d.player->col) continue;
                    if(max(abs(i - m.row), abs(j - m.col)) > 1) continue; // one step only
                    if(d.map[i][j].hardness != 0 || d.map[i][j].entity) continue;
                    if(attackerInBlockArc(*d.player, i, j)) continue; // still covered: no gain
                    flank[nf++] = d.map[i][j];
                }
            if(nf > 0) return flank[generateValue(0, nf - 1)];
        }
        return telepathicNextCell(m, d);
    }

    // Can't see the player: wander rather than standing still. Smart monsters remember
    // where they have walked and sweep onto fresh ground; everyone else drifts randomly
    // (only erratic monsters may tunnel while wandering -- a purely tunneling monster
    // stays on floor until it actually spots the player).
    if(m.traits & INTELLIGENCE) return wanderNextCell(m, d);
    return erraticNextCell(m, d, m.traits & ERRATIC);
}

// b273 (owner: "in one run leo left his room -- shouldn't be possible"): the b117 stage
// bound lived inside the AWARE branch, so a pre-sighting Leo WANDERED off his arena like
// any idle monster (logged: spawned in room 9 at col 93, sighted at col 60). The bound is
// now unconditional: whatever path proposed the step -- wander, flee, erratic, mask-blind
// drift -- a step off the room he stands in is declined. The attack step (onto the player)
// stays legal, so he can still strike a doorway-camper from the stage's edge.
// b772: the flanker's circling step. Returns `want` unchanged whenever the flanker should just
// close (nobody else is engaged, it is already in contact, it has come round to open ground, or it
// has run out of patience); otherwise a sidestep that keeps FLANK_HOLD_DIST and opens the angle.
//
// Three things it must NOT do, each learned the expensive way in an earlier round:
//   * never stall forever -- FLANK_PATIENCE bounds the circling, because a foe that never commits
//     is a foe the player walks away from (b692's Meta Knight stall);
//   * never degenerate on a shared row or column -- the greedy decoy step did exactly that in
//     b676, so ties break on the bearing that is turning, not on scan order;
//   * never wander backwards out of the fight -- candidate steps are drawn from the ring at
//     FLANK_HOLD_DIST, so it orbits rather than retreats.
static Cell flankerStep(const Monster& m, const Dungeon& d, const Cell& want) {
    const PC* pc = d.player;
    int pr = pc->row, pc_ = pc->col;
    int myDist = max(abs(m.row - pr), abs(m.col - pc_));
    if(myDist <= 1) { return want; } // already in contact: fight, don't dance
    // Who is already engaged? Bearings around the player, as 8-way offsets.
    int engR[8], engC[8], engN = 0;
    for(int i = 0; i < d.numMons && engN < 8; i++) {
        const Monster& o = d.monsters[i];
        if(&o == &m || o.dead || o.friendly || o.disguised) { continue; }
        if(max(abs(o.row - pr), abs(o.col - pc_)) != 1) { continue; }
        engR[engN] = o.row; engC[engN] = o.col; engN++;
    }
    if(engN == 0) { return want; } // nobody holding the line: close normally, this is its turn
    // How far (in tiles) is the tile it WANTS from the nearest engaged ally? If the step it already
    // means to take is itself a clean bearing, take it -- the flanker is not contrarian, it just
    // will not stack.
    auto gapFrom = [&](int r, int c) {
        int g = 99;
        for(int i = 0; i < engN; i++) { g = min(g, max(abs(r - engR[i]), abs(c - engC[i]))); }
        return g;
    };
    if(gapFrom(want.row, want.col) >= FLANK_BEARING_GAP) { return want; }
    // Patience: measured on the flanker's OWN distance-holding, recomputed each call from how long
    // the fight has run rather than stored -- guardAdjTurns is a guardian field and this is rabble.
    if(d.totalPlayerTurns > 0 && (d.totalPlayerTurns % (FLANK_PATIENCE * 2)) >= FLANK_PATIENCE) {
        return want; // the window where it commits anyway, so a flanker is never merely ignorable
    }
    // Circle: among its own 8 neighbours, take the open one that holds FLANK_HOLD_DIST from the
    // player and stands furthest from every engaged ally. Ties go to the step that also reduces
    // distance to the player, so the orbit tightens instead of drifting.
    int bestR = -1, bestC = -1, bestGap = gapFrom(m.row, m.col), bestClose = myDist;
    for(int dr = -1; dr <= 1; dr++) {
        for(int dc = -1; dc <= 1; dc++) {
            if(dr == 0 && dc == 0) { continue; }
            int r = m.row + dr, c = m.col + dc;
            if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) { continue; }
            if(d.map[r][c].hardness != 0) { continue; }
            if(d.map[r][c].entity) { continue; }
            int dist = max(abs(r - pr), abs(c - pc_));
            if(dist < FLANK_HOLD_DIST) { continue; } // never step into the crowd it is avoiding
            int gap = gapFrom(r, c);
            if(gap > bestGap || (gap == bestGap && dist < bestClose)) {
                bestGap = gap; bestClose = dist; bestR = r; bestC = c;
            }
        }
    }
    if(bestR < 0) { return want; } // nowhere to circle -- a corridor. Wait behind; that is correct.
    return d.map[bestR][bestC];
}

// b777 (owner round-71 #7): "enemies should pathfind around rearguard lantern if they can, right
// now they just get stuck." b702's ward refused the tile and left the mover standing where it was,
// which is a correct RULE and hopeless BEHAVIOUR -- a hunter that balks and never looks sideways
// spends the whole burn time rooted, and the bar reads as a bug rather than as light. It routes
// now: of the eight steps available, take the one the PATHFINDER likes best that is not in the
// light. Using the distance maps the ordinary hunt already walks means "around" means around by
// the real map -- a doorway, a pillar, the long way through the next room -- and not by a
// straight-line guess that walks into a wall. Returns false when nothing out of the light makes
// progress (a one-wide corridor is the case), and then the mover wades through instead: see the
// half-pace toll at the monster action seam in TurnHandler.
static bool wardDetour(const Monster& m, const Dungeon& d, int* outR, int* outC) {
    int** dist = (m.traits & TUNNELING) ? d.tunnelDists : d.nonTunnelDists;
    if(!dist || !d.player) { return false; }
    // The detour scores by DISTANCE TO THE PLAYER, so it is only meaningful for something coming
    // for the player. A fleeing body wants the opposite and a body that has not noticed you wants
    // neither -- routing either of them by this metric would turn them around. They wade instead,
    // which is the honest outcome: the light is in their way, it is not a fence.
    if(!m.aware || m.fearTurns > 0) { return false; }
    int here = dist[m.row][m.col];
    int bestR = -1, bestC = -1, best = 0;
    for(int dr = -1; dr <= 1; dr++) {
        for(int dc = -1; dc <= 1; dc++) {
            if(dr == 0 && dc == 0) { continue; }
            int r = m.row + dr, c = m.col + dc;
            if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) { continue; }
            if(d.map[r][c].hardness != 0) { continue; }    // a detour walks; it does not stop to dig
            if(beamWardHoldsAt(d, r, c)) { continue; }     // that one is still in the light
            Entity* e = d.map[r][c].entity;
            if(e && e != (Entity*) d.player) { continue; } // somebody is already standing there
            if(bestR < 0 || dist[r][c] < best) { best = dist[r][c]; bestR = r; bestC = c; }
        }
    }
    if(bestR < 0 || best >= here) { return false; } // nothing out of the light gets it closer
    *outR = bestR;
    *outC = bestC;
    return true;
}

Cell calculateNextCell(const Monster& m, const Dungeon& d) {
    Cell next = nextCellUnfiltered(m, d);
    // b668 (owner round-55): Meta Knight may not leave his arena BY ANY ROUTE. The cape sites
    // were fenced one at a time (b665/b667/b668), but his ordinary walk was never fenced at all
    // -- and a duel whose walls only hold the player is not a sealed room. Unlike Leo's bound
    // below there is no attack-step exception: once the arena is sealed the player is inside it,
    // so a step out is never a step onto them.
    if(m.artifactKind == AK_METAKNIGHT && d.mkArenaR0 >= 0
       && !mkArenaHoldsAt(d, next.row, next.col)) {
        return d.map[m.row][m.col];
    }
    // b702 (owner round-58 #2): the bullseye lantern's BAR OF LIGHT. It goes here, in the one
    // filter every proposed step funnels through, for exactly the reason b668 spells out -- a bound
    // written on the paths you happen to be thinking about is not a bound. Three exemptions: the
    // boss and the artifact guardians (a set-piece must not be penned by a lamp), and friendlies
    // (an ally fenced out of the fight is a bug, not a tactic).
    // b777 (owner round-71 #7): the bar no longer STOPS anything -- it turns pursuit and it drags.
    // First ask whether there is a way round (wardDetour, above); if there is, take it. If there is
    // not -- a corridor, a doorway, a body in every other tile -- the mover wades straight through
    // and the light bills it half its pace (TurnHandler's action seam). Which means the lantern
    // still buys the retreat b702 built it for, but by costing a chase its LINE and its TEMPO
    // rather than by nailing bodies to the floor.
    if(d.beamWardTurns > 0 && !m.isBoss && m.artifactKind == AK_NONE && !m.friendly
       && beamWardHoldsAt(d, next.row, next.col)) {
        int wr = 0, wc = 0;
        if(wardDetour(m, d, &wr, &wc)) {
            debugLogEvent("LIGHT %s routed around the bar of light -- (%d,%d) instead of (%d,%d)",
                          cleanName(m.name).c_str(), wr, wc, next.row, next.col);
            next = d.map[wr][wc];
        } else {
            debugLogEvent("LIGHT %s has no way round the bar of light -- wading through (%d,%d)",
                          cleanName(m.name).c_str(), next.row, next.col);
        }
    }
    // b772 (owner round-67 #13): A FLANKER WILL NOT QUEUE. While another hostile is already in
    // contact with the player, it declines to walk into contact itself and circles at
    // FLANK_HOLD_DIST instead, working around to a bearing the engaged ally does not hold. In the
    // open that turns "they fall one by one in duels" into being surrounded; in a CORRIDOR there is
    // no tile to circle to, so it simply waits behind -- holding a doorway stays exactly the tactic
    // it always was, which is deliberate. It goes HERE, in the funnel b668 named, and not at the
    // handful of movement sites that happen to come to mind.
    if((m.traits & FLANKER) && !m.friendly && !m.isBoss && m.artifactKind == AK_NONE
       && !m.dead && m.aware && d.player) {
        Cell hold = flankerStep(m, d, next);
        if(hold.row != next.row || hold.col != next.col) { return hold; }
    }
    if(m.artifactKind == AK_LEO
       && !(next.row == d.player->row && next.col == d.player->col)) {
        int myRoom = roomIndexOf(d, m.row, m.col);
        if(myRoom >= 0 && roomIndexOf(d, next.row, next.col) != myRoom) {
            return d.map[m.row][m.col];
        }
    }
    return next;
}
