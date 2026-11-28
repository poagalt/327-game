#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ncurses.h>

#include "DungeonGenerator.hpp"
#include "Queue.hpp"
#include "GeneralUtil.hpp"
#include "PathFinding.hpp"
#include "TurnHandler.hpp"
#include "Items.hpp"
#include "GameConstants.hpp"
#include "MonsterAI.hpp"
#include "Render.hpp"
#include "Sound.hpp"
#include "Shop.hpp"
#include "DebugLog.hpp"
#include "Guardians.hpp"
#include "SaveState.hpp"
#include "TurnInternal.hpp"
#include "Ascent.hpp" // crown_ascent_v2: the climb out

// b809 (owner round-79 #4): has the "You can't charge behind your shield!" refusal already been
// said since the stance went up? Purely a talk-once latch -- it holds no game state, so it is
// deliberately not a PC field and never saved (a load simply lets the line be said once more).
static bool g_chargeShieldTold = false;

// A floor is "cleared" once every REAL (non-shade) monster is dead -- risen shades no longer
// count, so the layer-cleared fanfare fires when the living roster falls and shades that rise
// afterward (indefinitely) neither block nor re-trigger it. The boss counts as a real monster
// (its floor is never "cleared" -- it is won).
static bool allRealMonstersDead(const Dungeon &d)
{
    if (d.numMons <= 0)
        return false;
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && !d.monsters[i].isShade && !d.monsters[i].friendly)
            return false;
    return true;
}

// b311 (owner): Gary's arena is a room fight the player MAY quit -- but leaving forfeits the
// progress. Called once per player action from the postlude: if the player has stepped OUT of
// Gary's room while a Pokemon still stands (guardState 1 = Blastoise, 2 = Mewtwo), Gary recalls
// it ("___, return!"), rewinds himself to guardState 0 (re-entry re-sends Blastoise at full HP
// via a fresh garySendOut -- "fully healed, stats reset"), and waits. Never fires once both have
// fainted (guardState 3: he is a fleeing pushover -- nothing left to reset).
static void garyStageReset(Dungeon &d)
{
    Monster *gary = NULL;
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && d.monsters[i].artifactKind == AK_GARY)
        {
            gary = &d.monsters[i];
            break;
        }
    if (!gary || gary->guardState < 1 || gary->guardState > 2)
        return; // no Gary, or he's waiting (0) / already beaten (3)
    int garyRoom = roomIndexOf(d, gary->row, gary->col);
    if (garyRoom < 0)
        return; // corridor-spawned Gary: no arena to leave
    if (roomIndexOf(d, d.player->row, d.player->col) == garyRoom)
        return; // still on the stage -- the duel goes on
    const char *nm = NULL;
    for (int i = 0; i < d.numMons; i++)
    {
        Monster &m = d.monsters[i];
        if (m.dead)
            continue;
        if (m.artifactKind == AK_BLASTOISE || m.artifactKind == AK_MEWTWO)
        {
            nm = (m.artifactKind == AK_BLASTOISE) ? "Blastoise" : "Mewtwo";
            d.map[m.row][m.col].entity = NULL;
            m.dead = 1;
            d.deadMons++;
            m.guardState2 = 0; // drop any pending future-sight / liquidation soak with the recall
        }
    }
    gary->guardState = 0; // rewind: re-entering the room re-sends Blastoise, full HP
    if (nm)
    {
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "GARY: \"%s, return!\"", nm);
        messageWaitMore();
    }
    setMessageColor(COLOR_MAGENTA, "The Champion awaits your return to challenge.");
    debugLogEvent("GUARD Gary: player left the arena -- Pokemon recalled, duel reset");
}

// b477 (owner round-36): is the player within one tile of the bloon's FRONT anchor -- the only
// cell from which the generic shove path can step onto the player and attack? When true the turn
// falls through to that shove path (unchanged); when false the b477 locomotion intercept
// pivots/steps the blimp toward the player.
// b540 (owner round-43): this was formerly bloonPlayerAdjacent, and returned true for ANY body
// cell within a tile of the player. That FROZE the blimp when the player tucked in behind/beside
// the tail (e.g. above/below the trailing '<'/'>' when it marched sideways): the shove path can
// only fire off the anchor, so with the anchor 2+ cells away the distance map pointed it backward
// onto its own body, which reads as occupied -- it dithered in place instead of turning around.
// Gating on the anchor alone lets the intercept run in exactly that case, pivoting the blimp to
// swing its front (and its shove) around to catch the player, as the owner asked.
static bool bloonAnchorAdjacent(const Dungeon &d, const Monster *mon)
{
    return max(abs(d.player->row - mon->row), abs(d.player->col - mon->col)) <= 1;
}

// b505 (owner round-39): resample the chime of warning's radar blip -- the nearest living, hostile,
// non-disguised foe on the floor. Held between samples so the chime pings every CHIME_UPDATE_TURNS
// actions rather than tracking live (a WARNING of the bearing, not a perfect tail). chimeBlipR < 0
// when no foe or awaiting the first fix (fresh floor / just equipped). Same filter as the sidebar
// readout: a disguised mimic reads as bait, never a blip.
static void updateChimeBlip(Dungeon &d)
{
    if (!d.player || !playerHasEquipped(*d.player, "Chime of warning")) { d.chimeBlipR = -1; d.chimeBlipMonIdx = -1; return; }
    // b534 (owner round-42): the radar stays dark on EVERY floor until the player has traded
    // with Henrick (so arriving on a new floor doesn't hand them the nearest foe's bearing
    // before they've dealt with him). henrickTraded latches on the first shop buy/sell.
    if (!d.henrickTraded) { d.chimeBlipR = -1; d.chimeBlipMonIdx = -1; return; }
    if (d.chimeBlipR >= 0 && d.totalPlayerTurns % CHIME_UPDATE_TURNS != 0)
    { // hold between pings -- but only while the sampled BODY is still a live threat. b792
      // (owner round-76, the ghost '?'): a held sample whose source died (killEntity's clear
      // catches most, but a load/army rebuild can strand one) painted an empty tile for up
      // to two more actions, and the hold itself refused the resample that would fix it.
        const Monster *src = (d.chimeBlipMonIdx >= 0 && d.chimeBlipMonIdx < d.numMons)
                           ? &d.monsters[d.chimeBlipMonIdx] : NULL;
        if (src && !src->dead && !src->friendly && !src->disguised) { return; }
        // else: fall through and resample NOW
    }
    int best = -1, bestD = 0;
    for (int i = 0; i < d.numMons; i++)
    {
        const Monster &m = d.monsters[i];
        if (m.dead || m.friendly || m.disguised || m.artifactKind == AK_DUMMY) { continue; }
        int dr = abs(m.row - d.player->row), dc = abs(m.col - d.player->col);
        int dist = dr > dc ? dr : dc;
        if (dist > CHIME_MARKER_MAX_RANGE) { continue; } // b521: the radar reaches only so far
        if (best < 0 || dist < bestD) { best = i; bestD = dist; }
    }
    if (best < 0) { d.chimeBlipR = -1; d.chimeBlipMonIdx = -1; return; }
    d.chimeBlipR = d.monsters[best].row;
    d.chimeBlipC = d.monsters[best].col;
    d.chimeBlipMonIdx = best;
    d.chimeBlipGlyph = '?'; // b521 (owner round-41): a warning, not a scouting report -- the blip
                            // hides the foe's identity behind a '?' (and Render only paints it while
                            // no foe stands in the player's own sight, so it can't be 'L'-inspected).
}

// b776 (owner round-70 #1): "if a tank class monster misses a hit on a player it should reset the
// shaking shield counter". b282 made the guard-crush a TWO-BEAT telegraph -- the titan's first smash
// BENDS the braced frame (PC::guardWeakened, the "your arms shake" warning) and its NEXT one rips
// the stance down. But the bend was only ever cleared by that tear-down or by a fresh 's' brace, so
// a blow that never arrived still left the player standing on a bent frame: dodge the follow-up, or
// have the Gatito turn it cold, and the warning simply sat there waiting for whatever landed next,
// however many turns later. A telegraph that a whiff does not reset is not a telegraph, it is a debt.
//
// ONE function so every path that can fail to land shares the rule (the standing lesson from rounds
// 65-67: a bound enforced on some paths and not its siblings). Called from the evade branch and from
// the negated-blow branch; the tear-down and the fresh brace keep their own resets.
static void titanWhiffStraightensGuard(Dungeon &d, Monster *attacker, const char *how)
{
    if (!d.player || d.player->guardWeakened <= 0) { return; }
    if (!((attacker->traits & CRUSHER) || attacker->isBoss)) { return; }
    bool braced = d.player->blocking != 0;
    d.player->guardWeakened = 0;
    // Announce only while the stance is actually up: a planted shield drops on any step, which can
    // leave the bend behind it, and "behind the shield" would be a lie about a shield on your back.
    // (The reset itself is right either way -- the blow did not land.)
    if (braced && !attacker->dead) // a Gatito riposte can fell the titan on the blow it turned aside
    {
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "%s's blow finds nothing -- you set your feet again behind the shield.",
                        cleanName(attacker->name).c_str());
    }
    debugLogEvent("CRUSH %s whiffed (%s) -- brace straightened, guardWeakened reset",
                  cleanName(attacker->name).c_str(), how);
}

// b480 (owner round-36): the Heart floor's introduction. ONE hidden shard makes itself known in
// the player's sight. b616 (owner round-49 #6): this is a DRAMATIC blocking beat now, not a passive
// glint -- the "deeper stench" line holds for a keypress (messageWaitMore), then the world FREEZES
// and the nearest in-view shard's tile blinks bold blue exactly twice while "What's that?" hangs
// over the feed (blinkShardReveal), pointing the player at the first shard to seek. If no shard is
// in view, the nearest is relocated into a random visible ROOM-floor tile first, so the reveal
// always lands. (The per-turn passive glints in runGame keep hinting at the rest afterward.)
static void heartRevealIntroShard(Dungeon *d)
{
    int inView = -1, bestDist = ROWS + COLS; // b616: pick the NEAREST in-view shard (owner: "nearest")
    for (int k = 0; k < d->heartShardCt; k++)
    {
        int sr = d->heartShardR[k], sc = d->heartShardC[k];
        // b508: the reveal obeys the same "tile must be completely clear" rule as every other
        // shard flash -- a hidden shard covered by a body or an item isn't hidden.
        if (d->player->visible[sr][sc].hardness == LIT_HARDNESS
            && !d->map[sr][sc].entity && !d->map[sr][sc].item)
        {
            int dist = max(abs(sr - d->player->row), abs(sc - d->player->col));
            if (dist < bestDist) { bestDist = dist; inView = k; }
        }
    }
    if (inView < 0 && d->heartShardCt > 0)
    {
        for (int tries = 0; tries < 500; tries++)
        {
            int rr = generateValue(1, MAX_USE_ROW), cc = generateValue(1, MAX_USE_COL);
            if (d->player->visible[rr][cc].hardness != LIT_HARDNESS) continue;
            if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].item || d->map[rr][cc].entity) continue;
            if (rr == d->player->row && cc == d->player->col) continue;
            // b523 (owner round-41: "the FIRST heart of the ocean shard somehow spawned in a
            // corridor"): the reveal relocates shard[0] into view, but it only checked
            // hardness==0 -- so it could drop the first shard onto a visible CORRIDOR cell (a '#'
            // that placeHeartShards' b510 room-only rule already forbids). Require the '.' room-
            // floor glyph here too (which also rules out stairs and rock). If no room floor is in
            // sight this arrival, the loop just finds none and the shard stays at its valid spot.
            if (d->map[rr][cc].type != '.') continue;
            d->heartShardR[0] = rr; d->heartShardC[0] = cc; d->heartShardFlashed[0] = 0; inView = 0; break;
        }
    }
    if (inView >= 0)
    {
        messageWaitMore(); // b616: the stench line is acknowledged with a keypress first
        blinkShardReveal(*d, d->heartShardR[inView], d->heartShardC[inView]); // freeze + twice-blink
        d->heartShardFlashed[inView]++; // b482: the reveal counts toward the shard's flash cap
        // Leave "What's that?" hanging in the feed when control returns (the blink painted it live).
        setMessageColor(COLOR_BLUE, "What's that? Something glints in the dust nearby...");
    }
}

// Player death (batch 159): freeze on the KILLING BLOW. Repaint the layer the player fell on
// -- fog OFF, so an ambushing mimic or an archer that shot from outside the player's sight is
// revealed -- stamp the death text, and hold for a keypress BEFORE showEndScreen's cleared-
// layer recap cuts away (owner: deaths to sneakstrikes/off-screen shots used to snap straight
// to the layer view, which SKIPS the floor they actually died on since a death floor is never
// "cleared"). flushinp drops typed-ahead moves so the frame can't be skipped by a held key.
void playerDeath(const Dungeon &d, const char *outcome)
{
    msgCoalesceEnd(); // b203: show any queued monster-phase reports before the death freeze
    drawDungeon(d, 0);
    move(MESSAGE_ROW, 0);
    clrtobot();
    attron(COLOR_PAIR(COLOR_RED) | A_BOLD);
    printw("You have died. %s", outcome);
    attroff(COLOR_PAIR(COLOR_RED) | A_BOLD);
    move(STATUS_ROW, 0);
    printw("(press any key)");
    refresh();
    flushinp();
    getch();
    showEndScreen(d, outcome);
}

// Batch 266 (owner: "winscreen should not jump straight to layer review... display win
// screen first on layer 9"). The win mirrors playerDeath's freeze: repaint the boss floor
// (never marked "cleared", so showEndScreen's review omits it -- the player would otherwise
// never see where they won), stamp the triumph, and hold for a keypress BEFORE the layer
// recap and stats. flushinp drops typed-ahead moves so the frame can't be skipped.
static void playerWin(const Dungeon &d, const char *outcome)
{
    msgCoalesceEnd(); // show any queued final-blow reports before the freeze
    drawDungeon(d, 0); // fog OFF: the whole boss floor, the slain Lord in plain view
    move(MESSAGE_ROW, 0);
    clrtobot();
    attron(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
    printw("%s", outcome);
    attroff(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
    move(STATUS_ROW, 0);
    printw("(press any key)");
    refresh();
    flushinp();
    getch();
    showEndScreen(d, outcome);
}

// b778 (owner round-72 #2): the OPENING barrage's warning. Sturm's RECURRING strikes paint a
// standing red footprint that holds while the fuse burns, and the player spends that fuse stepping
// off it. The opening one is the cutscene blast -- guaranteed, centred on the player -- so its
// telegraph is theatre rather than a dodge window: the footprint blinks where the rock is about to
// come down, and then it comes down. Painted by exactly the standing telegraph's rules (lit cells
// only, bodies keep their own glyph) so the two read as one language. animPause, not napms: a key
// mashed through the flourish is EATEN into a skip instead of buying a free step out of it (b675).
static void flashMeteorFootprint(Dungeon *d, int tr, int tc, int radius)
{
    for (int b = 0; b < STURM_FIRST_TELE_BLINKS; b++)
    {
        drawDungeon(*d, 1);
        attron(COLOR_PAIR(COLOR_RED) | A_REVERSE);
        for (int i = tr - radius; i <= tr + radius; i++)
        {
            for (int j = tc - radius; j <= tc + radius; j++)
            {
                if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                {
                    continue;
                }
                if (d->player->visible[i][j].hardness != LIT_HARDNESS)
                {
                    continue;
                }
                if (d->map[i][j].entity)
                {
                    continue;
                }
                mvaddch(i, j, (i == tr && j == tc) ? '*' : ':');
            }
        }
        attroff(COLOR_PAIR(COLOR_RED) | A_REVERSE);
        refresh();
        animPause(STURM_FIRST_TELE_ON_MS);
        drawDungeon(*d, 1);
        animPause(STURM_FIRST_TELE_OFF_MS);
    }
}

// Sturm the Meteor Caller (batch 139): resolve one meteor landing at (tr,tc), dealing `dmg`.
// Shatters all rock in a Chebyshev square of the given radius, deals `dmg` to every non-Sturm
// monster inside it, and (batch 166) a possibly-mitigated cut to the player: a shield braced
// OVERHEAD ('b', PC::meteorBrace) soaks its itemBlockPct off the blast. Repaints; if it kills the
// player it freezes the death. The caller must `return` from runGame when the player's HP hits 0.
static void sturmMeteorFalls(Dungeon *d, Monster *sturm, int tr, int tc, int radius, int dmg)
{
    int shattered = 0, cratered = 0;
    for (int i = tr - radius; i <= tr + radius; i++)
        for (int j = tc - radius; j <= tc + radius; j++)
        {
            if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                continue;
            if (d->map[i][j].hardness == BORDER_HARDNESS)
                continue; // the map's own frame is the one thing the sky cannot open
            // b778 (owner round-72 #2): "convert all tiles to '#' corridor to make it clear what
            // it hit". Rock still SHATTERS as it always did (hardness -> 0, the strike opens the
            // level); what is new is that ROOM FLOOR is rewritten to bare corridor too, so the
            // crater's reach stays legible on the map long after the flash is gone. Three glyphs
            // are load-bearing and are never overwritten: both stairs -- a meteor must not delete
            // the way down or the way back up -- and a gold pile, which lives in Cell::type and
            // would be SPENT by the rewrite. Nothing else in the game reads terrain by glyph:
            // rooms are rectangles (roomIndexOf), sight is a raycast, and PathFinding walks '#'
            // and '.' alike -- so the crater is a legibility change and not a structural one.
            if (d->map[i][j].type == '<' || d->map[i][j].type == '>'
                || d->map[i][j].type == GOLD_PILE_TYPE)
                continue;
            if (d->map[i][j].hardness > 0)
            {
                d->map[i][j].hardness = 0;
                shattered++;
            }
            if (d->map[i][j].type != '#')
            {
                d->map[i][j].type = '#';
                cratered++;
            }
        }
    bool hitPlayer = max(abs(d->player->row - tr), abs(d->player->col - tc)) <= radius;
    int playerDmg = dmg;
    bool braced = false;
    if (hitPlayer)
    {
        // A shield braced overhead soaks its block cut off the falling rock (owner b166).
        if (d->player->meteorBrace && itemBlocks(d->player->equipment[OFFHAND_SLOT]))
        {
            int soak = itemBlockPct(d->player->equipment[OFFHAND_SLOT], false);
            playerDmg = max(1, dmg - dmg * soak / 100);
            braced = true;
        }
        d->player->HP -= playerDmg;
        flagDamageFlash(d->player);
        coTrackDamage(d, playerDmg);
    }
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &om = d->monsters[i];
        if (om.dead || &om == sturm || om.disguised || om.artifactKind == AK_DUMMY)
            continue;
        if (max(abs(om.row - tr), abs(om.col - tc)) > radius)
            continue;
        om.HP -= dmg;
        flagDamageFlash(&om);
        // b791 (owner round-76): the blast speaks for every body it reaches, the same way the
        // spikeweed does -- a kill is heard anywhere, a survivor only where the player can see.
        // b802: one sight rule for the whole blast -- a survivor speaks only where the player
        // can see it, and a body they never saw dies unnamed.
        if (om.HP <= 0)
        {
            std::string who = passiveVictimName(*d, om); // before the corpse
            int bounty = killEntity(&om, d);
            setMessageColor(COLOR_GREEN, "%s is crushed under the meteor! (+%d gold)",
                            who.c_str(), bounty);
        }
        else if (playerSeesMonster(*d, om))
            setMessageColor(COLOR_YELLOW, "%s is battered by the falling rock! (-%d)",
                            cleanName(om.name).c_str(), dmg);
    }
    playSound(SFX_DIG);
    updateVisible(d);
    drawDungeon(*d, 1);
    debugLogEvent("GUARD Sturm meteor at (%d,%d) r%d dmg %d: %d rock shattered, %d tiles cratered, player %s%s",
                  tr, tc, radius, dmg, shattered, cratered, hitPlayer ? "HIT" : "dodged",
                  braced ? " (braced)" : "");
    if (d->player->HP <= 0)
    {
        playSound(SFX_DEATH);
        debugLogEvent("DEATH player crushed by Sturm's meteor at depth %d", d->player->depth);
        playerDeath(*d, "Sturm's meteor came down exactly where you were standing.");
        return; // the caller returns from runGame
    }
    if (hitPlayer)
    {
        if (braced)
            setMessageDramatic(COLOR_YELLOW, "you get your shield up -- the METEOR still rocks you for %d! (the rock is blasted open)",
                            playerDmg);
        else
            setMessageDramatic(COLOR_RED, "a METEOR slams down on you! (-%d HP; the rock is blasted open)",
                            playerDmg);
        maybeLowHpAlarm(d->player);
    }
    else
        setMessageDramatic(COLOR_YELLOW, "the meteor craters where you HAD stood -- you slipped the strike.");
}

// Batch 156: has the player drawn first blood on Sturm's floor (killed any monster)? That -- not
// line of sight -- is what wakes the layer-wide Meteor Caller: kill a minion and the sky answers.
static bool sturmFirstBlood(const Dungeon &d)
{
    for (int i = 0; i < d.numMons; i++)
    {
        const Monster &o = d.monsters[i];
        if (o.dead && !o.friendly && o.artifactKind != AK_DUMMY && o.artifactKind != AK_STURM)
            return true;
    }
    return false;
}

// b522 (owner round-41: "player can still end up inside zomg sometimes when it turns,
// specifically the first row with the slashes"): a bloon that PIVOTS or steps while the player
// is NOT adjacent (the b477 locomotion intercept) can sweep a body cell over the player's tile.
// stampBloonBody never stamps atop the player -- it leaves that cell a gap -- so the player ends
// up embedded INSIDE the turning blimp instead of being crushed. This shoves them clear the same
// way the roll-into-you collision does: push off the nearest bulk cell, deal the bloon's shove
// damage (a ZOMG throws two tiles), and grind them into a wall (a ZOMG ends the run; a BFB pins,
// then leaks). Returns true if the player died -- the caller must stop processing this bloon.
// A focused mirror of the adjacent-collision path in runGame, kept separate on purpose so a
// change here can never regress the working crush.
static bool bloonCrushTurnedIntoPlayer(Dungeon &d, Monster *bloon)
{
    bool zomg = bloon->artifactKind == AK_ZOMG;
    // Push straight off the NEAREST part of the bulk now pressing the player (b506's fix), so a
    // wide body pinning from an offset anchor can't skew the throw sideways and let them slide free.
    int br = bloon->row, bc = bloon->col;
    int bestD = max(abs(d.player->row - br), abs(d.player->col - bc));
    for (int bi = 0; bi < bloon->bodyCt; bi++)
    {
        int dd = max(abs(d.player->row - bloon->bodyR[bi]), abs(d.player->col - bloon->bodyC[bi]));
        if (dd < bestD) { bestD = dd; br = bloon->bodyR[bi]; bc = bloon->bodyC[bi]; }
    }
    int pdr = (d.player->row > br) - (d.player->row < br);
    int pdc = (d.player->col > bc) - (d.player->col < bc);
    if (pdr == 0 && pdc == 0) // a cell right on the player: fall back to the anchor bearing
    {
        pdr = (d.player->row > bloon->row) - (d.player->row < bloon->row);
        pdc = (d.player->col > bloon->col) - (d.player->col < bloon->col);
    }
    if (pdr == 0 && pdc == 0) // still colinear with the anchor: shove along the blimp's facing
        bloonDirVec(bloon->bodyFacing, &pdr, &pdc);
    int nr = d.player->row + pdr, nc = d.player->col + pdc;
    bool wallPinned = nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL
                      || d.map[nr][nc].hardness != 0;
    bool bodyBlocked = !wallPinned && d.map[nr][nc].entity != NULL;
    if (wallPinned && zomg)
    {
        playSound(SFX_DEATH);
        debugLogEvent("DEATH ZOMG turn-crush wall-pin at depth %d", d.player->depth);
        playerDeath(d, playerHasEquipped(*d.player, "The Cloak of Levitation")
                           ? "Your cape can't save you from leaking 4,000 bloons."
                           : "You were ground flat by 4,000 bloons.");
        return true;
    }
    int bump = wallPinned ? BFB_PIN_DMG : (zomg ? ZOMG_SHOVE_DMG : BFB_SHOVE_DMG);
    if (bodyBlocked && !zomg)
        bump += bump / 2; // b276: the body-anvil slam
    bump = bubbleAbsorb(&d, bump, bloon); // b752: parry-able
    if (bump >= d.player->HP && d.player->HP > 1 && !d.player->cloakDeathSaveUsed
        && playerHasEquipped(*d.player, "The Cloak of Levitation"))
    {
        bump = d.player->HP - 1;
        d.player->cloakDeathSaveUsed = true;
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "The Cloak of Levitation snatches you from death -- 1 HP! (it can do this but once)");
    }
    if (bump > 0)
    {
        d.player->HP -= bump;
        flagDamageFlash(d.player);
        coTrackDamage(&d, bump);
    }
    bool staggered = bodyBlocked && zomg; // b553: an obstacle stopping the throw short reels the player
    if (!wallPinned && !bodyBlocked)
    { // the shove itself -- a ZOMG hurls up to ZOMG_SHOVE_TILES tiles, stopping at any obstacle
        int oldR = d.player->row, oldC = d.player->col;
        int cr = oldR, cc = oldC;
        int tiles = zomg ? ZOMG_SHOVE_TILES : 1;
        for (int step = 0; step < tiles; step++)
        {
            int tr = cr + pdr, tc = cc + pdc;
            bool blocked = tr < 1 || tr > MAX_USE_ROW || tc < 1 || tc > MAX_USE_COL
                           || d.map[tr][tc].hardness != 0 || d.map[tr][tc].entity != NULL;
            if (blocked) { staggered = zomg; break; }
            cr = tr; cc = tc;
        }
        d.map[oldR][oldC].entity = NULL;
        d.player->row = cr;
        d.player->col = cc;
        d.map[cr][cc].entity = d.player;
        spikePlayerMoved(&d, oldR, oldC);
        bloonStampActive(&d, bloon, NULL, NULL); // fill the vacated gap so the body reads whole
        updateVisible(&d);
    }
    if (staggered)
    { // reeling from the impact -- half pace on the next action (b553)
        d.player->slowedTurns = ZOMG_STAGGER_TURNS;
        recomputePlayerSpeed(d.player);
    }
    playSound(SFX_HURT);
    sameTurnGate();
    std::string shName2; // b553: the shield the ZOMG bashes aside, if any
    if (zomg && itemBlocks(d.player->equipment[OFFHAND_SLOT]))
        shName2 = cleanName(d.player->equipment[OFFHAND_SLOT].name);
    int hpNow = d.player->HP > 0 ? d.player->HP : 0;
    if (wallPinned)
        setMessageColor(COLOR_RED, "the %s's turn grinds you into the wall for %d! (%d/%d HP)",
                        zomg ? "ZOMG" : "BFB", bump, hpNow, d.player->maxHP);
    else if (bodyBlocked)
        setMessageColor(COLOR_RED, "the %s's turn crushes you against something that won't budge for %d!%s (%d/%d HP)",
                        zomg ? "ZOMG" : "BFB", bump, staggered ? " You're staggered!" : "", hpNow, d.player->maxHP);
    else if (zomg && !shName2.empty()) // b553: the bash laughs off your shield
        setMessageColor(COLOR_RED, "The ZOMG seems to laugh at your puny %s, bashing it aside as it sends you careening across the dungeon floor!%s (-%d, %d/%d HP)",
                        shName2.c_str(), staggered ? " You're staggered!" : "", bump, hpNow, d.player->maxHP);
    else
        setMessageColor(COLOR_RED, "the %s's bulk sweeps you aside as it turns!%s (-%d, %d/%d HP)",
                        zomg ? "ZOMG" : "BFB", staggered ? " You're staggered!" : "", bump, hpNow, d.player->maxHP);
    debugLogEvent("GUARD %s turn-crush%s for %d -> %d/%d HP", zomg ? "ZOMG" : "BFB",
                  wallPinned ? " (WALL PIN)" : "", bump, d.player->HP, d.player->maxHP);
    if (d.player->HP <= 0)
    {
        playSound(SFX_DEATH);
        debugLogEvent("DEATH player crushed by a turning %s at depth %d", zomg ? "ZOMG" : "BFB", d.player->depth);
        playerDeath(d, "The rubber ground you down to nothing.");
        return true;
    }
    if (wallPinned) // a BFB leak: it bursts out of the dungeon and is GONE (b120)
    {
        bloonLeaked(&d, bloon);
        updateVisible(&d);
    }
    return false;
}

void runGame(Dungeon &d)
{
    updateVisible(&d);
    // size for the busiest level: the deepest dungeon (depth-scaled monsters + boss).
    // maxMonsterSlots is the single source of truth so deep-floor monster surges can't
    // outgrow the queue (the +2 is the player event plus a little slack).
    int maxMons = maxMonsterSlots(&d);
    PriorityQueue *events = new PriorityQueue(maxMons + 2);
    g_events = events; // mid-combat spawns (the Jabberwock's minions) enqueue through this

    initEventQueue(&d, events);

    int playerTurn = 0; // bumped once per completed player action; gates monster attacks
    int monsterPulses = 0; // visible monster actions paced (redraw + beat) since the player last acted (b64)
    // The player-anchored distance maps only go stale when the player moves or a dig
    // changes the rock layout. Track digs since the last rebuild so an in-place turn
    // (wait / attack / menu) can skip the two Dijkstra floods.
    bool mapDug = false;

    while (!d.bossDefeated)
    { // the run ends only when the depth-9 boss falls (or death/quit)
        Event toDo = dequeue(events);
        // Partner Pikachu's event is PERPETUAL (batch 107): fainted or recalled (dead=1,
        // "in the ball") it idles and re-queues, so a revival never has to guess whether
        // an event is still alive -- exactly one exists from the moment he first spawns.
        if (toDo.entity && toDo.entity != d.player && toDo.entity->dead
            && ((Monster *)toDo.entity)->friendly)
        {
            toDo.turn += TURN_BASE / PIKA_SPEED;
            enqueue(events, toDo);
            continue;
        }
        if (!toDo.entity || toDo.entity->dead)
        {
            continue;
        }
        // b470 (owner round-35): re-lay every multi-cell bloon's body around its anchor BEFORE
        // this event acts or the grid is drawn -- the ZOMG's 2x3 (and a BFB's 1x2) trails the
        // single cell the queue moves, corking and widening the corridor so nothing slips past.
        restampAllBloons(&d);
        // b824 (owner round-80 #3): "make all sounds muffled when invisible with reaper's shroud
        // or the one ring." Asked once per event, before anything in it can speak, so the whole
        // action -- the player's blow, every monster answer, the passives -- comes out of the
        // same set. Deliberately only the two the owner named: Majora's Mask hides you from
        // EYES, and the world still sounds like the world; the shroud melts you out of it and
        // the Ring puts you half into the wraith-world, which are states you should HEAR.
        soundSetMuffled(d.player->reaperTurns > 0 || d.player->ringVeil != 0);
        // Batch 153 (owner): Partner Pikachu must never fall behind while HEELING, even against a
        // faster player -- so his follow pace matches the player's speed (he trails directly behind
        // via prevRow/prevCol, so lockstep keeps him one tile back, never lagging). The moment he
        // FIGHTS (attack toggle with a live target) he reverts to his own PIKA_SPEED stat. Set here,
        // before his action resolves, so every re-enqueue site (all read mon->speed) uses the right
        // pace. Recalled/fainted idlers re-queue at PIKA_SPEED above and are untouched.
        if (toDo.entity != d.player && ((Monster *)toDo.entity)->friendly)
        {
            Monster *pk = (Monster *)toDo.entity;
            bool fighting = d.player->pikaAttacking && d.player->pikaTarget && !d.player->pikaTarget->dead;
            pk->speed = fighting ? PIKA_SPEED : max(1, d.player->speed);
        }
        g_stateLoaded = false;       // armed by the 'n' quick-load during THIS event only
        g_ascentTraveled = false;    // crown_ascent_v2: armed by a depth-preserving ascent
                                     // ride during THIS event only (same lifecycle)
        maybeLowHpAlarm(d.player);   // fires once when HP dips below the warning line
        g_nowTurn = toDo.turn; // freshly spawned minions schedule their first act off this
        if (toDo.entity == d.player)
            monsterPulses = 0; // fresh player action: the world's next turn may pace itself again (b64)
        int pRowPre = d.player->row, pColPre = d.player->col;       // player pos before this action resolves
        int kappalaPre = d.player->kappalaTurns;                    // Kappala blood-rage countdown before this action
        int smokePre = d.player->smokeTurns;                       // concealment BEFORE this action (see the tick guard below)
        int reaperPre = d.player->reaperTurns;                     // b564 (#27): reaper's-shroud invisibility BEFORE this action
        int depthBefore = d.player->depth;
        int monPreR = -1, monPreC = -1; // an acting monster's pre-action position (turn pacing, b64)
        bool monLunged = false; // this action was a REFLEX blur -- paced at the old snappier
                                // beat (batch 71: the dash should FEEL fast; everything else
                                // holds MONSTER_ACTION_DELAY_MS)
        // A monster about to act re-evaluates whether it has noticed the player (firing the '!'
        // alert + sound on the transition), then re-plots its move against the player's CURRENT
        // position -- so Majora's Mask stealth and ordinary hunting both stay responsive.
        if (toDo.entity != d.player)
        {
            Monster *mon = (Monster *)toDo.entity;
            if (mon->artifactKind == AK_DUMMY)
                continue; // an inert flash copy somehow queued: drop the event entirely
            msgCoalesceBegin(); // b203: everything the monster phase says queues into ONE box
            monPreR = mon->row;
            monPreC = mon->col;
            // b777 (owner round-71 #1): a body that is ACTING is no longer a body that just
            // noticed you -- drop its '!' so the sprite underneath reads again. This is the seam
            // every monster event funnels through and it sits ABOVE updateMonsterAwareness (line
            // ~950), so an alert fired by THIS action survives to be seen; it is the alert from a
            // PREVIOUS action that gets cleared here. Putting the cancel at the move-commit
            // instead would erase the flash in the very event that set it (the notice and the
            // step are one action), and the '!' would never render at all.
            clearNoticeFlash(*mon);
            if (mon->allyAggro > 0)
                mon->allyAggro--; // the grudge against the player's partner cools (b107)
            // Batch 133 (owner): Mewtwo shrugs off EVERY status the player can inflict; Blastoise
            // DOUSES fire. Cleared at the very top of the guardian's turn, before anything reads a
            // debuff -- the immunity callout rides the deflection (the arrow/blow's own hit still
            // landed; only the lingering effect is refused). Placed above the Aegis block so a
            // same-turn gaze can't re-freeze Mewtwo.
            guardianDeflectsDebuffs(&d, mon);
            // Batch 244 (owner): STANDING on a spikeweed/spikerock bites too -- every action
            // a body begins on the hungry ground costs it (so a stunned/frozen/nailed monster
            // bleeds each skipped beat, and an attacker planted in the garden pays per swing).
            // Entering still bills at the move-commit; a walker crossing the field now pays
            // for the tread AND the dwell -- the garden is area denial, and it means it.
            if (d.spikeKind[mon->row][mon->col] != SPIKE_NONE)
            {
                spikeMonsterEntered(&d, mon);
                if (mon->dead)
                {
                    continue; // shredded where it stood -- the action dies with it
                }
            }
            // b777 (owner round-71 #7: "change rearguard so it slows enemies by 50% rather than
            // outright stopping them"). The bar of light DRAGS. Anything hostile whose action
            // begins standing in it wades at half pace -- the game's one meaning of a slow (b621's
            // stagger), so nothing new has to be taught. Deliberately at the same seam as the
            // spikeweed's standing bite above and for the same reason: it must cost a body every
            // beat it spends in the light, not only the step that carried it in. Re-applied each
            // action, so the drag lasts exactly as long as the body stays lit, and the exemptions
            // are the movement filter's (a set-piece is never penned or slowed by a lamp).
            if (d.beamWardTurns > 0 && !mon->isBoss && mon->artifactKind == AK_NONE && !mon->friendly
                && beamWardHoldsAt(d, mon->row, mon->col))
            {
                staggerMonster(mon, 1, "rearguard lantern");
            }
            // (b350, owner: "captain america's shield shouldn't have a freeze effect" -- the
            // b105 Aegis gaze-freeze the shield inherited at the b322 rename is DELETED. Its
            // deterrence is physical now: the brandished face still balks forward dashes, and
            // 'a' throws it. The frozen block below stays -- the rod, the maul quake, the
            // harpoon and the glove wall-slam all still put bodies on ice.)
            // b558 (owner round-45): the jar of sand's FROZEN HEART -- while it burns, every monster
            // on the floor forfeits its turn. The counter ticks down on PLAYER actions (in the turn
            // postlude), so the stop lasts exactly FROZEN_HEART_TURNS of the player's moves.
            // b646 (owner round-53): a GUARDIAN is never stopped outright -- the jar only drags
            // it to HALF PACE (it forfeits every other action, jarHalfStep, the same shape the
            // net uses; b713 re-cut what "half" is measured against). Meta Knight included:
            // b645's blanket tempo immunity yields to the jar, because the jar's answer to him
            // is a slow, not a stop (see mkKnifeStepMs).
            // b672 (owner round-55): ...and once the duel HAS begun, the rest of the floor holds
            // its breath. Everything outside the arena spends its turn standing, silently -- no
            // step, no wander, no dash. The player is sealed in with a boss whose pressure runs
            // on the wall clock; a second fight arriving through the door is not difficulty.
            if (mkDuelHoldsMonster(&d, mon))
            {
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // b713 (owner round-61 #1: "mewtwo and blastoise should move half-speed through jar
            // of sand"): b646's half pace was measured in the GUARDIAN's own beats, and against a
            // fast one that is not what half speed looks like from the player's chair. Mewtwo runs
            // at speed 15 against a player at 6, so forfeiting every other beat still left it
            // acting ~1.25 times per player action -- it out-paced the player THROUGH a stop that
            // says "the world stops dead", and the owner's own log has it landing two psychics and
            // a kill inside a freeze bought at 8 HP. Half pace is measured against the PLAYER now:
            // the forfeited beat is held long enough that a great one wades exactly one step for
            // every JAR_WADE_PLAYER_ACTIONS of yours, however fast it is. A guardian already slower
            // than that keeps its own pace -- the sand may never HURRY anything.
            if (d.player->frozenHeartTurns > 0)
            {
                bool guardian = mon->artifactKind != AK_NONE;
                if (guardian)
                {
                    mon->jarHalfStep = !mon->jarHalfStep;
                }
                if (!guardian || mon->jarHalfStep)
                {
                    int ownBeat = TURN_BASE / mon->speed;
                    if (guardian)
                    { // the wade: this held beat plus its next one span JAR_WADE_PLAYER_ACTIONS
                      // of the player's, so the cycle -- hold, then act -- IS that span.
                        int cycle = JAR_WADE_PLAYER_ACTIONS * TURN_BASE / max(1, d.player->speed);
                        int hold = max(ownBeat, cycle - ownBeat);
                        toDo.turn += hold;
                        debugLogEvent("JAR wade: %s holds %d ticks (own beat %d, player beat %d)",
                                      cleanName(mon->name).c_str(), hold, ownBeat,
                                      TURN_BASE / max(1, d.player->speed));
                    }
                    else
                    {
                        toDo.turn += ownBeat;
                    }
                    toDo.nextLoc = guardian ? d.map[mon->row][mon->col] : calculateNextCell(*mon, d);
                    enqueue(events, toDo);
                    continue;
                }
            }
            // b648 (owner round-53): A SHRIKE'S CHARM worn on the throat is a standing terror.
            // Any rabble monster that can SEE the wearer rolls as its action comes up: a tenth
            // of the time it locks up where it stands for the beat (fearFrozen -- the old
            // Aegis/Medusa read, whose field has sat unset since b350), and a further tenth it
            // breaks and runs. One roll, so a foe never freezes AND flees on the same beat.
            if (mon->artifactKind == AK_NONE && !mon->isBoss && !mon->friendly && !mon->isShade
                && mon->frozen <= 0 && mon->fearTurns <= 0
                && playerHasEquipped(*d.player, "Shrike's charm") && monsterSeesPlayer(*mon, d))
            {
                int nerve = generateValue(0, 99);
                if (nerve < SHRIKE_FREEZE_PCT)
                {
                    mon->frozen = 1;
                    mon->fearFrozen = 1;
                    // b802: the charm reaches anything that can see the WEARER, which is not at
                    // all the same as the wearer seeing it -- a long-sighted foe in the dark used
                    // to announce itself by name the moment its nerve went.
                    if (playerSeesMonster(d, *mon))
                        setMessagePassive("[%s locks up under the shrike's charm]", cleanName(mon->name).c_str());
                    debugLogEvent("SHRIKE charm froze %s for a beat", cleanName(mon->name).c_str());
                }
                else if (nerve < SHRIKE_FREEZE_PCT + SHRIKE_FLEE_PCT)
                {
                    mon->fearTurns = generateValue(SHRIKE_FLEE_MIN, SHRIKE_FLEE_MAX);
                    if (playerSeesMonster(d, *mon)) // b802, as above
                        setMessagePassive("[%s loses its nerve and gives ground]", cleanName(mon->name).c_str());
                    debugLogEvent("SHRIKE charm routed %s for %d actions", cleanName(mon->name).c_str(),
                                  mon->fearTurns);
                }
            }
            if (mon->frozen > 0)
            {
                // Frozen (rod / maul quake / harpoon / glove wall-slam): it forfeits this turn
                // entirely (no awareness update, no move, no attack). Re-enqueue and skip ahead.
                // (b350: the fearFrozen lapse announcement left with the gaze-freeze -- nothing
                // sets fearFrozen anymore; the field stays, never-set, like venomCoatHits.)
                mon->frozen--;
                // b764 (#5): fearFrozen marks WHOSE freeze this is (the shrike's terror roots the
                // body, so monsterCannotEvade reads it) -- clear it as the beat lapses, or a later
                // rod/quake freeze would inherit the charm's flag.
                if (mon->frozen <= 0) { mon->fearFrozen = 0; }
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = calculateNextCell(*mon, d);
                enqueue(events, toDo);
                continue;
            }
            // b599 (owner round-47 #3): a retiarius's net doesn't just root the catch -- it fouls
            // the arms, halving its ATTACK SPEED. A netted foe forfeits every OTHER of its actions
            // (netStagger toggles each turn), so it can only swing half as often as it otherwise
            // would while tangled. The forfeited turn is a clean skip like a freeze (it's rooted
            // anyway, so nothing is lost but the blow). The root itself still holds below.
            if (mon->nettedTurns > 0)
            {
                if (mon->netStagger)
                {
                    mon->netStagger = false;
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col]; // held in the cords, blow skipped
                    enqueue(events, toDo);
                    continue;
                }
                mon->netStagger = true;
            }
            // Gary the champion (batch 114): venom and flame respect the script too --
            // nothing ticks him down while his Pokemon still stand.
            if (garyUntouchable(*mon))
            {
                mon->poisoned = 0;
                mon->burnTurns = 0;
                mon->bleedTurns = 0; // b277: the glaive gash respects the script too
            }
            // A poison dagger's venom (branch offhand_mechanics): the monster bleeds at the
            // start of each of its actions while envenomed -- and can die of it mid-queue.
            if (mon->poisoned > 0)
            {
                mon->poisoned--;
                mon->HP -= MONSTER_POISON_DMG;
                flagDamageFlash(mon);
                // b242 (owner): show the venom working, passively -- a green tail on the
                // message row, no keypress, re-accumulated each turn it ticks in view.
                if (mon->HP > 0 && playerSeesMonster(d, *mon)) // b718: one sight rule for all four
                {
                    setMessagePassive("[venom: %s -%d, %d left]",
                                      cleanName(mon->name).c_str(), MONSTER_POISON_DMG, mon->HP);
                }
                if (mon->HP <= 0)
                {
                    // b739 (owner round-63 #17): the partner can be poisoned now, so this tick
                    // can be what puts him down -- and "succumbs to YOUR venom (+gold)" is the
                    // wrong sentence entirely for that. killEntity already faints a friendly
                    // rather than killing it, and pays no bounty; this just says so properly.
                    bool ally = mon->friendly;
                    std::string who = passiveVictimName(d, *mon); // b802: before the corpse
                    playSound(ally ? SFX_HURT : SFX_KILL);
                    int bounty = killEntity(mon, &d);
                    sameTurnGate();
                    if (ally)
                    {
                        setMessageColor(COLOR_RED, "the venom runs its course -- Pikachu FAINTED! ('a' to feed him back up)");
                        debugLogEvent("ALLY Pikachu fainted to venom");
                    }
                    else
                    {
                        setMessageColor(COLOR_GREEN, "%s succumbs to your venom! (+%d gold)",
                                        who.c_str(), bounty);
                        debugLogEvent("POISON %s died of venom (+%d gold)", cleanName(mon->name).c_str(), bounty);
                    }
                    continue; // it never gets this action
                }
            }
            // Set alight (batch 55: a thrown torch / the Wicked beam): fire ticks exactly
            // like venom -- at the start of each burning action, lethal mid-queue included.
            if (mon->burnTurns > 0)
            {
                mon->burnTurns--;
                mon->HP -= mon->burnDmg > 0 ? mon->burnDmg : BURN_DMG; // torch ticks softer (b65)
                flagDamageFlash(mon);
                if (mon->HP <= 0)
                {
                    bool hotpot = mon->burnHotpot; // batch 151: a scalding-broth dump reads differently
                    bool allyDown = mon->friendly;  // b739: a burning partner faints, he does not die
                    std::string who = passiveVictimName(d, *mon); // b802: before the corpse
                    playSound(allyDown ? SFX_HURT : SFX_KILL);
                    int bounty = killEntity(mon, &d);
                    sameTurnGate();
                    if (allyDown) // b739: the same friendly correction the venom tick takes
                    {
                        setMessageColor(COLOR_RED, "the flames take him -- Pikachu FAINTED! ('a' to feed him back up)");
                        debugLogEvent("ALLY Pikachu fainted to fire");
                    }
                    else if (hotpot)
                    {
                        setMessageColor(COLOR_GREEN, "%s couldn't handle the heat. (+%d gold)",
                                        who.c_str(), bounty);
                    }
                    else
                    {
                        setMessageColor(COLOR_GREEN, "%s is consumed by the flames! (+%d gold)",
                                        who.c_str(), bounty);
                    }
                    if (!allyDown)
                        debugLogEvent("BURN %s burned to death%s (+%d gold)",
                                      cleanName(mon->name).c_str(), hotpot ? " (hotpot)" : "", bounty);
                    continue; // it never gets this action
                }
                if (mon->burnTurns == 0)
                {
                    mon->burnHotpot = 0; // burn lapsed -- the hotpot tag doesn't linger onto a later fire
                }
            }
            // b277 (owner): a thrown glaive's gash BLEEDS -- maxHP-scaled, ticking like
            // venom at the start of each action, lethal mid-queue included.
            if (mon->bleedTurns > 0)
            {
                mon->bleedTurns--;
                int toll = mon->bleedPerTurn > 0 ? mon->bleedPerTurn : 1;
                mon->HP -= toll;
                flagDamageFlash(mon);
                // b718 (owner round-62 #3): the gash reports only while the player can SEE the
                // body it is draining -- b277's LIT test, plus the invisible/disguised cases it
                // never covered (playerSeesMonster).
                if (mon->HP > 0 && playerSeesMonster(d, *mon))
                {
                    setMessagePassive("[bleed: %s -%d, %d left]",
                                      cleanName(mon->name).c_str(), toll, mon->HP);
                }
                if (mon->HP <= 0)
                {
                    std::string who = passiveVictimName(d, *mon); // b802: before the corpse
                    playSound(SFX_KILL);
                    int bounty = killEntity(mon, &d);
                    sameTurnGate();
                    setMessageColor(COLOR_GREEN, "%s bleeds out from the glaive's gash! (+%d gold)",
                                    who.c_str(), bounty);
                    debugLogEvent("BLEED %s bled out (+%d gold)", cleanName(mon->name).c_str(), bounty);
                    continue; // it never gets this action
                }
            }
            // b321 (owner): The Soulsword's SOUL BLEED -- the rent soul leaks essence at the
            // start of each of the victim's actions (10/20/30 by stacks); when the bleed
            // clots, the sapped stat (speed or damage) is restored from the pre-bleed store.
            if (mon->soulTurns > 0)
            {
                mon->soulTurns--;
                int toll = min(SOUL_BLEED_DOT_CAP, SOUL_BLEED_DOT_PER_STACK * max(mon->soulStacks, 1));
                mon->HP -= toll;
                flagDamageFlash(mon);
                if (mon->HP > 0 && playerSeesMonster(d, *mon)) // b718: one sight rule for all four
                {
                    setMessagePassive("[soul bleed: %s -%d, %d left]",
                                      cleanName(mon->name).c_str(), toll, mon->HP);
                }
                if (mon->HP <= 0)
                {
                    std::string who = passiveVictimName(d, *mon); // b802: before the corpse
                    playSound(SFX_KILL);
                    int bounty = killEntity(mon, &d);
                    sameTurnGate();
                    setMessageColor(COLOR_GREEN, "%s's essence gushes out -- its soul bleeds dry! (+%d gold)",
                                    who.c_str(), bounty);
                    debugLogEvent("SOULBLEED %s bled out (+%d gold)", cleanName(mon->name).c_str(), bounty);
                    continue; // it never gets this action
                }
                if (mon->soulTurns == 0)
                {
                    soulBleedRestore(mon);
                }
            }
            // Batch 112 (owner bug report): a jaw-clamped monster whose clamp is GONE --
            // the dragonscale lowered, swapped away, or knocked down -- tears free at the
            // start of its action instead of standing immobilized forever. The scales only
            // grip while braced; no shield, no jaw.
            if (mon->pinnedByJaw
                && (!d.player->blocking
                    || cleanName(d.player->equipment[OFFHAND_SLOT].name) != "Dragonscale aegis"))
            {
                mon->pinned = false;
                mon->pinnedByJaw = false;
                if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                {
                    sameTurnGate();
                    setMessage("%s tears free as the scales withdraw.", cleanName(mon->name).c_str());
                }
                debugLogEvent("GUARD dragonscale clamp released %s (shield down)",
                              cleanName(mon->name).c_str());
            }
            // A disguised mimic lies motionless as bait; a pinned (inspected) one is caught
            // mid-pounce and cannot act until the player's strike releases it.
            if (mon->disguised || mon->pinned)
            {
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // b403 (owner: "make it so the sneakstrike IS master kohga's turn -- no double
            // strike policy"): Kohga just erupted from his bait and sneakstruck the player on
            // the player's own action. That blow COUNTS as his turn, so burn this first
            // post-eruption scheduled action -- otherwise a mimic faster than the player landed
            // the ambush AND a full attack right after it. He resumes his normal cadence next.
            if (mon->ambushSpent)
            {
                mon->ambushSpent = false;
                // b542 (owner round-43): the burn alone wasn't enough -- Master Kohga is speed 15
                // to the player's ~10, so he could squeeze a SECOND action into the same player
                // turn window (sneakstrike, this burned action, then a full swing) before the
                // player acts again. The sneakstrike never touched lastAttackTurn, so the standard
                // one-hit-per-player-turn rule didn't catch that follow-up. Stamp this burned
                // action as his attack for the current player turn, so any further action he gets
                // this window is refused by that rule.
                mon->lastAttackTurn = playerTurn;
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // b477 (owner round-36): MULTI-CELL bloon locomotion. A ZOMG/BFB can step only toward
            // its facing +/- 45 degrees; any other heading needs a PIVOT in place first, costing a
            // fraction of a turn (half for the ZOMG, a quarter for the BFB -- so a ZOMG turns up->
            // right in one turn without moving, a BFB can spin 180). Turning and moving both carry
            // full collision: an entity in the new footprint is shoved out + damaged, a wall is
            // broken (the BFB pays half a turn for each; the ZOMG, nothing). Handled here whenever
            // the player is NOT adjacent to the FRONT ANCHOR -- only the anchor can shove, so a
            // player tucked behind/beside the tail (b540) needs the blimp to pivot around toward
            // them here; a player adjacent to the anchor falls through to the generic shove path
            // (unchanged). MOABs (1x1) keep the generic path entirely.
            if ((mon->artifactKind == AK_ZOMG || mon->artifactKind == AK_BFB)
                && !bloonAnchorAdjacent(d, mon))
            {
                mon->aware = true; // a TELEPATHY bloon always knows where you are
                int desired = bloonFacingFromDelta(d.player->row - mon->row, d.player->col - mon->col);
                if (desired < 0)
                    desired = mon->bodyFacing;
                int fullCost = TURN_BASE / max(1, mon->speed);
                bool zomg = mon->artifactKind == AK_ZOMG;
                if (!bloonDirAllowed(mon->bodyFacing, desired))
                { // PIVOT one 45 toward the player (a fraction of a turn), then re-enqueue
                    mon->bodyFacing = bloonPivotStep(mon->bodyFacing, desired);
                    bool hitPlayer = false;
                    bloonStampActive(&d, mon, NULL, NULL, &hitPlayer);
                    // b522: the turn swept a body cell over the player -- crush/shove them clear
                    // (else they end up embedded inside the blimp). Death ends the run here.
                    if (hitPlayer && bloonCrushTurnedIntoPlayer(d, mon)) { return; }
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                    {
                        drawDungeon(d, 1);
                        refresh();
                        animPause(MONSTER_ACTION_DELAY_MS); // b675
                    }
                    int cost = zomg ? fullCost / 2 : fullCost / 4;
                    toDo.turn += max(1, cost);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                // MOVE one step toward the player along an allowed heading.
                int sdr, sdc;
                bloonDirVec(desired, &sdr, &sdc);
                int nr = mon->row + sdr, nc = mon->col + sdc;
                int cost = fullCost;
                if (nr >= 1 && nr <= MAX_USE_ROW && nc >= 1 && nc <= MAX_USE_COL
                    && d.map[nr][nc].hardness < BORDER_HARDNESS
                    && !(nr == d.player->row && nc == d.player->col))
                {
                    mon->row = nr; // the anchor advances; bloonStampActive clears the old footprint,
                    mon->col = nc; //   re-lays the new one, shoves any entity out, and breaks walls
                    bool broke = false, shoved = false, hitPlayer = false;
                    bloonStampActive(&d, mon, &broke, &shoved, &hitPlayer);
                    // b522: the roll swept a body cell over the player -- crush/shove them clear
                    // (else they end up embedded inside the blimp). Death ends the run here.
                    if (hitPlayer && bloonCrushTurnedIntoPlayer(d, mon)) { return; }
                    if (!zomg)
                    { // b477: a BFB pays half a turn per wall broken and per entity shoved
                        if (broke)  cost += fullCost / 2;
                        if (shoved) cost += fullCost / 2;
                    }
                    if (d.player->visible[nr][nc].hardness == LIT_HARDNESS)
                    {
                        drawDungeon(d, 1);
                        refresh();
                        animPause(MONSTER_ACTION_DELAY_MS); // b675
                    }
                }
                toDo.turn += max(1, cost);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // The elven deadeye's eyes are the player's: it sees exactly as far as they do.
            if (mon->artifactKind == AK_INFINITY)
                mon->visionRange = max(ARCHER_MIN_RANGE, d.player->visionDist);
            bool wasAware = mon->aware; // pre-awareness, for the archer spot-turn hold below
            updateMonsterAwareness(*mon, d);
            // An archer that JUST spotted the player (unaware -> aware this very action) spends
            // the moment nocking and drawing -- it cannot loose on the same action it saw you
            // (batch 47). Walking into a sentry's sightline now costs it a beat, and breaking
            // its line of sight re-arms the hold: every re-acquisition buys you one more.
            bool justSpotted = !wasAware && mon->aware;
            // crown_ascent_v2: the ascent bestiary's bespoke verbs (chants, latches, mirrors,
            // ember bursts -- turn/AscentTurn.cpp) resolve HERE, before the guardian blocks,
            // exactly as a guardian special would: true = the action was spent on the verb.
            if (d.ascentPhase == ASCENT_CLIMB && mon->artifactKind == AK_NONE
                && ascentMonsterAct(&d, mon))
            {
                if (d.player->HP <= 0)
                { // an ascent verb can kill (b768: the ONE death road)
                    playerDeath(d, "The dungeon's fury consumed you on the climb out.");
                    return;
                }
                toDo.turn += max(1, TURN_BASE / max(1, (int) mon->speed));
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // The ringwraith: the first time it lays eyes on the player, every mind on the
            // floor is bent to its will -- all-knowing and cunning, but duller and slower.
            if (mon->artifactKind == AK_ONE_RING && mon->aware && mon->guardState == 0)
            {
                mon->guardState = 1;
                int bent = 0;
                for (int i = 0; i < d.numMons; i++)
                {
                    Monster &om = d.monsters[i];
                    if (om.dead || &om == mon || om.artifactKind == AK_DUMMY || om.friendly)
                        continue; // batch 134 (owner): Partner Pikachu is no mind to bend
                    // Record the pre-bend state so the wraith's DEATH can restore every thrall to
                    // normal (batch 93, owner). preBentSpeed>0 marks a bent mind; wraithAddedTraits
                    // is only the bits WE add, so a naturally-smart/telepathic foe keeps its own.
                    om.preBentSpeed = om.speed;
                    om.preBentDmgBase = om.damage.get_base();
                    om.wraithAddedTraits = (TELEPATHY | INTELLIGENCE) & ~om.traits;
                    om.traits |= TELEPATHY | INTELLIGENCE;
                    // b581 (owner round-45 #15): a bent mind marches to the wraith's will -- it can't
                    // wander ERRATICally anymore. Record the stripped bit so freeing restores it.
                    om.wraithStripped = om.traits & ERRATIC;
                    om.traits &= ~ERRATIC;
                    // b795 (owner round-76): the will that binds a PACK to its den is no match for
                    // the one bending its mind -- the horde hold breaks with everything else. And it
                    // STAYS broken when the spell does (the death-restore never re-shackles it):
                    // they marched out of that room at his word; there is no room to hold them to.
                    om.hordeHeld = false;
                    StatRange od = om.damage;
                    od.set_base(od.get_base() * 3 / 4); // a bent mind fights duller...
                    om.damage = od;
                    om.speed = max(5, om.speed * 4 / 5); // ...and slower, but never loses you
                    bent++;
                }
                playSound(SFX_QUESTION);
                // b585 (owner round-46): the bend is a MOMENT -- show it solo and gated, never
                // swallowed by the monster-phase coalescer (the owner's live run reported "the
                // visual doesn't happen at all"). setMessageDramatic flushes + holds for its own key.
                setMessageDramatic(COLOR_MAGENTA, "you hear many wet snapping noises - somehow you recognize it as the sound of minds being bent to its will");
                debugLogEvent("GUARD ringwraith bent %d minds", bent);
            }
            // b678 (owner round-56 #5): once the wet snapping has sounded (guardState 1), the
            // Witch-King is in every mind he bent -- so a blade landing on one lands in his own
            // head. He COMMITS (guardState 2) the moment there is no thrall left to hide behind
            // or he senses the player engaged with one, telepathically, from anywhere on the map:
            // no sightline, no range gate. Committed is permanent, and he holds his lock on the
            // player every action after -- the coward's flee in MonsterAI only reads guardState 1,
            // so at 2 he falls straight through to the ordinary hunt and fights.
            if (mon->artifactKind == AK_ONE_RING && mon->guardState == 1
                && (!wraithThrallStands(d) || wraithThrallEngaged(d)))
            {
                mon->guardState = 2;
                mon->aware = true;
                playSound(SFX_QUESTION);
                setMessageDramatic(COLOR_MAGENTA,
                                   "the Witch-King's hatred turns on you directly -- there is nothing left to hide behind.");
                debugLogEvent("GUARD Witch-King COMMITTED (thralls left: %d, engaged: %d)",
                              wraithThrallStands(d) ? 1 : 0, wraithThrallEngaged(d) ? 1 : 0);
            }
            if (mon->artifactKind == AK_ONE_RING && mon->guardState == 2)
                mon->aware = true; // the thread runs floor-wide: he never loses the player again
            // Sturm the METEOR CALLER (batch 139 rework): a recurring, telegraphed barrage.
            // guardState2 holds a pending strike's target (row*COLS + col + 1, 0 = none).
            // guardState is his clock: while a strike is pending it's the FUSE burning down
            // (STURM_METEOR_FUSE of his actions of warning), and otherwise the COOLDOWN
            // counting down to the next mark. 0 with no pending strike means fresh (never
            // engaged). He keeps his distance in MonsterAI and rains meteors from range.
            if (mon->artifactKind == AK_STURM && mon->aware && d.player->flying == 0)
            {
                // (1) A strike is pending: burn the fuse, keep the warning painted, then LAND.
                if (mon->guardState2 != 0)
                {
                    if (--mon->guardState > 0)
                    { // still telegraphing -- he holds and aims, the footprint stays lit
                        drawDungeon(d, 1);
                        toDo.turn += (TURN_BASE / mon->speed);
                        toDo.nextLoc = d.map[mon->row][mon->col];
                        enqueue(events, toDo);
                        continue;
                    }
                    int tr = (mon->guardState2 - 1) / COLS, tc = (mon->guardState2 - 1) % COLS;
                    mon->guardState2 = 0;
                    mon->guardState = STURM_METEOR_COOLDOWN; // recharge for the next one
                    sturmMeteorFalls(&d, mon, tr, tc, STURM_METEOR_TELE_RADIUS, STURM_METEOR_DMG);
                    if (d.player->HP <= 0)
                        return;
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                // Layer-wide trigger (batch 156): the rush wakes the instant the player draws FIRST
                // BLOOD on this floor (kills any monster) -- or the moment Sturm himself is seen.
                // Until then he is nameless ("???") and just holds/kites. No line-of-sight needed:
                // a caller who rains meteors floor-wide senses the player anywhere.
                bool triggered = mon->guardHintShown || sturmFirstBlood(d);
                const char *who = mon->guardHintShown ? "STURM" : "???";
                // (2) First trigger: the opening barrage (right on the player) + the black-hole banner.
                if (mon->guardState == 0 && triggered)
                {
                    mon->guardState = STURM_METEOR_COOLDOWN;
                    playSound(SFX_DIG);
                    setMessageDramatic(COLOR_RED, "%s: \"Meteor Strike.\" The ceiling above you HOWLS--", who);
                    // b778 (#2): show the reach BEFORE the rock arrives. The opening blast is
                    // radius 4 against the recurring strikes' 2, and until now nothing on screen
                    // said so -- the first thing the player learned about the barrage was how much
                    // of the room it had just taken.
                    flashMeteorFootprint(&d, d.player->row, d.player->col, STURM_METEOR_RADIUS);
                    sturmMeteorFalls(&d, mon, d.player->row, d.player->col, STURM_METEOR_RADIUS, STURM_METEOR_FIRST_DMG);
                    if (d.player->HP <= 0)
                        return;
                    int roused = 0;
                    for (int i = 0; i < d.numMons; i++)
                    {
                        Monster &om = d.monsters[i];
                        if (om.dead || &om == mon || om.friendly || om.artifactKind == AK_DUMMY)
                            continue;
                        om.aware = true; // the whole floor comes to investigate
                        if (om.preBentSpeed <= 0)
                        { // grant INTELLIGENCE, bookkept for the restore on Sturm's death
                            om.preBentSpeed = om.speed;
                            om.preBentDmgBase = om.damage.get_base();
                            om.wraithAddedTraits = INTELLIGENCE & ~om.traits;
                            om.traits |= INTELLIGENCE;
                        }
                        roused++;
                    }
                    // The banner's stat buff (sturmStands aura + this INT grant) is now live: tell
                    // the player what just happened to every foe on the floor (owner, batch 156).
                    setMessageDramatic(COLOR_MAGENTA, "You sense a dark aura permeating the dungeon...");
                    debugLogEvent("GUARD Sturm opening barrage: %d roused (first blood)", roused);
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                // (3) Cooldown counting down; when it elapses, MARK the next strike (telegraph).
                // Layer-wide: no sightline required -- the mark lands on the player wherever they are.
                if (mon->guardState > 0)
                {
                    if (--mon->guardState <= 0)
                    {
                        mon->guardState2 = d.player->row * COLS + d.player->col + 1;
                        mon->guardState = STURM_METEOR_FUSE;
                        playSound(SFX_NOTICE);
                        drawDungeon(d, 1); // paint the red warning footprint at once
                        setMessageDramatic(COLOR_RED, "%s marks the ground beneath you -- a meteor is falling. MOVE!", who);
                        debugLogEvent("GUARD Sturm marks a meteor at (%d,%d), fuse %d",
                                      d.player->row, d.player->col, STURM_METEOR_FUSE);
                        toDo.turn += (TURN_BASE / mon->speed);
                        toDo.nextLoc = d.map[mon->row][mon->col];
                        enqueue(events, toDo);
                        continue;
                    }
                    // still cooling -- fall through to his movement (kite, or hunt+melee if last)
                }
            }
            // Meta Knight (b645 rework, owner round-53): the Mach Tornado is GONE. What is left
            // is the Dimensional Cape, the BULLET HELL it opens, and a duel with no exit.
            //   guardState  = blows the player has landed on him (applyPlayerAttackMods tallies).
            //   guardState2 = barrages OPENED so far (b671) -- 1 knives, 2 eruptions, 3 both,
            //   and round again. It was a redundant is-it-open flag; mkHellOpen answers that
            //   off the wall clock, so the field was free to carry the duel's shape instead.
            // The smoke gust is checked FIRST and without the awareness gate: a smoke bomb blinds
            // him for exactly one action, and this is the one he spends tearing it away.
            // b664 (owner round-54): OFF-STAGE. Until the player walks into the arena Meta Knight
            // takes no turns at all -- he does not wake, does not wander, and above all does not
            // cape, which is what used to walk him out of the room the seal is measured against.
            // His turn is spent standing exactly where he was placed.
            if (mkHeldOffstage(d, mon))
            {
                mon->aware = false;
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            if (mon->artifactKind == AK_METAKNIGHT && d.player->smokeTurns > 0)
            {
                d.player->smokeTurns = 0;
                d.smokeRow = -1;
                d.smokeCol = -1;
                mon->aware = true; // the gust clears the air and he is looking right at you
                updateVisible(&d);
                playSound(SFX_DAZZLE);
                drawDungeon(d, 1);
                sameTurnGate();
                setMessageColor(COLOR_MAGENTA,
                                "Meta Knight sweeps his cape -- a GREAT GUST tears your smoke to rags!");
                debugLogEvent("GUARD Meta Knight gusted the smoke bomb away");
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // b692 (owner round-57): "he should not teleport to the player when he first appears."
            // He was arriving with "you have come far enough -- I will not strike an unready foe"
            // and then, on his very first turn, reading the distance and caping straight into the
            // player's face: the entrance promised a standoff and the AI immediately broke it.
            // Now the promise is kept. Until the player closes to MK_ENGAGE_DIST he does not move
            // -- no cape, no step, no barrage -- he simply stands with Galaxia levelled. The
            // approach is the player's to make, and it is a real decision: everything he has
            // starts once it is made. The commitment LATCHES (mkEngaged), so backing off after
            // does not send him politely back to the wall.
            if (mon->artifactKind == AK_METAKNIGHT && !mon->mkEngaged)
            {
                int dist = max(abs(mon->row - d.player->row), abs(mon->col - d.player->col));
                if (dist > MK_ENGAGE_DIST)
                {
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue; // he stands
                }
                mon->mkEngaged = 1;
                mon->aware = true;
                playSound(SFX_NOTICE);
                drawDungeon(d, 1);
                sameTurnGate();
                setMessageDramatic(COLOR_MAGENTA,
                                   "Meta Knight's wings snap open. \"Come, then -- know the difference in our skill!\"");
                debugLogEvent("GUARD Meta Knight ENGAGES at dist %d (player closed to (%d,%d))",
                              dist, d.player->row, d.player->col);
            }
            if (mon->artifactKind == AK_METAKNIGHT && mon->aware && d.player->flying == 0)
            {
                int dist = max(abs(mon->row - d.player->row), abs(mon->col - d.player->col));
                // (A) THE OPENING. Two landed blows and he refuses the exchange: he capes out to
                //     MK_BULLET_DIST tiles -- into a ROOM, never a corridor, he wants the space --
                //     and the knives start. Once open, the barrage is his stance for the fight.
                if (!mkHellOpen(&d) && mon->guardState >= MK_HITS_TO_BULLET)
                {
                    // b668 (owner round-55): the OPENING cape was the last one that could carry
                    // him out of his own room -- it drew a tile from a box around the PLAYER and
                    // asked only that it be a room tile, so a player fighting near the arena's
                    // mouth could open the barrage in the room next door. Inside an arena the
                    // standoff picker (arena-bounded by construction) answers it; the old box
                    // draw survives only for a floor with no arena, and is bounded anyway.
                    int tr = -1, tc = -1;
                    if (d.mkArenaR0 >= 0)
                    {
                        int sr = -1, sc = -1;
                        if (mkStandoffTile(&d, mon, &sr, &sc))
                        {
                            tr = sr;
                            tc = sc;
                        }
                    }
                    for (int tries = 0; tries < 600 && tr < 0; tries++)
                    {
                        int rr = generateValue(max(1, d.player->row - MK_BULLET_DIST - 2),
                                               min(MAX_USE_ROW, d.player->row + MK_BULLET_DIST + 2));
                        int cc = generateValue(max(1, d.player->col - MK_BULLET_DIST - 2),
                                               min(MAX_USE_COL, d.player->col + MK_BULLET_DIST + 2));
                        if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                            continue;
                        if (d.map[rr][cc].hardness != 0 || d.map[rr][cc].entity)
                            continue;
                        if (!mkCapeMayLand(d, rr, cc))
                            continue; // b668: and never, ever outside the arena
                        if (roomIndexOf(d, rr, cc) < 0)
                            continue; // never a corridor: the barrage needs a room to fill
                        if (max(abs(rr - d.player->row), abs(cc - d.player->col)) != MK_BULLET_DIST)
                            continue;
                        tr = rr;
                        tc = cc;
                    }
                    if (tr >= 1)
                    {
                        d.map[mon->row][mon->col].entity = NULL;
                        mon->row = tr;
                        mon->col = tc;
                        d.map[tr][tc].entity = mon;
                        spikeMonsterEntered(&d, mon);
                    }
                    playSound(SFX_NOTICE); // (mkOpenBulletHell counts the barrage -- b671)
                    updateVisible(&d);
                    drawDungeon(d, 1);
                    // b666 (owner round-54): the phase does not start until the player says so.
                    // Everything after mkOpenBulletHell runs on the wall clock with no keypress
                    // gate anywhere in it (b647), which is right once the knives are flying and
                    // wrong for the instant they begin -- being asked to react to a barrage you
                    // have not been told about yet is not difficulty. So the cape line is read
                    // and acknowledged FIRST, the buffer is dropped, and only then does the clock
                    // start: the lead-in and the phase's whole duration are measured from the
                    // keypress, not from a moment the player spent reading.
                    msgCoalescePause();
                    setMessageColor(COLOR_MAGENTA,
                                    "Meta Knight sweeps his cape wide and is GONE -- he lands across the room, blade out. \"Come.\" (press a key when you are ready)");
                    messageWaitMore();
                    msgCoalesceResume();
                    flushinp();
                    mkOpenBulletHell(&d); // b647: from here the barrage runs on the wall clock
                    debugLogEvent("GUARD Meta Knight opens the bullet hell at (%d,%d), dist %d",
                                  mon->row, mon->col,
                                  max(abs(mon->row - d.player->row), abs(mon->col - d.player->col)));
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                // b665 (owner round-54): while the barrage runs, EVERY cape keeps its distance.
                //     A knife is dodged by not standing in its lane, and inside arm's reach there
                //     is no lane -- so a cape that lands him next to the player makes the volleys
                //     unanswerable and turns the phase back into the melee trade it exists to
                //     interrupt. His landings go through mkStandoffTile instead (>= MK_HELL_MIN_DIST,
                //     inside the arena, on a clear line), and the anti-shield blink is off entirely:
                //     it exists to punish a raised guard at contact range, which is the one thing
                //     the barrage may not do.
                bool barrage = mkHellOpen(&d);
                // b670 (owner round-55): the phase stops THROWING before the air is clear. Through
                //     that tail he stands: no cape, no walk, no blink. The player is dodging the
                //     last of his steel and the one thing that must not happen is the duel moving
                //     under them while they do it.
                bool busy = mkPhaseBusy(&d);
                bool aftermath = busy && !barrage;
                // (B) NO EXIT. Run for the edge of his sight and the cape is a certainty -- he
                //     reappears directly BEHIND you. (Checked before the barrage: fleeing is
                //     answered by the cape, never by knives thrown at a back already leaving.)
                bool edgeRun = !aftermath && dist >= max(2, mon->visionRange - MK_EDGE_CAPE_MARGIN);
                // (C) A RAISED shield inside MK_TELEPORT_DIST always draws him behind the brace.
                bool shieldBlink = !busy && d.player->blocking
                                   && itemBlocks(d.player->equipment[OFFHAND_SLOT])
                                   && dist <= MK_TELEPORT_DIST;
                // (D) Otherwise, while the player is not adjacent, the ordinary distance read.
                //     While the barrage is up he holds his ground instead -- the knives are the
                //     pressure, and a cape every other turn would just walk him into the player.
                int capeChance = (dist > 1 && !busy) ? MK_CAPE_PCT_PER_TILE * dist : 0;
                if (edgeRun || shieldBlink || (capeChance > 0 && generateValue(0, 99) < capeChance))
                {
                    int tr = -1, tc = -1;
                    if (barrage)
                    { // b665: mid-barrage he never closes -- he re-opens the range instead
                        int sr = -1, sc = -1;
                        if (mkStandoffTile(&d, mon, &sr, &sc))
                        {
                            tr = sr;
                            tc = sc;
                        }
                    }
                    else if (shieldBlink)
                    { // reappear directly behind the brace
                        int br = d.player->row - d.player->blockDirR, bc = d.player->col - d.player->blockDirC;
                        bool haveFacing = d.player->blockDirR != 0 || d.player->blockDirC != 0;
                        if (haveFacing && br >= 1 && br <= MAX_USE_ROW && bc >= 1 && bc <= MAX_USE_COL
                            && d.map[br][bc].hardness == 0 && mkCapeMayLand(d, br, bc)
                            && (!d.map[br][bc].entity || d.map[br][bc].entity == mon))
                        {
                            tr = br;
                            tc = bc;
                        }
                    }
                    else
                    { // distance read: flank to the FAR side of the player (behind you)
                        int fr = (d.player->row > mon->row) - (d.player->row < mon->row);
                        int fc = (d.player->col > mon->col) - (d.player->col < mon->col);
                        int br = d.player->row + fr, bc = d.player->col + fc;
                        if (br >= 1 && br <= MAX_USE_ROW && bc >= 1 && bc <= MAX_USE_COL
                            && d.map[br][bc].hardness == 0 && mkCapeMayLand(d, br, bc)
                            && (!d.map[br][bc].entity || d.map[br][bc].entity == mon))
                        {
                            tr = br;
                            tc = bc;
                        }
                    }
                    if (tr < 1 && !barrage)
                    { // fall back to any open tile adjacent to the player (outside the arc if shielding)
                        for (int i = d.player->row - 1; i <= d.player->row + 1 && tr < 0; i++)
                            for (int j = d.player->col - 1; j <= d.player->col + 1; j++)
                            {
                                if (i == d.player->row && j == d.player->col)
                                    continue;
                                if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                                    continue;
                                if (d.map[i][j].hardness != 0
                                    || (d.map[i][j].entity && d.map[i][j].entity != mon))
                                    continue;
                                if (!mkCapeMayLand(d, i, j))
                                    continue; // b667: the cape never carries him out of his own arena
                                if (shieldBlink && attackerInBlockArc(*d.player, i, j))
                                    continue;
                                tr = i;
                                tc = j;
                                break;
                            }
                    }
                    if (tr >= 1 && !(mon->row == tr && mon->col == tc))
                    {
                        d.map[mon->row][mon->col].entity = NULL;
                        mon->row = tr;
                        mon->col = tc;
                        d.map[tr][tc].entity = mon;
                        playSound(SFX_SNEAK);
                        drawDungeon(d, 1);
                        sameTurnGate();
                        setMessageColor(COLOR_MAGENTA,
                                        barrage
                                            ? "the cape snaps shut and opens again across the room -- Meta Knight will not be closed with while the knives fly."
                                        : edgeRun
                                            ? "you make the edge of the dark and the cape is already there -- Meta Knight lands at your back!"
                                            : "Meta Knight wraps its cape around itself and disappears... it's beside you!");
                        debugLogEvent("GUARD Meta Knight caped to (%d,%d) [%s], dist %d", tr, tc,
                                      barrage ? "barrage standoff" : edgeRun ? "edge-run" : shieldBlink ? "shield" : "distance",
                                      max(abs(tr - d.player->row), abs(tc - d.player->col)));
                        spikeMonsterEntered(&d, mon);
                        toDo.turn += (TURN_BASE / mon->speed);
                        toDo.nextLoc = d.map[mon->row][mon->col];
                        enqueue(events, toDo);
                        continue;
                    }
                }
                // (E) THE BARRAGE. b647 (owner round-53): the volleys do NOT come out of his turn
                //     any more -- mkHellTick throws them off the wall clock, so the knives keep
                //     coming at the same rate whether the player is sprinting or thinking. His
                //     queue turns during the phase are spent holding the ground he caped to: the
                //     knives are the pressure, and walking at the player would undo them. In arm's
                //     reach he simply duels -- closing the distance is the answer to the barrage,
                //     and the fight has to be winnable somewhere.
                if (busy && dist > 1)
                {
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                // else fall through to normal movement (he approaches / fights)
            }
            // Gary (batch 114): the champion never fights his own battles. First sight of
            // the player sends out BLASTOISE; its faint sends out MEWTWO; both down, the
            // smirk dies -- "GET HIM!" -- and he's a 50-HP pushover in permanent flight.
            if (mon->artifactKind == AK_GARY)
            {
                // b311 (owner): Gary is a ROOM fight now, like MkLeo -- the duel begins only
                // when the player takes the stage (steps into Gary's room), not on first sight
                // from a doorway. If the player leaves, garyStageReset (PlayerInput postlude)
                // recalls his Pokemon and rewinds him to guardState 0, so this re-triggers on
                // re-entry. A corridor-spawned Gary (no room) falls back to the old on-sight cue.
                int garyRoom = roomIndexOf(d, mon->row, mon->col);
                bool onStage = (garyRoom < 0) ? mon->aware
                                              : (roomIndexOf(d, d.player->row, d.player->col) == garyRoom);
                if (mon->guardState == 0 && mon->aware && onStage)
                {
                    mon->guardState = 1;
                    Monster *poke = garySendOut(&d, mon, false);
                    if (poke && g_events)
                    {
                        Event pe;
                        pe.entity = poke;
                        pe.turn = toDo.turn + TURN_BASE / poke->speed;
                        pe.nextLoc = d.map[poke->row][poke->col];
                        enqueue(events, pe);
                    }
                    playSound(SFX_NOTICE);
                    updateVisible(&d);
                    drawDungeon(d, 1);
                    sameTurnGate();
                    setMessageDramatic(COLOR_CYAN, "GARY: \"Go! BLASTOISE!\" A cannon-shelled shape crashes down between you!");
                    // b424 (owner: "gary can send out a pokemon before the player sees who
                    // he is, and thus before they get the fearsome enemy message"): the
                    // shout IS the sighting -- a trainer's call carries. Banner him now if
                    // the sight scan never got the chance (no-op if already shown).
                    announceGuardianNow(d, *mon);
                    debugLogEvent("GUARD Gary sent out Blastoise");
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                // b758 (owner round-65: "implement this, and give blastoise +1 range on hydro pump").
                // ONE FULL RESTORE, and he has only one. Used on Blastoise at a READABLE threshold
                // (under GARY_RESTORE_HP_PCT% of its spawn HP) with the theatre line, so you can see
                // it coming -- and because he has exactly one, BURSTING Blastoise past the line in a
                // single blow DENIES it outright. A burst loadout gets a real, discoverable reward;
                // a chip loadout pays for the privilege. libVerbUsed bit 0 is the spent latch (Gary
                // is a guardian, so he is never a Great Library class and the field is free).
                if (mon->guardState == 1 && !(mon->libVerbUsed & 1))
                {
                    for (int pi = 0; pi < d.numMons; pi++)
                    {
                        Monster &bl = d.monsters[pi];
                        if (bl.dead || bl.artifactKind != AK_BLASTOISE) { continue; }
                        if (bl.spawnHP <= 0) { continue; }
                        if (bl.HP * 100 >= bl.spawnHP * GARY_RESTORE_HP_PCT) { continue; }
                        mon->libVerbUsed |= 1;
                        bl.HP = bl.spawnHP;
                        bl.poisoned = 0; bl.burnTurns = 0; bl.burnDmg = 0; bl.burnHotpot = 0;
                        bl.frozen = 0; bl.slowTurns = 0; bl.fearTurns = 0; bl.fearFrozen = 0;
                        bl.dazzled = 0; bl.nettedTurns = 0; bl.bleedTurns = 0; bl.bleedPerTurn = 0;
                        bl.chargeStunned = 0; bl.libBaredTurns = 0;
                        flagDamageFlash(&bl);
                        playSound(SFX_HEAL);
                        drawDungeon(d, 1);
                        sameTurnGate();
                        setMessageColor(COLOR_YELLOW, "Gary used FULL RESTORE! \"Smell ya later -- you really thought that was it?\" Blastoise is back on its feet, good as new.");
                        messageWaitMore();
                        debugLogEvent("GUARD Gary spent his FULL RESTORE (Blastoise to %d)", bl.HP);
                        break;
                    }
                }
                if (mon->guardState == 1 && !pokemonStands(d, AK_BLASTOISE))
                {
                    mon->guardState = 2;
                    sameTurnGate();
                    setMessageColor(COLOR_CYAN, "Blastoise fainted!");
                    messageWaitMore();
                    Monster *poke = garySendOut(&d, mon, true);
                    if (poke && g_events)
                    {
                        Event pe;
                        pe.entity = poke;
                        pe.turn = toDo.turn + TURN_BASE / poke->speed;
                        pe.nextLoc = d.map[poke->row][poke->col];
                        enqueue(events, pe);
                    }
                    playSound(SFX_NOTICE);
                    updateVisible(&d);
                    drawDungeon(d, 1);
                    sameTurnGate();
                    setMessageDramatic(COLOR_MAGENTA, "GARY: \"Tch. MEWTWO -- end this.\" A pale shape drifts out, eyes glowing.");
                    announceGuardianNow(d, *mon); // b424: the second shout names him too, if somehow unseen
                    debugLogEvent("GUARD Gary sent out Mewtwo");
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                if (mon->guardState == 2 && !pokemonStands(d, AK_MEWTWO))
                {
                    mon->guardState = 3;
                    mon->HP = GARY_BEATEN_HP;
                    mon->speed = GARY_BEATEN_SPEED;
                    mon->damage = StatRange(GARY_BEATEN_DMG, 0);
                    mon->traits = 0; // no more brains than his Pokemon left him
                    playSound(SFX_NOTICE);
                    drawDungeon(d, 1);
                    sameTurnGate();
                    setMessageDramatic(COLOR_GREEN, "You defeated Champion Gary!");
                    setMessageDramatic(COLOR_RED, "GET HIM!");
                    debugLogEvent("GUARD Gary beaten -- now a fleeing pushover (%d HP)", mon->HP);
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                if (mon->guardState == 3)
                    mon->fearTurns = max(mon->fearTurns, 2); // he runs forever (the
                    // batch-111 cornered rule still makes him swing his puny arms)
            }
            // Blastoise out of melee reach: a small chance it spends the action cracking
            // its own shell instead of lumbering closer (batch 114).
            // b758 (owner round-65): "give blastoise +1 range on hydro pump". Twin cannon are twin
            // cannon -- it does not have to be nose to nose to use them. At exactly one tile past
            // melee it fires instead of lumbering closer, which also gives its approach some teeth
            // rather than being a walk the player kites.
            if (mon->artifactKind == AK_BLASTOISE && mon->aware && mon->frozen == 0
                && max(abs(mon->row - d.player->row), abs(mon->col - d.player->col))
                       == 1 + HYDRO_PUMP_RANGE_BONUS
                && mon->lastAttackTurn != playerTurn
                && monsterSeesPlayer(*mon, d))
            {
                mon->lastAttackTurn = playerTurn;
                blastoiseAttack(&d, mon);
                if (d.player->HP <= 0)
                {
                    playSound(SFX_DEATH);
                    debugLogEvent("DEATH player killed by Blastoise at range %d", 1 + HYDRO_PUMP_RANGE_BONUS);
                    playerDeath(d, "Blastoise hosed you down from across the room.");
                    return;
                }
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            if (mon->artifactKind == AK_BLASTOISE && mon->aware
                && mon->guardState < BLASTOISE_SMASH_MAX
                && max(abs(mon->row - d.player->row), abs(mon->col - d.player->col)) > 1
                && generateValue(0, 99) < BLASTOISE_SMASH_ROAM_PCT)
            {
                blastoiseSmash(&d, mon);
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // Mewtwo (batch 114): psychic artillery -- in range it acts from where it
            // floats; out of range it may plot instead of moving.
            if (mon->artifactKind == AK_MEWTWO && mon->aware && mewtwoAct(&d, mon, playerTurn))
            {
                if (d.player->HP <= 0)
                {
                    playSound(SFX_DEATH);
                    debugLogEvent("DEATH player killed by Mewtwo at depth %d", d.player->depth);
                    playerDeath(d, "Mewtwo's psychic power crushed the life out of you.");
                    return;
                }
                toDo.turn += max(1, TURN_BASE * FIGHT_TIME_PCT / (100 * mon->speed));
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // The Final Wave (batch 118/165): the horde holds its room -- telepathic but
            // DORMANT -- until the player has SEEN it and the guardian banner has shown (owner
            // b165: "once the player sees them and the guardian text is displayed, then they can
            // leave the room"). The banner sets guardHintShown across the whole wave at once (the
            // sighting loop, below), so any zombie carrying it means the horde has been spotted
            // (sound since b271: bodies no longer pre-latch the flag at spawn).
            // While held it just holds position; the moment it's seen the wave releases as one,
            // and WAVE_FLANKERS random bodies gain the special strain (smart flanking paths).
            if (mon->artifactKind == AK_WAVE && mon->hordeHeld)
            {
                bool spotted = false;
                for (int i = 0; i < d.numMons; i++)
                    if (d.monsters[i].artifactKind == AK_WAVE && d.monsters[i].guardHintShown)
                    {
                        spotted = true;
                        break;
                    }
                if (!spotted)
                { // not seen yet -- the horde waits, holding its ground
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                int released = 0, flankers = 0;
                int waveIdx[MONSTER_HARD_CAP + 2], nWave = 0;
                for (int i = 0; i < d.numMons; i++)
                {
                    Monster &zm = d.monsters[i];
                    if (zm.dead || zm.artifactKind != AK_WAVE)
                        continue;
                    zm.hordeHeld = false;
                    zm.aware = true;
                    released++;
                    if (nWave < (int)(sizeof(waveIdx) / sizeof(waveIdx[0])))
                        waveIdx[nWave++] = i;
                }
                for (int k = 0; k < WAVE_FLANKERS && nWave > 0; k++)
                {
                    int pick = generateValue(0, nWave - 1);
                    Monster &fz = d.monsters[waveIdx[pick]];
                    waveIdx[pick] = waveIdx[--nWave];
                    fz.traits |= INTELLIGENCE | TELEPATHY;
                    fz.guardState = 1; // marked: one of the special strain
                    flankers++;
                }
                playSound(SFX_NOTICE);
                sameTurnGate();
                setMessageColor(COLOR_RED, "the horde lurches into motion AS ONE -- and %d peel off at a flanking run!",
                                flankers);
                debugLogEvent("GUARD Final Wave released: %d bodies, %d flankers", released, flankers);
            }
            // MkLeo (batch 117): patience is a position. In his room, not adjacent, he
            // reads the neutral LEO_WAIT_PCT% of actions -- and the wait flag arms the
            // whiff-punish (the player stepping adjacent eats a free strike, postlude).
            // A player camping a corridor gets the PS2 line once per camp.
            if (mon->artifactKind == AK_LEO && mon->aware && d.player->flying == 0)
            {
                int pcRoom = roomIndexOf(d, d.player->row, d.player->col);
                if (pcRoom < 0)
                {
                    if (!(mon->guardState2 & 2)
                        && d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                    {
                        mon->guardState2 |= 2;
                        sameTurnGate();
                        setMessageColor(COLOR_YELLOW, "Leo will only fight you in PS2 - er, in a room.");
                        debugLogEvent("GUARD leo refuses the corridor");
                    }
                }
                else
                    mon->guardState2 &= ~2; // back on stage: re-arm the line
                mon->guardState2 &= ~1;
                // Batch 167 (owner: "leo should not back off at all; patience only when there's an
                // EXISTING gap; when he corners the player he keeps attacking"). So he only reads
                // the neutral -- the patience-wait + whiff-punish -- when there is a real GAP (he's
                // NOT adjacent) AND he has NOT cornered you (!leoLedge). Adjacent, or with you
                // pinned to a corner, he presses the attack every time -- he never holds off.
                if (pcRoom >= 0 && pcRoom == roomIndexOf(d, mon->row, mon->col)
                    && max(abs(mon->row - d.player->row), abs(mon->col - d.player->col)) > 1
                    && monsterSeesPlayer(*mon, d)
                    && !leoLedge(d)
                    && generateValue(0, 99) < LEO_WAIT_PCT)
                {
                    mon->guardState2 |= 1; // he waits. You'll wish he hadn't.
                    debugLogEvent("GUARD leo waits (reads the neutral)");
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
            }
            // Samyang Buldak 2x (batch 116; b645): the moment the player lands their FIRST blow
            // on it (guardState bit 2, set in applyPlayerAttackMods) it DUMPS the pot -- fire,
            // and two worn pieces scald-locked off. Once per life; its whole action. The reaction
            // check in the player postlude normally beats this to it; this is the flier fallback.
            if (mon->artifactKind == AK_BULDAK && !(mon->guardState & 1) && (mon->guardState & 4)
                && d.player->flying == 0)
            {
                mon->guardState |= 1;
                buldakDump(&d, mon);
                toDo.turn += (TURN_BASE / mon->speed);
                toDo.nextLoc = d.map[mon->row][mon->col];
                enqueue(events, toDo);
                continue;
            }
            // The gilded doppelganger: its flash copies hound the player alongside it, taking a
            // step toward them on each of the real one's actions so the lineup stays mixed and
            // can't be waited out (moveChainmailDecoys -- copies chase but never strike).
            if (mon->artifactKind == AK_CHAINMAIL && mon->aware)
                moveChainmailDecoys(&d);
            // b756 (owner round-65): THE LIDLESS EYE SWEEPS. Its stare used to be ambient -- a flat
            // burn on the player from anywhere on the floor with a sightline, which is a tax, not a
            // fight. It lays a BEAM down one heading now, rotating EYE_SWEEP_STEP compass steps per
            // action, and the lane stays SCORCHED for EYE_LANE_TURNS of the player's actions,
            // cooking whatever stands in it -- the player and the eye's own rabble alike. Dazzle
            // still suspends it: a blind eye sweeps nothing.
            if (mon->artifactKind == AK_TORCH && mon->aware && mon->dazzled == 0)
            {
                // guardState is the sweep's heading (0..7, N/NE/E/...); guardState2 still counts
                // whether it has tasted the player (the sighting hint reads it).
                static const int eyeDR[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
                static const int eyeDC[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
                // Aim the FIRST sweep of a fight at the player, then rotate: a beam that never
                // pointed at you would be theatre, and one that tracked you would be the old tax
                // with extra steps. It aims once and then turns, so a lane can be baited.
                if (mon->guardAimR < 0)
                {
                    int adr = (d.player->row > mon->row) - (d.player->row < mon->row);
                    int adc = (d.player->col > mon->col) - (d.player->col < mon->col);
                    for (int h = 0; h < 8; h++)
                    {
                        if (eyeDR[h] == adr && eyeDC[h] == adc) { mon->guardState = h; }
                    }
                    mon->guardAimR = 0; mon->guardAimC = 0; // marker: the first aim is spent
                }
                else
                {
                    mon->guardState = (mon->guardState + EYE_SWEEP_STEP) & 7;
                }
                int hr = eyeDR[mon->guardState & 7], hc = eyeDC[mon->guardState & 7];
                d.eyeLaneCt = 0;
                int er = mon->row, ec = mon->col;
                for (int step = 0; step < EYE_LANE_LEN && d.eyeLaneCt < EYE_LANE_MAX; step++)
                {
                    er += hr; ec += hc;
                    if (er < 1 || er > MAX_USE_ROW || ec < 1 || ec > MAX_USE_COL) { break; }
                    if (d.map[er][ec].hardness != 0) { break; } // the gaze stops at the rock
                    d.eyeLaneR[d.eyeLaneCt] = er;
                    d.eyeLaneC[d.eyeLaneCt] = ec;
                    d.eyeLaneCt++;
                }
                d.eyeLaneTurns = d.eyeLaneCt > 0 ? EYE_LANE_TURNS : 0;
                if (d.eyeLaneCt > 0 && d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                {
                    playSound(SFX_FLAME);
                }
                // Everything standing in the fresh lane cooks NOW -- the player first.
                bool caughtPlayer = false;
                int cooked = 0;
                for (int li = 0; li < d.eyeLaneCt; li++)
                {
                    int lr = d.eyeLaneR[li], lc = d.eyeLaneC[li];
                    if (lr == d.player->row && lc == d.player->col) { caughtPlayer = true; continue; }
                    Entity *le = d.map[lr][lc].entity;
                    if (!le || le == (Entity *) d.player || le->dead) { continue; }
                    Monster *lm = (Monster *) le;
                    if (lm == mon || lm->friendly) { continue; } // it does not cook itself; b715's
                                                                 // rule spares the partner
                    lm->HP -= TORCH_GUARD_BURN_DMG;
                    lm->burnTurns = max(lm->burnTurns, TORCH_BURN_TURNS);
                    lm->burnDmg = max(lm->burnDmg, TORCH_BURN_DMG);
                    lm->burnHotpot = 0;
                    flagDamageFlash(lm);
                    cooked++;
                    if (lm->HP <= 0)
                    {
                        // Killed by the eye, not by the player: monsterKillsMonster is the path
                        // that grants NO bounty and NO kill credit (the hoarder's meal uses it).
                        monsterKillsMonster(&d, lm);
                    }
                }
                if (cooked > 0)
                {
                    setMessagePassive("[the gaze sweeps the hall -- %d of its own caught in the beam]", cooked);
                    debugLogEvent("GUARD eye sweep cooked %d of its own", cooked);
                }
                if (caughtPlayer)
                {
                    if (mon->guardState2 == 0)
                    {
                        playSound(SFX_HURT);
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "the beam of the lidless eye sweeps ONTO you -- get out of the lane!");
                    }
                    mon->guardState2++;
                    d.player->HP -= TORCH_GUARD_BURN_DMG;
                    flagDamageFlash(d.player);
                    setMessagePassive("[you are standing in the lidless eye's beam -- %d damage]", TORCH_GUARD_BURN_DMG);
                    debugLogEvent("GUARD eye beam -%d -> %d/%d HP (heading %d, lane %d)",
                                  TORCH_GUARD_BURN_DMG, d.player->HP, d.player->maxHP,
                                  mon->guardState, d.eyeLaneCt);
                    if (d.player->HP <= 0)
                    {
                        playSound(SFX_DEATH);
                        debugLogEvent("DEATH player cooked by the lidless eye at depth %d", d.player->depth);
                        playerDeath(d, "The lidless eye's beam swept across you and did not stop.");
                        return;
                    }
                }
            }
            // The mimic: the moment it slips out of the player's sight it slinks to the
            // nearest OTHER room and lies back down as fresh bait (that is its whole action).
            if (mon->artifactKind == AK_MAJORA
                && d.player->visible[mon->row][mon->col].hardness != LIT_HARDNESS)
            {
                mimicRedisguise(&d, mon);
                if (mon->disguised)
                {
                    // b275 (owner): the vanishing act gets its tell -- the player learns
                    // they lost it, not just that the room went quiet.
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "You lost it... where could it have gone?");
                    debugLogEvent("GUARD mimic slipped from sight and re-baited");
                    mon->fearTurns = 0; // the run worked: the flee clock stops with the act
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
            }
            // The mimic's RUN (batch 73, owner spec): bloodied past half, it bolts -- it
            // wants OUT of the player's sight so it can lie back down as bait (the block
            // above finishes the trick). The run itself is the warhorn's flee pathing
            // (fearTurns) at MASK_FLEE_SPEED_PCT% pace for MASK_FLEE_TURNS of its actions.
            // guardState is the once-per-life ledger: 0 = hasn't run, 1 = running/ran,
            // 2 = the run is over -- it fights to the end and never runs again.
            if (mon->artifactKind == AK_MAJORA)
            {
                if (mon->guardState == 0 && mon->HP * 2 <= mon->spawnHP)
                {
                    mon->guardState = 1;
                    mon->fearTurns = MASK_FLEE_TURNS;
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "It's making a run for it! Don't let it get away!");
                    }
                    debugLogEvent("GUARD mimic bolted at %d/%d HP", mon->HP, mon->spawnHP);
                }
                else if (mon->guardState == 1 && mon->fearTurns == 0)
                {
                    // Still in the player's sight after the whole run: the coward's option
                    // is spent. It turns back to the fight -- for good.
                    mon->guardState = 2;
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "It looks like it has decided to fight to the end");
                    }
                    debugLogEvent("GUARD mimic's run failed -- fighting to the end");
                }
            }
            // Personality (batch 77, owner: "more monster personality"): a SKITTISH creature
            // breaks and RUNS the first time it is badly hurt (once per life -- guardState bit 0
            // is the latch; corner it after the run and it fights), and a FRENZY brute RAGES as
            // it dies (announced once via bit 1; the speed/damage read the HP threshold live
            // below). Ordinary monsters only -- guardians, the boss, and shades keep their
            // scripted nerve. The SKITTISH run reuses the warhorn's flee pathing (fearTurns).
            // Batch 134 (owner): NOT Partner Pikachu -- he is friendly, and this block writes
            // guardState, which his attack-toggle AI repurposes (a set frenzy bit stranded him
            // so he could "never attack anything" again).
            if (mon->artifactKind == AK_NONE && !mon->isBoss && !mon->isShade && !mon->friendly && mon->spawnHP > 0)
            {
                if ((mon->traits & SKITTISH) && !(mon->guardState & 1)
                    && mon->HP * 100 < mon->spawnHP * SKITTISH_HP_PCT)
                {
                    mon->guardState |= 1;
                    mon->fearTurns = SKITTISH_FLEE_TURNS;
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_YELLOW, "%s panics and bolts!", cleanName(mon->name).c_str());
                    }
                    debugLogEvent("SKITTISH %s panicked at %d/%d HP",
                                  cleanName(mon->name).c_str(), mon->HP, mon->spawnHP);
                }
                if ((mon->traits & FRENZY) && !(mon->guardState & 2)
                    && mon->HP * 100 < mon->spawnHP * FRENZY_HP_PCT)
                {
                    mon->guardState |= 2;
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "%s flies into a frenzy!", cleanName(mon->name).c_str());
                    }
                    debugLogEvent("FRENZY %s enraged at %d/%d HP",
                                  cleanName(mon->name).c_str(), mon->HP, mon->spawnHP);
                }
            }
            // The bloated hoarder tends its bag instead of moving when hurt: near death it
            // EATS an adjacent monster whole; below half it drinks (GUARD_CHUG_HEALS uses).
            if (mon->artifactKind == AK_CHUG)
            {
                // b757 (owner round-65: "implement this - consider doing something even more
                // creative with him periodically hiding the bag behind him"): THE BAG IS A TARGET.
                // It sits on its own tile and can be struck (guardAimR/C carries the tile,
                // libBaredTurns is borrowed as the bag's HP -- it is a per-body counter this
                // guardian has no other use for); breaking it ends the drinking for good. And he
                // keeps it on the FAR side of himself from the player, re-tucked every action, so
                // reaching it means going AROUND him. That is the whole verb: the sustain has a
                // physical address, and the address is deliberately awkward.
                if (mon->libBaredTurns == 0 && mon->guardState > 0)
                {
                    mon->libBaredTurns = HOARDER_BAG_HP; // first action: the bag exists
                }
                if (mon->libBaredTurns > 0)
                {
                    int away_r = (mon->row > d.player->row) - (mon->row < d.player->row);
                    int away_c = (mon->col > d.player->col) - (mon->col < d.player->col);
                    if (away_r == 0 && away_c == 0) { away_r = 1; } // stacked: any side will do
                    int br2 = mon->row + away_r, bc2 = mon->col + away_c;
                    if (br2 < 1 || br2 > MAX_USE_ROW || bc2 < 1 || bc2 > MAX_USE_COL
                        || d.map[br2][bc2].hardness != 0 || d.map[br2][bc2].entity)
                    { // no room behind him: it stays where it was rather than vanishing
                        br2 = mon->guardAimR; bc2 = mon->guardAimC;
                    }
                    mon->guardAimR = br2;
                    mon->guardAimC = bc2;
                }
                bool acted = false;
                if (mon->HP * 100 < mon->guardState2 * GUARD_CHUG_EAT_PCT)
                {
                    Monster *meal = NULL;
                    for (int i = mon->row - 1; i <= mon->row + 1 && !meal; i++)
                        for (int j = mon->col - 1; j <= mon->col + 1 && !meal; j++)
                        {
                            if ((i == mon->row && j == mon->col) || i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                                continue;
                            Entity *e = d.map[i][j].entity;
                            if (e && e != d.player && !e->dead)
                                meal = (Monster *)e;
                        }
                    if (meal)
                    {
                        int gained = max(meal->HP, 1);
                        playSound(SFX_KILL);
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "The monster suddenly grabs %s - and eats it alive! It looks quicker -- and meaner.",
                                        cleanName(meal->name).c_str());
                        monsterKillsMonster(&d, meal);
                        mon->HP += gained;
                        // Batch 111 (owner): every heal it takes feeds it -- +speed, +damage.
                        mon->speed += GUARD_CHUG_HEAL_SPD;
                        StatRange hd = mon->damage;
                        hd.set_base(hd.get_base() + GUARD_CHUG_HEAL_DMG);
                        mon->damage = hd;
                        debugLogEvent("GUARD hoarder ate %s (+%d HP -> %d; spd %d dmg base %d)",
                                      cleanName(meal->name).c_str(), gained, mon->HP,
                                      mon->speed, hd.get_base());
                        acted = true;
                    }
                }
                // b757: a broken bag ends the drinking. libBaredTurns < 0 is the "burst" marker
                // (0 would read as "not yet created" above), so the sustain is gone for good.
                if (!acted && mon->libBaredTurns < 0)
                {
                    // nothing to drink from: fall through to its ordinary turn
                }
                else if (!acted && mon->guardState > 0 && mon->HP * 100 <= mon->guardState2 * GUARD_CHUG_HEAL_PCT)
                {
                    mon->guardState--;
                    mon->HP += GUARD_CHUG_HEAL_AMT;
                    if (mon->HP > mon->guardState2)
                        mon->HP = mon->guardState2; // its bag restores, never overfills
                    // Batch 111 (owner): every heal it takes feeds it -- +speed, +damage.
                    mon->speed += GUARD_CHUG_HEAL_SPD;
                    StatRange hd = mon->damage;
                    hd.set_base(hd.get_base() + GUARD_CHUG_HEAL_DMG);
                    mon->damage = hd;
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                    {
                        playSound(SFX_POTION); // b779: guzzling IS drinking -- the glug says what it did
                        sameTurnGate();
                        setMessageColor(COLOR_GREEN, "the monster wrenches something from its bag and guzzles it -- its wounds close, and it looks quicker and meaner!");
                    }
                    debugLogEvent("GUARD hoarder drank (+%d HP -> %d, %d drinks left; spd %d dmg base %d)",
                                  GUARD_CHUG_HEAL_AMT, mon->HP, mon->guardState, mon->speed, hd.get_base());
                    acted = true;
                }
                if (acted)
                { // the meal/drink was its whole action
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
            }
            // b364 (owner): the WINTER SOLDIER (nee Medusa). At half HP the conditioning
            // slips ONCE -- he stands down a beat ("...who the hell is Bucky?"), and on his
            // next action the handler's words take him: +WINTER_RAGE_SPEED speed and
            // +WINTER_RAGE_DMG damage base for the rest of the fight. guardState is the
            // phase latch (0 untriggered / 1 faltered / 2 raged; saved, so a reload can
            // never stack a second rage).
            if (mon->artifactKind == AK_AEGIS)
            {
                if (mon->guardState == 0 && mon->HP * 2 < mon->spawnHP)
                {
                    mon->guardState = 1;
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS || d.fullMapLit)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_CYAN, "the Winter Soldier falters mid-stride -- \"...who the hell is Bucky?\"");
                    }
                    debugLogEvent("GUARD Winter Soldier faltered at %d/%d HP", mon->HP, mon->spawnHP);
                    toDo.turn += (TURN_BASE / mon->speed); // the lapse is his whole action
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue;
                }
                if (mon->guardState == 1)
                {
                    mon->guardState = 2;
                    mon->speed += WINTER_RAGE_SPEED;
                    StatRange hd = mon->damage;
                    hd.set_base(hd.get_base() + WINTER_RAGE_DMG);
                    mon->damage = hd;
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS || d.fullMapLit)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "his eyes empty out. \"You are my mission.\" -- the metal arm whirs to full power!");
                    }
                    debugLogEvent("GUARD Winter Soldier raged (+%d speed, +%d dmg base)",
                                  WINTER_RAGE_SPEED, WINTER_RAGE_DMG);
                    // no continue: the mission resumes on this very beat
                }
            }
            // The marble gargoyle labors through its flight cycle: GUARD_CLOAK_PHASE actions
            // on the ground, then as many aloft (out of melee's reach -- see the attack gate).
            if (mon->artifactKind == AK_CLOAK)
            {
                bool wasAir = guardianAirborne(*mon);
                mon->guardState++;
                bool isAir = guardianAirborne(*mon);
                if (wasAir != isAir && d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                {
                    sameTurnGate();
                    setMessageColor(COLOR_CYAN, isAir ? "the gargoyle heaves itself into the air on straining wings!"
                                                      : "the gargoyle crashes back down onto the stone.");
                }
                // b756 (owner round-65: "implement this"): ALOFT IT IS CHOOSING WHERE TO LAND.
                // The airborne half used to be a pause -- melee-proof, so the optimal play was to
                // walk away and wait, which is the worst thing a fight can teach. Now it marks a
                // tile (drawn, so the telegraph is real), and the mark is committed a beat before
                // the landing: land ON the player and it is a SLAM with knockback; land beside them
                // and it has simply out-positioned you. The answer is footwork, plus something that
                // reaches while it is up there -- projectiles were never blocked by guardianAirborne.
                if (isAir && mon->aware)
                { // re-mark each airborne beat, always adjacent-or-onto the player, so the mark
                  // TRACKS -- dodging it has to be done on the landing beat, not five turns early
                    int mr = d.player->row, mc = d.player->col;
                    if (generateValue(0, 2) > 0)
                    { // two thirds of the time it aims BESIDE you, which is the positioning half
                        int tries = 0;
                        do {
                            mr = d.player->row + generateValue(-1, 1);
                            mc = d.player->col + generateValue(-1, 1);
                            tries++;
                        } while (tries < 8
                                 && (mr < 1 || mr > MAX_USE_ROW || mc < 1 || mc > MAX_USE_COL
                                     || d.map[mr][mc].hardness != 0 || d.map[mr][mc].entity));
                        if (mr < 1 || mr > MAX_USE_ROW || mc < 1 || mc > MAX_USE_COL
                            || d.map[mr][mc].hardness != 0 || d.map[mr][mc].entity)
                        { mr = d.player->row; mc = d.player->col; }
                    }
                    mon->guardAimR = mr;
                    mon->guardAimC = mc;
                }
                else if (wasAir && !isAir && mon->guardAimR >= 0)
                { // THE LANDING. Onto the player is a slam; onto open ground is a reposition.
                    int lr = mon->guardAimR, lc = mon->guardAimC;
                    bool ontoPlayer = (lr == d.player->row && lc == d.player->col);
                    if (!ontoPlayer && lr >= 1 && lr <= MAX_USE_ROW && lc >= 1 && lc <= MAX_USE_COL
                        && d.map[lr][lc].hardness == 0 && !d.map[lr][lc].entity)
                    {
                        d.map[mon->row][mon->col].entity = NULL;
                        mon->row = lr; mon->col = lc;
                        d.map[lr][lc].entity = (Entity *) mon;
                        if (d.player->visible[lr][lc].hardness == LIT_HARDNESS)
                        {
                            playSound(SFX_TRIP);
                            sameTurnGate();
                            setMessageColor(COLOR_CYAN, "the gargoyle drops onto the stone exactly where it meant to.");
                        }
                        debugLogEvent("GUARD gargoyle landed at (%d,%d) [reposition]", lr, lc);
                    }
                    else if (ontoPlayer)
                    { // the SLAM -- damage plus the knockback the kangaroo's launch already owns
                        int slam = GARGOYLE_SLAM_DMG;
                        slam = bubbleAbsorb(&d, slam, mon); // b752: the bubble catches a slam too
                        if (slam > 0)
                        {
                            d.player->HP -= slam;
                            flagDamageFlash(d.player);
                        }
                        playSound(SFX_HURT);
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "the gargoyle comes down ON TOP OF YOU -- all that stone at once!");
                        debugLogEvent("GUARD gargoyle SLAM for %d -> %d/%d HP", slam,
                                      d.player->HP, d.player->maxHP);
                        if (d.player->HP <= 0)
                        {
                            playSound(SFX_DEATH);
                            playerDeath(d, "A marble gargoyle landed on you from twenty feet up.");
                            return;
                        }
                        bool slamDug = false;
                        knockbackPlayer(&d, mon, &slamDug);
                        if (slamDug) { mapDug = true; }
                    }
                    mon->guardAimR = -1;
                    mon->guardAimC = -1;
                }
            }
            // b756 (owner round-65: "implement this" on the quicksilver wraith): THE COMMITTED LANE.
            // It picks a heading, runs the whole length of it, and OVERSHOOTS past the player --
            // and it may only change heading ONCE per dash, so it cannot corner with you. Corners,
            // doorways and standing where its lane cannot bend are the counter; no amount of speed
            // on the player's side makes it worse, which is the anti-loadout the old 2x pin was.
            // guardState = the heading (0..7) + 1, 0 meaning "no lane committed yet";
            // guardState2 = 1 while the turn for THIS dash has been spent.
            if (mon->artifactKind == AK_BOOTS && mon->aware && mon->frozen == 0
                && mon->fearTurns == 0 && mon->nettedTurns == 0)
            {
                static const int wDR[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
                static const int wDC[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
                int adr = (d.player->row > mon->row) - (d.player->row < mon->row);
                int adc = (d.player->col > mon->col) - (d.player->col < mon->col);
                int wantH = 0;
                for (int h = 0; h < 8; h++)
                {
                    if (wDR[h] == adr && wDC[h] == adc) { wantH = h; }
                }
                int haveH = mon->guardState > 0 ? mon->guardState - 1 : -1;
                bool mayTurn = (haveH < 0) || (mon->guardState2 == 0);
                int useH = haveH;
                if (haveH != wantH && mayTurn)
                {
                    useH = wantH;
                    if (haveH >= 0) { mon->guardState2 = 1; } // the one turn of this dash, spent
                }
                if (useH < 0) { useH = wantH; }
                mon->guardState = useH + 1;
                int hr = wDR[useH], hc = wDC[useH];
                // Lay the trail in the shared guardian-lane arrays. Safe to share with the lidless
                // eye's scorch: there is at most ONE artifact (and so one artifact guardian) per
                // floor -- the hard invariant in the artifact placement rules -- so the two can
                // never both be laying a lane on the same floor.
                d.eyeLaneCt = 0;
                int wr = mon->row, wc = mon->col, travelled = 0;
                for (int step = 0; step < WRAITH_DASH_LEN; step++)
                {
                    int nr2 = wr + hr, nc2 = wc + hc;
                    if (nr2 < 1 || nr2 > MAX_USE_ROW || nc2 < 1 || nc2 > MAX_USE_COL) { break; }
                    if (d.map[nr2][nc2].hardness != 0) { break; }   // it cannot bend around rock
                    if (nr2 == d.player->row && nc2 == d.player->col)
                    { // it does not stop ON you -- it goes PAST. Slip around the tile if there is
                      // room on the same heading; otherwise the lane ends here, beside you.
                        int br2 = nr2 + hr, bc2 = nc2 + hc;
                        if (br2 < 1 || br2 > MAX_USE_ROW || bc2 < 1 || bc2 > MAX_USE_COL
                            || d.map[br2][bc2].hardness != 0 || d.map[br2][bc2].entity) { break; }
                        continue; // the overshoot passes over the player's tile without taking it
                    }
                    if (d.map[nr2][nc2].entity) { break; }
                    wr = nr2; wc = nc2;
                    travelled++;
                    if (d.eyeLaneCt < EYE_LANE_MAX)
                    {
                        d.eyeLaneR[d.eyeLaneCt] = wr;
                        d.eyeLaneC[d.eyeLaneCt] = wc;
                        d.eyeLaneCt++;
                    }
                }
                if (travelled > 0)
                {
                    d.map[mon->row][mon->col].entity = NULL;
                    mon->row = wr; mon->col = wc;
                    d.map[wr][wc].entity = (Entity *) mon;
                    d.eyeLaneTurns = 1; // the smear is visible for exactly one action
                    spikeMonsterEntered(&d, mon);
                    if (d.player->visible[wr][wc].hardness == LIT_HARDNESS)
                    {
                        playSound(SFX_CHARGE);
                        drawDungeon(d, 1);
                    }
                    debugLogEvent("GUARD wraith dashed %d tiles on heading %d (turn %s)",
                                  travelled, useH, mon->guardState2 ? "spent" : "available");
                    mapDug = true; // the flood source's neighbourhood changed mid-turn
                    toDo.turn += (TURN_BASE / mon->speed);
                    toDo.nextLoc = d.map[mon->row][mon->col];
                    enqueue(events, toDo);
                    continue; // the dash IS its action
                }
                // Boxed in on its own lane: the commitment is broken and the next dash may turn.
                mon->guardState = 0;
                mon->guardState2 = 0;
            }
            // A REFLEX ambusher (shadow assassin, razorfiend) springs its trap ONCE: the
            // first time it has the player dead to rights -- aware, in sight, within
            // REFLEX_LUNGE_RANGE tiles -- it crosses the gap in one blur and lands beside
            // them. The lunge is its whole action; the blades follow on the next one.
            // guardState doubles as the once-only latch (rabble only: guardians and the
            // boss keep their own guardState meanings).
            // b720 (owner round-62 #4: "retiarius's net should stop assassin dash"). The net's
            // ROOT is applied far below, where the chosen step is overwritten with the foe's own
            // cell -- but the lunge does not take a step, it TELEPORTS the ambusher across the
            // room and rewrites its position itself, so the root never saw it. A netted assassin
            // blurred straight out of the cords, which makes the one off-hand bought to answer
            // dashers the one thing that never answered them.
            if ((mon->traits & REFLEX) && mon->artifactKind == AK_NONE && !mon->isBoss
                && mon->aware && !(mon->guardState & 3) && mon->dazzled == 0 && mon->fearTurns == 0
                && mon->nettedTurns == 0
                && d.player->flying == 0 && monsterSeesPlayer(*mon, d)
                && !playerOnLeoStage(d)) // b452: a spectator can't DASH onto Leo's stage (razorfiend bug)
            {
                int gap = max(abs(mon->row - d.player->row), abs(mon->col - d.player->col));
                // b531 (owner round-42): Captain America's Shield no longer BALKS the dash
                // (the old batch-69 deterrence). Like Miyamoto's Daisho, it now lets the
                // assassin blur in and turns the opening blow aside for zero damage at the
                // strike site below (an un-brandished shield whips off the back and knocks the
                // dasher back a tile). So the dash always fires here when the gap is right.
                if (gap >= 2 && gap <= REFLEX_LUNGE_RANGE)
                {
                    // b755 (Great Library, ASSASSIN verb): a full card on the dashers means YOU READ
                    // THE LUNGE. It still comes -- the blur is not prevented, which is the point --
                    // but it arrives exactly where you were waiting, and lands ROOTED for a beat.
                    // A capability ("I know where it will be"), not the anti-button "dashes fail".
                    bool libReadLunge = libVerbVs(*d.player, *mon);
                    int lr = -1, lc = -1, bestD = 99;
                    for (int rr = d.player->row - 1; rr <= d.player->row + 1; rr++)
                    {
                        for (int cc = d.player->col - 1; cc <= d.player->col + 1; cc++)
                        {
                            if (rr == d.player->row && cc == d.player->col)
                                continue;
                            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                                continue;
                            if (d.map[rr][cc].hardness != 0 || d.map[rr][cc].entity)
                                continue;
                            int dd = max(abs(rr - mon->row), abs(cc - mon->col));
                            if (dd < bestD) { bestD = dd; lr = rr; lc = cc; }
                        }
                    }
                    if (lr >= 0)
                    {
                        // Bit 1 = sprung, opener still owed -- the window the Daisho auto-parry
                        // reads (batch 58). Batch 199 (owner: the grave dancer's opener slipped
                        // the parry): the window now lasts until the ambusher THROWS that opener,
                        // not until the player's next queue-interleaved action -- at dancer speed
                        // 20 vs player 15 the interleaving is invisible, and the catalog promise
                        // ("no ambusher's opening blow finds you unguarded") is unconditional.
                        // Bits, not values: the b179 opportunist lurk latch shares guardState
                        // (no species carries both since b270, but the discipline stays).
                        mon->guardState |= 2;
                        monLunged = true; // pace this blur at the dash beat (batch 71)
                        int dashR0 = mon->row, dashC0 = mon->col; // b438: where the blur began
                        d.map[mon->row][mon->col].entity = NULL;
                        mon->row = lr; mon->col = lc;
                        d.map[lr][lc].entity = mon;
                        if (d.player->visible[lr][lc].hardness == LIT_HARDNESS)
                        {
                            playSound(SFX_SNEAK);
                            drawDungeon(d, 1);
                            sameTurnGate();
                            setMessageColor(COLOR_RED, "%s blurs across the room -- it's on you!",
                                            cleanName(mon->name).c_str());
                        }
                        debugLogEvent("LUNGE %s closed %d tiles to (%d,%d)",
                                      cleanName(mon->name).c_str(), gap, lr, lc);
                        // b438 (owner round-33): the blur crosses the ground -- bill each spikeweed
                        // tile it dashes OVER, not just where it lands. Walk the straight line from
                        // the origin (already billed by the b244 standing bite) to the landing; the
                        // per-tile no-double-bite guard lets each distinct plant crossed bite once.
                        {
                            int wr = dashR0, wc = dashC0;
                            while ((wr != lr || wc != lc) && !mon->dead)
                            {
                                wr += (lr > wr) - (lr < wr);
                                wc += (lc > wc) - (lc < wc);
                                if (wr == lr && wc == lc)
                                    break; // the landing is billed by spikeMonsterEntered below
                                spikeBiteTile(&d, mon, wr, wc);
                            }
                        }
                        // Batch 112: a dash ONTO a spike lands twice as hard (assassin class).
                        spikeMonsterEntered(&d, mon);
                        // b755 (Great Library, ASSASSIN verb): the read lunge lands ROOTED. Applied
                        // after the blur resolves, so the ambusher still gets across the room and
                        // still owes its opener -- it simply cannot dash away from the answer.
                        if (libReadLunge && !mon->dead && !mkShrugsOffTempo(mon))
                        {
                            mon->frozen += LIB_VERB_ROOT_TURNS;
                            flagDamageFlash(mon);
                            sameTurnGate();
                            setMessageColor(COLOR_YELLOW, "you have read this lunge a hundred times -- %s lands exactly where you were waiting, and cannot move.",
                                            cleanName(mon->name).c_str());
                            debugLogEvent("LIB verb ASSASSIN: read lunge rooted %s for %d",
                                          cleanName(mon->name).c_str(), LIB_VERB_ROOT_TURNS);
                        }
                        toDo.turn += (TURN_BASE / mon->speed);
                        toDo.nextLoc = d.map[mon->row][mon->col];
                        enqueue(events, toDo);
                        continue;
                    }
                }
            }
            // The ronin shade re-reads the duel and settles into a fresh stance each action.
            // b758 (owner round-65): THE RONIN READS YOU. Its stance used to be a die roll, which
            // made "it reads your stance and answers with its own" a line in the bestiary and
            // nothing else. It commits off what the player DID LAST -- repeat yourself and it is
            // already there; vary and it is wrong. Deliberately the same system as the Daisho's own
            // ability seen from the other side: the guardian teaches the artifact it carries.
            //   after a MELEE action  -> it guards (stance 2), expecting another swing
            //   after a RANGED action -> it closes and reads shafts (stance 1)
            //   after anything else   -> it attacks (stance 0)
            if (mon->artifactKind == AK_DAISHO)
            {
                int read = d.player->lastActionKind;
                mon->guardState = (read == ACT_MELEE) ? 2 : (read == ACT_RANGED) ? 1 : 0;
            }
            // Batch 111 (owner): cornered prey fights. A fleeing monster that cannot put
            // any MORE ground between itself and a player CORNERED_FIGHT_DIST tiles away
            // or closer -- every open neighbor is no farther than where it stands -- drops
            // the flight instinct and wheels around. The fear ends; this very action it
            // moves (or strikes) like anything else.
            // Batch 297 (owner): but NOT while it is still on FIRE -- a burning panicker
            // can't collect itself to turn and fight; it keeps flailing (MonsterAI's erratic
            // burn-panic) until the flames gutter out, cornered or not.
            if (mon->fearTurns > 0 && mon->burnTurns <= 0)
            {
                int gap = max(abs(mon->row - d.player->row), abs(mon->col - d.player->col));
                if (gap <= CORNERED_FIGHT_DIST)
                {
                    bool canGain = false;
                    for (int i = mon->row - 1; i <= mon->row + 1 && !canGain; i++)
                        for (int j = mon->col - 1; j <= mon->col + 1 && !canGain; j++)
                        {
                            if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                                continue;
                            if (d.map[i][j].hardness != 0 || d.map[i][j].entity)
                                continue;
                            if (max(abs(i - d.player->row), abs(j - d.player->col)) > gap)
                                canGain = true;
                        }
                    if (!canGain)
                    {
                        mon->fearTurns = 0;
                        if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                        {
                            sameTurnGate();
                            setMessageColor(COLOR_RED, "%s is backed against the wall -- it wheels around to fight!",
                                            cleanName(mon->name).c_str());
                        }
                        debugLogEvent("CORNERED %s stops fleeing (gap %d)", cleanName(mon->name).c_str(), gap);
                    }
                }
            }
            // MkLeo's arena (batch 158, owner): while Leo lives and the player is fighting him ON
            // HIS STAGE, every OTHER hostile is a SPECTATOR -- it won't fire into the ring, won't
            // push in, and holds at the doorway cheering him on (piling up to plug the exits).
            // The gate lifts the instant Leo falls or the player steps back off the stage.
            int leoRoomIdx = -1;
            Monster *leoMon = NULL;
            for (int i = 0; i < d.numMons; i++)
                if (!d.monsters[i].dead && d.monsters[i].artifactKind == AK_LEO)
                {
                    leoMon = &d.monsters[i];
                    leoRoomIdx = roomIndexOf(d, leoMon->row, leoMon->col);
                    break;
                }
            bool leoArena = leoRoomIdx >= 0 && roomIndexOf(d, d.player->row, d.player->col) == leoRoomIdx;
            // b274 (owner): word of the match spreads. The moment the player takes the stage,
            // every plain hostile on the floor gets INTELLIGENCE+TELEPATHY on LOAN (the
            // LOANED_* markers ride the saved traits word so Leo's death strips exactly what
            // was borrowed) and wakes -- the whole floor heads over to spectate. Once per
            // match: Leo's guardState bit 1 latches the sweep.
            if (leoArena && leoMon && !(leoMon->guardState & LEO_CROWD_WISE))
            {
                leoMon->guardState |= LEO_CROWD_WISE;
                int loaned = 0;
                for (int i = 0; i < d.numMons; i++)
                {
                    Monster &sm = d.monsters[i];
                    if (sm.dead || sm.friendly || sm.isBoss || sm.disguised
                        || sm.artifactKind != AK_NONE)
                        continue;
                    if (!(sm.traits & INTELLIGENCE))
                        sm.traits |= INTELLIGENCE | LOANED_INT;
                    if (!(sm.traits & TELEPATHY))
                        sm.traits |= TELEPATHY | LOANED_TELE;
                    sm.aware = true;
                    loaned++;
                }
                debugLogEvent("GUARD leo match begins: %d hostiles get wind of it and head over", loaned);
            }
            bool spectating = leoArena && mon->artifactKind != AK_LEO && !mon->isBoss && !mon->friendly
                              && mon->artifactKind != AK_DUMMY && mon->aware
                              && roomIndexOf(d, mon->row, mon->col) != leoRoomIdx;
            // An aware ARCHER in range with a clear sightline shoots INSTEAD of moving --
            // the shot is its whole action, so re-enqueue and move to the next event.
            // (Not on the action it FIRST saw the player: justSpotted holds its fire.)
            // Two-type speed: a monster's shot is priced like the player's -- a fight
            // action stretched by the draw (FIGHT_TIME_PCT x BOW_DRAW_TIME_PCT of a step).
            // A spectator never looses into the ring.
            if (mon->dazzled == 0 && !justSpotted && !spectating && archerTryShoot(&d, mon, playerTurn))
            {
                toDo.turn += max(1, TURN_BASE * FIGHT_TIME_PCT * BOW_DRAW_TIME_PCT / (10000 * mon->speed));
                toDo.nextLoc = calculateNextCell(*mon, d);
                enqueue(events, toDo);
                continue;
            }
            // Batch 122: a non-PACK held body is one of Sturm's BODYGUARDS -- it breaks
            // formation the instant it wakes (sees the player, or the meteor rouses it), then
            // hunts freely. PACK swarms keep their own release rule (first blood, below).
            if (mon->hordeHeld && !(mon->traits & PACK) && mon->aware)
                mon->hordeHeld = false;
            // Batch 127: Partner Pikachu in ATTACK MODE fires his thunderbolt from HIS turn --
            // in zap range and in an attack posture, he zaps and holds (the bolt IS his action);
            // out of range, calculateNextCell kites him at the standoff. If the mark leaves the
            // player's sight (or dies), attack mode ends and he trots home to the heel.
            // b323 (owner): a friendly partner rides the flier's SHOULDER -- his position
            // syncs to the player (clearing any stale grid entry from an odd liftoff path)
            // so his zap block below ranges from the sky. He takes no steps aloft.
            if (mon->friendly && d.player->flying > 0)
            {
                if (d.map[mon->row][mon->col].entity == (Entity *) mon)
                    d.map[mon->row][mon->col].entity = NULL;
                mon->row = d.player->row;
                mon->col = d.player->col;
            }
            bool pikaZapped = false, pikaWasRetreating = false;
            if (mon->friendly && d.player->pikaAttacking && d.player->pikaTarget)
            {
                Monster *tgt = d.player->pikaTarget;
                bool alive = !tgt->dead;
                bool visible = alive && d.player->visible[tgt->row][tgt->col].hardness == LIT_HARDNESS;
                if (!visible)
                {
                    d.player->pikaAttacking = 0;
                    d.player->pikaTarget = NULL;
                    mon->guardState = 0;
                    if (alive)
                    {
                        sameTurnGate();
                        setMessage("Pikachu lets its foe go and comes back to you."); // b292: plain dialogue
                    }
                }
                else
                {
                    int dist = max(abs(mon->row - tgt->row), abs(mon->col - tgt->col));
                    // b653 (owner round-53): the bolt needs a LANE. Range alone let him shoot
                    // through a wall at something in the next room -- and with the target unable
                    // to answer, that was a free kill button on anything the player could see
                    // around a corner.
                    bool lane = clearLineOfSight(d, mon->row, mon->col, tgt->row, tgt->col);
                    if (dist <= PIKA_ZAP_RANGE && lane && mon->guardState == 0 && !garyUntouchable(*tgt))
                    {
                        pikachuZap(&d, mon, tgt);
                        bool killedIt = tgt->dead;
                        // b653 (owner): he backs off ONLY from something that can actually hit him
                        // where he stands -- an ADJACENT melee foe -- and never from something
                        // faster than he is (he knows he would just be struck in the back the whole
                        // way). Everything else he stands and fights, which is what a partner at
                        // PIKA_SPEED should look like.
                        bool canKillNext = !killedIt && tgt->HP <= PIKA_ZAP_MAX;
                        bool targetFaster = !killedIt && tgt->speed >= mon->speed;
                        bool meleeOnHim = !killedIt && !(tgt->traits & ARCHER) && dist <= 1;
                        mon->guardState = (killedIt || canKillNext || targetFaster || !meleeOnHim) ? 0 : 1;
                        if (killedIt)
                        {
                            d.player->pikaAttacking = 0;
                            d.player->pikaTarget = NULL;
                        }
                        pikaZapped = true;
                    }
                    else if (mon->guardState == 1)
                        pikaWasRetreating = true;
                }
            }
            toDo.nextLoc = calculateNextCell(*mon, d);
            // b566 (owner round-45 #34): a retiarius's-net-TANGLED foe is ROOTED -- the cords hold
            // it fast. A melee foe may still swing at an adjacent player (nextLoc == the player's
            // cell resolves as its attack below), but it cannot take a STEP. A netted ARCHER is
            // bound entirely (archerTryShoot bailed above) -- it just thrashes in place. The root
            // ticks down in the player postlude, so a pair caught by one net frees together.
            if (mon->nettedTurns > 0)
            {
                bool attacksPlayer = toDo.nextLoc.row == d.player->row && toDo.nextLoc.col == d.player->col;
                if ((mon->traits & ARCHER) || !attacksPlayer)
                    toDo.nextLoc = d.map[mon->row][mon->col]; // held in the cords
            }
            // Spectator behaviour (batch 158; b450 owner round-34: "make monsters fill in around
            // the arena to make room for other monsters"): a spectator never enters the ring. It
            // routes to an OPEN corridor cell that borders the arena -- a front-row seat -- and holds
            // there cheering Leo on. Occupied seats are skipped, so the crowd FILLS IN around the
            // perimeter instead of all funneling to one doorway and plugging it (the old behaviour).
            if (spectating)
            {
                bool seated = false; // mon already borders an arena cell (a seat with a view)
                for (int sr = mon->row - 1; sr <= mon->row + 1 && !seated; sr++)
                    for (int sc = mon->col - 1; sc <= mon->col + 1 && !seated; sc++)
                        if (sr >= 1 && sr <= MAX_USE_ROW && sc >= 1 && sc <= MAX_USE_COL
                            && roomIndexOf(d, sr, sc) == leoRoomIdx)
                            seated = true;
                if (seated)
                {
                    if (!mon->spectator)
                    { // fresh arrival at the front row: the crowd feeds Leo's showmanship (owner)
                      // b333: the cheer always announces -- the doorway sits outside the light mid-duel
                        sameTurnGate();
                        if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                            setMessageColor(COLOR_YELLOW, "%s came over to watch the match... it's cheering Leo on!",
                                            cleanName(mon->name).c_str());
                        else
                            setMessageColor(COLOR_YELLOW, "a new voice joins the crowd beyond the stage -- the cheering for Leo swells!");
                        if (leoMon)
                        {
                            leoMon->evasion += LEO_SPECTATOR_EVA;
                            StatRange ld = leoMon->damage;
                            ld.set_base(ld.get_base() + LEO_SPECTATOR_DMG);
                            leoMon->damage = ld;
                            debugLogEvent("GUARD leo fed by the crowd: eva %d dmg base %d",
                                          leoMon->evasion, leoMon->damage.get_base());
                        }
                    }
                    mon->spectator = 1;
                    toDo.nextLoc = d.map[mon->row][mon->col]; // front row -- hold and cheer
                }
                else
                { // not seated: step to the best OPEN, UNOCCUPIED corridor neighbour toward a seat
                  // (nearest Leo, preferring cells that themselves border the ring). Skipping
                  // occupied cells spreads later arrivals to other seats around the arena.
                    int bestR = mon->row, bestC = mon->col, bestScore = -1000000;
                    for (int sr = mon->row - 1; sr <= mon->row + 1; sr++)
                        for (int sc = mon->col - 1; sc <= mon->col + 1; sc++)
                        {
                            if (sr == mon->row && sc == mon->col) continue;
                            if (sr < 1 || sr > MAX_USE_ROW || sc < 1 || sc > MAX_USE_COL) continue;
                            if (d.map[sr][sc].hardness != 0 || d.map[sr][sc].entity) continue; // wall/occupied
                            if (roomIndexOf(d, sr, sc) == leoRoomIdx) continue;                 // never INTO the ring
                            int dist = leoMon ? max(abs(sr - leoMon->row), abs(sc - leoMon->col)) : 0;
                            bool borders = false;
                            for (int br = sr - 1; br <= sr + 1 && !borders; br++)
                                for (int bc = sc - 1; bc <= sc + 1 && !borders; bc++)
                                    if (br >= 1 && br <= MAX_USE_ROW && bc >= 1 && bc <= MAX_USE_COL
                                        && roomIndexOf(d, br, bc) == leoRoomIdx)
                                        borders = true;
                            int score = (borders ? 1000 : 0) - dist * 10;
                            if (score > bestScore) { bestScore = score; bestR = sr; bestC = sc; }
                        }
                    toDo.nextLoc = d.map[bestR][bestC];
                }
            }
            if (pikaZapped)
                toDo.nextLoc = d.map[mon->row][mon->col]; // the bolt was his action -- hold ground
            if (mon->friendly && d.player->flying > 0)
                toDo.nextLoc = d.map[mon->row][mon->col]; // b323: on the shoulder -- no steps aloft
            if (pikaWasRetreating)
                mon->guardState = 0; // the retreat step is spent; re-engage next turn
            // Horde hold: an un-woken held monster may not step OUT of its spawn room -- a PACK
            // guards its ground until the player strikes one (which clears hordeHeld); Sturm's
            // bodyguards hold his room until they wake (cleared just above). Either may still
            // move freely WITHIN the room (or attack from it).
            if (mon->hordeHeld)
            {
                int curRoom = roomIndexOf(d, mon->row, mon->col);
                int nextRoom = roomIndexOf(d, toDo.nextLoc.row, toDo.nextLoc.col);
                if (curRoom >= 0 && nextRoom != curRoom)
                    toDo.nextLoc = d.map[mon->row][mon->col]; // hold: don't leave the room
            }
            // b631 (owner round-51 #1): THE BASTION LINE. While the plate's wearer stands
            // planted (stoodGround -- the last action was anything but a step), a foe that has
            // closed to arm's reach cannot break contact: it may swing, and it may slide to
            // another tile still beside the player, but the step that would carry it OUT of
            // contact finds the flared feet in the way. This is the plate's whole identity now
            // (it no longer wins on raw DEF) -- it answers kiting archers, dashers, a wounded
            // runner, Kohga's rehide and the Witch-King's meat-shield flee. The depth-9 boss and
            // the multi-cell bloons are exempt: neither is a thing one man plants his feet
            // against, and a bloon's footprint moves by its own re-lay rules.
            if (playerBastionLine(d) && mon->aware && !mon->friendly && !mon->isBoss
                && !monsterIsBloon(*mon))
            {
                bool wasClose = max(abs(mon->row - d.player->row), abs(mon->col - d.player->col)) == 1;
                bool staysClose = max(abs(toDo.nextLoc.row - d.player->row),
                                      abs(toDo.nextLoc.col - d.player->col)) <= 1;
                if (wasClose && !staysClose)
                {
                    toDo.nextLoc = d.map[mon->row][mon->col]; // held at the line
                    if (d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                        setMessagePassive("%s can't break away from your planted guard!",
                                          cleanName(mon->name).c_str());
                    debugLogEvent("BASTION line held %s at (%d,%d)", cleanName(mon->name).c_str(),
                                  mon->row, mon->col);
                }
            }
            // Pack wariness: a pack monster won't take the step that puts it ALONE in melee
            // with a doorway camper -- it circles at range until the player comes out where
            // the pack can flank (or until first blood sends the whole pack charging).
            if ((mon->traits & PACK) && packHoldsBack(d, mon, toDo.nextLoc.row, toDo.nextLoc.col))
            {
                // Announce the standoff once per pack (bit 2 of the pack's message latch),
                // and only if the player can actually see the circling monster.
                bool packToldWary = false;
                for (int i = 0; i < d.numMons; i++)
                    if (!d.monsters[i].dead && (d.monsters[i].guardState2 & 2)
                        && cleanName(d.monsters[i].name) == cleanName(mon->name))
                        packToldWary = true;
                if (!packToldWary && d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                {
                    mon->guardState2 |= 2;
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "the %ss circle just out of reach -- none will come to you alone.",
                                    cleanName(mon->name).c_str());
                    debugLogEvent("PACK %s holds back (player position is a camp)",
                                  cleanName(mon->name).c_str());
                }
                toDo.nextLoc = d.map[mon->row][mon->col]; // it holds its distance this action
            }
            // First blood on a packmate ends any standoff: announce the charge once per pack.
            else if ((mon->traits & PACK) && mon->aware && packmateDown(d, mon)
                     && packHasLivingMate(d, mon))
            {
                bool packToldCharge = false;
                for (int i = 0; i < d.numMons; i++)
                    if (!d.monsters[i].dead && (d.monsters[i].guardState2 & 4)
                        && cleanName(d.monsters[i].name) == cleanName(mon->name))
                        packToldCharge = true;
                if (!packToldCharge && d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                {
                    mon->guardState2 |= 4;
                    sameTurnGate();
                    setMessageColor(COLOR_RED, "a %s shrieks over its fallen kin -- the pack charges as one!",
                                    cleanName(mon->name).c_str());
                    debugLogEvent("PACK %s blood-scent charge", cleanName(mon->name).c_str());
                }
            }
            // Batch 238 (owner): the elven deadeye's RETREATING SHOT -- a back-step no longer
            // silences the bow. If this action's chosen step gives ground, he looses
            // mid-stride at half power (archerTryShoot's one-shot-per-player-turn gate and
            // lane rules still apply, and the min-range is waived since his own step is
            // opening it). The step itself still resolves below as ordinary movement.
            // b757: THE PRE-AIM. Each action it has the player in sight it RANGES the tile they are
            // standing on -- marked, drawn, and remembered. A shot the player takes from a ranged
            // tile is answered instantly and at GUARD_INFINITY_ANSWER_PCT power (see the ranged
            // resolution in PlayerInput); a shot from anywhere else lands normally. It replaces a
            // flat 60% arrow-read that hard-countered the whole ranged loadout on the guardian of a
            // bow -- the counter now is to MOVE between shots, which is a skill.
            if (mon->artifactKind == AK_INFINITY && mon->dazzled == 0 && mon->aware
                && monsterSeesPlayer(*mon, d))
            {
                if (mon->guardAimR != d.player->row || mon->guardAimC != d.player->col)
                {
                    bool firstMark = mon->guardAimR < 0;
                    mon->guardAimR = d.player->row;
                    mon->guardAimC = d.player->col;
                    if (firstMark && d.player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_YELLOW, "the deadeye's bow tracks the ground you stand on -- it has RANGED that tile.");
                    }
                    debugLogEvent("GUARD deadeye ranged (%d,%d)", mon->guardAimR, mon->guardAimC);
                }
            }
            if (mon->artifactKind == AK_INFINITY && mon->dazzled == 0 && !justSpotted
                && !(toDo.nextLoc.row == mon->row && toDo.nextLoc.col == mon->col))
            {
                int curD = max(abs(mon->row - d.player->row), abs(mon->col - d.player->col));
                int nxtD = max(abs(toDo.nextLoc.row - d.player->row),
                               abs(toDo.nextLoc.col - d.player->col));
                if (nxtD > curD && archerTryShoot(&d, mon, playerTurn, INFINITY_RETREAT_SHOT_PCT))
                {
                    debugLogEvent("GUARD deadeye fired while retreating (%d%% power)",
                                  INFINITY_RETREAT_SHOT_PCT);
                }
            }
            if (mon->dazzled > 0)
                mon->dazzled--; // the blind stumble this action consumed the dazzle
            // (b382: the crossbow nail's pinActions/pinImmune tick lived here, b207-b377 --
            // retired with the OVERWATCH rework.)
            if (mon->fearTurns > 0)
                mon->fearTurns--; // the warhorn's rout: this action's flee step consumed one
            if (mon->glowTurns > 0)
                mon->glowTurns--; // the algae splash (batch 55) dims one notch per action
        }
        if (toDo.entity == d.player)
        {
            msgCoalesceEnd(); // b203: the monster phase's box shows now, one keypress total
            // The Pixilated Crossbow's runes wake the FIRST time it is in hand (b209, owner):
            // one hook here covers every acquisition path (pickup, swap, expunge-grab).
            if (d.player->tableState == 0)
            {
                bool havePixi = cleanName(d.player->equipment[RANGED_SLOT].name) == "Pixilated Crossbow";
                for (int pi = 0; pi < d.player->itemCt && !havePixi; pi++)
                {
                    if (cleanName(d.player->inventory[pi].name) == "Pixilated Crossbow")
                    {
                        havePixi = true;
                    }
                }
                if (havePixi)
                {
                    d.player->tableState = 1;
                    pixiPlaceTable(&d); // b213 (owner): the table rises in THIS floor's
                                        // arrival room -- the layer the crossbow was found on
                    sameTurnGate();
                    setMessageColor(COLOR_BLUE,
                        "There are strange runes carved on it - you rub your fingers over them and they glow, and you hear a sound like pages rustling far away. Better go investigate.");
                    debugLogEvent("PIXI runes woke -- table stands at d%d (%d,%d)",
                                  d.player->tableDepth, d.player->tableRow, d.player->tableCol);
                }
            }
            d.player->bladeGuard[0] = d.player->bladeGuard[1] = NULL; // daisho guards last one round
            // (batch 72, Plan A: the shield stance no longer lapses here -- it PERSISTS.
            // What lowers it: 's' again, a ranged shot, an off-hand swap, or a step while
            // holding a planted all-around shield -- see the post-action check at re-enqueue.)
            g_daishoPlan.active = false; // an unconsumed exchange plan never outlives its turn
            // (Batch 199: the REFLEX ambush window no longer closes here -- it is spent by
            // the ambusher's own opener blow in the attack path below, so the parry keeps
            // the catalog's unconditional promise even when queue interleaving hands the
            // player an incidental action between the dash and the stab.)
            // Refresh any periodically-invisible boss for this turn before drawing/acting.
            for (int bi = 0; bi < d.numMons; bi++)
            {
                Monster &bm = d.monsters[bi];
                if (!(bm.isBoss && !bm.dead && (bm.bossProps & BOSS_INVIS)))
                    continue;
                bool wantInvis = (playerTurn % BOSS_INVIS_PERIOD) < BOSS_INVIS_ON;
                // Rising edge of the invisibility window: VANISH FIRST, then make the erratic
                // dash unseen. (It used to dash visibly, hop by hop, before phasing out -- the
                // player just watched where it went, defeating the whole trick.)
                if (wantInvis && !bm.invisible)
                {
                    // Only announce the vanish if the boss was in the player's sight to begin
                    // with -- being told an unseen thing disappeared is information the player
                    // shouldn't have (and reads as a bug).
                    bool wasSeen = d.player->visible[bm.row][bm.col].hardness == LIT_HARDNESS;
                    bm.invisible = true;
                    drawDungeon(d, 1); // erase its glyph before it darts away
                    bossInvisErraticDash(d, bm);
                    if (wasSeen)
                        setMessageColor(COLOR_CYAN, "The %s melts into the shadows... it vanished!",
                                        cleanName(bm.name).c_str());
                }
                bm.invisible = wantInvis;
            }
            drawDungeon(d, 1);
            // b433 (owner round-33): boots of the unmoved -- the wearer is not staggered off
            // their feet. Stun (the boss's rattling blow, the shield bubble's burst) finds no
            // purchase, the same promise as their knockback immunity; they keep their turn.
            // (The kangaroo's stun/daze is already prevented upstream by the knockback refusal.)
            if (d.player->stunned > 0 && playerHasEquipped(*d.player, "Boots of the unmoved"))
            {
                d.player->stunned = 0;
                setMessageColor(COLOR_CYAN, "the unmoved boots hold you steady -- nothing takes your footing!");
                debugLogEvent("UNMOVED shrugged off a stun");
            }
            if (d.player->stunned > 0)
            {
                // BOSS_STUN: the boss's blow rattled the player -- skip this action.
                d.player->stunned--;
                playSound(SFX_HURT);
                setMessageColor(COLOR_RED, "You are stunned and lose your turn!");
                messageWaitMore();
                toDo.nextLoc = init_cell(d.player->row, d.player->col, '@', 0, d.player); // forced wait in place
            }
            else if (d.player->chugging > 0)
            {
                // Chug Jug channel: each turn auto-advances a stage (no player input). The text
                // escalates and each gulp waits on a keypress before the turn resolves; the final
                // stage applies the jug's overheal + permanent stat boost, consumes it, and shows
                // the completion line. (An interrupting hit zeroes chugging in the monster-attack handler.)
                if (d.player->chugging == CHUG_JUG_TURNS - 1)
                {
                    setMessageColor(COLOR_GREEN, "CHUG! GHUG!");
                    playSound(SFX_POTION); // b779: every gulp of the channel is a drink
                    messageWaitMore(); // key confirmation between gulps
                }
                else
                { // final gulp: resolve the effect now. b351 (owner): a SHARED jug is a
                  // two-gulp drink -- its final shout counts two, not the full three (the
                  // escalation is one CHUG per turn of the channel).
                    bool sharedChug = d.player->chugShared;
                    setMessageColor(COLOR_GREEN, sharedChug ? "CHUG! CHUG!!!!!" : "CHUG! CHUG! CHUG!!!!!");
                    playSound(SFX_POTION); // b779: the final gulp too (the OVERHEAL that follows is the jug's, not a meal's)
                    messageWaitMore(); // key confirmation before the jug is drained
                    // b351: the jug may ride in the pack OR under the tablecloth -- drain
                    // it from wherever it sits.
                    int ci = -1;
                    bool fromCloth = false;
                    for (int q = 0; q < d.player->itemCt; q++)
                        if (cleanName(d.player->inventory[q].name) == "Chug Jug") { ci = q; break; }
                    if (ci < 0)
                        for (int q = 0; q < d.player->clothFoodCt; q++)
                            if (cleanName(d.player->clothFood[q].name) == "Chug Jug") { ci = q; fromCloth = true; break; }
                    if (ci >= 0)
                    {
                        Item &cj = fromCloth ? d.player->clothFood[ci] : d.player->inventory[ci];
                        // b327 (owner): a jug shared with the tablecloth (chugShared, set at
                        // the pour) gives HALF of everything -- the cloth drank the rest.
                        int keepPct = d.player->chugShared ? 50 : 100;
                        d.player->permaDamage += cj.damage.get_base() * keepPct / 100;
                        d.player->permaDefense += cj.defense.get_base() * keepPct / 100;
                        // b362 (owner): each jug is a permanent +2 to ALL THREE speeds (its
                        // SPEED die; +1 when the cloth drank half). Applied via permaSpeed in
                        // recomputePlayerSpeed, so it survives every re-derive.
                        d.player->permaSpeed += cj.speed.get_base() * keepPct / 100;
                        // b751 (owner round-65): "make it also increase the player's max health by
                        // 100". Everything else the jug gave the DRINKER was either a loan (the
                        // overheal burns back to maxHP by b47) or a small stat bump; this is the
                        // part that lasts, and it is exactly the ceiling b744 granted the partner.
                        // Raised BEFORE the gulp below, so the drink fills the new ceiling rather
                        // than counting as overheal against the old one.
                        int maxGain = CHUG_PLAYER_MAXHP * keepPct / 100;
                        d.player->maxHP += maxGain;
                        recomputePlayerSpeed(d.player);
                        int gulp = cj.special.roll() * keepPct / 100;
                        if (gulp < 0)
                            gulp = 0;
                        d.player->HP += gulp; // deliberately UNcapped -- the one source of overheal
                        d.player->burstingChugJug = d.player->HP > d.player->maxHP;
                        sameTurnGate();
                        setMessageColor(COLOR_GREEN, "something in the blue stuff STAYS with you -- you can feel there is more of you to hurt.");
                        debugLogEvent("USE Chug Jug: +%d permaDmg +%d permaDef +%d permaSpd +%d maxHP, +%d HP -> %d/%d%s%s",
                                      cj.damage.get_base() * keepPct / 100, cj.defense.get_base() * keepPct / 100,
                                      cj.speed.get_base() * keepPct / 100, maxGain,
                                      gulp, d.player->HP, d.player->maxHP,
                                      d.player->chugShared ? " (half -- shared)" : "",
                                      fromCloth ? " (from the cloth)" : "");
                        d.player->chugShared = false;
                        if (fromCloth)
                        {
                            for (int q = ci; q < d.player->clothFoodCt - 1; q++)
                                d.player->clothFood[q] = d.player->clothFood[q + 1];
                            d.player->clothFoodCt--;
                        }
                        else
                        {
                            removeInventoryItem(d.player, ci);
                        }
                        // b329: the dungeon's appetites network -- with the XXL bowl along,
                        // the drained jug's last blue swirl tips into the broth (one bonus
                        // serving at CHUG_DREGS_VALUE) instead of shaking out on the floor.
                        if (playerCarriesBowl(d.player) // b751: the brim counts BOTH layers of the pot
                            && d.player->potServings + d.player->potEvilServings + 2 <= POT_SERVINGS_CAP)
                        {
                            d.player->potServingVal[0] += CHUG_DREGS_VALUE;
                            d.player->potServings++;
                            recomputePlayerSpeed(d.player); // b500: the extra serving adds pot weight
                            sameTurnGate();
                            setMessageColor(COLOR_CYAN, "the last blue swirl goes into the pot -- the broth GLOWS faintly.");
                            debugLogEvent("CHUG dregs -> pot (+1 serving worth %d)", CHUG_DREGS_VALUE);
                        }
                    }
                    if (sharedChug)
                    { // b351 (owner): the shared drink's landing reads a little different
                        setMessageColor(COLOR_GREEN, "You stagger and drop the lighter jug - half went to the tablecloth, but you still feel like you're bursting with energy (and a little drunk)");
                    }
                    else
                    {
                        setMessageColor(COLOR_GREEN, "You stagger and drop the jug - you feel as though you are bursting with energy (and a little drunk)");
                    }
                }
                d.player->chugging--;
                toDo.nextLoc = init_cell(d.player->row, d.player->col, '@', 0, d.player); // drink in place
            }
            else
            {
                // b399 (owner): the player has control this action -- the boss's stunlock is
                // broken, so clear the chain and let the next boss stun land afresh.
                d.player->bossStunChain = 0;
                // b424 (owner: "fearsome monster text doesn't always display"): sight-check
                // BEFORE the player acts -- a guardian that walked into view during the
                // monster phase banners now, not one action late (or never, if it ducks
                // back into the dark before the postlude scan looks).
                announceGuardianSightings(d);
                leoThresholdWarn(d); // b451: the "no backing down" warning at Leo's arena edge
                toDo.nextLoc = takePlayerInput(d.player, &d, events);
            }
        }

        int nextHard = toDo.nextLoc.hardness;
        if (nextHard != 0)
        {
            mapDug = true; // a dig lowered/cleared rock -> the distance maps are now stale
            if (nextHard <= DIG_RATE)
            {
                d.map[toDo.nextLoc.row][toDo.nextLoc.col].hardness = 0;
                d.map[toDo.nextLoc.row][toDo.nextLoc.col].type = '#';
                // A tunneler breaking THROUGH close by is audible (batch 71, owner spec):
                // the crack-and-crumble carries whether or not the player can see it --
                // that's the point. Only the break-through sounds; the gnawing before it
                // stays silent, so the cue means "the wall just gave".
                // b783 (owner round-75): the ZOMG's bulk carries TWICE as far as any other
                // tunneler, and the first break the player hears from it on a floor gets its
                // own red line -- the sound alone doesn't say "that is a zeppelin".
                bool digIsZomg = toDo.entity != d.player
                                 && ((Monster *) toDo.entity)->artifactKind == AK_ZOMG;
                if (toDo.entity != d.player
                    && max(abs(toDo.nextLoc.row - d.player->row),
                           abs(toDo.nextLoc.col - d.player->col))
                           <= (digIsZomg ? 2 * DIG_SFX_RADIUS : DIG_SFX_RADIUS))
                {
                    playSound(SFX_DIG);
                    if (digIsZomg && !g_zomgDigHeard)
                    {
                        g_zomgDigHeard = true;
                        setMessageDramatic(COLOR_RED,
                            "It sounds as if a massive creature is bashing through the"
                            " walls to get to you...");
                    }
                    debugLogEvent("DIG %s broke through at (%d,%d), %d tiles from the player",
                                  cleanName(((Monster *)toDo.entity)->name).c_str(),
                                  toDo.nextLoc.row, toDo.nextLoc.col,
                                  max(abs(toDo.nextLoc.row - d.player->row),
                                      abs(toDo.nextLoc.col - d.player->col)));
                }
                // Batch 75 (owner spec): a wall breaking open on the player's sightline changes
                // what they can see THIS instant -- recompute vision and repaint so a tunneler's
                // fresh hole (and whatever now shows through it) doesn't pop into view only on
                // the player's next step. Gated to the player's own vision radius so a far-off
                // dig doesn't drive a needless full raycast; updateVisible's rays sort out
                // whether the newly-cleared cell is actually on an open line.
                if (toDo.entity != d.player
                    && max(abs(toDo.nextLoc.row - d.player->row),
                           abs(toDo.nextLoc.col - d.player->col)) <= d.player->visionDist)
                {
                    updateVisible(&d);
                    drawDungeon(d, 1);
                }
            }
            else
            {
                d.map[toDo.nextLoc.row][toDo.nextLoc.col].hardness = nextHard - DIG_RATE;
            }
            nextHard = d.map[toDo.nextLoc.row][toDo.nextLoc.col].hardness;
        }
        // Two-type speed: was this monster action a FIGHT action (a blow at the player)?
        // Fight actions are priced at FIGHT_TIME_PCT of a step in the re-enqueue below.
        bool monFightAction = false;
        if (nextHard == 0)
        {
            Entity *ent = EntityHere(d, toDo.nextLoc.row, toDo.nextLoc.col);
            // Batch 126 (owner): the player never ATTACKS his partner. Walking into Pikachu
            // SWAPS their places instead -- this flag routes that step past the attack
            // dispatch to the ordinary move-commit, where the ally is relocated into the
            // player's vacated tile.
            bool playerSwapAlly = toDo.entity == d.player && ent && ent != (Entity *)d.player
                                  && !((Monster *)ent)->dead && ((Monster *)ent)->friendly;
            // An AIRBORNE player's action (liftoff / drift / hover / strike below) was fully
            // resolved inside takePlayerInput while they were OFF the entity grid: running the
            // grid attack/move resolution here would clobber whatever stands beneath them.
            // Skip straight to the post-action bookkeeping below.
            bool airborneSelf = toDo.entity == d.player && d.player->flying > 0;
            if (airborneSelf)
            {
            }
            else if (ent && !playerSwapAlly && (toDo.entity->row != toDo.nextLoc.row || toDo.entity->col != toDo.nextLoc.col))
            {
                int damage;
                move(MESSAGE_ROW, 0);
                clrtobot();
                // (flying == 0 check: a monster stepping onto the airborne player's coordinates
                // is walking under them, not attacking -- the flier is out of reach. b323
                // (owner): the BLOONS are the exception -- a zeppelin's bulk fills the air
                // the player hangs in, so its shove lands on a flier too.)
                if (toDo.nextLoc.row == d.player->row && toDo.nextLoc.col == d.player->col
                    && (d.player->flying == 0 || monsterIsBloon(*(Monster *)toDo.entity))
                    // b324: the One Ring's veil -- a monster that hasn't PINNED the veiled
                    // player (knowsVeiled) can't swing at what it cannot place; bumping the
                    // occupied cell is just brushing past a cold patch of air.
                    // b838: Mewtwo places the veiled player as surely as a pin does.
                    && (d.player->ringVeil == 0 || monsterPlacesVeiled(*(Monster *)toDo.entity)))
                { // monster attacking player
                    Monster *attacker = (Monster *)toDo.entity;
                    monFightAction = true; // swinging at the player prices as a fight action
                    // The quicksilver wraith moves between heartbeats: it alone may land TWO
                    // blows in one player turn (everything else is capped at one). guardState
                    // counts ITS strikes this player turn (reset when a fresh turn starts).
                    // b756: the quicksilver wraith no longer strikes twice per turn. Its old
                    // "2x THE PLAYER'S SPEED, strikes twice" was stat inflation scaled off the
                    // player's OWN speed, so building speed made the fight strictly worse -- an
                    // anti-loadout. Its threat is GEOMETRY now (the committed lane below).
                    bool wraithExtra = false;
                    // Batch 315 (owner: "when charging your hit always strikes first if your
                    // opponent approaches from the charge direction, cancels their attack,
                    // and staggers"): the coconut-halves JOUST. A foe whose blow comes from
                    // dead ahead on the bearing of a full gallop meets the lowered shoulder
                    // FIRST -- and you don't slip what you are running into, so no dodge
                    // roll. The counter is the player's normal charged blow: attack-mods
                    // spends the charge (the attacker stands on the bearing by this very
                    // test), so the joust can't repeat without three fresh strides. The
                    // boss and the bloons are mass, not technique -- they ride through.
                    bool joust = d.player->chargeSteps >= CHARGE_MIN_STEPS
                                 && !attacker->isBoss
                                 && attacker->artifactKind != AK_ZOMG
                                 && attacker->artifactKind != AK_BFB
                                 && attacker->artifactKind != AK_MOAB
                                 && playerHasEquipped(*d.player, "Coconut halves");
                    if (joust)
                    {
                        int jdr = (attacker->row > d.player->row) - (attacker->row < d.player->row);
                        int jdc = (attacker->col > d.player->col) - (attacker->col < d.player->col);
                        joust = jdr == d.player->chargeDr && jdc == d.player->chargeDc;
                    }
                    if (joust)
                    {
                        attacker->lastAttackTurn = playerTurn; // its strike this turn is spent
                        int savedKind = g_playerActionKind;
                        g_playerActionKind = ACT_MELEE; // the charge spend gates on arm-work
                        g_maskSneakHit = false;
                        int jdmg = applyPlayerAttackMods(&d, attacker,
                                                         calculateDamageToMonster(*d.player, false));
                        g_playerActionKind = savedKind;
                        // b414: the charge spend inside that call marks the foe reeling, but
                        // the joust ALREADY ate this blow -- don't bank a second free one.
                        attacker->chargeStunned = false;
                        attacker->HP -= jdmg;
                        flagDamageFlash(attacker);
                        if (attacker->HP <= 0)
                        {
                            playSound(SFX_KILL);
                            int jBounty = killEntity(attacker, &d);
                            d.map[attacker->row][attacker->col].entity = NULL;
                            sameTurnGate();
                            setMessageColor(COLOR_YELLOW,
                                            "%s runs onto your charge -- struck down mid-swing for %d! (+%d gold)",
                                            cleanName(attacker->name).c_str(), jdmg, jBounty);
                        }
                        else
                        {
                            staggerMonster(attacker, CHARGE_JOUST_STAGGER, "joust"); // reeling: half pace
                            playSound(SFX_HIT);
                            sameTurnGate();
                            setMessageColor(COLOR_YELLOW,
                                            "%s runs onto your charge -- your blow lands first and its own dies mid-swing! %d damage, it has %s health",
                                            cleanName(attacker->name).c_str(), jdmg,
                                            monsterHpStr(d, attacker).c_str());
                        }
                        debugLogEvent("CHARGE joust vs %s: %d dmg%s",
                                      cleanName(attacker->name).c_str(), jdmg,
                                      attacker->dead ? " (slain)" : "");
                    }
                    // b414 (owner: "the charge hit costs the player nothing"): a foe the
                    // gallop just crashed into is still REELING -- this answer dies
                    // unstruck. One blow only; the flag burns here whichever path follows.
                    else if (attacker->chargeStunned)
                    {
                        attacker->chargeStunned = false;
                        attacker->lastAttackTurn = playerTurn; // its blow died with the stun
                        sameTurnGate();
                        setMessageColor(COLOR_YELLOW,
                                        "%s is still reeling from your charge -- its blow dies unstruck!",
                                        cleanName(attacker->name).c_str());
                        debugLogEvent("CHARGE stun eats %s's blow",
                                      cleanName(attacker->name).c_str());
                    }
                    // Gutsu (batch 113): he doesn't swing once at anything -- his bump is a
                    // 2-4 hit BURST, resolved whole in gutsuBurst. One burst per player
                    // turn, the same budget as any other monster's single blow.
                    else if (attacker->artifactKind == AK_GUTSU)
                    {
                        if (attacker->lastAttackTurn != playerTurn)
                        {
                            attacker->lastAttackTurn = playerTurn;
                            // b758 (owner round-65: "implement this"): THE BURST IS INTERRUPTIBLE,
                            // and it WINDS UP first. His artifact IS a combo meter, so his fight has
                            // to teach protect-the-chain / break-the-chain -- and an uninterruptible
                            // flurry with no tell taught neither. The beat before a burst says so
                            // (guardState2 = the wind-up); a STAGGER landed during that beat ends
                            // the flurry before it starts and dumps the whole accumulated combo.
                            // In a turn-based fight that IS the interruption: the tell buys the
                            // player the beat in which to land it.
                            if (attacker->guardState2 != GUTSU_WINDUP_TELL)
                            {
                                attacker->guardState2 = GUTSU_WINDUP_TELL;
                                sameTurnGate();
                                setMessageColor(ORANGE_PAIR, "Gutsu sets his feet and draws the blade back -- the flurry is coming.");
                                debugLogEvent("GUARD Gutsu wound up (combo +%d)", attacker->guardState);
                                toDo.turn += (TURN_BASE / attacker->speed);
                                toDo.nextLoc = d.map[attacker->row][attacker->col];
                                enqueue(events, toDo);
                                continue; // the wind-up IS the action -- one beat to answer it
                            }
                            attacker->guardState2 = 0;
                            if (attacker->slowTurns > 0)
                            { // staggered during the wind-up: the chain breaks, all of it
                                int lost = attacker->guardState;
                                attacker->guardState = 0;
                                playSound(SFX_TRIP);
                                sameTurnGate();
                                setMessageColor(COLOR_GREEN, "you catch Gutsu mid-set -- the flurry comes apart and everything he had built goes with it!");
                                debugLogEvent("GUARD Gutsu's burst INTERRUPTED (combo %d -> 0)", lost);
                                toDo.turn += (TURN_BASE / attacker->speed);
                                toDo.nextLoc = d.map[attacker->row][attacker->col];
                                enqueue(events, toDo);
                                continue;
                            }
                            gutsuBurst(&d, attacker);
                            if (d.player->HP <= 0)
                            {
                                playSound(SFX_DEATH);
                                char endMsg[128];
                                snprintf(endMsg, sizeof(endMsg), "You died to Gutsu's flurry (combo +%d).",
                                         attacker->guardState);
                                debugLogEvent("DEATH player killed by Gutsu at depth %d (kills %d)",
                                              d.player->depth, d.player->kills);
                                playerDeath(d, endMsg);
                                return;
                            }
                        }
                    }
                    else if (attacker->artifactKind == AK_BLASTOISE)
                    { // Blastoise's bump picks one of its four moves (batch 114)
                        if (attacker->lastAttackTurn != playerTurn)
                        {
                            attacker->lastAttackTurn = playerTurn;
                            blastoiseAttack(&d, attacker);
                            if (d.player->HP <= 0)
                            {
                                playSound(SFX_DEATH);
                                debugLogEvent("DEATH player killed by Blastoise at depth %d", d.player->depth);
                                playerDeath(d, "Blastoise's cannons blasted you off your feet, permanently.");
                                return;
                            }
                        }
                    }
                    else if (attacker->artifactKind == AK_LEO)
                    { // MkLeo's bump: poke, or the combo tree (batch 117)
                        if (attacker->lastAttackTurn != playerTurn)
                        {
                            attacker->lastAttackTurn = playerTurn;
                            leoAttack(&d, attacker);
                            if (d.player->HP <= 0)
                            {
                                playSound(SFX_DEATH);
                                debugLogEvent("DEATH player killed by MkLeo at depth %d", d.player->depth);
                                // b240 (owner): the cape taunt only lands on an actual cape-wearer
                                playerDeath(d, playerHasEquipped(*d.player, "The Cloak of Levitation")
                                                   ? "Your cape can't save you from a true combo."
                                                   : "There is no escaping a true combo.");
                                return;
                            }
                        }
                    }
                    else if (attacker->artifactKind == AK_ZOMG || attacker->artifactKind == AK_BFB)
                    { // Batch 115: a bloon's touch is mass, not technique -- no roll to
                      // dodge, nothing to block. It SHOVES the player straight back (b231:
                      // the ZOMG throws TWO tiles, a BFB one) and bruises; shoved with a
                      // wall DIRECTLY at your back, the ZOMG simply ends the run and a BFB
                      // crushes for BFB_PIN_DMG. A body behind you blocks the shove (walls
                      // only pin) -- but b276 (owner): a BFB uses that body as an anvil and
                      // SLAMS you into it for half again the bump (MOABs mirror this in the
                      // generic path). The ZOMG's body-blocked bump stays plain.
                        if (attacker->lastAttackTurn != playerTurn)
                        {
                            attacker->lastAttackTurn = playerTurn;
                            bool zomg = attacker->artifactKind == AK_ZOMG;
                            // b506 (owner round-39): shove AWAY from the nearest part of the blimp's
                            // bulk, not just its far anchor. A wide body pressing the player against a
                            // wall from an offset anchor used to skew the throw sideways -- so a player
                            // who SHOULD have been crushed slid free. Push straight off the closest cell.
                            int br = attacker->row, bc = attacker->col;
                            int bestD = max(abs(d.player->row - br), abs(d.player->col - bc));
                            for (int bi = 0; bi < attacker->bodyCt; bi++)
                            {
                                int dd = max(abs(d.player->row - attacker->bodyR[bi]),
                                             abs(d.player->col - attacker->bodyC[bi]));
                                if (dd < bestD) { bestD = dd; br = attacker->bodyR[bi]; bc = attacker->bodyC[bi]; }
                            }
                            int pdr = (d.player->row > br) - (d.player->row < br);
                            int pdc = (d.player->col > bc) - (d.player->col < bc);
                            if (pdr == 0 && pdc == 0)
                            { // degenerate (a cell right on the player): fall back to the anchor bearing
                                pdr = (d.player->row > attacker->row) - (d.player->row < attacker->row);
                                pdc = (d.player->col > attacker->col) - (d.player->col < attacker->col);
                            }
                            int nr = d.player->row + pdr, nc = d.player->col + pdc;
                            bool wallPinned = nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL
                                              || d.map[nr][nc].hardness != 0;
                            bool bodyBlocked = !wallPinned && d.map[nr][nc].entity != NULL;
                            std::string slamName = bodyBlocked
                                ? cleanName(((Monster *)d.map[nr][nc].entity)->name) : std::string();
                            if (wallPinned && zomg)
                            {
                                playSound(SFX_DEATH);
                                debugLogEvent("DEATH ZOMG wall-pin at depth %d", d.player->depth);
                                // b240 (owner): the cape taunt only lands on an actual cape-wearer
                                playerDeath(d, playerHasEquipped(*d.player, "The Cloak of Levitation")
                                                   ? "Your cape can't save you from leaking 4,000 bloons."
                                                   : "You were ground flat by 4,000 bloons.");
                                return;
                            }
                            int bump = wallPinned ? BFB_PIN_DMG
                                                  : (zomg ? ZOMG_SHOVE_DMG : BFB_SHOVE_DMG);
                            if (bodyBlocked && !zomg)
                                bump += bump / 2; // b276: the body-anvil slam
                            bump = bubbleAbsorb(&d, bump, attacker); // b752: parry-able
                            if (bump >= d.player->HP && d.player->HP > 1
                                && !d.player->cloakDeathSaveUsed
                                && playerHasEquipped(*d.player, "The Cloak of Levitation"))
                            {
                                bump = d.player->HP - 1;
                                d.player->cloakDeathSaveUsed = true;
                                sameTurnGate();
                                setMessageColor(COLOR_GREEN, "The Cloak of Levitation snatches you from death -- 1 HP! (it can do this but once)");
                            }
                            if (bump > 0)
                            {
                                d.player->HP -= bump;
                                flagDamageFlash(d.player);
                                coTrackDamage(&d, bump);
                            }
                            int thrownTiles = 0;
                            // b553 (owner round-44): the bash hurls the player up to ZOMG_SHOVE_TILES
                            // (3) tiles back; a wall or a body that stops the throw short leaves them
                            // STAGGERED (half pace next turn). A body directly behind (bodyBlocked)
                            // stopped it dead, so that staggers too.
                            bool staggered = bodyBlocked && zomg;
                            if (!wallPinned && !bodyBlocked)
                            { // the shove itself -- walk it back tile by tile, stopping at any obstacle
                                int oldR = d.player->row, oldC = d.player->col;
                                int cr = oldR, cc = oldC;
                                int tiles = zomg ? ZOMG_SHOVE_TILES : 1;
                                for (int step = 0; step < tiles; step++)
                                {
                                    int tr = cr + pdr, tc = cc + pdc;
                                    bool blocked = tr < 1 || tr > MAX_USE_ROW || tc < 1 || tc > MAX_USE_COL
                                                   || d.map[tr][tc].hardness != 0 || d.map[tr][tc].entity != NULL;
                                    if (blocked) { staggered = zomg; break; } // an object cut the throw short
                                    cr = tr; cc = tc; thrownTiles++;
                                }
                                d.map[oldR][oldC].entity = NULL;
                                d.player->row = cr;
                                d.player->col = cc;
                                d.map[cr][cc].entity = d.player;
                                spikePlayerMoved(&d, oldR, oldC); // the trail plants under a shove too
                                // The blimp ROLLS forward into the cell the player just vacated
                                // (batch 120, owner), only if the anchor was adjacent to it (b506: a
                                // wide body from an offset anchor must not teleport in and desync).
                                if (max(abs(attacker->row - oldR), abs(attacker->col - oldC)) <= 1)
                                {
                                    d.map[attacker->row][attacker->col].entity = NULL;
                                    attacker->row = oldR;
                                    attacker->col = oldC;
                                    d.map[oldR][oldC].entity = attacker;
                                }
                                updateVisible(&d);
                            }
                            if (staggered)
                            { // reeling from the impact -- half pace on the next action (b553)
                                d.player->slowedTurns = ZOMG_STAGGER_TURNS;
                                recomputePlayerSpeed(d.player);
                            }
                            // b491 (owner round-37): the blimp's anchor just rolled forward -- re-lay
                            // its footprint around the new position BEFORE the draw, or it flashes as a
                            // single 'Z'/'F' through the shove's keypress gate.
                            if (!attacker->dead)
                                bloonStampActive(&d, attacker, NULL, NULL);
                            drawDungeon(d, 1);
                            playSound(SFX_HURT);
                            sameTurnGate();
                            std::string shName; // b553: the shield the ZOMG bashes aside, if any
                            if (zomg && itemBlocks(d.player->equipment[OFFHAND_SLOT]))
                                shName = cleanName(d.player->equipment[OFFHAND_SLOT].name);
                            int hpNow = d.player->HP > 0 ? d.player->HP : 0;
                            if (wallPinned)
                                setMessageColor(COLOR_RED, "Bloons leaked: 1 BFB  (it grinds you into the wall for %d! %d/%d HP)",
                                                bump, hpNow, d.player->maxHP);
                            else if (bodyBlocked && !zomg) // b276: the slam gets its own line
                                setMessageColor(COLOR_RED, "the BFB slams you into %s for %d damage! (%d/%d HP)",
                                                slamName.c_str(), bump, hpNow, d.player->maxHP);
                            else if (zomg && !bodyBlocked && !shName.empty()) // b553: the bash laughs off your shield
                                setMessageColor(COLOR_RED, "The ZOMG seems to laugh at your puny %s, bashing it aside as it sends you careening across the dungeon floor!%s (-%d, %d/%d HP)",
                                                shName.c_str(), staggered ? " You're staggered!" : "", bump, hpNow, d.player->maxHP);
                            else
                                setMessageColor(COLOR_RED, "the %s's bulk shoves you %s!%s (-%d, %d/%d HP)",
                                                zomg ? "ZOMG" : "BFB",
                                                bodyBlocked ? "against something that won't budge"
                                                            : (thrownTiles >= 2 ? "sprawling backward" : "back a tile"),
                                                staggered ? " You're staggered!" : "",
                                                bump, hpNow, d.player->maxHP);
                            debugLogEvent("GUARD %s shove%s for %d -> %d/%d HP",
                                          zomg ? "ZOMG" : "BFB", wallPinned ? " (WALL PIN)" : "",
                                          bump, d.player->HP, d.player->maxHP);
                            if (d.player->HP <= 0)
                            {
                                playSound(SFX_DEATH);
                                debugLogEvent("DEATH player crushed by a %s at depth %d",
                                              zomg ? "ZOMG" : "BFB", d.player->depth);
                                playerDeath(d, "The rubber ground you down to nothing.");
                                return;
                            }
                            if (wallPinned) // a BFB leak: it bursts out of the dungeon and is GONE (b120)
                            {
                                bloonLeaked(&d, attacker);
                                updateVisible(&d);
                                drawDungeon(d, 1);
                            }
                        }
                    }
                    else if (attacker->lastAttackTurn != playerTurn || wraithExtra)
                    { // at most one hit per player-turn (b756: the wraith's second is retired --
                      // guardState is its committed HEADING now, not a strike counter)
                        attacker->lastAttackTurn = playerTurn;
                        // Miyamoto's Daisho vs the ambush (batch 58, owner spec): a REFLEX
                        // assassin that blurred onto the player finds two blades already
                        // waiting -- the dash's opening blow is ALWAYS turned aside, whatever
                        // the numbers say. guardState bit 1 = the opener-owed window (b199);
                        // throwing the opener spends it, parried or not.
                        bool daishoAmbushParry = hasDaisho(d.player) && (attacker->traits & REFLEX)
                            && attacker->artifactKind == AK_NONE && !attacker->isBoss
                            && (attacker->guardState & 2);
                        // b531 (owner round-42): Captain America's Shield answers a dashing
                        // assassin's opener exactly like the Daisho -- the blow lands for ZERO.
                        // If the shield isn't already brandished the dash whips it off the back
                        // (auto-brace) and knocks the dasher back a tile; already braced, it is
                        // simply turned aside. No arc check: the vibranium finds the blur.
                        bool capDashParry = playerHasEquipped(*d.player, "Captain America's Shield")
                            && (attacker->traits & REFLEX) && attacker->artifactKind == AK_NONE
                            && !attacker->isBoss && (attacker->guardState & 2);
                        bool ambushParry = daishoAmbushParry || capDashParry;
                        // b561 (owner round-45): the Gatito blade -- after GATITO_TURNS blows traded with
                        // this foe it reads the NEXT one and turns it COLD (blow negated), then answers
                        // with a perfect, certain crit. Re-arms over the next GATITO_TURNS. (No boss: a
                        // set-piece fight shouldn't be trivialized by a free parry-and-crit loop.)
                        // b594 (owner round-46 #14): this tally runs BEFORE the dodge roll below, so a
                        // blow the player WHIFFS/evades still counts as a trade -- two charge it, the
                        // third is parried (GATITO_TURNS = 2).
                        bool gatitoParry = false;
                        bool gatitoDashRead = false; // b794: which read fired, for the message
                        if (playerHasEquipped(*d.player, "Gatito blade") && !attacker->isBoss)
                        {
                            // b794 (owner round-76): "gatito parry/riposte should activate on
                            // assassin dash (like daisho but plus counterstrike)". The hidden
                            // edge reads a REFLEX dash's owed opener on SIGHT -- same gate as
                            // the Daisho's ambush parry -- and answers with the riposte the
                            // tally parry always carried. The trade tally is untouched: a foe
                            // that walks up honestly still charges it blow by blow.
                            if ((attacker->traits & REFLEX) && attacker->artifactKind == AK_NONE
                                && (attacker->guardState & 2))
                            {
                                gatitoParry = true;
                                gatitoDashRead = true;
                            }
                            else if (attacker->gatitoTurns >= GATITO_TURNS)
                            {
                                gatitoParry = true;
                                attacker->gatitoTurns = 0;
                            }
                            else
                            {
                                attacker->gatitoTurns++;
                            }
                        }
                        bool blowNegated = ambushParry || gatitoParry;
                        bool reflexOpener = false; // b287: the owed dash opener lands lighter
                        if ((attacker->traits & REFLEX) && attacker->artifactKind == AK_NONE
                            && !attacker->isBoss && (attacker->guardState & 2))
                        {
                            attacker->guardState = (attacker->guardState & ~2) | 1;
                            reflexOpener = true;
                        }
                        if (ambushParry)
                        {
                            drawDungeon(d, 1);
                            playSound(SFX_PARRY);
                            sameTurnGate();
                            if (daishoAmbushParry)
                            {
                                setMessageColor(COLOR_CYAN,
                                    "your arms move as if commanded by the two blades to thin air - where you meet your foe's attack.");
                                debugLogEvent("DAISHO auto-parried %s's ambush opener",
                                              cleanName(attacker->name).c_str());
                            }
                            else // capDashParry
                            {
                                bool wasBraced = d.player->blocking != 0;
                                if (!wasBraced)
                                {
                                    // Whip the shield off the back into a fresh brace, facing
                                    // the dasher (mirrors the 's' brace state, no action cost).
                                    d.player->blocking = 1;
                                    d.player->guardWeakened = 0;
                                    d.player->meteorBrace = 0;
                                    d.player->blockDirR = (attacker->row > d.player->row) - (attacker->row < d.player->row);
                                    d.player->blockDirC = (attacker->col > d.player->col) - (attacker->col < d.player->col);
                                    recomputePlayerSpeed(d.player);
                                    setMessageColor(COLOR_CYAN,
                                        "Your shield vibrates a little on your back, sharpening your senses -- you whip the shield off your back just as %s's blow crashes into you, knocking it back!",
                                        cleanName(attacker->name).c_str());
                                    // Knock the dasher back one tile, straight away from you.
                                    int kr = attacker->row + ((attacker->row > d.player->row) - (attacker->row < d.player->row));
                                    int kc = attacker->col + ((attacker->col > d.player->col) - (attacker->col < d.player->col));
                                    if (kr >= 1 && kr <= MAX_USE_ROW && kc >= 1 && kc <= MAX_USE_COL
                                        && d.map[kr][kc].hardness == 0 && !d.map[kr][kc].entity)
                                    {
                                        d.map[attacker->row][attacker->col].entity = NULL;
                                        attacker->row = kr; attacker->col = kc;
                                        d.map[kr][kc].entity = attacker;
                                        spikeMonsterEntered(&d, attacker); // b792: every knockback bills the ground
                                    }
                                    drawDungeon(d, 1);
                                }
                                else
                                {
                                    setMessageColor(COLOR_CYAN,
                                        "%s hurls itself onto your raised shield -- its blow finds only vibranium!",
                                        cleanName(attacker->name).c_str());
                                }
                                debugLogEvent("CAP dash-parried %s's opener (%s)",
                                              cleanName(attacker->name).c_str(),
                                              wasBraced ? "braced" : "auto-brace+knockback");
                            }
                        }
                        if (gatitoParry)
                        {
                            drawDungeon(d, 1);
                            playSound(SFX_PARRY);
                            sameTurnGate();
                            if (gatitoDashRead)
                                setMessageColor(COLOR_CYAN,
                                    "the Gatito blade was waiting for the blur -- %s's dash is turned, and you answer with a perfect strike!",
                                    cleanName(attacker->name).c_str());
                            else
                                setMessageColor(COLOR_CYAN,
                                    "the Gatito blade reads %s cold -- the blow is turned, and you answer with a perfect strike!",
                                    cleanName(attacker->name).c_str());
                            debugLogEvent("GATITO parried %s and riposted%s", cleanName(attacker->name).c_str(),
                                          gatitoDashRead ? " (dash read)" : "");
                            if (!attacker->dead)
                            {
                                int rip = applyPlayerAttackMods(&d, attacker, calculateDamageToMonster(*d.player, false), 100);
                                attacker->HP -= rip;
                                flagDamageFlash(attacker);
                                if (attacker->HP <= 0)
                                {
                                    playSound(SFX_KILL);
                                    int rb = killEntity(attacker, &d);
                                    d.map[attacker->row][attacker->col].entity = NULL;
                                    messageWaitMore();
                                    setMessageColor(COLOR_CYAN, "the Gatito riposte fells %s! (+%d gold)",
                                                    cleanName(attacker->name).c_str(), rb);
                                }
                                else
                                {
                                    playSound(SFX_HIT);
                                    messageWaitMore();
                                    setMessageColor(COLOR_CYAN, "the Gatito riposte crits %s for %d!",
                                                    cleanName(attacker->name).c_str(), rip);
                                }
                            }
                        }
                        // b776: a titan's blow that was turned aside never arrives, so it cannot be
                        // the second beat of the guard-crush -- the bent frame straightens.
                        if (blowNegated)
                        {
                            titanWhiffStraightensGuard(d, attacker, "parried");
                        }
                        // Whether this blow comes at the braced shield's facing (batch 54): gates
                        // the freeze, the mind's-eye dodge bonus, and the block cut below. A blow
                        // from outside the arc simply goes around the shield.
                        bool inArc = attackerInBlockArc(*d.player, attacker->row, attacker->col);
                        // The Keeper of the Archives (batch 113): it has read your guard --
                        // one blow in four simply goes THROUGH the gap in it (every brace
                        // benefit skips: the eye's read, the cut, the jar).
                        // b759 THE FEINT: while the keeper holds that card, a braced shield is not a
                        // wall it slips past by luck (ARCHIVE_SLIP_PCT below) -- it has WRITTEN DOWN
                        // where you hold your guard, so a blow that comes into the arc simply comes
                        // from somewhere else. Lateral, not a negation: your shield still works, it
                        // just is not where the blow is.
                        if (inArc && attacker->artifactKind == AK_ARCHIVES
                            && archivesHolds(*attacker, ARCHIVE_CARD_FEINT))
                        {
                            inArc = false;
                            sameTurnGate();
                            setMessageColor(COLOR_YELLOW, "the Keeper strikes exactly where your guard is not -- it read that off you pages ago.");
                            debugLogEvent("GUARD Archives FEINT: struck off the braced facing");
                        }
                        if (inArc && attacker->artifactKind == AK_ARCHIVES
                            && generateValue(0, 99) < ARCHIVE_SLIP_PCT)
                        {
                            inArc = false;
                            sameTurnGate();
                            setMessageColor(COLOR_YELLOW, "The monster reads your guard and slips past it!");
                            debugLogEvent("GUARD Archives slipped the brace");
                        }
                        // (The Aegis's freeze left the attack roll in batch 105, became
                        // Medusa's b108 on-sight gaze, and retired with her at b364.)
                        // A boss with BOSS_BYPASS_EVASION ignores the player's dodge chance entirely.
                        bool bypassEva = attacker->isBoss && (attacker->bossProps & BOSS_BYPASS_EVASION);
                        // b325 (owner): "massive shoves can't miss" -- a ZOMG's or BFB's blow
                        // is a wall of hull arriving, not a swing to slip. No dodge roll.
                        if (attacker->artifactKind == AK_ZOMG || attacker->artifactKind == AK_BFB)
                        {
                            bypassEva = true;
                        }
                        // The Great Library (batch 109): its class-card evasion rides on top of
                        // the gear roll against attackers of a catalogued class (clamped so a
                        // full card never means untouchable).
                        // b759 THE SECOND READ: it has watched HOW you move ("you lean before you go")
                        // and one blow while it holds that card simply cannot be slipped. Lateral,
                        // not a negation: your evasion is intact, and this one blow was aimed at
                        // where the evasion goes. The card re-files on your next kill.
                        bool archiveRead = attacker->artifactKind == AK_ARCHIVES
                                           && archivesHolds(*attacker, ARCHIVE_CARD_READ);
                        int evaRoll = archiveRead ? 0
                                    : clamp(playerEvasionPct(*d.player, attacker->accuracy, inArc, true)
                                                + duelistEvaBonus(d),
                                            0, 90);
                        if (archiveRead)
                        {
                            sameTurnGate();
                            setMessageColor(COLOR_YELLOW, "the Keeper's blow arrives where you were GOING to be -- there is no slipping a thing that has read you.");
                            debugLogEvent("GUARD Archives SECOND READ: undodgeable blow");
                        }
                        // b777 (owner round-71 #5): the mistwalker's mantle -- BREAKING CONTACT DROPS
                        // YOUR OUTLINE. b746 read stillTurns (stand two actions, the next blow whiffs);
                        // the owner's word on that is "a simple wait in place", and it made a third
                        // item key off the same counter as the boots of the unmoved and the bastion
                        // plate. PC::mistHaze is armed in the player postlude by a step that takes you
                        // out of a foe's reach, and the blow that arrives spends the WHOLE haze.
                        bool mistwalked = false;
                        if (!blowNegated && !bypassEva && d.player->mistHaze > 0
                            && playerHasEquipped(*d.player, "Mistwalker's mantle"))
                        {
                            mistwalked = true;
                            d.player->mistHaze = 0;
                            // b794 (owner round-76): a SPENT haze starts the re-arm cooldown --
                            // the kiting loop (step back, free dodge, repeat) pays real actions now.
                            d.player->mistSpentCd = MIST_REARM_ACTIONS;
                            debugLogEvent("MISTWALK %s swung through the haze (the break was spent; re-arm in %d)",
                                          cleanName(attacker->name).c_str(), MIST_REARM_ACTIONS);
                        }
                        if (!blowNegated && !bypassEva && (mistwalked || generateValue(0, 99) < evaRoll))
                        {
                            // Evasion: equipped gear (the One Ring / cloak of invisibility chief
                            // among them) gives a percent chance to dodge the blow entirely.
                            drawDungeon(d, 1);
                            playSound(SFX_DODGE);
                            sameTurnGate(); // hold a prior same-turn dialogue until the player acks it
                            // A dodge-bonus shield (the mind's eye, reworked batch 54): while braced
                            // and facing the blow, its gated die is IN this roll -- and a blow read
                            // wide leaves the attacker lunging through empty air, jarred the same
                            // as a blow caught on steel.
                            // b777 (owner round-71 #5: "give a special evasion message for
                            // mistwalker's mantle dodge"). The mantle's whiff is not an evasion --
                            // nothing was there to evade with -- so it may not wear the evasion
                            // line. Ahead of the braced-read case because the haze does not care
                            // whether you were braced, and the mantle is the rarer thing to see.
                            if (mistwalked)
                            {
                                setMessageColor(COLOR_CYAN,
                                                "%s strikes the grey where you were standing -- the mantle kept your outline and you did not.",
                                                cleanName(attacker->name).c_str());
                            }
                            else if (inArc && itemEvasionGatedToBlock(d.player->equipment[OFFHAND_SLOT]))
                            {
                                // b621 (owner round-50 #2): reading the blow wide no longer
                                // jars the attacker's tempo -- the read IS the payoff.
                                bool eyeShield = cleanName(d.player->equipment[OFFHAND_SLOT].name)
                                                 == "Shield of the mind's eye";
                                setMessageColor(COLOR_CYAN, eyeShield
                                                ? "the eye reads %s's blow -- it cuts only air!"
                                                : "braced, you read %s's blow -- it cuts only air!",
                                                cleanName(attacker->name).c_str());
                                debugLogEvent("BLOCK braced dodge read %s wide", cleanName(attacker->name).c_str());
                            }
                            else
                                setMessage("You evade %s's attack -- an opening!", cleanName(attacker->name).c_str());
                            debugLogEvent("DODGE evaded %s", cleanName(attacker->name).c_str());
                            // b776: the same rule on the sibling path -- a smash you slipped is a
                            // smash that did not land, so it cannot be the beat that rips the brace.
                            titanWhiffStraightensGuard(d, attacker, "evaded");
                            // (b376/b380: the brigandine of burrs rides this whiff too -- the
                            // prime below SNAGS the attacker (Monster::burrSnagged), and every
                            // answer tears +BURR_SNAG_DMG_PCT% until it lands a blow.)
                            // b577 (owner round-45 #7): the skirmisher's greaves' dodge-fleet-step is
                            // retired -- they build a MOMENTUM buff off movement in a fight now
                            // (PC::skirmishStacks, driven in the player postlude), not off a slipped blow.
                            if (!attacker->dead)
                            {
                                primeEvadeCounter(d.player, attacker, 1); // batch 187: punish the whiff
                            }
                            // Batch 80 (owner): a Daisho blade set to GUARD this foe (the two-blade
                            // exchange) strikes back the instant its blow whiffs -- Kanesada full,
                            // Kunihiro at DAISHO_WAKI_PCT. The guard is consumed at the player's
                            // next action (runGame clears bladeGuard), so this fires at most once.
                            for (int b = 0; b < 2; b++)
                            {
                                if ((Entity *)attacker != d.player->bladeGuard[b] || attacker->dead)
                                    continue;
                                const char *blade = b == 0 ? "Kanesada" : "Kunihiro";
                                int rip = applyPlayerAttackMods(&d, attacker, daishoBladeDamage(*d.player, b == 0));
                                attacker->HP -= rip;
                                flagDamageFlash(attacker);
                                sameTurnGate();
                                if (attacker->HP <= 0)
                                {
                                    playSound(SFX_KILL);
                                    int rb = killEntity(attacker, &d);
                                    d.map[attacker->row][attacker->col].entity = NULL;
                                    setMessageColor(COLOR_CYAN, "... and you strike back with %s -- %s slain! (+%d gold)",
                                                    blade, cleanName(attacker->name).c_str(), rb);
                                }
                                else
                                {
                                    playSound(SFX_HIT);
                                    setMessageColor(COLOR_CYAN, "... and you strike back with %s for %d!", blade, rip);
                                }
                                debugLogEvent("PARRY-RIPOSTE %s struck back for %d", blade, rip);
                                break; // one blade ripostes per whiffed blow
                            }
                        }
                        else if (!blowNegated)
                        {
                            // A SPECTRAL blow is half-real: only SPECTRAL_DEF_PCT% of the
                            // player's defense counts against it (the deep undead's answer
                            // to an armor-stacked player). Batch 114: Blastoise's
                            // liquidation soak (defense x2/3 while it stands) composes in.
                            damage = calculateDamageToPlayer(*toDo.entity, *d.player,
                                monsterBlowDefPct(d, *attacker));
                            // Sturm's black-hole banner (batch 113): while he stands, every
                            // OTHER evil's blow lands +STURM_BUFF_PCT% harder.
                            if (attacker->artifactKind != AK_STURM && !attacker->friendly
                                && sturmStands(d))
                                damage += max(1, damage * STURM_BUFF_PCT / 100);
                            // Pack tactics: with another aware packmate of the same species
                            // also at the player's throat, the blow lands harder.
                            if ((attacker->traits & PACK) && packFlanking(d, attacker))
                            {
                                damage += max(1, damage * PACK_TACTICS_PCT / 100);
                                if (!(attacker->guardState2 & 1))
                                {
                                    attacker->guardState2 |= 1; // announce each attacker's pack only once
                                    sameTurnGate();             // (bits 2/4 are the wariness/charge latches)
                                    setMessageColor(COLOR_RED, "%s strikes in concert with its pack!",
                                                    cleanName(attacker->name).c_str());
                                }
                                debugLogEvent("PACK %s flanking bonus (+%d%%)",
                                              cleanName(attacker->name).c_str(), PACK_TACTICS_PCT);
                            }
                            // An ASSASSIN species (batch 52) knows where to bury the blade: a
                            // landed blow may find something vital -- the monsters' mirror of
                            // the player's precision crit, reserved for the trained killers.
                            // Batch 113: Meta Knight crits a flat MK_CRIT_PCT; the Keeper of
                            // the Archives crits +1% per page in its kill ledger.
                            int monCritPct = (attacker->traits & ASSASSIN) ? MONSTER_CRIT_PCT
                                : attacker->artifactKind == AK_METAKNIGHT ? MK_CRIT_PCT
                                : attacker->artifactKind == AK_ARCHIVES
                                    ? min(attacker->guardState2 * ARCHIVE_KILL_CRIT, 50) : 0;
                            if (monCritPct > 0 && generateValue(0, 99) < monCritPct)
                            {
                                damage += damage * MONSTER_CRIT_BONUS_PCT / 100;
                                sameTurnGate();
                                setMessageColor(COLOR_RED, "%s strikes somewhere VITAL!",
                                                cleanName(attacker->name).c_str());
                                debugLogEvent("CRIT %s vital strike on the player",
                                              cleanName(attacker->name).c_str());
                            }
                            // A FRENZY brute past its rage threshold hits harder (batch 77) --
                            // the wounded-brute last stand, the mirror of its speed rider.
                            if ((attacker->traits & FRENZY) && attacker->spawnHP > 0
                                && attacker->HP * 100 < attacker->spawnHP * FRENZY_HP_PCT)
                            {
                                damage += max(1, damage * FRENZY_DMG_PCT / 100);
                                debugLogEvent("FRENZY %s rage blow (+%d%%)",
                                              cleanName(attacker->name).c_str(), FRENZY_DMG_PCT);
                            }
                            // b287 (owner: assassins "just jump on the player and deal
                            // ~15-18 damage immediately -- not sustainable" for light
                            // builds with healing scarce): the blur costs the blow its
                            // full weight. The owed dash OPENER lands at
                            // REFLEX_OPENER_DMG_PCT%; every planted blow after it is full.
                            if (reflexOpener)
                            {
                                damage = max(1, damage * REFLEX_OPENER_DMG_PCT / 100);
                                debugLogEvent("LUNGE %s's opener lands light (%d%%)",
                                              cleanName(attacker->name).c_str(), REFLEX_OPENER_DMG_PCT);
                            }
                            // b276 (owner): a MOAB that catches you with a BODY directly at
                            // your back SLAMS you into it -- half again the blow (the BFB's
                            // version lives in the shove branch above). Wall pins stay the
                            // big blimps' business; the MOAB needs an anvil of flesh.
                            bool moabSlam = false;
                            std::string moabSlamName;
                            if (attacker->artifactKind == AK_MOAB)
                            {
                                int sdr = (d.player->row > attacker->row) - (d.player->row < attacker->row);
                                int sdc = (d.player->col > attacker->col) - (d.player->col < attacker->col);
                                int br = d.player->row + sdr, bc = d.player->col + sdc;
                                if (br >= 1 && br <= MAX_USE_ROW && bc >= 1 && bc <= MAX_USE_COL
                                    && d.map[br][bc].entity)
                                {
                                    moabSlam = true;
                                    moabSlamName = cleanName(((Monster *)d.map[br][bc].entity)->name);
                                    damage += damage / 2;
                                    debugLogEvent("GUARD MOAB slam: player pinned against %s (+50%%)",
                                                  moabSlamName.c_str());
                                }
                            }
                            // The ronin shade leads with whichever blade its stance favors:
                            // full katana (0), the lighter wakizashi (1), or both at once (2)
                            // -- the double blow is the price of standing with no guard.
                            if (attacker->artifactKind == AK_DAISHO)
                            {
                                if (attacker->guardState == 1)
                                    damage = max(1, damage * DAISHO_WAKI_PCT / 100);
                                else if (attacker->guardState == 2)
                                {
                                    damage += max(1, calculateDamageToPlayer(*toDo.entity, *d.player) * DAISHO_WAKI_PCT / 100);
                                    sameTurnGate();
                                    setMessageColor(COLOR_RED, "it lashes out with both blades!");
                                }
                            }
                            // Miyamoto's Daisho: a blade set to guard this foe (the two-blade
                            // exchange) parries every melee blow it lands until the player's
                            // next action -- Kanesada cutting more than Kunihiro, per their natures.
                            for (int b = 0; b < 2; b++)
                            {
                                if ((Entity *)attacker != d.player->bladeGuard[b])
                                    continue;
                                bool katana = b == 0;
                                int cut = damage * (katana ? DAISHO_PARRY_KATANA_PCT : DAISHO_PARRY_WAKI_PCT) / 100;
                                if (cut > 0)
                                {
                                    damage -= cut;
                                    sameTurnGate();
                                    setMessageColor(COLOR_CYAN, "%s turns the blow aside! (-%d damage)",
                                                    katana ? "Kanesada" : "Kunihiro", cut);
                                    debugLogEvent("PARRY %s deflects %d from %s",
                                                  katana ? "Kanesada" : "Kunihiro", cut,
                                                  cleanName(attacker->name).c_str());
                                }
                            }
                            // Off-hand block (branch offhand_mechanics): a shield braced with 's'
                            // catches the blow -- itemBlockPct% of the damage is cut, and NO special
                            // effect rides what remains (venom, corrosion, boss stun, knockback: a
                            // blocked blow is spent steel, not a delivery mechanism). The shield's
                            // own riders answer here: Turtonator spikes, the dragonscale's heave,
                            // the mirror's blinding reflection. Batch 54: the blow must come at the
                            // shield's FACING (inArc), and EVERY blocker takes its cut -- the mind's
                            // eye's dodge bonus already rode the evasion roll above; what the eye
                            // fails to read it still catches on the boards.
                            bool blocked = false;
                            if (inArc)
                            {
                                const Item &sh = d.player->equipment[OFFHAND_SLOT];
                                std::string shName = cleanName(sh.name);
                                // b529: flat-or-percent cut lives in shieldBlockCut now. The
                                // crusher branch below wants the raw cut with NO through-cap
                                // (a titan blow overwhelms the frame), so bossExempt=true here.
                                int cut = shieldBlockCut(sh, damage, false, true);
                                // Batch 178 (owner spec: GUARD-CRUSHER, NO telegraph): a titan-class
                                // blow -- the stone golem, the cave troll, the Titan, the ogre, the
                                // Balrog, and the boss -- TEARS a braced shield aside. The boards
                                // still cut their % of this one blow (no through-cap: nothing that
                                // big respects a frame), but the stance is ripped down, the player
                                // staggers a beat (not vs the boss -- its own BOSS_STUN prop owns
                                // that axis, and chain-stun at boss speed would be a death spiral),
                                // and there is no jar, no riposte, no rider suppression: its blow
                                // WON. Counterplay is footwork, not boards -- titans are slow.
                                // b282 (owner): the titan smash is TWO beats now. The first
                                // massive blow is still caught (the b178 cut, no through-cap)
                                // but BENDS the frame -- the stance holds and the player gets
                                // one turn of warning. The next crusher blow on the bent brace
                                // is the b178 tear-down. A fresh brace ('s') straightens it.
                                if (cut > 0 && ((attacker->traits & CRUSHER) || attacker->isBoss))
                                {
                                    // b485 (owner round-37): Captain America's Shield weathers THREE
                                    // crusher blows before the tear-down (two escalating warnings);
                                    // every other braced shield keeps the b282 two-beat (one warning).
                                    // The boards still cut this blow (no through-cap) either way.
                                    int guardMax = (shName == "Captain America's Shield") ? 3 : 2;
                                    damage -= cut;
                                    d.player->guardWeakened++;
                                    if (d.player->guardWeakened < guardMax)
                                    {
                                        // The frame bends but holds. b485 (owner): the guard-CRUSH
                                        // noise fired on this non-breaking beat -- it now waits for the
                                        // actual tear-down; a held brace just clangs (SFX_BLOCK,
                                        // its own cue since b712 -- it used to borrow the dodge).
                                        playSound(SFX_BLOCK);
                                        drawDungeon(d, 1);
                                        sameTurnGate();
                                        if (shName == "Captain America's Shield" && d.player->guardWeakened == 1)
                                            setMessageColor(COLOR_CYAN, "The vibranium shield holds strong!");
                                        else if (shName == "Captain America's Shield")
                                            setMessageColor(COLOR_RED, "Your arms shake - you may not be able to withstand another blow!");
                                        else
                                            setMessageColor(COLOR_RED, "%s's massive blow has weakened your guard - you'll be blown away on the next one!",
                                                            cleanName(attacker->name).c_str());
                                        debugLogEvent("CRUSH %s bent the brace (beat %d/%d, %d through)",
                                                      cleanName(attacker->name).c_str(), d.player->guardWeakened, guardMax, damage);
                                    }
                                    else
                                    {
                                        d.player->guardWeakened = 0; // spent -- the frame gave way
                                        d.player->blocking = 0;
                                        d.player->blockDirR = d.player->blockDirC = 0;
                                        recomputePlayerSpeed(d.player);
                                        bool stag = !attacker->isBoss;
                                        if (stag)
                                        {
                                            d.player->stunned = 1;
                                        }
                                        playSound(SFX_SHIELDBREAK);
                                        drawDungeon(d, 1);
                                        sameTurnGate();
                                        setMessageColor(COLOR_RED, "%s's blow CRUSHES through your guard -- %s is torn aside%s!",
                                                        cleanName(attacker->name).c_str(), shName.c_str(),
                                                        stag ? " and you stagger" : "");
                                        debugLogEvent("CRUSH %s tore the brace down (%d through%s)",
                                                      cleanName(attacker->name).c_str(), damage,
                                                      stag ? ", stagger" : "");
                                    }
                                }
                                else
                                {
                                // b529: an ordinary caught blow -- the flat boards cut their
                                // flat points, the two percentage walls cut their % capped by
                                // the b74 through-cap (boss-exempt: nothing that big respects a
                                // frame). Either way it can't negate past 1 (owner: a monster's
                                // blow always lands at least 1).
                                cut = shieldBlockCut(sh, damage, false, attacker->isBoss);
                                if (cut > 0)
                                {
                                    blocked = true;
                                    damage -= cut;
                                    playSound(SFX_BLOCK);
                                    drawDungeon(d, 1);
                                    sameTurnGate();
                                    // b621 removed the shield-stagger; b656 (owner round-53:
                                    // "remove shield riposte bonus damage and any other universal
                                    // shield-block buffs -- I did not know this existed for the last
                                    // 400 batches") removes the batch-72 RIPOSTE with it. A block is
                                    // now exactly what it says on the item: the damage it eats. Every
                                    // other payoff belongs to a NAMED board (the hide's spines, the
                                    // mirror's answer), not to blocking as such.
                                    if (damage <= 0)
                                        setMessageColor(COLOR_CYAN, "%s's blow breaks harmlessly on %s!",
                                                        cleanName(attacker->name).c_str(), shName.c_str());
                                    else
                                        setMessageColor(COLOR_CYAN, "you catch %s's blow on %s (-%d damage)!",
                                                        cleanName(attacker->name).c_str(), shName.c_str(), cut);
                                    debugLogEvent("BLOCK %s cut %d from %s (%d through",
                                                  shName.c_str(), cut, cleanName(attacker->name).c_str(),
                                                  damage > 0 ? damage : 0);
                                    // Turtonator's Hide: the spines answer a blocked melee blow on
                                    // their own (its ATTR die; never quite lethal-proof -- it can kill).
                                    // Batch 79 (owner: "archers should never be affected by the barb"):
                                    // an ARCHER species is exempt -- the spines answer a body that
                                    // committed to a melee blow, not one that loosed from range.
                                    if (shName == "Turtonator's Hide" && !attacker->dead
                                        && !(attacker->traits & ARCHER))
                                    {
                                        int spike = sh.special.roll();
                                        if (spike < 1)
                                            spike = 1;
                                        attacker->HP -= spike;
                                        flagDamageFlash(attacker);
                                        if (attacker->HP <= 0)
                                        {
                                            playSound(SFX_KILL);
                                            int sb = killEntity(attacker, &d);
                                            sameTurnGate();
                                            setMessageColor(COLOR_GREEN, "%s impales itself on the hide's spines -- slain! (+%d gold)",
                                                            cleanName(attacker->name).c_str(), sb);
                                        }
                                        else
                                        {
                                            sameTurnGate();
                                            // b609 (owner round-48 #9): name the foe's remaining HP after the
                                            // recoil, like a melee hit line (monsterHpStr).
                                            setMessageColor(COLOR_YELLOW, "the hide's spines bite %s back for %d! it has %s health",
                                                            cleanName(attacker->name).c_str(), spike, monsterHpStr(d, attacker).c_str());
                                        }
                                        debugLogEvent("BLOCK Turtonator spikes %s for %d", cleanName(attacker->name).c_str(), spike);
                                    }
                                    // The dragonscale aegis JAW (batch 102 rework; batch 105 nerf --
                                    // the owner's win run held the wall with a 100% clamp: "way too
                                    // strong"). One braced block in four (DRAGONSCALE_JAW_PCT), the
                                    // scales CLAMP whatever struck: Monster::pinned -- it cannot act
                                    // or dodge, and the player's next blow on it breaks the grip.
                                    // pinnedByJaw marks the pin as the CLEAN kind: the breaking blow
                                    // is guaranteed but takes no savage +GUARD_AMBUSH_BONUS_PCT rider
                                    // (that stays the mimic's). The boss tears free.
                                    if (shName == "Dragonscale aegis" && !attacker->dead
                                        && generateValue(0, 99) < DRAGONSCALE_JAW_PCT)
                                    {
                                        if (attacker->isBoss)
                                        {
                                            sameTurnGate();
                                            setMessageColor(COLOR_CYAN, "the scales snap shut on %s -- it tears free of the grip!",
                                                            cleanName(attacker->name).c_str());
                                        }
                                        else if (!attacker->pinned)
                                        {
                                            attacker->pinned = true;
                                            attacker->pinnedByJaw = true;
                                            sameTurnGate();
                                            setMessageColor(COLOR_CYAN, "the scales snap shut like a JAW -- %s is caught fast! (your next blow on it can't miss)",
                                                            cleanName(attacker->name).c_str());
                                            debugLogEvent("BLOCK dragonscale jaws caught %s", cleanName(attacker->name).c_str());
                                        }
                                    }
                                    // b576 (owner round-45 #33): the mirrored greatshield's melee
                                    // DAZZLE is retired (it overlapped the Gold-Laced Chainmail's
                                    // flash). Its identity is REFLECTING PROJECTILES now -- see the
                                    // archer block path (archerTryShoot). The flat melee block and the
                                    // all-sides cover stay; a landed melee blow just lands.
                                }
                                } // batch 178: end of the non-crush block path
                            }
                            // b589 (owner round-46 #7): a blow the shield-bubble catches carries NO
                            // rider -- the barrier stops the fang, the flame, the shove and the stun,
                            // not just the force. Captured BEFORE the absorb (the bubble may pop on
                            // this very blow, but it still caught it).
                            bool bubbleCaught = d.player->bubbleUp && d.player->bubbleHP > 0
                                                && d.player->bubbleDown == 0
                                                && playerHasEquipped(*d.player, "Shield-bubble armor");
                            if (damage > 0)
                            {
                            // Shield-bubble armor (batch 109): the bubble drinks the blow FIRST --
                            // whatever it can't hold falls through to the flesh below.
                            damage = bubbleAbsorb(&d, damage, attacker); // b752: `mon` is who a parry punishes
                            }
                            if (damage > 0)
                            {
                            // Cloak of Levitation death-save (batch 81, owner: "re-add ... with the
                            // 1-hp bar, once the entire game"): a lethal blow while the cloak is worn
                            // is survived ONCE per run, clamping the hit to leave the player at 1 HP.
                            // This is the old game's cloakGuardDamage, now gated once per GAME.
                            bool cloakSaved = false;
                            if (damage >= d.player->HP && d.player->HP > 1
                                && !d.player->cloakDeathSaveUsed
                                && playerHasEquipped(*d.player, "The Cloak of Levitation"))
                            {
                                damage = d.player->HP - 1;
                                d.player->cloakDeathSaveUsed = true;
                                cloakSaved = true;
                            }
                            d.player->HP -= damage;
                            flagDamageFlash(d.player);
                            coTrackDamage(&d, damage); // Nell's meter charges off spilled blood (b109)
                            // b595 (owner round-46 #11): this blow feeds the jar of sand's per-foe
                            // wear tally (coTrackDamage above already handled the HP<=10 auto-save).
                            maybeFrozenHeartCumulative(&d, attacker, damage);
                            // (b648, owner round-53: the b641 RING OF THORNS is REMOVED -- the
                            // owner had rejected that retaliation identity once before as too
                            // close to Turtonator's Hide, and it went in again by mistake. The
                            // two retaliation cases left are the hide's braced spines and the
                            // mirrored greatshield's answer to projectiles.)
                            if (damage > 0 && attacker->burrSnagged)
                            {
                                // b380/b563: a landed blow shakes the foe free of the shadow-mark.
                                // b783 (owner round-75: the mark's text "doesn't always display"):
                                // the clear was SILENT, so a later dodge that could not re-mark an
                                // already-marked foe read as the cloak failing. Say the state change.
                                attacker->burrSnagged = false;
                                if (playerHasEquipped(*d.player, "Cloak of shadows"))
                                    setMessageColor(COLOR_MAGENTA, "%s finds you again -- the shadow-mark is lost.",
                                                    cleanName(attacker->name).c_str());
                                debugLogEvent("SHADOW %s shakes free (landed a blow)",
                                              cleanName(attacker->name).c_str());
                            }
                            // A boss with BOSS_STUN may rattle the player, costing them their next
                            // action -- unless the blow was caught on a braced shield (no specials).
                            // b399 (owner): but never more than BOSS_STUN_MAX_CHAIN in a row --
                            // once the chain is spent the stun is refused until a free action.
                            if (!blocked && !bubbleCaught && attacker->isBoss && (attacker->bossProps & BOSS_STUN)
                                && d.player->bossStunChain < BOSS_STUN_MAX_CHAIN
                                && generateValue(0, 99) < BOSS_STUN_PCT)
                            {
                                d.player->stunned = 1;
                                d.player->bossStunChain++;
                            }
                            if (d.player->HP <= 0)
                            {
                                playSound(SFX_DEATH);
                                char endMsg[128];
                                snprintf(endMsg, sizeof(endMsg), "You died to %s, who dealt %d damage.",
                                         cleanName(attacker->name).c_str(), damage);
                                debugLogEvent("DEATH player killed by %s for %d at depth %d (kills %d)",
                                              cleanName(attacker->name).c_str(), damage, d.player->depth, d.player->kills);
                                playerDeath(d, endMsg);
                                return;
                            }
                            // Redraw the dungeon BEFORE the damage message so the player can see
                            // where the attacker is standing; the message then persists on screen.
                            drawDungeon(d, 1);
                            playSound(SFX_HURT);
                            sameTurnGate(); // hold a prior same-turn dialogue until the player acks it
                            if (attacker->artifactKind == AK_GARY)
                                setMessage("Gary hits you with his puny arms for a measly %d damage. You have %d/%d health",
                                           damage, d.player->HP, d.player->maxHP);
                            else if (moabSlam) // b276: the slam gets its own line
                                setMessageColor(COLOR_RED, "the MOAB slams you into %s for %d damage! (%d/%d HP)",
                                                moabSlamName.c_str(), damage, d.player->HP, d.player->maxHP);
                            else
                                setMessage("%s dealt %d damage! You have %d/%d health",
                                           cleanName(attacker->name).c_str(), damage, d.player->HP, d.player->maxHP);
                            debugLogEvent("HIT player by %s for %d -> %d/%d HP",
                                          cleanName(attacker->name).c_str(), damage, d.player->HP, d.player->maxHP);
                            // b797 (owner round-76): the Fetterling's chain -- a LANDED blow
                            // drags the stride (slowedTurns: the kangaroo haymaker's own
                            // half-pace, decremented in the main loop). Topped, not stacked,
                            // so a crowd of them cannot pin the player still forever.
                            if (d.ascentPhase == ASCENT_CLIMB && ascentKindOf(*attacker) == ASC_FETTER
                                && d.player->slowedTurns < ASC_FETTER_SLOW_TURNS)
                            {
                                d.player->slowedTurns = ASC_FETTER_SLOW_TURNS;
                                recomputePlayerSpeed(d.player);
                                sameTurnGate();
                                setMessageColor(COLOR_CYAN, "the fetterling's chain finds your ankle -- your stride drags!");
                                debugLogEvent("ASCENT fetterling slowed the player (%d actions)", ASC_FETTER_SLOW_TURNS);
                            }
                            if (cloakSaved)
                            {
                                playSound(SFX_MAGIC); // b712: the cloak's own working
                                sameTurnGate();
                                setMessageColor(COLOR_GREEN, "The Cloak of Levitation snatches you from death -- you cling to life at 1 HP! (it can do this but once)");
                                debugLogEvent("CLOAK death-save fired: player left at 1 HP");
                                // Batch 102 (owner): the rescue IS a flight -- the cloak hauls its
                                // wearer INTO THE AIR with a full wind of LEVITATION_RANGE points,
                                // even if this layer's own 'v' liftoff is already spent (and without
                                // spending it). Same liftoff as 'v': off the entity grid until landing.
                                if (d.player->flying <= 0)
                                {
                                    d.player->flying = LEVITATION_RANGE;
                                    // b323: the rescue is BORROWED wind -- the meter is set to
                                    // match so the spend math stays consistent, and any pending
                                    // collapse is waived for the miracle (once per life anyway).
                                    d.player->flightMeter = LEVITATION_RANGE;
                                    d.player->cloakCooldown = 0;
                                    d.map[d.player->row][d.player->col].entity = NULL;
                                    sameTurnGate();
                                    setMessageColor(COLOR_GREEN, "-- and sweeps you into the AIR! (%d flight; 'a' lands, '5' strikes below)",
                                                    d.player->flying);
                                    debugLogEvent("FLIGHT death-save liftoff at (%d,%d) (%d points)",
                                                  d.player->row, d.player->col, d.player->flying);
                                }
                            }
                            // Taking damage mid-chug spills the jug: the drink is interrupted (kept,
                            // no effect) -- see the Chug Jug channel in the player-turn handler.
                            if (d.player->chugging > 0)
                            {
                                d.player->chugging = 0;
                                sameTurnGate();
                                setMessageColor(COLOR_RED, "your chugging was interrupted...");
                            }
                            // Batch 108 (owner: a viper's fangs found flesh around the Aegis'
                            // boards, and that stays TRUE by design now): a blocked blow only
                            // stops the attacker's trick EFFECT_BLOCK_PCT% of the time -- the
                            // shield eats the force, but venom and rust usually ride through.
                            // b589 (owner round-46 #7): the shield-bubble stops EVERY rider it catches
                            // (100%, not the shield's EFFECT_BLOCK_PCT gamble) -- the barrier is the
                            // fang's and the flame's answer, not just the force's.
                            bool riderStopped = bubbleCaught
                                              || (blocked && generateValue(0, 99) < EFFECT_BLOCK_PCT);
                            if (!riderStopped)
                            {
                                maybeApplyVenom(&d, attacker); // a VENOM monster's landed hit may poison
                                maybeCorrodeArmor(&d, attacker); // a CORROSIVE hit eats into worn armor
                                // The Buldak's broth rides its blows too (batch 116)
                                if (attacker->artifactKind == AK_BULDAK
                                    && generateValue(0, 99) < BULDAK_FIRE_PCT)
                                    buldakSplash(&d, "boiling broth sloshes over you with the blow");
                            }
                            else if (attacker->traits & (VENOMOUS | CORROSIVE))
                            {
                                sameTurnGate();
                                setMessageColor(COLOR_CYAN, "your %s turns %s's trick aside with the blow!",
                                                bubbleCaught ? "shield-bubble" : "shield",
                                                cleanName(attacker->name).c_str());
                                debugLogEvent("BLOCK stopped %s's special rider too",
                                              cleanName(attacker->name).c_str());
                            }
                            maybeChainmailFlash(&d, attacker); // gold-laced chainmail: the blow
                                                               // answers in light -- and b365, fire
                            // The blood fiend drinks what it spills -- faster and stronger
                            // with every blow it lands (a blocked blow spills that much less).
                            if (attacker->artifactKind == AK_KAPPALA && !attacker->dead)
                            {
                                attacker->HP += max(1, damage * GUARD_KAPPALA_LIFESTEAL_PCT / 100);
                                StatRange ad = attacker->damage;
                                ad.set_base(ad.get_base() + GUARD_KAPPALA_DMG_STEP);
                                attacker->damage = ad;
                                attacker->speed += GUARD_KAPPALA_SPD_STEP;
                                attacker->guardState++; // b757: one banked stack, sheddable off-pool
                                sameTurnGate();
                                setMessageColor(COLOR_RED, "it laps at your blood -- it grows faster and stronger!");
                                debugLogEvent("GUARD blood fiend fed: HP %d, dmg base %d, spd %d",
                                              attacker->HP, ad.get_base(), attacker->speed);
                                // b757 (owner round-65): WHAT IT STEALS POOLS ON THE FLOOR. Its
                                // snowball becomes spatial and deniable -- standing in its own pool
                                // it keeps the stacks, dragged off them it bleeds them back. Reuses
                                // the Kappala's own bloodstain arrays: the fiend GUARDS the Kappala,
                                // so the player cannot be laying stains while it still stands.
                                int slot = -1;
                                for (int si = 0; si < KAPPALA_STAIN_MAX; si++)
                                {
                                    if (d.stainTurns[si] <= 0) { slot = si; break; }
                                    if (d.stainRow[si] == attacker->row
                                        && d.stainCol[si] == attacker->col) { slot = si; break; }
                                }
                                if (slot < 0) { slot = generateValue(0, KAPPALA_STAIN_MAX - 1); }
                                d.stainRow[slot] = attacker->row;
                                d.stainCol[slot] = attacker->col;
                                d.stainTurns[slot] = FIEND_POOL_TURNS;
                                debugLogEvent("GUARD blood fiend pooled at (%d,%d)",
                                              attacker->row, attacker->col);
                            }
                            // The boxing kangaroo's haymaker launches the player backwards --
                            // not off a braced shield (a blocked blow carries no follow-through).
                            if (!blocked && !bubbleCaught && attacker->artifactKind == AK_GLOVES)
                                knockbackPlayer(&d, attacker, &mapDug);
                            // b573 (owner round-45 #25): a heavy bruiser's blow SHOVES the player
                            // back a step or two (no stagger) -- not off a braced shield, and only
                            // while the player still stands. b589 (#7): nor through a raised bubble.
                            else if (!blocked && !bubbleCaught && d.player->HP > 0 && monsterShoves(*attacker))
                                slightKnockbackPlayer(&d, attacker, &mapDug);
                            // (b336: the b259 ring of thorns' retaliation lived here --
                            // Turtonator owns the thorns identity now, and the slot became
                            // the fletcher's ring.)
                            } // damage > 0
                        }
                    }
                }
                // Identify the attacker by IDENTITY, not coordinates: while the player is
                // airborne a monster can legitimately stand on the player's coordinates.
                else if (toDo.entity == d.player)
                { // player attacking monster
                    g_playerActionKind = ACT_MELEE; // arm-work: priced off attack speed
                    g_maskSneakHit = false; // fresh swing: track whether a sneak bonus lands this attack
                    int pierce = meleePierce(d.player);
                    bool vorpal = hasVorpal(d.player);
                    Monster *primary = (Monster *)ent;
                    bool swingBlocked = false;
                    // b767 (owner round-67 #8): mkHeldOffstage gated awareness, rendering,
                    // sighting and his own turns -- but never BEING HIT, so an off-stage Meta
                    // Knight was a live body on a dark tile that a bump resolved into a full
                    // melee exchange. b767's centred spawn means no tile outside the arena can
                    // reach him any more; this is the bound at the place every blow funnels
                    // through, so the invariant holds however he comes to be adjacent. Walking
                    // into him lands nothing: his duel starts with the entrance or not at all.
                    // (Reaching this at all means the player is OUTSIDE the arena -- a step
                    // inside sets the flag before any blow resolves -- so the swing is refused
                    // rather than opening the fight through a wall.)
                    if (mkHeldOffstage(d, primary))
                    {
                        swingBlocked = true;
                        sameTurnGate();
                        setMessage("your blow meets nothing but cold air.");
                        debugLogEvent("GUARD Meta Knight bumped while off-stage at (%d,%d) -- swing refused",
                                      primary->row, primary->col);
                    }
                    else
                    // Batch 162 (owner): a plain greatsword swing paints the same white sweep arc
                    // as its explicit 's' SWEEPING BLOW -- the wide two-hander always reads wide.
                    if (cleanName(d.player->equipment[WEAPON_SLOT].name) == "Greatsword")
                    {
                        int gdr = (primary->row > d.player->row) - (primary->row < d.player->row);
                        int gdc = (primary->col > d.player->col) - (primary->col < d.player->col);
                        flashSweepArea(&d, d.player->row, d.player->col, gdr, gdc);
                    }
                    // (Medusa's mid-swing petrify became the b108 on-sight gaze, then
                    // retired with her at b364 -- the Winter Soldier stares at no one.)
                    // A gargoyle aloft is beyond a blade's reach: only projectiles can touch it.
                    if (guardianAirborne(*primary))
                    {
                        swingBlocked = true;
                        sameTurnGate();
                        setMessage("your blow passes beneath %s -- it is airborne! (only projectiles can reach it)",
                                   cleanName(primary->name).c_str());
                    }
                    if (swingBlocked)
                    { // the swing never connected; the turn is still spent
                    }
                    else if (vorpal)
                    {
                        // The snicker-snack lives in resolveVorpalCleave (batch 102, TurnSupport)
                        // now, shared verbatim with the blade's 's' wave -- the wave IS this
                        // attack, just aimed at a tile instead of a body. Injuries, the flash,
                        // the per-foe walkthrough and the riders all resolve in there.
                        resolveVorpalCleave(&d, toDo.nextLoc.row, toDo.nextLoc.col);
                    }
                    else if (pierce <= 0)
                    {
                        // Miyamoto's Daisho: the two-blade exchange chosen at input time drives
                        // this loop -- each blade strikes its own mark (Kanesada full, Kunihiro
                        // at DAISHO_WAKI_PCT%, each with its own dodge roll) or stands guard
                        // (set at input; only announced here). Any other weapon: one strike.
                        bool daisho = hasDaisho(d.player) && g_daishoPlan.active;
                        int strikes = daisho ? 2 : 1;
                        // b777 (owner round-71 #4): ONE ledger for the whole action -- the strikes,
                        // the greatsword's flankers below, and the ruthless chain that carries out
                        // of all of them. Separate ledgers were fine while the follow-through was a
                        // fixed cell behind the mark; a chain that walks neighbours can reach a body
                        // another part of the same swing already cut, so they have to share.
                        StrikeLedger bumpSeen;
                        int bumpR[8], bumpC[8], nBump = 0; // where blows LANDED (chain origins)
                        for (int s = 0; s < strikes; s++)
                        {
                            Monster *defender = (Monster *)ent;
                            const char *blade = !daisho ? NULL : (s == 0 ? "Kanesada" : "Kunihiro");
                            if (daisho)
                            {
                                if (g_daishoPlan.mode[s] == DAISHO_GUARD)
                                {
                                    Monster *cover = (Monster *)d.player->bladeGuard[s];
                                    sameTurnGate();
                                    if (cover && !cover->dead)
                                        setMessageColor(COLOR_CYAN, "%s stands guard against %s.",
                                                        blade, cleanName(cover->name).c_str());
                                    else
                                        setMessageColor(COLOR_CYAN, "%s stands guard over empty air.", blade);
                                    continue;
                                }
                                defender = g_daishoPlan.target[s];
                                if (!defender || defender->dead)
                                {
                                    sameTurnGate();
                                    setMessage("%s cuts only air.", blade);
                                    continue;
                                }
                                if (guardianAirborne(*defender))
                                {
                                    sameTurnGate();
                                    setMessage("%s can't reach it up there!", blade);
                                    continue;
                                }
                                // b326 (owner): a Tyson launch BETWEEN the blades -- if the
                                // first punch-blade sent this mark flying, the second cuts
                                // where it stood. Adjacency is re-read per blade instead of
                                // trusting the input-time plan.
                                if (max(abs(defender->row - d.player->row),
                                        abs(defender->col - d.player->col)) > 1)
                                {
                                    sameTurnGate();
                                    setMessage("%s cuts where %s stood -- the punch carried it clear!",
                                               blade, cleanName(defender->name).c_str());
                                    continue;
                                }
                            }
                            else if (defender->dead)
                                break;
                            // Gary the champion (batch 114) simply cannot be touched while
                            // his Pokemon still stand -- the swing is spent on a smirk.
                            if (garyUntouchable(*defender))
                            {
                                playSound(SFX_DODGE);
                                sameTurnGate();
                                setMessageColor(COLOR_YELLOW, "the Champion sidesteps with a smirk -- beat his Pokemon before taking HIM on!");
                                debugLogEvent("GUARD Gary untouchable (pokemon phase %d)", defender->guardState);
                                continue;
                            }
                            // MkLeo (batch 117): a gorgeous parry, one blow in ten (b273) --
                            // the swing is spent and his next two actions come half again as
                            // fast. b273: the speed bank rides bits 4+ of guardState -- raw
                            // assignment used to erase the LEO_ENGAGED latch in bit 0.
                            if (defender->artifactKind == AK_LEO && !defender->dead
                                && generateValue(0, 99) < LEO_PARRY_PCT)
                            {
                                defender->guardState = (defender->guardState & LEO_ENGAGED)
                                                       | (LEO_PARRY_SPEED_ACTS << 4);
                                playSound(SFX_PARRY);
                                drawDungeon(d, 1);
                                sameTurnGate();
                                setMessageColor(COLOR_CYAN, "A gorgeous parry from leo! (he surges forward)");
                                if (d.player->comboHits > 0 && playerHasEquipped(*d.player, "The Sensei's Wraps"))
                                {
                                    d.player->comboHits = 0; // parried = a miss for the wraps
                                    sameTurnGate();
                                    setMessage("your combo breaks!");
                                }
                                debugLogEvent("GUARD leo parried the player (+speed x%d)", LEO_PARRY_SPEED_ACTS);
                                continue;
                            }
                            // (Batch 160: Meta Knight's passive parry retired -- it made him play
                            // like a second daisho. His threat now lives in the Mach Tornado and the
                            // Dimensional Cape, both up in the guardian-special block above.)
                            if (rollMonsterDodge(defender, d))
                            {
                                playSound(SFX_DODGE);
                                sameTurnGate(); // hold a prior same-turn dialogue until the player acks it
                                if (blade)
                                    setMessage("%s slips %s -- your blade meets only air!", cleanName(defender->name).c_str(), blade);
                                else
                                    setMessage("%s twists aside from your blow!", cleanName(defender->name).c_str());
                                debugLogEvent("MELEE %s dodged (eva %d)",
                                              cleanName(defender->name).c_str(), defender->evasion);
                                continue;
                            }
                            // b456 (owner round-34): a blow that LANDS on a nimble foe reads as
                            // caught mid-dodge -- the accuracy-vs-evasion contest made visible.
                            if (g_lastMonsterDodgePct >= EVASION_NOTABLE_PCT && generateValue(0, 99) < 50)
                            {
                                sameTurnGate();
                                setMessage("you read %s's dodge and catch it mid-step!", cleanName(defender->name).c_str());
                            }
                            // Batch 83: each blade rolls its OWN die (katana 75+3d5, wakizashi
                            // 45+3d5) rather than a shared multiplier -- s==0 is Kanesada.
                            damage = applyPlayerAttackMods(&d, defender, daishoBladeDamage(*d.player, s == 0));
                            defender->HP -= damage;
                            flagDamageFlash(defender);
                            // b777: this blow LANDED -- remember the body and the tile it landed on
                            // (before a glove launch can move it) as an origin for the chain.
                            bumpSeen.add(defender);
                            if (nBump < 8) { bumpR[nBump] = defender->row; bumpC[nBump] = defender->col; nBump++; }
                            announceSneakStrike(); // sneakstrike callout sits ABOVE the damage line
                            if (defender->HP <= 0)
                            {
                                // A doppelganger flash copy pops as an illusion, not a slaying:
                                // its own callout (no gold, no "slain") tells the player they
                                // struck a decoy -- and that the real body is still out there.
                                bool wasDecoy = defender->artifactKind == AK_DUMMY;
                                playSound(wasDecoy ? SFX_DODGE : SFX_KILL);
                                int bounty = killEntity(defender, &d);
                                sameTurnGate(); // hold a prior same-turn dialogue until the player acks it
                                if (wasDecoy)
                                    setMessageColor(COLOR_YELLOW, "your blow bursts the shape into shimmering light -- a decoy! The real one still lurks.");
                                else if (blade)
                                    setMessage("%s bites for %d damage! %s slain! (+%d gold)",
                                               blade, damage, cleanName(defender->name).c_str(), bounty);
                                else
                                    setMessage("you dealt %d damage! %s slain! (+%d gold)",
                                               damage, cleanName(defender->name).c_str(), bounty);
                                debugLogEvent(wasDecoy ? "MELEE popped a doppelganger decoy"
                                                       : "MELEE kill %s (dealt %d, +%d gold)",
                                              cleanName(defender->name).c_str(), damage, bounty);
                                d.map[defender->row][defender->col].entity = NULL;
                            }
                            else
                            {
                                // b621: a landed mace blow STAGGERS -- the rung skull costs the
                                // target half its pace for MACE_STAGGER_STACKS actions (it used to
                                // feed the retired miss-streak ledger instead).
                                if (itemStaggers(d.player->equipment[WEAPON_SLOT]))
                                {
                                    staggerMonster(defender, MACE_STAGGER_STACKS, "steel mace");
                                }
                                playSound(SFX_HIT);
                                sameTurnGate(); // hold a prior same-turn dialogue until the player acks it
                                if (blade)
                                    setMessage("%s bites for %d damage! %s has %s health",
                                               blade, damage, cleanName(defender->name).c_str(), monsterHpStr(d, defender).c_str());
                                else
                                    setMessage("you dealt %d damage! %s has %s health",
                                               damage, cleanName(defender->name).c_str(), monsterHpStr(d, defender).c_str());
                                debugLogEvent("MELEE hit %s for %d -> %d HP",
                                              cleanName(defender->name).c_str(), damage, defender->HP);
                                // Mike Tyson's Gloves: the surviving target is sent flying.
                                // b326 (owner) REVERSES the b-era "only after the last blade"
                                // courtesy: every landed blade may launch, and a launch
                                // between the blades makes Kunihiro cut empty air (the
                                // adjacency re-read above).
                                maybeGloveKnockback(&d, defender, damage);
                                bossCounterstrike(&d, defender, damage); // a counterstriking boss answers the blow
                            }
                        }
                        if (daisho)
                            g_daishoPlan.active = false; // the exchange is spent
                        // A greatsword's two-handed identity: the swing follows through into the
                        // (up to two) cells flanking the target -- adjacent to both the player and
                        // the target -- at SWEEP_DMG_PCT% damage, each with its own dodge roll.
                        if (itemSweeps(d.player->equipment[WEAPON_SLOT]))
                        {
                            // b268: one swing, one wound -- the primary is excluded by BODY, not
                            // just by cell, and each flanker struck is remembered. The owner's
                            // chainmail log showed one sweep cutting the real doppelganger twice
                            // after its on-hit flash teleported it into an unprocessed flanker cell.
                            // b777: that ledger is the ACTION's ledger now (bumpSeen), shared with
                            // the primary strikes above and the ruthless chain below. The primary
                            // enters it above only when its blow LANDED, so put it in here too --
                            // b268's exclusion is BY BODY and must hold even on a dodged bump.
                            StrikeLedger &swung = bumpSeen;
                            if (!swung.has((Monster *) ent)) { swung.add((Monster *) ent); }
                            for (int rr = d.player->row - 1; rr <= d.player->row + 1; rr++)
                            {
                                for (int cc = d.player->col - 1; cc <= d.player->col + 1; cc++)
                                {
                                    if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                                        continue;
                                    if (rr == d.player->row && cc == d.player->col)
                                        continue; // not the player's own cell
                                    if (rr == toDo.nextLoc.row && cc == toDo.nextLoc.col)
                                        continue; // the primary target already took the real blow
                                    if (abs(rr - toDo.nextLoc.row) > 1 || abs(cc - toDo.nextLoc.col) > 1)
                                        continue; // only the target's flankers catch the follow-through
                                    Monster *flanker = (Monster *)EntityHere(d, rr, cc);
                                    if (!flanker || (Entity *)flanker == (Entity *)d.player || flanker->dead)
                                        continue;
                                    if (swung.has(flanker))
                                        continue; // already cut this swing, wherever it now stands
                                    swung.add(flanker);
                                    if (guardianAirborne(*flanker) || rollMonsterDodge(flanker, d))
                                        continue; // slipped the follow-through (quietly -- it was a bonus)
                                    int sd = calculateDamageToMonster(*d.player, false) * SWEEP_DMG_PCT / 100;
                                    sd = applyPlayerAttackMods(&d, flanker, max(sd, 1));
                                    flanker->HP -= sd;
                                    flagDamageFlash(flanker);
                                    if (nBump < 8) { bumpR[nBump] = rr; bumpC[nBump] = cc; nBump++; } // b777
                                    if (flanker->HP <= 0)
                                    {
                                        playSound(SFX_KILL);
                                        int sb = killEntity(flanker, &d);
                                        d.map[rr][cc].entity = NULL;
                                        sameTurnGate();
                                        setMessage("your greatsword sweeps through %s for %d -- slain! (+%d gold)",
                                                   cleanName(flanker->name).c_str(), sd, sb);
                                    }
                                    else
                                    {
                                        sameTurnGate();
                                        setMessage("your greatsword sweeps into %s for %d! it has %s health",
                                                   cleanName(flanker->name).c_str(), sd, monsterHpStr(d, flanker).c_str());
                                    }
                                }
                            }
                        }
                        // b777 (owner round-71 #4): THE RUTHLESS CHAIN, from every body this swing
                        // actually landed on -- the mark, both daisho marks, each greatsword flanker.
                        // It REPLACES b546's "one tile behind the mark along the line of attack",
                        // which asked the player to line foes up; this asks only that they be
                        // standing next to each other, which in a melee they are.
                        RuthlessChain bumpChain;
                        for (int i = 0; i < nBump; i++)
                        {
                            ruthlessChainFrom(&d, bumpR[i], bumpC[i], bumpSeen, bumpChain);
                        }
                        ruthlessChainReport(&d, bumpChain);
                    }
                    else
                    {
                        // Piercing thrust: strike the primary target, then drive the blade on
                        // through up to `pierce` more tiles along the same line, hitting any
                        // monster in the way. The thrust stops at rock or the map edge.
                        int dr = toDo.nextLoc.row - d.player->row, dc = toDo.nextLoc.col - d.player->col;
                        int tr = toDo.nextLoc.row, tc = toDo.nextLoc.col;
                        std::string firstName = cleanName(((Monster *)ent)->name);
                        int hits = 0, slain = 0, bountyTot = 0, totDmg = 0, dodged = 0;
                        std::string lastSurvHP = "0";
                        Monster *survBoss = NULL;
                        int survBossDmg = 0; // damage dealt to the boss this thrust (drives its counterstrike)
                        Monster *survPrimary = NULL; // struck first-cell survivor (gloves knockback)
                        int survPrimaryDmg = 0;      // the blow it took (gloves' ropes bonus, b65)
                        StrikeLedger thrust; // b268: a mid-thrust teleport can't re-enter the lane
                        // b546 (owner round-43): ruthless gauntlets drive the piercing lane one
                        // cell further; that trailing tile lands at RUTHLESS_PIERCE_PCT power.
                        bool ruthlessLane = hasRuthlessGauntlets(d.player);
                        int laneReach = pierce + (ruthlessLane ? 1 : 0);
                        // b733 (owner round-63 #10): THE COUCHED LANCE. A coconut charge running
                        // in along this very bearing, on a pike or a halberd, drives the thrust
                        // CHARGE_COUCH_TILES deep -- never shorter than the haft's own reach, so
                        // it can only ever add. Asked BEFORE the loop, because the first blow's
                        // applyPlayerAttackMods spends the charge and the question would come back
                        // false for every tile after it. SHADOW BUFF: no message, no figure. The
                        // lane's LENGTH and its COLOUR are the entire tell.
                        bool couched = chargeCouchedWeapon(d.player) && chargeAimedAlong(d.player, dr, dc);
                        if (couched && laneReach < CHARGE_COUCH_TILES - 1)
                        {
                            laneReach = CHARGE_COUCH_TILES - 1;
                        }
                        // b651 (owner round-53): the lane lights up first, wearing the angle of
                        // the thrust -- white for the weapon's own reach, red for the tile the
                        // gauntlets add. The animation runs before resolution so the player sees
                        // what the haft covered, not what survived it. b733: a couched lance runs
                        // RED end to end (zero white tiles) -- the one thing that says it happened.
                        if (couched)
                            flashPierceLane(&d, tr, tc, dr, dc, 0, laneReach + 1);
                        else
                            flashPierceLane(&d, tr, tc, dr, dc, pierce + 1, ruthlessLane ? 1 : 0);
                        for (int reach = 0; reach <= laneReach; reach++)
                        {
                            if (tr < 1 || tr > MAX_USE_ROW || tc < 1 || tc > MAX_USE_COL)
                                break;
                            if (reach > 0 && d.map[tr][tc].hardness != 0)
                                break; // stopped by rock
                            Entity *tgt = (reach == 0) ? ent : EntityHere(d, tr, tc);
                            if (tgt && tgt != d.player)
                            {
                                Monster *defender = (Monster *)tgt;
                                if (!defender->dead && !thrust.has(defender))
                                {
                                    thrust.add(defender);
                                    if (guardianAirborne(*defender))
                                    {
                                        dodged++; // the thrust passes beneath the airborne gargoyle
                                    }
                                    else if (rollMonsterDodge(defender, d))
                                    {
                                        dodged++; // this foe ducks the thrust as it passes
                                    }
                                    else
                                    {
                                        int dmg = applyPlayerAttackMods(&d, defender, calculateDamageToMonster(*d.player, false));
                                        if (ruthlessLane && reach > pierce && !couched) // b546: the gauntlets' trailing tile
                                            // (b733: a COUCHED lance drives through at full
                                            //  power for its whole length -- the gauntlets'
                                            //  weak trailing tile is not what this is)
                                            dmg = max(1, dmg * RUTHLESS_PIERCE_PCT / 100);
                                        tgt->HP -= dmg;
                                        flagDamageFlash(tgt);
                                        totDmg += dmg;
                                        hits++;
                                        if (tgt->HP <= 0)
                                        {
                                            bountyTot += killEntity(tgt, &d);
                                            slain++;
                                            d.map[tr][tc].entity = NULL;
                                        }
                                        else
                                        {
                                            lastSurvHP = monsterHpStr(d, defender);
                                            if (defender->isBoss)
                                            {
                                                survBoss = defender;
                                                survBossDmg = dmg;
                                            }
                                            if (reach == 0)
                                            {
                                                survPrimary = defender;
                                                survPrimaryDmg = dmg;
                                            }
                                        }
                                    }
                                }
                            }
                            tr += dr;
                            tc += dc;
                        }
                        announceSneakStrike(); // sneakstrike callout sits ABOVE the thrust summary
                        playSound(slain > 0 ? SFX_KILL : (hits > 0 ? SFX_HIT : SFX_DODGE));
                        sameTurnGate(); // hold a prior same-turn dialogue until the player acks it
                        if (hits == 0)
                        {
                            setMessage("your thrust whiffs -- %d foe%s dodged!", dodged, dodged == 1 ? "" : "s");
                        }
                        else if (hits <= 1)
                        {
                            if (slain > 0)
                                setMessage("you run %s through for %d damage -- slain! (+%d gold)",
                                           firstName.c_str(), totDmg, bountyTot);
                            else
                                setMessage("you run %s through for %d damage! it has %s health",
                                           firstName.c_str(), totDmg, lastSurvHP.c_str());
                        }
                        else if (slain > 0)
                        {
                            setMessage("your thrust pierces %d foes for %d damage -- %d slain! (+%d gold)",
                                       hits, totDmg, slain, bountyTot);
                        }
                        else
                        {
                            setMessage("your thrust pierces %d foes for %d damage!", hits, totDmg);
                        }
                        debugLogEvent("MELEE pierce hit %d, slain %d, dodged %d, %d dmg, +%d gold",
                                      hits, slain, dodged, totDmg, bountyTot);
                        // Mike Tyson's Gloves: the thrust's first mark is knocked flying if it
                        // survived. The pierce path never called this at all -- the "gloves don't
                        // work on the boss" report was really "gloves never fire while wielding
                        // a piercing weapon" (pike/halberd), on the boss or anything else.
                        if (survPrimary && !survPrimary->dead)
                            maybeGloveKnockback(&d, survPrimary, survPrimaryDmg);
                        if (survBoss)
                            bossCounterstrike(&d, survBoss, survBossDmg);
                    }
                    // The player struck from (possible) invisibility: every onlooker that can see
                    // them now rolls to spot through Majora's Mask (no-op if unmasked). One call per
                    // attack action covers all three melee modes above. (The sneakstrike callout is
                    // surfaced earlier, ABOVE each branch's damage line.)
                    maskAttackReveal(d);
                }
                else
                { // monster bumping a monster: normally it just waits (the storm giant's
                  // path-crush left with Mjolnir, b106) -- but a FRIENDLY body in its way
                  // is attacked where it stands (Partner Pikachu, batch 107).
                    Monster *bully = (Monster *)toDo.entity;
                    // b324: with the veil refusing the swing above, `ent` here CAN be the
                    // on-grid PLAYER -- a body brushed in the gray. A PC is no Monster:
                    // never read Monster fields off it, just let the bump be a wait.
                    Monster *blocker = (ent && ent != (Entity *)d.player) ? (Monster *)ent : NULL;
                    if (blocker && blocker != bully && blocker->friendly && !blocker->dead
                        && !bully->friendly)
                        monsterStrikesAlly(&d, bully, blocker, playerTurn);
                    // b310 (owner): a BFB is all momentum -- a MOAB blocking its step gets
                    // SHOVED aside rather than stalling it. Push the MOAB one tile further along
                    // the BFB's heading (else to any open neighbour); the BFB rolls into the
                    // vacated cell. Nothing happens if there's nowhere to shove it.
                    else if (blocker && !blocker->dead && bully->artifactKind == AK_BFB
                             && blocker->artifactKind == AK_MOAB)
                    {
                        int hr = (toDo.nextLoc.row > bully->row) - (toDo.nextLoc.row < bully->row);
                        int hc = (toDo.nextLoc.col > bully->col) - (toDo.nextLoc.col < bully->col);
                        int pr = -1, pc = -1;
                        int sr = blocker->row + hr, sc = blocker->col + hc; // straight through first
                        if (sr >= 1 && sr <= MAX_USE_ROW && sc >= 1 && sc <= MAX_USE_COL
                            && d.map[sr][sc].hardness == 0 && !d.map[sr][sc].entity)
                        {
                            pr = sr;
                            pc = sc;
                        }
                        for (int i = blocker->row - 1; i <= blocker->row + 1 && pr < 0; i++)
                            for (int j = blocker->col - 1; j <= blocker->col + 1 && pr < 0; j++)
                            {
                                if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                                    continue;
                                if (i == bully->row && j == bully->col)
                                    continue; // never back onto the BFB itself
                                if (d.map[i][j].hardness != 0 || d.map[i][j].entity)
                                    continue;
                                pr = i;
                                pc = j;
                            }
                        if (pr >= 0)
                        {
                            int oldR = blocker->row, oldC = blocker->col;
                            d.map[oldR][oldC].entity = NULL;
                            blocker->row = pr;
                            blocker->col = pc;
                            d.map[pr][pc].entity = blocker;
                            d.map[bully->row][bully->col].entity = NULL;
                            bully->row = oldR;
                            bully->col = oldC;
                            d.map[oldR][oldC].entity = bully;
                            if (d.player->visible[oldR][oldC].hardness == LIT_HARDNESS
                                || d.player->visible[pr][pc].hardness == LIT_HARDNESS)
                                setMessageColor(COLOR_RED, "The BFB pushed the MOAB out of its way!");
                            debugLogEvent("GUARD BFB shoved a MOAB (%d,%d)->(%d,%d)", oldR, oldC, pr, pc);
                            spikeMonsterEntered(&d, blocker); // b792: shoved onto the spikes still bites
                        }
                    }
                }
            }
            else
            {
                // A pair of coconuts (batch 106 as cavalier's greaves; renamed batch 108):
                // the move-commit is where strides count. A grounded step continuing the
                // same straight line builds the CHARGE; a turn or a wait (zero delta)
                // breaks it. Verbs never reach this branch and break it below via the
                // zero-delta rule on their own re-enqueue... they don't -- they simply
                // never build it, and the spend happens on the landed blow.
                if (toDo.entity == d.player && d.player->flying == 0)
                {
                    int cdr = toDo.nextLoc.row - d.player->row;
                    int cdc = toDo.nextLoc.col - d.player->col;
                    // b809 (owner round-79 #4: "make it so you can't use coconut halves charge
                    // with a shield raised"). A gallop is a body committed forward; a brace is a
                    // body planted behind a wall. You cannot be doing both, so while the stance is
                    // up the strides build nothing -- and any gallop already running dies on the
                    // step (the shield can also be raised standing still, which the postlude's
                    // non-stride rule drops on its own). The refusal speaks ONCE per raise: the
                    // latch clears the moment the shield comes down, so walking a long line behind
                    // a brace is silent after the first line instead of chanting it every pace.
                    bool chargeBarred = d.player->blocking
                                        && itemBlocks(d.player->equipment[OFFHAND_SLOT]);
                    if ((cdr != 0 || cdc != 0) && playerHasEquipped(*d.player, "Coconut halves")
                        && chargeBarred)
                    {
                        if (d.player->chargeSteps >= CHARGE_MIN_STEPS)
                        {
                            setMessagePassive("[the charge is lost]");
                        }
                        d.player->chargeSteps = 0;
                        d.player->chargeDr = cdr; // remember the bearing: dropping the shield and
                        d.player->chargeDc = cdc; // walking on picks the gallop straight back up
                        if (!g_chargeShieldTold)
                        {
                            g_chargeShieldTold = true;
                            setMessageColor(COLOR_YELLOW, "You can't charge behind your shield!");
                            debugLogEvent("CHARGE barred -- shield raised");
                        }
                    }
                    else if ((cdr != 0 || cdc != 0) && playerHasEquipped(*d.player, "Coconut halves"))
                    {
                        g_chargeStride = true; // b258: this action IS the gallop -- the
                                               // postlude's drop-anything-else check passes
                        if (cdr == d.player->chargeDr && cdc == d.player->chargeDc)
                        {
                            d.player->chargeSteps++;
                            if (d.player->chargeSteps == CHARGE_MIN_STEPS)
                            {
                                // b734 (owner round-63 #14): NO SOUND here. This fires every
                                // time the player takes two steps in a line, which is most of
                                // walking, and the cue was going off constantly during plain
                                // movement. The CRASH keeps its sound (SFX_CHARGE) -- that one
                                // marks something happening, not something becoming available.
                                // b809 (owner round-79 #1): ...and for exactly the same reason,
                                // NO FEED LINE either. b734's argument was about how often this
                                // fires, and the text fired on the same schedule as the sound:
                                // it trumped whatever the player had not read yet (costing a
                                // "(press a key)" hold), and, unread, it joined the next monster
                                // -phase box and made every one of them a line taller. The
                                // sidebar row says the gallop is up and now stands there
                                // permanently while the gloves are worn -- that IS the tell.
                                debugLogEvent("CHARGE up (%d strides, bearing %d,%d)",
                                              d.player->chargeSteps, d.player->chargeDr,
                                              d.player->chargeDc);
                            }
                        }
                        else
                        {
                            d.player->chargeSteps = 1;
                            d.player->chargeDr = cdr;
                            d.player->chargeDc = cdc;
                        }
                    }
                    else
                        d.player->chargeSteps = 0;
                }
                // b323: a shoulder-riding partner (friendly, player airborne) must never be
                // written onto the entity grid -- his coordinates are the FLIER's, and the
                // grid cell under them belongs to whatever actually stands there.
                bool shoulderRide = toDo.entity != d.player
                                    && ((Monster *) toDo.entity)->friendly && d.player->flying > 0;
                if (shoulderRide)
                {
                    if (d.map[toDo.entity->row][toDo.entity->col].entity == toDo.entity)
                        d.map[toDo.entity->row][toDo.entity->col].entity = NULL;
                }
                else
                {
                int fromR = toDo.entity->row, fromC = toDo.entity->col; // batch 112: the spike trail plants behind
                d.map[toDo.entity->row][toDo.entity->col].entity = NULL;
                // Batch 126: the player stepping into his partner SWAPS them -- the ally slides
                // into the tile the player just left (the map cell was cleared just above).
                if (playerSwapAlly)
                {
                    Monster *ally = (Monster *)d.map[toDo.nextLoc.row][toDo.nextLoc.col].entity;
                    if (ally)
                    {
                        ally->row = fromR;
                        ally->col = fromC;
                        d.map[fromR][fromC].entity = ally;
                    }
                }
                toDo.entity->row = toDo.nextLoc.row;
                toDo.entity->col = toDo.nextLoc.col;
                d.map[toDo.nextLoc.row][toDo.nextLoc.col].entity = toDo.entity;
                // Remember a monster's freshly-walked cell so the wander AI sweeps new ground.
                if (toDo.entity != d.player)
                {
                    pushMonsterTrail((Monster *)toDo.entity, toDo.entity->row, toDo.entity->col);
                    // Batch 112 (Spikeweed Shoes): whatever it just stepped onto bites back.
                    spikeMonsterEntered(&d, (Monster *)toDo.entity);
                    // b382: the heavy crossbow's OVERWATCH -- a set bolt answers the step
                    // the moment it lands in the watched lane (the spikes above may already
                    // have killed the mover; overwatchTryFire checks dead itself).
                    overwatchTryFire(&d, (Monster *)toDo.entity);
                    // b724 (owner round-63 #1): a wanderer just strolled UNDER the flying disc.
                    // The airborne player is off the entity grid, so this is legal and common
                    // (calculateNextCell has every non-bloon simply wander while you fly) -- but
                    // it is also the setup for the cloak's whole offensive move, the '5' hover
                    // strike, and it happened in total silence. Say it once, on arrival; the
                    // reversed '@' and the sidebar's BELOW line carry it from there.
                    if (bodyBeneathFlier(d) == (Monster *) toDo.entity)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_CYAN, "%s wanders in directly beneath you.",
                                        cleanName(((Monster *) toDo.entity)->name).c_str());
                        debugLogEvent("FLIGHT %s stepped under the disc at (%d,%d)",
                                      cleanName(((Monster *) toDo.entity)->name).c_str(),
                                      toDo.entity->row, toDo.entity->col);
                    }
                    // b590 (owner round-46 #5): a smart foe that steps from INSIDE your braced
                    // shield's arc to a still-adjacent tile OUTSIDE it just circled your guard --
                    // name the footwork (the b74 shield-flank AI) so the duel of facing reads.
                    Monster *flankMon = (Monster *)toDo.entity;
                    if (!flankMon->dead && (flankMon->traits & INTELLIGENCE) && d.player->blocking
                        && max(abs(flankMon->row - d.player->row), abs(flankMon->col - d.player->col)) == 1
                        && max(abs(monPreR - d.player->row), abs(monPreC - d.player->col)) == 1
                        && attackerInBlockArc(*d.player, monPreR, monPreC)
                        && !attackerInBlockArc(*d.player, flankMon->row, flankMon->col)
                        && d.player->visible[flankMon->row][flankMon->col].hardness == LIT_HARDNESS)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_YELLOW, "%s sidestepped around your shield!",
                                        cleanName(flankMon->name).c_str());
                        debugLogEvent("SHIELD %s circled the braced guard", cleanName(flankMon->name).c_str());
                    }
                }
                else
                {
                    // Batch 126: remember the tile just vacated so Pikachu heels directly behind.
                    // On a swap the ally is already tucked there, so leave the wake unset.
                    d.player->prevRow = playerSwapAlly ? -1 : fromR;
                    d.player->prevCol = playerSwapAlly ? -1 : fromC;
                    spikePlayerMoved(&d, fromR, fromC);
                    // b328 (owner): treading a fresh bloodstain feeds the Kappala as if
                    // the kill had fallen at your feet -- the stain is spent on the sip.
                    if (playerHasEquipped(*d.player, "The Kappala"))
                    {
                        for (int si = 0; si < KAPPALA_STAIN_MAX; si++)
                        {
                            if (d.stainTurns[si] > 0 && d.stainRow[si] == d.player->row
                                && d.stainCol[si] == d.player->col)
                            {
                                d.stainTurns[si] = 0;
                                kappalaDrink(&d);
                                debugLogEvent("KAPPALA drank a bloodstain at (%d,%d)",
                                              d.player->row, d.player->col);
                                break; // one stain per tile; the proc line voices the drink
                            }
                        }
                    }
                }
                } // b323: end of the !shoulderRide grid-write branch
            }
            if (toDo.entity == d.player)
            {
                playerTurn++; // a player action has resolved; monsters may strike again
                d.totalPlayerTurns++; // the floor re-roll away-clock ticks on player actions only
                updateChimeBlip(d); // b505: reping the chime radar on the CHIME_UPDATE_TURNS cadence
                tickEvilFields(&d); // b496: sloshed super-evil-soup patches burn what stands in them, then fade
                tickRamenFields(&d); // b645: the Buldak's spilled ramen cooks the player and feeds the pot
                metaKnightTick(&d);  // b645/b647: the barrage and its knives fly on the wall clock, not the queue -- but a
                                     // player action is a good moment to settle whatever is mid-air
                // b809: the shield refusal is owed again once the brace comes down.
                if (!d.player->blocking) { g_chargeShieldTold = false; }
                // Batch 258 (owner): the charge is the GALLOP. Any action that was not the
                // next straight stride -- a wait, a verb, an off-line swing -- drops it on
                // the spot (the in-line blow spends it in applyPlayerAttackMods before this
                // runs; a whiffed lunge loses the momentum too). b241's off-line-swings-
                // keep-it rule is retired: momentum you stop using is gone.
                if (d.player->chargeSteps > 0 && !g_chargeStride)
                {
                    if (d.player->chargeSteps >= CHARGE_MIN_STEPS)
                    {
                        setMessagePassive("[the charge is lost]");
                        debugLogEvent("CHARGE dropped (non-stride action)");
                    }
                    d.player->chargeSteps = 0;
                }
                g_chargeStride = false;
                // b336 (the coiled serpent, on the b259 stand-your-ground machinery): an
                // action that neither moved you nor swung COILS the ring; a step drops the
                // coil. The strike itself spends it (applyPlayerAttackMods), and never
                // re-arms here because its action kind reads as a swing.
                // b573 (owner round-45 #25): the boots of the unmoved count consecutive stood-still
                // actions -- a step resets it, standing (waiting or fighting in place) grows it. At
                // >1 the aim sharpens (playerAccuracy). Reads the same pos-delta as the coil below.
                if (d.player->row != pRowPre || d.player->col != pColPre)
                    d.player->stillTurns = 0;
                else if (d.player->stillTurns < 1000000)
                    d.player->stillTurns++;
                // b777 (owner round-71 #5): THE MISTWALK. Burn one action off a standing haze first,
                // THEN look for a fresh break -- otherwise the very step that arms it also spends a
                // turn of it. The break: this action moved the player, and some live hostile that had
                // them in reach at the tile they left does not have them at the tile they reached.
                // Read off the monsters' PRE-monster-phase positions, which is exactly where they
                // stood while the player was still in contact, so "it had you and now it doesn't" is
                // measured against the board the player actually walked away from.
                if (d.player->mistHaze > 0) { d.player->mistHaze--; }
                // b794 (owner round-76): the re-arm cooldown ticks alongside the haze itself.
                if (d.player->mistSpentCd > 0) { d.player->mistSpentCd--; }
                // crown_ascent_v2: the threshold's counterclockwise rite reads every player
                // step against the border ring; the climb's own upkeep (bespoke hazard
                // fields etc.) ticks beside the other per-action systems.
                if (d.ascentPhase == ASCENT_THRESHOLD)
                    ascentThresholdWalkTick(&d, pRowPre, pColPre);
                else if (d.ascentPhase == ASCENT_CLIMB)
                    ascentTurnTick(&d);
                if ((d.player->row != pRowPre || d.player->col != pColPre)
                    && playerHasEquipped(*d.player, "Mistwalker's mantle"))
                {
                    for (int i = 0; i < d.numMons; i++)
                    {
                        const Monster &mw = d.monsters[i];
                        if (mw.dead || mw.friendly) { continue; }
                        bool had = max(abs(mw.row - pRowPre), abs(mw.col - pColPre)) <= 1;
                        bool has = max(abs(mw.row - d.player->row), abs(mw.col - d.player->col)) <= 1;
                        if (!had || has) { continue; }
                        // b794 (owner round-76): the KITING hole -- "every step backwards refreshes
                        // a free dodge", so anyone faster than their foe ate no blows at all. A
                        // SPENT haze now costs MIST_REARM_ACTIONS of the player's actions before
                        // contact-breaking arms again: the kiter eats every second exchange
                        // instead of none. Maintaining an UNSPENT haze is still free.
                        if (d.player->mistSpentCd > 0)
                        {
                            setMessagePassive("[the hem hangs heavy -- the mist is not ready to gather again]");
                            debugLogEvent("MISTWALK re-arm refused (%d actions of cooldown left)",
                                          d.player->mistSpentCd);
                            break;
                        }
                        d.player->mistHaze = MIST_HAZE_TURNS;
                        setMessagePassive("[the mantle's hem goes to haze -- you leave an outline behind]");
                        debugLogEvent("MISTWALK armed: broke contact with %s ((%d,%d)->(%d,%d))",
                                      cleanName(mw.name).c_str(), pRowPre, pColPre,
                                      d.player->row, d.player->col);
                        break;
                    }
                }
                // b574 (owner round-45 #26): the stomping boots -- a STRIDE (the action moved you)
                // counts toward the next STOMP; every STOMP_STRIDE_INTERVAL strides the landing
                // cracks the ground, freezing + routing every rabble within STOMP_RADIUS at once
                // (folds the thunderclap rod + bronze warhorn). Crowned/sworn/dead unmoved.
                if ((d.player->row != pRowPre || d.player->col != pColPre)
                    && playerHasEquipped(*d.player, "Stomping boots"))
                {
                    if (++d.player->stompStride >= STOMP_STRIDE_INTERVAL)
                    {
                        d.player->stompStride = 0;
                        int stomped = 0;
                        for (int i = 0; i < d.numMons; i++)
                        {
                            Monster &m = d.monsters[i];
                            if (m.dead || m.isBoss || m.artifactKind != AK_NONE || m.isShade || m.friendly)
                                continue;
                            if (max(abs(m.row - d.player->row), abs(m.col - d.player->col)) > STOMP_RADIUS)
                                continue;
                            m.frozen += STOMP_STUN_ACTIONS;
                            staggerMonster(&m, ROD_STAGGER, "Stomping boots");
                            m.fearTurns = STOMP_FEAR_TURNS;
                            m.aware = true;
                            stomped++;
                        }
                        if (stomped > 0)
                        {
                            playSound(SFX_NOTICE);
                            sameTurnGate();
                            setMessageColor(COLOR_YELLOW, "your boots STOMP -- the ground cracks and %d foe%s reel%s back!",
                                            stomped, stomped == 1 ? "" : "s", stomped == 1 ? "s" : "");
                            debugLogEvent("STOMP boots crushed %d adjacent foe(s)", stomped);
                        }
                    }
                }
                // b577 (owner round-45 #7): the skirmisher's greaves' MOMENTUM. A STEP taken while a
                // foe is aware within SKIRMISH_COMBAT_RANGE adds a stack (cap SKIRMISH_STACK_MAX); a
                // turn the player does NOT move sheds one. Each stack quickens both arms + adds melee
                // damage, so resettle the speed when the count changes.
                // b784: the SEEN ledger's single marking funnel -- anything in hand or on the
                // back this action has been seen (the shop's unseen-ware preview keys off it).
                // One sweep per player action beats chasing every pickup/equip site (the b768
                // some-paths-not-siblings class); the inspect pages mark on their own.
                for (int si = 0; si < d.player->itemCt; si++)
                    markTemplateSeen(&d, d.player->inventory[si]);
                for (int si = 0; si < EQUIP_SLOTS; si++)
                    if (d.player->equipment[si].type != NONE)
                        markTemplateSeen(&d, d.player->equipment[si]);
                if (playerHasEquipped(*d.player, "Skirmisher's greaves"))
                {
                    int before = d.player->skirmishStacks;
                    // b783 (owner round-75): momentum is a FIGHT's property, not the player's --
                    // when no living foe is even in sight (the room is won), every stack vanishes
                    // at once instead of bleeding off one wait at a time.
                    bool foeSeen = false;
                    for (int mi = 0; mi < d.numMons && !foeSeen; mi++)
                    {
                        Monster &m = d.monsters[mi];
                        if (!m.dead && !m.friendly && playerSeesMonster(d, m))
                            foeSeen = true;
                    }
                    bool moved = (d.player->row != pRowPre || d.player->col != pColPre);
                    if (!foeSeen)
                        d.player->skirmishStacks = 0;
                    else if (moved)
                    {
                        bool inFight = false;
                        for (int mi = 0; mi < d.numMons && !inFight; mi++)
                        {
                            Monster &m = d.monsters[mi];
                            if (m.dead || m.friendly || !m.aware) { continue; }
                            if (max(abs(m.row - d.player->row), abs(m.col - d.player->col)) <= SKIRMISH_COMBAT_RANGE)
                                inFight = true;
                        }
                        if (inFight && d.player->skirmishStacks < SKIRMISH_STACK_MAX)
                            d.player->skirmishStacks++;
                    }
                    else if (d.player->skirmishStacks > 0)
                        d.player->skirmishStacks--;
                    if (d.player->skirmishStacks != before)
                        recomputePlayerSpeed(d.player);
                }
                // b750 (owner round-65): Sonic's Blue High-Tops MOMENTUM. Every SONIC_STEPS_PER_STACK
                // strides along ONE unbroken line is +1 to all three paces; any turn-consuming action
                // that is not a stride sheds one, down to the player's ordinary speed. Batch 63's pin
                // is gone -- this is a thing the player builds, not a number handed to them.
                // A TURN keeps the stacks but restarts the two-stride count: a corner is not a stop,
                // and a dungeon with corners in it must not make the boots unusable. Only standing
                // still, swinging, shooting or rummaging actually costs a point.
                applySonicMomentum(d, pRowPre, pColPre);
                if (d.player->row != pRowPre || d.player->col != pColPre)
                {
                    d.player->serpentCoil = false;
                }
                else if (!d.player->serpentCoil
                         && g_playerActionKind != ACT_MELEE && g_playerActionKind != ACT_RANGED
                         && g_playerActionKind != ACT_OFFHAND
                         && playerHasEquipped(*d.player, "Ring of the coiled serpent"))
                {
                    d.player->serpentCoil = true;
                    setMessagePassive("[the serpent coils]");
                    debugLogEvent("SERPENT coiled");
                }
                // b382: an OVERWATCH set holds only through stillness -- a held rest keeps
                // the lane watched (so does the arming beat itself, latched below); any
                // step or weapon-work lowers the crossbow.
                if (d.player->overwatchArmed && !g_overwatchSetThisAction
                    && (d.player->row != pRowPre || d.player->col != pColPre
                        || g_playerActionKind != ACT_MOVE))
                {
                    d.player->overwatchArmed = false;
                    setMessagePassive("[you lower the crossbow]");
                    debugLogEvent("OVERWATCH dropped (moved or worked the arms)");
                }
                g_overwatchSetThisAction = false;
                // Batch 261: the doppelganger's gilding fades one notch per player action --
                // hits on it re-stack faster than this bleeds, so leaving it be is the cure.
                if (d.player->goldWarp > 0)
                {
                    d.player->goldWarp--;
                    if (d.player->goldWarp == 0)
                    {
                        setMessagePassive("[the gold drains from your eyes -- the floor is honest again]");
                    }
                }
                // Restless spirits: once the floor is CLEARED, linger past its post-clear grace
                // and the dead begin to rise as shades -- one per RESTLESS_SHADE_EVERY actions,
                // out of sight. Anchored to the clear (clearedAtAction, set below), not entry, so
                // the timing no longer depends on how many actions clearing took (which scaled
                // with the player's light -- the too-early-early / too-late-late bug) and so
                // post-clear HP farming (ring of vigor + wait) is pressured on every floor alike.
                // No shades while real monsters still live. The warning fires exactly once.
                {
                    int dep = d.player->depth;
                    bool clearRising = false; // b815: did the post-clear clock already send one?
                    // b803 (owner round-77 #4): the climb's dead rise on their own, faster clock
                    // -- the layer's grace is a single action and they come at twice the
                    // descent's cadence. b815: the loiter watch below rides the same beat, so
                    // both readings come from one place rather than two copies of the ternary.
                    bool climb = d.ascentPhase == ASCENT_CLIMB;
                    int every = climb ? ASC_SHADE_EVERY : RESTLESS_SHADE_EVERY;
                    if (dep >= 1)
                    {
                        d.floorActions[dep]++; // runs continuously, so the clear-anchor is meaningful
                        if (d.restlessThreshold[dep] > 0 && d.clearedAtAction[dep] >= 0)
                        {
                            int sinceClear = d.floorActions[dep] - d.clearedAtAction[dep];
                            if (sinceClear == d.restlessThreshold[dep])
                            {
                                sameTurnGate();
                                setMessageColor(COLOR_MAGENTA, climb
                                    ? "the layer's dead are already stirring -- this place will not let you rest. CLIMB."
                                    : "the fallen spirits of your foes grow restless... best leave sooner than later");
                                playSound(SFX_HURT);
                                debugLogEvent("SHADE restless grace elapsed at depth %d (%d actions since clear%s)",
                                              dep, sinceClear, climb ? ", climb" : "");
                            }
                            else if (sinceClear > d.restlessThreshold[dep]
                                     && (sinceClear - d.restlessThreshold[dep]) % every == 0)
                            {
                                raiseShade(&d);
                                clearRising = true;
                            }
                        }
                        // b815 (owner round-79 #5, the owner's own prescription): THE LOITER
                        // WATCH. The clock above is anchored to the floor's CLEAR, which means a
                        // player who camps with monsters still alive -- behind Majora's Mask, in
                        // a corridor, anywhere the waiting happens to be safe -- was never
                        // pressured at all. That is the whole ring-of-vigor wait-spam heal, and
                        // it is not really about the ring: standing still was free. So the dead
                        // answer the LOITERING too. Settle somewhere, stay inside LOITER_RADIUS
                        // of it for LOITER_ACTIONS actions, and they start rising on the same
                        // cadence; walk out of that circle and they quiet. A few steps is the
                        // whole price, which is the point -- the answer is to move on.
                        // b819 (owner round-80 #2): ...but NOT while there is a fight on. Round
                        // 79 shipped this watch with "it ticks in FIGHTS too" on its own WATCH
                        // list and the owner met it in play: holding a doorway for forty actions
                        // stirred the dead, which prices exactly the play the doorway is for.
                        // The whole watch freezes -- no count, no anchor move, no raise -- so a
                        // long fight neither advances the clock nor resets progress made before
                        // it. It resumes on the first action with nothing aware and in sight.
                        PC *pc = d.player;
                        bool fighting = playerInAFight(d);
                        int away = max(abs(pc->row - pc->loiterRow), abs(pc->col - pc->loiterCol));
                        if (fighting)
                        { /* the watch sleeps: standing your ground is not loitering */ }
                        else if (away > LOITER_RADIUS)
                        { // left the circle: re-anchor here, and say so if they had stirred
                            if (pc->loiterRoused)
                            {
                                sameTurnGate();
                                setMessageColor(COLOR_MAGENTA,
                                                "the spirits of your foes quiet.");
                                debugLogEvent("LOITER broken at depth %d after %d actions",
                                              dep, pc->loiterActions);
                            }
                            pc->loiterRow = pc->row;
                            pc->loiterCol = pc->col;
                            pc->loiterActions = 0;
                            pc->loiterRoused = false;
                        }
                        else
                        {
                            pc->loiterActions++;
                            if (pc->loiterActions == LOITER_ACTIONS)
                            {
                                pc->loiterRoused = true;
                                sameTurnGate();
                                // The SAME line the post-clear grace uses (owner: "same 'spirit
                                // of foes grows restless' message") -- one warning, one meaning.
                                setMessageColor(COLOR_MAGENTA, climb
                                    ? "the layer's dead are already stirring -- this place will not let you rest. CLIMB."
                                    : "the fallen spirits of your foes grow restless... best leave sooner than later");
                                playSound(SFX_HURT);
                                debugLogEvent("LOITER roused at depth %d (%d actions within %d tiles of %d,%d)",
                                              dep, pc->loiterActions, LOITER_RADIUS,
                                              pc->loiterRow, pc->loiterCol);
                            }
                            // Never double-raise: if the post-clear clock is already sending
                            // them, the loiter watch rides along silently on the same beat.
                            else if (pc->loiterRoused && !clearRising
                                     && (pc->loiterActions - LOITER_ACTIONS) % every == 0)
                            {
                                raiseShade(&d);
                                debugLogEvent("LOITER raised a shade at depth %d (%d actions in place)",
                                              dep, pc->loiterActions);
                            }
                        }
                    }
                }
                // The Kappala's blood-rage: surface the proc message once per turn, then tick the
                // countdown. Skip the tick on the turn a kill (re)kindled it (kappalaTurns differs
                // from the pre-action value) so the player gets the full KAPPALA_BUFF_TURNS afterward.
                if (d.player->kappalaProc)
                {
                    d.player->kappalaProc = false;
                    playSound(SFX_HEAL);
                    setMessageColor(COLOR_RED, "The Kappala drinks the blood of your foe and gives you strength...");
                    if (d.player->kappalaCleanse)
                    { // overheal cleanse (batch 59): the surplus blood burned the venom out
                        d.player->kappalaCleanse = false;
                        sameTurnGate();
                        setMessageColor(COLOR_GREEN, "the boiling surplus burns the venom from your veins!");
                    }
                }
                // b328: a kill spilled out of reach this turn -- voice the waste once (the
                // stain it left reads RED on the floor for KAPPALA_STAIN_TURNS actions).
                if (d.player->kappalaFarProc)
                {
                    d.player->kappalaFarProc = false;
                    sameTurnGate();
                    setMessageColor(COLOR_RED, "Its blood is too far away to feed the Kappala...");
                }
                else if (d.player->kappalaTurns > 0 && d.player->kappalaTurns == kappalaPre)
                {
                    d.player->kappalaTurns--;
                    if (d.player->kappalaTurns == 0)
                        d.player->kappalaStacks = 0; // the blood-rage expired -- drop every stacked buff
                }
                // Rent armor knits back together one point per action (sidebar ARMOR RENT
                // line tracks it; see maybeCorrodeArmor).
                if (d.player->armorShred > 0)
                    d.player->armorShred--;
                // b365: Wukong's blessing burns down; only once it's out does the gold cool.
                if (d.player->wukongTurns > 0)
                {
                    d.player->wukongTurns--;
                    if (d.player->wukongTurns == 0)
                    {
                        sameTurnGate();
                        setMessage("the furnace-light fades from your chainmail -- the gold begins to cool.");
                    }
                }
                else if (d.player->wukongCooldown > 0)
                {
                    d.player->wukongCooldown--;
                }
                // Chug Jug overheal decays (batch 47): the borrowed HP above the ceiling
                // burns off, settling at exactly maxHP -- the jug buys a WINDOW of excess,
                // not a permanent second health bar. b362 (owner): the burn slows to
                // CHUG_OVERHEAL_DECAY (1) every CHUG_OVERHEAL_DECAY_EVERY (2) player actions
                // -- a long loan now, which is why b360 sealed every heal against it.
                if (d.player->HP > d.player->maxHP
                    && d.totalPlayerTurns % CHUG_OVERHEAL_DECAY_EVERY == 0)
                {
                    d.player->HP -= CHUG_OVERHEAL_DECAY;
                    if (d.player->HP <= d.player->maxHP)
                    {
                        d.player->HP = d.player->maxHP;
                        d.player->burstingChugJug = false;
                        setMessage("the last of the chug juice burns off -- your body feels like your own again.");
                    }
                }
                // A worn ring of vigor knits flesh between fights: +1 HP every ATTR-base
                // player actions -- quiet, slow, and never while venom holds the wound open.
                // b587 (owner round-46 #2): the rings STACK -- two of them double the trickle
                // (+1 HP each, ticking on the fastest ring's interval).
                if (d.player->HP < d.player->maxHP && d.player->poisonTurns == 0)
                {
                    int vigorRings = 0, interval = 0;
                    for (int ri = RING_SLOT_FIRST; ri <= RING_SLOT_LAST; ri++)
                    {
                        const Item &rg = d.player->equipment[ri];
                        if (rg.type == NONE || !itemRegenerates(rg))
                            continue;
                        vigorRings++;
                        int thisInterval = max(2, rg.special.get_base());
                        if (interval == 0 || thisInterval < interval)
                            interval = thisInterval;
                    }
                    // b812's per-floor allowance is REVERTED (b815): the owner's answer to the
                    // wait-spam heal is to make LOITERING cost something, not to cap the item --
                    // see the loiter watch below, which prices standing still for every heal in
                    // the game at once instead of singling this one out.
                    if (vigorRings > 0 && d.totalPlayerTurns % interval == 0)
                    {
                        d.player->HP += vigorRings;
                        if (d.player->HP > d.player->maxHP)
                            d.player->HP = d.player->maxHP;
                    }
                }
                // Venom tick: the poison bites at the end of every player action. Quiet by
                // design -- the red flash + sidebar POISONED line carry the signal without a
                // message (and a keypress gate) every single turn. Eating any food cures it.
                if (d.player->poisonTurns > 0)
                {
                    d.player->poisonTurns--;
                    d.player->HP -= VENOM_DMG;
                    flagDamageFlash(d.player);
                    debugLogEvent("VENOM tick -%d -> %d/%d HP (%d turns left)",
                                  VENOM_DMG, d.player->HP, d.player->maxHP, d.player->poisonTurns);
                    if (d.player->HP <= 0)
                    {
                        playSound(SFX_DEATH);
                        debugLogEvent("DEATH player succumbed to venom at depth %d (kills %d)",
                                      d.player->depth, d.player->kills);
                        playerDeath(d, "The venom claims you. You die twitching in the dark.");
                        return;
                    }
                    if (d.player->poisonTurns == 0)
                        setMessageColor(COLOR_GREEN, "the venom finally works its way out of your system.");
                }
                // b324: the One Ring drinks while the veil is up -- ONE_RING_VEIL_DRAIN HP
                // per player action, quiet like the venom tick (the sidebar VEILED line and
                // the gray world carry the signal). It CAN finish the wearer: the Ring does
                // not care whose hand it rides to Mordor on.
                if (d.player->ringVeil)
                {
                    d.player->HP -= ONE_RING_VEIL_DRAIN;
                    if (d.player->HP <= 0)
                    {
                        playSound(SFX_DEATH);
                        debugLogEvent("DEATH the Ring drank the player dry at depth %d (kills %d)",
                                      d.player->depth, d.player->kills);
                        playerDeath(d, "The Ring takes the last of you. You fade forever -- a new shadow in Sauron's train.");
                        return;
                    }
                }
                // Batch 171: a Buldak bloodied by this very action dumps the pot NOW, as a
                // reaction -- waiting for its own action let a fast player burst through the
                // whole second half of its HP without ever seeing the dump (owner playtest).
                buldakDumpReactionCheck(&d);
                // Smoke and haste burn down once per player action.
                if (d.player->hornCooldown > 0)
                    d.player->hornCooldown--; // the warhorn's breath returns one action at a time
                if (d.player->frozenHeartTurns > 0)
                    d.player->frozenHeartTurns--; // b558: the jar's floor-freeze lasts N PLAYER actions
                // b467 (owner round-35): the rod/net/censer NO LONGER tick down here -- they
                // recharge on LANDED HITS in applyPlayerAttackMods, so you can't camp an empty
                // room to rewind them. (The horn keeps its idle rewind -- it's a panic tool,
                // wanted mid-flight.)
                if (d.player->cloakCooldown > 0)
                {
                    d.player->cloakCooldown--; // the collapse lockout burns down (b323)
                    if (d.player->cloakCooldown == 0)
                    {
                        d.player->flightMeter = LEVITATION_RANGE; // it returns AT FULL (owner)
                        d.player->flightRegen = 0;
                        if (playerHasEquipped(*d.player, "The Cloak of Levitation"))
                        {
                            setMessagePassive("[the cloak stirs -- its wind is back in full]");
                        }
                    }
                }
                else if (d.player->flying == 0 && d.player->flightMeter < LEVITATION_RANGE
                         && playerHasEquipped(*d.player, "The Cloak of Levitation"))
                { // b323: grounded rest -- one breath back per CLOAK_METER_REGEN_ACTIONS actions
                    if (++d.player->flightRegen >= CLOAK_METER_REGEN_ACTIONS)
                    {
                        d.player->flightRegen = 0;
                        d.player->flightMeter++;
                    }
                }
                if (d.player->evadePrimeLeft > 0 && --d.player->evadePrimeLeft == 0)
                    d.player->evadePrimeMon = NULL; // the dodge's opening closes (batch 187)
                if (d.player->lightCooldown > 0)
                    d.player->lightCooldown--; // a held light's trick (batch 55) rewinds the same way
                // Concealment (ghostflame pinch / smoke bomb) burns down one action at a time --
                // but NOT the action that lit it. The candle/bomb are applied inside this very
                // takePlayerInput, so ticking here would eat the first unseen turn to the input
                // itself (owner). Guard on smokePre: only tick if concealment was already running
                // before the action, exactly as kappalaPre guards the blood-rage above.
                if (d.player->smokeTurns > 0 && d.player->smokeTurns == smokePre
                    && --d.player->smokeTurns == 0)
                    setMessage("the smoke thins away -- you are visible again.");
                if (d.player->hasteTurns > 0 && --d.player->hasteTurns == 0)
                    setMessage("the draught's swiftness fades from your legs.");
                // (b794: the harrier's spool driver lives at the PRICING seam below, beside the
                // strafe -- resetting it here would run before the shot's cost is computed and
                // the spooled shot would be priced slow, which is the whole buff undone.)
                if (d.player->stoneTurns > 0 && --d.player->stoneTurns == 0)
                    setMessage("the stone sloughs from your skin."); // b210
                if (d.player->quickTurns > 0 && --d.player->quickTurns == 0)
                    setMessage("the quicksilver settles -- your feet are your own again."); // b210
                // b564 (owner round-45 #27): the reaper's-shroud invisibility burns down one
                // action at a time -- but NOT the kill-action that lit it (guarded on reaperPre,
                // exactly like the smoke tick above). A landed blow ends it early via applyMaskSneak.
                if (d.player->reaperTurns > 0 && d.player->reaperTurns == reaperPre
                    && --d.player->reaperTurns == 0)
                    setMessage("the reaper's shroud lets you go -- you are seen again.");
                // b702 (owner round-58 #2): a bar of light burns down one player action at a
                // time. It used to SAY when it went out -- a line the player had been standing
                // behind must not stop holding silently -- but b748 hung the bar off the bullseye
                // lantern's belt hook, where walking re-lays it every step: the old notice fired
                // on every stride the player stopped moving and read as a malfunction. The line
                // is drawn on the map, so its absence is already visible.
                if (d.beamWardTurns > 0 && --d.beamWardTurns == 0)
                {
                    d.beamWardCt = 0;
                }
                // b756: the lidless eye's scorched lane burns down on the player's clock, and cooks
                // whatever is still standing in it. Beside the ward tick because it is the same
                // shape of thing: a short-lived claim on a set of floor tiles.
                if (d.eyeLaneTurns > 0)
                {
                    // Only the EYE's lane burns. The wraith borrows the same arrays for its smear
                    // (one guardian per floor, so they never collide) and a smear does not cook.
                    bool laneBurns = false;
                    for (int gi = 0; gi < d.numMons && !laneBurns; gi++)
                    {
                        if (!d.monsters[gi].dead && d.monsters[gi].artifactKind == AK_TORCH)
                        {
                            laneBurns = true;
                        }
                    }
                    if (--d.eyeLaneTurns <= 0)
                    {
                        d.eyeLaneCt = 0;
                    }
                    else if (laneBurns)
                    {
                        for (int li = 0; li < d.eyeLaneCt; li++)
                        {
                            if (d.eyeLaneR[li] == d.player->row && d.eyeLaneC[li] == d.player->col)
                            {
                                d.player->HP -= TORCH_GUARD_BURN_DMG;
                                flagDamageFlash(d.player);
                                setMessagePassive("[the scorched stone still burns -- %d damage]",
                                                  TORCH_GUARD_BURN_DMG);
                                debugLogEvent("GUARD eye scorch -%d -> %d/%d HP", TORCH_GUARD_BURN_DMG,
                                              d.player->HP, d.player->maxHP);
                                if (d.player->HP <= 0)
                                {
                                    playSound(SFX_DEATH);
                                    playerDeath(d, "You bled out on stone the lidless eye had left burning.");
                                    return;
                                }
                                break;
                            }
                        }
                    }
                }
                // b748: and the belted light does its standing work -- the glow through stone, the
                // shadowless uncovering, the hood's trailing bar. AFTER the ward tick above, so a
                // fresh trail is never docked the action that laid it.
                applyLightPassives(&d);
                applyLibraryPassives(&d); // b755: the ring's standing verbs tick on the same beat
                applyFiendPools(&d);      // b757: ...and the blood fiend's snowball is spatial
                // b758: what the ronin shade reads off you. Recorded at the END of the postlude, so
                // "your last action" means the one that just finished, not the one being priced.
                d.player->lastActionKind = g_playerActionKind;
                // (b710: b696's Gatito settle is retired with the primary-weapon opener it was
                // invented to slow down -- the stab is a spent action now, which is its own
                // patience. PC::gatitoOpenerCd stays a live, saved, always-zero field so the
                // vz/v59 save format survives the correction.)
                // b566 (owner round-45 #34): a retiarius's net roots its catch for a fixed number
                // of the PLAYER's actions -- tick EVERY netted foe down together here, so a pair
                // caught by one net comes free on the same action (freed "simultaneously").
                {
                    int freedByNet = 0;
                    for (int mi = 0; mi < d.numMons; mi++)
                    {
                        Monster &nm = d.monsters[mi];
                        if (nm.dead || nm.nettedTurns <= 0) { continue; }
                        if (--nm.nettedTurns == 0) { freedByNet++; nm.netStagger = false; } // b599: re-arm the stagger for the next net
                    }
                    if (freedByNet > 0)
                        setMessage(freedByNet > 1 ? "the net's cords go slack -- the tangled foes tear loose!"
                                                  : "the net's cords go slack -- the tangled foe tears loose!");
                }
                // XXL Hotpot special meal (batch 107/146) burns down the same way.
                if (d.player->potBuffTurns > 0 && --d.player->potBuffTurns == 0)
                {
                    if (d.player->potBuffKind & 4) // SWIFTNESS was up -- resettle speed
                        recomputePlayerSpeed(d.player);
                    d.player->potBuffKind = 0;
                    d.player->potBuffPct = 0;
                    setMessage("the hotpot's warmth fades from your limbs.");
                }
                // b580 (owner round-45 #30): Pikachu's chef's-special surge burns down too.
                if (d.player->pikaBuffTurns > 0 && --d.player->pikaBuffTurns == 0)
                    setMessage("the chef's special fades from Pikachu's cheeks.");
                // Nell's CO POWER (batch 109) burns down and lets every stat settle.
                if (d.player->coActive > 0 && --d.player->coActive == 0)
                {
                    recomputePlayerSpeed(d.player);
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "your CO power fades -- the meter starts again from empty.");
                    debugLogEvent("COPOWER expired");
                }
                // Shield-bubble armor (batch 109; toggle rework batch 111): a popped bubble
                // reboots (LOWERED) when the stars clear; an intact-but-dented one regrows
                // after a calm spell -- but ONLY while lowered. Shieldstun eases one notch
                // per player action, so the lock covers exactly the action after each hit.
                if (playerHasEquipped(*d.player, "Shield-bubble armor"))
                {
                    if (d.player->bubbleLock > 0)
                        d.player->bubbleLock--;
                    if (d.player->bubbleDown > 0)
                    {
                        if (--d.player->bubbleDown == 0)
                        {
                            d.player->bubbleHP = SHIELD_BUBBLE_MAX;
                            d.player->bubbleCalm = 0;
                            d.player->bubbleUp = 0; // it reforms at your hip, not in the air
                            sameTurnGate();
                            setMessageColor(COLOR_CYAN, "your shield-bubble hums back to life at full strength.");
                            debugLogEvent("BUBBLE rebooted at %d", SHIELD_BUBBLE_MAX);
                        }
                    }
                    else if (d.player->bubbleUp)
                    {
                        // Owner (SSBU): a raised shield bleeds down while held. A turn it CAUGHT a
                        // blow already shed HP through bubbleAbsorb, so the idle decay only bites on
                        // quiet turns. Running it dry this way breaks it just like a fatal hit.
                        if (!d.player->bubbleStruck && d.player->bubbleHP > 0)
                        {
                            d.player->bubbleHP -= SHIELD_BUBBLE_HELD_DECAY;
                            if (d.player->bubbleHP <= 0)
                            {
                                d.player->bubbleHP = 0;
                                d.player->bubbleDown = SHIELD_BUBBLE_STUN;
                                d.player->stunned = SHIELD_BUBBLE_STUN;
                                d.player->bubbleUp = 0;
                                d.player->bubbleLock = 0;
                                if (d.player->blocking)
                                { // the collapse throws the whole guard wide (same as a pop)
                                    d.player->blocking = 0;
                                    d.player->blockDirR = d.player->blockDirC = 0;
                                    recomputePlayerSpeed(d.player);
                                }
                                playSound(SFX_SHIELDBREAK);
                                drawDungeon(d, 1);
                                sameTurnGate();
                                setMessageColor(COLOR_RED, "you held your shield-bubble too long -- it collapses! You see stars...");
                                debugLogEvent("BUBBLE decayed to 0 while held -- stunned %d", SHIELD_BUBBLE_STUN);
                            }
                        }
                    }
                    else
                    {
                        d.player->bubbleCalm++;
                        if (d.player->bubbleCalm > SHIELD_BUBBLE_CALM
                            && d.player->bubbleHP < SHIELD_BUBBLE_MAX)
                            d.player->bubbleHP = min(d.player->bubbleHP + SHIELD_BUBBLE_REGEN,
                                                     SHIELD_BUBBLE_MAX);
                    }
                    d.player->bubbleStruck = 0; // consumed: this tick's struck/quiet signal is spent
                    // b752: and the PARRY WINDOW closes with it. The window is exactly one player
                    // action wide -- that is what makes the perfect shield a timing verb rather than
                    // a button you press whenever you feel like it. Cleared here, in the one place
                    // that already owned bubbleStruck's lifetime, so the two can never disagree.
                    d.player->bubbleParryDmg = 0;
                    d.player->bubbleParryFoe = NULL;
                }
                // Batch 116 (the Buldak's 2x spice): the player burns at the end of each
                // action while lit -- BULDAK_FIRE_TICK a turn until it gutters or is doused.
                if (d.player->pcBurnTurns > 0)
                {
                    d.player->pcBurnTurns--;
                    d.player->HP -= BULDAK_FIRE_TICK;
                    flagDamageFlash(d.player);
                    playSound(SFX_HURT);
                    drawDungeon(d, 1);
                    sameTurnGate();
                    setMessageColor(COLOR_RED, "the fire chews at you! (-%d, %d turn%s left) %d/%d HP",
                                    BULDAK_FIRE_TICK, d.player->pcBurnTurns,
                                    d.player->pcBurnTurns == 1 ? "" : "s",
                                    d.player->HP > 0 ? d.player->HP : 0, d.player->maxHP);
                    debugLogEvent("BULDAK burn tick -%d -> %d/%d HP (%d left)",
                                  BULDAK_FIRE_TICK, d.player->HP, d.player->maxHP, d.player->pcBurnTurns);
                    if (d.player->HP <= 0)
                    {
                        playSound(SFX_DEATH);
                        debugLogEvent("DEATH player burned to death at depth %d", d.player->depth);
                        playerDeath(d, "You burned to death. 2x spicy, as advertised.");
                        return;
                    }
                    maybeLowHpAlarm(d.player);
                }
                // MkLeo's whiff-punish (batch 117): step adjacent to him mid-wait and he
                // strikes NOW -- the approach was the read.
                for (int li = 0; li < d.numMons; li++)
                {
                    Monster &leo = d.monsters[li];
                    if (leo.dead || leo.artifactKind != AK_LEO || !(leo.guardState2 & 1))
                        continue;
                    if (max(abs(leo.row - d.player->row), abs(leo.col - d.player->col)) != 1
                        || d.player->flying > 0)
                        continue;
                    leo.guardState2 &= ~1;
                    sameTurnGate();
                    setMessageColor(COLOR_RED, "leo was WAITING for that -- he punishes your approach!");
                    leoAttack(&d, &leo);
                    if (d.player->HP <= 0)
                    {
                        playSound(SFX_DEATH);
                        debugLogEvent("DEATH leo whiff-punish at depth %d", d.player->depth);
                        playerDeath(d, "leo read your approach like a book. GGs.");
                        return;
                    }
                }
                // Batch 112 (Spikeweed Shoes): the field withers a notch; the mine arms.
                spikeTick(&d);
                // b328: spilled Kappala blood dries a notch per player action.
                for (int si = 0; si < KAPPALA_STAIN_MAX; si++)
                {
                    if (d.stainTurns[si] > 0)
                    {
                        d.stainTurns[si]--;
                    }
                }
                // Mewtwo's FUTURE SIGHT (batch 114): the chosen moment arrives -- even if
                // Mewtwo has already fainted, the blow was always going to land. It cannot
                // be dodged and no brace answers it; the bubble and cloak still do their work.
                for (int fi = 0; fi < d.numMons; fi++)
                {
                    Monster &mt = d.monsters[fi];
                    if (mt.artifactKind != AK_MEWTWO || mt.guardState2 <= 0)
                        continue;
                    if (--mt.guardState2 > 0)
                        continue;
                    int fsDmg = calculateDamageToPlayer(mt, *d.player, monsterBlowDefPct(d, mt));
                    fsDmg = bubbleAbsorb(&d, fsDmg);
                    if (fsDmg >= d.player->HP && d.player->HP > 1 && !d.player->cloakDeathSaveUsed
                        && playerHasEquipped(*d.player, "The Cloak of Levitation"))
                    {
                        fsDmg = d.player->HP - 1;
                        d.player->cloakDeathSaveUsed = true;
                        sameTurnGate();
                        setMessageColor(COLOR_GREEN, "The Cloak of Levitation snatches you from death -- 1 HP! (it can do this but once)");
                    }
                    if (fsDmg > 0)
                    {
                        d.player->HP -= fsDmg;
                        flagDamageFlash(d.player);
                        coTrackDamage(&d, fsDmg);
                    }
                    playSound(SFX_HURT);
                    drawDungeon(d, 1);
                    sameTurnGate();
                    setMessageColor(COLOR_MAGENTA, "A blow comes out of nowhere! (-%d HP)", fsDmg);
                    debugLogEvent("GUARD future sight landed for %d -> %d/%d HP",
                                  fsDmg, d.player->HP, d.player->maxHP);
                    if (d.player->HP <= 0)
                    {
                        playSound(SFX_DEATH);
                        debugLogEvent("DEATH player killed by future sight at depth %d", d.player->depth);
                        playerDeath(d, "A blow from a moment already chosen crushed you.");
                        return;
                    }
                    maybeLowHpAlarm(d.player);
                }
                // Batch 109: the wraps' multi-strike read is per ACTION -- clear the tally.
                g_attackHitsThisAction = 0;
                // (b364, owner: Medusa's on-sight petrify -- the b108 AEGIS_FREEZE_PCT loop
                // that lived here -- retired with her. The Winter Soldier guards the shield
                // now; his catch/return and falter-rage live in the ranged path and the
                // monster-action handler.)
                // The Glaive Lord's orbiters (batch 107) shave whatever presses close --
                // once per player action, every grounded adjacent foe.
                if (d.player->depth >= 1 && d.player->equipment[RANGED_SLOT].type != NONE
                    && cleanName(d.player->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet")
                    glaiveHalo(&d);
                // Partner Pikachu (batch 107): reconcile the ball with the floor once per
                // player action -- equips, shop swaps, feeds and stairs all settle here.
                // Batch 126: keep pc->pikaHP tracking the LIVE partner's HP every action so the
                // sidebar and 'a' always read true (any damage path, not just a direct blow).
                {
                    Monster *pkLive = findPikachu(d);
                    if (pkLive && !pkLive->dead)
                        d.player->pikaHP = pkLive->HP;
                }
                pikachuSync(&d);
                // b663 (owner round-54): the first action taken standing inside Meta Knight's
                // arena lights the whole room, for good, and arms its seal.
                mkArenaCheckEntered(&d);
                // b311 (owner): if the player has walked off Gary's stage mid-battle, recall
                // his Pokemon and rewind the duel (they return fully healed on the next entry).
                garyStageReset(d);
                // The kangaroo's ring-daze wears off the same way.
                if (d.player->slowedTurns > 0 && --d.player->slowedTurns == 0)
                {
                    recomputePlayerSpeed(d.player);
                    setMessage("your legs finally steady beneath you.");
                }
                // b390: the sprint burn-down/winded step is gone with the mechanic (the
                // slowedTurns tick above still serves the kangaroo daze and GLOVE_SLOW).
                // The Wicked Lasers(R) Torch: everything in DIRECT line of sight of its beam
                // cooks every player turn, harder the closer it stands (TORCH_BURN_* tiers).
                // Quiet by design (the red flash carries the signal) -- loud only on a kill.
                // b407 (owner): the beam's sear (and its b406 alert) is skipped whole while the
                // heat is dialed down -- the light and the NOVA stay, but the passive burn that
                // gives a masked player away is silenced.
                if (playerHasWickedTorch(d.player) && !d.player->torchHeatOff)
                {
                    int seared = 0, cooked = 0;
                    for (int i = 0; i < d.numMons; i++)
                    {
                        Monster &tm = d.monsters[i];
                        if (tm.dead || tm.disguised)
                            continue; // a mimic lying as an item doesn't read as flesh
                        if (tm.isBoss && tm.invisible)
                            continue; // no beam finds a phased-out boss
                        int dist = max(abs(tm.row - d.player->row), abs(tm.col - d.player->col));
                        if (dist > TORCH_BURN_FAR_DIST)
                            continue;
                        if (!clearLineOfSight(d, d.player->row, d.player->col, tm.row, tm.col))
                            continue;
                        // b839: the beam printed "[beam: Gary -N]" for HP his phase's end gives
                        // back. A passive tick, so it passes an untouchable body silently.
                        if (championGlances(&d, &tm, 0, "the Wicked beam", false))
                            continue;
                        int burn = dist <= TORCH_BURN_NEAR_DIST ? TORCH_BURN_NEAR_DMG
                                 : dist <= TORCH_BURN_MID_DIST  ? TORCH_BURN_MID_DMG
                                                                : TORCH_BURN_FAR_DMG;
                        tm.HP -= burn;
                        // b588 (owner round-46 #4): the beam SETS ITS FOE ALIGHT, same as the
                        // thrown torch / NOVA and every other fire effect -- so a foe caught in the
                        // beam reads as "burning" (butcher's gloves, and any other fire-check, wake
                        // on it). max() never weakens a hotter fire arrow / hotpot burn already on it.
                        tm.burnTurns = max(tm.burnTurns, TORCH_BURN_TURNS);
                        tm.burnDmg = max(tm.burnDmg, TORCH_BURN_DMG);
                        flagDamageFlash(&tm);
                        seared++;
                        if (tm.HP <= 0)
                        {
                            std::string who = passiveVictimName(d, tm); // b802: before the corpse
                            playSound(SFX_KILL);
                            int bounty = killEntity(&tm, &d);
                            d.map[tm.row][tm.col].entity = NULL;
                            sameTurnGate();
                            setMessageColor(COLOR_RED, "your torch's beam sears %s to death! (+%d gold)",
                                            who.c_str(), bounty);
                            cooked++;
                        }
                        // b527 (owner round-41): the beam's passive sear reports in the bottom feed
                        // now -- one row per seared foe, no keypress (kills still get their loud red
                        // line above). It was quiet by design; the owner wants the damage shown.
                        else
                        {
                            // b554 (owner round-44): passive-damage feed shows the foe's remaining HP.
                            // b802 (owner round-77 #3): ...and only for a body the player can SEE.
                            // The beam is a ZONING tool -- it reaches down a whole lane, well past
                            // the pool of light the player is actually reading the floor by, so this
                            // was the one passive readout that could name a foe rooms away.
                            if (playerSeesMonster(d, tm))
                                setMessagePassive("[beam: %s -%d, %d left]", cleanName(tm.name).c_str(), burn, tm.HP);
                            // b406 (owner): the scorching beam gives the player away -- a seared foe
                            // that survives and can SEE the player (line of sight already holds; the
                            // beam needs it to land) or reads them telepathically wakes to the attack,
                            // same as being struck. This pierces Majora's Mask (aware set outright), so
                            // a masked torch-carrier can no longer sear a room from stealth -- b407's
                            // toggle is the escape hatch. A dazzle-blinded foe can't see the source, so
                            // it stays none the wiser unless it senses minds.
                            if ((tm.traits & TELEPATHY) || tm.dazzled == 0)
                            {
                                tm.aware = true;
                            }
                        }
                    }
                    if (seared > 0)
                        debugLogEvent("TORCH beam seared %d monster%s (killed %d)",
                                      seared, seared == 1 ? "" : "s", cooked);
                }
                // A VOLATILE kill this action sprayed the player (killEntity applied the
                // damage and recorded it -- the message/sound surface here, after the kill
                // line). Batch 74: a braced shield turned toward the burster cuts the spray
                // like any blow; -1 marks a blast it swallowed WHOLE.
                if (d.burstDmg < 0)
                {
                    playSound(SFX_BLOCK);
                    sameTurnGate();
                    setMessageColor(COLOR_CYAN, "%s bursts as it dies -- your shield drinks the whole blast!",
                                    d.burstName.c_str());
                    d.burstDmg = 0;
                    d.burstBlocked = false;
                }
                else if (d.burstDmg == -2)
                {
                    // The Great Library read the swelling (batch 109): the player simply
                    // wasn't standing where the blast went.
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "The Ring of The Great Library knows this foe's tricks - you avoid getting caught in %s's blast!",
                                    d.burstName.c_str());
                    d.burstDmg = 0;
                    d.burstBlocked = false;
                }
                else if (d.burstDmg > 0)
                {
                    playSound(SFX_HURT);
                    sameTurnGate();
                    setMessageColor(COLOR_RED, d.burstBlocked
                                    ? "%s bursts as it dies -- your shield takes the brunt, but %d sears through! (%d/%d HP)"
                                    : "%s bursts as it dies -- the spray sears you for %d! (%d/%d HP)",
                                    d.burstName.c_str(), d.burstDmg, d.player->HP, d.player->maxHP);
                    d.burstDmg = 0;
                    d.burstBlocked = false;
                }
                // The Great Library finished an in-depth catalog entry (3rd kill of a
                // special-effect species; killEntity records, the loop voices -- b109).
                if (!d.libCatalogNote.empty())
                {
                    d.libCatalogNote.clear();
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "The Ring of The Great Library now has enough information to catalog this monster's specialty in-depth. The next time you face one, you will know what to do.");
                }
                // b583 (owner round-45 #42b): the library just MASTERED a whole class (its card
                // filled at LIB_STACK_CAP kills). From now on the player's blows against that class
                // can never be dodged and always find a vital -- announce the milestone.
                if (!d.libMasterNote.empty())
                {
                    std::string cls = d.libMasterNote;
                    d.libMasterNote.clear();
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "The Ring of the Great Library has MASTERED the %s class -- your blows against them can no longer be dodged, and every hit finds a vital!", cls.c_str());
                }
                // Nell's CO meter just hit full (batch 109): announce; the sidebar blinks.
                // b610 (owner round-48 #11): the flag is set the instant the meter tops out, but the
                // player may UNLEASH it (coPowerActivate: coPoints->0) before this postlude paints the
                // line -- and it was firing anyway, so "CO power ready" reappeared right after using it.
                // Consume the flag always, but only actually announce if the meter is STILL full AND the
                // power isn't already burning -- so a just-spent meter stays quiet.
                if (d.coReady)
                {
                    d.coReady = false;
                    if (d.player->coPoints >= CO_POINTS_MAX && d.player->coActive == 0)
                    {
                        sameTurnGate();
                        setMessageColor(COLOR_YELLOW, "Your CO power is ready! ('a' unleashes it)");
                        debugLogEvent("COPOWER ready (meter full)");
                    }
                }
                // Heart-of-the-Ocean floor: surface the shard(s) this action's kills earned
                // (killEntity only records them -- its callers' "slain!" lines come later).
                if (d.heartShardProc > 0)
                {
                    d.heartShardProc = 0;
                    recomputePlayerSpeed(d.player); // the shards weigh their share of the Heart
                    playSound(SFX_PICKUP);
                    sameTurnGate();
                    setMessageColor(COLOR_CYAN, "it was guarding a fragment of the jewel! (jewel shards x%d)",
                                    d.player->jewelShards);
                }
                // A slain guardian dropped the artifact it carried (killEntity placed it on
                // the corpse's cell; the flashing green/gold glyph marks where).
                // Batch 115: a bloon split just resolved inside killEntity -- voice it here
                // (killEntity is curses-silent), after whatever "slain!" line the kill printed.
                if (d.bloonPop != 0)
                {
                    int popped = d.bloonPop, spilled = d.bloonPopCount;
                    d.bloonPop = 0;
                    d.bloonPopCount = 0;
                    playSound(SFX_DAZZLE);
                    updateVisible(&d);
                    drawDungeon(d, 1);
                    sameTurnGate();
                    // b779: the children spawn REELING (their first action is a period late --
                    // see bloonSplit); the line says so, so the free beat reads as the game's
                    // intent and not as the swarm hesitating.
                    if (popped == 1)
                        setMessageColor(COLOR_GREEN, "ZOMG popped! %d BFB%s spill out of the rubber, reeling!",
                                        spilled, spilled == 1 ? "" : "s");
                    else
                        setMessageColor(COLOR_RED, "a BFB popped! %d MOAB%s scatter, reeling!",
                                        spilled, spilled == 1 ? "" : "s");
                }
                if (d.guardDropIdx >= 0)
                {
                    Item &prize = d.errorCheck.at(d.guardDropIdx);
                    d.guardDropIdx = -1;
                    playSound(SFX_PICKUP);
                    sameTurnGate();
                    if (isPikaBall(prize)) // Batch 125 (owner): Gary's prize gets its own line
                        setMessageColor(COLOR_YELLOW, "A mysterious Pokeball lies where it fell!");
                    else
                        setMessageColor(COLOR_GREEN, "the fearsome monster's treasure clatters free -- %s lies where it fell!",
                                        cleanName(prize.name).c_str());
                    debugLogEvent("GUARD dropped %s on death", cleanName(prize.name).c_str());
                }
                // b274 (owner): Leo's crowd files out after his fall (killEntity scattered
                // them off-screen; this is their one parting line).
                if (d.leoCrowdGone > 0)
                {
                    d.leoCrowdGone = 0;
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "The spectators walk away, muttering about your lame meta gameplay.");
                }
                updateVisible(&d);
                // Redraw the player's move *now*, before the distance-map rebuild and the
                // intervening monster turns, so input-to-movement feels instant (the next
                // top-of-loop draw then shows the monsters' responses).
                drawDungeon(d, 1);
                if (d.player->row != pRowPre || d.player->col != pColPre)
                {
                    playSound(SFX_MOVE); // a small footstep tick on actual movement
                }
                // b700 (owner round-58 #6): batch 75's quarter-second "focus" beat on a first
                // sighting is GONE -- see MONSTER_FOCUS_PAUSE_MS's retirement note. The rising
                // edge itself is still tracked here (visible now, wasn't before; cleared when it
                // leaves sight, and the monster-turn pulse below sets it too so a body that walks
                // into view is not counted twice), because it costs nothing and it is the honest
                // place for the next thing that wants to know a sighting is NEW.
                for (int mi = 0; mi < d.numMons; mi++)
                {
                    Monster &fm = d.monsters[mi];
                    if (fm.dead || fm.disguised || (fm.isBoss && fm.invisible)) continue;
                    fm.spottedByPlayer = d.player->visible[fm.row][fm.col].hardness == LIT_HARDNESS;
                }
                // Heart-of-the-Ocean floor: the ominous arrival text (queued at generation),
                // and the first shard glinting in the dust.
                if (d.shardVanishMsg)
                {
                    d.shardVanishMsg = false;
                    sameTurnGate();
                    setMessageColor(COLOR_CYAN, "as you straighten your pack, you notice it feels lighter -- you check, and the jewel shards have disappeared!");
                }
                // (Batch 202, owner: the scavenger warning is an addendum on the layer-cleared
                // banner now -- no separate held message on the next floor's arrival.)
                // Old Henrick's stair-side visit: one modal offer per arrival at an uncleared
                // floor (depth 2+). Trading costs NO turn -- he asks, deals, and is gone before
                // the floor notices, so there is never a stall to camp beside for wait-farming.
                if (d.greetMsg)
                {
                    d.greetMsg = false;
                    // His one offer for this depth is now spent -- trade or decline, he never
                    // returns to it (he used to re-appear on every re-entry of an uncleared floor).
                    if (d.player->depth >= 1 && d.player->depth <= MAX_DEPTH)
                        d.greetDone[d.player->depth] = true;
                    updateVisible(&d);
                    drawDungeon(d, 1); // show him standing beside the stair for the exchange
                    // An unread arrival line ("...the boss lurks here!") must be held before
                    // this prompt covers it -- the y/n answer used to count as "reading" it
                    // and the farewell then trumped it unseen (batch 62, owner report).
                    if (messageUnread())
                        messageWaitMore();
                    // b494 (owner round-37): if the player is carrying the Heart of the Ocean,
                    // Henrick's RECOGNITION dialogue (run inside openShop) REPLACES his usual
                    // "care to trade?" patter -- no double greeting. The soup/pika pitches wait
                    // too: he can't think of anything but the diamond. (Matches openShop's own
                    // heart check: the Heart in the PACK, trade not yet declined.)
                    bool holdsHeart = false;
                    for (int hi = 0; hi < d.player->itemCt; hi++)
                        if (cleanName(d.player->inventory[hi].name) == "The Heart of the Ocean")
                        { holdsHeart = true; break; }
                    // b789 (owner round-75 #19): openShop's own check (b600) also looks in the
                    // EQUIPMENT -- a WORN Heart got the ordinary greeting here and then the
                    // recognition cutscene clear()'d over it, exactly the double-greeting b494
                    // exists to prevent. Match the sibling path.
                    for (int hs = 0; hs < EQUIP_SLOTS && !holdsHeart; hs++)
                        if (d.player->equipment[hs].type != NONE
                            && cleanName(d.player->equipment[hs].name) == "The Heart of the Ocean")
                            holdsHeart = true;
                    holdsHeart = holdsHeart && !d.heartTradeDeclined && d.heartTradeState != 1;
                    // b743 (owner round-63 #21): once the Heart is his, Henrick patches the
                    // partner up free, BEFORE he mentions trade at all -- the owner's placement,
                    // and the right one: it reads as why he is being friendly rather than as
                    // something bought at the counter. No-op unless the trade has happened, the
                    // player owns the ball and Pikachu is actually hurt.
                    henrickHealsPika(&d);
                    bool traded;
                    if (holdsHeart)
                    {
                        traded = true; // he'd never wave you off with THAT in your pack
                    }
                    else
                    {
                        move(MESSAGE_ROW, 0);
                        clrtobot();
                        // b551 (owner round-44): once the player has handed over the Heart of the
                        // Ocean (heartTradeState 2), Henrick greets them like an old friend on every
                        // later floor -- the wary "young traveler" line is for before the trade.
                        // b706 (owner round-59 #3, "bottom text feed clarity"): these two lines
                        // used to go out through a bare printw. The greeting is 157 characters
                        // on a 150-column row, so the TERMINAL wrapped it -- mid-word, splitting
                        // "him off" into "h" / "im off" at the screen edge. setMessage runs the
                        // text through the feed's own word wrapper (feedPrintWrapped), which is
                        // what every other line in the game already uses, and it stores the text
                        // so a repaint under the prompt cannot blank it.
                        if (d.heartTradeState == 2)
                            setMessage("\"Hello there my boy! Always glad to do business with you!\" (y or Enter to trade / 'q' to wave him off)");
                        else
                            setMessage("\"Well hello young traveler, care to trade some goods? Make it quick, I can't stay for long in this infested place.\" (y or Enter to trade / 'q' to wave him off)");
                        refresh();
                        // Only an explicit 'q' (or the '-' cancel alias) turns him away -- a
                        // stray keypress used to dismiss the floor's ONE shop visit for good.
                        while (true)
                        {
                            int gk = gameGetch();
                            if (isYesKey(gk)) { traded = true;  break; }
                            if (gk == 'q' || gk == '-') { traded = false; break; }
                        }
                        // A cleared layer refreshed his stock (shopNeedsRestock is still set --
                        // openShop clears it) -- Henrick opens with his soup pitch first (batch
                        // 47): a one-off chicken-noodle offer OUTSIDE his numbered stock slots.
                        if (traded && d.shopNeedsRestock && d.layersCleared > 0)
                            henrickSoupOffer(&d);
                        if (traded)
                            henrickPikaOffer(&d); // b295: revive a fainted Partner Pikachu for gold
                    }
                    if (traded)
                        openShop(&d);
                    shopkeeperPackUp(&d);
                    drawDungeon(d, 1);
                    // b461 (owner round-35): on the final floor there is no layer left to clear
                    // and nothing to restock for -- Henrick drops the trade patter and sends the
                    // player off to the boss instead.
                    if (d.heartTradeState == 1)
                        ; // b494: he stormed off over the Heart -- the recognition already narrated his exit
                    else if (d.player->depth >= MAX_DEPTH)
                        setMessageColor(COLOR_YELLOW, "Old Henrick tips his hat and wheels his cart away. \"Good luck, brave one.\"");
                    else if (traded)
                        setMessageColor(COLOR_YELLOW, "\"Pleasure doing business - gotta go!\" -- and his cart is gone as quick as it came.");
                    else
                        setMessage("Henrick shrugs, wheels his cart about, and is gone.");
                    debugLogEvent("SHOP greet at depth %d: %s", d.player->depth,
                                  traded ? "traded" : "declined");
                }
                // The Keeper of the Archives (batch 113): its presence is announced on floor
                // ARRIVAL, sight unseen -- and from that moment the floor's artifact is
                // forfeit if the player flees (the re-roll ban reads the kind directly).
                // b272 moved this ahead of Henrick after a type-ahead key ate the hold; b314
                // (owner): it reads better as the floor's OWN dread, in RED, after the shop
                // business is done -- and placed here it is the LAST message set, so nothing
                // trumps it and the line stays painted even if a stray key eats the beat.
                if (d.archivesAnnounce)
                {
                    d.archivesAnnounce = false;
                    playSound(SFX_QUESTION);
                    sameTurnGate();
                    setMessageDramatic(COLOR_RED, "You feel like your choices are being studied from afar...");
                    messageWaitMore();
                    debugLogEvent("GUARD Archives arrival announce at depth %d", d.player->depth);
                }
                // A themed floor announces itself once, on the first action after arrival.
                if (d.themeMsg != THEME_NONE && d.player->depth >= 1)
                {
                    int th = d.themeMsg;
                    d.themeMsg = THEME_NONE;
                    sameTurnGate();
                    if (th == THEME_INFESTED)
                        setMessageColor(COLOR_YELLOW, "chittering echoes from every wall -- this floor CRAWLS.");
                    else if (th == THEME_GOLDVEIN)
                        setMessageColor(COLOR_YELLOW, "veins of raw gold glitter in the rock here.");
                    else if (th == THEME_ARMORY)
                        setMessageColor(COLOR_GREEN, "an old armory level -- its keepers are few, but its racks still stocked.");
                    else if (th == THEME_HAUNTED)
                        setMessageColor(COLOR_CYAN, "the torchlight dims. the cold here reaches through armor like it isn't there.");
                }
                // (b385's wanted bill was posted here on arrival. The HUNTED head is gone at b778.)
                if (d.heartAnnounce && d.player->depth == d.heartDepth)
                {
                    d.heartAnnounce = false;
                    playSound(SFX_QUESTION);
                    sameTurnGate();
                    setMessageColor(COLOR_CYAN, "this floor seems ominous; it bears a deeper stench than feels right.");
                    // b480 (owner round-36): no shard underfoot to auto-grab -- instead one is
                    // REVEALED in view. b616 (owner round-49 #6): the stench line holds for a keypress,
                    // then the world freezes and the nearest in-view shard blinks twice ("What's that?").
                    heartRevealIntroShard(&d);
                }
                // b480 (owner round-36): on the Heart floor, every player action gives each hidden
                // shard a 1/HEART_SHARD_FLASH_DENOM chance to flash blue (a fleeting hint), and
                // SPENDING a turn on a shard's tile (a wait -- not merely walking over it) collects
                // it. Walking onto it this turn does not: the player must stop and take it (the 'I'
                // inspect path is in PlayerInput).
                if (d.player->depth == d.heartDepth && !d.heartFused)
                {
                    for (int k = 0; k < d.heartShardCt; k++)
                    {
                        int sr = d.heartShardR[k], sc = d.heartShardC[k];
                        // b508 (owner round-40): a shard standing on its own tile in plain sight
                        // (the player parked on it, a monster wandered over it, an item landed
                        // there) has no business glinting -- the flash is a hint at something
                        // HIDDEN, and a covered tile isn't hidden, it's just occupied.
                        // b514 (owner round-40, mid-turn): and it can only glint within the
                        // player's CURRENT vision -- an off-screen flash still burned a precious
                        // HEART_SHARD_FLASH_MAX try (Render only ever painted the in-vision ones,
                        // per the LIT_HARDNESS gate on shardCellFlashing) without the player ever
                        // getting the hint it was spent on.
                        if (d.heartShardFlashed[k] < HEART_SHARD_FLASH_MAX &&
                            d.player->visible[sr][sc].hardness == LIT_HARDNESS &&
                            !d.map[sr][sc].entity && !d.map[sr][sc].item &&
                            generateValue(0, HEART_SHARD_FLASH_DENOM - 1) == 0)
                        { // b482: a shard glints at most HEART_SHARD_FLASH_MAX times ever
                            flagShardFlash(sr, sc);
                            d.heartShardFlashed[k]++;
                        }
                    }
                    if (pRowPre == d.player->row && pColPre == d.player->col)
                        collectHeartShardUnderPlayer(&d);
                }
                // Announce an artifact guardian the first time it enters the player's view:
                // the boss-style banner, then its effect hint (the mimic instead announces
                // itself through its ambush -- disguised bodies are skipped inside). b424:
                // the scan body moved to TurnSupport (announceGuardianSightings) so the
                // pre-input check, Gary's send-out shout, and a guardian archer's first
                // arrow all speak the same banner.
                announceGuardianSightings(d);
                // Announce the boss the first time it enters the player's view.
                if (!d.bossAnnounced)
                {
                    for (int bi = 0; bi < d.numMons; bi++)
                    {
                        Monster &bm = d.monsters[bi];
                        if (bm.isBoss && !bm.dead && d.player->visible[bm.row][bm.col].hardness == LIT_HARDNESS)
                        {
                            d.bossAnnounced = true;
                            std::string hint = bossThreatHint(bm.bossProps);
                            setMessageColor(COLOR_RED,
                                            "%s appears! HP %d | base damage %d | speed %d -- slay it to win; it is fast and hits hard.%s%s",
                                            cleanName(bm.name).c_str(), bm.HP, bm.damage.get_base(), bm.speed,
                                            hint.empty() ? "" : "  You sense: ", hint.c_str());
                            debugLogEvent("BOSS %s sighted at (%d,%d) HP %d props 0x%02x",
                                          cleanName(bm.name).c_str(), bm.row, bm.col, bm.HP, bm.bossProps);
                            break;
                        }
                    }
                }
                // No scooping things off the floor from the air: pickups only happen grounded.
                // (The turn the player lands, flying is already 0, so they resume naturally.)
                if (d.player->flying == 0 && d.map[d.player->row][d.player->col].type == GOLD_PILE_TYPE)
                {
                    // Gold value scales with depth: floor 1 gives pennies, floor 9 pays well.
                    int dep = d.player->depth < 1 ? 1 : d.player->depth;
                    int gMin = 2 + (dep - 1);     // 2..10 across depths 1..9
                    int gMax = 8 + (dep - 1) * 3; // 8..32 across depths 1..9
                    int amt = generateValue(gMin, gMax);
                    int baseAmt = amt; // the floor's real gold -- the trio bonus below rides on top
                    // b474 (owner round-36): the prospector's gloves no longer skim the ground --
                    // they were fundamentally changed off the crowded economy axis into an opener
                    // glove (applyPlayerAttackMods). Kill BOUNTIES still ride the headhunter's helm.
                    // b565 (owner round-45 #11): the spelunker's trio pays +SPELUNKER_INCOME_PCT% on
                    // floor gold too (but the floor's loot ledger is spent on the real amount).
                    if (playerHasSpelunkerTrio(*d.player))
                        amt += max(1, amt * SPELUNKER_INCOME_PCT / 100);
                    d.player->gold += amt;
                    if (dep >= 1 && dep <= MAX_DEPTH)
                    { // spend the floor's loot ledger (bounds what a re-roll may refill)
                        d.floorLootLeft[dep] -= baseAmt;
                        if (d.floorLootLeft[dep] < 0) d.floorLootLeft[dep] = 0;
                    }
                    // restore the cell's real floor glyph (corridor stays '#', room stays '.')
                    d.map[d.player->row][d.player->col].type = baseFloorGlyph(d, d.player->row, d.player->col);
                    playSound(SFX_GOLD); // b712: coin has its own voice now
                    setMessageColor(COLOR_YELLOW, "You found %d gold! (%d total)", amt, d.player->gold);
                    debugLogEvent("PICKUP gold %d (total %d)", amt, d.player->gold);
                }
                {
                    // b464 (owner round-35): the on-tile pickup is now grabFloorItemHere (shared
                    // with the equip/use/ammo handlers). Only NAG about a full pack when we just
                    // stepped onto the item -- not every wait/attack-in-place on top of it.
                    int grabbed = grabFloorItemHere(&d);
                    if (grabbed == 0 && (d.player->row != pRowPre || d.player->col != pColPre))
                        setMessage("inventory is full -- drop or destroy something");
                }
                // Layer cleared: every REAL (non-shade) monster on this floor is dead (and we
                // didn't change depth this turn, and it isn't the boss-win). Announce it once
                // with a fanfare, mark the floor cleared, and bump the cleared-layer count
                // (scales shop stock). Shades keep rising forever after -- they neither block
                // this nor (thanks to the levelCleared[] latch) re-fire it.
                // b341 (owner: no "layer cleared" at depth 8): this used to demand a RISING
                // EDGE (!wasCleared at the top of this event && nowCleared here) -- but the
                // last kill can land during a MONSTER'S event (ring-of-thorns retaliation,
                // the spikeweed trail, venom/bleed ticks), and the next player event then
                // captured wasCleared already true, missing the edge forever. The latch below
                // is the real once-only guard, so the edge test carried only the bug.
                bool nowCleared = allRealMonstersDead(d);
                // crown_ascent_v2: a CLIMB layer's clear opens the way up (or, on layer 1,
                // brings the whole labyrinth down); the threshold antechamber never clears
                // (no monsters). The descent's latch below is otherwise untouched -- and at
                // depth 9, with no Dungeon Lord barring it, the clear also cracks the ground
                // open toward the threshold (the rumble at the block's end).
                if (d.ascentPhase == ASCENT_CLIMB && d.player->depth == depthBefore && !g_stateLoaded
                    && nowCleared && d.player->depth >= 1 && !d.levelCleared[d.player->depth])
                {
                    d.levelCleared[d.player->depth] = true;
                    d.player->cloakCooldown = 0;              // a cleared layer still refreshes
                    d.player->flightMeter = LEVITATION_RANGE; // the cloak and the wind, as below
                    d.player->flightRegen = 0;
                    playSound(SFX_CLEAR);
                    updateVisible(&d);
                    drawDungeon(d, 1);
                    debugLogEvent("ASCENT layer %d cleared", d.player->depth);
                    if (d.player->depth <= 1)
                    { // the last layer: nothing is left holding the labyrinth together
                        ascentVictory(&d);
                        return; // the run is over; Main's cleanup takes it from here
                    }
                    ascentLayerCleared(&d); // a seen wall gives way to the stair up
                    // b803 (owner round-77 #4): and the dead come with it. The descent starts
                    // this clock too (below), but with a room-tour of grace for the looting a
                    // climb layer does not have; here the stair and the spirits open together.
                    d.restlessThreshold[d.player->depth] = ASC_SHADE_GRACE;
                    d.clearedAtAction[d.player->depth] = d.floorActions[d.player->depth];
                    debugLogEvent("ASCENT layer %d: restless clock armed at once (grace %d, every %d)",
                                  d.player->depth, ASC_SHADE_GRACE, ASC_SHADE_EVERY);
                }
                else if (d.player->depth == depthBefore && !g_stateLoaded && d.player->depth >= 1 && !d.bossDefeated && nowCleared
                    && d.ascentPhase == ASCENT_NONE
                    && !d.levelCleared[d.player->depth])
                {
                    d.layersCleared++;
                    d.levelCleared[d.player->depth] = true;
                    // Start the restless-shade clock HERE: the grace before the dead rise is
                    // counted in actions from this moment (see the tick above), so it no longer
                    // depends on how long clearing took.
                    d.clearedAtAction[d.player->depth] = d.floorActions[d.player->depth];
                    // b495 (owner round-37): if the ELVEN DEADEYE was the floor's LAST kill, its far
                    // sight lingers -- the restless dead hold back for one extra trip's worth of grace
                    // (another full room-tour, so the player can find the enchantment table in peace).
                    if (d.lastKillArtifactKind == AK_INFINITY && d.restlessThreshold[d.player->depth] > 0)
                    {
                        d.restlessThreshold[d.player->depth] += d.restlessThreshold[d.player->depth];
                        debugLogEvent("CLEAR elven deadeye fell last -> restless grace doubled to %d",
                                      d.restlessThreshold[d.player->depth]);
                    }
                    if (d.player->depth > d.maxClearedDepth)
                        d.maxClearedDepth = d.player->depth; // the shop stocks for the deepest clear
                    d.player->cloakCooldown = 0; // a cleared layer still refreshes the cloak
                    d.player->flightMeter = LEVITATION_RANGE; // outright -- lockout waived,
                    d.player->flightRegen = 0;                // wind restored to full (b323)
                    playSound(SFX_CLEAR);
                    updateVisible(&d);
                    drawDungeon(d, 1);
                    // Gate: killing a guardian as the floor's last monster stacks the artifact
                    // -drop line and this one in the same turn -- without the gate this message
                    // instantly erased that one (playtest report).
                    // (No full-map reveal anymore: with the restless spirits stirring, a
                    // cleared floor is somewhere you LEAVE, not a lit-up looting lounge.)
                    sameTurnGate();
                    // Batch 202 (owner): the scavenger warning rides HERE as an addendum --
                    // it used to arrive as its own held message after the NEXT floor's stairs.
                    setMessageColor(COLOR_GREEN, "Layer cleared! Take what you'll carry -- scavengers strip whatever you leave behind.");
                    if (d.lastKillArtifactKind == AK_INFINITY) // b495: the deadeye's parting gift of time
                        setMessagePassive("[the deadeye's lingering sight holds the restless dead back a while longer]");
                    debugLogEvent("CLEAR depth %d cleared (layersCleared %d, kills %d)",
                                  d.player->depth, d.layersCleared, d.player->kills);
                    // (No shopkeeper celebration here anymore: Henrick now greets the player
                    // at each UNCLEARED floor's arrival stair instead -- a shop standing on a
                    // cleared floor let its whole loot be sold-and-vacuumed into his cart.)
                    // b480 (owner round-36): the Heart no longer fuses on layer-clear -- the shards
                    // are hidden in the floor now, not one-per-kill, so clearing the layer no longer
                    // means the set is complete. Fusing fires when the TENTH shard is collected
                    // (collectHeartShardUnderPlayer -> fuseHeart).
                    // crown_ascent_v2: the deepest floor's clear cracks the ground open -- the
                    // way DOWN to the threshold antechamber, on a tile the player can see
                    // (never underfoot). Held after the clear banner: two beats, one story.
                    if (d.player->depth == MAX_DEPTH)
                    {
                        ascentSpawnDepth9Stair(&d);
                        updateVisible(&d);
                        drawDungeon(d, 1);
                        playSound(SFX_DIG);
                        setMessageColor(COLOR_YELLOW, "You hear a deep rumbling at your feet... a stairway opened up!");
                        debugLogEvent("ASCENT depth-9 rumble voiced");
                    }
                }
                // Rebuild the monster-navigation maps only when their inputs changed:
                // the player (the flood source) moved, or a dig reshaped the rock.
                if (mapDug || d.player->row != pRowPre || d.player->col != pColPre)
                {
                    freeDistMap(d.tunnelDists);
                    d.tunnelDists = tunnelingDistanceMap(d);
                    freeDistMap(d.nonTunnelDists);
                    d.nonTunnelDists = nonTunnelingDistanceMap(d);
                    mapDug = false;
                }
                if (debugEnabled())
                { // record this player turn (no-op on the hub / without -d)
                    char act[96];
                    if (d.player->depth != depthBefore)
                        snprintf(act, sizeof(act), "entered depth %d", d.player->depth);
                    else if (d.player->row != pRowPre || d.player->col != pColPre)
                        snprintf(act, sizeof(act), "move (%d,%d)->(%d,%d)", pRowPre, pColPre, d.player->row, d.player->col);
                    else
                        snprintf(act, sizeof(act), "wait / act in place");
                    debugLogTurn(d, playerTurn, act);
                }
                // b783: the ZOMG first-hear line re-arms whenever the floor under the player
                // is a different one -- stairs, a load, or an ascent ride (a regenerated
                // return floor deserves its warning again; the line is transient on purpose).
                if (d.player->depth != depthBefore || g_stateLoaded || g_ascentTraveled)
                    g_zomgDigHeard = false;
                if (d.player->depth == depthBefore && !g_stateLoaded && !g_ascentTraveled)
                {
                    // Only re-enqueue the player if we stayed on the same level.
                    // After a depth change (or an 'n' state load, which can land on the SAME
                    // depth -- or a crown_ascent_v2 ride into the threshold/climb, which
                    // KEEPS the depth number), initEventQueue already added a fresh PC event.
                    // Recompute now so any state change this turn is reflected in the speed
                    // before the next action is scheduled. The pickup/drop/equip/shop paths
                    // already recompute AND report their own shift inline, so any residual
                    // difference caught here comes from an effect (haste expiring, shard
                    // weight, rage stacks fading) -- announce it so no stat ever changes
                    // silently (playtest request).
                    int spdPre = d.player->speed;
                    recomputePlayerSpeed(d.player);
                    // (Never with the Sonic's Blue High-Tops on: their numbers are the artifact's
                    // secret (b63) and b750's momentum moves the pace on nearly every stride --
                    // this line would narrate the whole run, two words at a time.)
                    if (d.player->speed != spdPre && !playerHasEquipped(*d.player, "Sonic's Blue High-Tops"))
                    {
                        sameTurnGate();
                        setMessage("%s  (speed %d -> %d)",
                                   d.player->speed > spdPre ? "you feel quicker." : "you feel slower.",
                                   spdPre, d.player->speed);
                    }
                    // (b750: applyDoubleStepPace retired here with batch 63's pin -- the boots'
                    //  speed is built by running now, in the player postlude above.)
                    // The stance's limits (batch 72, Plan A): a ranged shot needs both hands
                    // -- the shield drops; and a planted shield (tower, mirrored) is a wall,
                    // not a walking guard -- any step lowers it. The action that
                    // broke the stance already resolved under it, so this runs after the
                    // fact and only reshapes what comes next.
                    if (d.player->blocking)
                    {
                        bool planted = itemPlanted(d.player->equipment[OFFHAND_SLOT]);
                        bool stepped = d.player->row != pRowPre || d.player->col != pColPre;
                        // b350 (owner): the Cap's Shield throw is one-armed disc work --
                        // the brace it was thrown from survives it (g_capThrowFlight).
                        if (g_playerActionKind == ACT_RANGED && !g_capThrowFlight)
                        {
                            d.player->blocking = 0;
                            d.player->blockDirR = d.player->blockDirC = 0;
                            recomputePlayerSpeed(d.player);
                            sameTurnGate();
                            setMessage("the shield swings down as you put both hands to the shot. (Atk back to %d, Mv %d)",
                                       d.player->attackSpeed, d.player->speed);
                            debugLogEvent("BLOCK stance dropped (ranged shot)");
                        }
                        else if (planted && stepped)
                        {
                            d.player->blocking = 0;
                            d.player->blockDirR = d.player->blockDirC = 0;
                            recomputePlayerSpeed(d.player);
                            sameTurnGate();
                            setMessage("your planted stance breaks as you move. (Atk back to %d, Mv %d)",
                                       d.player->attackSpeed, d.player->speed);
                            debugLogEvent("BLOCK planted stance dropped (stepped)");
                        }
                    }
                    // Merged pricing (branch speed_offhand): the action's KIND picks which
                    // speed pays the beat -- a step (wait, meal, menu) off MOVEMENT speed, a
                    // melee swing off ATTACK speed at FIGHT_TIME_PCT, a shot at
                    // BOW_DRAW_TIME_PCT of a swing -- and g_playerActionTimePct scales that
                    // beat (the hidden dagger's 67% stab, the 60% brace). Both flags one-shot.
                    {
                        int atk = max(1, d.player->attackSpeed);
                        int rng = max(1, d.player->rangedSpeed); // batch 57: the draw arm pays for shots
                        // The Great Library (batch 109): the class card quickens the arm that
                        // just struck its class -- +LIB_SPD_STEP per stack, this beat only.
                        atk += g_libSpdCarry;
                        rng += g_libSpdCarry;
                        g_libSpdCarry = 0;
                        // (b279, owner: the Sensei's Wraps b201 attack-speed rider is gone --
                        // FLOW now feeds +1% crit per 2 combo inside playerCritPct instead.)
                        int cost;
                        if (g_playerActionKind == ACT_MELEE)
                            cost = TURN_BASE * FIGHT_TIME_PCT / (100 * atk);
                        else if (g_playerActionKind == ACT_RANGED)
                            cost = TURN_BASE * FIGHT_TIME_PCT * BOW_DRAW_TIME_PCT / (10000 * rng);
                        else if (g_playerActionKind == ACT_OFFHAND)
                            cost = TURN_BASE / max(1, g_offhandSpeed); // its OWN speed, not the sword arm's (b95)
                        else
                            cost = TURN_BASE / d.player->speed;
                        cost = cost * g_playerActionTimePct / 100;
                        // (b710, owner round-60 #1: b604's second primary-weapon rider -- every
                        // MELEE swing at HIDDEN_DAGGER_TIME_PCT while the Gatito hung in the off
                        // hand -- is gone with the opener. The dagger's quickness was always the
                        // quickness of its OWN stab; the off-hand path sets that timePct itself.)
                        // b363 (owner): the gloves' SHADOW FOOTWORK -- a real step that kept
                        // the range to the nearest visible foe exactly (circling, like boxers)
                        // runs at 1.5x pace. b753 (owner round-65): no longer silent -- "make the
                        // circling speed buff appear in the right sidebar with the text STRAFE".
                        // Any action that is not a circling step drops the flag, so the readout
                        // means "you are circling RIGHT NOW", not "you circled once".
                        d.player->strafing = 0;
                        if (g_playerActionKind == ACT_MOVE
                            && (d.player->row != pRowPre || d.player->col != pColPre)
                            && playerHasEquipped(*d.player, "Mike Tyson's Gloves"))
                        {
                            Monster *ring = NULL;
                            int best = 0;
                            for (int si = 0; si < d.numMons; si++)
                            {
                                Monster &sm = d.monsters[si];
                                // b783 (owner round-75): "strafing should only work for VISIBLE
                                // enemies" -- the lit-tile test below never excluded an invisible
                                // body standing on a lit tile.
                                if (sm.dead || sm.friendly || sm.disguised || sm.invisible
                                    || sm.artifactKind == AK_DUMMY)
                                    continue;
                                if (d.player->visible[sm.row][sm.col].hardness != LIT_HARDNESS)
                                    continue;
                                int pre = max(abs(sm.row - pRowPre), abs(sm.col - pColPre));
                                if (!ring || pre < best)
                                {
                                    ring = &sm;
                                    best = pre;
                                }
                            }
                            if (ring
                                && max(abs(ring->row - d.player->row),
                                       abs(ring->col - d.player->col)) == best)
                            {
                                cost = cost * 2 / 3;
                                d.player->strafing = 1; // b753: the sidebar says STRAFE this beat
                                debugLogEvent("GLOVES strafe: circling %s at %d tiles -- footwork x1.5",
                                              cleanName(ring->name).c_str(), best);
                            }
                        }
                        // b373: a promised light step (harrier's recurve landed shot /
                        // skirmisher's greaves slipped blow) runs at the strafe's x1.5 pace.
                        // Spent by any real step, whether or not the gear is still worn.
                        if (g_fleetStep && g_playerActionKind == ACT_MOVE
                            && (d.player->row != pRowPre || d.player->col != pColPre))
                        {
                            cost = cost * 2 / 3;
                            g_fleetStep = false;
                            debugLogEvent("FLEET step spent -- footwork x1.5");
                        }
                        // b794 (owner round-76): the harrier's SPOOL -- harrierTurns counts
                        // CONSECUTIVE steps taken with the recurve in hand; HARRIER_SPOOL_STEPS
                        // of them quicken the draw arm (+HARRIER_SPOOL_ATKSPD in
                        // recomputePlayerSpeed) and ANY non-step action lets the spool out.
                        // Driven HERE, after `cost` is fixed, so the spooled shot itself was
                        // priced at the quick draw and pays the reset only afterward.
                        if (cleanName(d.player->equipment[RANGED_SLOT].name) == "Harrier's recurve")
                        {
                            bool hStepped = g_playerActionKind == ACT_MOVE
                                && (d.player->row != pRowPre || d.player->col != pColPre);
                            int hPre = d.player->harrierTurns;
                            d.player->harrierTurns = hStepped
                                ? min(HARRIER_SPOOL_STEPS, d.player->harrierTurns + 1) : 0;
                            if (hPre != d.player->harrierTurns)
                            {
                                recomputePlayerSpeed(d.player);
                                if (d.player->harrierTurns == HARRIER_SPOOL_STEPS)
                                    setMessagePassive("[the recurve hums, spooled -- the next shot comes quick]");
                                else if (hPre == HARRIER_SPOOL_STEPS)
                                    setMessagePassive("[the recurve's spool lets out]");
                                debugLogEvent("HARRIER spool %d/%d%s", d.player->harrierTurns,
                                              HARRIER_SPOOL_STEPS,
                                              d.player->harrierTurns == HARRIER_SPOOL_STEPS
                                                  ? " -- draw quickened" : "");
                            }
                        }
                        else if (d.player->harrierTurns > 0)
                        {
                            d.player->harrierTurns = 0; // the bow left the hand: nothing to spool
                            recomputePlayerSpeed(d.player);
                        }
                        // b746: the pendulum charm's OTHER half. applyPlayerAttackMods leans the even
                        // beat into the weight of the blow; the odd beat is the quick one, and this is
                        // where tempo is actually spent. The two halves alternate off totalPlayerTurns,
                        // so the charm rewards a player who notices which beat they are on -- and a
                        // wait is a legitimate way to change it.
                        if (playerHasEquipped(*d.player, "Pendulum charm")
                            && (d.totalPlayerTurns % 2) != 0)
                        {
                            cost = cost * (100 - PENDULUM_TEMPO_PCT) / 100;
                            debugLogEvent("PENDULUM quick beat -- action pace %d%%", 100 - PENDULUM_TEMPO_PCT);
                        }
                        // b373: the bastion plate reads this in calculateDamageToPlayer --
                        // "stood ground" = the just-resolved action was anything but a step.
                        d.player->stoodGround = !(g_playerActionKind == ACT_MOVE
                                                  && (d.player->row != pRowPre
                                                      || d.player->col != pColPre));
                        g_playerActionKind = ACT_MOVE;
                        g_playerActionTimePct = 100;
                        g_capThrowFlight = false; // b350: the throw flag lives one action, like the kind
                        g_offhandSpeed = OFFHAND_ACTION_SPEED;
                        toDo.turn += max(1, cost);
                    }
                    enqueue(events, toDo);
                }
                continue;
            }
        }
        // A boss moves at DOUBLE speed for the whole stretch it is invisible -- it strikes and
        // relocates twice as often while the player can't see it, making the phase-out dangerous.
        int monSpeed = toDo.entity->speed;
        {
            Monster *mv = (Monster *)toDo.entity;
            if (mv->isBoss && mv->invisible)
                monSpeed *= 2;
            // The mimic's run is desperate (batch 73): while it flees it moves at
            // MASK_FLEE_SPEED_PCT% pace -- wounded prey is fast prey.
            if (mv->artifactKind == AK_MAJORA && mv->fearTurns > 0)
                monSpeed = max(1, monSpeed * MASK_FLEE_SPEED_PCT / 100);
            // A FRENZY brute past its rage threshold moves faster (batch 77 personality) --
            // the speed rider reads the HP line live, so it kicks in the moment it's wounded
            // enough and fades if somehow healed.
            if ((mv->traits & FRENZY) && mv->spawnHP > 0
                && mv->HP * 100 < mv->spawnHP * FRENZY_HP_PCT)
                monSpeed += FRENZY_SPEED_BONUS;
            // A blow from Mike Tyson's Gloves leaves it reeling at half pace for a couple actions.
            // (b645: Meta Knight is tempo-proof -- nothing ever sets this on him, and if a stale
            // save carries one, it is simply dropped rather than honoured.)
            if (mv->slowTurns > 0 && mv->artifactKind != AK_METAKNIGHT)
            {
                monSpeed = max(1, monSpeed / 2);
                mv->slowTurns--;
            }
            else if (mv->slowTurns > 0)
            {
                mv->slowTurns = 0;
            }
            // Batch 174 (owner picked rework A -- "venom is CONTROL"): while the poison clock
            // runs, the venom drags at the legs too (VENOM_SAP_SPEED_PCT% pace). The chip
            // damage always wanted a disengage the melee-only delivery couldn't buy; now the
            // stab itself buys it -- stick them, step back, let it work.
            if (mv->poisoned > 0 && mv->artifactKind != AK_METAKNIGHT) // b645: the drag never takes on him
            {
                monSpeed = max(1, monSpeed * VENOM_SAP_SPEED_PCT / 100);
                // b187 instrumentation: the round-8 log pass couldn't verify the sap
                // empirically because nothing logged it -- one line per sapped action.
                debugLogEvent("VENOM %s drags at %d%% pace (acting at speed %d)",
                              cleanName(mv->name).c_str(), VENOM_SAP_SPEED_PCT, monSpeed);
            }
            // MkLeo (batch 117): a gorgeous parry banks two half-again-faster actions,
            // and a ledge-pinned player faces a quicker blade besides. b273: the bank
            // lives at bits 4+ of guardState (bit 0 is the LEO_ENGAGED latch -- the old
            // raw decrement ate it, killing the b222 anti-retreat mid-duel).
            if (mv->artifactKind == AK_LEO)
            {
                int surge = mv->guardState >> 4;
                if (surge > 0)
                {
                    monSpeed += monSpeed / 2;
                    mv->guardState = (mv->guardState & LEO_ENGAGED) | ((surge - 1) << 4);
                }
                if (leoLedge(d))
                    monSpeed += LEO_LEDGE_SPEED;
            }
        }
        // Two-type speed: a blow at the player was a FIGHT action -- it costs the monster
        // FIGHT_TIME_PCT of a step, symmetric with the player's swings. (The one-hit-per-
        // player-turn gate still caps how many of those blows actually land.)
        if (monFightAction)
            toDo.turn += max(1, TURN_BASE * FIGHT_TIME_PCT / (100 * monSpeed));
        else
            // b308: floor the step cost at 1 tick. A monster whose speed somehow exceeds
            // TURN_BASE (garbage/corruption) would otherwise re-enqueue at the SAME turn and
            // spin forever, starving the player's event -- the shape of a logged freeze.
            toDo.turn += max(1, TURN_BASE / monSpeed);
        toDo.nextLoc = calculateNextCell(*((Monster *)toDo.entity), d);

        enqueue(events, toDo);

        // Repaint immediately after the boss moves so its new position shows during turn
        // resolution rather than only after the player's next action. The red/white flash
        // itself is driven by the per-repaint frame tick in drawDungeon (see entityColor),
        // so it advances on every frame -- including the idle-input repaints -- independent
        // of whether the boss or player is acting.
        Monster *actingMon = (Monster *)toDo.entity;
        if (actingMon->isBoss && !actingMon->dead)
            drawDungeon(d, 1);
        // Turn pacing (batch 64, owner spec): after each VISIBLE monster's action, repaint
        // and hold a brief beat so the player can read the world's turn in ORDER instead of
        // the whole floor snapping into place at once. Only monsters that actually did
        // something the player could see (moved in/out of view, or fought) pace; capped per
        // player turn so a crowded floor can't stall the game; and skipped entirely when a
        // key is already buffered -- a player holding a movement key wants speed, not theater.
        else if (!actingMon->dead && monsterPulses < MONSTER_PULSE_CAP)
        {
            bool visNow = d.player->visible[actingMon->row][actingMon->col].hardness == LIT_HARDNESS;
            bool visPre = monPreR >= 0 && d.player->visible[monPreR][monPreC].hardness == LIT_HARDNESS;
            bool acted = monFightAction || actingMon->row != monPreR || actingMon->col != monPreC;
            // Batch 75: a monster that steps into view during its own turn is "spotted" here,
            // so the postlude's rising-edge scan doesn't count it a second time. (b700: the
            // quarter-second focus beat this edge used to buy is retired -- a monster walking
            // into view now paces exactly like one that was already there.)
            if (!(actingMon->isBoss && actingMon->invisible))
                actingMon->spottedByPlayer = visNow;
            if (acted && (visNow || visPre))
            {
                // b675 (owner round-56 #2): the old peek UNGETCH'd the waiting key, so an
                // impatient press skipped this one beat and then executed as a real move into
                // the middle of the phase. animPause EATS it instead and latches the skip, so
                // one press fast-forwards every remaining beat and buys no move at all.
                if (!animSkipping())
                {
                    monsterPulses++;
                    drawDungeon(d, 1);
                }
                // A REFLEX lunge keeps the snappier beat (a blur that lingers isn't a blur,
                // batch 71); everything else paces normally.
                animPause(monLunged ? MONSTER_DASH_DELAY_MS : MONSTER_ACTION_DELAY_MS);
            }
        }
    }
    // b614 (owner round-49 #4): winning lifts every full-screen coloration effect so the triumph
    // frame (and the end-screen recap that follows) shows the boss floor in TRUE color -- the One
    // Ring's gray veil, the jar of sand's / reaper's shroud white freeze-wash, and the gilded
    // gold-warp map-lies all fall away the instant the Dungeon Lord does.
    if (d.player)
    {
        d.player->ringVeil = 0;
        d.player->deepVeil = 0; // b684: the extra layer goes with the veil that carried it
        d.player->reaperTurns = 0;
        d.player->frozenHeartTurns = 0;
        d.player->goldWarp = 0;
    }
    playSound(SFX_WIN);
    playerWin(d, "You win! The Dungeon Lord is slain - GLORIOUS TRIUMPH!");
}
