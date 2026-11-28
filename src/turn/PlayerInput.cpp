#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <math.h> // b209: the Pixilated Crossbow's multishot fan geometry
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

// The lantern arrow's oil cell bursts wherever the shot STOPS (batch 60; hoisted to a
// helper in batch 70 so a free-aimed shot into the dark can light its landing too).
// Returns false when something already lies on that tile -- floor items don't stack.
static bool burstLanternAt(Dungeon *d, int r, int c)
{
    if (d->map[r][c].item)
        return false;
    Item *lamp = new Item();
    lamp->name = "a guttering lantern arrow "; // trailing terminator byte, per convention
    lamp->type = Light;
    lamp->color = COLOR_YELLOW;
    lamp->symbol = '*';
    lamp->rarity = 0;
    lamp->isArtifact = 0;
    lamp->special = StatRange(LANTERN_ARROW_RADIUS, 0); // its little pool of light
    lamp->weight = StatRange(1, 0);
    lamp->value = StatRange(1, 0);
    lamp->description = "The burst oil cell of a lantern arrow, still burning where it fell.";
    d->map[r][c].item = lamp;
    return true;
}

// Special-shot riders (batch 60; extracted batch 108): the AMMO carries the effect, the
// bow only delivered it. The lantern arrow bursts wherever the shot landed (corpse or
// not); leechwood drinks from corpse or survivor; barbs, fire, and the hammerhead need a
// survivor to ride. Batch 108 (owner: "arrows' special effects should apply to all
// monsters hit with heavy crossbow pierce"): boltOverpenetrate feeds its extra body
// through here too, so a fire bolt lights BOTH bodies on its line.
static void applyAmmoRiders(Dungeon *d, Monster *victim, int damage, int shotType)
{
    PC *pc = d->player;
    if (shotType == AMMO_LANTERN && burstLanternAt(d, victim->row, victim->col))
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "the lantern arrow bursts -- light pools where it fell.");
        debugLogEvent("RANGED lantern arrow lit (%d,%d)", victim->row, victim->col);
    }
    // Leechwood (batch 101): the living shaft drinks from whatever it bit -- corpse
    // or survivor -- and feeds the shooter a share of the damage as healing. It
    // cannot overheal (and never interferes with a Chug Jug overheal in progress).
    // b379 (owner): the drink is bounded by the flesh that was actually there -- overkill
    // past the victim's remaining HP feeds nothing (HP is already post-hit at this seam,
    // so what the victim HAD is HP + damage).
    if (shotType == AMMO_LEECH && damage > 0 && pc->HP < pc->maxHP)
    {
        int flesh = min(damage, victim->HP + damage);
        int drink = max(1, flesh * LEECH_ARROW_HEAL_PCT / 100);
        pc->HP = min(pc->HP + drink, pc->maxHP);
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "the leechwood drinks and feeds you %d HP. (%d/%d)",
                        drink, pc->HP, pc->maxHP);
        debugLogEvent("RANGED leechwood healed %d -> %d/%d HP", drink, pc->HP, pc->maxHP);
    }
    if (victim->HP <= 0)
        return; // the flesh-bound riders need a survivor
    if (shotType == AMMO_BARBED && victim->isBoss)
    { // Batch 184 (owner: "halberd slowing chop should not work against boss"): the barbed
      // hobble is the same exploit through the other door -- unbounded, permanent, and the
      // logged boss-kite opened with three of these (15 -> 13 -> 12 -> 11) before the hooks.
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "the barbed head snaps off against %s -- it does not slow!",
                        cleanName(victim->name).c_str());
        debugLogEvent("RANGED barbed hobble refused (the boss does not slow)");
    }
    else if (shotType == AMMO_BARBED)
    { // batch 61 (owner: the bleed read as a reskinned fire tick): the lodged
      // head HOBBLES instead -- the longbow's identity, harder, sold by the sheaf.
      // b420 (owner: "2 speed per arrow"): a flat bite, not a percent shave.
        int ns = victim->speed - BARBED_SLOW_FLAT;
        if (ns < 1)
            ns = 1;
        if (ns < victim->speed)
        {
            victim->speed = ns;
            sameTurnGate();
            // b791 (owner round-76): the limp is the message -- the number was a b734 leak.
            setMessageColor(COLOR_GREEN, "the barbed head lodges deep -- %s limps!",
                            cleanName(victim->name).c_str());
            debugLogEvent("RANGED barbed hobble %s -> speed %d", cleanName(victim->name).c_str(), ns);
        }
    }
    if (shotType == AMMO_FIRE && victim->burnTurns < BURN_TURNS)
    {
        victim->burnTurns = BURN_TURNS;
        victim->burnDmg = BURN_DMG; // full heat -- upgrades a soft torch tick (b65)
        victim->burnHotpot = 0;     // a fire arrow, not a broth scald (b151)
        // Batch 88 (owner: fire is "one-dimensional"): the flames also PANIC the mark
        // (fire-induced panic) -- it bolts for a few actions, so a burning archer can't
        // stop to shoot and a burning brute gives you room. The boss stands its ground --
        // and so do the GUARDIANS and the risen dead (batch 105, owner: "guardians immune
        // to all forms of panic"; playtest 4 routed the RINGWRAITH with one fire arrow).
        bool panicked = !victim->isBoss && victim->artifactKind == AK_NONE && !victim->isShade;
        if (panicked)
            victim->fearTurns = max(victim->fearTurns, FIRE_PANIC_TURNS);
        playSound(SFX_FLAME); // b712: fire arrows sound like fire
        sameTurnGate();
        setMessageColor(COLOR_RED, panicked ? "%s catches fire and flails in a blind panic!"
                                            : "%s catches fire!",
                        cleanName(victim->name).c_str());
        debugLogEvent("RANGED fire arrow lit %s%s", cleanName(victim->name).c_str(),
                      panicked ? " (panicked)" : "");
    }
    if (shotType == AMMO_HAMMER && !victim->isBoss && !guardianAirborne(*victim) && !leoHoldsFirm(victim)
        && victim->artifactKind != AK_ZOMG && victim->artifactKind != AK_BFB)
    { // b448: Leo won't be knocked off his stage (leoHoldsFirm prints the line + short-circuits).
      // b475 (owner round-36): the multi-cell bloons are unaffected by knockback -- sliding a
      // 2x3/1x2 anchor tile-by-tile desyncs its footprint (and canonically they don't budge).
        int kdr = victim->row > pc->row ? 1 : victim->row < pc->row ? -1 : 0;
        int kdc = victim->col > pc->col ? 1 : victim->col < pc->col ? -1 : 0;
        int thrown = 0;
        for (int step = 0; step < HAMMER_KNOCKBACK; step++)
        {
            int nr = victim->row + kdr, nc = victim->col + kdc;
            if (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL)
                break;
            if (d->map[nr][nc].hardness != 0 || d->map[nr][nc].entity)
                break;
            d->map[victim->row][victim->col].entity = NULL;
            victim->row = nr;
            victim->col = nc;
            d->map[nr][nc].entity = victim;
            thrown++;
            // b792 (owner round-76): thrown ACROSS the spikes, bitten by every tile crossed
            spikeBiteTile(d, victim, nr, nc);
            if (victim->dead)
                break;
        }
        if (thrown > 0 && !victim->dead)
        {
            sameTurnGate();
            setMessage("the blunt head throws %s back %d tile%s -- it reels!",
                       cleanName(victim->name).c_str(), thrown, thrown == 1 ? "" : "s");
            debugLogEvent("RANGED hammerhead knocked %s back %d",
                          cleanName(victim->name).c_str(), thrown);
            spikeMonsterEntered(d, victim); // batch 112: hurled onto the spikes
        }
        else if (thrown > 0)
            debugLogEvent("RANGED hammerhead: %s died on the spikes %d tile%s into the throw",
                          cleanName(victim->name).c_str(), thrown, thrown == 1 ? "" : "s");
        // b569 (owner round-45 #9): the concussion makes the mark LOSE ITS NEXT TURN regardless of
        // how far it was thrown (frozen -- no move, no attack). Boss/ZOMG/BFB/Leo already exempted.
        if (!victim->dead && !mkShrugsOffTempo(victim)) // b645: no stun sticks to Meta Knight
        {
            victim->frozen = max(victim->frozen, HAMMER_STUN_TURNS);
            if (thrown == 0)
            {
                sameTurnGate();
                setMessage("the blunt head cracks into %s -- it reels, stunned!", cleanName(victim->name).c_str());
            }
            debugLogEvent("RANGED hammerhead stunned %s for %d", cleanName(victim->name).c_str(), HAMMER_STUN_TURNS);
        }
    }
    if (shotType == AMMO_HARPOON && !victim->isBoss && !guardianAirborne(*victim) && !leoHoldsFirm(victim)
        && victim->artifactKind != AK_ZOMG && victim->artifactKind != AK_BFB)
    { // b448: the hook can't drag the planted finalist off his stage (leoHoldsFirm short-circuits).
      // b475 (owner round-36): the multi-cell bloons don't get hauled either -- a hook can't reel
      // a blimp, and dragging the anchor would desync the 2x3/1x2 footprint.
      // batch 138: the winch shaft -- the retired harpoon gun's HAUL, now on a shot any bow can
      // loose. A survivor is reeled straight toward the shooter until it stands adjacent or rock/a
      // body stops the cable; what it hauls lands off balance. (A kill skips this -- see the early
      // return above: what dies on the shaft never arrives, exactly like the old gun.)
        bool fouled = false; // b740: the haul was stopped by something, rather than having nowhere to go
        // b740 (owner round-63 #18): "harpoon arrows sometimes don't draw monsters in and just
        // say that it slammed into the enemy." WHY IT WAS EVER A THING: the cable reeled the mark
        // back along a SIGN-STEP -- diagonally until one axis lined up, then straight. That is
        // NOT the path the shaft flew. The shot traces a true Bresenham lane (animateRangedShot),
        // so a mark could be hit down a perfectly open lane and then the cable would try to drag
        // it home along a completely different route -- one the shot never checked and rock is
        // free to sit in. It broke on the first tile and the shaft "slammed home" instead.
        //
        // The haul was fighting geometry the shot had already solved, and this is b458's lesson
        // one function over: that batch replaced a sign-step with Bresenham for the PLAYER's
        // wall-haul reel (where it was overshooting the map and crashing outright) and left the
        // MONSTER haul on the old walk.
        //
        // The cable now retraces the shaft's own lane and reels the mark back down it. That lane
        // is clear of rock by construction -- the arrow flew it. It still stops on rock or a
        // body, so the two honest reasons a haul goes nowhere survive: the mark was already
        // adjacent, or something stands in the line (a friendly the shot passed over, a second
        // foe). Those two now read differently in the feed instead of sharing one message.
        int pulled = 0;
        {
            // Retrace the shaft's OWN lane, the exact walk animateRangedShot flies: from the
            // shooter outward until it reaches the mark. lane[0] is the cell beside the player,
            // lane[laneN-1] is the mark's own cell. Then reel the mark back down it.
            int laneR[64], laneC[64], laneN = 0;
            int x = pc->col, y = pc->row;
            int dx = abs(victim->col - x), sx = x < victim->col ? 1 : -1;
            int dy = -abs(victim->row - y), sy = y < victim->row ? 1 : -1;
            int err = dx + dy;
            while (laneN < 64 && !(y == victim->row && x == victim->col))
            {
                int e2 = 2 * err;
                if (e2 >= dy) { err += dy; x += sx; }
                if (e2 <= dx) { err += dx; y += sy; }
                laneR[laneN] = y; laneC[laneN] = x; laneN++;
            }
            for (int k = laneN - 2; k >= 0; k--)
            {
                int nr = laneR[k], nc = laneC[k];
                if (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL)
                    break;
                if (d->map[nr][nc].hardness != 0 || d->map[nr][nc].entity)
                {
                    fouled = true; // something stands in the line -- not "nothing to haul"
                    break;
                }
                d->map[victim->row][victim->col].entity = NULL;
                victim->row = nr;
                victim->col = nc;
                d->map[nr][nc].entity = victim;
                pulled++;
                // b792 (owner round-76): reeled ACROSS the spikes, bitten by every tile crossed
                spikeBiteTile(d, victim, nr, nc);
                if (victim->dead)
                    break;
            }
        }
        if (victim->dead)
        { // b792: the spikes ended it on the cable -- their kill line told the story
            debugLogEvent("RANGED harpoon: %s died on the spikes %d tile%s up the line",
                          cleanName(victim->name).c_str(), pulled, pulled == 1 ? "" : "s");
            return;
        }
        // b318 (owner): whether or not the cable found room to haul, what the shaft lands
        // in spends its next action tearing the barbed head loose -- one lost action
        // (frozen, the thunderclap rod's counter) plus the off-balance stagger, which
        // used to be gated behind an actual haul.
        if (!mkShrugsOffTempo(victim)) // b645: the hook still hauls him, but he loses no beat
        {
            victim->frozen += HARPOON_STUN_ACTIONS;
        }
        staggerMonster(victim, GRAPNEL_JAR_STAGGER, "grapnel haul"); // hauled off its feet, half pace
        victim->aware = true;
        sameTurnGate();
        if (pulled > 0)
            setMessage("the harpoon shaft hauls %s %d tile%s toward you -- it reels, its next move lost!",
                       cleanName(victim->name).c_str(), pulled, pulled == 1 ? "" : "s");
        else if (fouled) // b740: say WHY nothing moved -- the line is blocked, not the hook faulty
            setMessage("the cable snaps taut against something in the way -- %s reels where it stands, its next move lost!",
                       cleanName(victim->name).c_str());
        else
            setMessage("the harpoon shaft slams home -- %s reels, its next move lost!",
                       cleanName(victim->name).c_str());
        debugLogEvent("RANGED harpoon arrow hauled %s %d tiles%s (loses %d action)",
                      cleanName(victim->name).c_str(), pulled,
                      pulled == 0 ? (fouled ? " -- LINE FOULED" : " -- already adjacent") : "",
                      HARPOON_STUN_ACTIONS);
        if (pulled > 0 && !victim->dead)
            spikeMonsterEntered(d, victim); // dragged over the spikes
    }
    // b419: the dragonbone greatbow's BALLISTA rider (a WEAPON rider, not an ammo one -- any
    // shaft it looses carries the mass). b567 (owner round-45 #37): it STUNS now instead of
    // knocking back (knockback is the hammerhead arrow's job). A surviving mark struck within
    // DRAGONBONE_SLAM_RANGE reels from the shaft's mass -- Monster::chargeStunned, so its next
    // action is eaten whole (the joust's crash; melee AND a drawn shot both die). b621 names it
    // a STUN: a stagger only halves pace. Boss and airborne marks stand it.
    if (damage > 0 && !victim->dead && !victim->isBoss && !guardianAirborne(*victim)
        && cleanName(pc->equipment[RANGED_SLOT].name) == "Dragonbone greatbow"
        && !victim->chargeStunned
        && max(abs(victim->row - pc->row), abs(victim->col - pc->col)) <= DRAGONBONE_SLAM_RANGE
        && !mkShrugsOffTempo(victim)) // b645: Meta Knight rides the shaft's mass out
    {
        victim->chargeStunned = true;
        sameTurnGate();
        setMessage("the great shaft's mass STUNS %s -- its next move is lost!", cleanName(victim->name).c_str());
        debugLogEvent("RANGED dragonbone stunned %s", cleanName(victim->name).c_str());
    }
}

// The heavy crossbow's identity (batch 47): a landed bolt punches straight THROUGH its
// mark and flies the remainder of the weapon's range along the same line. The first
// b237 (owner): a projectile crit no longer speaks for itself mid-volley (the standalone
// line gated the next message on a keypress and froze pierce/multishot/ricochet cascades).
// applyPlayerAttackMods raises g_rangedCritHit instead; the shot's outcome line consumes it
// here as a leading tag. Consume-on-read so one crit stamps exactly one line.
static const char *critTag()
{
    if (g_rangedCritHit)
    {
        g_rangedCritHit = false;
        // b487 (owner round-37): a ranged crit that was the first-blood barbute's opener names it.
        if (g_firstBloodHit) { g_firstBloodHit = false; return "FIRST BLOOD, CRITICAL HIT -- "; }
        return "CRITICAL HIT -- ";
    }
    return "";
}

// monster it meets past the target takes pct% of the damage dealt (its own dodge -- and
// the ambushers' projectile-reads -- still apply). Rock stops the bolt, and at most one
// extra body is ever HIT: a bolt is not a laser. Batch 100 (owner): a dodge no longer
// stops the flight -- a ducked bolt simply keeps going down the lane to the next body
// (the primary target's dodge now routes here too, at full pct: nothing slowed the bolt).
// Batch 108 (owner): the punched-through body takes the ammo's riders too (applyAmmoRiders).
// b209: maxBodies = how many bodies past the mark the shaft may still take (the heavy
// crossbow's old punch-through used 1; the Pixilated Crossbow's PIERCING IV flies through
// PIXI_PIERCE_BODIES - 1 more at full force).
static void boltOverpenetrate(Dungeon *d, Monster *through, int dealt, int pct, int shotType,
                              int maxBodies = 1)
{
    PC *pc = d->player;
    int maxDist = rangedMaxDist(pc);
    int x = pc->col, y = pc->row;
    int x1 = through->col, y1 = through->row;
    int dx = abs(x1 - x), sx = x < x1 ? 1 : -1;
    int dy = -abs(y1 - y), sy = y < y1 ? 1 : -1;
    int err = dx + dy;
    bool past = false;
    for (;;)
    {
        // Bresenham continues past its endpoint on the same slope -- the bolt's flight line.
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x < 1 || x > MAX_USE_COL || y < 1 || y > MAX_USE_ROW)
            return; // off the map
        if (max(abs(y - pc->row), abs(x - pc->col)) > maxDist)
            return; // the bolt is spent
        if (d->map[y][x].hardness != 0)
            return; // buried in rock
        if (x == x1 && y == y1)
        {
            past = true; // beyond the first mark from the next cell on
            continue;
        }
        if (!past)
            continue;
        Monster *second = (Monster *)d->map[y][x].entity;
        if (!second || (Entity *)second == (Entity *)pc || second->dead)
            continue;
        bool dodged;
        if (monsterCannotEvade(*pc, second))
        {
            dodged = false; // b376: the counter's answer cannot be slipped -- even by a read
        }
        // b757: the deadeye's flat 60% projectile read is retired -- it PRE-AIMS instead (see the
        // constants block). It rolls an ordinary dodge like anything else now.
        else if (second->artifactKind == AK_LEO) // batch 117: the GOAT reads shafts too
            dodged = generateValue(0, 99) < LEO_ARROW_DODGE_PCT;
        else if (second->traits & REFLEX)
            dodged = generateValue(0, 99) < REFLEX_ARROW_DODGE_PCT;
        else
            dodged = rollMonsterDodge(second, *d, 0, false);
        if (dodged)
        {
            if (second->traits & REFLEX)
                reflexArrowDodgeReveal(*d, *second); // b512: flowing around it gives it away
            playSound(SFX_DODGE);
            sameTurnGate();
            setMessage("%s ducks the bolt's flight -- it flies on!",
                       cleanName(second->name).c_str());
            debugLogEvent("RANGED overpen dodged by %s (bolt flies on)", cleanName(second->name).c_str());
            continue; // batch 100: a ducked bolt keeps hunting down the lane
        }
        int dmg2 = dealt * pct / 100;
        if (dmg2 < 1)
            dmg2 = 1;
        dmg2 = applyPlayerAttackMods(d, second, dmg2);
        second->HP -= dmg2;
        flagDamageFlash(second);
        announceSneakStrike();
        if (second->HP <= 0)
        {
            playSound(SFX_KILL);
            int b = killEntity(second, d);
            d->map[second->row][second->col].entity = NULL;
            setMessage("%sthe bolt punches clean through and drops %s for %d! (+%d gold)",
                       critTag(), cleanName(second->name).c_str(), dmg2, b);
            debugLogEvent("RANGED overpen kill %s for %d (+%d gold)",
                          cleanName(second->name).c_str(), dmg2, b);
        }
        else
        {
            playSound(SFX_HIT);
            setMessage("%sthe bolt punches clean through into %s for %d! it has %s health",
                       critTag(), cleanName(second->name).c_str(), dmg2, monsterHpStr(*d, second).c_str());
            debugLogEvent("RANGED overpen hit %s for %d -> %d HP",
                          cleanName(second->name).c_str(), dmg2, second->HP);
            if (second->isBoss && (second->bossProps & BOSS_ENRAGE))
            { // an overpenetrating bolt is still a projectile landing on it
                second->speed += BOSS_ENRAGE_SPEED;
                StatRange bd = second->damage;
                bd.set_base(bd.get_base() + BOSS_ENRAGE_DMG);
                second->damage = bd;
                setMessageColor(COLOR_RED, "%s ROARS -- the stray bolt only enrages it!",
                                cleanName(second->name).c_str());
            }
        }
        // Batch 108 (owner): the bolt carried its ammo's tricks through the first body --
        // the second catches them too (fire lights it, barbs lodge, the hammer throws it).
        applyAmmoRiders(d, second, dmg2, shotType);
        if (--maxBodies <= 0)
        {
            return; // the shaft is spent on flesh
        }
    }
}

// Batch 225 (owner: "animate arrows path for all range weapons, like the glaive lord
// animation"): trace the flying shaft down its Bresenham lane from the shooter to the impact
// cell (tr,tc), a directional glyph ('-' '|' '/' '\') stepping one cell at a time and tinted
// by the AMMO in flight (the call site maps type -> color; b225/b237 palette kept). Batch 248
// (owner): the traveling '*' is reserved for the thrown glaive alone -- arrows keep their
// slash/bar shafts. b237's slower dwell stays. Only cells the player can SEE are drawn (an
// arrow into the dark isn't shown); rock or the target cell ends the flight (the impact's own
// hit-flash lands there).
// b627: glyphOverride (0 = the directional shaft) lets a non-arrow flight keep its own mark --
// the thrown torch's flame, the phosphorescent lantern's blob of algae.
static void animateRangedShot(Dungeon *d, int tr, int tc, int colorPair, char glyphOverride = 0)
{
    PC *pc = d->player;
    int dxT = tc - pc->col, dyT = tr - pc->row;
    if (dxT == 0 && dyT == 0)
    {
        return; // point-blank: nothing to trace
    }
    char glyph = glyphOverride ? glyphOverride
               : (abs(dyT) * 2 < abs(dxT)) ? '-'
               : (abs(dxT) * 2 < abs(dyT)) ? '|'
               : ((dyT >= 0) == (dxT >= 0)) ? '\\' : '/';
    int x = pc->col, y = pc->row;
    int dx = abs(tc - x), sx = x < tc ? 1 : -1;
    int dy = -abs(tr - y), sy = y < tr ? 1 : -1;
    int err = dx + dy;
    for (int steps = 0; steps < 60; steps++)
    {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x == tc && y == tr)
        {
            break; // reached the mark -- the impact flash draws there
        }
        if (x < 1 || x > MAX_USE_COL || y < 1 || y > MAX_USE_ROW)
        {
            break;
        }
        if (d->map[y][x].hardness != 0)
        {
            break; // buried in rock (a clear-LoS shot shouldn't, but guard anyway)
        }
        if (pc->visible[y][x].hardness != LIT_HARDNESS)
        {
            continue; // offscreen leg of the flight: nothing to draw
        }
        drawDungeon(*d, 1);
        attron(COLOR_PAIR(colorPair) | A_BOLD);
        mvaddch(y, x, glyph);
        attroff(COLOR_PAIR(colorPair) | A_BOLD);
        refresh();
        napms(RANGED_SHOT_ANIM_MS);
    }
    drawDungeon(*d, 1); // wipe the last in-flight frame before the shot resolves
}

// b627 (owner round-51 #3: "all ranged-like weapons which target foes far away from the user
// should de-facto use the ranged targeting system, not a naive 8-directional throw, and should
// be animated"). Three light tricks still asked for a numpad bearing and resolved on a straight
// compass ray with no flight drawn: the torch THROW, the bullseye BEAM and the phosphorescent
// GLOW SPLASH. These helpers give them the same two-stage treatment every real ranged attack
// gets -- cycle the live targets with the cursor (or 'f' to free-aim a cell), then walk the true
// Bresenham lane the shot actually travels.
//
// aimFarCell runs the picker and reports the cell the player aimed AT; traceFarLane walks the
// lane from the player through that cell (continuing along the same slope if the range outlives
// the aim point, which is what lets the beam sweep past the foe it was aimed at), recording the
// cells it crosses and the bodies standing in them. Rock and the border end it.
struct LaneCell { int r, c; };

static bool aimFarCell(Dungeon *d, const char *prompt, int *ar, int *ac)
{
    bool wantFree = false;
    Monster *mark = selectTarget(*d, prompt, 'r', false, &wantFree, true);
    if (mark)
    {
        *ar = mark->row;
        *ac = mark->col;
        return true;
    }
    if (wantFree)
    { // 'f' at the picker: swing the compass ray and take the cell it committed to
        Monster *fv = NULL;
        int fr = -1, fc = -1;
        if (!freeAimRay(d, &fv, &fr, &fc))
            return false;
        *ar = fr;
        *ac = fc;
        return true;
    }
    return false; // cancelled
}

static int traceFarLane(Dungeon *d, int ar, int ac, int range, bool stopAtBody,
                        LaneCell cells[], int cellCap, Monster *bodies[], int bodyCap, int *bodyCt)
{
    PC *pc = d->player;
    *bodyCt = 0;
    int n = 0;
    if (ar == pc->row && ac == pc->col)
        return 0; // aimed at your own feet: nothing leaves the hand
    int x = pc->col, y = pc->row;
    int dx = abs(ac - x), sx = x < ac ? 1 : -1;
    int dy = -abs(ar - y), sy = y < ar ? 1 : -1;
    int err = dx + dy;
    for (int step = 0; step < range && n < cellCap; step++)
    {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x < 1 || x > MAX_USE_COL || y < 1 || y > MAX_USE_ROW)
            break;
        if (d->map[y][x].hardness != 0)
            break; // rock stops it, as the old compass ray did
        cells[n].r = y;
        cells[n].c = x;
        n++;
        Entity *e = EntityHere(*d, y, x);
        if (e && e != (Entity *)pc && !e->dead && !((Monster *)e)->friendly)
        {
            if (*bodyCt < bodyCap)
                bodies[(*bodyCt)++] = (Monster *)e;
            if (stopAtBody)
                break; // lane discipline: the first body takes it
        }
    }
    return n;
}

// b627: light the whole lane at once for a beat -- the bullseye lantern's beam is not a
// travelling projectile, it is a line that simply IS. Only cells the player can see are drawn.
static void animateLaneFlash(Dungeon *d, const LaneCell cells[], int n, int colorPair, char glyph)
{
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(colorPair) | A_BOLD);
    for (int i = 0; i < n; i++)
        if (d->player->visible[cells[i].r][cells[i].c].hardness == LIT_HARDNESS)
            mvaddch(cells[i].r, cells[i].c, glyph);
    attroff(COLOR_PAIR(colorPair) | A_BOLD);
    refresh();
    napms(BEAM_FLASH_MS);
    drawDungeon(*d, 1);
}

// b444 (owner round-34): reel the '@' tile-by-tile from its current cell to the landing (drawn
// by coordinate, so no grid entity is needed mid-slide). Call with the origin grid cell ALREADY
// cleared; leaves pc AT the landing for the caller to commit to the grid.
// b458 (owner round-35): walk the true BRESENHAM lane, not a fixed sign-step. The harpoon
// wall-haul reels to an arbitrary free-aimed cell (|dr| != |dc|, neither zero); the old
// sign-step overshot one axis and never met (toR,toC), spinning the '@' off the map into an
// out-of-bounds map[] read (the d9 "catapult out of the map" segfault). Bresenham always
// converges to its endpoint, so the loop terminates in bounds.
static void animatePlayerReel(Dungeon *d, int toR, int toC)
{
    PC *pc = d->player;
    int y = pc->row, x = pc->col;
    int dx = abs(toC - x), sx = x < toC ? 1 : -1;
    int dy = -abs(toR - y), sy = y < toR ? 1 : -1;
    int err = dx + dy;
    while (!(y == toR && x == toC))
    {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        pc->row = y; pc->col = x;
        updateVisible(d);
        drawDungeon(*d, 1);
        napms(RANGED_SHOT_ANIM_MS);
    }
}

// The Pixilated Crossbow's MULTISHOT (b209, owner spec): the shot leaves as a FAN --
// beside the aim ray, two side rays swing PIXI_MULTI_ANGLE_DEG off it to either side,
// each sweeping a TWO-cell-wide lane out to the crossbow's range (rock stops a lane).
// The first body in each lane is marked with a blue '*' and takes a full shot of its
// own -- ammo riders and all (owner: "special arrow effects apply to all three") --
// while the whole volley spends only the one ammo the primary shot loaded.
// b498 (owner round-37): fire the two side-bolts of the fan, already resolved into side[2].
// Shared by the target-mode multishot and the free-aim variant (which fans a narrower angle).
static void pixiFireSideVolley(Dungeon *d, Monster *side[2], int mult, int shotType)
{
    PC *pc = d->player;
    if (!side[0] && !side[1])
    {
        return; // the side-bolts streak away into the dark
    }
    // Mark the fan: a blue '*' on each side-target for a beat before the volley lands.
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(COLOR_BLUE) | A_REVERSE);
    for (int s = 0; s < 2; s++)
    {
        if (side[s])
        {
            mvaddch(side[s]->row, side[s]->col, '*');
        }
    }
    attroff(COLOR_PAIR(COLOR_BLUE) | A_REVERSE);
    refresh();
    napms(160);
    for (int s = 0; s < 2; s++)
    {
        Monster *m = side[s];
        if (!m)
        {
            continue;
        }
        bool dodged; // the flat projectile-reads cover the fanned bolts too
        if (monsterCannotEvade(*pc, m))
        {
            dodged = false; // b376: the counter's answer cannot be slipped -- even by a read
        }
        else if (m->artifactKind == AK_LEO)
        {
            dodged = generateValue(0, 99) < LEO_ARROW_DODGE_PCT;
        }
        else if (guardianAirborne(*m))
        {
            dodged = generateValue(0, 99) < GARGOYLE_AIR_ARROW_DODGE_PCT;
        }
        else if (m->traits & REFLEX)
        {
            dodged = generateValue(0, 99) < REFLEX_ARROW_DODGE_PCT;
        }
        else
        {
            dodged = rollMonsterDodge(m, *d, pc->flying > 0 ? LEVITATION_ACCURACY_DROP : 0,
                                      false, true);
        }
        if (dodged)
        {
            if (m->traits & REFLEX)
                reflexArrowDodgeReveal(*d, *m); // b512: flowing around it gives it away
            playSound(SFX_DODGE);
            sameTurnGate();
            setMessage("%s slips the fanned bolt!", cleanName(m->name).c_str());
            debugLogEvent("RANGED multishot dodged by %s", cleanName(m->name).c_str());
            continue;
        }
        int dmg = calculateDamageToMonster(*pc, true) * mult / 100;
        dmg = applyPlayerAttackMods(d, m, dmg, 0, true);
        m->HP -= dmg;
        flagDamageFlash(m);
        if (m->HP <= 0)
        {
            playSound(SFX_KILL);
            int b = killEntity(m, d);
            d->map[m->row][m->col].entity = NULL;
            sameTurnGate();
            setMessage("%sthe fanned bolt drops %s for %d! (+%d gold)",
                       critTag(), cleanName(m->name).c_str(), dmg, b);
            debugLogEvent("RANGED multishot kill %s for %d (+%d gold)",
                          cleanName(m->name).c_str(), dmg, b);
        }
        else
        {
            playSound(SFX_HIT);
            sameTurnGate();
            setMessage("%sthe fanned bolt takes %s for %d! it has %s health",
                       critTag(), cleanName(m->name).c_str(), dmg, monsterHpStr(*d, m).c_str());
            debugLogEvent("RANGED multishot hit %s for %d -> %d HP",
                          cleanName(m->name).c_str(), dmg, m->HP);
            if (m->isBoss && (m->bossProps & BOSS_ENRAGE))
            { // a fanned bolt is still a projectile landing on it
                m->speed += BOSS_ENRAGE_SPEED;
                StatRange bd = m->damage;
                bd.set_base(bd.get_base() + BOSS_ENRAGE_DMG);
                m->damage = bd;
                sameTurnGate();
                setMessageColor(COLOR_RED, "%s ROARS -- the stray bolt only enrages it!",
                                cleanName(m->name).c_str());
            }
        }
        applyAmmoRiders(d, m, dmg, shotType); // the owner's rule: riders ride all three bolts
    }
}

// Target-mode multishot: the fan swings PIXI_MULTI_ANGLE_DEG off the player->primary line.
static void pixiMultishot(Dungeon *d, Monster *primary, int mult, int shotType)
{
    Monster *side[2] = { NULL, NULL };
    pixiSideTargets(d, primary, side);
    pixiFireSideVolley(d, side, mult, shotType);
}

// b498 (owner round-37): free-aim multishot -- the fan swings the NARROWER PIXI_MULTI_FREEAIM_ANGLE_DEG
// off the player->(aimR,aimC) crosshair line, so a hand-picked landing gets a tight, predictable
// spread. `center` (the body the main bolt struck, or NULL) never doubles as a side hit.
static void pixiMultishotFree(Dungeon *d, int aimR, int aimC, Monster *center, int mult, int shotType)
{
    Monster *side[2] = { NULL, NULL };
    pixiSideTargetsAt(d, aimR, aimC, PIXI_MULTI_FREEAIM_ANGLE_DEG, center, side, NULL, NULL);
    pixiFireSideVolley(d, side, mult, shotType);
}

// The enchanting table ('&', b209 owner spec): bump it on floor 1. With the crossbow in
// the PACK the book takes it and offers the choice; equipped, you only recognize the
// script; without it the glyphs merely feel familiar. Every word of it reads BLUE.
static void pixiTableInteract(Dungeon *d)
{
    PC *pc = d->player;
    bool equipped = pc->equipment[RANGED_SLOT].type != NONE
                 && cleanName(pc->equipment[RANGED_SLOT].name) == "Pixilated Crossbow";
    int packIdx = -1;
    for (int i = 0; i < pc->itemCt; i++)
    {
        if (cleanName(pc->inventory[i].name) == "Pixilated Crossbow")
        {
            packIdx = i;
        }
    }
    if (equipped)
    {
        setMessageColor(COLOR_BLUE,
            "This strange, ornate table has a book mounted on it, the pages turning on their own. You recognize the glyphs on the pages as the same language on your crossbow.");
        return;
    }
    if (packIdx < 0)
    {
        setMessageColor(COLOR_BLUE,
            "This strange, ornate table has a book mounted on it, the pages turning on their own with strange glyphs that feel familiar to you.");
        return;
    }
    clear();
    attron(COLOR_PAIR(COLOR_BLUE));
    int r = 2;
    mvprintw(r++, 4, "This strange, ornate table has a book mounted on it, the pages turning on");
    mvprintw(r++, 4, "their own. You recognize the glyphs on the pages as the same language on");
    mvprintw(r++, 4, "your crossbow and place the weapon on the table. As you do, two glyphs");
    mvprintw(r++, 4, "suddenly morph into recognizable words - \"pierce\" and \"multi\".");
    r++;
    mvprintw(r++, 4, "Which do you choose?  [p]ierce   [m]ulti   ('q' steps away)");
    attroff(COLOR_PAIR(COLOR_BLUE));
    refresh();
    int k;
    while ((k = gameGetch()) != 'p' && k != 'm' && k != 'q' && k != '-')
        ;
    if (k == 'q' || k == '-')
    {
        return; // the pages keep turning; the table waits
    }
    bool pierce = k == 'p';
    pc->pixiEnchant = pierce ? 1 : 2;
    pc->tableState = 2; // the table's work is done -- the '&' fades with the glow
    Item &cb = pc->inventory[packIdx];
    cb.speed = StatRange(PIXI_ENCH_ATKSPD, 0); // b265: keeps the draw at +6 (attack speed 16) --
                                             // the "Quick Charge III" box is flavor now; the
                                             // real speed play is the 'l' preload, not a bump
    cb.description += "\n\nA holographic box hovers above it:\n";
    cb.description += pierce ? "   piercing IV\n" : "   multishot\n"; // b216: no brackets (owner)
    cb.description += "   Quick Charge III\n   Unbreaking III\n   Mending";
    playSound(SFX_ENCHANT); // b216: the enchanting table's own cue
    clear();
    attron(COLOR_PAIR(COLOR_BLUE));
    r = 2;
    mvprintw(r++, 4, "You touch the word, and a purple glow fills the room. When it subsides, the");
    mvprintw(r++, 4, "crossbow is shimmering in that same soft purple. As you pick it up, a");
    mvprintw(r++, 4, "holographic box appears above it:");
    r++;
    mvprintw(r++, 8, "%s", pierce ? "piercing IV" : "multishot"); // b216: no brackets (owner)
    mvprintw(r++, 8, "Quick Charge III");
    mvprintw(r++, 8, "Unbreaking III");
    mvprintw(r++, 8, "Mending");
    r++;
    mvprintw(r++, 4, "(press a key)");
    attroff(COLOR_PAIR(COLOR_BLUE));
    refresh();
    gameGetch();
    debugLogEvent("PIXI enchanted: %s (draw -> %d)", pierce ? "PIERCING IV" : "MULTISHOT",
                  PIXI_ENCH_ATKSPD);
}

// b785 (owner round-75 #21): the aimed thrust's light -- flashPierceLane's beat over a TRACED
// lane (Bresenham cells, not a fixed bearing). Each cell wears the angle of the step that
// reached it; white is the weapon's own range, red is the ruthless gauntlets' trailing tile.
static void flashLaneCells(Dungeon *d, const LaneCell cells[], int n, int whiteTiles)
{
    if (n <= 0)
        return;
    drawDungeon(*d, 1);
    for (int i = 0; i < n; i++)
    {
        int pr = i == 0 ? d->player->row : cells[i - 1].r;
        int pcc = i == 0 ? d->player->col : cells[i - 1].c;
        int dr = cells[i].r - pr, dc = cells[i].c - pcc;
        char glyph = (dr == 0) ? '-' : (dc == 0) ? '|' : ((dr > 0) == (dc > 0)) ? '\\' : '/';
        int pair = i < whiteTiles ? COLOR_WHITE : COLOR_RED;
        attron(COLOR_PAIR(pair) | A_BOLD);
        mvaddch(cells[i].r, cells[i].c, glyph);
        attroff(COLOR_PAIR(pair) | A_BOLD);
    }
    refresh();
    napms(PIERCE_FLASH_MS);
    drawDungeon(*d, 1); // restore the frame
}

// The lunging REACH THRUST, shared by 'a' (the halberd) and 's' (the war pike -- batch
// 102, owner: "bind pike lunge to 's' to properly denote it's a two-handed ability").
// b785 (owner round-75 #21): REWORKED from a numpad bearing to an AIMED drive. The player
// picks a MARK like ranged fire does; the thrust traces the real Bresenham lane to it (so a
// body that sits off the pure diagonal but inside the haft's range is finally a legal
// target) and covers the weapon's FULL range: 1 + its pierce ATTR tiles (playerThrustRange
// -- the Skewering war pike drives 2, the Halberd 4; the ruthless gauntlets still add
// their trailing tile at their usual price). EVERY body standing in the lane is struck,
// each with its own dodge roll; rock still stops steel. Returns true if the action spent
// the turn, false if refused free of charge.
static bool reachThrust(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->flying > 0)
    {
        setMessage("no footing to lunge from up in the air.");
        return false;
    }
    int range = playerThrustRange(pc);
    if (range <= 0)
    {
        setMessage("only a piercing weapon (a pike, a halberd) has the reach for that.");
        return false;
    }
    bool ruthless = hasRuthlessGauntlets(pc);
    int laneRange = range + (ruthless ? 1 : 0);
    Monster *mark = selectTarget(*d, "reach thrust - input 'q' to cancel and 's' to drive the thrust into the '*'",
                                 's', false, NULL, true);
    move(MESSAGE_ROW, 0);
    clrtobot();
    if (!mark)
        return false; // the picker's own notice stands; no turn spent
    LaneCell cells[32];
    Monster *bodies[16];
    int bodyCt = 0;
    int nCells = traceFarLane(d, mark->row, mark->col, laneRange, false, cells, 32, bodies, 16, &bodyCt);
    int markAt = -1;
    for (int i = 0; i < nCells; i++)
        if (cells[i].r == mark->row && cells[i].c == mark->col)
            markAt = i;
    if (markAt < 0)
    {
        setMessage("%s stands beyond the haft's reach.", cleanName(mark->name).c_str());
        return false; // an empty lunge spends no turn
    }
    g_playerActionKind = ACT_MELEE; // two-type speed: the lunge is arm-work
    // b304 (owner): a REACH weapon is long enough to strike the gargoyle while it wheels
    // aloft -- no airborne pass-beneath here; every body just rolls its ordinary dodge.
    g_maskSneakHit = false;
    std::string firstName = cleanName(mark->name);
    int hits = 0, slain = 0, bountyTot = 0, totDmg = 0, dodgedCt = 0;
    std::string lastSurvHP = "0";
    Monster *survBoss = NULL;
    int survBossDmg = 0;
    Monster *survPrimary = NULL;
    int survPrimaryDmg = 0; // the blow that landed on it (gloves' ropes bonus, b65)
    StrikeLedger thrust; // b268: a mid-thrust teleport can't re-enter the lane
    // b651: the whole lunge lights up. White is the haft's own range; the red tail is the
    // extra tile the ruthless gauntlets drive it to.
    flashLaneCells(d, cells, nCells, range);
    for (int i = 0; i < nCells; i++)
    {
        Entity *tgt = EntityHere(*d, cells[i].r, cells[i].c);
        if (tgt && tgt != (Entity *)pc)
        {
            Monster *defender = (Monster *)tgt;
            if (!defender->dead && !defender->friendly && !thrust.has(defender))
            {
                thrust.add(defender);
                if (rollMonsterDodge(defender, *d))
                    dodgedCt++;
                else
                {
                    int dmg = applyPlayerAttackMods(d, defender, calculateDamageToMonster(*pc, false));
                    // Batch 80 (owner): a war pike's reach thrust hits 25% softer than a
                    // point-blank stab -- a spear at arm's length has less behind it. (The
                    // halberd, the other reach weapon, is unaffected; its 's' is its trick.)
                    if (weaponIs(pc, "Skewering war pike"))
                        dmg = max(1, dmg * PIKE_REACH_DMG_PCT / 100);
                    if (ruthless && i >= range) // b651: the gauntlets' trailing tile
                        dmg = max(1, dmg * RUTHLESS_PIERCE_PCT / 100);
                    tgt->HP -= dmg;
                    flagDamageFlash(tgt);
                    totDmg += dmg;
                    hits++;
                    if (tgt->HP <= 0)
                    {
                        bountyTot += killEntity(tgt, d);
                        slain++;
                        d->map[cells[i].r][cells[i].c].entity = NULL;
                    }
                    else
                    {
                        lastSurvHP = monsterHpStr(*d, defender);
                        if (defender->isBoss)
                        {
                            survBoss = defender;
                            survBossDmg = dmg;
                        }
                        if (defender == mark)
                        {
                            survPrimary = defender;
                            survPrimaryDmg = dmg;
                        }
                    }
                }
            }
        }
    }
    announceSneakStrike(); // sneakstrike callout sits ABOVE the thrust summary
    playSound(slain > 0 ? SFX_KILL : (hits > 0 ? SFX_HIT : SFX_DODGE));
    if (hits == 0)
        setMessage("your lunging thrust whiffs -- %d foe%s dodged!", dodgedCt, dodgedCt == 1 ? "" : "s");
    else if (hits <= 1)
    {
        if (slain > 0)
            setMessage("you lunge and run %s through for %d damage -- slain! (+%d gold)",
                       firstName.c_str(), totDmg, bountyTot);
        else
            setMessage("you lunge and run %s through for %d damage! it has %s health",
                       firstName.c_str(), totDmg, lastSurvHP.c_str());
    }
    else if (slain > 0)
        setMessage("your lunging thrust pierces %d foes for %d damage -- %d slain! (+%d gold)",
                   hits, totDmg, slain, bountyTot);
    else
        setMessage("your lunging thrust pierces %d foes for %d damage!", hits, totDmg);
    debugLogEvent("MELEE reach-thrust (mark at %d of %d lane cells) hit %d, slain %d, dodged %d, %d dmg, +%d gold",
                  markAt + 1, nCells, hits, slain, dodgedCt, totDmg, bountyTot);
    // Same rider rules as the melee pierce path: gloves launch the surviving mark,
    // and a counterstriking boss can still answer a blade only two tiles long.
    if (survPrimary && !survPrimary->dead)
        maybeGloveKnockback(d, survPrimary, survPrimaryDmg);
    if (survBoss)
        bossCounterstrike(d, survBoss, survBossDmg);
    maskAttackReveal(*d);
    return true; // the thrust spends the turn in place
}

// The Soulsword's directional cleaving WAVE, shared by 's' (off-hand free) and 'a'
// (batch 313, owner: "vorpal blade thrust doesn't work properly -- it should display the
// red flash same as a normal attack in the direction the player specifies after the 'a'
// press, in the same 3x3 grid of damage"): 'a' used to fall through to the generic
// reachThrust above, where the blade's big SPECIAL die (its cleave budget) read as a
// pierce LANE -- the blow resolved single-file with no flash and no 3x3. Both keys now
// ask a direction and hand the faced tile to the shared resolveVorpalCleave: the same
// 3x3 flash (ORANGE since b321), the same 3x3 of damage, soul bleed and riders included.
// A committed swing -- it spends the turn even into empty air.
static bool vorpalWave(Dungeon *d)
{
    PC *pc = d->player;
    printw("The Soulsword hums -- cleave which direction? (numpad; 'q' cancels)");
    refresh();
    int vk, vdr = 0, vdc = 0;
    for (vk = gameGetch(); vk != 'q' && vk != '-' && vk != ESC_KEY && !keyToDir(vk, &vdr, &vdc); vk = gameGetch())
        ;
    move(MESSAGE_ROW, 0);
    clrtobot();
    if (vk == 'q' || vk == '-' || vk == ESC_KEY)
        return false;
    g_playerActionKind = ACT_MELEE;
    g_maskSneakHit = false;
    resolveVorpalCleave(d, pc->row + vdr, pc->col + vdc);
    maskAttackReveal(*d);
    return true;
}

// ---- the ARTIFACT ABILITY key 'a' (batch 105, owner) ---------------------------------
// One key fires whatever equipped artifact has an active ability. Each body below returns
// true if the action spent the turn, false if it refused free of charge.

// The Wicked Lasers(R) Torch's FULL NOVA flash: everything the rays reach blazes white
// for a beat (the chainmail's dazzle flash, recolored). Batch 108: the reach is the ray
// rule (wickedRayReaches) -- infinite down open lanes, a tile or two into the stone that
// lines them -- so the flash paints exactly what the burst touches, and no deeper.
static void flashNovaArea(Dungeon *d)
{
    PC *pc = d->player;
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(COLOR_WHITE) | A_REVERSE);
    for (int rr = 1; rr <= MAX_USE_ROW; rr++)
        for (int cc = 1; cc <= MAX_USE_COL; cc++)
        {
            if (!wickedRayReaches(d, pc->row, pc->col, rr, cc))
                continue;
            mvaddch(rr, cc, flashGlyphAt(d, rr, cc)); // b829: one glyph rule for every flash
        }
    attroff(COLOR_PAIR(COLOR_WHITE) | A_REVERSE);
    refresh();
    napms(DAZZLE_FLASH_MS);
    drawDungeon(*d, 1);
}

// The FULL NOVA itself (batch 105; reach reworked batch 108, owner: "instead of
// disrespecting stone entirely, it slightly pierces stone"): all 4100 lumens at once,
// RAYCAST. Every monster a ray reaches -- infinitely far down open ground, at most
// WICKED_STONE_PIERCE cells into rock -- is blinded for WICKED_NOVA_BLIND_TURNS of its
// actions and COOKS for WICKED_NOVA_BURN_TURNS x WICKED_NOVA_BURN_DMG. A body two rooms
// over behind real stone keeps its eyes. Shares the held-light cooldown clock.
static bool wickedNova(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->lightCooldown > 0)
    {
        setMessage("the torch's capacitors are still charging -- %d more action%s.",
                   pc->lightCooldown, pc->lightCooldown == 1 ? "" : "s");
        return false;
    }
    int caught = 0;
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &nm = d->monsters[i];
        if (nm.dead || nm.disguised || nm.friendly)
            continue; // a lying mimic keeps its eyes shut; the partner shields his
        if (!wickedRayReaches(d, pc->row, pc->col, nm.row, nm.col))
            continue;
        nm.dazzled = WICKED_NOVA_BLIND_TURNS;
        nm.burnTurns = max(nm.burnTurns, WICKED_NOVA_BURN_TURNS);
        nm.burnDmg = max(nm.burnDmg, WICKED_NOVA_BURN_DMG);
        nm.burnHotpot = 0; // the Wicked nova, not a broth scald (b151)
        nm.aware = true; // 4100 lumens leaves no doubt where you stand
        flagDamageFlash(&nm);
        caught++;
    }
    pc->lightCooldown = WICKED_NOVA_COOLDOWN;
    playSound(SFX_DAZZLE);
    flashNovaArea(d);
    if (caught > 0)
        setMessageColor(COLOR_WHITE, "FULL NOVA! %d monster%s reel%s away blinded -- and cooking!",
                        caught, caught == 1 ? "" : "s", caught == 1 ? "s" : "");
    else
        setMessage("the nova washes every lane bone-white -- nothing in its rays to catch.");
    debugLogEvent("NOVA wicked torch caught %d (raycast)", caught);
    return true;
}

// b407 (owner): the artifact-'a' toggle for the Wicked Lasers beam's passive sear. Dialing the
// heat DOWN (usually with Majora's Mask on) silences the beam's b406 stealth-breaking alert;
// this turns it back UP. Free -- costs no turn (it's a setting, not an act).
static bool torchHeatToggle(Dungeon *d)
{
    PC *pc = d->player;
    pc->torchHeatOff = !pc->torchHeatOff;
    if (pc->torchHeatOff)
        setMessageColor(COLOR_CYAN, "You dial the beam down to a soft glow -- it lights your way without giving you away.");
    else
        setMessageColor(COLOR_RED, "You crank the Wicked Lasers beam back to full -- it sears every lane again (and gives you away).");
    debugLogEvent("TORCH heat toggled %s via 'a'", pc->torchHeatOff ? "OFF" : "ON");
    return false; // a setting, not an action -- no turn spent
}

// (b611's lightAbilityName table is retired with b748: no light answers 's' any more, so
//  there is nothing for the weapon-vs-light chooser to name -- or to choose between.)

// The Cloak of Levitation's liftoff, moved off 'v' (batch 105). b323 (owner rework): it
// flies on the METER now -- whatever wind is banked (PC::flightMeter) becomes the flight;
// cloakCooldown holds only the 100-action full-depletion collapse. Intelligent monsters
// with line of sight at this instant SEE the liftoff (knowsFlier) and will run; Pikachu
// rides the SHOULDER instead of being recalled (b126 retired) -- he keeps his turns and
// his thunderbolt, position synced to the flier, off the entity grid until landing.
static bool cloakLiftoff(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->depth < 1)
    {
        setMessage("the cloak sees no danger here and refuses the theatrics.");
        return false;
    }
    if (pc->cloakCooldown > 0)
    { // b323: the full-depletion collapse -- it returns at FULL when this runs out
        setMessage("the cloak hangs utterly spent -- %d more action%s before it flies again.",
                   pc->cloakCooldown, pc->cloakCooldown == 1 ? "" : "s");
        return false;
    }
    if (pc->flightMeter <= 0)
    { // belt-and-braces: depletion always sets the lockout above
        setMessage("the cloak has no wind left -- give it a few strides to breathe.");
        return false;
    }
    // b323: mark WHO watched the liftoff -- judged BEFORE the player leaves the grid, so
    // monsterSeesPlayer still reads normally. Intelligent watchers will flee the flier.
    // b355 (owner: "intelligent monsters only ever don't see the player in the air if the
    // player started flying OUTSIDE their vision range then came in"): the grant is by
    // RANGE now, not by an unbroken sightline at the exact instant -- a hunter that was
    // AWARE of you doesn't forget mid-corner, and a clever thing close enough to hear the
    // cloak snap taut puts it together wall or no wall. Only a monster that was far away
    // AND oblivious meets the flier cold (and stays oblivious until struck, as ever).
    int watchers = 0;
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &wm = d->monsters[i];
        if (wm.dead || wm.friendly || wm.disguised)
            continue;
        int cheb = max(abs(wm.row - pc->row), abs(wm.col - pc->col));
        if ((wm.traits & INTELLIGENCE)
            && (wm.aware || cheb <= wm.visionRange || monsterSeesPlayer(wm, *d)))
        {
            wm.knowsFlier = true;
            watchers++;
        }
    }
    pc->flying = pc->flightMeter;
    d->map[pc->row][pc->col].entity = NULL; // airborne: off the entity grid until landing
    // b323 (owner): "let pikachu fly on player's shoulder" -- off the grid, alive, turns
    // intact (his zap ranges from the flier's position; the sync lives in runGame).
    {
        Monster *pk = findPikachu(*d);
        if (pk && !pk->dead)
        {
            if (d->map[pk->row][pk->col].entity == (Entity *) pk)
                d->map[pk->row][pk->col].entity = NULL;
            pk->row = pc->row;
            pk->col = pc->col;
            sameTurnGate();
            setMessageColor(COLOR_YELLOW, "Pikachu scrambles onto your shoulder as the ground drops away!");
        }
    }
    debugLogEvent("FLIGHT liftoff at (%d,%d) depth %d (%d points, %d watchers)",
                  pc->row, pc->col, pc->depth, pc->flying, watchers);
    playSound(SFX_MAGIC); // b712: the cloak lifting you is a working, not a sidestep
    setMessageColor(COLOR_GREEN,
                    "The Cloak of Levitation sweeps you into the air! (%d flight -- 'a' lands, '5' or a bump strikes)",
                    pc->flying);
    if (watchers > 0)
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "some monsters still see you and are starting to run away!");
    }
    // Batch 239 (owner): airborne, the quartet rises with you -- out of everything's reach.
    // (glaiveHalo skips its shave while flying; this line rides the liftoff announcement.)
    if (cleanName(pc->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet")
    {
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "Your glaives float above monsters' heads.");
    }
    return true;
}

// b324 (owner rework): the One Ring's 'a' -- slip half into the wraith-world, or back out.
// While the veil is up: +ONE_RING_VEIL_EVA_PCT evasion (50% total with the ring's own 20),
// no monster can PLACE the player (they feel a presence -- see updateMonsterAwareness /
// calculateNextCell -- and the player's own attack pins onlookers), the whole map drains to
// gray (drawDungeon's sweep), and the Ring drinks ONE_RING_VEIL_DRAIN HP per action.
// Slipping it either way is the turn.
static bool oneRingVeilToggle(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->ringVeil)
    {
        pc->ringVeil = 0;
        pc->deepVeil = 0; // b684 (#11): taking the Ring off spends the extra layer -- the NEXT
                          // veil is an ordinary one, and the world can sense the player again
        // The pins are veil-session state -- with the veil down plain sight rules again,
        // so clear them for a fresh start the next time the world goes gray.
        for (int i = 0; i < d->numMons; i++)
        {
            d->monsters[i].knowsVeiled = false;
        }
        playSound(SFX_MAGIC); // b712 (the veil going UP keeps SFX_SNEAK -- that one is right)
        debugLogEvent("VEIL down at (%d,%d) depth %d (%d/%d HP)",
                      pc->row, pc->col, pc->depth, pc->HP, pc->maxHP);
        setMessageColor(COLOR_YELLOW, "You force the Ring quiet. Color floods back into the world -- and the world can see you again.");
        return true;
    }
    pc->ringVeil = 1;
    playSound(SFX_SNEAK);
    debugLogEvent("VEIL up at (%d,%d) depth %d (%d/%d HP)",
                  pc->row, pc->col, pc->depth, pc->HP, pc->maxHP);
    setMessageColor(GRAY_PAIR, "You let the Ring have its way. The world drains to ash-gray -- nothing can see you, but everything near FEELS you. (the Ring drinks %d HP a turn; 'a' slips it back)",
                    ONE_RING_VEIL_DRAIN);
    return true;
}

// Batch 249 (owner): trace a green spark from (r0,c0) to (r1,c1) one cell at a time at the
// arrow's dwell (RANGED_SHOT_ANIM_MS), so the thrown glaive's flight reads at the SAME speed as
// a bow shot instead of blinking body-to-body. The waypoint cell itself is skipped (its
// body-flash / rest marker draws there). Mirrors animateRangedShot's Bresenham walk -- the
// glaive is the lone '*' projectile (b248). Batch 251 (owner: "3-5 zombies through I just
// don't see the animation anymore"): the spark is SELF-LUMINOUS -- an artifact's glow, drawn
// through dark cells too. The b121 lit-only rule cut a deep horde chain off mid-flight the
// moment it left the player's light radius; now the glow itself is watched sailing through
// the dark (the terrain beneath stays fogged -- only the spark shows).
static void animateGlaiveLeg(Dungeon *d, int r0, int c0, int r1, int c1)
{
    if (r0 == r1 && c0 == c1)
    {
        return;
    }
    int x = c0, y = r0;
    int dx = abs(c1 - x), sx = x < c1 ? 1 : -1;
    int dy = -abs(r1 - y), sy = y < r1 ? 1 : -1;
    int err = dx + dy;
    for (int steps = 0; steps < 60; steps++)
    {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x == c1 && y == r1)
        {
            break; // reached the waypoint -- its own flash draws there
        }
        if (x < 1 || x > MAX_USE_COL || y < 1 || y > MAX_USE_ROW)
        {
            break;
        }
        drawDungeon(*d, 1);
        attron(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
        mvaddch(y, x, '*');
        attroff(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
        refresh();
        napms(RANGED_SHOT_ANIM_MS);
    }
}

// b322 (owner): Captain America's Shield's RICOCHET THROW ('a'). One frame of the disc in
// flight. b533 (owner round-42): the disc is only PAINTED where the player can currently see
// it AND on open floor -- so it never appears to "fly through stone" (the return leg soars
// over rock by design: "it always finds your hand, by whatever road it pleases") and vanishes
// once it rounds a corner out of sightline. The trajectory itself reads the true map, so it
// never actually misroutes; this only governs what the player watches.
static void capThrowFrame(Dungeon *d, int r, int c)
{
    // Off-screen leg (out of the light) or a cell of rock: show nothing and don't pause --
    // the disc simply isn't watched there (animateRangedShot's offscreen-leg skip).
    if (d->player->visible[r][c].hardness != LIT_HARDNESS || d->map[r][c].hardness != 0)
        return;
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(COLOR_BLUE) | A_BOLD);
    mvaddch(r, c, 'o');
    attroff(COLOR_PAIR(COLOR_BLUE) | A_BOLD);
    refresh();
    napms(RANGED_SHOT_ANIM_MS);
}

// Rotate a unit bearing 45 degrees (rot = +1 clockwise / -1 counter-clockwise).
static void rotateBearing45(int *dr, int *dc, int rot)
{
    static const int ring[8][2] = { {-1,0}, {-1,1}, {0,1}, {1,1}, {1,0}, {1,-1}, {0,-1}, {-1,-1} };
    for (int i = 0; i < 8; i++)
    {
        if (ring[i][0] == *dr && ring[i][1] == *dc)
        {
            int j = (i + rot + 8) % 8;
            *dr = ring[j][0];
            *dc = ring[j][1];
            return;
        }
    }
}

// A 90-degree bank toward a handedness (two 45s).
static void bankBearing90(int *dr, int *dc, int hand)
{
    rotateBearing45(dr, dc, hand);
    rotateBearing45(dr, dc, hand);
}

// Turn the bearing off a hard obstacle. b350 (owner: "the bounce should somewhat make
// sense -- it can be bent beyond the laws of physics, not blatantly deny them"):
//   - a GLANCING wall (diagonal flight, exactly one orthogonal neighbor blocked) flips
//     the blocked component, as ever;
//   - anything hit HEAD-ON -- a flat wall, a square corner, a body -- throws the disc
//     STRAIGHT BACK the way it came... once per flight. The straight reversal is safe
//     because the flight STOPS on re-entering the hand;
//   - a SECOND would-be reversal banks 90 toward the hand instead: two reversals on a
//     lane that misses the hand is exactly the pre-b338 back-and-forth oscillator.
// b357 (owner: "the 16 angles... almost always it's the same path for each of the 8
// directions"): the reversal rule made the two banks of a bearing near-identical (hand
// only ever mattered on a rare SECOND reversal). Each bearing's second arc is the CURVE
// now: every head-on banks 90 toward its hand instead of ringing straight back -- a
// genuinely different, wall-walking trick line. The TRUE arc (curve=false) keeps b350's
// straight-back grammar unchanged.
static void capBounce(int *dr, int *dc, int hand, bool blockV, bool blockH, bool curve,
                      bool *reversedOnce)
{
    if (*dr != 0 && *dc != 0 && blockV != blockH)
    {
        if (blockV) { *dr = -*dr; }
        else        { *dc = -*dc; }
    }
    else if (curve)
    {
        bankBearing90(dr, dc, hand);
    }
    else if (!*reversedOnce)
    {
        *reversedOnce = true;
        *dr = -*dr;
        *dc = -*dc;
    }
    else
    {
        bankBearing90(dr, dc, hand);
    }
}

#define CAP_PATH_MAX 128
#define CAP_HIT_MAX 32
struct CapHit { std::string name; int dmg; bool slain; int bounty; bool dodged; std::string hpAfter; };
struct CapShot
{
    int pathR[CAP_PATH_MAX], pathC[CAP_PATH_MAX], pathN; // the drawn arc (advanced cells)
    Monster *hit[CAP_HIT_MAX]; int hitN;                 // the foes it cracks, in order (preview marks)
    CapHit log[12]; int nLog;                            // per-foe detail (commit)
    int hits, slain, totDmg, bountyTot;
};

// One live body under the flying disc -- shared by the outbound legs and the b369 return
// lane. The preview (commit == false) marks it a guaranteed crack; the real throw rolls its
// dodge (per PASS -- b357), wounds it, logs it, and banks any kill. Returns true if the body
// was CRACKED (a hard surface to this pass), false if it ducked.
static bool capStrike(Dungeon *d, Monster *m, bool commit, CapShot *s, StrikeLedger *struck,
                      int mr, int mc)
{
    // b811 (owner round-79 #3): the disc thrown from behind Majora's Mask is an AMBUSH like any
    // other. This path never touched the sneak machinery -- its own dodge roll bypassed
    // rollMonsterDodge's no-slip rule, and its flat damage bypassed applyMaskSneak's bonus and
    // callout -- so the one artifact whose whole trick is throwing from cover was the one attack
    // that got nothing for it. Asked BEFORE the dodge, because applyMaskSneak consumes the shroud.
    bool sneak = commit && playerSneakOn(*d, m);
    bool dodged = false;
    if (commit)
    { // b357: rolled per PASS -- a body that ducked an earlier pass rolls anew here
      // (b376: unless the evade-counter aims here -- that pass cannot be slipped)
        dodged = (sneak && !(m->traits & TELEPATHY)) // b358's rule, on this path at last: a body
                     ? false                         // that never saw the disc cannot duck it
                     : monsterCannotEvade(*d->player, m)
                     ? false
                     : (m->traits & REFLEX)
                           ? generateValue(0, 99) < REFLEX_ARROW_DODGE_PCT
                           : generateValue(0, 99) < monsterDodgePct(*m, *d->player, true, true);
    }
    // Roll the wound first: the ronin shade PARRIES a sneakstrike outright (-1), and a parried
    // blow must leave no damage line behind -- it has already spoken for itself.
    int dmg = 0;
    bool parried = false;
    if (commit && !dodged)
    {
        dmg = StatRange(CAP_THROW_DMG_LO, CAP_THROW_DMG_SPREAD).roll();
        // b839: the disc rolls its own flat damage and never passes applyPlayerAttackMods, so it
        // cracked an untouchable Champion like anything else. It rings off him now -- the callout
        // speaks for it, so it takes the parried road (no wound, no damage line in the tally).
        if (championGlances(d, m, dmg, "Cap's thrown shield", true))
        {
            parried = true;
            dmg = 0;
        }
        else
        {
            int sn = applyMaskSneak(d, m, dmg);
            if (sn < 0) { parried = true; dmg = 0; }
            else        { dmg = sn; }
        }
    }
    if (!dodged) { struck->add(m); } // parried or not, the disc rings off a braced body
    if (s->hitN < CAP_HIT_MAX) { s->hit[s->hitN++] = m; }
    if (commit && !parried)
    {
        CapHit &h = s->log[s->nLog < 12 ? s->nLog++ : 11];
        h.name = cleanName(m->name);
        h.dodged = dodged;
        h.dmg = 0; h.slain = false; h.bounty = 0;
        if (!dodged)
        {
            m->HP -= dmg;
            flagDamageFlash(m);
            m->aware = true;
            s->hits++;
            s->totDmg += dmg;
            h.dmg = dmg;
            if (m->HP <= 0)
            {
                h.slain = true;
                h.bounty = killEntity(m, d);
                d->map[mr][mc].entity = NULL;
                s->slain++;
                s->bountyTot += h.bounty;
            }
            else
            {
                h.hpAfter = monsterHpStr(*d, m);
            }
            playSound(SFX_HIT);
        }
    }
    return !dodged;
}

// b338/b339 (owner): one thrown-disc flight, shared by the aim PREVIEW and the real throw.
//   commit == false: a deterministic dry run -- every hostile foe is a hard surface the disc
//     bounces off (no RNG, no damage). Fills s->pathR/pathC (the arc to draw) and s->hit[] (the
//     foes it will crack, in order), so the aim loop shows both.
//   commit == true: the real throw -- each foe rolls to dodge. A HIT cracks it and bounces
//     the disc off it exactly as previewed; a DODGE lets the disc sail ON THROUGH, and the flight
//     re-solves live from there (the trajectory diverges from the preview -- owner spec). Applies
//     damage, animates, fills s->log and the tallies.
// Walls ricochet (b338); the flight stops the instant it re-enters the hand. b369 (owner: "it
// can return to the player from a different path than what it started on, and should"): a
// flight that spends its budget aloft comes home on a FRESH straight lane from wherever it
// died to the hand -- soaring over stone (vibranium disobeys physics, not loyalty), dipping
// to strike fresh bodies on open floor along the way, bouncing off NOTHING on the trip back.
// b350 (owner: "I've seen the shield go through already hit enemies"): a STRUCK body
// stays a SOLID surface for the rest of the flight -- later passes bounce off it again, they just
// pay no second damage. b357 (owner): a body that DODGED is glided over on THAT pass only -- any
// later pass of the flight rolls its dodge afresh (the b350 duck ledger is gone).
// b357 range: each LEG flies at most CAP_THROW_RANGE tiles; every bounce refreshes the budget.
// b357 lock-on: `lock` (a visible foe within CAP_THROW_RANGE) sends the first leg down the
// SIGHT-LINE to it -- a Bresenham lane, not necessarily a compass bearing -- with dr/dc kept
// live per step, so the hit (or anything met on the way) hands the bounce physics a bearing.
// An off-lane lock therefore never returns by straight line: the disc comes off the body on
// the reversed last bearing and bounces its way home (owner spec).
static void capFlight(Dungeon *d, int dr0, int dc0, int hand, bool curve, Monster *lock,
                      bool commit, CapShot *s)
{
    PC *pc = d->player;
    int r = pc->row, c = pc->col, dr = dr0, dc = dc0, bounces = 0;
    int legLeft = CAP_THROW_RANGE; // b357: this leg's remaining travel
    bool home = false, reversedOnce = false;
    StrikeLedger struck; // bodies already cracked (or preview-marked): solid, damage spent
    bool lockActive = lock != NULL; // b357: the sight-line leg's Bresenham cursor
    int bx = pc->col, by = pc->row, bdx = 0, bdy = 0, bsx = 0, bsy = 0, berr = 0;
    if (lockActive)
    {
        bdx = abs(lock->col - bx); bsx = bx < lock->col ? 1 : -1;
        bdy = -abs(lock->row - by); bsy = by < lock->row ? 1 : -1;
        berr = bdx + bdy;
    }
    s->pathN = 0; s->hitN = 0; s->nLog = 0;
    s->hits = s->slain = s->totDmg = s->bountyTot = 0;
    if (commit)
    {
        g_playerActionKind = ACT_RANGED;
        g_maskSneakHit = false;
        playSound(SFX_RANGED);
    }
    for (int steps = 0; steps < CAP_THROW_MAX_STEPS && bounces <= CAP_THROW_MAX_BOUNCES
                        && legLeft > 0;)
    {
        int nr, nc;
        if (lockActive)
        { // next cell down the sight-line; the step's own bearing becomes the live dr/dc
            int e2 = 2 * berr, nx = bx, ny = by;
            if (e2 >= bdy) { berr += bdy; nx += bsx; }
            if (e2 <= bdx) { berr += bdx; ny += bsy; }
            dr = ny - by;
            dc = nx - bx;
            bx = nx;
            by = ny;
            nr = ny;
            nc = nx;
        }
        else
        {
            nr = r + dr;
            nc = c + dc;
        }
        bool wall = (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL
                     || d->map[nr][nc].hardness != 0);
        Monster *m = NULL;     // a live hostile body: crack it (or mark it, in preview)
        Monster *solid = NULL; // an already-struck body: still a wall of flesh, no new damage
        if (!wall)
        {
            Entity *e = EntityHere(*d, nr, nc);
            if (e && e != (Entity *) pc && e != (Entity *) d->shopkeeper)
            {
                Monster *cand = (Monster *) e;
                if (!cand->dead && !cand->friendly && !cand->disguised)
                {
                    if (struck.has(cand)) { solid = cand; }
                    else                  { m = cand; } // fresh OR once-dodged: rolls again (b357)
                }
            }
        }
        if (wall)
        { // stone: grid ricochet -- the disc turns in place against the wall
            int odr = dr, odc = dc;
            // b473 (owner round-36) / b486 (owner round-37: "still doesn't always go out and
            // return when thrown in a straight line at an object perpendicular to the throw"): a
            // STRAIGHT throw on the default arc whose FIRST contact -- wall OR body -- is met while
            // the disc is still on its ORIGINAL bearing simply reverses and comes home. No glance,
            // no curve. Keying off (dr==dr0 && dc==dc0) instead of lock==NULL means an ON-AXIS
            // locked target reverses cleanly too, while an off-lane sight-line (bearing diverged)
            // keeps the bounce-home trick line. The curve arc and any post-bounce ricochet keep
            // the fun. (See the twin guards in the solid/crack branches below.)
            if (bounces == 0 && !curve && dr == dr0 && dc == dc0)
            {
                dr = -dr; dc = -dc;
                reversedOnce = true;
            }
            else
            {
                bool bV = (r + dr < 1 || r + dr > MAX_USE_ROW || d->map[r + dr][c].hardness != 0);
                bool bH = (c + dc < 1 || c + dc > MAX_USE_COL || d->map[r][c + dc].hardness != 0);
                capBounce(&dr, &dc, hand, bV, bH, curve, &reversedOnce);
            }
            bounces++;
            legLeft = CAP_THROW_RANGE; // b357: a bounce starts a fresh leg
            lockActive = false;
            // b350: a REVERSAL that fires while the disc still sits in the hand cell (the
            // wall/foe was ADJACENT) is the catch itself -- without this the reversed disc
            // stepped out the far side of the player and toured the room (owner report:
            // "aimed at a wall directly in front of you... traces a path around the room").
            if (dr == -odr && dc == -odc && r == pc->row && c == pc->col) { home = true; break; }
            continue;
        }
        if (solid)
        { // b350: an already-cracked body still blocks the lane -- ring off it, no new wound
            int odr = dr, odc = dc;
            // b486 (owner round-37): a straight throw's FIRST head-on contact with a body reverses
            // clean home, exactly like the wall case above.
            if (bounces == 0 && !curve && dr == dr0 && dc == dc0) { dr = -dr; dc = -dc; reversedOnce = true; }
            else capBounce(&dr, &dc, hand, false, false, curve, &reversedOnce);
            bounces++;
            legLeft = CAP_THROW_RANGE;
            lockActive = false;
            if (commit) { capThrowFrame(d, r, c); }
            if (dr == -odr && dc == -odc && r == pc->row && c == pc->col) { home = true; break; }
            continue;
        }
        if (m)
        {
            if (capStrike(d, m, commit, s, &struck, nr, nc))
            { // a solid crack: the disc rings off the body and comes off it like a wall
                int odr = dr, odc = dc;
                // b486 (owner round-37): a straight throw that CRACKS its first head-on body
                // reverses clean home (owner: "at an object perpendicular to the throw").
                if (bounces == 0 && !curve && dr == dr0 && dc == dc0) { dr = -dr; dc = -dc; reversedOnce = true; }
                else capBounce(&dr, &dc, hand, false, false, curve, &reversedOnce);
                bounces++;
                legLeft = CAP_THROW_RANGE;
                lockActive = false;
                if (commit) { capThrowFrame(d, r, c); }
                if (dr == -odr && dc == -odc && r == pc->row && c == pc->col) { home = true; break; }
                continue;
            }
            // dodged: it ducks under the disc, which sails ON THROUGH -- the arc diverges from
            // here (fall through to the advance, gliding over the crouched body; a later pass
            // through this cell rolls its dodge again -- b357)
        }
        r = nr;
        c = nc;
        steps++;
        legLeft--; // b357: travel spends the leg
        if (lockActive && r == lock->row && c == lock->col) { lockActive = false; } // ducked under it
        if (s->pathN < CAP_PATH_MAX) { s->pathR[s->pathN] = r; s->pathC[s->pathN] = c; s->pathN++; }
        if (commit) { capThrowFrame(d, r, c); }
        if (r == pc->row && c == pc->col) { home = true; break; } // caught it -- done
    }
    if (!home)
    { // budget spent aloft: it boomerangs home -- and b369 (owner) the trip back owes the
      // outbound arc NOTHING. A fresh straight lane from wherever the flight died to the
      // hand: it soars OVER stone (loyalty, not physics), dips to strike on open floor --
      // fresh bodies roll their dodge (b357 grammar), struck ones are soared over -- and
      // nothing bounces it off its way home. The catch is still guaranteed.
        int hdx = abs(pc->col - c), hsx = c < pc->col ? 1 : -1;
        int hdy = -abs(pc->row - r), hsy = r < pc->row ? 1 : -1;
        int herr = hdx + hdy;
        while (r != pc->row || c != pc->col)
        {
            int e2 = 2 * herr;
            if (e2 >= hdy) { herr += hdy; c += hsx; }
            if (e2 <= hdx) { herr += hdx; r += hsy; }
            if (r == pc->row && c == pc->col) { break; } // the hand cell is appended below
            bool openFloor = r >= 1 && r <= MAX_USE_ROW && c >= 1 && c <= MAX_USE_COL
                             && d->map[r][c].hardness == 0;
            if (openFloor)
            {
                Entity *e = EntityHere(*d, r, c);
                if (e && e != (Entity *) pc && e != (Entity *) d->shopkeeper)
                {
                    Monster *cand = (Monster *) e;
                    if (!cand->dead && !cand->friendly && !cand->disguised && !struck.has(cand))
                    {
                        capStrike(d, cand, commit, s, &struck, r, c);
                    }
                }
            }
            if (s->pathN < CAP_PATH_MAX) { s->pathR[s->pathN] = r; s->pathC[s->pathN] = c; s->pathN++; }
            if (commit) { capThrowFrame(d, r, c); }
        }
        if (s->pathN < CAP_PATH_MAX) { s->pathR[s->pathN] = pc->row; s->pathC[s->pathN] = pc->col; s->pathN++; }
    }
}

// b338 (owner): FREE-AIM the trick shot. The player walks the 16 candidate paths (numpad
// picks a bearing; tapping the same bearing flips between its TRUE arc and its CURVE arc --
// genuinely different lines since b357), each drawn in full with the foes it will crack
// picked out, and commits with enter. b357 (owner: "if a monster is visible, the free-aim
// should always be able to directly target it"): 't' LOCKS a visible foe within
// CAP_THROW_RANGE (tap again to cycle); the disc flies the sight-line to it, and any
// bearing key frees the aim again. b339: the preview treats every foe as a HARD BOUNCE
// SURFACE; on the real throw a foe that DODGES lets the disc sail through instead, and the
// flight re-solves live from there. A committed throw -- it spends the turn.
static bool capShieldThrow(Dungeon *d)
{
    PC *pc = d->player;
    static const int BEAR[8][2] = { {-1,0}, {-1,1}, {0,1}, {1,1}, {1,0}, {1,-1}, {0,-1}, {-1,-1} };
    static int aimDir = 4, aimVar = 0; // remembered between throws (starts due south)
    static CapShot shot; // static: the path/hit/log arrays are fat for a stack frame
    Monster *lockPick = NULL; // b357: the locked foe -- never remembered between throws
    bool noReach = false;     // 't' found nothing to lock this pass
    bool warpFuzz = false;    // b366: 't' refused -- the gold-warp corrupts the picker
    for (;;)
    {
        int hand = aimVar ? 1 : -1; // the two banks: clockwise vs counter-clockwise
        capFlight(d, BEAR[aimDir][0], BEAR[aimDir][1], hand, aimVar == 1, lockPick, false, &shot);
        drawDungeon(*d, 1);
        // b350 (owner): the tracer shows only what the player can SEE -- arc cells and
        // victim marks outside the current light are simply not drawn (the simulation
        // still runs the full flight; the plan beyond your torchlight is yours to trust).
        attron(COLOR_PAIR(COLOR_BLUE) | A_BOLD);
        for (int i = 0; i + 1 < shot.pathN; i++) // every cell but the final hand
        {
            if (shot.pathR[i] == pc->row && shot.pathC[i] == pc->col) { continue; }
            if (pc->visible[shot.pathR[i]][shot.pathC[i]].hardness != LIT_HARDNESS) { continue; }
            mvaddch(shot.pathR[i], shot.pathC[i], '.');
        }
        attroff(COLOR_PAIR(COLOR_BLUE) | A_BOLD);
        attron(COLOR_PAIR(COLOR_RED) | A_BOLD | A_REVERSE);
        for (int i = 0; i < shot.hitN; i++)
        {
            if (pc->visible[shot.hit[i]->row][shot.hit[i]->col].hardness != LIT_HARDNESS) { continue; }
            mvaddch(shot.hit[i]->row, shot.hit[i]->col, shot.hit[i]->symbol); // the foes the arc will crack
        }
        attroff(COLOR_PAIR(COLOR_RED) | A_BOLD | A_REVERSE);
        move(MESSAGE_ROW, 0);
        clrtoeol();
        if (lockPick)
        {
            printw("locked on %s - 't' cycles targets, a bearing frees the aim, enter throws, 'q' cancels",
                   cleanName(lockPick->name).c_str());
        }
        else
        {
            printw("aim the ricochet - numpad bearings (tap: flip the bank), 't' locks a foe%s, enter throws, 'q' cancels",
                   warpFuzz ? " (you don't know what's real!)" : noReach ? " (none in reach)" : "");
        }
        refresh();
        noReach = false;
        warpFuzz = false;
        int k = gameGetch();
        if (k == 'q' || k == '-' || k == ESC_KEY)
        {
            drawDungeon(*d, 1);
            return false;
        }
        if (k == '\n' || k == '\r' || k == KEY_ENTER)
        {
            break;
        }
        if (k == 't')
        { // b357: lock (or cycle) a visible foe within the disc's reach
            if (pc->goldWarp > 0)
            { // b366 (owner): no trusting a mark through the gilding -- free-aim only
                lockPick = NULL;
                warpFuzz = true;
                continue;
            }
            Monster *list[64];
            int nList = 0;
            for (int i = 0; i < d->numMons && nList < 64; i++)
            {
                Monster &tm = d->monsters[i];
                if (tm.dead || tm.friendly || tm.disguised) { continue; }
                if (pc->visible[tm.row][tm.col].hardness != LIT_HARDNESS) { continue; }
                if (max(abs(tm.row - pc->row), abs(tm.col - pc->col)) > CAP_THROW_RANGE) { continue; }
                list[nList++] = &tm;
            }
            if (nList == 0)
            {
                lockPick = NULL;
                noReach = true;
            }
            else
            {
                int cur = -1;
                for (int i = 0; i < nList; i++)
                {
                    if (list[i] == lockPick) { cur = i; }
                }
                lockPick = list[(cur + 1) % nList];
            }
            continue;
        }
        int ndr = 0, ndc = 0;
        if (keyToDir(k, &ndr, &ndc))
        {
            int nd = aimDir;
            for (int i = 0; i < 8; i++)
            {
                if (BEAR[i][0] == ndr && BEAR[i][1] == ndc) { nd = i; }
            }
            if (lockPick)         { lockPick = NULL; aimDir = nd; aimVar = 0; } // free the aim
            else if (nd == aimDir) { aimVar ^= 1; }
            else                  { aimDir = nd; aimVar = 0; }
        }
    }
    move(MESSAGE_ROW, 0);
    clrtobot();
    // b350 (owner): the throw is one-armed disc work -- a held brace SURVIVES it (the
    // postlude's "both hands to the shot" ranged stance-drop skips this action), and the
    // catch line below says the guard is still up.
    g_capThrowFlight = true;
    capFlight(d, BEAR[aimDir][0], BEAR[aimDir][1], aimVar ? 1 : -1, aimVar == 1, lockPick, true, &shot);
    drawDungeon(*d, 1);
    maskAttackReveal(*d);
    announceSneakStrike(); // b811: the callout sits ABOVE the disc's damage lines, as everywhere
    sameTurnGate();
    // b530 (owner round-42): "shield cracks message appears twice -- keep only the one which
    // specifies the monster." The per-foe log below names each foe it cracked; the old
    // "cracks into N foes for X" summary printed on TOP of it, so a single-foe throw read the
    // hit twice. Keep only the two NO-HIT summaries here (nothing struck / all read it); when
    // the disc actually cracks someone, the named per-foe lines are the whole report.
    if (shot.hits == 0 && shot.nLog == 0)
        setMessage("the shield ricochets around the hall and sails back to your hand.");
    else if (shot.hits == 0)
        setMessage("every foe reads the disc in flight -- it returns to your hand unblooded.");
    debugLogEvent("CAPTHROW dir %d var %d%s%s | %d cells | hit %d, slain %d, %d dmg, +%d gold",
                  aimDir, aimVar, lockPick ? " lock " : "",
                  lockPick ? cleanName(lockPick->name).c_str() : "",
                  shot.pathN, shot.hits, shot.slain, shot.totDmg, shot.bountyTot);
    for (int hi = 0; hi < shot.nLog; hi++)
    {
        sameTurnGate();
        if (shot.log[hi].dodged)
            setMessage("%s reads the disc and ducks -- it sails on through, off its predicted line!", shot.log[hi].name.c_str());
        else if (shot.log[hi].slain)
            setMessage("the shield cracks into %s for %d -- slain! (+%d gold)",
                       shot.log[hi].name.c_str(), shot.log[hi].dmg, shot.log[hi].bounty);
        else
            setMessage("the shield cracks into %s for %d! (%s HP)",
                       shot.log[hi].name.c_str(), shot.log[hi].dmg, shot.log[hi].hpAfter.c_str());
    }
    if (pc->blocking)
    { // b350 (owner): thrown from a raised guard, it comes home to a raised guard
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "The shield snaps back to your wrist, ready to defend!");
    }
    return true;
}

// The Glaive Lord's throw (batch 107, owner spec): pick a mark like any bow (or free-aim a
// bearing); the lane's FIRST body takes the first cut, then the glaive leaps body to body --
// nearest fresh monster within GLAIVE_BOUNCE_RADIUS it can SEE from where it stands (Bresenham
// sight, so it never crosses stone) -- until none are left, and falls where the last one stood
// ("Fallen glaive"; walking over it with the quartet reclaims it). An empty lane simply
// clatters to the floor at the ray's end: the one way it ever touches a wall.
static bool glaiveThrow(Dungeon *d)
{
    PC *pc = d->player;
    bool freeAim = false;
    Monster *first = NULL;
    int restR = -1, restC = -1;
    Monster *mark = selectTarget(*d, "throw the glaive - '4'/'6'/arrows cycle targets, 'r' throws, 'f' free-aims, 'q' cancels", 'r', true, &freeAim, true);
    if (mark)
    {
        Monster *inLane = firstMonsterOnRay(d, mark->row, mark->col);
        first = inLane ? inLane : mark; // lane discipline: the first body takes it
    }
    else if (freeAim)
    {
        if (!freeAimRay(d, &first, &restR, &restC))
            return false; // cancelled at the compass
    }
    else
        return false; // cancelled at the picker
    g_maskSneakHit = false;
    g_playerActionKind = ACT_RANGED;
    Monster *visited[64];
    int nv = 0, hits = 0, slain = 0, totDmg = 0, bounty = 0;
    Monster *cur = first;
    // Batch 250 (owner: "nothing interrupts it until it is done"): the flight is ATOMIC. Clear
    // the target prompt off the row, then HOLD every message the hits raise -- a Ring of the
    // Great Library identify, a pinned foe's "caught dead to rights" savage blow (both fire on
    // ranged hits and are NOT the crit they look like) -- in the coalescer, so none of them can
    // gate a keypress or overwrite the row mid-animation. They flush together the moment the
    // spark lands (msgCoalesceEnd), before the throw's own outcome line.
    clearMessage();
    msgCoalesceBegin();
    playSound(SFX_RANGED); // b252 (owner): the throw sounds as it leaves the hand
    // Batch 121 (owner): ANIMATE the ricochet. Batch 249 (owner): the flight is now traced
    // cell-by-cell at the arrow's dwell and INTERLEAVED with the hits -- the spark flies to a
    // body, bites, then leaps on. Two fixes in one: it reads at bow speed (the owner's "match
    // arrows" note), and a crit-kill can no longer make it appear to SKIP a hop -- the leg INTO
    // a body is drawn before that body is resolved/removed, so the whole path always shows.
    // (Ranged crits stay silent via g_rangedCritHit and surface only on the summary line, so
    // nothing gates a keypress mid-flight.)
    int fromR = pc->row, fromC = pc->col;
    while (cur && nv < 64)
    {
        int br = cur->row, bc = cur->col;
        visited[nv++] = cur;
        restR = br;
        restC = bc;
        cur->aware = true;
        animateGlaiveLeg(d, fromR, fromC, br, bc); // the spark's flight into this body
        fromR = br;
        fromC = bc;
        // b251 (owner: the horde ricochet "fast-forwards"/"cuts off"): the spark LANDS on the
        // body for a real beat BEFORE the blow resolves. Adjacent bodies have no leg cells to
        // draw, so this dwell alone paces a packed-horde chain (at the 34ms leg dwell a 16-body
        // chain blurred past in half a second) -- and striking first put the '*' on an already-
        // emptied cell when the hit killed, which read as the animation skipping. Like the leg,
        // the beat draws in the dark too (self-luminous; b121's lit-only rule cut deep chains).
        if (br >= 1 && br <= MAX_USE_ROW && bc >= 1 && bc <= MAX_USE_COL)
        {
            drawDungeon(*d, 1);
            attron(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
            mvaddch(br, bc, '*');
            attroff(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
            refresh();
            napms(GLAIVE_BODY_BEAT_MS);
        }
        bool dodgedIt = monsterCannotEvade(*pc, cur)
                            ? false // b376: the counter's answer cannot be slipped
                            : (cur->traits & REFLEX)
                                  ? generateValue(0, 99) < REFLEX_ARROW_DODGE_PCT
                                  : rollMonsterDodge(cur, *d, 0, false, true);
        // b252 (owner: "damage sound effects aren't playing, but kill ones are"): every body
        // sounds ON ITS BEAT -- hit thunk, kill thud, or dodge whiff. Only kills spoke during
        // the flight before; non-kill hits waited for one blanket SFX_HIT after the whole
        // animation, so a low-kill chain flew in silence. (playSound's 90ms same-effect rate
        // limit still thins a dense same-sound run -- that's its anti-churn job.)
        if (!dodgedIt)
        {
            int gdmg = applyPlayerAttackMods(d, cur, calculateDamageToMonster(*pc, true), 0, true);
            cur->HP -= gdmg;
            flagDamageFlash(cur);
            totDmg += gdmg;
            hits++;
            if (cur->HP <= 0)
            {
                playSound(SFX_KILL);
                bounty += killEntity(cur, d);
                d->map[cur->row][cur->col].entity = NULL;
                slain++;
            }
            else
            {
                playSound(SFX_HIT);
                // b277 (owner): the cut keeps costing -- a maxHP-scaled BLEED (linear:
                // 150 HP bleeds 5/turn, 300+ caps at 10) for the next 4 of its actions.
                // b719 (owner round-62 #5: "glaive lord bleed should not stack -- hitting the same
                // enemy with the glaive multiple times only refreshes the bleed counter"). It is a
                // REFRESH and nothing else, stated here so it stays one: both fields are ASSIGNED,
                // never added to, so a second gash restarts the four actions at the same per-action
                // toll instead of doubling either. The toll is drawn from spawnHP (the body's own
                // maximum, fixed at spawn), so re-cutting a foe cannot raise it as its HP falls.
                // The chain cannot double-dip inside one throw either -- `visited` retires each
                // body it bites. Logged both ways so a run's log shows which one happened.
                int gash = cur->spawnHP > 0 ? cur->spawnHP : cur->HP;
                bool alreadyBleeding = cur->bleedTurns > 0;
                cur->bleedTurns = GLAIVE_BLEED_TURNS;
                cur->bleedPerTurn = clamp(gash / GLAIVE_BLEED_DIVISOR, 1, GLAIVE_BLEED_CAP);
                debugLogEvent("BLEED %s the gash on %s -- %d/action for %d of its actions",
                              alreadyBleeding ? "REFRESHED" : "opened",
                              cleanName(cur->name).c_str(), cur->bleedPerTurn, cur->bleedTurns);
            }
        }
        else
        {
            playSound(SFX_DODGE);
        }
        // the glaive reads the room: the nearest fresh body it can SEE from this one
        Monster *next = NULL;
        int best = 1 << 20;
        for (int i = 0; i < d->numMons; i++)
        {
            Monster &nm2 = d->monsters[i];
            if (nm2.dead || nm2.disguised || nm2.friendly)
                continue;
            bool seen = false;
            for (int v = 0; v < nv; v++)
                if (visited[v] == &nm2)
                {
                    seen = true;
                    break;
                }
            if (seen)
                continue;
            int cheb = max(abs(nm2.row - restR), abs(nm2.col - restC));
            if (cheb > GLAIVE_BOUNCE_RADIUS || cheb >= best)
                continue;
            if (!clearLineOfSight(*d, restR, restC, nm2.row, nm2.col))
                continue;
            best = cheb;
            next = &nm2;
        }
        cur = next;
    }
    // An empty lane (free-aim into open air): still fly the shaft out to where it falls.
    if (nv == 0 && restR >= 1 && restR <= MAX_USE_ROW && restC >= 1 && restC <= MAX_USE_COL)
    {
        animateGlaiveLeg(d, pc->row, pc->col, restR, restC);
    }
    drawDungeon(*d, 1); // wipe the last in-flight frame before the outcome resolves
    msgCoalesceEnd(); // b250: flight done -- release the held combat lines (one box), THEN the outcome
    // b528 (owner round-41): a revealed Master Kohga taken with the thrown glaive gets his own
    // whip-around callout ("you twirl a glaive absentmindedly...") -- no-op for any other target
    // (glaiveThrow otherwise leaves ordinary masked sneaks uncalled, as before).
    announceKohgaRangedSneak(pc, -1);
    if (restR < 1 || restR > MAX_USE_ROW || restC < 1 || restC > MAX_USE_COL)
    { // free-aim ray never left the player's side (boxed in): keep the glaive in hand
        setMessage("no room to throw -- the glaive stays with its sisters.");
        return false;
    }
    // it falls where the flight ended -- expanding search for an item-free floor cell,
    // and if the whole floor is somehow covered, it simply returns to the hand.
    int dr = -1, dc = -1;
    for (int rad = 0; rad <= 10 && dr < 0; rad++)
        for (int rr = restR - rad; rr <= restR + rad && dr < 0; rr++)
            for (int cc = restC - rad; cc <= restC + rad && dr < 0; cc++)
            {
                if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                    continue;
                if (max(abs(rr - restR), abs(cc - restC)) != rad)
                    continue;
                if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].item)
                    continue;
                if (d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>')
                    continue; // never bury a staircase
                dr = rr;
                dc = cc;
            }
    if (dr >= 0)
    {
        const Item *tmpl = NULL;
        for (size_t i = 0; i < d->errorCheck.size() && !tmpl; i++)
            if (cleanName(d->errorCheck.at(i).name) == "Fallen glaive")
                tmpl = &d->errorCheck.at(i);
        if (tmpl)
        {
            d->map[dr][dc].item = new Item();
            *d->map[dr][dc].item = *tmpl;
            pc->glaiveOut = 1;
        }
    }
    if (nv == 0)
    {
        playSound(SFX_DODGE); // the empty-lane clatter; a chain's bodies each sounded on their beat (b252)
    }
    // Batch 121 (owner): if it came to rest out of sight, name the cardinal bearing it flew.
    // Batch 251 (owner): the bearing now rides the OUTCOME LINE itself -- the old separate
    // "you lose sight" line held the outcome behind a "(press a key)" gate the instant the
    // last frame wiped, which read as the animation freezing/being cancelled (and a deep
    // horde chain rests out of sight almost every throw).
    int fr = dr >= 0 ? dr : restR, fc = dc >= 0 ? dc : restC;
    char offTail[48] = "";
    if (fr >= 1 && fr <= MAX_USE_ROW && fc >= 1 && fc <= MAX_USE_COL
        && d->player->visible[fr][fc].hardness != LIT_HARDNESS)
    {
        const char *ns = fr < pc->row ? "north" : (fr > pc->row ? "south" : "");
        const char *ew = fc < pc->col ? "west" : (fc > pc->col ? "east" : "");
        if (ns[0] || ew[0])
        {
            snprintf(offTail, sizeof(offTail), ", out of sight to the %s%s", ns, ew);
        }
    }
    if (slain > 0)
        setMessageColor(COLOR_GREEN, "%sthe glaive sings through %d bod%s for %d -- %d slain! (+%d gold) -- and falls to the floor%s.",
                        critTag(), nv, nv == 1 ? "y" : "ies", totDmg, slain, bounty, offTail);
    else if (hits > 0)
        setMessageColor(COLOR_GREEN, "%sthe glaive carves through %d bod%s for %d and falls to the floor%s.",
                        critTag(), nv, nv == 1 ? "y" : "ies", totDmg, offTail);
    else if (nv > 0)
        setMessage("the glaive is slipped %d time%s and clatters to the floor%s.", nv, nv == 1 ? "" : "s", offTail);
    else
        setMessage("the glaive finds nothing and clatters off the stone%s.", offTail);
    debugLogEvent("GLAIVE throw: %d chained, %d hit, %d slain, %d dmg (+%d gold), rests (%d,%d)",
                  nv, hits, slain, totDmg, bounty, dr, dc);
    maskAttackReveal(*d);
    return true; // the throw spends the turn
}

// Batch 129 (owner): recall the fallen glaive with 'a'. When its marker lies within
// GLAIVE_RECALL_RANGE tiles, the quartet calls its sister home -- no walk required. Costs
// the turn. Returns false (no turn spent) if there is nothing to recall or it is too far.
static bool glaiveRecall(Dungeon *d)
{
    PC *pc = d->player;
    if (!pc->glaiveOut)
    {
        setMessage("all four glaives are already with you.");
        return false;
    }
    int gr = -1, gc = -1;
    for (int i = 1; i <= MAX_USE_ROW && gr < 0; i++)
        for (int j = 1; j <= MAX_USE_COL && gr < 0; j++)
            if (d->map[i][j].item && cleanName(d->map[i][j].item->name) == "Fallen glaive")
            {
                gr = i;
                gc = j;
            }
    if (gr < 0)
    { // glaiveOut set but no marker here -- it fell on another floor (recall is floor-local)
        setMessage("the fallen glaive lies on another floor -- you cannot call it up the stairs.");
        return false;
    }
    if (max(abs(gr - pc->row), abs(gc - pc->col)) > GLAIVE_RECALL_RANGE)
    {
        setMessage("the fallen glaive is too far to call back -- get within %d tiles of it.", GLAIVE_RECALL_RANGE);
        return false;
    }
    delete d->map[gr][gc].item;
    d->map[gr][gc].item = NULL;
    pc->glaiveOut = 0;
    // b375 (owner): no bow-shot sound on the recall -- a called blade isn't a loosed one.
    // The flight speaks per body (hit/kill/dodge beats) and the catch is the SFX_PICKUP below.
    // Batch 262 (owner: "returning glaive call should hit monsters en route"): the recalled
    // glaive is a THROWN blade in reverse -- it carves every body between where it fell and
    // the hand that calls it. Walk the Bresenham lane from the fallen cell back to the
    // player, animating the spark leg-by-leg and biting each fresh monster it crosses (same
    // damage path as glaiveThrow). ATOMIC like the throw: hold the hit lines in the coalescer
    // so nothing gates a keypress mid-flight.
    g_maskSneakHit = false;
    g_playerActionKind = ACT_RANGED;
    clearMessage();
    msgCoalesceBegin();
    int hits = 0, slain = 0, totDmg = 0, bounty = 0;
    int x = gc, y = gr;
    int dx = abs(pc->col - x), sx = x < pc->col ? 1 : -1;
    int dy = -abs(pc->row - y), sy = y < pc->row ? 1 : -1;
    int err = dx + dy;
    int fromR = gr, fromC = gc;
    StrikeLedger carved; // b268: a mid-flight teleport can't be carved twice (the throw's
                         // visited[] list already guards the outbound legs the same way)
    for (int guard = 0; guard < 64; guard++)
    {
        if (x == pc->col && y == pc->row)
            break; // home
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x < 1 || x > MAX_USE_COL || y < 1 || y > MAX_USE_ROW)
            break;
        if (x == pc->col && y == pc->row)
            break; // the last cell is the hand itself -- no strike there
        animateGlaiveLeg(d, fromR, fromC, y, x);
        fromR = y;
        fromC = x;
        Entity *e = d->map[y][x].entity;
        if (!e || e == (Entity *)pc || e->dead)
            continue;
        Monster *cur = (Monster *)e;
        if (cur->friendly || cur->disguised)
            continue; // Pikachu and a lurking mimic are passed over, like the throw
        if (carved.has(cur))
            continue; // b268: already bitten on this flight, wherever it now stands
        carved.add(cur);
        cur->aware = true;
        drawDungeon(*d, 1);
        attron(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
        mvaddch(y, x, '*');
        attroff(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
        refresh();
        napms(GLAIVE_BODY_BEAT_MS);
        bool dodgedIt = monsterCannotEvade(*pc, cur)
                            ? false // b376: the counter's answer cannot be slipped
                            : (cur->traits & REFLEX)
                                  ? generateValue(0, 99) < REFLEX_ARROW_DODGE_PCT
                                  : rollMonsterDodge(cur, *d, 0, false, true);
        if (!dodgedIt)
        {
            int gdmg = applyPlayerAttackMods(d, cur, calculateDamageToMonster(*pc, true), 0, true);
            cur->HP -= gdmg;
            flagDamageFlash(cur);
            totDmg += gdmg;
            hits++;
            if (cur->HP <= 0)
            {
                playSound(SFX_KILL);
                bounty += killEntity(cur, d);
                d->map[cur->row][cur->col].entity = NULL;
                slain++;
            }
            else
            {
                playSound(SFX_HIT);
            }
        }
        else
        {
            playSound(SFX_DODGE);
        }
    }
    drawDungeon(*d, 1);
    msgCoalesceEnd();
    playSound(SFX_PICKUP);
    if (slain > 0)
        setMessageColor(COLOR_GREEN, "%sthe glaive tears home through %d bod%s for %d -- %d slain! (+%d gold) -- the quartet is whole.",
                        critTag(), hits, hits == 1 ? "y" : "ies", totDmg, slain, bounty);
    else if (hits > 0)
        setMessageColor(COLOR_GREEN, "%sthe glaive carves back through %d bod%s for %d -- the quartet is whole.",
                        critTag(), hits, hits == 1 ? "y" : "ies", totDmg);
    else
        setMessageColor(COLOR_GREEN, "the fallen glaive tears loose and streaks back to your hand -- the quartet is whole.");
    debugLogEvent("GLAIVE recalled via 'a' from (%d,%d): %d hit, %d slain, %d dmg, +%d gold",
                  gr, gc, hits, slain, totDmg, bounty);
    return true; // spends the turn
}

// Batch 129: is the fallen glaive close enough to answer an 'a' recall right now? (Quartet
// equipped, a glaive afield, and its marker within GLAIVE_RECALL_RANGE tiles on THIS floor.)
static bool glaiveRecallable(Dungeon *d)
{
    PC *pc = d->player;
    if (!pc->glaiveOut)
        return false;
    if (!(pc->equipment[RANGED_SLOT].type != NONE
          && cleanName(pc->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet"))
        return false;
    for (int i = 1; i <= MAX_USE_ROW; i++)
        for (int j = 1; j <= MAX_USE_COL; j++)
            if (d->map[i][j].item && cleanName(d->map[i][j].item->name) == "Fallen glaive"
                && max(abs(i - pc->row), abs(j - pc->col)) <= GLAIVE_RECALL_RANGE)
                return true;
    return false;
}

// Batch 265 (owner): the Pixilated Crossbow's 'a' -- rack a bolt into the windlass so the
// NEXT shot looses at half the draw (PIXI_PRELOAD_TIME_PCT). Spends the action to crank it;
// refuses if a bolt is already racked (no double-loading). The ranged-speed sidebar shows
// the boosted number in cyan while it holds.
// b568 (owner round-45 #38): a "preload bow" cranks a bolt into the windlass so the NEXT shot
// looses at half draw -- the Pixilated Crossbow's racked-bolt trick, now SHARED by the (non-
// artifact) heavy crossbow, whose identity this becomes (overwatch is retired).
// (b657: the predicate itself moved to TurnSupport -- syncCrossbowPreload needs it too.)
// b575 (owner round-45 #42): Sonic's Blue High-Tops HOMING DASH -- blur straight to the nearest
// foe in sight and strike it on arrival (a closing ambush, SONIC_DASH_CRIT_PCT bonus crit). Lands
// on the open tile beside the mark nearest the player's start; if already adjacent, strikes in place.
// Returns true if the dash-strike spent the action, false (with a refusal) if there was no target.
static bool sonicDash(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->flying > 0)
    {
        setMessage("not while the cloak has you aloft.");
        return false;
    }
    Monster *mark = NULL;
    int best = 1 << 30;
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &m = d->monsters[i];
        if (m.dead || m.friendly || m.disguised)
            continue;
        if (pc->visible[m.row][m.col].hardness != LIT_HARDNESS)
            continue; // only what you can actually SEE
        int dist = max(abs(m.row - pc->row), abs(m.col - pc->col));
        if (dist < best) { best = dist; mark = &m; }
    }
    if (!mark)
    {
        setMessage("nothing in sight to dash at.");
        return false;
    }
    // Land on the open tile beside the mark that's nearest to where you stood (the near side).
    int landR = pc->row, landC = pc->col;
    if (max(abs(mark->row - pc->row), abs(mark->col - pc->col)) > 1)
    {
        int bestLand = 1 << 30, br = -1, bc = -1;
        for (int rr = mark->row - 1; rr <= mark->row + 1; rr++)
            for (int cc = mark->col - 1; cc <= mark->col + 1; cc++)
            {
                if (rr == mark->row && cc == mark->col) continue;
                if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity) continue;
                int dd = max(abs(rr - pc->row), abs(cc - pc->col));
                if (dd < bestLand) { bestLand = dd; br = rr; bc = cc; }
            }
        if (br < 0)
        {
            setMessage("no room to land beside %s -- it's boxed in.", cleanName(mark->name).c_str());
            return false;
        }
        landR = br; landC = bc;
    }
    g_playerActionKind = ACT_MELEE;
    g_maskSneakHit = false;
    if (landR != pc->row || landC != pc->col)
    {
        d->map[pc->row][pc->col].entity = NULL;
        pc->row = landR; pc->col = landC;
        d->map[landR][landC].entity = pc;
        updateVisible(d);
        playSound(SFX_CHARGE);
    }
    if (guardianAirborne(*mark))
    {
        drawDungeon(*d, 1);
        setMessage("you blur to %s -- but it's airborne, your strike finds only air!", cleanName(mark->name).c_str());
        return true; // the dash still spent the action
    }
    drawDungeon(*d, 1);
    // b750 (owner round-65): "give the homing attack a 10% chance to miss and stun the player for a
    // turn". The dash was a free closing ambush with a bonus crit and no way to go wrong; now the
    // speed itself is the risk. Rolled AFTER the blur commits, so a whiff still leaves the player
    // standing next to what they charged -- which is the whole cost. Ahead of the target's dodge:
    // this is an overshoot, not something the foe did. Sonic's High-Tops and boots of the unmoved
    // share the Boots slot, so the b433 stun immunity can never blank this.
    if (generateValue(0, 99) < SONIC_DASH_WHIFF_PCT)
    {
        pc->stunned = max(pc->stunned, 1);
        playSound(SFX_HURT);
        sameTurnGate();
        setMessageColor(COLOR_RED, "you blur past %s at full tilt and OVERSHOOT -- the wall arrives first.",
                        cleanName(mark->name).c_str());
        maskAttackReveal(*d); // a blue streak through the room is not subtle, hit or miss
        debugLogEvent("SONIC dash whiffed (%d%%) -- player stunned 1", SONIC_DASH_WHIFF_PCT);
        return true;
    }
    if (rollMonsterDodge(mark, *d))
    {
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessage("you blur to %s in a blue streak -- but it slips your strike!", cleanName(mark->name).c_str());
        maskAttackReveal(*d);
        return true;
    }
    int dmg = applyPlayerAttackMods(d, mark, calculateDamageToMonster(*pc, false), SONIC_DASH_CRIT_PCT);
    mark->HP -= dmg;
    flagDamageFlash(mark);
    announceSneakStrike();
    if (mark->HP <= 0)
    {
        playSound(SFX_KILL);
        int b = killEntity(mark, d);
        d->map[mark->row][mark->col].entity = NULL;
        setMessageColor(COLOR_CYAN, "you blur across the room and cut down %s for %d! (+%d gold)",
                        cleanName(mark->name).c_str(), dmg, b);
    }
    else
    {
        playSound(SFX_HIT);
        setMessageColor(COLOR_CYAN, "you blur to %s in a blue streak and strike for %d -- it has %s health",
                        cleanName(mark->name).c_str(), dmg, monsterHpStr(*d, mark).c_str());
    }
    maskAttackReveal(*d);
    return true;
}
static bool crossbowPreload(Dungeon *d)
{
    PC *pc = d->player;
    if (!isPreloadBow(pc))
    {
        setMessage("you have no crossbow in hand to preload.");
        return false;
    }
    if (pc->crossbowPreloaded)
    {
        setMessage("a bolt is already racked -- loose it before cranking another.");
        return false;
    }
    // b488 (owner round-37: "the arrow is loaded, the player does not have it"): racking the
    // bolt SPENDS the ammo now -- it leaves the quiver to sit in the windlass, and the preloaded
    // shot below no longer spends a second one. Pick the same shaft a normal loose would (the
    // active type if it fits and has stock, else the first eligible type); refuse if none.
    int at = pc->activeAmmo;
    if (pc->ammoByType[at] <= 0 || !ammoFitsWeapon(pc->equipment[RANGED_SLOT], at))
    {
        at = -1;
        for (int t = 0; t < AMMO_TYPE_COUNT; t++)
            if (pc->ammoByType[t] > 0 && ammoFitsWeapon(pc->equipment[RANGED_SLOT], t)) { at = t; break; }
    }
    if (at < 0)
    {
        setMessage("you have no bolts to rack into the windlass.");
        return false;
    }
    pc->ammoByType[at]--;
    pc->ammo--;
    pc->crossbowPreloaded = true;
    pc->crossbowPreloadAmmo = at;
    playSound(SFX_EQUIP);
    setMessageColor(COLOR_CYAN, "you crank a %s into the windlass -- your next shot looses at half the draw. (%d left)",
                    ammoName(at).c_str(), pc->ammoByType[at]);
    debugLogEvent("PIXI crossbow preloaded with %s (next shot %d%% draw time, %d left)",
                  ammoName(at).c_str(), PIXI_PRELOAD_TIME_PCT, pc->ammoByType[at]);
    return true; // cranking it is the action
}

// Batch 146 (owner): the XXL Hotpot's 'a' ability -- ladle one serving over an adjacent foe,
// setting it alight for HOTPOT_DUMP_TICKS fire ticks, each dealing what that serving WOULD have
// healed the player (per-serving average x the streak bonus). Costs one serving; spends a turn.
static bool hotpotFire(Dungeon *d)
{
    PC *pc = d->player;
    bool hasEvil = playerCarriesBowl(pc) && pc->potEvilServings > 0;
    if (!playerCarriesBowl(pc) || (pc->potServings <= 0 && !hasEvil))
    {
        setMessage("the pot is empty -- nothing to ladle onto anyone.");
        return false;
    }
    // b496 (owner round-37): SUPER-EVIL SOUP sits on the top layer -- the good broth beneath it
    // can't be reached until it's gone. Ladle it in a chosen direction: a foe there takes a DOUBLE
    // scald, an empty floor tile gets a corrosive 2x2 slosh that eats through rock.
    if (hasEvil)
    {
        move(MESSAGE_ROW, 0);
        clrtobot();
        printw("super-evil soup -- ladle onto a foe or SLOSH on the ground: which direction? (numpad; 'q' cancels)");
        refresh();
        int gk, gdr = 0, gdc = 0;
        for (gk = gameGetch(); gk != 'q' && gk != '-' && gk != ESC_KEY && !keyToDir(gk, &gdr, &gdc); gk = gameGetch())
            ;
        move(MESSAGE_ROW, 0);
        clrtobot();
        if (gk == 'q' || gk == '-' || gk == ESC_KEY)
            return false; // no turn spent
        int tr = pc->row + gdr, tc = pc->col + gdc;
        if (tr < 1 || tr > MAX_USE_ROW || tc < 1 || tc > MAX_USE_COL)
        {
            setMessage("nothing that way to slosh.");
            return false;
        }
        Entity *e = d->map[tr][tc].entity;
        if (e && e != (Entity *)pc && !e->dead && !((Monster *)e)->friendly)
        { // a foe stands there -- DOUBLE scald (fixed nasty burn, no serving value to draw on)
            Monster *m = (Monster *)e;
            pc->potEvilServings--;
            int perTick = EVIL_FIELD_DMG; // 10/tick x HOTPOT_DUMP_TICKS ~ double a normal ladle
            m->burnTurns = max(m->burnTurns, HOTPOT_DUMP_TICKS);
            m->burnDmg = max(m->burnDmg, perTick);
            m->burnHotpot = 1;
            m->aware = true;
            playSound(SFX_HURT);
            drawDungeon(*d, 1);
            sameTurnGate();
            setMessageColor(COLOR_GREEN, "You ladle super-evil soup over %s -- it SEARS, %d a tick for %d! (%d evil left)",
                            cleanName(m->name).c_str(), perTick, HOTPOT_DUMP_TICKS, pc->potEvilServings);
            debugLogEvent("EVIL SOUP scald %s (%dx%d), %d evil left", cleanName(m->name).c_str(),
                          perTick, HOTPOT_DUMP_TICKS, pc->potEvilServings);
        }
        else
        { // an open tile (or a wall) -- slosh a corrosive 2x2 field there
            pc->potEvilServings--;
            sloshEvilField(d, tr, tc);
        }
        recomputePlayerSpeed(pc); // b500: a ladled-out serving lightens the pot
        return true; // the slosh/scald is the turn
    }
    Monster *target = NULL;
    for (int i = pc->row - 1; i <= pc->row + 1 && !target; i++)
        for (int j = pc->col - 1; j <= pc->col + 1 && !target; j++)
        {
            if (i == pc->row && j == pc->col)
                continue;
            if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                continue;
            Entity *e = d->map[i][j].entity;
            if (!e || e == (Entity *)pc)
                continue;
            Monster *m = (Monster *)e;
            if (!m->dead && !m->friendly)
                target = m;
        }
    if (!target)
    {
        setMessage("no foe stands close enough to scald -- step up to one first.");
        return false;
    }
    int per = potTakeServing(pc); // batch 172: the oldest serving, at its OWN banked value
    int bonus = HOTPOT_BASE_BONUS_PCT + HOTPOT_BONUS_STEP_PCT * pc->potStreak;
    int amt = per * (100 + bonus) / 100; // what this serving WOULD have healed
    if (playerHasEquipped(*pc, "Kirby's Tablecloth"))
    {
        amt += amt * CLOTH_HOTPOT_BONUS_PCT / 100; // b327: the cloth micromanages the scald too
    }
    if (amt < 1)
        amt = 1;
    // Batch 151 (owner): the burn deals that heal value SPREAD across the ticks -- HOTPOT_DUMP_TICKS
    // ticks that SUM to `amt`, not `amt` per tick (a 66-heal serving = 4 ticks of ~16, ~64 total),
    // so the dump trades a serving for roughly a serving's worth of fire damage.
    int perTick = amt / HOTPOT_DUMP_TICKS;
    if (perTick < 1)
        perTick = 1;
    target->burnTurns = max(target->burnTurns, HOTPOT_DUMP_TICKS);
    target->burnDmg = max(target->burnDmg, perTick);
    target->burnHotpot = 1; // this scald drives the "couldn't handle the heat" kill line
    target->aware = true;
    playSound(SFX_HURT);
    drawDungeon(*d, 1);
    setMessageColor(ORANGE_PAIR, "you fling a ladle of scalding broth over %s -- it catches fire! (%d ticks of %d)",
                    cleanName(target->name).c_str(), HOTPOT_DUMP_TICKS, perTick);
    debugLogEvent("HOTPOT dump: %s alight %dx%d (serving worth %d), %d servings left",
                  cleanName(target->name).c_str(), HOTPOT_DUMP_TICKS, perTick, amt, pc->potServings);
    recomputePlayerSpeed(pc); // b500: a flung serving lightens the pot
    return true; // the ladle-fling is the turn
}

// Batch 130 (owner): a mind the ringwraith has bent (preBentSpeed>0 while a live ringwraith
// stands) reads as a hollow thrall on inspect, not by its own flavor. Sturm shares the
// bent-mind bookkeeping but is no Nazgul, so the text is gated on a live ringwraith.
static bool isRingwraithThrall(const Dungeon &d, const Monster *m)
{
    if (!m || m->preBentSpeed <= 0)
        return false;
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && d.monsters[i].artifactKind == AK_ONE_RING)
            return true;
    return false;
}

// Partner Pikachu's check-up ('a', batch 107): status is free; feeding costs the turn.
// A meal is the first edible in the pack -- or, with the Hotpot along, a serving straight
// from the pot. A meal heals 2x the food's player value (dubious food refused), revives a
// fainted partner (pikachuSync re-seats him).
// b744 (owner round-63 #22): THE CHUG. The owner's script, beat for beat -- the chant is
// keypress-gated line by line so the player performs it rather than watches it scroll past, the
// feed is CLEARED before the payoff so the discharge line stands alone on a blank row, and only
// then does anything mechanical happen. Called with the jug already out of the pack.
static void pikaChugRitual(Dungeon *d)
{
    PC *pc = d->player;
    static const char *CHANT[5] = {
        "You hold the Chug Jug above pikachu and chant:",
        "   \"CHUG!\"",
        "   \"CHUG!!\"",
        "   \"CHUG!!!\"",
        "   \"CHUGGGGG!!!!!!\"",
    };
    // msgSetNoGate is NOT wanted here: every beat is supposed to wait for the player.
    for (int i = 0; i < 5; i++)
    {
        move(MESSAGE_ROW, 0);
        clrtobot();
        attron(COLOR_PAIR(COLOR_YELLOW) | (i == 4 ? A_BOLD : 0));
        mvprintw(MESSAGE_ROW, 0, "%s", CHANT[i]);
        attroff(COLOR_PAIR(COLOR_YELLOW) | (i == 4 ? A_BOLD : 0));
        mvprintw(MESSAGE_ROW + 1, 0, "(press a key)");
        refresh();
        gameGetch();
    }
    move(MESSAGE_ROW, 0);
    clrtobot(); // the owner's "[clear bottom text feed]" -- the payoff lands on a clean row
    clearMessage();
    refresh();
    attron(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
    mvprintw(MESSAGE_ROW, 0,
             "Pikachu staggers back, looking slightly nauseated -- he shakes his head, and his");
    mvprintw(MESSAGE_ROW + 1, 0,
             "skin starts to glow. Your eyes widen as he releases a massive electric discharge!");
    attroff(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
    mvprintw(MESSAGE_ROW + 2, 0, "(press a key)");
    refresh();
    gameGetch();
    move(MESSAGE_ROW, 0);
    clrtobot();

    // THE PERMANENT GRANT, before the blast -- so the ceiling is already raised when he is filled.
    pc->pikaChug = 1;
    pc->pikaHP = pikaMaxHP(*pc); // the doubled overheal, spent filling the new, bigger tank
    Monster *pika = findPikachu(*d);
    if (pika && !pika->dead)
    {
        pika->HP = pc->pikaHP;
        pika->spawnHP = pikaMaxHP(*pc);
        pika->poisoned = 0;
        pika->burnTurns = 0;
    }
    else
    {
        pikachuSync(d); // out cold, or resting in the ball: the jug brings him out
        pika = findPikachu(*d);
    }
    debugLogEvent("CHUG Pikachu drank the jug -- maxHP %d, +%d dmg, +%d guard, PERMANENT",
                  pikaMaxHP(*pc), CHUG_PIKA_DMG, CHUG_PIKA_DEF);
    if (pika && !pika->dead)
    {
        pikaChugDischarge(d, pika);
    }
    sameTurnGate();
    setMessageColor(COLOR_YELLOW,
                    "Pikachu is GLOWING with chug juice -- he is bigger, he hits harder, and he "
                    "shrugs off blows that used to hurt. (%d/%d HP)",
                    pc->pikaHP, pikaMaxHP(*pc));
}

static bool pikachuCare(Dungeon *d)
{
    PC *pc = d->player;
    Monster *pikaLive = findPikachu(*d);
    bool out = pikaLive && !pikaLive->dead;
    if (out)
        pc->pikaHP = pikaLive->HP; // batch 126: read his TRUE HP before anything else
    // Batch 126 (owner): resting in the ball, healthy (recalled by flight or by hand) and
    // grounded -- 'a' calls him back out to the heel.
    if (!out && pc->pikaHP > 0)
    {
        if (pc->flying > 0)
        {
            setMessage("not while you're airborne -- land first, then call him out.");
            return false;
        }
        pc->pikaReturned = 0;
        pikachuSync(d);
        Monster *back = findPikachu(*d);
        if (back && !back->dead)
        {
            playSound(SFX_HEAL);
            setMessageColor(COLOR_YELLOW, "\"Pikachu, come on out!\" -- he bounds back to your side.");
            return true; // calling him out is the turn
        }
        pc->pikaReturned = 1; // no room right now: keep him in the ball
        setMessage("there's no room at your side for him right now.");
        return false;
    }
    // Batch 126 (owner): out and alive -- offer to RETURN him to the ball (within
    // PIKA_RETURN_RANGE). Any other key falls through to the feed/status path below.
    if (out)
    {
        bool inRange = max(abs(pikaLive->row - pc->row), abs(pikaLive->col - pc->col)) <= PIKA_RETURN_RANGE;
        move(MESSAGE_ROW, 0);
        clrtobot();
        printw("Pikachu is at %d/%d HP. Return him to his ball? (y%s / any other key = check on / feed)",
               pc->pikaHP, pikaMaxHP(*pc), inRange ? "" : " -- too far, get closer");
        refresh();
        int rk = gameGetch();
        move(MESSAGE_ROW, 0);
        clrtobot();
        if (isYesKey(rk))
        {
            if (!inRange)
            {
                setMessage("Pikachu is too far to hop back in -- get within %d tiles.", PIKA_RETURN_RANGE);
                return false;
            }
            pc->pikaHP = pikaLive->HP;
            d->map[pikaLive->row][pikaLive->col].entity = NULL;
            pikaLive->dead = 1;
            d->deadMons++;
            pc->pikaReturned = 1;
            pc->pikaAttacking = 0; // batch 127: recalled -- attack mode ends
            pc->pikaTarget = NULL;
            playSound(SFX_SNEAK);
            setMessageColor(COLOR_YELLOW, "Pikachu hops back into his ball. ('a' calls him out again.)");
            return true; // recalling him is the turn
        }
    }
    bool fainted = pc->pikaHP <= 0;
    // b425 (owner: "there should be the option to feed pikachu any of the player's current
    // food, not just one"): gather EVERY feedable candidate, not just the first. The pack
    // caps at 10 slots so pack indices stay single-digit, same as promptItemIndex.
    int feedable[10];
    int nFeed = 0;
    bool sawDubious = false; // owner: Pikachu WON'T touch dubious food -- flag it for the refusal line
    for (int i = 0; i < pc->itemCt; i++)
    {
        if (pc->inventory[i].type != Food)
            continue;
        std::string nm = cleanName(pc->inventory[i].name);
        // b744 (owner round-63 #22): the CHUG JUG is Pikachu food now -- the one exception on
        // this list, and only while he has not already drunk one. Everything else here is a
        // potion or a cooking vessel and stays out.
        if (nm == "Chug Jug")
        {
            if (pc->pikaChug) { continue; } // once is forever; a second jug is the player's to drink
            if (nFeed < 10) { feedable[nFeed++] = i; }
            continue;
        }
        if (nm == "Smoke bomb" || nm == "Draught of swiftness"
            || nm == "The XXL Hotpot Bowl"
            || nm == "Stoneskin draught" || nm == "Quicksilver philter") // b210: not Pikachu food
            continue;
        if (nm == "Dubious food")
        {
            sawDubious = true; // he sniffs it and turns his nose up -- never feedable
            continue;
        }
        if (nFeed < 10)
            feedable[nFeed++] = i;
    }
    bool potMeal = pc->potServings > 0 && playerCarriesBowl(pc); // the pot is a choice now, not a fallback
    // b744 (#22): a HEALTHY partner is still worth approaching if you are carrying the Chug Jug --
    // that is not a meal, it is a ritual, and refusing it because he is at full health would hide
    // the whole thing behind an injury. Any other food still gets the old "he's fine" brush-off.
    bool jugOffer = false;
    for (int k = 0; k < nFeed && !jugOffer; k++)
        if (cleanName(pc->inventory[feedable[k]].name) == "Chug Jug") { jugOffer = true; }
    if (pc->pikaHP >= pikaMaxHP(*pc) && !jugOffer)
    {
        setMessageColor(COLOR_YELLOW, pc->pikaChug // b744 (#22): the glow is part of checking on him
                            ? "Pikachu is bright-eyed and crackling, and still faintly aglow with chug juice. (%d/%d HP)"
                            : "Pikachu is bright-eyed and crackling. (%d/%d HP)",
                        pc->pikaHP, pikaMaxHP(*pc));
        return false;
    }
    if (nFeed == 0 && !potMeal)
    {
        if (sawDubious)
            setMessageColor(fainted ? COLOR_RED : COLOR_YELLOW,
                            "Pikachu sniffs the Dubious food, wrinkles his nose, and refuses it. (%d/%d HP)",
                            pc->pikaHP, pikaMaxHP(*pc));
        else
            setMessageColor(fainted ? COLOR_RED : COLOR_YELLOW, "Pikachu %s (%d/%d HP) -- and you have nothing to feed him!",
                            fainted ? "is OUT COLD" : "looks at you hopefully", pc->pikaHP, pikaMaxHP(*pc));
        return false;
    }
    int foodIdx = -1;    // the chosen pack slot; stays -1 when the pot serves
    bool usePot = false;
    if (nFeed + (potMeal ? 1 : 0) == 1)
    { // one candidate: the old y/n keeps its manners
        printw("Pikachu %s (%d/%d HP). feed him %s? (y or Enter / any other key)",
               fainted ? "is OUT COLD" : "is hurting",
               pc->pikaHP, pikaMaxHP(*pc),
               nFeed > 0 ? cleanName(pc->inventory[feedable[0]].name).c_str() : "a hotpot serving");
        refresh();
        int fk = gameGetch();
        move(MESSAGE_ROW, 0);
        clrtobot();
        if (!isYesKey(fk))
        {
            setMessageColor(COLOR_YELLOW, "Pikachu %s. (%d/%d HP)",
                            fainted ? "is OUT COLD -- he needs a meal" : "soldiers on", pc->pikaHP, pikaMaxHP(*pc));
            return false;
        }
        if (nFeed > 0)
            foodIdx = feedable[0];
        else
            usePot = true;
    }
    else
    { // b425: the pantry is open -- pick his meal by pack number ('p' = a pot serving)
        printw("Pikachu %s (%d/%d HP). feed him what? ('q' cancels)\n",
               fainted ? "is OUT COLD" : "is hurting", pc->pikaHP, pikaMaxHP(*pc));
        for (int k = 0; k < nFeed; k++)
            printw("%s%d: %s", k > 0 ? ", " : "", feedable[k],
                   cleanName(pc->inventory[feedable[k]].name).c_str());
        if (potMeal)
            printw("%sp: a hotpot serving", nFeed > 0 ? ", " : "");
        refresh();
        for (;;)
        {
            int fk = gameGetch();
            if (fk == 'p' && potMeal)
            {
                usePot = true;
                break;
            }
            int idx = charToInt(fk);
            if (idx == ESC_SENTINEL || fk == ESC_KEY)
            {
                move(MESSAGE_ROW, 0);
                clrtobot();
                setMessageColor(COLOR_YELLOW, "Pikachu %s. (%d/%d HP)",
                                fainted ? "is OUT COLD -- he needs a meal" : "soldiers on",
                                pc->pikaHP, pikaMaxHP(*pc));
                return false;
            }
            bool valid = false;
            for (int k = 0; k < nFeed; k++)
                if (feedable[k] == idx)
                    valid = true;
            if (valid)
            {
                foodIdx = idx;
                break;
            }
        }
        move(MESSAGE_ROW, 0);
        clrtobot();
    }
    // Owner: a meal restores Pikachu DOUBLE what the same food would give the player.
    // special.roll() is the food's heal (the very value the 'U'/eat path feeds the player);
    // dubious food is screened out above, so this never rolls negative here.
    // b744 (owner round-63 #22): THE CHUG JUG is not a meal, and it does not go through the
    // ordinary heal maths at all. The player's own jug is +15 attack, +15 defense and a 302-500
    // overheal; a partner has always eaten at DOUBLE value, so his is doubled across the board --
    // and where the player's overheal is simply thrown away against a hard ceiling, HIS raises
    // that ceiling permanently. It fires the chant, the discharge, and the glow, and then returns:
    // none of the feeding code below applies to it.
    if (!usePot && cleanName(pc->inventory[foodIdx].name) == "Chug Jug")
    {
        removeInventoryItem(pc, foodIdx);
        pikaChugRitual(d);
        return true; // the whole ritual is the action
    }
    int pikaHeal;
    if (!usePot)
    {
        int playerHeal = pc->inventory[foodIdx].special.roll();
        if (playerHeal < 0) playerHeal = 0;
        pikaHeal = 2 * playerHeal;
        removeInventoryItem(pc, foodIdx);
    }
    else
    {
        int streakAtFeed = pc->potStreak; // b580 (#30): read BEFORE the reset -- a special-meal
                                          // serving passes the chef's special to Pikachu
        int per = potTakeServing(pc); // batch 172: the oldest serving, at its OWN banked value
        int bonus = HOTPOT_BASE_BONUS_PCT + HOTPOT_BONUS_STEP_PCT * pc->potStreak;
        int amt = per * (100 + bonus) / 100; // what this serving WOULD have healed the player
        pikaHeal = 2 * amt;
        pc->potStreak = 0; // the pot served -- the build-up resets, same as a sitting
        // b580 (owner round-45 #30): if the serving was a SPECIAL meal (streak high enough that a
        // sitting would have granted a stat buff), the chef's special goes to PIKACHU instead --
        // his thunderbolt surges for PIKA_HOTPOT_TURNS (announced after the munch line below).
        if (streakAtFeed >= HOTPOT_CHEF_STREAK)
            pc->pikaBuffTurns = PIKA_HOTPOT_TURNS;
    }
    if (pikaHeal < 1) pikaHeal = 1;
    int pikaBefore = pc->pikaHP;
    pc->pikaHP = min(pikaMaxHP(*pc), pc->pikaHP + pikaHeal);
    int restored = pc->pikaHP - pikaBefore;
    Monster *pika = findPikachu(*d);
    if (pika && !pika->dead)
        pika->HP = pc->pikaHP;
    else
        pikachuSync(d); // revived: pop him back out at the heel
    playSound(SFX_HEAL);
    setMessageColor(COLOR_YELLOW, fainted ? "Pikachu springs back up, cheeks sparking! (+%d, %d/%d HP)"
                                          : "Pikachu munches happily. (+%d, %d/%d HP)",
                    restored, pc->pikaHP, pikaMaxHP(*pc));
    debugLogEvent("ALLY Pikachu fed +%d to %d/%d%s", restored, pc->pikaHP, pikaMaxHP(*pc), fainted ? " (revived)" : "");
    if (pc->pikaBuffTurns > 0)
    { // b580 (#30): the special meal supercharged him -- name it (held after the munch line)
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "The chef's special surges through Pikachu -- his sparks crackle white-hot! (%d turns)",
                        pc->pikaBuffTurns);
        debugLogEvent("ALLY Pikachu CHEF'S SPECIAL surge %d turns", pc->pikaBuffTurns);
    }
    return true; // the feeding is the turn
}

// ---- Kirby's Tablecloth (batch 109, owner spec) ----------------------------------------
// The copied power a species yields when swallowed (CAPE_NONE = "nothing special"). The
// named table wins first; the owner's blanket rule -- "dash capability for ANY assassin" --
// catches the rest of the dash breed by trait. The label feeds the swallow announce.
// b353 (owner): the numbers in the label are LIVE -- a shiny (juiced) cloth doubles every
// copied power via capeAmp, and the text a swallow shows must say what it actually grants.
static int capeBuffFor(const Monster &m, const PC &pc, const char **label)
{
    static char lbl[112]; // the announce prints it before the next swallow can overwrite it
    std::string n = cleanName(m.name);
    *label = lbl;
    lbl[0] = '\0';
    if (n == "a widow stalker" || n == "a basilisk" || n == "a pit viper")
    {
        snprintf(lbl, sizeof(lbl), "venom edge: your landed blows envenom%s",
                 pc.clothShiny ? " -- and the juiced venom bites DEEP" : "");
        return CAPE_VENOM;
    }
    if (n == "a rust wight")
    {
        snprintf(lbl, sizeof(lbl), "rusting touch: every blow shreds %d%% off the target's dodge",
                 capeAmp(pc, CAPE_RUST_STEP));
        return CAPE_RUST;
    }
    if (n == "an ogre bruiser" || n == "a cave troll")
    { // the accuracy malus is deliberately never amped (b327)
        snprintf(lbl, sizeof(lbl), "brute swing: +%d%% power, -%d%% accuracy",
                 capeAmp(pc, CAPE_BRUTE_PCT), CAPE_BRUTE_PCT);
        return CAPE_BRUTE;
    }
    if (n == "a dark elf sharpshooter" || n == "a dire shade")
    {
        snprintf(lbl, sizeof(lbl), "killer's eye: +%d%% crit chance", capeAmp(pc, CAPE_CRIT_PCT));
        return CAPE_CRIT;
    }
    if (n == "a will-o'-wisp" || n == "a wraith knight")
    {
        snprintf(lbl, sizeof(lbl), "flicker-step: +%d%% evasion", capeAmp(pc, CAPE_EVA_PCT));
        return CAPE_EVA;
    }
    if (n == "a stone golem" || n == "Titan")
    {
        snprintf(lbl, sizeof(lbl), "stone hide: +%d defense", capeAmp(pc, CAPE_DEF_BONUS));
        return CAPE_DEF;
    }
    if (n == "a hunting horror")
    {
        snprintf(lbl, sizeof(lbl), "burrower's rush: +%d movement speed", capeAmp(pc, CAPE_MOVSPD_BONUS));
        return CAPE_MOVSPD;
    }
    if (n == "Bruce Willis")
    {
        snprintf(lbl, sizeof(lbl), "die-hard arms: +%d attack speed", capeAmp(pc, CAPE_ATKSPD_BONUS));
        return CAPE_ATKSPD;
    }
    if (n == "Grass Mud Horse")
    {
        snprintf(lbl, sizeof(lbl), "alpaca's punch: +%d melee damage", capeAmp(pc, CAPE_DMG_BONUS));
        return CAPE_DMG;
    }
    if (n == "SpongeBob SquarePants")
    {
        snprintf(lbl, sizeof(lbl), "porous speed: +%d ranged attack speed", capeAmp(pc, CAPE_RNGSPD_BONUS));
        return CAPE_RNGSPD;
    }
    if (n == "C++ Program")
    {
        snprintf(lbl, sizeof(lbl), "compiled shots: +%d ranged damage", capeAmp(pc, CAPE_RNGDMG_BONUS));
        return CAPE_RNGDMG;
    }
    if (n == "Durin's Bane")
    {
        snprintf(lbl, sizeof(lbl), "flame of Udun: your landed blows IGNITE%s",
                 pc.clothShiny ? " -- the juiced flame burns twice as hot" : "");
        return CAPE_FIRE;
    }
    if (n == "Amazon Lich Queen")
    {
        snprintf(lbl, sizeof(lbl), "deathless grace: +%d to every pace", capeAmp(pc, CAPE_ALLSPD_BONUS));
        return CAPE_ALLSPD;
    }
    // b352 (owner): the b180+ species get powers of their own.
    if (n == "a razorfiend")
    {
        snprintf(lbl, sizeof(lbl), "razor reflex: %d%% of incoming arrows swerve wide",
                 capeAmp(pc, CAPE_REFLEX_PCT));
        return CAPE_REFLEX;
    }
    if (n == "a gorecrow")
    {
        snprintf(lbl, sizeof(lbl), "carrion eye: +%d%% damage to foes below half health",
                 capeAmp(pc, CAPE_EXEC_PCT));
        return CAPE_EXECUTE;
    }
    if (n == "a pale strangler")
    {
        snprintf(lbl, sizeof(lbl), "strangler's grip: your landed blows sap %d speed off the mark",
                 capeAmp(pc, CAPE_GRIP_STEP));
        return CAPE_GRIP;
    }
    if (m.traits & ASSASSIN)
    {
        snprintf(lbl, sizeof(lbl), "assassin's dash: 'a' with no foe adjacent DASHES %d tiles",
                 capeAmp(pc, CAPE_DASH_DIST));
        return CAPE_DASH;
    }
    return CAPE_NONE;
}

static bool leoStageLocks(Dungeon *d, int destRow, int destCol); // b222 seal (defined below)

// The dash the cape copies off an assassin: a straight CAPE_DASH_DIST-tile blink, stopped
// short by rock or a body. Only offered when NOTHING stands adjacent (owner spec).
// b333: the blink respects MkLeo's sealed stage -- it committed tiles directly and never
// consulted leoStageLocks, so the "assassin's dash" walked right out of the duel.
// b353 (owner): a juiced (shiny) cloth doubles the blink -- capeAmp, like every power.
static bool capeDash(Dungeon *d)
{
    PC *pc = d->player;
    printw("dash which direction? (numpad direction; 'q' cancels)");
    refresh();
    int dr = 0, dc = 0, dk;
    for (dk = gameGetch(); dk != 'q' && dk != '-' && dk != ESC_KEY && !keyToDir(dk, &dr, &dc); dk = gameGetch())
        ;
    move(MESSAGE_ROW, 0);
    clrtobot();
    if (dk == 'q' || dk == '-' || dk == ESC_KEY)
        return false;
    int steps = 0;
    bool stageHeld = false;
    int dashMax = capeAmp(*pc, CAPE_DASH_DIST);
    for (int i = 0; i < dashMax; i++)
    {
        int nr = pc->row + dr, nc = pc->col + dc;
        if (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL)
            break;
        if (d->map[nr][nc].hardness != 0 || d->map[nr][nc].entity)
            break;
        if (leoStageLocks(d, nr, nc))
        { // b333: the sealed stage catches the blink at its edge
            stageHeld = true;
            break;
        }
        d->map[pc->row][pc->col].entity = NULL;
        pc->row = nr;
        pc->col = nc;
        d->map[nr][nc].entity = pc;
        steps++;
    }
    if (steps == 0)
    {
        if (stageHeld)
        {
            setMessageColor(COLOR_MAGENTA,
                            "He taunts you from across the stage... there's no dashing out of this duel!");
        }
        else
        {
            setMessage("no room to dash that way.");
        }
        return false;
    }
    playSound(SFX_DODGE);
    setMessageColor(COLOR_MAGENTA, "the cape snaps taut and you BLINK %d tile%s down the hall!",
                    steps, steps == 1 ? "" : "s");
    debugLogEvent("CAPE dash %d tiles to (%d,%d)", steps, pc->row, pc->col);
    return true; // the dash is the turn
}

// The swallow itself -- and the whole cape verb on 'a'. An adjacent monster weak enough
// to die to one melee blow (expectedMeleeDamage) vanishes under the cloth: no kill
// credit, no bounty, no corpse -- simply gone (it still counts toward the floor's clear).
// Guardians, the boss, and the risen dead don't fit under a tablecloth.
static bool capeAbility(Dungeon *d)
{
    PC *pc = d->player;
    Monster *pick = NULL;
    bool anyAdjacent = false;
    for (int rr = pc->row - 1; rr <= pc->row + 1; rr++)
        for (int cc = pc->col - 1; cc <= pc->col + 1; cc++)
        {
            if (rr == pc->row && cc == pc->col)
                continue;
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            Monster *m = (Monster *)d->map[rr][cc].entity;
            if (!m || (Entity *)m == (Entity *)pc || m->dead || m->friendly)
                continue;
            anyAdjacent = true;
            if (m->isBoss || m->artifactKind != AK_NONE || m->isShade)
                continue; // too big, too precious, or too bodiless for the cloth
            if (!pick || m->HP < pick->HP)
                pick = m;
        }
    if (pick && pick->HP <= expectedMeleeDamage(pc))
    {
        d->map[pick->row][pick->col].entity = NULL;
        pick->dead = 1;
        d->deadMons++; // gone counts as gone: the floor can still seal clear
        playSound(SFX_SWALLOW);
        drawDungeon(*d, 1);
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA, "You furtively drape the tablecloth around the injured monster and look away - you hear a soft rustle, and suddenly, it's gone.");
        debugLogEvent("CAPE swallowed %s (HP %d <= line %d)", cleanName(pick->name).c_str(),
                      pick->HP, expectedMeleeDamage(pc));
        // b278 (owner): the cloth shares the meal. b327 (owner) sets the table properly:
        // CLOTH_FEED_PCT% of the swallowed monster's remaining HP, capped at CLOTH_FEED_CAP
        // (the old uncapped half read as a full heal off any fat swallow) -- unless the
        // cloth is SHINY (it drank half the Chug Jug): then CLOTH_SHINY_FEED_PCT%, no cap.
        // (b360, owner audit: the HP < maxHP gate below doubles as the overheal rule --
        // the cloth never feeds a wearer already bursting with chug juice.)
        int meal = pick->HP * (pc->clothShiny ? CLOTH_SHINY_FEED_PCT : CLOTH_FEED_PCT) / 100;
        if (!pc->clothShiny)
        {
            meal = min(meal, CLOTH_FEED_CAP);
        }
        if (meal > 0 && pc->HP < pc->maxHP)
        {
            pc->HP = min(pc->HP + meal, pc->maxHP);
            sameTurnGate();
            setMessageColor(COLOR_GREEN, "A contented warmth seeps from the cloth into your shoulders. (+%d HP, %d/%d)",
                            meal, pc->HP, pc->maxHP);
            debugLogEvent("CAPE swallow heal +%d -> %d/%d HP", meal, pc->HP, pc->maxHP);
        }
        std::string n = cleanName(pick->name);
        if (n == "a skeletal archer")
        { // the archer's power is its quiver: CAPE_ARROWS_GRANT special arrows, types rolled
          // (b327: a shiny cloth spits double -- capeAmp covers the grants too)
            static const int SPECIALS[] = { AMMO_BARBED, AMMO_FIRE, AMMO_HAMMER, AMMO_LANTERN, AMMO_LEECH };
            int grant = capeAmp(*pc, CAPE_ARROWS_GRANT);
            for (int i = 0; i < grant; i++)
            {
                int t = SPECIALS[generateValue(0, 4)];
                pc->ammoByType[t]++;
                pc->ammo++;
            }
            sameTurnGate();
            setMessageColor(COLOR_YELLOW, "The cape seems satisfied - it spits %d special arrows into your quivers.",
                            grant);
            debugLogEvent("CAPE archer swallow: +%d special arrows", grant);
            return true;
        }
        if (n == "Donald Trump")
        { // his power was always the money (b327: a shiny cloth shakes out double)
            int bribe = capeAmp(*pc, CAPE_GOLD_GRANT);
            pc->gold += bribe;
            sameTurnGate();
            setMessageColor(COLOR_YELLOW, "The cape seems satisfied - a bribe of %d gold tumbles out of its folds. (gold %d)",
                            bribe, pc->gold);
            debugLogEvent("CAPE Trump swallow: +%d gold", bribe);
            return true;
        }
        const char *label = "";
        int kind = capeBuffFor(*pick, *pc, &label);
        if (kind == CAPE_NONE)
        {
            sameTurnGate();
            setMessageColor(COLOR_MAGENTA, "The cape seems disappointed - \"nothing special\", it seems to say.");
            debugLogEvent("CAPE swallow: nothing special");
            return true;
        }
        pc->capeBuff = kind;
        recomputePlayerSpeed(pc); // the speed powers take hold on the next beat
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "The cape seems satisfied - you feel a surge of strength diffusing from your back to the rest of your body.");
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "[%s]", label);
        debugLogEvent("CAPE copied power %d (%s)", kind, cleanName(pick->name).c_str());
        return true;
    }
    if (anyAdjacent)
    {
        setMessage("You glance at your cape, and it shakes a little on your shoulders - it doesn't like its food to fight back too much.");
        return false; // the glance costs nothing
    }
    if (pc->capeBuff == CAPE_DASH)
        return capeDash(d);
    setMessage("the cape flutters, hungry -- nothing in reach to wrap.");
    return false;
}

// Batch 131 (owner): the tablecloth's pantry -- a SEPARATE 'a' option from the swallow. Lists
// the edibles it has banked "for safekeeping"; pick one to eat it now (heal, or the same retch
// a dubious find gives on 'U'). b351: the Chug Jug rides here too -- picking it pours the same
// drink as 'U' used to (share prompt, channel; the jug stays banked until the channel drains
// it). Costs the turn on a meal; empty/cancel = no turn.
static bool clothPantry(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->clothFoodCt <= 0)
    {
        setMessage("the tablecloth lies flat and empty -- nothing has been handed over yet.");
        return false;
    }
    move(MESSAGE_ROW, 0);
    clrtobot();
    printw("eat what from under the tablecloth? (0-%d, 'q' cancels)\n", pc->clothFoodCt - 1);
    bool firstListed = true;
    for (int i = 0; i < pc->clothFoodCt; i++)
    {
        if (!firstListed)
            printw(", ");
        firstListed = false;
        printw("%d: ", i);
        printItem(pc->clothFood[i]);
    }
    refresh();
    int idx;
    for (;;)
    {
        idx = charToInt(gameGetch());
        if (idx == ESC_SENTINEL)
        {
            move(MESSAGE_ROW, 0);
            clrtobot();
            return false;
        }
        if (idx >= 0 && idx < pc->clothFoodCt)
            break;
        move(MESSAGE_ROW, 0);
        clrtoeol();
        printw("index %d is invalid", idx);
        refresh();
    }
    move(MESSAGE_ROW, 0);
    clrtobot();
    Item meal = pc->clothFood[idx];
    if (cleanName(meal.name) == "Chug Jug")
    { // b351: drinking from under the cloth -- the jug STAYS banked until the channel completes
        return chugBeginChannel(d);
    }
    if (cleanName(meal.name) == "The XXL Hotpot Bowl")
    { // b354 (owner): the pot serves from inside the cloth -- each serving is the POT's own
      // sitting (streaks, tiers, the cloth's +10%), never a bank meal. The bowl stays put.
        return potServeSitting(d);
    }
    int amt = meal.special.roll(); // negative rolls (dubious food) hurt, exactly as on 'U'
    if (amt > 0 && pc->HP > pc->maxHP)
    { // bursting with chug juice: refuse the meal, leave it banked, spend no turn
        setMessage("your body is bursting with chug juice - you feel like you'd explode if you ate anything else");
        return false;
    }
    // take it out of the bank (shift the tail down) now that the meal is committed
    for (int i = idx; i < pc->clothFoodCt - 1; i++)
        pc->clothFood[i] = pc->clothFood[i + 1];
    pc->clothFoodCt--;
    if (amt >= 0)
    {
        int restored = clamp(amt, 0, pc->maxHP - pc->HP);
        pc->HP += restored;
        playSound(SFX_HEAL);
        setMessageColor(COLOR_GREEN, "you draw the %s from under the tablecloth and eat it. %d health regained.",
                        cleanName(meal.name).c_str(), restored);
        if (pc->poisonTurns > 0)
        {
            pc->poisonTurns = 0;
            sameTurnGate();
            setMessageColor(COLOR_GREEN, "the meal purges the venom from your blood.");
        }
    }
    else
    {
        int hurt = -amt;
        pc->HP -= hurt;
        playSound(SFX_HURT);
        setMessage("the %s was rotten! You retch and take %d damage.", cleanName(meal.name).c_str(), hurt);
        if (pc->HP <= 0)
        {
            char endMsg[128];
            snprintf(endMsg, sizeof(endMsg), "You were killed by eating %s.", cleanName(meal.name).c_str());
            debugLogEvent("DEATH player killed by eating %s from the tablecloth", cleanName(meal.name).c_str());
            playSound(SFX_DEATH);
            playerDeath(*d, endMsg);
            endwin();
            exit(0);
        }
    }
    debugLogEvent("TABLECLOTH ate %s (%d left)", cleanName(meal.name).c_str(), pc->clothFoodCt);
    return true; // the meal spends the turn
}

// Shield-bubble toggle (batch 111, owner rework): 'a' raises/lowers the bubble like a
// real Smash shield. It only absorbs while up, only regens while down, and a hit caught
// on it may lock it up (PC::bubbleLock -- shieldstun: the toggle-off is refused).
// b281 (owner): the toggle costs NO turn either way -- a Smash shield snaps up on
// reaction. The trade-off moved with it: no firing a bow while it holds ('r' refuses).
static bool bubbleToggle(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->bubbleDown > 0)
    {
        setMessage("the bubble is still knitting itself back together (%d).", pc->bubbleDown);
        return false;
    }
    if (pc->bubbleUp)
    {
        if (pc->bubbleLock > 0)
        {
            playSound(SFX_FREEZE);
            setMessageColor(COLOR_RED, "You are locked into shieldstun!");
            return false; // the refusal costs nothing -- but the shield stays up
        }
        // b752 (owner round-65): THE PARRY. Dropping the bubble on the beat a blow landed on it is a
        // PERFECT SHIELD -- the attacker is staggered and the film gives back exactly what it just
        // spent. bubbleStruck is the window (set by bubbleAbsorb, consumed once per player action by
        // the turn loop), so the timing is real: parry the beat AFTER you were hit, not whenever you
        // like. Shieldstun above is what makes it a gamble rather than a routine -- one caught blow in
        // three refuses the drop outright. Mistime it and this is just an ordinary lowering, which is
        // the punishment: you are now standing there unguarded.
        if (pc->bubbleStruck && pc->bubbleParryDmg > 0)
        {
            int refund = min(pc->bubbleParryDmg, SHIELD_BUBBLE_MAX - pc->bubbleHP);
            pc->bubbleHP += refund;
            Monster *foe = pc->bubbleParryFoe;
            pc->bubbleUp = 0;
            pc->bubbleParryDmg = 0;
            pc->bubbleParryFoe = NULL;
            playSound(SFX_SHIELDBREAK); // the ring of a shield turned exactly right
            sameTurnGate();
            if (foe && !foe->dead)
            {
                staggerMonster(foe, STAGGER_TURNS, "parry");
                flagDamageFlash(foe);
                setMessageColor(COLOR_CYAN, "PERFECT SHIELD! You drop the bubble on the beat -- %s is thrown wide open, and the film comes back whole.",
                                cleanName(foe->name).c_str());
            }
            else
            {
                setMessageColor(COLOR_CYAN, "PERFECT SHIELD! You drop the bubble on the beat and the film comes back whole.");
            }
            debugLogEvent("BUBBLE parry: refunded %d (%d/%d), staggered %s", refund, pc->bubbleHP,
                          SHIELD_BUBBLE_MAX, foe ? cleanName(foe->name).c_str() : "nobody");
            return false; // b281: the drop is a reflex, and so is the parry inside it
        }
        pc->bubbleUp = 0;
        setMessage("you let the shield-bubble sink away.");
        debugLogEvent("BUBBLE lowered at %d/%d", pc->bubbleHP, SHIELD_BUBBLE_MAX);
        return false; // b281: dropping the shield is a reflex, not an action
    }
    // Batch 163 (owner): a shield is a shield -- the orbiting Quartet locks out the bubble too.
    if (cleanName(pc->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet")
    {
        setMessage("If you raised your shield, your glaives would shred it."); // b262 (owner)
        return false;
    }
    // b589 (owner round-46 #8): the bubble and a braced off-hand shield can't both be up -- one
    // guard at a time. Raising the bubble drops any directional or overhead shield brace.
    if (pc->blocking)
    {
        pc->blocking = 0;
        pc->blockDirR = pc->blockDirC = 0;
        recomputePlayerSpeed(pc);
    }
    pc->meteorBrace = 0;
    pc->bubbleUp = 1;
    playSound(SFX_MAGIC); // b712: a film blooming out of the armor, not a buckle
    setMessageColor(COLOR_CYAN, "the shield-bubble blooms around you (%d/%d).",
                    pc->bubbleHP, SHIELD_BUBBLE_MAX);
    debugLogEvent("BUBBLE raised at %d/%d", pc->bubbleHP, SHIELD_BUBBLE_MAX);
    return false; // b281: the bloom is instant too
}

// Spikeweed Shoes (batch 112): 'a' tamps a POTATO MINE into the ground underfoot --
// once per floor, arming in MINE_ARM_TURNS actions, undetectable even to telepaths.
static bool mineAbility(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->flying > 0)
    {
        setMessage("you can't plant a potato in thin air.");
        return false;
    }
    if (pc->mineUsed)
    {
        setMessage("the seed pouch is empty -- one potato per floor.");
        return false;
    }
    Cell &c = d->map[pc->row][pc->col];
    if (c.hardness != 0 || c.type == '<' || c.type == '>' || c.type == GOLD_PILE_TYPE)
    {
        setMessage("no soil to plant in here.");
        return false;
    }
    d->mineRow = pc->row;
    d->mineCol = pc->col;
    d->mineArm = MINE_ARM_TURNS;
    pc->mineUsed = true;
    playSound(SFX_EQUIP);
    setMessageColor(COLOR_GREEN, "you tamp a potato mine into the ground beneath you. (arms in %d turns)",
                    MINE_ARM_TURNS);
    debugLogEvent("MINE planted at (%d,%d)", pc->row, pc->col);
    return true;
}

// Nell's CO POWER (batch 109): 'a' with the meter full -- x1.5 every stat for
// CO_POWER_TURNS actions, to her theme (the owner's own recording, pre-quieted).
static bool coPowerActivate(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->coActive > 0)
    {
        setMessage("your CO power is already burning -- %d action%s left.",
                   pc->coActive, pc->coActive == 1 ? "" : "s");
        return false;
    }
    if (pc->coPoints < CO_POINTS_MAX)
    {
        setMessage("the CO meter reads %d/%d -- not yet.", pc->coPoints, CO_POINTS_MAX);
        return false;
    }
    pc->coPoints = 0;
    pc->coKillPar = 0;
    pc->coDmgBank = 0;
    pc->coActive = CO_POWER_TURNS;
    d->coReady = false; // b610 (#11): unleashing it consumes the "ready" state -- no stale re-announce
    // Batch 243 (owner): the rally mends as it fires -- +CO_POWER_HEAL, capped at max
    // (an overheal already past the ceiling is left alone).
    if (pc->HP < pc->maxHP)
        pc->HP = min(pc->maxHP, pc->HP + CO_POWER_HEAL);
    recomputePlayerSpeed(pc);
    playSound(SFX_COPOWER);
    setMessageColor(COLOR_YELLOW, "NELL'S CO POWER! Every stat surges x1.5 for %d actions, %d HP mended -- and her luck rides with you!",
                    CO_POWER_TURNS, CO_POWER_HEAL);
    debugLogEvent("COPOWER activated (%d actions, +%d HP -> %d/%d)",
                  CO_POWER_TURNS, CO_POWER_HEAL, pc->HP, pc->maxHP);
    return false; // b243 (owner): the rally cry costs NO turn -- the surge begins on your own beat
}

// Batch 222 (owner: "if the player enters the room with mkleo, they are not allowed to step
// foot in a corridor again until he is defeated"): MkLeo's arena is a sealed stage. Once the
// player stands in his room, every step off it (into a corridor) is refused until Leo is dead.
// Also latches Leo LEO_ENGAGED the moment the player takes the stage -- his AI reads that to
// stop slipping deeper to break a doorway sightline (the b157 anti-bow-spam retreat, which the
// owner saw as "backing off after being cornered"; with the stage sealed the player can't be in
// a corridor mid-fight anyway, so the retreat has no reason to fire). Returns true to REFUSE the
// step. Purely positional -- no new save field; the LEO_ENGAGED bit rides guardState (saved).
static bool leoStageLocks(Dungeon *d, int destRow, int destCol)
{
    Monster *leo = NULL;
    for (int i = 0; i < d->numMons; i++)
    {
        if (!d->monsters[i].dead && d->monsters[i].artifactKind == AK_LEO)
        {
            leo = &d->monsters[i];
            break;
        }
    }
    if (!leo)
    {
        return false;
    }
    int leoRoom = roomIndexOf(*d, leo->row, leo->col);
    int pcRoom = roomIndexOf(*d, d->player->row, d->player->col);
    if (leoRoom < 0 || pcRoom != leoRoom)
    {
        return false; // the player hasn't taken the stage yet -- free to approach or leave
    }
    leo->guardState |= LEO_ENGAGED; // committed to the duel now
    // b688: MkLeo's seal carries the same defect Meta Knight's did -- rock is "no room" too, so
    // a bump into the stage's own wall drew the taunt. Only a step that would really leave counts.
    if (!nonTunnelingLocValid(destRow, destCol, *d) || d->map[destRow][destCol].entity)
    {
        return false;
    }
    return roomIndexOf(*d, destRow, destCol) < 0; // any step off the stage is refused
}

// b366 (owner): while the gold-warp holds, 'L' itself is corrupted -- the scrutiny latches
// onto some random thing on the screen (an item, a body, failing those a patch of lit
// floor) and reads pure gibberish under a junk-gilded catalog name. No turn spent, same
// as a real inspect; the lie IS the information.
static void glitchedInspect(Dungeon *d)
{
    PC *pc = d->player;
    // reservoir-sample a lit cell, preferring cells with something actually ON them
    int pickR = -1, pickC = -1, seen = 0, anyR = -1, anyC = -1, anySeen = 0;
    for (int i = 1; i <= MAX_USE_ROW; i++)
    {
        for (int j = 1; j <= MAX_USE_COL; j++)
        {
            if (pc->visible[i][j].hardness != LIT_HARDNESS)
                continue;
            anySeen++;
            if (generateValue(1, anySeen) == 1)
            {
                anyR = i;
                anyC = j;
            }
            if (!d->map[i][j].item && !d->map[i][j].entity)
                continue;
            seen++;
            if (generateValue(1, seen) == 1)
            {
                pickR = i;
                pickC = j;
            }
        }
    }
    if (pickR < 0)
    {
        pickR = anyR;
        pickC = anyC;
    }
    if (pickR < 0)
    {
        pickR = pc->row; // nothing lit at all: the glitch reads YOU
        pickC = pc->col;
    }
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(COLOR_YELLOW) | A_REVERSE);
    mvaddch(pickR, pickC, '*');
    attroff(COLOR_PAIR(COLOR_YELLOW) | A_REVERSE);
    // a random catalog name, gilded over with junk characters
    std::string nm = "the shape";
    if (!d->errorCheck.empty())
        nm = cleanName(d->errorCheck.at(generateValue(0, (int)d->errorCheck.size() - 1)).name);
    for (size_t ci = 0; ci < nm.size(); ci++)
    {
        if (generateValue(0, 99) < 30)
            nm[ci] = "!@#$%?*~"[generateValue(0, 7)];
    }
    static const char *FRAG[] = {
        "it is real", "it is r-real", "gold", "g0ld", "??", "do not", "believe",
        "the sh1ne", "[SEGMENT LOST]", "count again", "how many", "of it", "there are",
        "m1ne", "///", "so shiny", "l@@k", "tru$t", "the gilding", "eyes", "-- --"
    };
    char gib[160];
    size_t pos = 0;
    int words = generateValue(9, 14);
    for (int wi = 0; wi < words && pos + 20 < sizeof(gib); wi++)
    {
        pos += snprintf(gib + pos, sizeof(gib) - pos, "%s%s", wi ? " " : "",
                        FRAG[generateValue(0, (int)(sizeof(FRAG) / sizeof(FRAG[0])) - 1)]);
    }
    move(MESSAGE_ROW, 0);
    clrtobot();
    attron(COLOR_PAIR(COLOR_YELLOW));
    printw("%s [sees ?? tiles]: %s", nm.c_str(), gib);
    attroff(COLOR_PAIR(COLOR_YELLOW));
    debugLogEvent("GOLDWARP glitched inspect latched onto (%d,%d)", pickR, pickC);
    refresh();
    gameGetch();
    move(MESSAGE_ROW, 0);
    clrtobot();
    drawDungeon(*d, 1);
}

// b690 (owner round-57): the keys that are still yours while the barrage is open -- the eight
// steps, the wait, and ESC. Everything else is a menu or a verb, and both are the wrong thing to
// be doing with knives in the air. (The wait counts: standing still is a read, not an idle.)
static bool mkKeyIsFootwork(int c)
{
    switch (c)
    {
    case '1': case '2': case '3':
    case '4': case '5': case '6':
    case '7': case '8': case '9':
    case ' ':
    case ESC_KEY:
        return true;
    default:
        return false;
    }
}

// b800 (owner round-77 #1): paint ONE group of the inspect panel (its heading plus its
// entries) into its own column, starting at column index col0. A group too tall for the rows
// available runs on into the next column rather than off the bottom of the screen; the return
// value is the first column the NEXT group may use. Heading rows print bold yellow so the
// three groups read apart at a glance.
static int drawInspectGroup(const std::string *txt, const bool *head, int n,
                            int col0, int top, int listRows, int colW, int maxy, int maxx)
{
    if (n <= 0)
    {
        return col0;
    }
    int nCols = (n + listRows - 1) / listRows;
    int perCol = (n + nCols - 1) / nCols;
    for (int k = 0; k < n; k++)
    {
        int rr = top + 1 + (k % perCol), cc = (col0 + k / perCol) * colW;
        if (rr >= maxy || cc + 6 >= maxx)
        {
            continue; // a terminal too small to hold this column
        }
        if (head[k])
        {
            attron(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
        }
        mvprintw(rr, cc, "%.*s", max(1, colW - 2), txt[k].c_str());
        if (head[k])
        {
            attroff(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
        }
    }
    return col0 + nCols;
}

Cell takePlayerInput(PC *pc, Dungeon *d, PriorityQueue *queue)
{
    Cell ret = init_cell(INVALID_COORD, INVALID_COORD, 'X', -1, NULL);
    animSkipReset(); // b675: control is back -- the next phase's animation plays at full length
    // b663 (owner round-54): before the player may act, settle whether they are standing in
    // Meta Knight's arena. The turn postlude runs this too (so the room lights on the step
    // that walks in), but it cannot catch a player who ARRIVES inside -- dropped there by a
    // knockback, a load, or the dev warp -- and whose very first action is a step back out.
    mkArenaCheckEntered(d);
    for (;;)
    {
        // Block for a key, but wake every IDLE_REPAINT_MS with no input to repaint, so an
        // artifact in view pulses green/gold on its own clock (like the boss) even while the
        // player stands still. Blocking input is restored before the key is processed so the
        // sub-menus below keep their normal getch behavior. (b778: the wake is now HALF the
        // pulse's half-period, not equal to it -- the flash rides real time and this only
        // samples it, so it has to tick faster than the thing it is sampling.)
        // b645 (owner round-53): while Meta Knight's knives are in the air the idle tick runs
        // on THEIR clock instead -- they are not queue entities, they fly on wall time, so the
        // player standing still and thinking is exactly when they have to keep coming.
        int input;
        // b647: the wake interval follows whatever real-time thing is running -- the barrage's
        // volley cadence as well as the knives already in the air.
        timeout(mkRealtimeRunning(d) ? MK_REALTIME_TICK_MS : IDLE_REPAINT_MS);
        while ((input = gameGetch()) == ERR)
        {
            metaKnightTick(d);
            drawDungeon(*d, 1);
            timeout(mkRealtimeRunning(d) ? MK_REALTIME_TICK_MS : IDLE_REPAINT_MS);
        }
        timeout(-1);
        // b793 (owner round-76): arrows and the nav-cluster corners speak numpad from here on.
        // ONE translation ahead of every gate -- the barrage's footwork filter, the bubble
        // lock's step test, and the movement switch all see the numpad char they already know.
        input = normalizeDirKey(input);
        // Message linger rule (batch 62): every key that reaches here is an action (a step,
        // a menu, a verb). It clears a status line that has sat MESSAGE_LINGER_MS or more;
        // anything younger stays up, and text the action sets simply replaces the row.
        expireMessageOnAction();
        // b777 (owner round-71 #1): ...and every key that reaches here also cancels every standing
        // notice alert, for the same reason. The player pressing a key is the player having read
        // the '!'; from here on they want to see WHAT noticed them. Placed after the key is in hand
        // and before anything resolves, so an alert raised BY this action (a mimic baring its
        // teeth, Kohga's ambush) is set afterwards and still shows.
        clearAllNoticeFlashes(*d);
        // A refused verb (cooldown, no target, bad direction) breaks back here with the
        // pricing flags possibly armed -- re-arm them to a plain step so the NEXT key is
        // never mispriced by a key that spent nothing (branch speed_offhand).
        g_playerActionKind = ACT_MOVE;
        g_playerActionTimePct = 100;
        bool consumedItem = false; // set when this action was eating/drinking a consumable
        // b690 (owner round-57): while the barrage is OPEN, your feet are the only thing you
        // have. Every other key is swallowed here -- no pack, no menu, no verb, no save. Two
        // reasons: a menu is a modal window opened over a phase that keeps throwing steel on
        // the wall clock (the knives fly on behind it and land on a player who cannot see the
        // floor), and the keys mashed to dodge would otherwise fire whatever verb they happen
        // to spell. ESC still passes -- quitting is never taken away (b675a's rule). The tail
        // is deliberately NOT included: once he stops throwing, b670 gives the player their
        // hands back for the last knives, and the closing prompt ends the phase properly.
        if (mkHellOpen(d) && !mkKeyIsFootwork(input))
        {
            drawDungeon(*d, 1);
            continue; // no turn spent, nothing opened
        }
        // b752 (owner round-65: "make it so that the player cannot attack while in shieldstun").
        // Now that the bubble is something you fight from, shieldstun is where its whole cost lives:
        // for that one action the drop is refused (bubbleToggle) AND no attack of any kind comes out.
        // ONE gate ahead of the switch rather than a check bolted onto each attack path -- b721's
        // lesson is that a written-out list of cases goes stale, and this game has a lot of ways to
        // hit something. Movement, stairs, menus, saving and quitting all still work: you are shield-
        // locked, not paralysed. A melee bump is caught by the destination test.
        if (pc->bubbleLock > 0 && playerHasEquipped(*pc, "Shield-bubble armor"))
        {
            // 'r' fires, 's' is the off-hand's verb (the stab, the throw, the shove). 'a' is
            // deliberately NOT here: with this armor on, 'a' IS the bubble toggle, so blocking it
            // would block the PARRY itself -- and the toggle already refuses with its own line.
            bool attackKey = (input == 'r' || input == 's');
            if (!attackKey)
            { // a step INTO a hostile is an attack however it was spelled
                int lockDr = 0, lockDc = 0;
                if (keyToDelta((char) input, &lockDr, &lockDc) && (lockDr || lockDc))
                {
                    int tr = pc->row + lockDr, tc = pc->col + lockDc;
                    if (tr >= 1 && tr <= MAX_USE_ROW && tc >= 1 && tc <= MAX_USE_COL)
                    {
                        Entity *lockEnt = EntityHere(*d, tr, tc);
                        if (lockEnt && lockEnt != (Entity *) pc && !lockEnt->dead
                            && !((Monster *) lockEnt)->friendly)
                        {
                            attackKey = true;
                        }
                    }
                }
            }
            if (attackKey)
            {
                playSound(SFX_FREEZE);
                setMessageColor(COLOR_RED, "Shieldstun! Your arms are locked behind the bubble -- move, or ride it out.");
                debugLogEvent("BUBBLE shieldstun refused an attack (key %c)", (char) input);
                drawDungeon(*d, 1);
                continue; // no turn spent: the lock costs you the OPTION, not the action
            }
        }
        // b833 (public release): the debug keys -- 'g' teleport, '0' whole-map light, 'k'
        // insta-kill -- and the 'p'/'n' save states are testing tools, so they answer only under
        // -d. ONE gate ahead of the switch, like the two above; without -d they are simply keys
        // the game does not know.
        if (!debugRequested()
            && (input == 'g' || input == '0' || input == 'k' || input == 'p' || input == 'n'))
        {
            setMessage("invalid key entered: %c", input);
            continue;
        }
        switch (input)
        {
        case '5':
        case ' ':
            // b783 (owner round-75): a wait used to pass in total silence -- say it happened,
            // in the passive feed so it never costs a keypress.
            setMessagePassive("you hold your ground and let the moment pass.");
            ret = init_cell(pc->row, pc->col, '@', 0, pc);
            break;
        case '8':
            ret = init_cell(pc->row - 1, pc->col, '@', 0, pc);
            break;
        case '2':
            ret = init_cell(pc->row + 1, pc->col, '@', 0, pc);
            break;
        case '4':
            ret = init_cell(pc->row, pc->col - 1, '@', 0, pc);
            break;
        case '6':
            ret = init_cell(pc->row, pc->col + 1, '@', 0, pc);
            break;
        case '7':
            ret = init_cell(pc->row - 1, pc->col - 1, '@', 0, pc);
            break;
        case '9':
            ret = init_cell(pc->row - 1, pc->col + 1, '@', 0, pc);
            break;
        case '1':
            ret = init_cell(pc->row + 1, pc->col - 1, '@', 0, pc);
            break;
        case '3':
            ret = init_cell(pc->row + 1, pc->col + 1, '@', 0, pc);
            break;
        case 'e': // inventory, equipment, and status live in the always-on right sidebar --
            break; // this key is no longer needed, so it does nothing. ('i' joined the
                   // inspect case below, b786: "make uppercase commands lowercase".)
        case '?': // show the full controls reference (lived on 'c' until b246), then return
            showControlsScreen();
            drawDungeon(*d, 1);
            break;
        case 'b':
        { // Batch 166 (owner): brace a shield OVERHEAD against Sturm's meteors. It soaks the
          // blast (itemBlockPct, in sturmMeteorFalls) but turns AWAY every adjacent attacker --
          // pure meteor defense, the trade being that you fight the floor open-flanked.
            move(MESSAGE_ROW, 0);
            clrtobot();
            // b725 (owner round-63 #2): the overhead brace is STURM'S GIMMICK, not a general
            // stance. It exists to answer one thing -- the meteor mark -- and everywhere else
            // it is a pure downgrade the player can hold by accident (open flanks, no benefit).
            // Gate it to the floor the meteor-caller is alive on; the check comes FIRST so the
            // refusal is the same whether or not a shield is in hand. Lowering an already-raised
            // brace stays legal on any floor (see the drop below) -- you must always be able to
            // put your guard down.
            if (!pc->meteorBrace && !sturmOnFloor(*d))
            {
                setMessage("there is nothing falling out of this ceiling to brace against.");
                break; // free -- no turn spent
            }
            if (!itemBlocks(pc->equipment[OFFHAND_SLOT]))
            {
                setMessage("you have no shield to raise overhead.");
                break; // free -- no turn spent
            }
            if (pc->meteorBrace)
            { // already up: dropping your guard is free
                pc->meteorBrace = 0;
                setMessage("you lower your shield from overhead.");
                break;
            }
            pc->meteorBrace = 1;
            if (pc->blocking)
            { // can't hold a directional brace AND an overhead one at once
                pc->blocking = 0;
                pc->blockDirR = pc->blockDirC = 0;
                recomputePlayerSpeed(pc);
            }
            g_playerActionKind = ACT_OFFHAND;
            playSound(SFX_EQUIP);
            setMessageColor(COLOR_CYAN, "you raise %s overhead -- braced for a meteor, open to the flanks.",
                            cleanName(pc->equipment[OFFHAND_SLOT].name).c_str());
            ret = init_cell(pc->row, pc->col, '@', 0, pc); // raising it spends the action
            break;
        }
        case 'i': // b786 (owner round-75: "make uppercase commands lowercase where possible")
        case 'I': // -- the capital stays as an alias for muscle memory
        { // inspect item
            move(MESSAGE_ROW, 0);
            clrtobot();
            // b480 (owner round-36): on the Heart floor, inspecting your OWN tile while a hidden
            // jewel shard lies there pries it loose -- the same collection as waiting on it. Spends
            // the turn (checked before the pack inspect so the shard takes priority underfoot).
            if (collectHeartShardUnderPlayer(d))
            {
                drawDungeon(*d, 1);
                return init_cell(d->player->row, d->player->col, '@', 0, d->player);
            }
            // A disguised mimic in the player's sight begs a closer look before anything in
            // the pack does: a careful inspection unmasks it and catches it mid-pounce.
            Monster *mim = findDisguisedMimic(*d);
            if (mim && d->player->visible[mim->row][mim->col].hardness == LIT_HARDNESS)
            {
                printw("the item over there looks suspicious...inspect it? (y or Enter; any other key for your pack)");
                refresh();
                int yk = gameGetch();
                move(MESSAGE_ROW, 0);
                clrtobot();
                if (isYesKey(yk))
                {
                    mim->disguised = false;
                    mim->pinned = true; // frozen mid-pounce until the player's readied strike
                    mim->aware = true;
                    mim->noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
                    d->map[mim->row][mim->col].item = NULL; // the "item" bares its teeth
                    d->map[mim->row][mim->col].entity = mim;
                    // b409 (owner): the player found it first, before it could name itself with
                    // an ambush -- so DON'T pre-latch guardHintShown here. It reads as a generic
                    // "a monster" for now; the fearsome-enemy banner waits for the first blow
                    // (applyPlayerAttackMods), landing as it would have on an eruption.
                    playSound(SFX_QUESTION);
                    drawDungeon(*d, 1);
                    // b528 (owner round-41): if the player has ALREADY met Master Kohga (his
                    // fearsome banner named him once -- guardHintShown) and he slipped away back
                    // into a disguise, re-inspecting him names him outright. A first, never-seen
                    // reveal stays the generic "a monster" -- the banner still waits for the blow.
                    if (mim->artifactKind == AK_MAJORA && mim->guardHintShown)
                        setMessageColor(COLOR_YELLOW, "It's Master Kohga! He doesn't know you're aware -- now's your chance to sneak up on him!");
                    else
                        setMessageColor(COLOR_YELLOW, "It's a monster! Now's your chance to sneak up on it!");
                    debugLogEvent("GUARD mimic revealed by inspection at (%d,%d)", mim->row, mim->col);
                    break; // inspection is free -- no turn spent
                }
            }
            // b787 (owner round-75 #9: "make it so the player can inspect items they are
            // wearing and items on the ground"). One lettered menu across three groups: the
            // pack (as ever), every WORN slot, and the item on the tile underfoot. The pack
            // keeps letters a).., worn continues the run, the ground item takes the last.
            {
                int wornSlot[EQUIP_SLOTS], wornCt = 0;
                for (int s = 0; s < EQUIP_SLOTS; s++)
                    if (d->player->equipment[s].type != NONE)
                        wornSlot[wornCt++] = s;
                Item *ground = d->map[d->player->row][d->player->col].item;
                // b807 (owner round-78 #1): ...and the loot lying in sight, which the panel
                // offers as ONE key (';' hands off to the map picker) rather than a third group
                // of letters -- a find across the room is answered by pointing at it, the way
                // every other map pick in the game is. Counted first so the hint is only
                // advertised when there is something out there to point at. ';' and not '*'
                // because '*' is already the top-level alias for ranged fire.
                int floorCt = floorItemsInSight(*d, NULL, 0);
                if (d->player->itemCt == 0 && wornCt == 0 && !ground && floorCt == 0)
                {
                    setMessage("you have nothing to inspect.");
                    break;
                }
                // b800 (owner round-77 #1: "inspect items menu looks really sloppy now that it
                // includes so much - split it into two different columns, and know that you can
                // use an additional 5 lines vertically from what is being used now"). b787 grew
                // this from a pack list into THREE groups and left it as one wrapping run of
                // text, which on a full loadout ran off the row and broke names mid-word. It is
                // a panel now: the loose items (the pack, and whatever lies underfoot) down the
                // left, the WORN slots down the right, each group under its own heading.
                // b808 (owner round-78 #3: "inspect menu now goes down to letter 'q' for items to
                // inspect but that is also the cancel button"). ONE run of letters across three
                // groups could reach 'y' -- INVENTORY_CAP(10) + EQUIP_SLOTS(14) + the ground --
                // and 'q' is the cancel key in every menu in the game, so a big loadout put a
                // real pick on it and the pick always lost. The COLUMN now decides the case: the
                // left column (pack, then underfoot) letters a).. and cannot pass 'k' with a
                // maxed pack, and the WORN column letters A).. -- so the cancel key is never a
                // pick again, whatever the loadout, without renumbering anything mid-list.
                // b807 (owner round-78 #1: "pack bumps
                // up into the map"): the panel is anchored at MESSAGE_ROW like every other menu,
                // and the extra height the owner granted at b800 is the rows BELOW it, down to
                // the bottom of the terminal. b800 read that grant as a LIFT and started the
                // panel five rows higher -- which is inside the board (the frame's last row is
                // ROWS-1 = 29, MESSAGE_ROW is 31, so there is exactly one spare row above it and
                // never five). A group too tall for the rows available spills into a further
                // column rather than off the bottom of the screen.
                std::string leftTxt[INVENTORY_CAP + 6], rightTxt[EQUIP_SLOTS + 2];
                bool leftHead[INVENTORY_CAP + 6], rightHead[EQUIP_SLOTS + 2];
                int leftCt = 0, rightCt = 0, letter = 'a', wornLetter = 'A';
                char row[160];
                if (d->player->itemCt > 0)
                {
                    leftHead[leftCt] = true;
                    leftTxt[leftCt++] = "PACK";
                    for (int ii = 0; ii < d->player->itemCt; ii++)
                    {
                        snprintf(row, sizeof(row), "%c) %s", letter++,
                                 cleanName(d->player->inventory[ii].name).c_str());
                        leftHead[leftCt] = false;
                        leftTxt[leftCt++] = row;
                    }
                }
                if (wornCt > 0)
                {
                    rightHead[rightCt] = true;
                    rightTxt[rightCt++] = "WORN";
                    for (int wi = 0; wi < wornCt; wi++)
                    {
                        snprintf(row, sizeof(row), "%c) %-8s %s", wornLetter++,
                                 eqSlotToString(wornSlot[wi]).c_str(),
                                 cleanName(d->player->equipment[wornSlot[wi]].name).c_str());
                        rightHead[rightCt] = false;
                        rightTxt[rightCt++] = row;
                    }
                }
                if (ground)
                {
                    if (leftCt > 0)
                    {
                        leftHead[leftCt] = false;
                        leftTxt[leftCt++] = ""; // a blank row between the pack and the floor
                    }
                    leftHead[leftCt] = true;
                    leftTxt[leftCt++] = "UNDERFOOT";
                    snprintf(row, sizeof(row), "%c) %s", letter, cleanName(ground->name).c_str());
                    leftHead[leftCt] = false;
                    leftTxt[leftCt++] = row;
                }
                int maxy, maxx;
                getmaxyx(stdscr, maxy, maxx);
                int top = MESSAGE_ROW;
                int listRows = max(1, maxy - (top + 1)); // `top` itself carries the prompt
                int lCols = leftCt > 0 ? (leftCt + listRows - 1) / listRows : 0;
                int rCols = rightCt > 0 ? (rightCt + listRows - 1) / listRows : 0;
                int colW = max(18, min(maxx / max(1, lCols + rCols), 52));
                move(top, 0);
                clrtobot();
                mvprintw(top, 0, floorCt > 0 ? "inspect which? (';' looks at something on the floor, 'q' cancels)"
                                             : "inspect which? ('q' cancels)");
                int nextCol = drawInspectGroup(leftTxt, leftHead, leftCt, 0, top, listRows, colW, maxy, maxx);
                drawInspectGroup(rightTxt, rightHead, rightCt, nextCol, top, listRows, colW, maxy, maxx);
                refresh();
                int k = gameGetch();
                if (k == ';' && floorCt > 0)
                {
                    drawDungeon(*d, 1); // the picker needs the whole board back to mark a tile on
                    int fr = -1, fc = -1;
                    Item *lying = selectFloorItem(*d, &fr, &fc);
                    if (lying)
                    {
                        if (groundItemKnown(*d, *lying, fr, fc))
                        {
                            markTemplateSeen(d, *lying); // b784: a read page is a SEEN template
                            inspectItem(*lying, d->player);
                        }
                        else
                        {
                            // Never handled, and too far off to handle now: class + an impression,
                            // and the ledger stays untouched -- looking is not knowing.
                            inspectItemDistant(*lying);
                        }
                        drawDungeon(*d, 1);
                        move(MESSAGE_ROW, 0);
                        clrtobot();
                    }
                    break; // looking costs no turn, whichever page it was
                }
                // b808: the left column's own run (pack, then the ground item), and the WORN
                // column's. 'q' can no longer land on either -- the left run stops at 'k'.
                int loose = d->player->itemCt + (ground ? 1 : 0);
                const Item *shown = NULL;
                if (k >= 'a' && k < 'a' + loose)
                {
                    int pick = k - 'a';
                    shown = pick < d->player->itemCt ? &d->player->inventory[pick] : ground;
                }
                else if (k >= 'A' && k < 'A' + wornCt)
                {
                    shown = &d->player->equipment[wornSlot[k - 'A']];
                }
                if (!shown)
                {
                    drawDungeon(*d, 1); // the panel borrowed board rows -- give them back
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    break; // anything off the list cancels, as promptItemIndex always has
                }
                markTemplateSeen(d, *shown); // b784: a read page is a SEEN template
                inspectItem(*shown, d->player); // owns its own keypress + full-screen panel
                drawDungeon(*d, 1);
                move(MESSAGE_ROW, 0);
                clrtobot();
            }
            break;
        }
        case '/': // alias for 'd'
        case 'd':
        { // drop item
            move(MESSAGE_ROW, 0);
            clrtobot();
            Cell &here = d->map[d->player->row][d->player->col];
            bool full = d->player->itemCt >= d->player->maxInventory;
            // A floor item normally blocks dropping -- but if the pack is full this is
            // the "swap" case: the dropped item takes the tile and the floor item is
            // auto-picked-up into the freed slot.
            if (here.item && !full)
            {
                setMessage("cannot drop item, one is already on the ground.");
                break;
            }
            else if (d->player->itemCt == 0)
            {
                setMessage("you have no items.");
                break;
            }
            int index2 = promptItemIndex(d->player, "drop what item?");
            if (index2 == ESC_SENTINEL)
            {
                break;
            }
            Item dropped = d->player->inventory[index2];
            int spdPre = d->player->speed; // report the shed/gained weight's real speed shift
            if (here.item)
            {
                // SWAP: grab the floor item, free the slot, leave the dropped item behind.
                Item floorItem = *here.item;
                removeInventoryItem(d->player, index2);
                here.item = new Item();
                *here.item = dropped; // fresh alloc; never overwrite a shared template
                if (interceptPickup(d, floorItem))
                {
                    recomputePlayerSpeed(d->player); // the pot/quartet took it; the drop still landed
                }
                else if (floorItem.type == Ammo)
                {
                    int at;
                    int qty = addAmmo(d->player, floorItem, &at);
                    recomputePlayerSpeed(d->player);
                    setMessage("Dropped %s; picked up %d %s.%s", cleanName(dropped.name).c_str(), qty, ammoName(at).c_str(),
                               speedShiftText(d->player, spdPre, d->player->speed).c_str());
                }
                else
                {
                    // b412 (owner): the swap-grab shows the same "if worn" stat preview a
                    // walk-on pickup does (computed BEFORE the item joins the pack, per
                    // acquireStatPreview's convention -- the drop has already left it).
                    std::string prev = acquireStatPreview(d->player, floorItem, true); // stacked (b606)
                    // b625 (owner round-51 #2): the preview and the speed note each start their
                    // own row instead of trailing the sentence -- the same per-row shape the
                    // walk-on pickup and the equip report use. The period stays on the sentence.
                    if (!prev.empty())
                    {
                        prev = "\n" + prev;
                    }
                    d->player->inventory[d->player->itemCt++] = floorItem;
                    recomputePlayerSpeed(d->player);
                    std::string shift = shiftBelowPreview(prev, speedShiftText(d->player, spdPre, d->player->speed));
                    // b432 (owner): a magic item grabbed under the Soulsword previews orange.
                    if (soulMagicAmpsItem(*d->player, floorItem))
                        setMessageColor(ORANGE_PAIR, "Dropped %s and picked up %s.%s%s", cleanName(dropped.name).c_str(), cleanName(floorItem.name).c_str(),
                                        prev.c_str(), shift.c_str());
                    else
                        setMessage("Dropped %s and picked up %s.%s%s", cleanName(dropped.name).c_str(), cleanName(floorItem.name).c_str(),
                                   prev.c_str(), shift.c_str());
                    if (cleanName(floorItem.name) == "The XXL Hotpot Bowl")
                    {
                        potSweepPack(d); // b257: the bowl drinks the pack's larder on pickup
                    }
                }
                playSound(SFX_PICKUP);
            }
            else
            {
                // Use new (not mallocPlus): the Item has std::string members, so malloc
                // leaves them uninitialized and the copy-assign below is UB.
                here.item = new Item();
                *here.item = dropped;
                removeInventoryItem(d->player, index2);
                recomputePlayerSpeed(d->player);
                { // b712: dropped things keep their class colour too (b714: which is now
                  // gold-for-an-artifact and nothing else -- letting go of one should not
                  // read like letting go of a rock)
                    int dCls = itemClassPair(dropped);
                    if (dCls >= 0)
                        setMessageColor(dCls, "%s dropped%s", cleanName(dropped.name).c_str(),
                                        speedShiftText(d->player, spdPre, d->player->speed).c_str());
                    else
                        setMessage("%s dropped%s", cleanName(dropped.name).c_str(),
                                   speedShiftText(d->player, spdPre, d->player->speed).c_str());
                }
            }
            break;
        }
        case '.': // alias for 'x'
        case 'x':
        { // expunge item
            move(MESSAGE_ROW, 0);
            clrtobot();
            if (d->player->itemCt == 0)
            {
                setMessage("you have no items.");
                break;
            }
            int index3 = promptItemIndex(d->player, "EXPUNGE what item?");
            if (index3 == ESC_SENTINEL)
            {
                break;
            }
            char msg[256];
            int n = 0;
            int spdPre = d->player->speed; // destroyed weight can speed the player back up
            if (cleanName(d->player->inventory[index3].name) == "The Glaive Lord's Quartet")
                d->player->glaiveOut = 0; // the set is unmade -- its fallen sister goes inert
            n += snprintf(msg + n, sizeof(msg) - n, "%s expunged",
                          cleanName(d->player->inventory[index3].name).c_str());
            removeInventoryItem(d->player, index3);
            // Expunging frees a slot: if we're standing on a floor item, grab it now.
            Cell &here = d->map[d->player->row][d->player->col];
            bool soulMagGrab = false; // b432: grabbed a Soulsword-amplified magic item?
            if (here.item && d->player->itemCt < d->player->maxInventory)
            {
                Item floorItem = *here.item;
                soulMagGrab = soulMagicAmpsItem(*d->player, floorItem);
                if (interceptPickup(d, floorItem))
                {
                    n += snprintf(msg + n, sizeof(msg) - n, "; the find never touches the pack");
                }
                else if (floorItem.type == Ammo)
                {
                    int at;
                    int qty = addAmmo(d->player, floorItem, &at);
                    n += snprintf(msg + n, sizeof(msg) - n, "; picked up %d %s", qty, ammoName(at).c_str());
                }
                else
                {
                    // b412 (owner): the freed-slot grab previews like a walk-on pickup too
                    std::string prev = acquireStatPreview(d->player, floorItem, true); // stacked (b606)
                    d->player->inventory[d->player->itemCt++] = floorItem;
                    n += snprintf(msg + n, sizeof(msg) - n, "; picked up %s%s%s", cleanName(floorItem.name).c_str(),
                                  prev.empty() ? "" : "\n", prev.c_str()); // b625: the preview owns its rows
                    if (cleanName(floorItem.name) == "The XXL Hotpot Bowl")
                    {
                        potSweepPack(d); // b257: the bowl drinks the pack's larder on pickup
                    }
                }
                here.item = NULL; // matches normal pickup (pointer may be into errorCheck; don't free)
                playSound(SFX_PICKUP);
            }
            recomputePlayerSpeed(d->player);
            // b625: under a stacked preview the speed note takes its own row (shiftBelowPreview)
            n += snprintf(msg + n, sizeof(msg) - n, "%s",
                          shiftBelowPreview(msg, speedShiftText(d->player, spdPre, d->player->speed)).c_str());
            if (soulMagGrab)
                setMessageColor(ORANGE_PAIR, "%s", msg);
            else
                setMessage("%s", msg);
            break;
        }
        case '+': // alias for 'w'
        case 'u': // b786: lowercase twin (owner: "make uppercase commands lowercase where possible")
        case 'U': // the old 'use' key, now folded in: one menu, the action chosen by item type
        case 'w':
        { // use a consumable OR equip gear from a single menu -- food is eaten, everything else worn
            move(MESSAGE_ROW, 0);
            clrtobot();
            if (d->player->itemCt == 0)
            {
                setMessage("you have no items.");
                break;
            }
            int index4 = promptItemIndex(d->player, "use or equip what item?"); // lists ALL items
            if (index4 == ESC_SENTINEL)
            {
                break;
            }
            Item toEquip = d->player->inventory[index4];
            if (toEquip.type == Food)
            { // consumable -> eat it (heal, spoiled-food damage, or the Chug Jug channel).
              // Actually consuming one COSTS THE TURN: resolve as a wait-in-place action
              // (airborne, the interception below charges it a flight point like any hover).
                if (useFoodItem(d, index4))
                {
                    consumedItem = true; // the meal IS the action: wait in place (never a strike)
                    ret = init_cell(d->player->row, d->player->col, '@', 0, d->player);
                }
                break;
            }
            if (toEquip.type == Ammo)
            { // ammo loads into the shared pool, it isn't worn
                int at;
                int qty = addAmmo(d->player, toEquip, &at);
                removeInventoryItem(d->player, index4);
                playSound(SFX_PICKUP);
                setMessage("Loaded %d %s (%d total). Press 'A' to choose active ammo.", qty, ammoName(at).c_str(), d->player->ammo);
                // b464 (owner round-35): loading from the pack frees a slot -- an item under
                // you that wouldn't fit before comes up at once (hold the load line first).
                if (d->player->flying == 0 && d->map[d->player->row][d->player->col].item)
                {
                    sameTurnGate();
                    grabFloorItemHere(d);
                }
                break;
            }
            // Everything wearable goes through the shared helper (TurnSupport): the same
            // path Henrick's fitting room uses, so the rules can't drift apart.
            int ctBefore = d->player->itemCt;
            equipFromPack(d, index4);
            // b464 (owner round-35): if wearing it FREED a pack slot (nothing swapped back
            // in), grab the on-tile item that couldn't fit a moment ago.
            if (d->player->itemCt < ctBefore && d->player->flying == 0
                && d->map[d->player->row][d->player->col].item)
            {
                sameTurnGate();
                grabFloorItemHere(d);
            }
            break;
        }
        case '*': // alias for 'r'
        case 'r':
        { // ranged combat
            move(MESSAGE_ROW, 0);
            clrtobot();
            // b752 (owner round-65: "The player can attack from behind the shield-bubble -- that's
            // what makes it special"). b281's "the film that stops their arrows stops yours too" is
            // retired: melee already came out from inside the bubble, so the ranged refusal was the
            // one thing standing between this artifact and its own identity -- and the owner
            // rejected exactly this concept in round 1 for being defense you cannot attack through.
            // The cost moved to shieldstun instead (see the bubbleLock gate at the top of the key
            // switch): while locked, NOTHING comes out at all.
            // The Glaive Lord's Quartet (batch 107): 'r' THROWS the fourth glaive -- no
            // ammo, no lane cap -- unless it already lies afield waiting to be fetched.
            if (pc->equipment[RANGED_SLOT].type != NONE
                && cleanName(pc->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet")
            {
                if (pc->flying > 0)
                {
                    setMessage("the orbit is all that holds up here -- land before you throw.");
                    break;
                }
                if (pc->glaiveOut)
                {
                    setMessage("the fourth glaive lies where it fell -- walk over it to take it back.");
                    break;
                }
                if (!glaiveThrow(d))
                    break;
                return init_cell(pc->row, pc->col, '@', 0, pc);
            }
            // (b784, owner round-75: the bare-hand knife throw and the bandolier's 'k' option
            // left with the knives -- batch 76/b445/b465 are all retired whole.)
            // b488 (owner round-37): a bolt already racked in the windlass can fire even with an
            // empty quiver -- the shaft left the quiver when it was cranked.
            bool rackedShot = pc->crossbowPreloaded && pc->crossbowPreloadAmmo >= 0
                              && isPreloadBow(pc); // b568 (#38): pixilated OR heavy crossbow
            if (d->player->equipment[RANGED_SLOT].type == NONE)
            {
                setMessage("you do not have a ranged weapon to attack with");
                break;
            }
            // b726 (owner round-63 #3): the PRELOAD prompt. Cranking a bolt into the windlass is
            // a BOW action and it lived on 'a', the artifact-ability key, where it sat between a
            // nova and a hotpot dump with nothing bow-shaped around it. It belongs here, offered
            // only by a bow that actually has a windlass and only while it is empty.
            else
            {
                bool preloadOpt = isPreloadBow(pc) && !pc->crossbowPreloaded;
                if (preloadOpt)
                {
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    printw("Fire %s ('f'/Enter)", cleanName(d->player->equipment[RANGED_SLOT].name).c_str());
                    printw(", pre(l)oad the windlass");
                    printw("?  ('q' cancels)");
                    refresh();
                    bool cancelled = false, preloading = false;
                    while (true)
                    {
                        int ck = gameGetch();
                        if (ck == 'l' || ck == 'L') { preloading = true; break; }
                        if (ck == 'f' || ck == 'F' || isYesKey(ck)) { break; }
                        if (ck == 'q' || ck == '-' || ck == ESC_KEY) { cancelled = true; break; }
                    }
                    if (cancelled)
                        break;
                    if (preloading)
                    { // cranking IS the action -- it never falls through to a shot
                        move(MESSAGE_ROW, 0);
                        clrtobot();
                        if (!crossbowPreload(d))
                            break; // its own refusal is already on the row; no turn spent
                        return init_cell(pc->row, pc->col, '@', 0, pc);
                    }
                }
            }
            // (b215, owner: "crossbow should not have infinite ammo" -- the old artifact
            // infinite-ammo path, its conjured-bolt flavor, and the best-basic free-ride
            // are all gone. The Pixilated Crossbow nocks and SPENDS ammo like any bow;
            // only its multishot's one-ammo-per-volley rule remains special.)
            if (d->player->ammo <= 0 && !rackedShot)
            {
                setMessage("out of ammunition! find more before you can fire again");
                break;
            }
            // Weapon-ammo fit (batch 60): checked before target selection so a mismatch
            // costs nothing.
            {
                bool anyFit = false;
                for (int t = 0; t < AMMO_TYPE_COUNT; t++)
                    if (d->player->ammoByType[t] > 0
                        && ammoFitsWeapon(d->player->equipment[RANGED_SLOT], t))
                        anyFit = true;
                if (!anyFit && !rackedShot)
                {
                    setMessage("nothing you carry fits the %s.",
                               cleanName(d->player->equipment[RANGED_SLOT].name).c_str());
                    break;
                }
            }
            // Batch 70: a shot no longer needs a mark. With enemies in sight the target
            // picker runs as ever ('f' opts out into the ray); with an empty sky it hands
            // straight to the free-aim ray -- swing it with '4'/'6', loose with 'r'.
            bool wantFree = false;
            int freeLandR = -1, freeLandC = -1;
            bool freeShot = false;
            bool freeWall = false; // b420: the free-aimed lane died on rock (harpoon anchor)
            // litOnly (owner report): a monster you glimpsed and then lost from sight can no
            // longer be cycle-targeted -- only what stands in your CURRENT lit vision is a mark.
            // Firing blind into the dark still works via 'f' (freeAimRay swings a ray down the lane).
            Monster *toAttack = NULL;
            if (pc->goldWarp > 0)
            { // b366 (owner): the gilding corrupts the target picker itself -- while the
              // warp holds there is no trusting a mark, so every shot is a FREE-AIMED ray.
                setMessageColor(COLOR_YELLOW, "You don't know what's real - it'll be a shot in the dark!");
                messageWaitMore();
                wantFree = true;
            }
            else
            {
                toAttack = selectTarget(*d, "ranged combat - input 'q' to cancel and 'r' to attack the monster on the '*'", 'r', true, &wantFree, true);
            }
            if (wantFree)
            {
                if (!freeAimRay(d, &toAttack, &freeLandR, &freeLandC, &freeWall))
                {
                    break; // no ammo spent, no turn lost
                }
                freeShot = true;
            }
            move(MESSAGE_ROW, 0);
            clrtobot();
            if (!toAttack && !freeShot)
            {
                break;
            }
            // Travel identity (batch 60): the shot flies a real LINE. If another body
            // stands in the lane, IT takes the arrow -- the chosen mark goes unharmed
            // behind its cover. Firing lanes are the archer's geometry now. (A free-aimed
            // shot already IS its lane -- freeAimRay returned the first body on it.)
            if (!freeShot)
            {
                Monster *inLane = firstMonsterOnRay(d, toAttack->row, toAttack->col);
                if (inLane && inLane != toAttack)
                {
                    sameTurnGate();
                    setMessage("%s stands in the lane -- your shot takes it instead!",
                               cleanName(inLane->name).c_str());
                    debugLogEvent("RANGED lane intercept: %s covered the mark",
                                  cleanName(inLane->name).c_str());
                    toAttack = inLane;
                }
            }
            int mult = 100;
            int shotType = AMMO_ARROW; // what actually leaves the string (drives the b60 riders)
            char ammoStr[48];
            {
                // make sure the active type has shots AND fits the weapon (batch 60);
                // otherwise load the first type that does
                if (d->player->ammoByType[d->player->activeAmmo] <= 0
                    || !ammoFitsWeapon(d->player->equipment[RANGED_SLOT], d->player->activeAmmo))
                {
                    for (int t = 0; t < AMMO_TYPE_COUNT; t++)
                        if (d->player->ammoByType[t] > 0
                            && ammoFitsWeapon(d->player->equipment[RANGED_SLOT], t))
                        {
                            d->player->activeAmmo = t;
                            break;
                        }
                }
                int at = d->player->activeAmmo;
                // b488 (owner round-37): a PRELOADED Pixilated Crossbow bolt already left the
                // quiver when it was racked -- fire it from the windlass without spending a
                // second shaft (and it uses the type that was racked, not the current active).
                if (rackedShot)
                {
                    at = pc->crossbowPreloadAmmo; // no consumption -- the bolt is in the windlass
                }
                // b336 (a fletcher's ring): FLETCHER_SAVE_PCT% of loosed shots are simply
                // not spent -- the craft finds its way back to the quiver.
                else if (playerHasEquipped(*d->player, "Fletcher's ring")
                    && generateValue(0, 99) < FLETCHER_SAVE_PCT)
                {
                    setMessagePassive("[the fletcher's ring spares the shaft]");
                    debugLogEvent("FLETCHER saved one %s", ammoName(at).c_str());
                }
                else
                {
                    d->player->ammoByType[at]--;
                    d->player->ammo--;
                }
                mult = ammoMultiplier(at);
                shotType = at;
                snprintf(ammoStr, sizeof(ammoStr), "%d %s", d->player->ammoByType[at], ammoName(at).c_str());
            }
            // b693 (owner round-57): decided BEFORE the flight is drawn, because the cape fires
            // in the middle of that animation. b628's universal stands above it: an evade-counter
            // or a netted foe cannot slip anything, and Meta Knight is no exception.
            bool mkSlipsShot = toAttack && !toAttack->dead
                               && toAttack->artifactKind == AK_METAKNIGHT
                               && !monsterCannotEvade(*d->player, toAttack);
            // The loose itself is audible whatever the outcome -- ranged combat has its own
            // voice (the "pew" twang) instead of borrowing melee's thud only on plain hits.
            playSound(SFX_RANGED);
            // b225 (owner): watch the shaft fly. b237 (owner): the traveling '*' is tinted by
            // the AMMO in flight -- fire red, leechwood green, hammerhead blue, bolt pink,
            // lantern orange, harpoon yellow, everything plain a clean white.
            {
                int impR = toAttack ? toAttack->row : freeLandR;
                int impC = toAttack ? toAttack->col : freeLandC;
                int flightColor = (shotType == AMMO_FIRE) ? COLOR_RED
                                : (shotType == AMMO_LEECH) ? COLOR_GREEN
                                : (shotType == AMMO_HAMMER) ? COLOR_BLUE
                                : (shotType == AMMO_BOLT) ? PINK_PAIR
                                : (shotType == AMMO_LANTERN) ? ORANGE_PAIR
                                : (shotType == AMMO_HARPOON) ? COLOR_YELLOW
                                : COLOR_WHITE;
                animateRangedShot(d, impR, impC, flightColor);
                // b693 (owner round-57): the shaft has just been walked up to his tile and has
                // not landed yet -- this is the beat the cape opens on. He is gone before the
                // impact resolves; the dodge chain below reports the miss. (An arrow he cannot
                // slip -- the evade-counter or the net, b628's universal -- never gets here.)
                if (mkSlipsShot)
                {
                    mkSlipsShot = mkSlipArrow(d, toAttack); // false = boxed in; he takes it
                }
                // (b784: the thrown knife's stick-and-stack recovery left with the knives.)
            }
            // b758 (owner round-65: "give it a mode for ranged attacks too, where after one ranged
            // attack it will cut the next one out of the air and advance 2 tiles towards you"). The
            // FIRST shot lands normally; the ronin has seen it now. The SECOND is sliced out of the
            // air and it closes RONIN_CUT_ADVANCE tiles while it does. libVerbUsed bit 0 is the
            // "has seen a shot" latch (a guardian is never a Great Library class, so the field is
            // free on this body) -- and it re-arms after the cut, so the pattern is: shoot, shoot,
            // it is on you. Shooting a ronin is a decision with a second half.
            for (int ri = 0; ri < d->numMons; ri++)
            {
                Monster &rn = d->monsters[ri];
                if (rn.dead || rn.artifactKind != AK_DAISHO || rn.dazzled > 0) { continue; }
                if (!monsterSeesPlayer(rn, *d)) { continue; }
                if (!(rn.libVerbUsed & 1))
                {
                    rn.libVerbUsed |= 1; // it has watched one shaft fly -- the next is read
                    break;
                }
                rn.libVerbUsed &= ~1; // spent: the pattern starts over
                int rdr = (pc->row > rn.row) - (pc->row < rn.row);
                int rdc = (pc->col > rn.col) - (pc->col < rn.col);
                int moved = 0;
                for (int step = 0; step < RONIN_CUT_ADVANCE; step++)
                {
                    int nr3 = rn.row + rdr, nc3 = rn.col + rdc;
                    if (nr3 < 1 || nr3 > MAX_USE_ROW || nc3 < 1 || nc3 > MAX_USE_COL) { break; }
                    if (d->map[nr3][nc3].hardness != 0 || d->map[nr3][nc3].entity) { break; }
                    d->map[rn.row][rn.col].entity = NULL;
                    rn.row = nr3; rn.col = nc3;
                    d->map[nr3][nc3].entity = (Entity *) &rn;
                    moved++;
                }
                playSound(SFX_DODGE);
                sameTurnGate();
                setMessageColor(COLOR_CYAN, "the ronin shade has your rhythm -- it CUTS the shaft out of the air%s.",
                                moved > 0 ? " and comes on" : "");
                debugLogEvent("GUARD ronin cut a shaft and advanced %d", moved);
                drawDungeon(*d, 1);
                return init_cell(pc->row, pc->col, '@', 0, pc); // the shot is spent, cut in flight
            }
            // b757: THE DEADEYE'S ANSWER. A shot taken from a tile it has RANGED is answered
            // instantly and hard -- that is the price of shooting twice from the same spot, and the
            // whole reason the flat arrow-read could be retired. Fired here, before the player's own
            // shot resolves, so the answer is genuinely simultaneous rather than a delayed reprisal.
            for (int di = 0; di < d->numMons; di++)
            {
                Monster &dm = d->monsters[di];
                if (dm.dead || dm.artifactKind != AK_INFINITY || dm.dazzled > 0) { continue; }
                if (dm.guardAimR != pc->row || dm.guardAimC != pc->col) { continue; }
                if (!monsterSeesPlayer(dm, *d)) { continue; }
                sameTurnGate();
                setMessageColor(COLOR_RED, "you loose from ground the deadeye already ranged -- it was waiting for exactly that.");
                debugLogEvent("GUARD deadeye ANSWERED a shot from its ranged tile (%d,%d)",
                              pc->row, pc->col);
                archerTryShoot(d, &dm, -1, GUARD_INFINITY_ANSWER_PCT);
                if (pc->HP <= 0) { return init_cell(pc->row, pc->col, '@', 0, pc); }
                break; // one answer per shot
            }
            g_playerActionKind = ACT_RANGED; // two-type speed: a shot is priced as a drawn attack
            // Batch 265 (owner): a PRELOADED Pixilated Crossbow bolt looses at half the draw --
            // consumed here so it covers every outcome (hit, dodge, free-aim into the dark).
            // g_playerActionTimePct scales the re-enqueue's shot cost (the proven brace path).
            if (pc->crossbowPreloaded && isPreloadBow(pc)) // b568 (#38): pixilated OR heavy crossbow
            {
                pc->crossbowPreloaded = false;
                pc->crossbowPreloadAmmo = -1; // b488: the racked bolt is spent
                g_playerActionTimePct = PIXI_PRELOAD_TIME_PCT;
                debugLogEvent("PRELOAD shot loosed at %d%% draw time", PIXI_PRELOAD_TIME_PCT);
            }
            // (b794: the b570 shot-arms-the-feet burst is gone -- the harrier's spool is built
            // by STEPS now and let out by any non-step, this shot included. The shot itself is
            // priced BEFORE the postlude resets the count, so a spooled loose fires quick --
            // run, run, shoot is the whole identity. Driver: the runGame postlude.)
            // A free-aimed shot with no body on the lane (batch 70): the arrow simply flies.
            // It cost the ammo and the draw all the same -- and a lantern arrow still bursts
            // where it lands; the flesh-bound riders (barbs, fire, hammerhead) need flesh.
            if (!toAttack)
            {
                debugLogEvent("RANGED free-aim into the dark -> (%d,%d) (ammo %s)",
                              freeLandR, freeLandC, ammoStr);
                // b420 (owner: "make it so you can aim grappling hook arrows at walls and
                // pull yourself to them"): a free-aimed harpoon whose lane dies on rock is
                // a thrown grapnel -- the winch shaft bites the face and reels the archer
                // to the last open tile before it (the b388 reel idiom). The shaft is
                // spent either way; an occupied landing or the sealed stage's edge refuses
                // the haul and the shot just splinters as before.
                if (shotType == AMMO_HARPOON && freeWall && freeLandR >= 0
                    && !(freeLandR == pc->row && freeLandC == pc->col)
                    && !d->map[freeLandR][freeLandC].entity
                    && !leoStageLocks(d, freeLandR, freeLandC))
                {
                    d->map[pc->row][pc->col].entity = NULL;
                    playSound(SFX_DODGE);
                    animatePlayerReel(d, freeLandR, freeLandC); // b444: reel the @ down the line
                    pc->row = freeLandR;
                    pc->col = freeLandC;
                    d->map[freeLandR][freeLandC].entity = pc;
                    updateVisible(d);
                    drawDungeon(*d, 1);
                    setMessageColor(COLOR_CYAN,
                                    "the harpoon bites the rock face -- you HAUL yourself down the line! (ammo: %s)",
                                    ammoStr);
                    debugLogEvent("RANGED harpoon wall-haul to (%d,%d)", freeLandR, freeLandC);
                    maskAttackReveal(*d, false); // the haul is as loud as any shot
                    airborneSpend(d);
                    return d->map[pc->row][pc->col];
                }
                if (g_freeAimDuckedAlly)
                    // b306 (owner): the lane passed over Partner Pikachu with nothing behind
                    // him -- the shot was "going to hit" him. He reads the call and slips it.
                    setMessageColor(COLOR_YELLOW, "You call out your shot to Pikachu and he dodges it!");
                else if (shotType == AMMO_LANTERN && freeLandR >= 0
                    && burstLanternAt(d, freeLandR, freeLandC))
                    setMessageColor(COLOR_YELLOW,
                                    "the lantern arrow bursts -- light pools where it fell. (ammo: %s)", ammoStr);
                else if (freeLandR < 0)
                    setMessage("your shot splinters against the stone. (ammo: %s)", ammoStr);
                else
                    setMessage("the shot streaks away into the dark. (ammo: %s)", ammoStr);
                // b498 (owner round-37): the free-aim multishot fans two side-bolts off the aim
                // even when the CENTER bolt found nothing -- the narrower spread may still bite.
                // (bowName isn't in scope this early -- read the ranged slot directly.)
                if (cleanName(d->player->equipment[RANGED_SLOT].name) == "Pixilated Crossbow"
                    && d->player->pixiEnchant == 2 && freeLandR >= 1)
                    pixiMultishotFree(d, freeLandR, freeLandC, NULL, mult, shotType);
                maskAttackReveal(*d, false); // even a shot at nothing gives the archer away
                airborneSpend(d);
                return d->map[d->player->row][d->player->col];
            }
            // b364 (owner): the WINTER SOLDIER (nee Medusa) guards Cap's shield -- and the
            // metal arm CATCHES. A shot aimed his way is snatched clean out of the air
            // WINTER_CATCH_PCT% of the time and hurled straight back: his own blow at
            // WINTER_RETURN_PCT%, too fast for shield or bubble -- only your feet answer it.
            if (toAttack->artifactKind == AK_AEGIS && !toAttack->dead
                && generateValue(0, 99) < WINTER_CATCH_PCT)
            {
                if (pc->comboHits > 0 && playerHasEquipped(*pc, "The Sensei's Wraps"))
                { // the flat catch bypasses rollMonsterDodge -- break the combo here too
                    pc->comboHits = 0;
                    sameTurnGate();
                    setMessage("your combo breaks!");
                }
                playSound(SFX_DODGE);
                sameTurnGate();
                setMessageColor(COLOR_CYAN, "the Winter Soldier's metal arm snaps up -- he CATCHES your %s out of the air!",
                                ammoName(shotType).c_str());
                if (generateValue(0, 99) < clamp(playerEvasionPct(*pc, toAttack->accuracy,
                                                                  attackerInBlockArc(*pc, toAttack->row, toAttack->col), true),
                                                 0, EVASION_CAP_PCT))
                {
                    sameTurnGate();
                    setMessage("he hurls it straight back -- you barely twist aside!");
                    debugLogEvent("GUARD Winter Soldier caught the %s; the return missed",
                                  ammoName(shotType).c_str());
                }
                else
                {
                    int back = calculateDamageToPlayer(*toAttack, *pc, monsterBlowDefPct(*d, *toAttack));
                    back = max(1, back * WINTER_RETURN_PCT / 100);
                    if (back >= pc->HP && pc->HP > 1 && !pc->cloakDeathSaveUsed
                        && playerHasEquipped(*pc, "The Cloak of Levitation"))
                    { // the cloak's once-per-run rescue reads returned steel like any shot
                        back = pc->HP - 1;
                        pc->cloakDeathSaveUsed = true;
                        sameTurnGate();
                        setMessageColor(COLOR_GREEN, "The Cloak of Levitation snatches you from death -- you cling to life at 1 HP! (it can do this but once)");
                    }
                    pc->HP -= back;
                    flagDamageFlash(pc);
                    debugLogEvent("GUARD Winter Soldier returned the %s for %d -> %d/%d HP",
                                  ammoName(shotType).c_str(), back, pc->HP, pc->maxHP);
                    if (pc->HP <= 0)
                    {
                        playSound(SFX_DEATH);
                        debugLogEvent("DEATH player killed by the Winter Soldier's return at depth %d", pc->depth);
                        playerDeath(*d, "The Winter Soldier returned your own shot -- with interest.");
                        endwin();
                        exit(0);
                    }
                    playSound(SFX_HURT);
                    sameTurnGate();
                    setMessageColor(COLOR_RED, "he hurls it straight back -- it takes you for %d! (%d/%d HP)",
                                    back, pc->HP, pc->maxHP);
                    if (pc->chugging > 0)
                    { // returned steel spills the jug like any other hit
                        pc->chugging = 0;
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "your chugging was interrupted...");
                    }
                }
                maskAttackReveal(*d, false);
                airborneSpend(d);
                return d->map[d->player->row][d->player->col];
            }
            // Bow identities (batch 47): the equipped bow shapes HOW this shot resolves --
            // recurve snap-release, warbow crit bonus, longbow hobble, crossbow punch-through.
            std::string bowName = cleanName(d->player->equipment[RANGED_SLOT].name);
            int targDist = max(abs(toAttack->row - d->player->row), abs(toAttack->col - d->player->col));
            bool snapShot = bowName == "Recurve bow"
                         && targDist <= rangedMaxDist(d->player) - RECURVE_SNAPSHOT_MARGIN;
            // Nimble monsters can dodge the shot too (ammo is already spent -- a clean miss).
            // Shooting from the air (Cloak of Levitation flight) is an awkward angle: the target
            // gets LEVITATION_ACCURACY_DROP extra dodge against it. (b757: the elven deadeye's flat
            // arrow-read is retired -- b628's lesson was that flat projectile reads are the wrong
            // tool, and hard-countering the ranged build on the guardian of a BOW was the worst
            // remaining case. It PRE-AIMS a tile instead; see GUARD_INFINITY_ANSWER_PCT.)
            bool arrowDodged;
            // b463 (owner round-35): a foe that hasn't noticed you can't slip a shot it never
            // saw (b455) -- captured BEFORE the roll (the hit itself may wake it) to flavour the
            // sure-hit line below. REFLEX/ASSASSIN killers answer on reflex, so they're excluded.
            bool shotUnaware = !toAttack->aware && !(toAttack->traits & (REFLEX | ASSASSIN));
            if (monsterCannotEvade(*d->player, toAttack))
            {
                arrowDodged = false; // b376: the counter's shot cannot be slipped -- even by a read
            }
            else if (mkSlipsShot)
            {
                arrowDodged = true; // b693: the cape already answered it, mid-flight, above
            }
            else if (toAttack->artifactKind == AK_LEO) // batch 117: legendary neutral reads shots
                arrowDodged = generateValue(0, 99) < LEO_ARROW_DODGE_PCT;
            else if (guardianAirborne(*toAttack)) // a gargoyle wheeling aloft is a hard mark (batch 86)
                arrowDodged = generateValue(0, 99) < GARGOYLE_AIR_ARROW_DODGE_PCT;
            else if (toAttack->traits & REFLEX) // the glass-cannon ambushers read arrows the same way
                arrowDodged = generateValue(0, 99) < REFLEX_ARROW_DODGE_PCT;
            else if (snapShot)
                arrowDodged = false; // the recurve's point-blank release outpaces ordinary dodges
            else
                arrowDodged = rollMonsterDodge(toAttack, *d,
                                               d->player->flying > 0 ? LEVITATION_ACCURACY_DROP : 0,
                                               false,  // a shot never gets the obsidian edge's bite
                                               true);  // ...and aims with the DRAW arm's accuracy (b61)
            if (arrowDodged)
            {
                if (toAttack->traits & REFLEX)
                    reflexArrowDodgeReveal(*d, *toAttack); // b512: flowing around it gives it away
                // The Sensei's Wraps (batch 109): the flat projectile-reads (deadeye,
                // gargoyle, REFLEX) bypass rollMonsterDodge -- break the combo here too.
                if (pc->comboHits > 0 && playerHasEquipped(*pc, "The Sensei's Wraps"))
                {
                    pc->comboHits = 0;
                    sameTurnGate();
                    setMessage("your combo breaks!");
                }
                playSound(SFX_DODGE);
                sameTurnGate();
                // b693: his cape line was spoken during the flight and says it all -- don't
                // trump it with a generic "dodges your shot"; the ammo count rides the feed.
                if (mkSlipsShot)
                    setMessagePassive("[the arrow is spent on empty air -- ammo: %s]", ammoStr);
                else if (toAttack->artifactKind == AK_INFINITY)
                    setMessage("it dodged your arrow! (ammo: %s)", ammoStr);
                else if (guardianAirborne(*toAttack))
                    setMessage("your shot glances off %s as it wheels aloft! (ammo: %s)", cleanName(toAttack->name).c_str(), ammoStr);
                else if (toAttack->traits & REFLEX)
                    setMessage("%s flows around your shot! (ammo: %s)", cleanName(toAttack->name).c_str(), ammoStr);
                else
                    setMessage("%s dodges your shot! (ammo: %s)", cleanName(toAttack->name).c_str(), ammoStr);
                debugLogEvent("RANGED %s dodged (eva %d)", cleanName(toAttack->name).c_str(), toAttack->evasion);
                // (Batch 207: the heavy crossbow no longer overpenetrates -- the lane-pierce
                // identity moved to the Pixilated Crossbow's enchant.) b520: a ducked shaft is no
                // longer spent on the whiff -- it flies on down the lane (boltOverpenetrate below).
                // Batch 264 (owner: "when the multishot crossbow misses its first shot it
                // doesn't even try to hit the other targets"): the fan is a SEPARATE volley
                // of side-bolts -- the primary being ducked is no reason to hold them. Fire
                // it here too, before the early return the dodge used to bail on.
                if (bowName == "Pixilated Crossbow" && d->player->pixiEnchant == 2 && !freeShot)
                {
                    pixiMultishot(d, toAttack, mult, shotType);
                }
                else if (bowName == "Pixilated Crossbow" && d->player->pixiEnchant == 2 && freeShot && freeLandR >= 1)
                {
                    pixiMultishotFree(d, freeLandR, freeLandC, toAttack, mult, shotType); // b498
                }
                // b520 (owner round-41: "arrows aimed at a monster that miss should continue
                // traveling beyond it"): the dodged shaft is NOT spent on the whiff -- it flies on
                // down its lane to the next body, which rolls its own dodge (boltOverpenetrate, the
                // pierce machinery, at full force). It stops on the first body it actually hits: an
                // arrow is not a laser. The base damage mirrors the landed path below; per-body
                // mods (sneak/crit/guardian) are applied inside for whatever it strikes.
                {
                    int flyOnBase = calculateDamageToMonster(*d->player, true);
                    boltOverpenetrate(d, toAttack, flyOnBase * mult / 100, 100, shotType, 1);
                }
                airborneSpend(d); // an airborne shot spends a flight point, hit or miss
                return d->map[d->player->row][d->player->col]; // the shot is spent; turn ends
            }
            g_maskSneakHit = false; // fresh shot: track whether a sneak bonus lands this attack
            int baseDmg = calculateDamageToMonster(*d->player, true);
            int damage = baseDmg * mult / 100;
            damage = applyPlayerAttackMods(d, toAttack, damage, // sneak bonus + guardian mods
                                           bowName == "Composite warbow" ? WARBOW_CRIT_BONUS_PCT : 0,
                                           true); // ranged: crit rolls off the draw arm's accuracy (b61)
            toAttack->HP -= damage;
            flagDamageFlash(toAttack);
            // b463 (owner round-35): a shot that lands on a foe which never sensed you reads as a
            // sure hit. Gated off the mask/flight sneakstrike (announceSneakStrike owns that
            // callout) so an unmasked shot from cover gets its own acknowledgement.
            if (shotUnaware && !g_maskSneakHit)
            {
                sameTurnGate();
                setMessage("%s didn't sense your presence - your attack lands true!", cleanName(toAttack->name).c_str());
            }
            // b456 (owner round-34): a shot that lands on a nimble foe reads as threaded past its
            // dodge -- the accuracy-vs-evasion contest made visible on the bow too.
            else if (toAttack->evasion > 0 && g_lastMonsterDodgePct >= EVASION_NOTABLE_PCT
                && !g_maskSneakHit && generateValue(0, 99) < 50)
            {
                sameTurnGate();
                setMessage("your shot threads %s's dodge!", cleanName(toAttack->name).c_str());
            }
            // b528 (owner round-41): a revealed Master Kohga shot with a bow/knife gets his own
            // whip-around callout (weapon- and ammo-aware); it consumes the sneak flag so the
            // generic line below no-ops. Ordinary foes fall through to announceSneakStrike.
            announceKohgaRangedSneak(pc, shotType);
            announceSneakStrike(); // sneakstrike callout sits ABOVE the shot's damage line
            if (toAttack->HP <= 0)
            {
                playSound(SFX_KILL);
                int bounty = killEntity(toAttack, d);
                sameTurnGate(); // count this shot so a same-turn monster reply gates after it
                setMessage("%syou dealt %d damage! %s slain! (+%d gold, ammo: %s)",
                           critTag(), damage, cleanName(toAttack->name).c_str(), bounty, ammoStr);
                debugLogEvent("RANGED kill %s (dealt %d, +%d gold, ammo %s)",
                              cleanName(toAttack->name).c_str(), damage, bounty, ammoStr);
                d->map[toAttack->row][toAttack->col].entity = NULL;
            }
            else
            {
                playSound(SFX_HIT); // the arrow's thud on flesh; the twang already played at the loose
                // Batch 75 (owner spec): the longbow's per-hit hobble is GONE -- slowing the
                // mark is now the sole province of BARBED arrows (below), so the property lives
                // on the ammo you buy, not on a stock bow. The longbow keeps its reach and
                // hard-hitting shaft as its identity.
                sameTurnGate(); // count this shot so a same-turn monster reply gates after it
                setMessage("%syou dealt %d damage! %s has %s health (ammo: %s)",
                           critTag(), damage, cleanName(toAttack->name).c_str(), monsterHpStr(*d, toAttack).c_str(), ammoStr);
                debugLogEvent("RANGED hit %s for %d -> %d HP (ammo %s)",
                              cleanName(toAttack->name).c_str(), damage, toAttack->HP, ammoStr);
                // BOSS_ENRAGE: every projectile that lands only feeds the boss's fury -- it grows
                // faster and hits harder with each shot, punishing a purely ranged approach.
                if (toAttack->isBoss && (toAttack->bossProps & BOSS_ENRAGE))
                {
                    toAttack->speed += BOSS_ENRAGE_SPEED;
                    StatRange bd = toAttack->damage;
                    bd.set_base(bd.get_base() + BOSS_ENRAGE_DMG);
                    toAttack->damage = bd;
                    sameTurnGate();
                    // b791: the same b734 leak class the owner flagged on the barbed/halberd
                    // lines -- the ROAR carries the warning, the figures stay in the -d log.
                    setMessageColor(COLOR_RED, "%s ROARS -- your shot only enrages it!",
                                    cleanName(toAttack->name).c_str());
                    debugLogEvent("BOSS enrage: +%d spd -> %d, +%d dmg base -> %d",
                                  BOSS_ENRAGE_SPEED, toAttack->speed, BOSS_ENRAGE_DMG, bd.get_base());
                }
                // (No bossCounterstrike here: the counterstrike is a melee riposte -- the
                // Dungeon Lord cannot lash back across the room at a ranged attacker.)
            }
            // Special-shot riders (batch 60; the body lives in applyAmmoRiders since batch
            // 108 so the crossbow's punched-through body can catch them too).
            applyAmmoRiders(d, toAttack, damage, shotType);
            // (b382, owner: "capability based on negating its weakness" -- the b207 NAIL and
            // its b377 refractory are retired whole. The heavy crossbow's identity is the
            // OVERWATCH now: see overwatchTryFire below and the 'o' key.)
            // The Pixilated Crossbow's enchants (b209): PIERCING IV drives the bolt on
            // THROUGH bodies down the lane (up to PIXI_PIERCE_BODIES in all, full force,
            // a corpse doesn't stop it); MULTISHOT fans two more bolts off the aim ray
            // (one ammo, ammo riders on every bolt).
            if (bowName == "Pixilated Crossbow" && d->player->pixiEnchant == 1)
            {
                boltOverpenetrate(d, toAttack, damage, 100, shotType, PIXI_PIERCE_BODIES - 1);
            }
            if (bowName == "Pixilated Crossbow" && d->player->pixiEnchant == 2 && !freeShot)
            {
                pixiMultishot(d, toAttack, mult, shotType);
            }
            else if (bowName == "Pixilated Crossbow" && d->player->pixiEnchant == 2 && freeShot && freeLandR >= 1)
            {
                pixiMultishotFree(d, freeLandR, freeLandC, toAttack, mult, shotType); // b498: narrower free-aim fan
            }
            maskAttackReveal(*d, false); // a shot may reveal the masked player to every onlooker
                                         // in sight (b784: the silent knife whisper left the game)
            airborneSpend(d);                              // an airborne shot spends a flight point
            return d->map[d->player->row][d->player->col]; // attacking ends the player's turn in place
        }
        case 'a':
        { // the ARTIFACT ABILITY key (batch 105, owner: "the new artifact ability button,
          // for artifacts which have one"): the Cloak's flight (once 'v') and the Wicked
          // torch's FULL NOVA live here -- and 'a' still serves the halberd's reach thrust
          // (batch 47). With several at hand a one-key chooser picks; airborne, 'a' LANDS.
            move(MESSAGE_ROW, 0);
            clrtobot();
            if (pc->flying > 0)
            {
                if (cloakLand(d, false))
                    return init_cell(pc->row, pc->col, '@', 0, pc); // landing spends the turn
                break;                                              // something below: no turn spent
            }
            bool canFly = playerHasEquipped(*pc, "The Cloak of Levitation");
            bool canNova = playerHasWickedTorch(pc);
            // Batch 313 (owner): the Vorpal Blade's 'a' is its snicker-snack wave -- it used
            // to fall through to reachThrust, whose lane read the vorpal's SPECIAL die as a
            // pierce count: a single-file thrust, no red flash, no 3x3.
            // b727 (owner round-63 #4): the halberd's reach thrust left 'a' for 's', where its
            // crippling blow already lived -- both of its reaching attacks answer one key now and
            // 'a' is artifacts only, as the owner asked. What is left here is the Vorpal Blade's
            // snicker-snack wave, which IS an artifact ability.
            bool canThrust = hasVorpal(pc);
            bool canPika = pikaBallEquipped(*pc);
            bool canCape = playerHasEquipped(*pc, "Kirby's Tablecloth");
            bool canCO = playerHasEquipped(*pc, "Nell's CO Charm") && pc->coPoints >= CO_POINTS_MAX;
            bool canBubble = playerHasEquipped(*pc, "Shield-bubble armor"); // batch 111 toggle
            bool canMine = playerHasEquipped(*pc, "Spikeweed Shoes");       // batch 112 potato
            bool canGlaive = glaiveRecallable(d);                           // batch 129 recall
            // b790 (owner round-75 #24): a glaive AFIELD but out of reach used to vanish from
            // this menu entirely -- alone it produced "No applicable items." (a lie: there is an
            // applicable item, it is just far), and beside ONE other ability it made 'a' fire
            // that other thing the instant the key went down. It stays an option now; choosing
            // it says exactly what is wrong, and costs nothing.
            bool glaiveFar = !canGlaive && pc->equipment[RANGED_SLOT].type != NONE
                             && cleanName(pc->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet"
                             && pc->glaiveOut;
            bool canPantry = canCape && pc->clothFoodCt > 0;                // batch 131 eat from cloth
            bool canPot = playerCarriesBowl(pc) && (pc->potServings > 0 || pc->potEvilServings > 0); // batch 146 hotpot dump; b496 evil-soup slosh
            // (b726, owner round-63 #3: the PRELOAD left this menu for the 'r' ranged prompt,
            //  where the rest of the bow's verbs live. 'a' keeps only artifact abilities and the
            //  halberd's reach thrust -- see the ranged case above.)
            bool canCapThrow = playerHasEquipped(*pc, "Captain America's Shield"); // b322 ricochet
            bool canDash = playerHasEquipped(*pc, "Sonic's Blue High-Tops");        // b575 (#42) homing dash
            bool canVeil = pc->oneRingBound;                                       // b324 wraith-veil
            bool canWukong = playerHasEquipped(*pc, "Gold-Laced Chainmail");       // b365 furnace
            // b407 (owner): the Wicked Lasers beam-heat toggle. Offered while the torch is worn
            // AND either the mask is on (the beam breaks that stealth) or the heat is already
            // down (so it can always be turned back up) -- kept off the menu for a plain torch
            // build, where the passive sear has nothing to hide from.
            bool canHeatToggle = canNova && (playerMaskInvisible(*pc) || pc->torchHeatOff);
            if (weaponIs(pc, "Skewering war pike") && !canFly && !canNova && !canPika && !canCape && !canCO && !canBubble && !canMine && !canGlaive && !glaiveFar && !canPantry && !canPot && !canCapThrow && !canVeil && !canWukong && !canHeatToggle && !canDash)
            {
                setMessage("the pike's lunge is a committed two-handed drive -- 's' makes it now.");
                break;
            }
            int nOpts = (canFly ? 1 : 0) + (canNova ? 1 : 0) + (canThrust ? 1 : 0)
                        + (canPika ? 1 : 0) + (canCape ? 1 : 0) + (canCO ? 1 : 0)
                        + (canBubble ? 1 : 0) + (canMine ? 1 : 0)
                        + ((canGlaive || glaiveFar) ? 1 : 0)
                        + (canPantry ? 1 : 0) + (canPot ? 1 : 0)
                        + (canCapThrow ? 1 : 0) + (canVeil ? 1 : 0) + (canWukong ? 1 : 0)
                        + (canHeatToggle ? 1 : 0) + (canDash ? 1 : 0);
            if (nOpts == 0)
            {
                // b727: a halberd with no artifact in the kit would otherwise fall into
                // reachThrust here and fire the very move that just moved to 's'. Send the
                // player to the key that now owns both of its reaches.
                if (weaponIs(pc, "Halberd"))
                {
                    setMessage("the halberd's reach -- thrust and crippling blow both -- answers 's'.");
                    break;
                }
                // b764 (owner round-67 #1): with nothing in the kit that answers 'a', say so in
                // those words. reachThrust's own refusal ("only a piercing weapon...") reads as a
                // rule about THIS key, which since b727 it no longer is -- 'a' is artifacts plus
                // the vorpal wave, and a piercing haft answers 's'. Only a weapon that really does
                // still thrust off 'a' falls through.
                const Item &aw = pc->equipment[WEAPON_SLOT];
                bool aPierces = aw.type == Weapon
                                && (aw.special.get_base() != 0 || aw.special.get_spread() != 0);
                if (!aPierces) // asked as a QUESTION, so it must not roll (cf. playerMeleeReach)
                {
                    setMessage("No applicable items.");
                    break;
                }
                if (!reachThrust(d))
                    break;
                return init_cell(pc->row, pc->col, '@', 0, pc);
            }
            int choice;
            if (nOpts == 1)
                choice = canFly ? 'f' : (canNova ? 'n' : (canPika ? 'p' : (canCape ? 'c' : (canCO ? 'o' : (canBubble ? 'b' : (canMine ? 'm' : ((canGlaive || glaiveFar) ? 'g' : (canPantry ? 'e' : (canPot ? 'h' : (canCapThrow ? 's' : (canVeil ? 'v' : (canWukong ? 'w' : (canHeatToggle ? 'k' : (canDash ? 'z' : 't'))))))))))))));
            else
            {
                printw("which ability?");
                if (canFly)
                    printw(" (f)light");
                if (canNova)
                    printw(" (n)ova");
                if (canPika)
                    printw(" (p)artner");
                if (canCape)
                    printw(" (c)ape");
                if (canPantry)
                    printw(" (e)at from cloth");
                if (canCO)
                    printw(" (o) CO POWER"); // b411 (owner): key-in-parens FIRST like every
                                             // sibling -- the old "C(o) POWER" read as "press C"
                if (canBubble)
                    printw(" (b)ubble");
                if (canMine)
                    printw(" (m)ine");
                if (canGlaive)
                    printw(" (g)laive recall");
                else if (glaiveFar)
                    printw(" (g)laive recall [afield, out of reach]");
                if (canPot)
                    printw(" (h)otpot dump");
                if (canCapThrow)
                    printw(" (s)hield throw");
                if (canVeil)
                    printw(" (v)eil");
                if (canWukong)
                    printw(" (w)ukong's blessing");
                if (canHeatToggle)
                    printw(pc->torchHeatOff ? " (k) beam heat up" : " (k) beam heat down");
                if (canDash)
                    printw(" (z)oom dash");
                if (canThrust)
                    printw(" (t)he vorpal wave"); // b727: 'a' keeps only the artifact wave
                printw("  ('q' cancels)");
                refresh();
                int ak;
                for (ak = gameGetch();
                     ak != 'q' && ak != '-' && ak != ESC_KEY
                     && !(ak == 'f' && canFly) && !(ak == 'n' && canNova)
                     && !(ak == 'p' && canPika) && !(ak == 'c' && canCape)
                     && !(ak == 'e' && canPantry)
                     && !(ak == 'o' && canCO) && !(ak == 'b' && canBubble)
                     && !(ak == 'm' && canMine) && !(ak == 'g' && (canGlaive || glaiveFar))
                     && !(ak == 'h' && canPot)
                     && !(ak == 's' && canCapThrow)
                     && !(ak == 'v' && canVeil)
                     && !(ak == 'w' && canWukong)
                     && !(ak == 'k' && canHeatToggle)
                     && !(ak == 'z' && canDash)
                     && !(ak == 't' && canThrust);
                     ak = gameGetch())
                    ;
                move(MESSAGE_ROW, 0);
                clrtobot();
                if (ak == 'q' || ak == '-' || ak == ESC_KEY)
                    break;
                choice = ak;
            }
            bool spent;
            if (choice == 'f')
                spent = cloakLiftoff(d);
            else if (choice == 'n')
                spent = wickedNova(d);
            else if (choice == 'p')
                spent = pikachuCare(d);
            else if (choice == 'c')
                spent = capeAbility(d);
            else if (choice == 'e')
                spent = clothPantry(d);
            else if (choice == 'o')
                spent = coPowerActivate(d);
            else if (choice == 'b')
                spent = bubbleToggle(d);
            else if (choice == 'm')
                spent = mineAbility(d);
            else if (choice == 'g')
            {
                if (canGlaive)
                    spent = glaiveRecall(d);
                else
                { // b790: the honest refusal, in the glaive's own words -- no turn spent
                    setMessage("the fallen glaive lies beyond your call -- step within its reach (or walk over it) to take it back.");
                    spent = false;
                }
            }
            else if (choice == 'h')
                spent = hotpotFire(d);
            else if (choice == 's')
                spent = capShieldThrow(d);
            else if (choice == 'v')
                spent = oneRingVeilToggle(d);
            else if (choice == 'w')
                spent = wukongBlessing(d);
            else if (choice == 'k')
                spent = torchHeatToggle(d);
            else if (choice == 'z')
                spent = sonicDash(d);
            else
                spent = hasVorpal(pc) ? vorpalWave(d) : reachThrust(d);
            if (!spent)
                break;
            return init_cell(pc->row, pc->col, '@', 0, pc);
        }
        // b390 (owner round-26): 'S' (sprint) removed whole -- the key now falls through to
        // the default handler like any other unbound key.
        case 'o':
        { // b382: the heavy crossbow's OVERWATCH -- crank, settle, and set the loaded
          // bolt watching a straight compass lane. The first foe to step into it takes
          // the shot on ITS turn (overwatchTryFire, called from the move-commit seam).
            move(MESSAGE_ROW, 0);
            clrtobot();
            if (pc->overwatchArmed)
            { // 'o' again stands the watch down -- free, like cancelling a menu
                pc->overwatchArmed = false;
                setMessage("you lower the crossbow.");
                debugLogEvent("OVERWATCH lowered by hand");
                break;
            }
            // b568 (owner round-45 #38): OVERWATCH is retired -- the heavy crossbow's identity is
            // the racked bolt now (crossbowPreload, 'a'). No bow arms a watch anymore.
            {
                setMessage("overwatch is retired -- the heavy crossbow racks a bolt now ('a').");
                break;
            }
            if (pc->flying > 0)
            {
                setMessage("not while the cloak has you -- land first ('a').");
                break;
            }
            {
                bool haveBolt = false;
                for (int t = 0; t < AMMO_TYPE_COUNT; t++)
                {
                    if (pc->ammoByType[t] > 0 && ammoFitsWeapon(pc->equipment[RANGED_SLOT], t))
                    {
                        haveBolt = true;
                        break;
                    }
                }
                if (!haveBolt)
                {
                    setMessage("nothing to load -- the windlass cranks an empty groove.");
                    break;
                }
            }
            printw("overwatch which lane? (numpad; 'q' cancels)");
            refresh();
            {
                int ok, odr = 0, odc = 0;
                for (ok = gameGetch(); ok != 'q' && ok != '-' && ok != ESC_KEY && !keyToDir(ok, &odr, &odc); ok = gameGetch())
                    ;
                move(MESSAGE_ROW, 0);
                clrtobot();
                if (ok == 'q' || ok == '-' || ok == ESC_KEY || (odr == 0 && odc == 0))
                {
                    break;
                }
                pc->overwatchArmed = true;
                pc->overwatchDr = odr;
                pc->overwatchDc = odc;
                g_overwatchSetThisAction = true;
                g_playerActionKind = ACT_RANGED; // the crank is draw-arm work, priced like a shot
                setMessageColor(COLOR_CYAN, "you brace the crossbow, bolt watching %s.",
                                dirLabel(odr, odc));
                debugLogEvent("OVERWATCH set %s", dirLabel(odr, odc));
                return d->map[pc->row][pc->col];
            }
        }

        case 's':
        { // off-hand action (branch offhand_mechanics): the off-hand slot is a verb.
          // Shields BLOCK (brace until your next action); the striking tools -- hidden
          // dagger, poison dagger -- make a quick adjacent attack.
            move(MESSAGE_ROW, 0);
            clrtobot();
            // b355 (owner): the one off-hand verb that works ALOFT is the partner on your
            // shoulder -- Pikachu targets and zaps from up there (he just takes no steps;
            // the shoulder-hold in runGame). Everything else still needs the ground.
            if (pc->flying > 0 && !isPikaBall(pc->equipment[OFFHAND_SLOT]))
            {
                setMessage("not while the cloak has you -- land first ('a').");
                break;
            }
            // Batch 80 (owner): a two-hander has no off-hand tool, so 's' fires the weapon's
            // OWN signature move. Weapons without one fall through to the refusal below.
            // (b490's weapon-or-light chooser is retired with b748: no light rides a hand any
            // more, so nothing else can be competing for this key.)
            {
                std::string wpn = cleanName(pc->equipment[WEAPON_SLOT].name);
                if (wpn == "Greatsword")
                { // SWEEPING BLOW (batch 83, owner): a wide forward arc -- the THREE tiles ahead of
                  // you plus the TWO to either side (the front hemisphere; everything but the three
                  // behind). Each foe rolls its own dodge, at a normal blow -- 40% slower to swing.
                    printw("sweep which direction? (numpad; 'q' cancels)");
                    refresh();
                    int gk, gdr = 0, gdc = 0;
                    for (gk = gameGetch(); gk != 'q' && gk != '-' && gk != ESC_KEY && !keyToDir(gk, &gdr, &gdc); gk = gameGetch())
                        ;
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    if (gk == 'q' || gk == '-' || gk == ESC_KEY) break;
                    g_playerActionKind = ACT_MELEE;
                    g_maskSneakHit = false;
                    int hits = 0, slain = 0, bounty = 0, totDmg = 0, dodged = 0, present = 0;
                    int frontR = pc->row + gdr, frontC = pc->col + gdc; // b571 (#41): the tile "immediately in front"
                    // b770 (owner round-67 #12): the shove is a FOLLOW-THROUGH, so there has to be
                    // something to follow through FROM. b571's knockback fired on any flanked foe
                    // whatever the blade met in front, which handed the greatsword a free stunlock:
                    // aim the arc so the foe is a FLANK tile rather than the front one, and every
                    // swing shoved it back a tile before it could act. Against anything slower than
                    // the player that is a loop with no exit -- the owner's words, "it negates every
                    // slower monster". Requiring a body in front costs an honest fight nothing (in a
                    // real melee something IS in front of you) and costs the loop everything, because
                    // the loop's whole method is aiming at nobody. The knockback itself is untouched:
                    // the owner likes it as the answer to giving up the off-hand.
                    Entity *frontE = (frontR >= 1 && frontR <= MAX_USE_ROW && frontC >= 1 && frontC <= MAX_USE_COL)
                                     ? EntityHere(*d, frontR, frontC) : NULL;
                    bool bladeChecked = frontE && frontE != (Entity *)pc && !frontE->dead
                                        && !((Monster *)frontE)->friendly;
                    StrikeLedger swept;                 // one body, one cut, wherever it ends up standing
                    int chainR[8], chainC[8], nChain = 0; // b777: cells this arc LANDED on (chain origins)
                    for (int rr = pc->row - 1; rr <= pc->row + 1; rr++)
                        for (int cc = pc->col - 1; cc <= pc->col + 1; cc++)
                        {
                            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                            if (rr == pc->row && cc == pc->col) continue;
                            // front hemisphere only: offset . facing >= 0 keeps the 3 ahead + 2 sides
                            // and drops the 3 behind you (5 tiles for any facing, cardinal or diagonal).
                            if ((rr - pc->row) * gdr + (cc - pc->col) * gdc < 0) continue;
                            // b434 (owner): the arc can't wrap AROUND a wall -- a side tile is
                            // reached only if the 45-degree cell between it and the facing is open.
                            // (Sweeping into a flush wall no longer clips foes to either side.)
                            if (!sweepArcReaches(d, pc->row, pc->col, gdr, gdc, rr, cc)) continue;
                            Entity *e = EntityHere(*d, rr, cc);
                            if (!e || e == (Entity *)pc || e->dead) continue;
                            Monster *m = (Monster *)e;
                            if (m->friendly) continue; // never the partner (batch 107)
                            present++;
                            swept.add(m);
                            if (guardianAirborne(*m) || rollMonsterDodge(m, *d)) { dodged++; continue; }
                            // b598 (owner round-47 #6): only the tile straight ahead is the PRIMARY
                            // target; the flanking tiles of the arc are caught by the follow-through
                            // and take SWEEP_DMG_PCT% -- same rule as the bump-attack's flankers.
                            int base = calculateDamageToMonster(*pc, false);
                            if (!(rr == frontR && cc == frontC)) { base = max(base * SWEEP_DMG_PCT / 100, 1); }
                            int dmg = applyPlayerAttackMods(d, m, base);
                            m->HP -= dmg;
                            flagDamageFlash(m);
                            totDmg += dmg;
                            hits++;
                            if (nChain < 8) { chainR[nChain] = rr; chainC[nChain] = cc; nChain++; } // b777
                            if (m->HP <= 0) { bounty += killEntity(m, d); slain++; d->map[rr][cc].entity = NULL; }
                            // b571 (owner round-45 #41): a surviving foe the sweep catches NOT directly
                            // ahead is driven back one tile along the ray from you to it -- the flat of
                            // the blade shoves the flankers off (boss/bloons stand; the destination must
                            // be open floor). The pushed foe always lands OUTSIDE this 3x3 arc, so the
                            // sweep never re-processes it.
                            else if (bladeChecked && !(rr == frontR && cc == frontC)
                                     && !m->isBoss && !monsterIsBloon(*m))
                            {
                                int kdr = m->row > pc->row ? 1 : m->row < pc->row ? -1 : 0;
                                int kdc = m->col > pc->col ? 1 : m->col < pc->col ? -1 : 0;
                                int nr = m->row + kdr, nc = m->col + kdc;
                                if (nr >= 1 && nr <= MAX_USE_ROW && nc >= 1 && nc <= MAX_USE_COL
                                    && d->map[nr][nc].hardness == 0 && !d->map[nr][nc].entity)
                                {
                                    d->map[m->row][m->col].entity = NULL;
                                    m->row = nr; m->col = nc;
                                    d->map[nr][nc].entity = m;
                                    spikeMonsterEntered(d, m); // shoved onto the spikes, like a hammer throw
                                }
                            }
                        }
                    if (present == 0) { setMessage("nothing in the arc to sweep."); break; } // no turn spent
                    // b777 (owner round-71 #4): b546's SECOND forward row is gone -- the arc is the
                    // arc again, and the gauntlets carry out of every body it cut instead. Resolved
                    // after the whole sweep so the chain can never take a body the arc itself was
                    // still going to reach (and so the arc's own shove has already moved anything
                    // it was going to move).
                    RuthlessChain chain;
                    for (int i = 0; i < nChain; i++) { ruthlessChainFrom(d, chainR[i], chainC[i], swept, chain); }
                    flashSweepArea(d, pc->row, pc->col, gdr, gdc); // b95 white arc
                    g_playerActionTimePct = GREATSWORD_SWEEP_TIME_PCT;
                    announceSneakStrike();
                    playSound(slain > 0 ? SFX_KILL : (hits > 0 ? SFX_HIT : SFX_DODGE));
                    if (hits == 0)
                        setMessage("your sweeping blow whistles wide -- %d dodged!", dodged);
                    else if (slain > 0)
                        setMessage("your greatsword sweeps the arc for %d damage -- %d slain! (+%d gold)", totDmg, slain, bounty);
                    else
                        setMessage("your greatsword sweeps the arc -- %d foe%s struck for %d damage!", hits, hits == 1 ? "" : "s", totDmg);
                    debugLogEvent("MELEE greatsword sweep (dir %d,%d): %d hit, %d slain, %d dodged, %d dmg", gdr, gdc, hits, slain, dodged, totDmg);
                    ruthlessChainReport(d, chain); // b777: the gauntlets' own line, under the arc's
                    maskAttackReveal(*d);
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
                if (wpn == "Obsidian greatsword")
                { // HEAVY SMASH: a huge wind-up into one adjacent foe for MULT x a blow + dice,
                  // then a coin-flip the brittle glass SHATTERS (owner's idea was a guaranteed
                  // break; a shatter CHANCE lets the blade actually see use rather than be hoarded).
                    printw("HEAVY SMASH -- the blade may SHATTER! which direction? (numpad; 'q' cancels)");
                    refresh();
                    int sk, sdr = 0, sdc = 0;
                    for (sk = gameGetch(); sk != 'q' && sk != '-' && sk != ESC_KEY && !keyToDir(sk, &sdr, &sdc); sk = gameGetch())
                        ;
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    if (sk == 'q' || sk == '-' || sk == ESC_KEY) break;
                    int tr = pc->row + sdr, tc = pc->col + sdc;
                    Entity *e = (tr >= 1 && tr <= MAX_USE_ROW && tc >= 1 && tc <= MAX_USE_COL) ? EntityHere(*d, tr, tc) : NULL;
                    if (!e || e == (Entity *)pc || e->dead) { setMessage("nothing there to smash."); break; }
                    Monster *m = (Monster *)e;
                    g_playerActionKind = ACT_MELEE;
                    g_maskSneakHit = false;
                    if (guardianAirborne(*m))
                    {
                        setMessage("your smash passes beneath %s -- it is airborne!", cleanName(m->name).c_str());
                        return init_cell(pc->row, pc->col, '@', 0, pc);
                    }
                    g_playerActionTimePct = OBSIDIAN_SMASH_TIME_PCT;
                    if (rollMonsterDodge(m, *d))
                    {
                        playSound(SFX_DODGE);
                        setMessage("%s slips your ponderous smash!", cleanName(m->name).c_str());
                    }
                    else
                    {
                        int dmg = calculateDamageToMonster(*pc, false) * OBSIDIAN_SMASH_MULT
                                + OBSIDIAN_SMASH_BONUS_BASE + generateValue(0, OBSIDIAN_SMASH_BONUS_RAND - 1);
                        dmg = applyPlayerAttackMods(d, m, dmg);
                        m->HP -= dmg;
                        flagDamageFlash(m);
                        announceSneakStrike();
                        if (m->HP <= 0)
                        {
                            playSound(SFX_KILL);
                            int b = killEntity(m, d);
                            d->map[tr][tc].entity = NULL;
                            setMessageColor(COLOR_GREEN, "your heavy smash PULVERIZES %s for %d! (+%d gold)", cleanName(m->name).c_str(), dmg, b);
                        }
                        else
                        {
                            playSound(SFX_HIT);
                            setMessageColor(COLOR_YELLOW, "your heavy smash crashes into %s for %d! it has %s health",
                                            cleanName(m->name).c_str(), dmg, monsterHpStr(*d, m).c_str());
                        }
                    }
                    maskAttackReveal(*d);
                    if (generateValue(0, 99) < OBSIDIAN_SMASH_SHATTER_PCT)
                    {
                        pc->equipment[WEAPON_SLOT] = Item();
                        recomputePlayerSpeed(pc);
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "the obsidian greatsword SHATTERS into black glass!");
                        debugLogEvent("MELEE obsidian smash SHATTERED the blade");
                    }
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
                if (wpn == "Halberd")
                { // b727 (owner round-63 #4): BOTH of the halberd's reaching attacks answer 's'.
                  // The THRUST had been on 'a' since batch 47 and the CRIPPLING BLOW on 's' since
                  // batch 80 -- one weapon, two reaches, two different keys, and 'a' otherwise
                  // holds nothing but artifact abilities. A one-key chooser picks; the pike (whose
                  // lunge is the same reachThrust) has always been on 's' alone.
                    printw("the halberd's reach: (t)hrust or (c)rippling blow?  ('q' cancels)");
                    refresh();
                    int hk;
                    for (hk = gameGetch();
                         hk != 't' && hk != 'c' && hk != 'q' && hk != '-' && hk != ESC_KEY;
                         hk = gameGetch())
                        ;
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    if (hk == 'q' || hk == '-' || hk == ESC_KEY) break;
                    if (hk == 't')
                    { // the lunging reach thrust -- REACH_ATTACK_DIST out along a ray, driving
                      // on through for its pierce. Identical to the pike's 's' lunge.
                        if (!reachThrust(d))
                            break;
                        return init_cell(pc->row, pc->col, '@', 0, pc);
                    }
                  // CRIPPLING BLOW: the axe-hook chops a foe at REACH (a gap of one tile) -- 70%
                  // to land, half damage, and it hobbles the foe's speed by a third. It needs the
                  // room: it CANNOT hit a foe directly adjacent (that's what the ordinary swing is for).
                    printw("crippling blow which direction? (strikes a foe ONE tile off; 'q' cancels)");
                    refresh();
                    int ck, cdr = 0, cdc = 0;
                    for (ck = gameGetch(); ck != 'q' && ck != '-' && ck != ESC_KEY && !keyToDir(ck, &cdr, &cdc); ck = gameGetch())
                        ;
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    if (ck == 'q' || ck == '-' || ck == ESC_KEY) break;
                    int ar = pc->row + cdr, ac = pc->col + cdc; // the intervening (adjacent) tile
                    Entity *adj = (ar >= 1 && ar <= MAX_USE_ROW && ac >= 1 && ac <= MAX_USE_COL) ? EntityHere(*d, ar, ac) : NULL;
                    if (adj && adj != (Entity *)pc && !adj->dead)
                    { setMessage("too close for the hook -- crippling blow is for a foe one tile off, not in your face."); break; }
                    if (ar < 1 || ar > MAX_USE_ROW || ac < 1 || ac > MAX_USE_COL || d->map[ar][ac].hardness != 0)
                    { setMessage("no room to reach the hook over there."); break; }
                    int tr = pc->row + cdr * HALBERD_CRIPPLE_DIST, tc = pc->col + cdc * HALBERD_CRIPPLE_DIST;
                    Entity *e = (tr >= 1 && tr <= MAX_USE_ROW && tc >= 1 && tc <= MAX_USE_COL && d->map[tr][tc].hardness == 0)
                                ? EntityHere(*d, tr, tc) : NULL;
                    if (!e || e == (Entity *)pc || e->dead) { setMessage("nothing one tile away to cripple."); break; }
                    Monster *m = (Monster *)e;
                    g_playerActionKind = ACT_MELEE;
                    g_maskSneakHit = false;
                    if (guardianAirborne(*m))
                    {
                        setMessage("your hook swipes beneath %s -- it is airborne!", cleanName(m->name).c_str());
                        return init_cell(pc->row, pc->col, '@', 0, pc);
                    }
                    // The awkward chop lands only HALBERD_CRIPPLE_ACC_PCT% of the time (this IS
                    // its accuracy -- the target's ordinary dodge doesn't stack on top).
                    if (generateValue(0, 99) >= HALBERD_CRIPPLE_ACC_PCT)
                    {
                        playSound(SFX_DODGE);
                        setMessage("your crippling chop glances wide of %s.", cleanName(m->name).c_str());
                        maskAttackReveal(*d);
                        return init_cell(pc->row, pc->col, '@', 0, pc);
                    }
                    int dmg = applyPlayerAttackMods(d, m, max(1, calculateDamageToMonster(*pc, false) * HALBERD_CRIPPLE_DMG_PCT / 100));
                    m->HP -= dmg;
                    flagDamageFlash(m);
                    announceSneakStrike();
                    if (m->HP <= 0)
                    {
                        playSound(SFX_KILL);
                        int b = killEntity(m, d);
                        d->map[tr][tc].entity = NULL;
                        setMessageColor(COLOR_GREEN, "your hook drags %s down and finishes it for %d! (+%d gold)", cleanName(m->name).c_str(), dmg, b);
                    }
                    else if (m->isBoss)
                    { // Batch 184 (owner): the boss cannot be hobbled. The permanent cut stacked
                      // chop over chop (a logged win walked it 11 -> 7 -> 4 -> 3 and kited it to
                      // death without taking a single hit) -- the chip lands, the legs hold.
                        playSound(SFX_HIT);
                        setMessageColor(COLOR_YELLOW, "you hook %s for %d -- but its legs are beyond crippling!",
                                        cleanName(m->name).c_str(), dmg);
                        debugLogEvent("MELEE halberd cripple %s for %d -- the boss does not slow", cleanName(m->name).c_str(), dmg);
                    }
                    else if (m->speed <= HALBERD_CRIPPLE_SPD_MIN)
                    { // b571 (owner round-45 #21): already hobbled to the floor -- the chop still
                      // bites, but the legs can go no slower.
                        playSound(SFX_HIT);
                        setMessageColor(COLOR_CYAN, "you hook %s for %d -- its legs are in tatters, it can't go any slower!",
                                        cleanName(m->name).c_str(), dmg);
                        debugLogEvent("MELEE halberd cripple %s for %d -- already at min speed %d",
                                      cleanName(m->name).c_str(), dmg, m->speed);
                    }
                    else
                    {
                        int before = m->speed;
                        m->speed = max(HALBERD_CRIPPLE_SPD_MIN, m->speed * HALBERD_CRIPPLE_SPD_NUM / HALBERD_CRIPPLE_SPD_DEN);
                        playSound(SFX_HIT);
                        // b791 (owner round-76): "it slows" is the whole story -- the numbers were a b734 leak.
                        setMessageColor(COLOR_CYAN, "you hook %s for %d and cripple its legs -- it slows!",
                                        cleanName(m->name).c_str(), dmg);
                        debugLogEvent("MELEE halberd cripple %s for %d, speed %d -> %d", cleanName(m->name).c_str(), dmg, before, m->speed);
                    }
                    maskAttackReveal(*d);
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
                if (wpn == "Skewering war pike")
                { // the LUNGE (batch 102, owner: "bind pike lunge attack to 's' to properly
                  // denote it's a two-handed/offhand ability"): the same reaching thrust
                  // that lived on 'a' since batch 47 -- REACH_ATTACK_DIST tiles out along a
                  // ray, driving on through for its pierce -- now keyed beside the other
                  // two-handers' signature moves. 'a' keeps only the halberd.
                    if (!reachThrust(d))
                        break;
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
                if (wpn == "Miyamoto's Daisho")
                { // CROSSING SLASH: both blades cross one adjacent foe as a single motion --
                  // UNDODGEABLE, certain, then the foe is staggered. A committed beat (40% slower).
                  // Batch 206 (owner: "way too powerful -- one-shotting almost everything at d8,
                  // obliterated the Dungeon Lord in two hits"; logs show 220-283 on rabble, 306-324
                  // on the boss vs a 93 melee readout): the old sum of two daishoBladeDamage calls
                  // counted every worn damage boost TWICE and then force-crit the total. Now it is
                  // ONE cut -- the katana's full package plus the wakizashi's OWN edge -- and the
                  // crit is earned at normal precision rates. CERTAINTY is the button, not burst.
                    printw("CROSSING SLASH which direction? (an adjacent foe; 'q' cancels)");
                    refresh();
                    int xk, xdr = 0, xdc = 0;
                    for (xk = gameGetch(); xk != 'q' && xk != '-' && xk != ESC_KEY && !keyToDir(xk, &xdr, &xdc); xk = gameGetch())
                        ;
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    if (xk == 'q' || xk == '-' || xk == ESC_KEY) break;
                    int tr = pc->row + xdr, tc = pc->col + xdc;
                    Entity *e = (tr >= 1 && tr <= MAX_USE_ROW && tc >= 1 && tc <= MAX_USE_COL) ? EntityHere(*d, tr, tc) : NULL;
                    if (!e || e == (Entity *)pc || e->dead) { setMessage("no foe there to cross."); break; }
                    Monster *m = (Monster *)e;
                    g_playerActionKind = ACT_MELEE;
                    g_maskSneakHit = false;
                    if (guardianAirborne(*m))
                    {
                        setMessage("the crossing cut passes beneath %s -- it is airborne!", cleanName(m->name).c_str());
                        return init_cell(pc->row, pc->col, '@', 0, pc);
                    }
                    g_playerActionTimePct = DAISHO_CROSS_TIME_PCT;
                    // one cut, gear counted once, crit at normal rates (b206) -- no rollMonsterDodge.
                    // Batch 229 (owner: "daisho is still dealing ridiculous damage with cross chop" --
                    // logs show 193-244 slashes, one-shotting rabble and taking 193 off the Dungeon
                    // Lord): the wakizashi's added StatRange are gone too. The slash is the KATANA's
                    // package alone made CERTAIN -- a normal swing's damage that cannot be dodged
                    // and staggers. The second blade contributes the lock, not a second payload.
                    int dmg = applyPlayerAttackMods(d, m, daishoBladeDamage(*pc, true),
                                                    DAISHO_CROSS_CRIT_PCT, false);
                    m->HP -= dmg;
                    flagDamageFlash(m);
                    announceSneakStrike();
                    if (m->HP <= 0)
                    {
                        playSound(SFX_KILL);
                        int b = killEntity(m, d);
                        d->map[tr][tc].entity = NULL;
                        setMessageColor(COLOR_CYAN, "Kanesada and Kunihiro CROSS through %s for %d -- slain! (+%d gold)", cleanName(m->name).c_str(), dmg, b);
                    }
                    else
                    {
                        staggerMonster(m, DAISHO_CROSS_STAGGER, "daisho cross");
                        playSound(SFX_HIT);
                        setMessageColor(COLOR_CYAN, "Kanesada and Kunihiro CROSS through %s for %d -- it staggers! it has %s health",
                                        cleanName(m->name).c_str(), dmg, monsterHpStr(*d, m).c_str());
                    }
                    debugLogEvent("MELEE daisho crossing slash %s for %d", cleanName(m->name).c_str(), dmg);
                    maskAttackReveal(*d);
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
                // The Vorpal Blade is one-handed, so 's' is its trick only when NO off-hand tool
                // is equipped (otherwise 's' is the off-hand's verb). Batch 95 (owner): SNICKER-SNACK
                // into EMPTY AIR -- 's' + direction, centered on the tile you face, no foe needed.
                // Batch 102 (owner: "the ability should act the same as if the weapon had attacked
                // an enemy in the direction the player is facing"): the wave IS the bump attack now,
                // resolved by the shared resolveVorpalCleave -- internal injuries, the red flash,
                // the per-foe walkthrough and the riders all included. A committed swing: it spends
                // the turn even on a whiff, and its far edge reaches 2 tiles out.
                if (wpn == "The Soulsword" && pc->equipment[OFFHAND_SLOT].type == NONE)
                {
                    if (!vorpalWave(d)) // batch 313: the wave body now lives in vorpalWave,
                        break;          // shared with the 'a' key's thrust
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
            }
            // A 2H weapon commits both hands to shield-braces and dagger-stabs. (b468's held-light
            // exception retired with b748 -- the belt carries every light now.)
            if (itemTwoHanded(pc->equipment[WEAPON_SLOT]))
            {
                setMessage("both hands are committed to %s.",
                           cleanName(pc->equipment[WEAPON_SLOT].name).c_str());
                break;
            }
            const Item &oh = pc->equipment[OFFHAND_SLOT];
            if (oh.type == NONE)
            {
                setMessage("nothing in your off hand to use.");
                break;
            }
            std::string ohName = cleanName(oh.name);
            // Every off-hand 's' verb -- the throw, the haul, the horn, the brace, the flick --
            // is priced off the OFF-HAND speed now (batch 95, owner), a flat OFFHAND_ACTION_SPEED
            // beat independent of the main weapon's attack speed. Per-item feel still rides
            // g_playerActionTimePct. Refusal paths that break out early never reach the re-enqueue.
            g_playerActionKind = ACT_OFFHAND;
            g_offhandSpeed = OFFHAND_ACTION_SPEED;
            // Partner Pikachu (batch 127): 's' TOGGLES attack mode. Pick any foe in the
            // player's SIGHT and Pikachu darts off to harry it on his own -- kiting at zap
            // range, backing off between bolts (see the AI + the main-loop preamble). 's'
            // with 'q' calls him back off. The thunderbolt itself now fires from HIS turn.
            if (isPikaBall(oh))
            {
                Monster *pika = findPikachu(*d);
                if (!pika || pika->dead)
                {
                    setMessage(pc->pikaHP <= 0 ? "Pikachu is out cold -- feed him ('a') first."
                                               : "Pikachu isn't out right now.");
                    break;
                }
                bool zfa = false;
                Monster *zt = selectTarget(*d, "sic Pikachu on which foe? ('4'/'6'/arrows cycle, 's' sends him, 'q' calls him off)", 's', false, &zfa);
                if (!zt)
                { // cancelled: if he's already attacking, THIS calls him off (the toggle)
                    if (pc->pikaAttacking)
                    {
                        pc->pikaAttacking = 0;
                        pc->pikaTarget = NULL;
                        pika->guardState = 0;
                        setMessageColor(COLOR_YELLOW, "you call Pikachu off -- he trots back to your heel.");
                        break; // batch 293 (owner): directing the partner is FREE -- no turn spent
                    }
                    break; // wasn't attacking: nothing to do
                }
                if (garyUntouchable(*zt))
                { // batch 114: even a thunderbolt respects the script
                    setMessage("Pikachu's ears flatten -- he WON'T go after the Champion while his Pokemon stand.");
                    break; // no turn spent
                }
                pc->pikaTarget = zt;
                pc->pikaAttacking = 1;
                pika->guardState = 0; // start by closing to zap range
                playSound(SFX_NOTICE);
                setMessageColor(COLOR_YELLOW, "\"Pikachu, go get 'em!\" -- he darts off to harry %s.",
                                cleanName(zt->name).c_str());
                break; // batch 293 (owner): commanding the partner is FREE -- no turn spent
            }
            // b748 (owner round-65: "take away their active abilities"): the six per-light
            // 's' tricks -- the torch throw, the bright lantern's flare, the bullseye bar, the
            // algae splash, the reveal pulse and the ghostflame pinch -- are retired here along
            // with the off-hand light slot itself. A light hangs from the belt and does its one
            // standing thing without being asked (see the light block in GameConstants). Nothing
            // reaches this point any more: a Light cannot occupy OFFHAND_SLOT at all.
            if (itemBlocks(oh))
            { // The shield STANCE (batch 72, Plan A): 's' raises the guard and it HOLDS --
              // through steps and sword-work alike -- until lowered ('s' again, free), a
              // ranged shot, an off-hand swap, or (all-around shields) any step. The sword
              // arm pays the weight-scaled stance tempo while it's up (recomputePlayerSpeed, b177).
              // Batch 54: the brace takes a FACING -- the shield covers only the three
              // tiles it is turned toward. The room-coverers (itemBlocksAllAround: tower,
              // mirrored greatshield) guard every side and skip the question.
                if (pc->blocking)
                { // stance already up: 's' lowers it -- dropping your guard is free
                    pc->blocking = 0;
                    pc->blockDirR = pc->blockDirC = 0;
                    recomputePlayerSpeed(pc);
                    setMessage("you lower %s. (Atk back to %d, Mv %d)",
                               ohName.c_str(), pc->attackSpeed, pc->speed);
                    debugLogEvent("BLOCK stance lowered (%s)", ohName.c_str());
                    break;
                }
                // b589 (owner round-46 #8): shields can't be used while the shield-bubble is up --
                // the barrier is the only guard you can hold. (Lowering an existing brace above is
                // still free; this only blocks RAISING one while the bubble stands.)
                if (pc->bubbleUp)
                {
                    setMessage("your shield-bubble is up -- there's no room to brace a shield through it.");
                    break; // no turn spent
                }
                // Batch 163 (owner): the four orbiting glaives leave no hand free for a shield --
                // while the Glaive Lord's Quartet is equipped the brace simply can't be raised.
                if (cleanName(pc->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet")
                {
                    setMessage("If you raised your shield, your glaives would shred it."); // b262 (owner)
                    break; // no turn spent
                }
                int bdr = 0, bdc = 0;
                if (!itemBlocksAllAround(oh))
                {
                    printw("brace which direction? (numpad direction; 'q' cancels)");
                    refresh();
                    int bk;
                    for (bk = gameGetch(); bk != 'q' && bk != '-' && bk != ESC_KEY && !keyToDir(bk, &bdr, &bdc); bk = gameGetch())
                        ;
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    if (bk == 'q' || bk == '-' || bk == ESC_KEY)
                        break; // an unraised shield costs nothing
                }
                pc->blocking = 1;
                pc->guardWeakened = 0; // b282: a fresh brace straightens the bent frame
                pc->meteorBrace = 0; // batch 166: a directional brace drops the overhead one
                pc->blockDirR = bdr; // (0,0) for the all-around shields -- attackerInBlockArc
                pc->blockDirC = bdc; //  never consults the facing for those
                int atkPre = pc->attackSpeed, mvPre = pc->speed;
                recomputePlayerSpeed(pc); // the stance's tempo tax shows immediately (b72)
                // Batch 74 (owner: "account for reduced attack speed when displaying the
                // value in the status indicator"): the raise line SAYS what it cost -- the
                // sidebar was already showing the taxed figures, but silently.
                char taxStr[48];
                snprintf(taxStr, sizeof(taxStr), "(Atk %d -> %d, Mv %d -> %d)",
                         atkPre, pc->attackSpeed, mvPre, pc->speed);
                // Raising a shield is quick work (batch 53): the brace costs only
                // BLOCK_BRACE_TIME_PCT% of an action's time -- and since batch 72 it is
                // paid ONCE: the stance holds until something lowers it.
                g_playerActionTimePct = BLOCK_BRACE_TIME_PCT;
                g_playerActionKind = ACT_OFFHAND; // the brace is priced off off-hand speed now (b95)
                playSound(SFX_EQUIP);
                const char *facing = dirLabel(bdr, bdc); // "" for all-around
                if (ohName == "Captain America's Shield")
                    setMessageColor(COLOR_CYAN, "you brandish the stars and stripes to the %s",
                                    facing);
                else if (itemEvasionGatedToBlock(oh))
                    // A braced dodge-bonus shield (the mind's eye, reworked batch 54): its cut
                    // softens what lands AND its die joins the dodge roll -- read blows miss.
                    setMessage("you raise %s %s and take your stance -- it softens what lands, and the eye may read blows wide. %s",
                               ohName.c_str(), facing, taxStr);
                else if (itemBlocksAllAround(oh))
                    setMessage("you plant %s -- it guards every side until you move. %s",
                               ohName.c_str(), taxStr);
                else if (itemBlockBackGap(oh))
                    // Batch 111: the tower plants with a FACING now -- boards on seven
                    // bearings, one hinge-gap directly behind you.
                    setMessage("you plant %s %s -- boards on every side but your BACK. %s",
                               ohName.c_str(), facing, taxStr);
                else
                    setMessage("you raise %s %s and take your stance. ('s' lowers it; that side only) %s",
                               ohName.c_str(), facing, taxStr);
                debugLogEvent("BLOCK braced %s (dir %d,%d)", ohName.c_str(), bdr, bdc);
                return init_cell(pc->row, pc->col, '@', 0, pc); // bracing is the (short) action
            }
            if (ohName == "a thunderclap rod")
            { // batch 138: one discharge STUNS every rabble monster in reach (freezes it and
              // then staggers it) -- the "make space in a pile-on + take a free swing" button.
              // The crowned, the sworn (guardians), and the risen dead are unmoved. Recharges.
              // Batch 186 (owner): reach 2 and a 3-action freeze -- see ROD_STUN_RADIUS.
                if (pc->rodCooldown > 0)
                {
                    setMessage("the rod is still recharging -- %d more action%s.",
                               pc->rodCooldown, pc->rodCooldown == 1 ? "" : "s");
                    break; // no charge, no turn
                }
                int stunned = 0;
                for (int i = 0; i < d->numMons; i++)
                {
                    Monster &m = d->monsters[i];
                    if (m.dead || m.isBoss || m.artifactKind != AK_NONE || m.isShade || m.friendly)
                        continue;
                    int rdist = max(abs(m.row - pc->row), abs(m.col - pc->col));
                    if (rdist < 1 || rdist > ROD_STUN_RADIUS)
                        continue; // the crack fills the 5x5 barrel around you (b186)
                    m.frozen += ROD_STUN_ACTIONS;
                    staggerMonster(&m, ROD_STAGGER, "thunderclap rod"); // rattled -- half pace after the stun
                    m.aware = true;
                    stunned++;
                }
                pc->rodCooldown = ROD_COOLDOWN_HITS;
                playSound(SFX_ZAP); // b712: its own crack, not the generic alarm chirp
                flashRodArea(d, pc->row, pc->col); // b188 (owner): the crack flashes its whole reach
                if (stunned > 0)
                    setMessageColor(COLOR_CYAN, "the rod cracks with thunder -- %d foe%s reel%s, stunned!",
                                    stunned, stunned == 1 ? "" : "s", stunned == 1 ? "s" : "");
                else
                    setMessage("the rod cracks with thunder -- but nothing stands close enough to feel it.");
                debugLogEvent("OFFHAND thunderclap rod stunned %d adjacent", stunned);
                return init_cell(pc->row, pc->col, '@', 0, pc); // the discharge is the action
            }
            if (ohName == "a bronze warhorn")
            { // one blast routs the nearby rabble; the crowned, the sworn, and the dead ignore it
                if (pc->hornCooldown > 0)
                {
                    setMessage("you're still finding the breath -- the horn needs %d more action%s.",
                               pc->hornCooldown, pc->hornCooldown == 1 ? "" : "s");
                    break; // no blast, no turn
                }
                int radius = oh.special.get_base();
                if (radius < 1)
                    radius = 1;
                int routed = 0;
                for (int i = 0; i < d->numMons; i++)
                {
                    Monster &m = d->monsters[i];
                    if (m.dead || m.isBoss || m.artifactKind != AK_NONE || m.isShade || m.friendly)
                        continue;
                    if (max(abs(m.row - pc->row), abs(m.col - pc->col)) > radius)
                        continue;
                    m.fearTurns = HORN_FEAR_TURNS;
                    routed++;
                }
                pc->hornCooldown = HORN_COOLDOWN_ACTIONS;
                playSound(SFX_HORN); // b712: brass, and the only sustained cue in the game
                drawDungeon(*d, 1);
                if (routed > 0)
                    setMessageColor(COLOR_YELLOW, "the horn's blast rolls through the halls -- %d monster%s rout%s in terror!",
                                    routed, routed == 1 ? "" : "s", routed == 1 ? "s" : "");
                else
                    setMessage("the blast echoes away -- nothing within earshot flinches.");
                debugLogEvent("OFFHAND warhorn routed %d (radius %d)", routed, radius);
                return init_cell(pc->row, pc->col, '@', 0, pc); // the blast is the action
            }
            if (ohName == "Retiarius's net")
            { // b566 (owner round-45 #34): a THROWN tangle. Pick a foe with the ranged cursor
              // (within NET_RANGE); the cast ROOTS the mark AND one foe pressed against it for
              // NET_ROOT_MIN..MAX of the player's actions (both freed together, ticked in the
              // postlude). Rooted foes can't step but may still swing; a netted ARCHER can't act
              // at all. The net LEAVES your hand and drops on the ground where it landed -- walk
              // over to pick it up and cast again. The crowned, sworn and dead shrug the cords off.
                bool wantFree = false;
                Monster *mark = selectTarget(*d, "cast the net at which foe? ('4'/'6'/arrows cycle, 'r' throws, 'q' cancels)",
                                             'r', true, &wantFree, true);
                if (!mark)
                {
                    break; // cancelled -- no cast, no turn
                }
                if (mark->isBoss || mark->artifactKind != AK_NONE || mark->isShade
                    || mark->friendly || mark->disguised)
                {
                    setMessage("%s shrugs the cords off -- it cannot be tangled.", cleanName(mark->name).c_str());
                    break;
                }
                int ndist = max(abs(mark->row - pc->row), abs(mark->col - pc->col));
                if (ndist < 1 || ndist > NET_RANGE)
                {
                    setMessage("that's beyond the net's reach (%d tiles).", NET_RANGE);
                    break;
                }
                // b628 (owner round-51 #4): the cast is WATCHED -- the weighted cord flies down
                // its lane as a cyan '#', then billows open over everything it catches for a
                // beat before the roots are announced.
                playSound(SFX_RANGED);
                animateRangedShot(d, mark->row, mark->col, COLOR_CYAN, '#');
                int dur = generateValue(NET_ROOT_MIN, NET_ROOT_MAX);
                int caught = 0;
                mark->nettedTurns = dur;
                mark->aware = true;
                caught++;
                // ...AND one eligible foe adjacent to the mark (Chebyshev 1), if any.
                for (int i = 0; i < d->numMons; i++)
                {
                    Monster &m = d->monsters[i];
                    if (&m == mark || m.dead || m.isBoss || m.artifactKind != AK_NONE
                        || m.isShade || m.friendly || m.disguised)
                    {
                        continue;
                    }
                    if (max(abs(m.row - mark->row), abs(m.col - mark->col)) == 1)
                    {
                        m.nettedTurns = dur;
                        m.aware = true;
                        caught++;
                        break; // at most TWO caught (the mark + one neighbor)
                    }
                }
                // b628: the billow -- a '#' over every tile the cords came down on, held for a
                // beat so the catch is seen before the text explains it.
                {
                    LaneCell netCells[8];
                    int nn = 0;
                    for (int i = 0; i < d->numMons && nn < 8; i++)
                        if (d->monsters[i].nettedTurns == dur && !d->monsters[i].dead)
                        {
                            netCells[nn].r = d->monsters[i].row;
                            netCells[nn].c = d->monsters[i].col;
                            nn++;
                        }
                    animateLaneFlash(d, netCells, nn, COLOR_CYAN, '#');
                }
                // The net leaves the off-hand and lands on the ground where it billowed -- at the
                // mark's tile if it's clear of loot, else a nearby free floor tile.
                Item netItem = pc->equipment[OFFHAND_SLOT];
                pc->equipment[OFFHAND_SLOT] = Item();
                int nr = -1, nc = -1;
                if (!d->map[mark->row][mark->col].item)
                {
                    nr = mark->row; nc = mark->col;
                }
                else
                {
                    for (int rr = mark->row - 1; rr <= mark->row + 1 && nr < 0; rr++)
                        for (int cc = mark->col - 1; cc <= mark->col + 1 && nr < 0; cc++)
                            if (rr >= 1 && rr <= MAX_USE_ROW && cc >= 1 && cc <= MAX_USE_COL
                                && d->map[rr][cc].hardness == 0 && !d->map[rr][cc].item)
                            {
                                nr = rr; nc = cc;
                            }
                }
                if (nr >= 0)
                {
                    d->map[nr][nc].item = new Item();
                    *d->map[nr][nc].item = netItem; // fresh alloc; never share a template
                }
                if (d->player->blocking)
                { // the off-hand emptied -- any raised guard falls
                    d->player->blocking = 0;
                    d->player->blockDirR = d->player->blockDirC = 0;
                }
                recomputePlayerSpeed(pc);
                playSound(SFX_NET); // b712: rope-rustle into a weighted thud
                drawDungeon(*d, 1);
                if (caught > 1)
                {
                    setMessageColor(COLOR_CYAN, "the net billows over %s and one beside it -- TANGLED! (it drops to the ground)",
                                    cleanName(mark->name).c_str());
                }
                else
                {
                    setMessageColor(COLOR_CYAN, "the net whirls over %s -- TANGLED! (it drops to the ground)",
                                    cleanName(mark->name).c_str());
                }
                debugLogEvent("OFFHAND net tangled %d foe(s) around %s (%d player-actions), dropped at (%d,%d)",
                              caught, cleanName(mark->name).c_str(), dur, nr, nc);
                return init_cell(pc->row, pc->col, '@', 0, pc); // the cast is the action
            }
            int timePct = 100;
            const char *verb;
            if (ohName == "Poison dagger")
                verb = "slip the poison dagger into";
            else if (ohName == "Gatito blade")
            { // b710 (owner round-60 #1): the blade's stab, restored to the hidden dagger's own
              // shape -- a quick adjacent cut at HIDDEN_DAGGER_TIME_PCT of an action (the 1.5x
              // beat that b604 had wrongly hung on the main weapon), whose FIRST landing on any
              // given body is a full sneakstrike (armed below, past the dodge roll).
                verb = "slip the Gatito blade into";
                timePct = HIDDEN_DAGGER_TIME_PCT;
            }
            else
            {
                setMessage("%s has no trick to it.", ohName.c_str());
                break;
            }
            printw("strike which direction? (numpad direction; 'q' cancels)");
            refresh();
            int ok, odr = 0, odc = 0;
            for (ok = gameGetch(); ok != 'q' && ok != '-' && ok != ESC_KEY && !keyToDir(ok, &odr, &odc); ok = gameGetch())
                ;
            move(MESSAGE_ROW, 0);
            clrtobot();
            if (ok == 'q' || ok == '-' || ok == ESC_KEY)
                break;
            Entity *oe = EntityHere(*d, pc->row + odr, pc->col + odc);
            if (!oe || oe == (Entity *)pc || oe->dead)
            {
                // (b284, owner: the b105 venom COAT -- 's' at empty air wiping the blade
                // across the main weapon -- is REMOVED. It had become the poison dagger's
                // only use; the dagger's identity is the stab. venomCoatHits stays a live
                // field for saves, just never set.)
                setMessage("you cut empty air."); // a whiffed flourish costs no turn
                break;
            }
            Monster *mark = (Monster *)oe;
            if (guardianAirborne(*mark))
            {
                setMessage("your blade passes beneath %s -- it is airborne!", cleanName(mark->name).c_str());
                return init_cell(pc->row, pc->col, '@', 0, pc);
            }
            g_maskSneakHit = false;
            g_playerActionKind = ACT_OFFHAND; // an off-hand flick: priced off off-hand speed (b95)
            if (timePct != 100)
                g_playerActionTimePct = timePct; // quick work, hit OR miss
            if (rollMonsterDodge(mark, *d))
            {
                g_forceSneakBlow = false; // a telepath read it -- don't leak the package
                playSound(SFX_DODGE);
                setMessage("%s slips your off-hand blade!", cleanName(mark->name).c_str());
                debugLogEvent("OFFHAND %s dodged the %s", cleanName(mark->name).c_str(), ohName.c_str());
                return init_cell(pc->row, pc->col, '@', 0, pc);
            }
            // The stab is the blade's OWN (batch 53): its die plus worn boosts, never the
            // main weapon's -- a dagger stays a utility poke, not a second sword.
            int odmg = calculateOffhandDamage(*pc);
            // The poison dagger's strike is deliberately SHALLOW (batch 65): its worth
            // rides in the venom, not the puncture -- gear boosts were making the "polite"
            // stab out-hit its flavor (owner playtest: ~22 a poke on a mid-game loadout).
            if (ohName == "Poison dagger")
                odmg = odmg * POISON_DAGGER_HIT_PCT / 100;
            if (odmg < 1)
                odmg = 1;
            // b710: the Gatito's OPENER, back where the hidden dagger kept it (b344) -- the first
            // stab that LANDS on a given body comes as a full sneakstrike, however aware it is
            // (bonus damage, bonus crit and the callout, forced through applyMaskSneak). Armed
            // after the dodge roll, so a slipped stab never burns the opening; hiddenDaggerOpened
            // marks the body spent. The boss set-piece is exempt, as it is from the parry.
            if (ohName == "Gatito blade" && !mark->hiddenDaggerOpened && !mark->isBoss)
            {
                g_forceSneakBlow = true;
                mark->hiddenDaggerOpened = true;
            }
            // (b344's arm moved above the dodge roll in b358; applyPlayerAttackMods
            // consumes the flag inside applyMaskSneak as ever.)
            odmg = applyPlayerAttackMods(d, mark, odmg, 0);
            mark->HP -= odmg;
            flagDamageFlash(mark);
            announceSneakStrike();
            if (mark->HP <= 0)
            {
                playSound(SFX_KILL);
                int bounty = killEntity(mark, d);
                setMessage("you %s %s for %d -- slain! (+%d gold)",
                           verb, cleanName(mark->name).c_str(), odmg, bounty);
                debugLogEvent("OFFHAND kill %s with the %s for %d (+%d gold)",
                              cleanName(mark->name).c_str(), ohName.c_str(), odmg, bounty);
                d->map[mark->row][mark->col].entity = NULL;
            }
            else
            {
                // Rider effects, folded into the hit line so they cost no extra keypress.
                char rider[64] = "";
                if (ohName == "Poison dagger")
                {
                    // b592 (owner round-46 #10): a VENOMOUS foe can't be poisoned -- it scoffs, and
                    // the rider says so in the hit line instead of a running clock.
                    if (mark->traits & VENOMOUS)
                    {
                        snprintf(rider, sizeof(rider), " -- it scoffs at your venom, unaffected!");
                    }
                    else
                    {
                        // Fresh venom EXTENDS a running clock now (batch 105), capped so a
                        // stab-lock can't bank a minute of bleeding on one body.
                        mark->poisoned = min(mark->poisoned + MONSTER_POISON_TURNS, MONSTER_POISON_CAP);
                        snprintf(rider, sizeof(rider), " -- the venom takes hold!");
                    }
                }
                playSound(SFX_HIT);
                setMessage("you %s %s for %d! it has %s health%s",
                           verb, cleanName(mark->name).c_str(), odmg,
                           monsterHpStr(*d, mark).c_str(), rider);
                debugLogEvent("OFFHAND hit %s with the %s for %d -> %d HP",
                              cleanName(mark->name).c_str(), ohName.c_str(), odmg, mark->HP);
                bossCounterstrike(d, mark, odmg); // a counterstriking boss answers even quick work
            }
            maskAttackReveal(*d);
            return init_cell(pc->row, pc->col, '@', 0, pc); // the strike spends the (short) turn
        }
        case 'A':
        { // choose which ammo type to fire (does not spend a turn). With eight types in
          // the world (batch 60) only what the player actually CARRIES is listed -- and
          // (batch 61) only what FITS the wielded launcher: knives were selectable with a
          // crossbow in hand, an impossible load the fire path then had to paper over.
            move(MESSAGE_ROW, 0);
            clrtobot();
            const Item& launcher = d->player->equipment[RANGED_SLOT];
            int owned[AMMO_TYPE_COUNT], nOwned = 0, unfit = 0;
            for (int t = 0; t < AMMO_TYPE_COUNT; t++)
            {
                if (d->player->ammoByType[t] <= 0)
                    continue;
                if (launcher.type != NONE && !launcher.isArtifact && !ammoFitsWeapon(launcher, t))
                {
                    unfit++;
                    continue;
                }
                owned[nOwned++] = t;
            }
            if (nOwned == 0)
            {
                if (unfit > 0)
                    setMessage("nothing you carry fits the %s.", cleanName(launcher.name).c_str());
                else
                    setMessage("your quiver is empty -- nothing to choose between.");
                break;
            }
            printw("Select ammo type (press the number, 'q' to cancel):\n");
            for (int i = 0; i < nOwned; i++)
            {
                int t = owned[i], m = ammoMultiplier(t);
                printw("%d) %-17s x%-3d (x%d.%02d damage)%s\n", i + 1, ammoName(t).c_str(),
                       d->player->ammoByType[t], m / 100, m % 100,
                       t == d->player->activeAmmo ? "  [active]" : "");
            }
            if (unfit > 0)
                printw("(%d carried type%s won't fit %s)\n", unfit, unfit == 1 ? "" : "s",
                       cleanName(launcher.name).c_str());
            refresh();
            for (char ach = gameGetch();; ach = gameGetch())
            {
                if (ach == 'q' || ach == '-')
                    break;
                if (ach >= '1' && ach < '1' + nOwned)
                {
                    int want = owned[ach - '1'];
                    PC *apc = d->player;
                    // b630 (owner round-51 #10): a racked bolt is a bolt you already committed
                    // to. Switching types with the windlass loaded asks first, and a "no" keeps
                    // the type that was selected before -- the switch is abandoned whole. Saying
                    // yes RE-RACKS: the old shaft goes back to the quiver and the new one takes
                    // its place, so nothing is silently lost (b488 made the preload spend ammo).
                    if (apc->crossbowPreloaded && apc->crossbowPreloadAmmo >= 0
                        && isPreloadBow(apc) // b657: no windlass in hand, no windlass question
                        && want != apc->crossbowPreloadAmmo)
                    {
                        move(MESSAGE_ROW, 0);
                        clrtobot();
                        printw("%s is already preloaded into %s -- do you want to preload %s instead? (y/Enter = yes; any other key = no)",
                               ammoName(apc->crossbowPreloadAmmo).c_str(),
                               cleanName(apc->equipment[RANGED_SLOT].name).c_str(),
                               ammoName(want).c_str());
                        refresh();
                        int yk = gameGetch();
                        move(MESSAGE_ROW, 0);
                        clrtobot();
                        if (!isYesKey(yk))
                        {
                            setMessage("you leave the %s racked -- active ammo stays %s.",
                                       ammoName(apc->crossbowPreloadAmmo).c_str(),
                                       ammoName(apc->activeAmmo).c_str());
                            break;
                        }
                        if (apc->ammoByType[want] <= 0)
                        { // spent the last one between the menu and the answer: keep the rack
                            setMessage("you have no %s left to rack -- the %s stays in the windlass.",
                                       ammoName(want).c_str(), ammoName(apc->crossbowPreloadAmmo).c_str());
                            break;
                        }
                        apc->ammoByType[apc->crossbowPreloadAmmo]++; // the old shaft comes back out
                        apc->ammo++;
                        apc->ammoByType[want]--;
                        apc->ammo--;
                        debugLogEvent("AMMO re-racked windlass %s -> %s",
                                      ammoName(apc->crossbowPreloadAmmo).c_str(), ammoName(want).c_str());
                        apc->crossbowPreloadAmmo = want;
                        apc->activeAmmo = want;
                        playSound(SFX_EQUIP);
                        setMessageColor(COLOR_CYAN, "you swap the windlass over to a %s. (%d left)",
                                        ammoName(want).c_str(), apc->ammoByType[want]);
                        break;
                    }
                    apc->activeAmmo = want;
                    int m = ammoMultiplier(apc->activeAmmo);
                    move(MESSAGE_ROW, 0);
                    clrtobot();
                    // Through setMessage (batch 61): a raw printw here was repainted by the
                    // next redraw's persistent buffer before the player could read it.
                    setMessage("Active ammo: %s (x%d.%02d damage).",
                               ammoName(apc->activeAmmo).c_str(), m / 100, m % 100);
                    break;
                }
            }
            break;
        }
        case 't':
        { // unequip item
            if (d->player->itemCt == d->player->maxInventory)
            {
                setMessage("Your inventory is full. Drop or expunge an item to be able to unequip.");
                break;
            }
            // b777 (owner round-71 #6): the map stays up. drawEquipmentPanel no longer clears the
            // screen, so the order flips -- clear the FEED area and lay the prompt first, then the
            // panel fills the rows beneath it (a re-ask below only touches MESSAGE_ROW, so the
            // panel survives it).
            drawDungeon(*d, 1);
            move(MESSAGE_ROW, 0);
            clrtobot();
            printw("unequip which slot? (input a letter a-l, 'q' to cancel)");
            drawEquipmentPanel(d->player);
            refresh();
            char index5;
            for (index5 = charToInt2(gameGetch()); index5 != ESC_SENTINEL && (index5 < 0 || index5 >= EQUIP_SLOTS || d->player->equipment[index5].type == NONE); index5 = charToInt2(gameGetch()))
            {
                move(MESSAGE_ROW, 0);
                clrtoeol();
                printw("slot %c is empty or invalid -- unequip which slot? ('q' cancels)", index5 + 97);
                refresh();
            }
            drawDungeon(*d, 1);
            move(MESSAGE_ROW, 0);
            clrtobot();
            if (index5 == ESC_SENTINEL)
            {
                break;
            }
            // Shared with Henrick's fitting room (TurnSupport) -- one rulebook for removal.
            unequipSlot(d, index5);
            break;
        }
        case ESC_KEY:
        { // esc quits the game (menus cancel with 'q')
            move(MESSAGE_ROW, 0);
            clrtobot();
            printw("Really quit? (y or Enter to confirm, any other key to keep playing)");
            refresh();
            int c = gameGetch();
            if (isYesKey(c))
            {
                showEndScreen(*d, "You fled the dungeon. (coward)");
                endwin();
                exit(0);
            }
            move(MESSAGE_ROW, 0);
            clrtobot();
            printw("Onward, then.");
            refresh();
            break;
        }
        case 'v': // b246 (owner): 'v' descends -- an alias for '>' (no shift key needed)...
        case 'c': // ...and 'c' climbs -- an alias for '<' (the controls list moved to '?')
        case '>':
        case '<':
        {
            char stairKey = (input == 'v') ? '>' : (input == 'c') ? '<' : (char)input;
            if (pc->flying > 0)
            { // you can't work a staircase from the air
                setMessage("land first ('a') before taking the stairs.");
                break;
            }
            if (d->map[pc->row][pc->col].type == stairKey)
            {
                // --- THE ASCENT (crown_ascent_v2): three stair rides that never touch
                // changeDepth. The threshold's revealed '<' starts the climb; a cleared
                // climb layer's wall-stair rises one layer; and layer 1's clear never
                // spawns a stair at all (the collapse IS the exit). All ride the same
                // arrival plumbing as the descent: enterNewLevel + pikachuSync + ret.
                //
                // THE DRAIN COMES FIRST (owner's live crash, round 74): unlike changeDepth
                // -- which snapshots the departing floor, keeping its monster array alive
                // in levels[] -- ascent travel FREES it. The event queue still holds that
                // floor's events, and dequeue's heapify tie-break reads entity->speed
                // through those pointers, so draining AFTER the travel walked freed
                // memory. Drain while the bodies still exist; enterNewLevel's own drain
                // then finds an empty queue and just rebuilds.
                //
                // These rides also keep the DEPTH NUMBER unchanged (threshold and climb
                // entry both live at 9), so runGame's depth!=depthBefore re-enqueue skip
                // never fires -- g_ascentTraveled carries the "queue was rebuilt" signal
                // instead (consumed like g_stateLoaded, this event only).
                if (d->ascentPhase == ASCENT_THRESHOLD && stairKey == '<')
                {
                    while (queue->size > 0)
                        dequeue(queue);
                    ascentEnterClimb(d);
                    enterNewLevel(d, queue);
                    g_ascentTraveled = true;
                    pc->whistleUsed = false;
                    pc->mineUsed = false;
                    setMessageColor(COLOR_RED, "You climb into the dark. The stone itself seems to seethe at your trespass.");
                    pikachuSync(d, true);
                    ret = d->map[d->player->row][d->player->col]; // signal: depth changed
                    break;
                }
                if (d->ascentPhase == ASCENT_CLIMB && stairKey == '<')
                {
                    while (queue->size > 0)
                        dequeue(queue);
                    ascentClimbTo(d, d->player->depth - 1);
                    enterNewLevel(d, queue);
                    g_ascentTraveled = true;
                    pc->whistleUsed = false;
                    pc->mineUsed = false;
                    setMessageColor(COLOR_RED, "You climb to layer %d. The dungeon's fury thickens around you.",
                                    d->player->depth);
                    pikachuSync(d, true);
                    ret = d->map[d->player->row][d->player->col];
                    break;
                }
                int newDepth = d->player->depth + (stairKey == '>' ? 1 : -1);
                if (newDepth < 1)
                { // there is nothing above floor 1 anymore -- the run only ends downward
                    setMessage("the way behind you has fallen in. The only way out is down.");
                    break;
                }
                if (newDepth > MAX_DEPTH)
                {
                    // crown_ascent_v2: the only '>' depth 9 ever holds is the one its clear
                    // opened -- it leads DOWN, into the threshold antechamber. Drain FIRST
                    // and signal the rebuilt queue (see the block comment above): this ride
                    // frees depth 9's bodies while their events -- dead ones not yet popped,
                    // risen shades -- still sit in the heap, and it lands on the SAME depth
                    // number, so neither of changeDepth's protections applies.
                    while (queue->size > 0)
                        dequeue(queue);
                    ascentEnterThreshold(d);
                    enterNewLevel(d, queue);
                    g_ascentTraveled = true;
                    pc->whistleUsed = false;
                    pc->mineUsed = false;
                    setMessage("you drop into a still, silent chamber far below the dungeon's roots...");
                    pikachuSync(d, true);
                    ret = d->map[d->player->row][d->player->col];
                    break;
                }
                // (Leaving a CLEARED floor still seals it -- changeDepth reclaims whatever is
                // left on the ground -- but the pre-leave "N things will be lost" confirmation
                // was removed at the player's request; the "stone grinds shut" line on arrival
                // at the next floor is the only notice now.)
                // 1:1 stairs: record which numbered stair (row-major ordinal among the
                // same-type stairs on this floor) we are using, so changeDepth lands us on
                // the correspondingly-numbered stair in the destination.
                int ord = 0;
                bool ordDone = false;
                for (int i = 1; i <= MAX_USE_ROW && !ordDone; i++)
                    for (int j = 1; j <= MAX_USE_COL && !ordDone; j++)
                        if (d->map[i][j].type == stairKey)
                        {
                            if (i == pc->row && j == pc->col)
                                ordDone = true;
                            else
                                ord++;
                        }
                d->arrivalStairOrdinal = ord;
                changeDepth(d, newDepth, stairKey == '>'); // persist old level, restore/build new
                // Fog is handled by changeDepth: a revisited level restores the memory the
                // player left it with; a new level starts fully unexplored.
                enterNewLevel(d, queue);
                // Batch 101: every floor ARRIVAL re-arms the whistle...
                pc->whistleUsed = false;
                pc->mineUsed = false;     // b112: ...and refills the potato-mine seed pouch
                // crown_ascent_v2: no Dungeon Lord -- depth 9 is the descent's last floor,
                // and once cleared it keeps a re-laid way down to the threshold.
                setMessage("you %s dungeon level %d%s", stairKey == '>' ? "descend to" : "climb to",
                           newDepth,
                           newDepth != MAX_DEPTH ? "..."
                           : d->levelCleared[MAX_DEPTH] ? " - the opened passage waits somewhere below."
                           : " - the deepest floor. The stone here hums with hate.");
                // b425 (owner): the partner's arrival pop belongs to the stairwell -- seat
                // him HERE with the stairs line, so the postlude's generic reconcile (which
                // would voice the plain at-your-heel pop) finds him already out.
                pikachuSync(d, true);
                ret = d->map[d->player->row][d->player->col]; // signal to runGame that depth changed
            }
            else
            {
                setMessage("you're not standing on a staircase bucko");
            }
            break;
        }
        // (fast travel removed in batch 36: with the descent one-way and cleared floors
        //  sealed barren, there is nothing up there to travel back to)
        case 'g':
        { // debug: teleport anywhere -- FREE (batch 289, owner): relocate in place and re-loop
          // so no turn is spent and the monster clocks don't advance while you set up a test.
            Cell dest = teleport(*d);
            if (dest.col != INVALID_COORD && nonTunnelingLocValid(dest.row, dest.col, *d)
                && d->map[dest.row][dest.col].entity == NULL)
            {
                d->map[pc->row][pc->col].entity = NULL;
                pc->row = dest.row;
                pc->col = dest.col;
                pc->currentRoom = roomIndexOf(*d, pc->row, pc->col);
                d->map[pc->row][pc->col].entity = pc;
                updateVisible(d);
                drawDungeon(*d, 1);
            }
            break; // no turn spent
        }
        case '0': // b786: MOVED off 'l' (which is now the monster inspect's lowercase twin);
        { // debug: toggle the whole map lit/revealed
            d->fullMapLit = !d->fullMapLit;
            drawDungeon(*d, 1);
            move(MESSAGE_ROW, 0);
            clrtobot();
            printw("[debug] whole-map light %s", d->fullMapLit ? "ON" : "OFF");
            refresh();
            break;
        }
        case 'k':
        { // debug: ranged-style target select, then instant kill
            Monster *victim = selectTarget(*d, "[debug] insta-kill - move to a target, 'k' to kill, 'q' to cancel", 'k');
            move(MESSAGE_ROW, 0);
            clrtobot();
            if (!victim)
                break;
            victim->HP = 0;
            playSound(SFX_KILL);
            int bounty = killEntity(victim, d);
            d->map[victim->row][victim->col].entity = NULL;
            setMessage("[debug] %s obliterated (+%d gold).", cleanName(victim->name).c_str(), bounty);
            break; // batch 289 (owner): debug kill is FREE -- no turn spent
        }
        case 'l': // b786: lowercase twin (the debug light moved to '0' to free it)
        case 'L':
        {
            // b366 (owner): a gold-warped read can't be trusted -- the inspect GLITCHES,
            // latching onto random objects and reading gibberish until the gilding fades.
            if (pc->goldWarp > 0)
            {
                glitchedInspect(d);
                break;
            }
            Monster *scrutinize = selectTarget(*d, "inspect monster mode - input 'q' to cancel and 'L' to inspect the monster on the '*'", 'L');
            if (!scrutinize)
            {
                break;
            }
            // Batch 124 (owner): while inspecting, the sidebar shows the player's TRUE studied
            // stats against THIS foe (the Great Library class card), changed stats in yellow.
            d->inspectFoe = scrutinize;
            drawDungeon(*d, 1);
            move(MESSAGE_ROW, 0);
            clrtobot();
            printw("%s", cleanName(scrutinize->name).c_str());
            // b787 (owner round-75 #16): HP on the description page too -- the b541 "the picker
            // already showed it" stance is overridden on the owner's word. Same doppelganger
            // veil as everywhere else (monsterHpStr answers "?").
            printw(" [HP %s]", monsterHpStr(*d, scrutinize).c_str());
            // b541 (owner round-43): the literal sight radius ("[sees N tiles]") is gone -- the
            // number read as clutter. A telepath still gets its note (different information: it
            // always knows where you are, no eyes needed); ordinary foes show no perception tag.
            if (scrutinize->traits & TELEPATHY)
                printw(" [senses you anywhere]");
            printw(": ");
            // Batch 130 (owner): a ringwraith-bent mind is a husk -- its own flavor no longer
            // applies; the inspect reads the thrall text instead.
            if (isRingwraithThrall(*d, scrutinize))
                printw("It is a lifeless shell, its mind bent to the will of the Nazgul...");
            else
                printw("%s", scrutinize->description.c_str()); // b764 (#4): NOT cleanName -- see Items.cpp
            // A boss carries its threat warning in its inspect text too, so the player can
            // re-read the powers they were warned about on first sighting if they missed it.
            if (scrutinize->isBoss)
            {
                std::string hint = bossThreatHint(scrutinize->bossProps);
                if (!hint.empty())
                    printw("  You sense: %s.", hint.c_str());
            }
            else if (scrutinize->artifactKind != AK_NONE && scrutinize->artifactKind != AK_DUMMY)
            { // an artifact guardian re-reads its effect hint (a flash copy shows the same text).
                // Batch 144 (owner): a few hint strings already open with "You sense" -- don't
                // prepend a second one (the reported double "You sense: You sense: ...").
                std::string gh = guardianHint(*scrutinize);
                if (gh.rfind("You sense", 0) == 0)
                    printw("  %s", gh.c_str());
                else
                    printw("  You sense: %s", gh.c_str());
            }
            // b655 (owner round-53): "make it so 'L' monster inspect shows monster's current
            // status as known by the player as well". Every visible condition on it, in words.
            {
                std::string st = monsterStatusLine(*scrutinize);
                if (!st.empty())
                {
                    printw("  [%s]", st.c_str());
                }
                // b744 (owner round-63 #22): "his status check should have a special blurb about
                // how he is glowing from chug juice." It is not a condition -- it never lapses --
                // so it gets its own line rather than a word in the status list.
                if (scrutinize->friendly && pc->pikaChug)
                {
                    printw("  He is GLOWING faintly gold, and smells overpoweringly of chug juice.");
                }
            }
            // Batch 124 (owner): the Great Library names the foe's CLASS and how far it is
            // studied; the actual stat gains show in the sidebar (yellow) while this is up.
            if (playerHasEquipped(*pc, "The Ring of the Great Library"))
            {
                int mc = monsterClassOf(*scrutinize);
                if (mc >= 0)
                    printw("  [Great Library: %s class, studied %d/%d -- your studied stats are shown in the sidebar]",
                           monClassName(mc), libStacksVs(*pc, *scrutinize), LIB_STACK_CAP);
            }
            refresh();
            gameGetch();
            d->inspectFoe = NULL; // done inspecting: the sidebar returns to the base stats
            drawDungeon(*d, 1);
            break;
        }
        case 'p':
        { // save the whole game state to a fresh file (a TESTING convenience; no turn spent)
            if (pc->flying > 0)
            { // snapshotting mid-flight would wipe whatever stands beneath the flier
                setMessage("land first ('a') before saving.");
                break;
            }
            char path[600];
            if (saveGameState(d, path, sizeof(path)))
            {
                const char *base = strrchr(path, '/');
                setMessageColor(COLOR_GREEN, "game state saved (%s). Load: 'n' in-game, or launch with -l.",
                                base ? base + 1 : path);
            }
            else
            {
                setMessageColor(COLOR_RED, "couldn't write the save file!");
            }
            break;
        }
        case 'n':
        { // restore the most recent save state (confirmed; replaces the ENTIRE run)
            move(MESSAGE_ROW, 0);
            clrtobot();
            char path[600];
            if (!findLatestSave(path, sizeof(path)))
            {
                setMessage("no save states found ('p' makes one).");
                break;
            }
            printw("Load the most recent save state? This replaces your current run. (y or Enter; any other key cancels)");
            refresh();
            if (!isYesKey(gameGetch()))
            {
                drawDungeon(*d, 1);
                setMessage("kept the current run.");
                break;
            }
            if (!loadGameState(d, path))
            {
                setMessageColor(COLOR_RED, "that save wouldn't load (the game's data changed since?) -- state may be inconsistent!");
                break;
            }
            g_stateLoaded = true;    // the stale in-flight player event must not be re-enqueued
            enterNewLevel(d, queue); // drain + rebuild the event queue around the restored state
            const char *base = strrchr(path, '/');
            setMessageColor(COLOR_GREEN, "state restored (%s).", base ? base + 1 : path);
            return init_cell(pc->row, pc->col, '@', 0, pc);
        }
        default:
            setMessage("invalid key entered: %c", input);
            continue;
        }
        // ---- airborne resolution: while flying, the movement keys and '5' resolve HERE ----
        // The player is off the entity grid, so none of the grid attack/move logic below (or
        // in the main loop) may run. A drift crosses any floor tile -- straight over monsters
        // -- but never rock; '5' hovers, striking down at whatever stands directly beneath.
        // Each action spends a flight point; the last one force-lands (see airborneSpend).
        // ('g' is the debug teleport -- its ret is not a one-tile move, so let it through.)
        if (pc->flying > 0 && ret.col != INVALID_COORD && input != 'g')
        {
            if (ret.row == pc->row && ret.col == pc->col)
            { // hover in place -- strike below if something is there (unless the action was
              // eating/drinking: the meal is the action, keep its message and just hover)
                // b724 (owner round-63 #1): the hover strike reads the SAME predicate the new
                // reversed '@' and the sidebar's BELOW line read, so what the player is shown is
                // exactly what '5' will hit. It also closes a quiet inconsistency: the drift
                // branch below has always exempted the partner, the Shopkeeper and a disguised
                // mimic, and this branch swung at all three.
                Monster *below = bodyBeneathFlier(*d);
                if (!consumedItem && below)
                    airborneStrikeBelow(d, below);
                else if (!consumedItem)
                    setMessage("you hang in the air. (%d flight left)", pc->flying - 1);
                airborneSpend(d);
                return init_cell(pc->row, pc->col, '@', 0, pc);
            }
            if (ret.row < 1 || ret.row > MAX_USE_ROW || ret.col < 1 || ret.col > MAX_USE_COL
                || d->map[ret.row][ret.col].hardness != 0)
            {
                setMessage("the cloak cannot carry you through rock.");
                ret = init_cell(INVALID_COORD, INVALID_COORD, 'X', -1, NULL);
                continue; // no turn spent on a blocked drift
            }
            // Batch 170 (owner: "allow player to attack adjacent enemies when flying"): a drift
            // INTO an occupied tile is a swooping strike now, resolved by the same downward blow
            // as the '5' hover (the flier is above them either way). Henrick, the partner, and a
            // still-disguised mimic (just bait to a flier) stay glide-over.
            {
                Monster *under = (Monster *) d->map[ret.row][ret.col].entity;
                if (under && !under->dead && !under->friendly && !under->disguised
                    && (Entity *) under != (Entity *) d->shopkeeper)
                {
                    airborneStrikeBelow(d, under);
                    airborneSpend(d);
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
            }
            pc->row = ret.row; // drift one tile (possibly straight over a monster)
            pc->col = ret.col;
            setMessage("you glide through the air. (%d flight left)", pc->flying - 1);
            airborneSpend(d);
            return init_cell(pc->row, pc->col, '@', 0, pc);
        }
        if (d->shopkeeper && ret.col != INVALID_COORD &&
            ret.row == d->shopkeeper->row && ret.col == d->shopkeeper->col)
        {
            openShop(d); // bumping the shopkeeper trades instead of moving/attacking
            return init_cell(pc->row, pc->col, '@', 0, pc);
        }
        // A step onto a disguised mimic's bait springs the ambush INSTEAD of the move/pickup:
        // the "item" erupts, sneakstrikes, and the fearsome-enemy banner follows (first time).
        if (ret.col != INVALID_COORD && pc->flying == 0)
        {
            Monster *mim = findDisguisedMimic(*d);
            if (mim && ret.row == mim->row && ret.col == mim->col)
            {
                mim->disguised = false;
                mim->aware = true;
                mim->ambushSpent = true; // b403 (owner): this sneakstrike IS his turn -- the
                                         // loop burns his next scheduled action so a faster
                                         // Kohga can't chain a second blow right after it
                mim->noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
                d->map[mim->row][mim->col].item = NULL; // the bait was never real
                d->map[mim->row][mim->col].entity = mim;
                int damage = calculateDamageToPlayer(*mim, *pc) * (100 + GUARD_AMBUSH_BONUS_PCT) / 100;
                pc->HP -= damage;
                flagDamageFlash(pc);
                playSound(SFX_SNEAK);
                drawDungeon(*d, 1);
                sameTurnGate();
                setMessageColor(COLOR_RED, "the item was Master Kohga all along! He sneakstrikes you for %d damage.", damage);
                debugLogEvent("GUARD mimic ambush for %d -> %d/%d HP", damage, pc->HP, pc->maxHP);
                if (pc->HP <= 0)
                {
                    playSound(SFX_DEATH);
                    debugLogEvent("DEATH player killed by the mimic's ambush at depth %d", pc->depth);
                    playerDeath(*d, "The 'treasure' was Master Kohga. He slipped you up real good.");
                    endwin();
                    exit(0);
                }
                if (pc->chugging > 0)
                { // an ambush spills the jug like any other hit
                    pc->chugging = 0;
                    sameTurnGate();
                    setMessageColor(COLOR_RED, "your chugging was interrupted...");
                }
                maybeChainmailFlash(d, mim); // gold-laced chainmail answers the ambush in
                                             // light -- and b365, fire: the mimic's blow is melee
                mimicFearsomeBanner(mim);    // b409: name him, once (shared with the other reveals)
                return init_cell(pc->row, pc->col, '@', 0, pc); // the ambush ate the move
            }
        }
        // b572 (owner round-45, daisho DUAL TEMPO): bumping a foe strikes with ONE blade,
        // alternating a fast WAKIZASHI jab (light hit, quick) and a slow KATANA cut (full hit,
        // committed) turn to turn -- two tempos, so a jab-then-cut pair reads as two actions in a
        // round and undercuts two normal swings. (Replaces the old two-blade attack/guard exchange;
        // the ronin ambush-parry, the arrow-slice and the 'a' CROSSING SLASH burst all stay.)
        // b757: THE HOARDER'S BAG. It occupies its own tile off the entity grid (like a disguised
        // mimic's bait), so a step into it would otherwise just be a step. Striking it is an
        // ordinary melee action; breaking it ends the drinking for the rest of the fight, and what
        // he ATE spills out when he dies (see killEntity). Checked ahead of every other bump path,
        // because the tile holds no entity and every one of those paths would pass over it.
        if (ret.col != INVALID_COORD && pc->flying == 0
            && !(ret.row == pc->row && ret.col == pc->col))
        {
            Monster* bagOwner = NULL;
            for (int bi = 0; bi < d->numMons && !bagOwner; bi++)
            {
                Monster& bh = d->monsters[bi];
                if (bh.dead || bh.artifactKind != AK_CHUG) { continue; }
                if (bh.libBaredTurns > 0 && bh.guardAimR == ret.row && bh.guardAimC == ret.col)
                {
                    bagOwner = &bh;
                }
            }
            if (bagOwner)
            {
                g_playerActionKind = ACT_MELEE;
                int bagHit = max(1, calculateDamageToMonster(*pc, false));
                bagOwner->libBaredTurns -= bagHit;
                playSound(SFX_HIT);
                sameTurnGate();
                if (bagOwner->libBaredTurns <= 0)
                {
                    bagOwner->libBaredTurns = -1; // burst: the "no bag" marker, never 0
                    bagOwner->guardAimR = -1;
                    bagOwner->guardAimC = -1;
                    bagOwner->guardState = 0;     // and it has nothing left to drink
                    playSound(SFX_SHIELDBREAK);
                    setMessageColor(COLOR_GREEN, "the dripping bag BURSTS -- whatever it was keeping in there goes all over the floor. It has nothing left to drink.");
                    debugLogEvent("GUARD hoarder's bag burst (hit for %d)", bagHit);
                }
                else
                {
                    setMessageColor(ORANGE_PAIR, "you tear into the bag -- something inside it shrieks.");
                    debugLogEvent("GUARD hoarder's bag hit for %d (%d left)", bagHit, bagOwner->libBaredTurns);
                }
                drawDungeon(*d, 1);
                return init_cell(pc->row, pc->col, '@', 0, pc);
            }
        }
        if (ret.col != INVALID_COORD && pc->flying == 0 && hasDaisho(pc)
            && !(ret.row == pc->row && ret.col == pc->col))
        {
            Entity *bumpEnt = EntityHere(*d, ret.row, ret.col);
            if (bumpEnt && bumpEnt != (Entity *)pc && !bumpEnt->dead)
            {
                Monster *m = (Monster *)bumpEnt;
                g_daishoPlan.active = false; // dual-tempo carries no exchange plan
                pc->bladeGuard[0] = pc->bladeGuard[1] = NULL; // ...and keeps no guard state
                g_playerActionKind = ACT_MELEE;
                g_maskSneakHit = false;
                if (guardianAirborne(*m))
                {
                    setMessage("your blade passes beneath %s -- it is airborne!", cleanName(m->name).c_str());
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
                bool katana = pc->daishoKatanaNext;
                pc->daishoKatanaNext = !katana; // the tempo flips for the next strike
                const char *blade = katana ? "Kanesada" : "Kunihiro";
                g_playerActionTimePct = katana ? DAISHO_KATANA_TIME_PCT : DAISHO_WAKI_TIME_PCT;
                if (!guardianAirborne(*m) && rollMonsterDodge(m, *d))
                {
                    playSound(SFX_DODGE);
                    drawDungeon(*d, 1);
                    setMessage("%s slips %s's %s.", cleanName(m->name).c_str(), blade,
                               katana ? "slow cut" : "quick jab");
                    maskAttackReveal(*d);
                    return init_cell(pc->row, pc->col, '@', 0, pc);
                }
                int dmg = applyPlayerAttackMods(d, m, daishoBladeDamage(*pc, katana));
                m->HP -= dmg;
                flagDamageFlash(m);
                announceSneakStrike();
                if (m->HP <= 0)
                {
                    playSound(SFX_KILL);
                    int b = killEntity(m, d);
                    d->map[m->row][m->col].entity = NULL;
                    setMessageColor(COLOR_CYAN, "%s's %s cuts down %s for %d! (+%d gold)",
                                    blade, katana ? "katana" : "wakizashi", cleanName(m->name).c_str(), dmg, b);
                }
                else
                {
                    playSound(SFX_HIT);
                    setMessageColor(COLOR_CYAN, katana ? "Kanesada's slow katana CUTS %s for %d -- it has %s health"
                                                       : "Kunihiro's quick wakizashi JABS %s for %d -- it has %s health",
                                    cleanName(m->name).c_str(), dmg, monsterHpStr(*d, m).c_str());
                }
                maskAttackReveal(*d);
                return init_cell(pc->row, pc->col, '@', 0, pc);
            }
        }
        // The Pixilated Crossbow's enchanting table (b209): bumping the blue '&' reads
        // the book -- no time passes. A monster standing on it is attacked as normal,
        // and an airborne player glides over rather than browsing mid-flight.
        if (ret.col != INVALID_COORD && pc->flying == 0 && pc->depth == pc->tableDepth
            && pc->tableState == 1 && ret.row == pc->tableRow && ret.col == pc->tableCol
            && !(ret.row == pc->row && ret.col == pc->col)
            && !d->map[ret.row][ret.col].entity)
        {
            pixiTableInteract(d);
            drawDungeon(*d, 1);
            continue; // no time spent
        }
        // b222: MkLeo seals his stage -- no stepping back into a corridor mid-duel.
        if (ret.col != INVALID_COORD && pc->flying == 0
            && !(ret.row == pc->row && ret.col == pc->col)
            && leoStageLocks(d, ret.row, ret.col))
        {
            setMessageColor(COLOR_MAGENTA,
                            "He taunts you from across the stage... there's no leaving until this battle is done!");
            drawDungeon(*d, 1);
            continue; // the step is refused; no time spent
        }
        // b663 (owner round-54): Meta Knight seals his arena a different way -- he doesn't
        // refuse the step, he takes it from you. A stride for the corridor is answered by the
        // cape, and you come back down somewhere else on his floor. The action is spent.
        if (ret.col != INVALID_COORD && pc->flying == 0
            && !(ret.row == pc->row && ret.col == pc->col)
            && mkArenaCapeYouBack(d, ret.row, ret.col))
        {
            return init_cell(pc->row, pc->col, '@', 0, pc);
        }
        // crown_ascent_v2: a step into the threshold's inscribed wall is a READ, not a
        // bump -- the antechamber's whole story hangs on those three tiles. Free, like
        // the enchanting table: no time passes in a room where nothing hunts.
        if (ret.col != INVALID_COORD && d->ascentPhase == ASCENT_THRESHOLD
            && !(ret.row == pc->row && ret.col == pc->col)
            && ret.row >= 1 && ret.row <= MAX_USE_ROW && ret.col >= 1 && ret.col <= MAX_USE_COL
            && d->map[ret.row][ret.col].type == ASCENT_MSG_TILE)
        {
            thresholdInscription(d);
            drawDungeon(*d, 1);
            continue; // no time spent
        }
        if (nonTunnelingLocValid(ret.row, ret.col, *d))
        {
            return ret;
        }
        // b383 (a miner's pick): a step INTO the rock face is a swing at it -- the wall
        // loses. Border stone (255) refuses; the swing is priced as arm-work. Vision and
        // the distance maps refresh with the turn this spends.
        else if (ret.col != INVALID_COORD && pc->flying == 0
                 && !(ret.row == pc->row && ret.col == pc->col)
                 && weaponIs(pc, "Miner's pick")
                 && d->map[ret.row][ret.col].hardness > 0
                 && d->map[ret.row][ret.col].hardness < BORDER_HARDNESS
                 && !d->map[ret.row][ret.col].entity)
        {
            d->map[ret.row][ret.col].hardness = 0;
            d->map[ret.row][ret.col].type = '#';
            // b654 (owner round-53): the swing READS the rock it just broke. Every face within
            // MINER_FACE_RADIUS of the opened tile is written onto the remembered map -- terrain
            // only, never lit, never an entity -- so the miner learns where the seam is going as
            // he cuts it. That is what a pick can honestly tell you: hollow or solid, by hand and
            // by ear. (The b642 see-through-rock radius the owner rejected is gone.)
            for(int fy = ret.row - MINER_FACE_RADIUS; fy <= ret.row + MINER_FACE_RADIUS; fy++) {
                for(int fx = ret.col - MINER_FACE_RADIUS; fx <= ret.col + MINER_FACE_RADIUS; fx++) {
                    if(fy < 1 || fy > MAX_USE_ROW || fx < 1 || fx > MAX_USE_COL) { continue; }
                    if(pc->visible[fy][fx].type != ' ') { continue; } // already known -- leave it
                    pc->visible[fy][fx] = init_cell(fy, fx, d->map[fy][fx].type,
                                                    d->map[fy][fx].hardness, NULL);
                }
            }
            playSound(SFX_DIG);
            recomputeVision(pc);
            g_playerActionKind = ACT_MELEE;
            setMessage("your pick bites -- the rock face gives way.");
            debugLogEvent("DIG the miner's pick opened (%d,%d)", ret.row, ret.col);
            drawDungeon(*d, 1);
            return init_cell(pc->row, pc->col, '@', 0, pc);
        }
        else
        {
            if (ret.col != INVALID_COORD)
            {
                move(MESSAGE_ROW, 0);
                clrtobot();
                printw("location invalid");
                refresh();
            }
        }
    }
}


// b382 (owner: the heavy crossbow's OVERWATCH; the design note lives in GameConstants).
// Called from runGame's move-commit seam for every monster step. The set bolt watches a
// straight compass lane from the player's tile: if the FIRST live body on that lane is
// the monster that just moved, the shot takes it on ITS turn. The lane obeys the b60
// travel rule (first body wins -- a fouled lane holds the bolt), rock ends it, and the
// sky is out of reach (an airborne wheeler passes over it). One bolt per set.
void overwatchTryFire(Dungeon *d, Monster *mover)
{
    PC *pc = d->player;
    if (!pc->overwatchArmed || !mover || mover->dead || mover->friendly)
    {
        return;
    }
    if (cleanName(pc->equipment[RANGED_SLOT].name) != "Heavy crossbow")
    { // the weapon that loaded the set was swapped away mid-watch: quietly stand down
        pc->overwatchArmed = false;
        return;
    }
    if (guardianAirborne(*mover))
    {
        return;
    }
    int maxd = rangedMaxDist(pc);
    int r = pc->row, c = pc->col;
    Monster *first = NULL;
    for (int s = 0; s < maxd; s++)
    {
        r += pc->overwatchDr;
        c += pc->overwatchDc;
        if (r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL)
        {
            break;
        }
        if (d->map[r][c].hardness != 0)
        {
            break; // the lane ends at rock
        }
        Entity *e = d->map[r][c].entity;
        if (e && e != (Entity *) pc && !e->dead)
        {
            first = (Monster *) e;
            break;
        }
    }
    if (first != mover)
    {
        return; // not our mark, or another body fouls the lane ahead of it
    }
    // The bolt is loosed: the set is spent whatever happens next.
    pc->overwatchArmed = false;
    // Ammo pick + spend -- the 'r' path's rules in miniature (active type first, else the
    // first compatible; the fletcher's ring can spare the shaft; knives sit that out).
    if (pc->ammoByType[pc->activeAmmo] <= 0
        || !ammoFitsWeapon(pc->equipment[RANGED_SLOT], pc->activeAmmo))
    {
        for (int t = 0; t < AMMO_TYPE_COUNT; t++)
        {
            if (pc->ammoByType[t] > 0 && ammoFitsWeapon(pc->equipment[RANGED_SLOT], t))
            {
                pc->activeAmmo = t;
                break;
            }
        }
    }
    int at = pc->activeAmmo;
    if (pc->ammoByType[at] <= 0 || !ammoFitsWeapon(pc->equipment[RANGED_SLOT], at))
    { // the quiver ran dry since the set -- a dry click, the watch stands down
        sameTurnGate();
        setMessagePassive("[the windlass clicks on an empty groove]");
        debugLogEvent("OVERWATCH dry-click (no compatible ammo)");
        return;
    }
    if (playerHasEquipped(*pc, "Fletcher's ring")
        && generateValue(0, 99) < FLETCHER_SAVE_PCT)
    {
        debugLogEvent("FLETCHER saved one %s (overwatch)", ammoName(at).c_str());
    }
    else
    {
        pc->ammoByType[at]--;
        pc->ammo--;
    }
    int mult = ammoMultiplier(at);
    playSound(SFX_RANGED);
    animateRangedShot(d, mover->row, mover->col, COLOR_CYAN);
    // The dodge chain, with the 'r' path's flat projectile-reads (the airborne wheeler
    // was already skipped above; the primed evade-counter cannot be slipped, b376).
    bool dodged;
    if (monsterCannotEvade(*pc, mover))
    {
        dodged = false;
    }
    else if (mover->artifactKind == AK_LEO)
    {
        dodged = generateValue(0, 99) < LEO_ARROW_DODGE_PCT;
    }
    else if (mover->traits & REFLEX)
    {
        dodged = generateValue(0, 99) < REFLEX_ARROW_DODGE_PCT;
    }
    else
    {
        dodged = rollMonsterDodge(mover, *d, 0, false, true);
    }
    if (dodged)
    {
        if (mover->traits & REFLEX)
            reflexArrowDodgeReveal(*d, *mover); // b512: flowing around it gives it away
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessage("%s twists past your set bolt! (%d %s left)",
                   cleanName(mover->name).c_str(), pc->ammoByType[at], ammoName(at).c_str());
        debugLogEvent("OVERWATCH %s dodged the set bolt", cleanName(mover->name).c_str());
        return;
    }
    int savedKind = g_playerActionKind; // the joust's idiom: mods fire outside the player's beat
    g_playerActionKind = ACT_RANGED;
    g_maskSneakHit = false;
    int damage = calculateDamageToMonster(*pc, true) * mult / 100;
    damage = applyPlayerAttackMods(d, mover, damage, 0, true);
    g_playerActionKind = savedKind;
    mover->HP -= damage;
    flagDamageFlash(mover);
    if (mover->HP <= 0)
    {
        playSound(SFX_KILL);
        int bounty = killEntity(mover, d);
        d->map[mover->row][mover->col].entity = NULL;
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "your set bolt takes %s mid-stride -- slain! (+%d gold)",
                        cleanName(mover->name).c_str(), bounty);
        debugLogEvent("OVERWATCH kill %s (dealt %d, +%d gold)",
                      cleanName(mover->name).c_str(), damage, bounty);
    }
    else
    {
        playSound(SFX_HIT);
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "your set bolt takes %s mid-stride for %d!",
                        cleanName(mover->name).c_str(), damage);
        debugLogEvent("OVERWATCH hit %s for %d -> %d HP",
                      cleanName(mover->name).c_str(), damage, mover->HP);
    }
    applyAmmoRiders(d, mover, damage, at); // riders ride the set bolt too (corpse or survivor)
}
