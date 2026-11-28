#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <math.h> // b214: the Pixilated Crossbow's multishot fan geometry
#include <limits.h> // b682: INT_MAX -- the doppelganger copies' distance-map climb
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
#include "Ascent.hpp" // crown_ascent_v2: the leech's light cut + the echo's chokepoint ear

// sameTurnGate is a NO-OP as of batch 46: the never-trump guarantee now lives inside
// setMessage itself (Render.cpp) -- an unread message is always held on a "(press a key)"
// gate before the next one replaces it, and gameGetch() marks messages read. The old
// counter-based scheme only protected call sites that remembered to call this first; the
// ones that forgot (the Chug Jug completion line trumped by "you feel quicker", the
// artifact-drop line, ...) kept resurfacing as bugs. Calls are retained as markers of
// multi-dialogue combat sites; new code needs no gate at all.
void sameTurnGate() {}

// Set true by applyMaskSneak whenever a Majora's Mask sneak-strike bonus actually lands during
// the player's current attack action. Reset at the start of each attack (melee/ranged) and read
// once the attack resolves to surface the "sneakstrike" callout + SFX_SNEAK exactly once, even
// for a multi-hit Vorpal/pierce swing.
bool g_maskSneakHit = false;
// b350: the just-resolved ranged action was the Cap's Shield throw (see TurnInternal.hpp).
bool g_capThrowFlight = false;
bool g_freeAimDuckedAlly = false; // b306: see TurnInternal.hpp
bool g_rangedCritHit = false; // b237: see TurnInternal.hpp
Monster *g_soulCritTarget = NULL; // b658: the body a Soulsword CRIT just opened (see TurnInternal.hpp)
bool g_firstBloodHit = false; // b487: this blow was the first-blood barbute's opener (names the crit)

// The live event queue + current queue time, so mid-combat monster spawns (the Jabberwock's
// minions) can schedule their new arrivals' turns from deep inside the attack resolution.
// Set by runGame; the doppelganger's copies are inert and are never enqueued at all.
PriorityQueue *g_events = NULL;
int g_nowTurn = 0;
int g_lastMonsterDodgePct = 0; // b456: the dodge % the last rollMonsterDodge weighed (for hit/miss flavour)

// Set by the 'n' quick-load: the event queue was just rebuilt around the restored state,
// so runGame must not re-enqueue the stale player event it is mid-way through resolving
// (mirrors how a depth change is handled, but a load can land on the SAME depth).
bool g_stateLoaded = false;
// crown_ascent_v2: the ascent's depth-preserving stair rides (depth 9 '>' -> threshold,
// threshold '<' -> climb layer 9) rebuild the queue like a load does but keep the depth
// NUMBER, so runGame's depth!=depthBefore skip never fires -- this flag carries the signal.
bool g_ascentTraveled = false;

// b783 (owner round-75): the ZOMG's first audible wall-break on this floor has spoken its
// red line. Transient by design (a reload replays the warning once -- it is a warning);
// re-armed in runGame whenever the floor changes under the player.
bool g_zomgDigHeard = false;

// Branch offhand_mechanics: how much of a normal action's time the player's just-resolved
// action costs (100 = normal; the hidden dagger's quick stab sets HIDDEN_DAGGER_TIME_PCT).
// runGame's player re-enqueue consumes and resets it.
int g_playerActionTimePct = 100;

// Two-type speed (branch two_type_speed_experiment): the kind of the player's just-resolved
// action (ACT_MOVE / ACT_MELEE / ACT_RANGED), for the re-enqueue's pricing. Defaults to
// ACT_MOVE (steps, waits, meals, menus); the attack paths set it as they resolve.
int g_playerActionKind = ACT_MOVE;
bool g_overwatchSetThisAction = false; // b382: the 'o' arming beat -- see TurnInternal.hpp
int g_offhandSpeed = OFFHAND_ACTION_SPEED; // off-hand 's' beat speed (batch 95); reset after each use

// Batch 109: landed hits inside the CURRENT player action (the sensei's wraps pay their
// +25% to every hit past the first -- sweeps, pierces, cleaves); reset in the postlude.
int g_attackHitsThisAction = 0;
bool g_chargeStride = false; // b258: set by the move-commit when a stride builds/restarts the charge
// Batch 109: the Great Library's attack-speed stacks earned by the action just resolved
// (+LIB_SPD_STEP per class stack vs the struck class); spent and cleared at the pricing.
int g_libSpdCarry = 0;

// Seeds the event queue with the PC (acting first so no monster can insta-kill)
// followed by every monster, each scheduled by its speed. Shared by runGame's
// initial setup and the staircase regeneration path.
void initEventQueue(Dungeon *d, PriorityQueue *queue)
{
    Event pcEvent;
    pcEvent.entity = d->player;
    pcEvent.turn = 0;
    pcEvent.nextLoc = init_cell(d->player->row, d->player->col, '@', 0, d->player);
    enqueue(queue, pcEvent);
    for (int i = 0; i < d->numMons; i++)
    {
        if (d->monsters[i].artifactKind == AK_DUMMY)
            continue; // the doppelganger's flash copies are scenery: they never act
        Event e;
        e.entity = &d->monsters[i];
        e.turn = TURN_BASE / d->monsters[i].speed;
        e.nextLoc = calculateNextCell(d->monsters[i], *d);
        enqueue(queue, e);
    }
    // b750: Sonic's Blue High-Tops arrive on a new floor at a standstill. Batch 63's pin was set
    // here off what was visible; the momentum ramp instead has to be EARNED again after a
    // staircase, which is the point -- a run does not survive a change of floor.
    d->player->sonicStacks = 0;
    d->player->sonicHalf = 0;
    d->player->sonicDirR = 0;
    d->player->sonicDirC = 0;
    recomputePlayerSpeed(d->player);
    // b307 (owner: "if pikachu is out of his ball when the player goes down a layer... after
    // the shop closes pikachu doesn't move"): this queue is rebuilt on a fresh 0-based turn
    // (player at 0, monsters at TURN_BASE/speed), but g_nowTurn still holds the LARGE turn of
    // the departing floor. The descent action's postlude then re-seats Pikachu via pikachuSync,
    // which schedules his one perpetual event at g_nowTurn + TURN_BASE/PIKA_SPEED -- stranding
    // it tens of thousands of turns ahead of everything else, so he sits inert forever. Reset
    // the clock to match the queue's basis so any post-rebuild enqueue lands on THIS floor.
    g_nowTurn = 0;
}

// Finishes a depth change (stairs OR fast travel): the caller has already moved the
// player to the new level via changeDepth, so the old event queue now references
// monsters that no longer exist. Drain it, rebuild it with a fresh PC event at turn 0,
// then repaint the arrival. The caller still prints its own message and sets `ret` so
// runGame knows the depth changed (and won't re-enqueue the stale PC event).
void enterNewLevel(Dungeon *d, PriorityQueue *queue)
{
    playSound(SFX_STAIRS);
    while (queue->size > 0)
        dequeue(queue);
    initEventQueue(d, queue);
    d->player->frozenHeartFloorUsed = false; // b595 (#11): the jar's HP<=10 auto-save re-arms per floor
    d->player->loiterRow = d->player->row;   // b815: a new floor is a new place to have settled
    d->player->loiterCol = d->player->col;
    d->player->loiterActions = 0;
    d->player->loiterRoused = false;
    // b725 (owner round-63 #2): the overhead brace is Sturm's floor only, so it comes DOWN at
    // the stairs. Carried across it would be an invisible standing penalty -- open flanks, and
    // no ceiling left to answer -- on a floor where 'b' now refuses to explain itself.
    d->player->meteorBrace = 0;
    updateVisible(d);
    clearMessage();       // old floor's status line shouldn't bleed onto the new one
    debugLogLevelMap(*d); // dump the freshly-entered level (no-op without -d / on the hub)
    drawDungeon(*d, 1);
}

// Maps a numpad key to a (row, col) delta. Returns true for a movement key.
// Shared by the player-input, teleport, and target-selection loops.
bool keyToDelta(char key, int *dRow, int *dCol)
{
    *dRow = 0;
    *dCol = 0;
    switch (key)
    {
    case '8':
        *dRow = -1;
        break;
    case '2':
        *dRow = 1;
        break;
    case '4':
        *dCol = -1;
        break;
    case '6':
        *dCol = 1;
        break;
    case '7':
        *dRow = -1;
        *dCol = -1;
        break;
    case '9':
        *dRow = -1;
        *dCol = 1;
        break;
    case '1':
        *dRow = 1;
        *dCol = -1;
        break;
    case '3':
        *dRow = 1;
        *dCol = 1;
        break;
    default:
        return false;
    }
    return true;
}

// b793 (owner round-76): "an intuitive movement input method that doesn't need a numpad."
// The navigation cluster IS a directional pad laid out like one: arrows for the four
// straights, and the corner keys above/below them for the diagonals -- Home up-left, PgUp
// up-right, End down-left, PgDn down-right (ADOM's scheme, and what curses' KEY_A1..KEY_C3
// were minted for: they are ALSO what the numpad's own 7/9/1/3 send with Num Lock off).
// One translation, applied wherever a directional key is read (the main dispatch, the
// target cursor, the direction prompts), so every path speaks both dialects identically.
int normalizeDirKey(int key)
{
    switch (key)
    {
    case KEY_UP:    return '8';
    case KEY_DOWN:  return '2';
    case KEY_LEFT:  return '4';
    case KEY_RIGHT: return '6';
    case KEY_HOME:  return '7';
    case KEY_PPAGE: return '9';
    case KEY_END:   return '1';
    case KEY_NPAGE: return '3';
    case KEY_A1:    return '7'; // numpad corners with Num Lock off
    case KEY_A3:    return '9';
    case KEY_C1:    return '1';
    case KEY_C3:    return '3';
    case KEY_B2:    return '5'; // numpad center: the wait
    default:        return key;
    }
}

// Interactive cursor used by both ranged combat ('r') and monster inspection
// ('L'): the player moves a '*' with the numpad and presses confirmKey to pick
// the monster under it. The target must be inside the lit area and must not be
// the player. Returns the chosen monster, or NULL on ESC / invalid selection.
// Squared distance from the player to a monster (for nearest-first ordering).
int distToPlayer2(const Monster *m, const Dungeon &d)
{
    int dr = m->row - d.player->row, dc = m->col - d.player->col;
    return dr * dr + dc * dc;
}

// Forward declarations for the Wicked Lasers Torch ranged constraints (defined further below,
// near the combat helpers, but needed here by selectTarget).
bool playerHasWickedTorch(const PC *pc);
// b655 (owner round-53): what the player can SEE is wrong with a monster, in words. Every
// condition a look would tell you -- it is burning, it is bleeding, it is dragging a leg, it is
// running -- gathered in one place so the 'L' panel and anything else that wants it read the
// same list. Nothing secret leaks: these are all things with a visible tell (the damage flash,
// the limp, the flames), never hidden counters like a guardian's internal state.
// b718 (owner round-62 #3): "do not display passive damage reading for glaive lord's bleed if the
// enemy is out of player sight." What the player can see, asked once for all of them. Three things
// hide a body: it is dead (nothing left to read), its cell is outside the player's own light, or it
// is invisible / wearing a disguise -- a passive line naming a mimic would blow its cover as surely
// as one naming a foe in the dark tells the player where it stands.
bool playerSeesMonster(const Dungeon &d, const Monster &m)
{
    if (m.dead || m.invisible || m.disguised)
    {
        return false;
    }
    return d.player->visible[m.row][m.col].hardness == LIT_HARDNESS;
}

// b819 (owner round-80 #2): "if the player is fighting a monster (monster is aware of the player
// and in player's vision range) do not count up the 'player stalling' counter." The loiter watch
// b815 added prices STANDING STILL, and a fight is the one place standing still is the correct
// play -- holding a doorway, backing into a corner so nothing flanks you, waiting out a charge.
// The watch was already flagged for this in the round-79 WATCH list; the owner met it in play.
// The owner's own definition, exactly: a live, hostile body that KNOWS where you are and that you
// can SEE. Not merely "something is awake somewhere on the floor" (that would pause the watch for
// the whole approach across a dark corridor, which is the camping the watch exists to price), and
// not mere adjacency either (a foe two rooms away that is running you down is the same fight).
bool playerInAFight(const Dungeon &d)
{
    for (int i = 0; i < d.numMons; i++)
    {
        const Monster &m = d.monsters[i];
        if (m.dead || m.friendly || !m.aware)
        {
            continue;
        }
        if (playerSeesMonster(d, m))
        {
            return true;
        }
    }
    return false;
}

// b802 (owner round-77 #3: "passive damage should only appear in bottom feed for monsters the
// player can see -- right now passive damage sources reveal monsters outside of player vision
// range"). b718 put the sight rule on the four damage-over-time ticks and the orbiting glaives
// and stopped there. Two whole classes still spoke into the dark: the passive EFFECT lines that
// were never asked (the shrike's charm, the bullseye beam's sear), and -- louder -- every
// passive KILL, which named its victim outright and so told the player exactly what had been
// standing out there in the unlit corridor the spikeweed was quietly working on. One rule, one
// funnel, and it reads as flavour rather than as a redaction: a body the player cannot see is
// "something". Ask BEFORE killEntity, which flips m.dead and makes every body unseen.
std::string passiveVictimName(const Dungeon &d, const Monster &m)
{
    return playerSeesMonster(d, m) ? cleanName(m.name) : std::string("something");
}

// b784 (owner round-75, the shop's unseen-ware preview): the SEEN ledger. An item template the
// player has held, worn, or read on an inspect page is KNOWN -- the shop shows its real numbers;
// an unknown one shows only which stats it moves. Keyed by errorCheck position (catalog order).
int itemTemplateIndex(const Dungeon *d, const Item &it)
{
    std::string n = cleanName(it.name);
    for (size_t i = 0; i < d->errorCheck.size(); i++)
    {
        if (cleanName(d->errorCheck.at(i).name) == n)
        {
            return (int) i;
        }
    }
    return -1;
}
void markTemplateSeen(Dungeon *d, const Item &it)
{
    int idx = itemTemplateIndex(d, it);
    if (idx >= 0 && idx < TPL_SEEN_MAX)
    {
        d->player->tplSeen[idx] = 1;
    }
}
bool templateSeen(const Dungeon *d, const Item &it)
{
    int idx = itemTemplateIndex(d, it);
    return idx >= 0 && idx < TPL_SEEN_MAX && d->player->tplSeen[idx] != 0;
}

// b721 (owner round-62 #6): "butcher's gloves should activate its boosts for any kind of dazzled
// enemy (that is considered hindered, so gold chainmail, lantern flash, etc)." Every condition the
// game itself calls a hindrance, in ONE place. b433 broadened the butcher's trigger by writing out
// a list, and a written-out list goes stale: it named seven conditions and the game had grown to
// thirteen, so a foe the 'L' panel described as "tangled in a net", "stunned", "pinned",
// "bleeding" or "glowing" was, to the carving edge, perfectly healthy. Keep this in step with
// monsterStatusLine below -- that is the same set in words, minus the two entries that are not
// hindrances at all (ENRAGED, and being unaware, which is the sneak bonus's business).
bool monsterHindered(const Dungeon &d, const Monster &m)
{
    if (m.burnTurns > 0 || m.poisoned > 0 || m.bleedTurns > 0 || m.soulStacks > 0)
    {
        return true; // it is losing blood, heat or essence
    }
    if (m.frozen > 0 || m.fearFrozen > 0 || m.chargeStunned || m.pinnedByJaw || m.nettedTurns > 0)
    {
        return true; // it cannot move freely
    }
    if (m.slowTurns > 0 || m.dazzled > 0 || m.fearTurns > 0)
    {
        return true; // it is staggered, blind or running
    }
    if (m.glowTurns > 0 || m.burrSnagged)
    {
        return true; // it is marked and it knows it
    }
    // ...and the one hindrance no look at the body could tell you, because it is the FLOOR that
    // was stopped and not the foe: the jar of sand's frozen heart. An ordinary foe forfeits every
    // action while it holds; a guardian is dragged to one action per JAR_WADE_PLAYER_ACTIONS.
    return d.player && d.player->frozenHeartTurns > 0;
}

// b828 (owner round-80 #8): the WORD for what is wrong with this body -- the first hindrance
// it is carrying, in the same vocabulary the 'L' panel uses. Kept immediately beside
// monsterHindered, and in the same order, so the trigger and its explanation can never name
// different things (b721's lesson: a written-out list of conditions goes stale, so this one is
// a mirror of the predicate above rather than a second opinion). monsterStatusLine cannot serve
// here: it lists EVERY tell, including the two that are not hindrances at all (ENRAGED, and
// being unaware -- the sneak bonus's business), and the rider wants one reason, not a census.
std::string monsterHinderWord(const Dungeon &d, const Monster &m)
{
    if (m.burnTurns > 0)    { return "burning"; }
    if (m.poisoned > 0)     { return "poisoned"; }
    if (m.bleedTurns > 0)   { return "bleeding"; }
    if (m.soulStacks > 0)   { return "leaking essence"; }
    if (m.frozen > 0 || m.fearFrozen > 0) { return "frozen stiff"; }
    if (m.chargeStunned)    { return "stunned"; }
    if (m.pinnedByJaw)      { return "pinned"; }
    if (m.nettedTurns > 0)  { return "tangled in a net"; }
    if (m.slowTurns > 0)    { return "staggered"; }
    if (m.dazzled > 0)      { return "blinded"; }
    if (m.fearTurns > 0)    { return "in a rout"; }
    if (m.glowTurns > 0)    { return "lit up"; }
    if (m.burrSnagged)      { return "snagged"; }
    if (d.player && d.player->frozenHeartTurns > 0) { return "caught in stopped time"; }
    return "already suffering"; // unreachable while the predicate agrees; harmless if it drifts
}

// b792 (owner round-76): the butcher rider's sidebar tell (TurnHandler.hpp). Kept beside
// monsterHindered so the tell and the trigger can never read different sets. Reach uses the
// same answer the melee verbs do (playerMeleeReach -- a pike player sees it light at 2).
bool butcherCleaverLive(const Dungeon& d)
{
    if (!d.player || !playerHasEquipped(*d.player, "Pair of butcher's gloves"))
        return false;
    int reach = playerMeleeReach(d.player);
    for (int i = 0; i < d.numMons; i++)
    {
        const Monster &m = d.monsters[i];
        if (m.dead || m.friendly || m.disguised || m.artifactKind == AK_DUMMY)
            continue;
        if (max(abs(m.row - d.player->row), abs(m.col - d.player->col)) > reach)
            continue;
        if (monsterHindered(d, m))
            return true;
    }
    return false;
}

std::string monsterStatusLine(const Monster &m)
{
    std::string s;
    struct { bool on; const char *word; } tells[] = {
        { m.burnTurns > 0,        "burning" },
        { m.poisoned > 0,         "poisoned" },
        { m.bleedTurns > 0,       "bleeding" },
        { m.frozen > 0 || m.fearFrozen > 0, "frozen stiff" },
        { m.chargeStunned > 0,    "stunned" },
        { m.slowTurns > 0,        "staggered" },
        { m.nettedTurns > 0,      "tangled in a net" },
        { m.pinnedByJaw,          "pinned" },
        { m.fearTurns > 0,        "fleeing" },
        { m.dazzled > 0,          "dazzled" },
        { m.glowTurns > 0,        "glowing" },
        { m.burrSnagged,          "marked" },
        { (m.traits & FRENZY) && (m.guardState & 2), "ENRAGED" },
        { !m.aware,               "unaware of you" },
    };
    for (size_t i = 0; i < sizeof(tells) / sizeof(tells[0]); i++)
    {
        if (!tells[i].on)
        {
            continue;
        }
        if (!s.empty())
        {
            s += ", ";
        }
        s += tells[i].word;
    }
    return s;
}

int rangedMaxDist(const PC *pc);
bool clearLineOfSight(const Dungeon &d, int r0, int c0, int r1, int c1);
std::string monsterHpStr(const Dungeon &d, const Monster *m);

// RPG-style target picker shared by ranged ('r') and inspect ('L'): it collects
// every live monster in the lit area, starts on the nearest, and lets the player
// cycle between targets with the directional keys (up/left = previous, down/right
// = next). confirmKey selects; ESC cancels. Returns NULL (with a notice) when no
// enemies are in sight.
Monster *selectTarget(Dungeon &d, const char *prompt, char confirmKey, bool rangedFilter,
                      bool *wantFreeAim, bool litOnly)
{
    Monster *targets[512];
    int nT = 0;
    if (wantFreeAim)
        *wantFreeAim = false;
    // Ranged fire is bounded by physics whatever the light source: the shot needs real
    // line-of-sight and must fall inside the equipped weapon's range cap (rangedMaxDist --
    // matters with vision upgrades / the Wicked Lasers Torch, whose sight out-reaches most
    // bows). Out-of-range monsters STAY in the cycle list but are labeled and refuse the
    // confirm with an explicit "out of range" notice -- silently filtering them out read
    // as a targeting glitch (playtest report).
    int rangeCap = rangedFilter ? rangedMaxDist(d.player) : 0;
    // Normally only monsters in the player's lit area can be targeted; but when the whole
    // map is revealed ('l' debug toggle) every live monster on the floor is fair game, so
    // 'k' can obliterate anything anywhere.
    for (int i = 0; i < d.numMons && nT < 512; i++)
    {
        Monster &m = d.monsters[i];
        if (m.dead)
            continue;
        if (m.disguised)
            continue; // a mimic lying as bait reads as an item, not a target
        if (m.friendly)
            continue; // Partner Pikachu is not a target (batch 107)
        // b840 (owner round-81 #7: "'inspect monster' lets player see invisible seam haunts"):
        // this read `m.isBoss && m.invisible` -- the exact test b826 found letting the map draw
        // the buried Seam Haunt as a 'w' in the stone (rayCasting lights the wall face it hides
        // behind). b826 fixed the map and left this sibling, so 'l' listed it, named it and opened
        // its panel, and 'r' could aim at it. The map's own test now: what the map does not draw,
        // the picker cannot find (a phased-out boss and an off-stage Meta Knight included).
        if (entityHidden(d, &m))
            continue;
        if (inSmokeCloud(d, m.row, m.col))
            continue; // hidden inside the player's own smoke cloud -- unseen, untargetable
        if (!(d.fullMapLit || d.player->visible[m.row][m.col].hardness == LIT_HARDNESS))
        {
            // Batch 86 (owner: "a kobold shooter could shoot me when I couldn't shoot them").
            // BASE_VISION lights only 3 tiles, but an ARCHER reaches 6 -- so an aware shooter
            // could rake the player from outside their own lit radius with no way to answer.
            // An AWARE monster within our OWN ranged reach WITH a clear line of sight is now
            // targetable even unlit: if it can draw a bead on us out there, we can loose back
            // at its muzzle-flash. (Melee/inspect picks -- rangedFilter false -- stay lit-only.)
            bool answerableShooter = !litOnly && rangedFilter && m.aware
                && max(abs(m.row - d.player->row), abs(m.col - d.player->col)) <= rangeCap
                && clearLineOfSight(d, d.player->row, d.player->col, m.row, m.col);
            if (!answerableShooter)
                continue;
        }
        targets[nT++] = &m;
    }
    if (nT == 0)
    {
        // Batch 70: an empty sky no longer refuses the shot -- ranged fire hands off to the
        // free-aim ray directly (that's its whole reason to exist: loosing lantern arrows
        // into the dark, using a bow that out-ranges the light).
        if (wantFreeAim)
        {
            *wantFreeAim = true;
            return NULL;
        }
        drawDungeon(d, 1);
        setMessage("no enemies in sight");
        return NULL;
    }
    // insertion-sort nearest-first
    for (int i = 1; i < nT; i++)
    {
        Monster *key = targets[i];
        int kd = distToPlayer2(key, d), j = i - 1;
        while (j >= 0 && distToPlayer2(targets[j], d) > kd)
        {
            targets[j + 1] = targets[j];
            j--;
        }
        targets[j + 1] = key;
    }
    int cur = 0;
    for (;;)
    {
        drawDungeon(d, 1);
        move(MESSAGE_ROW, 0);
        printw("%s", prompt);
        Monster *t = targets[cur];
        // A ranged pick past the weapon's reach (or behind rock) is flagged in-line...
        bool tooFar = false, blocked = false;
        if (rangedFilter)
        {
            int cheb = max(abs(t->row - d.player->row), abs(t->col - d.player->col));
            tooFar = cheb > rangeCap;
            blocked = !tooFar
                      && !clearLineOfSight(d, d.player->row, d.player->col, t->row, t->col);
        }
        bool inRange = !tooFar && !blocked;
        move(STATUS_ROW, 0);
        clrtoeol();
        printw("target [%d/%d]: %s  (HP %s)  -- directional keys cycle, '%c' confirms, 'q' cancels%s",
               cur + 1, nT, cleanName(t->name).c_str(), monsterHpStr(d, t).c_str(), confirmKey,
               wantFreeAim ? ", 'f' free-aims" : "");
        if (!inRange)
        {
            attron(COLOR_PAIR(COLOR_RED));
            printw(tooFar ? "  [OUT OF RANGE]" : "  [NO CLEAR SHOT]");
            attroff(COLOR_PAIR(COLOR_RED));
        }
        move(t->row, t->col);
        if (!inRange) attron(COLOR_PAIR(COLOR_RED));
        printw("*");
        if (!inRange) attroff(COLOR_PAIR(COLOR_RED));
        // b493 (owner round-37): a multi-cell bloon is ONE big mark -- stamp a '*' on every body
        // cell it fills, so ranged targeting and 'L' inspect show the whole blimp is the target.
        if (monsterIsBloon(*t))
        {
            if (!inRange) attron(COLOR_PAIR(COLOR_RED));
            for (int bi = 0; bi < t->bodyCt; bi++)
                if (d.fullMapLit || d.player->visible[t->bodyR[bi]][t->bodyC[bi]].hardness == LIT_HARDNESS)
                    mvaddch(t->bodyR[bi], t->bodyC[bi], '*');
            if (!inRange) attroff(COLOR_PAIR(COLOR_RED));
        }
        // b214 (owner): the Pixilated Crossbow's MULTISHOT shows its whole volley DURING
        // targeting -- the two side-lane marks wear blue asterisks beside the primary's.
        if (rangedFilter && inRange && d.player->pixiEnchant == 2
            && cleanName(d.player->equipment[RANGED_SLOT].name) == "Pixilated Crossbow")
        {
            Monster *side[2] = { NULL, NULL };
            pixiSideTargets(&d, t, side);
            attron(COLOR_PAIR(COLOR_BLUE) | A_REVERSE);
            for (int sdx = 0; sdx < 2; sdx++)
            {
                if (side[sdx])
                {
                    mvaddch(side[sdx]->row, side[sdx]->col, '*');
                }
            }
            attroff(COLOR_PAIR(COLOR_BLUE) | A_REVERSE);
        }
        // b223 (owner): PIERCING IV shows every body the lane will punch through -- each one
        // behind the mark wears a blue asterisk during targeting, like the multishot's marks.
        if (rangedFilter && inRange && d.player->pixiEnchant == 1
            && cleanName(d.player->equipment[RANGED_SLOT].name) == "Pixilated Crossbow")
        {
            Monster *pierced[PIXI_PIERCE_BODIES];
            int np = pixiPierceTargets(&d, t, pierced, PIXI_PIERCE_BODIES - 1);
            attron(COLOR_PAIR(COLOR_BLUE) | A_REVERSE);
            for (int pdx = 0; pdx < np; pdx++)
            {
                mvaddch(pierced[pdx]->row, pierced[pdx]->col, '*');
            }
            attroff(COLOR_PAIR(COLOR_BLUE) | A_REVERSE);
        }
        refresh();
        int input = normalizeDirKey(gameGetch()); // b793: arrows steer the picker too
        if (input == 'q' || input == '-')
        {
            drawDungeon(d, 1);
            return NULL;
        }
        if (wantFreeAim && input == 'f')
        {
            // Hand the shot to the free-aim ray (batch 70) -- fire past, around, or away
            // from the listed targets instead of at one of them.
            *wantFreeAim = true;
            drawDungeon(d, 1);
            return NULL;
        }
        if (input == confirmKey)
        {
            // ...and refuses the shot outright: no ammo spent, no turn lost, just the reason.
            if (!inRange)
            {
                drawDungeon(d, 1);
                if (tooFar)
                    setMessageColor(COLOR_YELLOW, "enemy is out of range! your %s reaches %d tiles.",
                                    cleanName(d.player->equipment[RANGED_SLOT].name).c_str(), rangeCap);
                else
                    setMessageColor(COLOR_YELLOW, "no clear shot -- rock blocks the line to %s!",
                                    cleanName(t->name).c_str());
                return NULL;
            }
            drawDungeon(d, 1);
            return targets[cur];
        }
        int dRow = 0, dCol = 0;
        if (keyToDelta(input, &dRow, &dCol))
        {
            if (dRow < 0 || (dRow == 0 && dCol < 0))
                cur = (cur - 1 + nT) % nT; // up / left
            else
                cur = (cur + 1) % nT; // down / right
        }
    }
}

// b807 (owner round-78 #1: "player should also be able to inspect items on the ground"). The
// list the floor picker cycles, and the ONE rule for what belongs on it: exactly the tiles the
// map is drawing an item glyph on this frame. That rule does the work three filters would
// otherwise argue over -- remembered fog paints no item (Render.cpp draws the remembered
// TERRAIN only), an entity's glyph covers whatever lies beneath it, and the '@' covers the
// player's own tile, which the 'i' panel lists as UNDERFOOT anyway. A disguised mimic's bait is
// a real Item on a cell with no entity on the grid (Guardians.cpp), so it stays on the list and
// reads as the genuine find it is pretending to be.
int floorItemsInSight(const Dungeon &d, FloorPick *out, int cap)
{
    int n = 0;
    for (int r = 1; r <= MAX_USE_ROW; r++)
    {
        for (int c = 1; c <= MAX_USE_COL; c++)
        {
            Item *it = d.map[r][c].item;
            if (!it || d.map[r][c].entity)
            {
                continue;
            }
            if (r == d.player->row && c == d.player->col)
            {
                continue; // underfoot: the panel's own entry, and the '@' hides the glyph
            }
            if (!(d.fullMapLit || d.player->visible[r][c].hardness == LIT_HARDNESS))
            {
                continue;
            }
            if (out && n < cap)
            {
                out[n].it = it;
                out[n].row = r;
                out[n].col = c;
            }
            if (!out || n < cap)
            {
                n++;
            }
        }
    }
    if (out)
    {
        // nearest-first, like selectTarget's cycle order
        for (int i = 1; i < n; i++)
        {
            FloorPick key = out[i];
            int kd = max(abs(key.row - d.player->row), abs(key.col - d.player->col)), j = i - 1;
            while (j >= 0
                   && max(abs(out[j].row - d.player->row), abs(out[j].col - d.player->col)) > kd)
            {
                out[j + 1] = out[j];
                j--;
            }
            out[j + 1] = key;
        }
    }
    return n;
}

// b807: underfoot or ADJACENT, the player can crouch over a thing and read it whole. Further off
// they know it only if they have handled that template before (PC::tplSeen -- b784's SEEN ledger,
// the same memory Henrick's counter asks) -- except an ARTIFACT, which the game announces by name
// the moment it drops, so one is never a mystery at any range.
bool groundItemKnown(const Dungeon &d, const Item &it, int row, int col)
{
    if (it.isArtifact)
    {
        return true;
    }
    if (max(abs(row - d.player->row), abs(col - d.player->col)) <= 1)
    {
        return true;
    }
    return templateSeen(&d, it);
}

Item *selectFloorItem(Dungeon &d, int *outRow, int *outCol)
{
    FloorPick picks[FLOOR_PICK_MAX];
    int nP = floorItemsInSight(d, picks, FLOOR_PICK_MAX);
    if (nP == 0)
    {
        drawDungeon(d, 1);
        setMessage("nothing lies in sight.");
        return NULL;
    }
    int cur = 0;
    for (;;)
    {
        drawDungeon(d, 1);
        move(MESSAGE_ROW, 0);
        clrtoeol();
        printw("look at what on the floor? -- directional keys cycle, 'i' reads it, 'q' cancels");
        FloorPick &p = picks[cur];
        bool known = groundItemKnown(d, *p.it, p.row, p.col);
        move(STATUS_ROW, 0);
        clrtoeol();
        // b734: an unknown find is named by its CLASS and nothing more -- the page that follows
        // is the only place its power is spoken of, and then only as an impression.
        int paces = max(abs(p.row - d.player->row), abs(p.col - d.player->col));
        printw("[%d/%d]: %s  (%d pace%s away)", cur + 1, nP,
               known ? cleanName(p.it->name).c_str() : typeToString(p.it->type).c_str(),
               paces, paces == 1 ? "" : "s");
        int mark = COLOR_PAIR(COLOR_YELLOW) | A_BOLD | A_REVERSE;
        attron(mark);
        mvprintw(p.row, p.col, "*");
        attroff(mark);
        refresh();
        int input = normalizeDirKey(gameGetch());
        if (input == 'q' || input == '-' || input == ESC_KEY)
        {
            drawDungeon(d, 1);
            return NULL;
        }
        if (input == 'i' || input == 'I' || isYesKey(input))
        {
            drawDungeon(d, 1);
            if (outRow)
            {
                *outRow = p.row;
            }
            if (outCol)
            {
                *outCol = p.col;
            }
            return p.it;
        }
        int dRow = 0, dCol = 0;
        if (keyToDelta(input, &dRow, &dCol))
        {
            if (dRow < 0 || (dRow == 0 && dCol < 0))
            {
                cur = (cur - 1 + nP) % nP; // up / left
            }
            else
            {
                cur = (cur + 1) % nP; // down / right
            }
        }
    }
}

// Targetless ranged fire (batch 70; reworked batch 108, owner: "free aim should use more
// sophisticated raycasting (bresenham, or something similar) to make the user able to
// shoot at all places in sight"): the 8-bearing compass swing is gone. The numpad walks a
// CROSSHAIR to any tile within the bow's range and a true Bresenham ray is previewed live
// from the archer to it. The preview shows the PHYSICS honestly but keeps the fog honest
// too: rock stops the ray, a VISIBLE body caps it (drawn red -- that's what would take
// the shot), and anything the player can't see is sailed straight over... but at loose
// time the TRUE first live body on the lane eats the arrow, seen or not. Shooting into
// darkness is exactly the gamble it looks like. A lane with no body lands the shot AT the
// crosshair (lantern arrows aim at a TILE now, not a compass point). The crosshair offset
// is remembered for the next free shot.
// b458 (owner round-35): "make the player unable to free-aim past the first layer of wall
// visible to them." Walk the Bresenham lane player->(tr,tc); a wall the player can SEE
// (map is rock AND visible[][] is not UNSEEN -- lit or remembered) strictly before the
// target blocks the aim there. Firing blind into the DARK past unexplored rock is still the
// gamble it always was -- only KNOWN walls stop the crosshair (and a wall AT the crosshair
// is allowed, so a harpoon can still be aimed at a rock face to haul to it).
static bool freeAimLaneClear(Dungeon *d, int tr, int tc)
{
    // b613 (owner round-49 #3: "harpoon arrows do not allow the player to select some stone
    // tiles they should be able to shoot to"): a crosshair sitting ON a wall is aiming AT the
    // face, never PAST it -- so it is ALWAYS fair (a harpoon hauls to it; any other shot just
    // lands short at the first wall). The old check walked the Bresenham lane and refused a
    // wall crosshair whenever the lane clipped an ADJACENT wall cell of the same face first,
    // which put much of a plainly-visible wall out of reach. b458's rule only ever meant to
    // stop free-aiming at a FLOOR tile behind a visible wall -- which the loop below still does.
    if (d->map[tr][tc].hardness != 0)
        return true;
    PC *pc = d->player;
    int y = pc->row, x = pc->col;
    int dx = abs(tc - x), sx = x < tc ? 1 : -1;
    int dy = -abs(tr - y), sy = y < tr ? 1 : -1;
    int err = dx + dy;
    while (!(y == tr && x == tc))
    {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (y < 1 || y > MAX_USE_ROW || x < 1 || x > MAX_USE_COL)
            return false;
        if (y == tr && x == tc)
            break; // reached a FLOOR crosshair
        if (d->map[y][x].hardness != 0 && pc->visible[y][x].hardness != UNSEEN_HARDNESS)
            return false; // a wall the player can see, strictly before a floor crosshair
    }
    return true;
}

bool freeAimRay(Dungeon *d, Monster **victim, int *landR, int *landC, bool *hitWall)
{
    static int memDr = 4, memDc = 0; // last aim, as an offset from the archer (start: S)
    PC *pc = d->player;
    int range = rangedMaxDist(pc);
    *victim = NULL;
    *landR = *landC = -1;
    if (hitWall)
        *hitWall = false; // b420: set below if the committed lane dies on rock
    g_freeAimDuckedAlly = false; // b306: set below if the lane passes over the partner
    int xr = pc->row + clamp(memDr, -range, range); // the crosshair, clamped into range
    int xc = pc->col + clamp(memDc, -range, range);
    xr = clamp(xr, 1, MAX_USE_ROW);
    xc = clamp(xc, 1, MAX_USE_COL);
    if (xr == pc->row && xc == pc->col)
        xr = min(pc->row + 1, MAX_USE_ROW); // never aim at your own feet
    // b458: the remembered aim may point past a wall now in view -- pull the crosshair in
    // along its lane until it no longer sits beyond a visible wall.
    while (!freeAimLaneClear(d, xr, xc) && !(xr == pc->row && xc == pc->col))
    {
        xr -= (xr > pc->row) - (xr < pc->row);
        xc -= (xc > pc->col) - (xc < pc->col);
    }
    for (;;)
    {
        drawDungeon(*d, 1);
        move(MESSAGE_ROW, 0);
        printw("free aim - numpad walks the crosshair, 'r' looses the shot, 'q' cancels");
        // The live Bresenham preview: player -> crosshair, stopped by rock or the first
        // visible body on the lane (the dark stays a gamble, exactly as before).
        attron(COLOR_PAIR(COLOR_RED));
        {
            int y = pc->row, x = pc->col;
            int dx = abs(xc - x), sx = x < xc ? 1 : -1;
            int dy = -abs(xr - y), sy = y < xr ? 1 : -1;
            int err = dx + dy;
            while (!(y == xr && x == xc))
            {
                int e2 = 2 * err;
                if (e2 >= dy) { err += dy; x += sx; }
                if (e2 <= dx) { err += dx; y += sy; }
                if (y < 1 || y > MAX_USE_ROW || x < 1 || x > MAX_USE_COL)
                    break;
                if (d->map[y][x].hardness != 0)
                    break; // stone stops steel
                Entity *e = d->map[y][x].entity;
                if (e && e != (Entity *)pc && !e->dead && !((Monster *)e)->friendly
                    && (d->fullMapLit || pc->visible[y][x].hardness == LIT_HARDNESS))
                {
                    mvaddch(y, x, ((Monster *)e)->symbol); // the body that would take it
                    break;
                }
                mvaddch(y, x, '*');
            }
        }
        attroff(COLOR_PAIR(COLOR_RED));
        // b498 (owner round-37): a multishot Pixilated Crossbow previews where its two side-bolts
        // would land for THIS crosshair -- the narrower free-aim fan, shown live as blue asterisks.
        if (cleanName(pc->equipment[RANGED_SLOT].name) == "Pixilated Crossbow" && pc->pixiEnchant == 2)
        {
            Monster *fside[2]; int flR[2], flC[2];
            pixiSideTargetsAt(d, xr, xc, PIXI_MULTI_FREEAIM_ANGLE_DEG, NULL, fside, flR, flC);
            attron(COLOR_PAIR(COLOR_BLUE) | A_REVERSE);
            for (int s = 0; s < 2; s++)
                if ((flR[s] != pc->row || flC[s] != pc->col)
                    && (d->fullMapLit || pc->visible[flR[s]][flC[s]].hardness == LIT_HARDNESS))
                    mvaddch(flR[s], flC[s], '*');
            attroff(COLOR_PAIR(COLOR_BLUE) | A_REVERSE);
        }
        // The crosshair itself always shows, even past where the ray dies -- the preview
        // ending short of it IS the message that the aim point can't be reached.
        attron(COLOR_PAIR(COLOR_RED) | A_REVERSE);
        mvaddch(xr, xc, 'X');
        attroff(COLOR_PAIR(COLOR_RED) | A_REVERSE);
        refresh();
        int input = normalizeDirKey(gameGetch()); // b793: arrows walk the crosshair too
        if (input == 'q' || input == '-' || input == ESC_KEY)
        {
            drawDungeon(*d, 1);
            return false;
        }
        int mdr = 0, mdc = 0;
        if (keyToDelta(input, &mdr, &mdc))
        {
            int nr = clamp(xr + mdr, max(1, pc->row - range), min(MAX_USE_ROW, pc->row + range));
            int nc = clamp(xc + mdc, max(1, pc->col - range), min(MAX_USE_COL, pc->col + range));
            // b458: the crosshair may not step BEYOND a wall the player can see (the dark is
            // still fair game). A move whose lane clears a known wall is refused (stays put).
            if ((nr != pc->row || nc != pc->col) && freeAimLaneClear(d, nr, nc))
            { // the one cell the crosshair may never rest on is the archer's own
                xr = nr;
                xc = nc;
            }
        }
        else if (input == 'r')
        {
            memDr = xr - pc->row; // remember the aim for the next free shot
            memDc = xc - pc->col;
            // Commit: walk the same lane for real. First live body -- lit or lurking in
            // the dark -- takes the shot; otherwise it lands on the last clear tile,
            // stopping AT the crosshair if the whole lane is open.
            int y = pc->row, x = pc->col;
            int dx = abs(xc - x), sx = x < xc ? 1 : -1;
            int dy = -abs(xr - y), sy = y < xr ? 1 : -1;
            int err = dx + dy;
            bool duckedAlly = false; // b306
            while (!(y == xr && x == xc))
            {
                int e2 = 2 * err;
                if (e2 >= dy) { err += dy; x += sx; }
                if (e2 <= dx) { err += dx; y += sy; }
                if (y < 1 || y > MAX_USE_ROW || x < 1 || x > MAX_USE_COL)
                    break;
                if (d->map[y][x].hardness != 0)
                {
                    if (hitWall)
                        *hitWall = true; // the lane died on rock (b420: a harpoon can bite it)
                    break;
                }
                *landR = y;
                *landC = x;
                Entity *e = d->map[y][x].entity;
                if (e && e != (Entity *)pc && !e->dead)
                {
                    // b306 (owner): Partner Pikachu ducks his trainer's shots -- the preview
                    // ray already skipped him, but the committed lane used to STOP on him and
                    // hand him the arrow (breaking him). Pass over him and keep hunting the lane.
                    if (((Monster *)e)->friendly)
                    {
                        duckedAlly = true;
                        continue;
                    }
                    *victim = (Monster *)e;
                    break;
                }
            }
            // "you call out your shot" only when the partner was the ONLY thing the lane would
            // have hit (no enemy behind him took it) -- i.e. the shot really was aimed at him.
            g_freeAimDuckedAlly = duckedAlly && *victim == NULL;
            drawDungeon(*d, 1);
            return true;
        }
    }
}

// spoofed takePlayerInput for teleportation purposes because I suck at abstraction.
// Takes the dungeon by const& -- it only reads the map to draw and validate the
// cursor; the chosen cell is returned and the actual move is applied by the caller.
Cell teleport(const Dungeon &d)
{
    Cell ret = init_cell(d.player->row, d.player->col, '*', 0, d.player);
    drawDungeon(d, 0);
    printw("teleport mode - input 'q' to cancel and 'g' to teleport to the desired location");
    refresh();
    for (char input = (char) normalizeDirKey(gameGetch());;
         input = (char) normalizeDirKey(gameGetch())) // b793: arrows here too
    {
        int dRow = 0, dCol = 0;
        if (keyToDelta(input, &dRow, &dCol))
        {
            ret.row += dRow;
            ret.col += dCol;
        }
        else if (input == 'q' || input == '-')
        {
            drawDungeon(d, 1);
            return init_cell(INVALID_COORD, INVALID_COORD, 'X', -1, NULL);
        }
        else if (input == 'g')
        {
            if (ret.row >= 1 && ret.row <= MAX_USE_ROW && ret.col >= 1 && ret.col <= MAX_USE_COL)
            {
                return ret;
            }
            else
            {
                move(MESSAGE_ROW, 0);
                clrtobot();
                printw("location invalid");
                refresh();
            }
        }
        else if (input == 'r')
        {
            ret.row = generateValue(1, MAX_USE_ROW);
            ret.col = generateValue(1, MAX_USE_COL);
            while (!nonTunnelingLocValid(ret.row, ret.col, d))
            {
                ret.row = generateValue(1, MAX_USE_ROW);
                ret.col = generateValue(1, MAX_USE_COL);
            }
            return ret;
        }
        else
        {
            move(MESSAGE_ROW, 0);
            clrtobot();
            printw("invalid key entered: %c", input);
            refresh();
            continue;
        }
        drawDungeon(d, 0);
        move(ret.row, ret.col);
        printw("*");
        move(MESSAGE_ROW, 0);
        printw("teleport mode - input 'q' to cancel and 'g' to teleport to the desired location");
        refresh();
    }
}

// Forward declarations for combat helpers defined further below (the airborne strike
// resolves like an ordinary melee blow, so it shares their machinery).
void flagDamageFlash(Entity *e);
int applyMaskSneak(Dungeon *d, Monster *target, int dmg);
int applyPlayerAttackMods(Dungeon *d, Monster *target, int dmg, int extraCritPct, bool ranged);
void announceSneakStrike();
void bossCounterstrike(Dungeon *d, Monster *target, int playerDmg);

// THE STAGGER (b621, owner round-50 #2). One meaning, one implementation: a staggered foe's
// next `turns` actions run at HALF PACE (Monster::slowTurns, the counter Mike Tyson's Gloves
// already drove -- the turn loop halves monSpeed while it runs). It never costs the foe a
// whole action; that is a STUN (frozen / chargeStunned), and those are named "stun" now.
// Sources stack by taking the longer of the two, so a fresh stagger always refreshes.
void staggerMonster(Monster *m, int turns, const char *source)
{
    if (!m || m->dead || turns <= 0)
    {
        return;
    }
    if (mkShrugsOffTempo(m))
    {
        return; // b645: nothing slows Meta Knight
    }
    m->slowTurns = max(m->slowTurns, turns);
    debugLogEvent("STAGGER %s reels at half pace for %d action%s (%s)",
                  cleanName(m->name).c_str(), turns, turns == 1 ? "" : "s", source ? source : "?");
}

// b811 (owner round-79 #3: "captain america's shield attack should still count as a sneakstrike
// if used while invisible/majora's mask"). WOULD this blow on this body be a sneakstrike? The
// question was asked inline in rollMonsterDodge and answered a second time, differently, inside
// applyMaskSneak -- and the thrown disc, which funnels through NEITHER (capStrike rolls its own
// dodge and rolls flat damage), asked it nowhere at all. One predicate now, so a new attack path
// can only be right or obviously wrong. The three roads: the hidden dagger's forced opener, the
// reaper's shroud, and an unaware body under a masked or airborne striker.
// b835 (owner round-81 #2: "attacks still do sneakstrike crit when reaper's shroud is active
// against witch-king shades and witch-king himself even though they should be 'seeing through the
// shroud'"): b676 let the Witch-King and his thralls keep their fix through the shroud, and it
// said so on screen, but this road never asked. A body that SEES you is not ambushed by the cloth
// that failed to hide you -- the shroud's road is closed on it, and it fights you as it would
// without the shroud. (Striking still breaks the veil: applyMaskSneak clears it for any blow.)
bool playerSneakOn(const Dungeon &d, const Monster *m)
{
    if (!m || !d.player) { return false; }
    const PC &pc = *d.player;
    return g_forceSneakBlow
        || (pc.reaperTurns > 0 && !monsterPiercesShroud(*m, d)) // b564 (#27): the shroud's ambush
        || ((playerMaskInvisible(pc) || pc.flying > 0) && !m->aware);
}

// THE dodge roll for every player attack on a monster. (b621: the miss-streak whiff
// protection is GONE -- the owner called it a relic of an earlier development stage. A dodge
// buys the foe nothing toward the next swing; accuracy vs evasion is the whole contest.)
// extraDodge carries situational penalties (airborne aim).
bool rollMonsterDodge(Monster *m, const Dungeon &d, int extraDodge, bool meleeSwing, bool ranged)
{
    const PC &pc = *d.player;
    if (m->pinned)
    { // a mimic caught mid-pounce by the player's inspection: the readied blow can't miss
        return false;
    }
    // b376 (owner): the evade-counter is PERFECT ACCURACY now -- the foe is mid-recovery
    // from its own whiff, and the player's read of that lunge cannot be slipped. No
    // telepath exemption: this is footing, not intent (unlike the sneak below).
    if (monsterCannotEvade(pc, m)) // b628: the counter's read -- or the net's cords
    {
        return false;
    }
    // b778 (owner round-72 #4): "have moonsteel sword also bypass accuracy check with no light".
    // The unlit blade already aimed for you (b746's MOONSTEEL_DARK_ACC); now the unlit SWING simply
    // cannot be slipped -- the blade knows where the body is, so there is nothing for the body to
    // read. Deliberately NOT folded into monsterCannotEvade: that predicate is also the answer at
    // the flat projectile-read sites, which are all ranged, and this blade's promise stops at the
    // sword arm. Placed with the other early-outs, ahead of the accuracy-vs-evasion contest it
    // replaces, so nothing downstream has to know a contest was skipped.
    if (!ranged && moonsteelUnlit(pc))
    {
        g_lastMonsterDodgePct = 0;
        return false;
    }
    // b358 (owner): a TRUE sneakstrike cannot be slipped -- the victim never saw the blade
    // coming. Same qualification as applyMaskSneak's bonus: the mask's or the sky's ambush
    // on an unaware foe, or the hidden dagger's forced opener (g_forceSneakBlow, armed
    // before this roll and consumed later by applyMaskSneak). The TELEPATH is the one
    // exception -- it reads the intent, not the arc: it rolls as ever, and a successful
    // slip is named below so the miss doesn't read as a bug.
    bool sneak = playerSneakOn(d, m); // b811: the one predicate, shared with the thrown disc
    if (sneak && !(m->traits & TELEPATHY))
    {
        return false;
    }
    // b455 (owner round-34): a foe that hasn't NOTICED you can't dodge a blow it never saw --
    // unless it's a REFLEX/ASSASSIN killer whose reflexes answer on their own. So a strike on an
    // unaware ordinary foe lands true (the opener is reliable); the contest of accuracy vs evasion
    // is the SUSTAINED fight against an alert, nimble enemy.
    if (!m->aware && !(m->traits & (REFLEX | ASSASSIN)))
    {
        g_lastMonsterDodgePct = 0;
        return false;
    }
    int pct = clamp(monsterDodgePct(*m, pc, ranged, true) + extraDodge, 0, 95); // b622: rolled fresh
    g_lastMonsterDodgePct = pct; // b456: exposed so a landed blow can flavour "caught mid-dodge"
    // b371: a full-weight two-handed swing is too heavy to slip aside -- the GUARD-CRUSHER
    // class identity cuts the target's dodge (was the obsidian greatsword's personal true
    // edge). Never applies to a ranged shot.
    if (meleeSwing && itemGuardCrusher(pc.equipment[WEAPON_SLOT]))
        pct = pct * TWOHAND_DODGE_CUT_PCT / 100;
    if (generateValue(0, 99) < pct)
    {
        // The Sensei's Wraps (batch 109): a MISS -- and only a miss -- breaks the combo.
        // This is THE dodge roll for player attacks, so the reset lives here (the flat
        // projectile-reads in the 'r' path mirror it); the const_cast is contained.
        if (pc.comboHits > 0 && playerHasEquipped(pc, "The Sensei's Wraps"))
        {
            const_cast<PC &>(pc).comboHits = 0;
            sameTurnGate();
            setMessage("your combo breaks!");
        }
        if (sneak)
        { // b358: only a telepath ever slips a sneakstrike -- say how it managed
            sameTurnGate();
            setMessageColor(COLOR_CYAN, "%s read your blow with its telepathy!",
                            cleanName(m->name).c_str());
        }
        return true;
    }
    return false;
}

// Shield-bubble armor (batch 109, owner spec -- SSBU; TOGGLE rework batch 111): the
// bubble eats attack damage FIRST -- but only while RAISED ('a' toggles it). Draining it
// POPS it: stars, SHIELD_BUBBLE_STUN lost actions, any braced off-hand shield clatters
// down with it, and a full reboot (lowered) when the stun lifts. A hit it catches without
// popping locks it up BUBBLE_STUNLOCK_PCT% of the time (shieldstun -- the next toggle-off
// is refused). Returns the damage that gets through. Every call marks the calm clock
// (the lowered bubble's regen waits SHIELD_BUBBLE_CALM quiet actions).
int bubbleAbsorb(Dungeon *d, int damage, Monster *from)
{
    PC *pc = d->player;
    pc->bubbleCalm = 0; // a hit is a hit, absorbed or not: the regen clock restarts
    if (damage <= 0 || pc->bubbleDown > 0 || pc->bubbleHP <= 0 || !pc->bubbleUp
        || !playerHasEquipped(*pc, "Shield-bubble armor"))
        return damage;
    int incoming = damage; // batch 162 (owner): report the enemy's full blow in the drink line
    pc->bubbleStruck = 1;  // owner: a struck turn skips the raised bubble's held-decay (TurnHandler tick)
                           // -- and b752's PARRY WINDOW: this is the beat a well-timed drop answers
    int ate = min(pc->bubbleHP, damage);
    pc->bubbleHP -= ate;
    damage -= ate;
    if (pc->bubbleHP == 0)
    {
        pc->bubbleDown = SHIELD_BUBBLE_STUN;
        pc->stunned = SHIELD_BUBBLE_STUN;
        pc->bubbleUp = 0;
        pc->bubbleLock = 0;
        playSound(SFX_SHIELDBREAK);
        // Batch 111 (owner): the burst throws the whole guard wide -- a braced off-hand
        // shield drops with the bubble, so the pop leaves you genuinely open.
        if (pc->blocking)
        {
            pc->blocking = 0;
            pc->blockDirR = pc->blockDirC = 0;
            recomputePlayerSpeed(pc);
        }
        drawDungeon(*d, 1);
        sameTurnGate();
        setMessageColor(COLOR_RED, "Your shield-bubble broke! You see stars around your head...");
        debugLogEvent("BUBBLE popped (ate %d) -- stunned %d, guard down", ate, SHIELD_BUBBLE_STUN);
    }
    else
    {
        // b752: what the film just spent, and on whom -- a parry on the next action refunds exactly
        // this and staggers exactly them. Accumulates within one window: two blows caught before the
        // player acts are one parry's worth. A blow with no monster behind it (a hazard, a field)
        // still refunds; there is simply nobody to stagger.
        pc->bubbleParryDmg += ate;
        if (from) { pc->bubbleParryFoe = from; }
        if (generateValue(0, 99) < BUBBLE_STUNLOCK_PCT)
            pc->bubbleLock = 1; // shieldstun: the drop is refused AND no attack comes out (b752)
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "your shield-bubble shudders and drinks the %d-damage blow%s (%d/%d)",
                        incoming, damage > 0 ? " -- some gets through!" : ".", pc->bubbleHP, SHIELD_BUBBLE_MAX);
        debugLogEvent("BUBBLE ate %d (%d/%d left, %d through, lock %d)", ate, pc->bubbleHP,
                      SHIELD_BUBBLE_MAX, damage, pc->bubbleLock);
    }
    return damage;
}

// Nell's CO Charm (batch 109): damage TAKEN charges the meter too -- every
// CO_HP_PCT_PER_POINT% of max HP absorbed is a point. Called after the player's HP
// actually drops (melee + archer paths); never charges mid-power.
void coTrackDamage(Dungeon *d, int damage)
{
    PC *pc = d->player;
    maybeFrozenHeart(d, damage); // b595/b615: the jar's HP<=FROZEN_HEART_HP_FLOOR once-per-floor auto-save
                                 // (the per-foe cumulative >20 trip lives in maybeFrozenHeartCumulative)
    if (damage <= 0 || pc->coActive > 0 || pc->coPoints >= CO_POINTS_MAX
        || !playerHasEquipped(*pc, "Nell's CO Charm"))
        return;
    pc->coDmgBank += damage;
    int chunk = CO_HP_PER_POINT; // b243 (owner): a flat 10 -- the meter no longer slows as maxHP grows
    while (pc->coDmgBank >= chunk && pc->coPoints < CO_POINTS_MAX)
    {
        pc->coDmgBank -= chunk;
        if (++pc->coPoints == CO_POINTS_MAX)
        {
            pc->coDmgBank = 0;
            d->coReady = true;
        }
    }
}

// The one-blow line Kirby's Tablecloth reads (batch 109): the player's CURRENT melee
// damage as an expected value -- the same arithmetic the sidebar's Melee readout shows
// (fists + worn gear minus bow/off-hand, plus the static percentage boosts).
int expectedMeleeDamage(const PC *pc)
{
    int melee = pc->damage.avg() + pc->permaDamage;
    for (int i = 0; i < EQUIP_SLOTS; i++)
    {
        if (pc->equipment[i].type == NONE || i == BELT_SLOT)
            continue;
        if (i == RANGED_SLOT || i == OFFHAND_SLOT)
            continue;
        melee += pc->equipment[i].damage.avg();
    }
    if (pc->kappalaTurns > 0)
        melee += melee * (KAPPALA_MELEE_PCT * pc->kappalaStacks) / 100;
    if (playerHasEquipped(*pc, "Kirby's Tablecloth"))
    {
        if (pc->capeBuff == CAPE_DMG)   melee += capeAmp(*pc, CAPE_DMG_BONUS);
        if (pc->capeBuff == CAPE_BRUTE) melee += melee * capeAmp(*pc, CAPE_BRUTE_PCT) / 100;
    }
    // b577 (owner round-45 #7): the skirmisher's greaves' MOMENTUM damage (matches calculateDamageToMonster).
    if (pc->skirmishStacks > 0 && playerHasEquipped(*pc, "Skirmisher's greaves"))
        melee += SKIRMISH_DMG_PER * pc->skirmishStacks;
    if (pc->coActive > 0)
        melee += melee * CO_POWER_PCT / 100;
    return melee;
}

// ---- Batch 113 (owner spec): named guardians -------------------------------------------
// True while Sturm stands (alive, this floor): his black-hole banner makes every other
// monster fight smarter and harder, and shed a fifth of the player's blows.
bool sturmStands(const Dungeon &d)
{
    // Batch 156: the black-hole banner's damage aura goes live with the RUSH, not at spawn --
    // once Sturm has opened (guardState>0, set by his first barrage) or been seen (guardHintShown),
    // matching the INT grant so "the dark aura" and the +damage begin together on first blood.
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && d.monsters[i].artifactKind == AK_STURM
            && (d.monsters[i].guardState > 0 || d.monsters[i].guardHintShown))
            return true;
    return false;
}

// b733 (owner round-63 #10): the COUCHED LANCE, half one. Is the weapon in hand a real polearm
// -- long enough to tuck under an arm and run behind? Only these two are; a greatsword sweeps
// and the Soulsword waves, but neither is couched. (Kept beside chargeAimedAlong so the two
// halves of the test read together; both are used by the melee thrust in TurnHandler.)
bool chargeCouchedWeapon(const PC *pc)
{
    if (!pc) { return false; }
    std::string n = cleanName(pc->equipment[WEAPON_SLOT].name);
    return n == "Skewering war pike" || n == "Halberd";
}

// b733, half two: is a coconut charge up AND aimed along this bearing? Same alignment rule
// applyPlayerAttackMods uses to SPEND the charge, asked as a question -- so the lane can be
// lengthened and recoloured BEFORE the first blow resolves and zeroes chargeSteps.
bool chargeAimedAlong(const PC *pc, int dr, int dc)
{
    if (!pc || pc->chargeSteps < CHARGE_MIN_STEPS) { return false; }
    if (!playerHasEquipped(*pc, "Coconut halves")) { return false; }
    int sdr = (dr > 0) - (dr < 0), sdc = (dc > 0) - (dc < 0);
    return sdr == pc->chargeDr && sdc == pc->chargeDc;
}

// b725 (owner round-63 #2): "the 'b' block overhead should ONLY work on sturm's floor (it's
// special for his event gimmick)". sturmStands() above is the DAMAGE-AURA test -- it waits for
// him to open or be seen -- which is the wrong gate for a defensive stance the player wants up
// BEFORE the first barrage. This is the plain one: is the meteor-caller alive on this floor at
// all? Once he is down nothing drops rocks, so the brace has nothing to answer either way.
bool sturmOnFloor(const Dungeon &d)
{
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && d.monsters[i].artifactKind == AK_STURM)
            return true;
    return false;
}

// Gutsu's bump is a BURST of GUTSU_BURST_MIN..MAX swings, each rolled separately. Every
// landed swing feeds his running combo (+1, cap GUTSU_COMBO_CAP; each miss -1, floor 0
// -- guardState), and each swing's damage carries the CURRENT modifier, so the combo
// compounds mid-burst. Block cuts (jar once per burst), the bubble, the cloak's
// death-save and the meter charges all resolve per swing. The caller checks pc->HP
// afterwards -- a lethal flurry ends the run at the call site.
void gutsuBurst(Dungeon *d, Monster *mon)
{
    PC *pc = d->player;
    int swings = generateValue(GUTSU_BURST_MIN, GUTSU_BURST_MAX);
    int comboPre = mon->guardState;
    int hits = 0, total = 0, dodged = 0;
    bool jarred = false;
    for (int s = 0; s < swings && pc->HP > 0; s++)
    {
        bool inArc = attackerInBlockArc(*pc, mon->row, mon->col);
        int evaRoll = clamp(playerEvasionPct(*pc, mon->accuracy, inArc, true)
                                + duelistEvaBonus(*d), 0, 90); // b755: no library evasion step
        if (generateValue(0, 99) < evaRoll)
        {
            mon->guardState = max(0, mon->guardState - 1);
            dodged++; // b200 (owner): a slipped swing mid-flurry is NOT an opening --
                      // his other blades cover it; only a whole flurry of air primes below
            continue;
        }
        int dmg = calculateDamageToPlayer(*mon, *pc) + mon->guardState;
        if (inArc)
        {
            const Item &sh = pc->equipment[OFFHAND_SLOT];
            int cut = shieldBlockCut(sh, dmg, false, mon->isBoss); // b529: flat-or-percent
            if (cut > 0)
            {
                dmg -= cut; // b656: a caught blow buys the damage it eats and nothing else
                jarred = true;
            }
        }
        dmg = bubbleAbsorb(d, dmg);
        if (dmg >= pc->HP && pc->HP > 1 && !pc->cloakDeathSaveUsed
            && playerHasEquipped(*pc, "The Cloak of Levitation"))
        { // the once-per-game rescue answers a flurry too (no liftoff mid-burst)
            dmg = pc->HP - 1;
            pc->cloakDeathSaveUsed = true;
            sameTurnGate();
            setMessageColor(COLOR_GREEN, "The Cloak of Levitation snatches you from death -- 1 HP! (it can do this but once)");
            debugLogEvent("CLOAK death-save fired mid-Gutsu-burst");
        }
        if (dmg > 0)
        {
            pc->HP -= dmg;
            flagDamageFlash(pc);
            coTrackDamage(d, dmg);
        }
        hits++;
        total += dmg;
        mon->guardState = min(GUTSU_COMBO_CAP, mon->guardState + 1);
    }
    if (hits == 0 && dodged > 0)
    {
        primeEvadeCounter(pc, mon, 1); // batch 200 (owner): only an ENTIRELY whiffed flurry
                                       // leaves him open to the evade-counter
    }
    playSound(hits > 0 ? SFX_HURT : SFX_DODGE);
    drawDungeon(*d, 1);
    sameTurnGate();
    const char *dirWord = mon->guardState > comboPre ? "grows"
                        : mon->guardState < comboPre ? "falls" : "holds";
    if (hits > 0) // batch 200 (owner): say what MISSED too -- the flurry was unreadable
        setMessageColor(COLOR_RED, "Gutsu lands %d of %d swings for %d damage%s! His combo %s to +%d. (%d/%d HP)",
                        hits, swings, total,
                        dodged > 0 ? " (the rest slip wide)" : "", dirWord, mon->guardState,
                        pc->HP > 0 ? pc->HP : 0, pc->maxHP);
    else
        setMessageColor(COLOR_CYAN, "Gutsu's flurry cuts only air -- all %d swings miss! His combo %s to +%d.",
                        swings, dirWord, mon->guardState);
    debugLogEvent("GUARD Gutsu burst %d/%d hit for %d (combo %d -> %d) -> %d/%d HP",
                  hits, swings, total, comboPre, mon->guardState, pc->HP, pc->maxHP);
    if (pc->HP <= 0)
        return; // the caller shows the end screen
    if (pc->chugging > 0)
    {
        pc->chugging = 0;
        sameTurnGate();
        setMessageColor(COLOR_RED, "your chugging was interrupted...");
    }
}

// ---- Batch 114 (owner spec): Gary's Pokemon battle -------------------------------------
bool pokemonStands(const Dungeon &d, int kind)
{
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && d.monsters[i].artifactKind == kind)
            return true;
    return false;
}

// The champion phase: Gary simply cannot be hurt until both Pokemon have fainted.
bool garyUntouchable(const Monster &m)
{
    return m.artifactKind == AK_GARY && !m.dead && m.guardState < 3;
}

// b839 (owner round-81 #6: "make the gary 'undamagable' callout text fire after indirect damage
// like stormcaller longbow chain damage -- right now it appears to tell the user that they did
// chain damage when they really didn't"). The champion's blanket lived at the TOP of
// applyPlayerAttackMods, so every road that does not pass through there walked straight past
// it: the stormcaller's arc printed "lightning arcs 14 into Gary!" and took the HP (GARY_BEATEN_HP
// resets it when his phase ends -- which is why it looked like nothing happened -- and a big
// enough arc could have KILLED him mid-phase), and the Cap disc, Pikachu's discharge, the gloves'
// against-the-ropes rider, the Wicked beam and the super-evil soup did the same. Leo's off-stage
// immunity sat beside it on the same one road. ONE question now, asked by every road: true =
// this body takes nothing. `tell` is for the player's own ACTIONS (the callout, once per player
// action however many roads touch him); a PASSIVE tick that fires every action (the beam, the
// soup) skips him silently, the convention mines, spikes and the glaive halo already follow.
static int g_glanceToldTurn = -1;
bool championGlances(Dungeon *d, Monster *m, int dmg, const char *what, bool tell)
{
    bool gary = garyUntouchable(*m);
    if (!gary && !leoUntouchable(*d, *m))
    {
        return false;
    }
    if (tell && g_glanceToldTurn != d->totalPlayerTurns)
    {
        g_glanceToldTurn = d->totalPlayerTurns;
        sameTurnGate();
        if (gary)
        {
            setMessageColor(COLOR_YELLOW, "it glances off the Champion as if he weren't quite there -- beat his Pokemon first!");
        }
        else
        {
            setMessageColor(COLOR_YELLOW, "Leo won't trade a blow off his stage -- step into the arena to fight him!");
        }
    }
    debugLogEvent("GUARD %s shrugged off %d from %s (%s)", cleanName(m->name).c_str(), dmg, what,
                  gary ? "untouchable" : "off-stage, untouchable");
    return true;
}

// b449 (owner round-34): MkLeo is untouchable until the player takes his stage -- no chipping him
// from the doorway. The moment the player stands in his room the gate lifts and the duel is real
// (mirrors Gary's champion-phase immunity; here the trigger is "are you on the stage with him?").
bool leoUntouchable(const Dungeon &d, const Monster &m)
{
    return m.artifactKind == AK_LEO && !m.dead
        && roomIndexOf(d, d.player->row, d.player->col) != roomIndexOf(d, m.row, m.col);
}

// b452 (owner round-34): is the player standing on a live Leo's stage? (A spectator must not
// LUNGE onto the stage -- the razorfiend's REFLEX dash bypassed the arena no-enter rule.)
bool playerOnLeoStage(const Dungeon &d)
{
    for (int i = 0; i < d.numMons; i++)
    {
        const Monster &m = d.monsters[i];
        if (!m.dead && m.artifactKind == AK_LEO)
        {
            int lr = roomIndexOf(d, m.row, m.col);
            return lr >= 0 && lr == roomIndexOf(d, d.player->row, d.player->col);
        }
    }
    return false;
}

// b451 (owner round-34): the threshold of no return. Standing ONE tile off Leo's arena, a player
// who has NOT yet seen his fearsome banner (never laid eyes on him -- e.g. a dark stage) gets one
// heads-up with a keypress: entering seals them in (leoStageLocks). Re-armed when they back away,
// so returning warns again; skipped entirely if they saw Leo first (his banner already fired).
// Called pre-input, before the player commits their step.
void leoThresholdWarn(Dungeon &d)
{
    Monster *leo = NULL;
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && d.monsters[i].artifactKind == AK_LEO)
        {
            leo = &d.monsters[i];
            break;
        }
    if (!leo)
        return;
    int leoRoom = roomIndexOf(d, leo->row, leo->col);
    if (leoRoom < 0 || roomIndexOf(d, d.player->row, d.player->col) == leoRoom)
        return; // no stage, or the player is already on it (past the point of warning)
    bool atThreshold = false;
    for (int i = d.player->row - 1; i <= d.player->row + 1 && !atThreshold; i++)
        for (int j = d.player->col - 1; j <= d.player->col + 1 && !atThreshold; j++)
            if (i >= 1 && i <= MAX_USE_ROW && j >= 1 && j <= MAX_USE_COL
                && roomIndexOf(d, i, j) == leoRoom)
                atThreshold = true;
    if (!atThreshold)
    {
        leo->guardState2 &= ~LEO_THRESHOLD_WARNED; // backed off the edge -- re-arm the warning
        return;
    }
    if (leo->guardHintShown)
        return; // the player already saw Leo (his banner fired) -- no need for the blind warning
    if (leo->guardState2 & LEO_THRESHOLD_WARNED)
        return; // already warned this approach
    leo->guardState2 |= LEO_THRESHOLD_WARNED;
    sameTurnGate();
    setMessageColor(COLOR_RED, "You sense a fearsome enemy in this arena... once in, there is no backing down.");
    messageWaitMore();
    debugLogEvent("GUARD leo threshold-of-no-return warning shown");
}

// b448 (owner round-34): MkLeo cannot be shoved, hauled, or hurled off his stage -- knockback,
// a hook, the winch shaft all fail (the owner's Mike-Tyson-launches-Leo case that let Casper
// slip in). Returns true (with the owner's line) if `m` is Leo, so the force-move is refused.
bool leoHoldsFirm(Monster *m)
{
    if (m->artifactKind != AK_LEO)
        return false;
    sameTurnGate();
    setMessageColor(COLOR_YELLOW, "Leo's footing holds firm at ledge - he won't slip offstage.");
    debugLogEvent("GUARD Leo held firm against a force-move");
    return true;
}

// True while a live Blastoise's LIQUIDATION soak holds: the player's defense counts
// only 2/3 (composed into the defensePct of every incoming blow) until it faints.
static bool liquidationSoaked(const Dungeon &d)
{
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && d.monsters[i].artifactKind == AK_BLASTOISE
            && (d.monsters[i].guardState2 & 1))
            return true;
    return false;
}

// The defensePct an incoming monster blow should use: SPECTRAL half-realness composed
// with Blastoise's liquidation soak (batch 114).
int monsterBlowDefPct(const Dungeon &d, const Monster &attacker)
{
    // b755 (Great Library, SPECTER verb): a full card on the armor-ignoring dead means your blows
    // make them SOLID. While libBaredTurns runs, this specter's own blows stop passing through
    // your armor -- deliberately aimed at ITS offense rather than at your damage, so the verb is a
    // capability ("I can make it real") and not the anti-button "specters hurt me less".
    int pct = ((attacker.traits & SPECTRAL) && attacker.libBaredTurns <= 0) ? SPECTRAL_DEF_PCT : 100;
    // b759 THE MARGINALIA: while the Keeper holds that card its blows are written AROUND the plate
    // rather than through it -- they read half-real, exactly like a specter's. Lateral, not a
    // negation: the armor is not stripped, shredded or ignored, it is simply not what the blow was
    // aimed at. (It is the answer to an ARMOR build, which is why it is chosen by defense total.)
    if (attacker.artifactKind == AK_ARCHIVES && archivesHolds(attacker, ARCHIVE_CARD_MARGIN))
    {
        pct = min(pct, SPECTRAL_DEF_PCT);
    }
    if (liquidationSoaked(d))
        pct = pct * LIQUIDATION_DEF_NUM / LIQUIDATION_DEF_DEN;
    return pct;
}

// SHELL SMASH: plates crack off -- +50% speed and damage, and (tracked by guardState,
// read by applyPlayerAttackMods) +50% player damage taken per smash.
void blastoiseSmash(Dungeon *d, Monster *mon)
{
    mon->guardState++;
    mon->speed += mon->speed / 2;
    StatRange bd = mon->damage;
    bd.set_base(bd.get_base() + bd.get_base() / 2);
    mon->damage = bd;
    if (d->player->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
    {
        playSound(SFX_DAZZLE);
        drawDungeon(*d, 1);
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "Blastoise used SHELL SMASH! Plates crack away -- it surges faster and harder, but its guard is broken!");
    }
    debugLogEvent("GUARD Blastoise shell smash #%d (spd %d, dmg base %d)",
                  mon->guardState, mon->speed, mon->damage.get_base());
}

// One landed monster blow on the player, shared by the Pokemon moves: evasion roll,
// braced-shield cut (skipped when the move ignores shields), the bubble, the cloak's
// death-save, the meter. Returns the damage that landed (-1 = dodged). The caller
// checks pc->HP afterwards. (crown_ascent_v2: no longer static -- the ascent bestiary's
// special blows in turn/AscentTurn.cpp resolve through this same funnel, so every
// shield/bubble/death-save rule holds on the climb too. Decl in TurnInternal.hpp.)
int pokemonBlow(Dungeon *d, Monster *mon, int dmg, bool ignoreShield, bool undodgeable)
{
    PC *pc = d->player;
    bool inArc = !ignoreShield && attackerInBlockArc(*pc, mon->row, mon->col);
    if (!undodgeable)
    {
        int evaRoll = clamp(playerEvasionPct(*pc, mon->accuracy, inArc, true)
                                + duelistEvaBonus(*d), 0, 90); // b755: no library evasion step
        if (generateValue(0, 99) < evaRoll)
        {
            primeEvadeCounter(pc, mon, 1); // batch 187
            return -1;
        }
    }
    if (inArc)
    {
        const Item &sh = pc->equipment[OFFHAND_SLOT];
        int cut = shieldBlockCut(sh, dmg, false, mon->isBoss); // b529: flat-or-percent
        if (cut > 0)
        { // b621/b656: no stagger, no riposte -- a block pays in the damage it eats
            dmg -= cut;
        }
    }
    if (!ignoreShield)
        dmg = bubbleAbsorb(d, dmg);
    if (dmg >= pc->HP && pc->HP > 1 && !pc->cloakDeathSaveUsed
        && playerHasEquipped(*pc, "The Cloak of Levitation"))
    {
        dmg = pc->HP - 1;
        pc->cloakDeathSaveUsed = true;
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "The Cloak of Levitation snatches you from death -- 1 HP! (it can do this but once)");
    }
    if (dmg > 0)
    {
        pc->HP -= dmg;
        flagDamageFlash(pc);
        coTrackDamage(d, dmg);
        if (pc->HP > 0)
        {
            if (pc->chugging > 0)
            {
                pc->chugging = 0;
                sameTurnGate();
                setMessageColor(COLOR_RED, "your chugging was interrupted...");
            }
        }
    }
    return dmg;
}

// Blastoise's bump: pick a move and resolve it. Hydro pump doubles the blow but goes
// wild HYDRO_PUMP_MISS_PCT% of the time; ice beam may FREEZE the player solid; shell
// smash (if uses remain) is a small in-range pick; liquidation may soak the armor.
void blastoiseAttack(Dungeon *d, Monster *mon)
{
    PC *pc = d->player;
    if (mon->guardState < BLASTOISE_SMASH_MAX && generateValue(0, 99) < BLASTOISE_SMASH_PICK_PCT)
    {
        blastoiseSmash(d, mon);
        return;
    }
    int base = calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon));
    int move = generateValue(0, 2); // 0 hydro pump, 1 ice beam, 2 liquidation
    if (move == 0)
    {
        if (generateValue(0, 99) < HYDRO_PUMP_MISS_PCT)
        {
            drawDungeon(*d, 1);
            playSound(SFX_DODGE);
            sameTurnGate();
            setMessageColor(COLOR_CYAN, "Blastoise's HYDRO PUMP roars past you and blasts the far wall wet!");
            debugLogEvent("GUARD Blastoise hydro pump went wide");
            return;
        }
        int landed = pokemonBlow(d, mon, base * HYDRO_PUMP_MULT_PCT / 100, false, false);
        drawDungeon(*d, 1);
        playSound(landed < 0 ? SFX_DODGE : SFX_HURT);
        sameTurnGate();
        if (landed < 0)
            setMessage("you twist away from Blastoise's HYDRO PUMP!");
        else
            setMessageColor(COLOR_RED, "Blastoise's HYDRO PUMP slams you off your heels for %d! (%d/%d HP)",
                            landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
        debugLogEvent("GUARD Blastoise hydro pump %s (%d)", landed < 0 ? "dodged" : "hit", landed);
        return;
    }
    if (move == 1)
    {
        int landed = pokemonBlow(d, mon, base, false, false);
        drawDungeon(*d, 1);
        playSound(landed < 0 ? SFX_DODGE : SFX_HURT);
        sameTurnGate();
        if (landed < 0)
            setMessage("Blastoise's ICE BEAM crackles past you!");
        else
        {
            setMessageColor(COLOR_CYAN, "Blastoise's ICE BEAM hits for %d! (%d/%d HP)",
                            landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
            if (pc->HP > 0 && generateValue(0, 99) < ICE_BEAM_FREEZE_PCT)
            {
                pc->stunned = max(pc->stunned, generateValue(ICE_FREEZE_MIN, ICE_FREEZE_MAX));
                playSound(SFX_FREEZE);
                sameTurnGate();
                setMessageColor(COLOR_CYAN, "the rime crawls up your legs -- you are FROZEN SOLID for %d actions!",
                                pc->stunned);
            }
        }
        debugLogEvent("GUARD Blastoise ice beam %s (%d, stun %d)",
                      landed < 0 ? "dodged" : "hit", landed, pc->stunned);
        return;
    }
    int landed = pokemonBlow(d, mon, base, false, false);
    drawDungeon(*d, 1);
    playSound(landed < 0 ? SFX_DODGE : SFX_HURT);
    sameTurnGate();
    if (landed < 0)
        setMessage("Blastoise's LIQUIDATION crashes over empty stone!");
    else
    {
        setMessageColor(COLOR_RED, "Blastoise's LIQUIDATION crashes over you for %d! (%d/%d HP)",
                        landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
        if (pc->HP > 0 && !(mon->guardState2 & 1) && generateValue(0, 99) < LIQUIDATION_PCT)
        {
            mon->guardState2 |= 1;
            sameTurnGate();
            setMessageColor(COLOR_RED, "the water seeps in under every plate -- your defense soaks to 2/3 until Blastoise falls!");
            debugLogEvent("GUARD Blastoise liquidation soaked the player");
        }
    }
    debugLogEvent("GUARD Blastoise liquidation %s (%d)", landed < 0 ? "dodged" : "hit", landed);
}

// Mewtwo's turn: psychic artillery from MEWTWO_RANGE. Returns 0 = out of position (the
// caller lets it move normally), 1 = it acted. Out of range it may spend the action on
// NASTY PLOT instead of moving. In-range acts share the one-attack-per-player-turn gate.
// Batch 154 (owner): Mewtwo's BLINK -- when cornered or stuck in melee it teleports to open
// ground from which it can resume ranged fire. A landing cell must be open floor, unoccupied, in
// line of sight of the player, at range [MEWTWO_TELE_MIN..MEWTWO_RANGE] (close enough to psychic,
// far enough to not be adjacent), and OPEN (>= MEWTWO_TELE_OPEN empty neighbours) so it isn't just
// blinking into another corner. Scans the player's neighbourhood; picks the most open candidate,
// ties broken by fewest adjacent to the player. Returns true if it relocated.
static bool mewtwoTeleport(Dungeon *d, Monster *mon)
{
    PC *pc = d->player;
    int bestR = -1, bestC = -1, bestOpen = -1;
    for (int r = pc->row - MEWTWO_RANGE; r <= pc->row + MEWTWO_RANGE; r++)
        for (int c = pc->col - MEWTWO_RANGE; c <= pc->col + MEWTWO_RANGE; c++)
        {
            if (r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL)
                continue;
            if (d->map[r][c].hardness != 0 || d->map[r][c].entity)
                continue; // solid or occupied
            int dp = max(abs(r - pc->row), abs(c - pc->col));
            if (dp < MEWTWO_TELE_MIN || dp > MEWTWO_RANGE)
                continue;
            if (!clearLineOfSight(*d, r, c, pc->row, pc->col))
                continue;
            int open = 0;
            for (int i = r - 1; i <= r + 1; i++)
                for (int j = c - 1; j <= c + 1; j++)
                {
                    if (i == r && j == c)
                        continue;
                    if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                        continue;
                    if (d->map[i][j].hardness == 0 && !d->map[i][j].entity)
                        open++;
                }
            if (open < MEWTWO_TELE_OPEN)
                continue;
            if (open > bestOpen)
            {
                bestOpen = open;
                bestR = r;
                bestC = c;
            }
        }
    if (bestR < 0)
        return false; // nowhere better to be -- fall through to a normal ranged act
    d->map[mon->row][mon->col].entity = NULL;
    mon->row = bestR;
    mon->col = bestC;
    d->map[bestR][bestC].entity = mon;
    mon->guardAdjTurns = 0;
    if (pc->visible[bestR][bestC].hardness == LIT_HARDNESS)
    {
        playSound(SFX_QUESTION);
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA, "Mewtwo TELEPORTS! It blinks free of you and reappears across the way.");
    }
    drawDungeon(*d, 1);
    debugLogEvent("GUARD Mewtwo teleported to (%d,%d)", bestR, bestC);
    return true;
}

int mewtwoAct(Dungeon *d, Monster *mon, int playerTurn)
{
    PC *pc = d->player;
    int dist = max(abs(mon->row - pc->row), abs(mon->col - pc->col));
    bool los = clearLineOfSight(*d, mon->row, mon->col, pc->row, pc->col);
    // Adjacency clock (batch 154): count consecutive actions the player has stood next to Mewtwo.
    if (dist <= 1)
        mon->guardAdjTurns++;
    else
        mon->guardAdjTurns = 0;
    // Cornered or pinned in melee -> blink to open ground and resume ranged fire. "Backed against
    // a wall" = it can't step away from the player (the cell directly opposite the player is solid),
    // OR the player has been adjacent MEWTWO_TELE_ADJ actions. Only bothers when the player is close.
    if (dist <= 1)
    {
        int away_r = mon->row + (mon->row - pc->row);
        int away_c = mon->col + (mon->col - pc->col);
        bool backed = away_r < 1 || away_r > MAX_USE_ROW || away_c < 1 || away_c > MAX_USE_COL
                   || d->map[away_r][away_c].hardness != 0 || d->map[away_r][away_c].entity;
        if ((mon->guardAdjTurns >= MEWTWO_TELE_ADJ || backed) && mewtwoTeleport(d, mon))
            return 1;
    }
    if (dist > MEWTWO_RANGE || !los || pc->flying > 0)
    {
        if (mon->guardState < NASTY_PLOT_MAX && generateValue(0, 99) < NASTY_PLOT_ROAM_PCT)
        {
            mon->guardState++;
            StatRange md = mon->damage;
            md.set_base(md.get_base() * NASTY_PLOT_MULT_PCT / 100);
            mon->damage = md;
            if (pc->visible[mon->row][mon->col].hardness == LIT_HARDNESS)
            {
                playSound(SFX_QUESTION);
                sameTurnGate();
                setMessageColor(COLOR_MAGENTA, "Mewtwo used NASTY PLOT! Its eyes flare -- its power multiplies.");
            }
            debugLogEvent("GUARD Mewtwo nasty plot #%d (dmg base %d)", mon->guardState,
                          mon->damage.get_base());
            return 1;
        }
        return 0;
    }
    if (mon->lastAttackTurn == playerTurn)
        return 0; // one psychic act per player turn -- the same budget as any blow
    // b414 (owner): even a psychic needs its footing -- the charge's free exchange holds.
    if (mon->chargeStunned)
    {
        mon->chargeStunned = false;
        mon->lastAttackTurn = playerTurn;
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "%s is still reeling from your charge -- its focus shatters!",
                        cleanName(mon->name).c_str());
        debugLogEvent("CHARGE stagger eats %s's psychic act", cleanName(mon->name).c_str());
        return 1; // the act was spent reeling
    }
    mon->lastAttackTurn = playerTurn;
    int base = calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon));
    // pick among what's available: psychic / future sight (one pending at a time) / a rare
    // in-range nasty plot. (Shadow ball retired in batch 154 in favour of the blink above.)
    int pool[3], n = 0;
    pool[n++] = 0; // psychic
    if (mon->guardState2 == 0)
        pool[n++] = 1; // future sight
    if (mon->guardState < NASTY_PLOT_MAX && generateValue(0, 99) < NASTY_PLOT_ROAM_PCT)
        pool[n++] = 3;
    int move = pool[generateValue(0, n - 1)];
    if (move == 3)
    {
        mon->guardState++;
        StatRange md = mon->damage;
        md.set_base(md.get_base() * NASTY_PLOT_MULT_PCT / 100);
        mon->damage = md;
        playSound(SFX_QUESTION);
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA, "Mewtwo used NASTY PLOT! Its eyes flare -- its power multiplies.");
        debugLogEvent("GUARD Mewtwo nasty plot #%d (in range)", mon->guardState);
        return 1;
    }
    if (move == 1)
    {
        mon->guardState2 = FUTURE_SIGHT_DELAY; // player actions until the unseen blow
        playSound(SFX_QUESTION);
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA, "Mewtwo used FUTURE SIGHT! It stares through you, at a moment that hasn't happened yet.");
        debugLogEvent("GUARD Mewtwo future sight armed (%d actions)", FUTURE_SIGHT_DELAY);
        return 1;
    }
    int landed = pokemonBlow(d, mon, base * PSYCHIC_MULT_PCT / 100, false, false);
    drawDungeon(*d, 1);
    playSound(landed < 0 ? SFX_DODGE : SFX_HURT);
    sameTurnGate();
    if (landed < 0)
        setMessage("the air warps -- you throw yourself clear of Mewtwo's PSYCHIC!");
    else
        setMessageColor(COLOR_MAGENTA, "Mewtwo's PSYCHIC crushes you from across the room for %d! (%d/%d HP)",
                        landed, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
    debugLogEvent("GUARD Mewtwo psychic %s (%d)", landed < 0 ? "dodged" : "hit", landed);
    return 1;
}

// ---- Batch 117 (owner spec): MkLeo -----------------------------------------------------
// The LEDGE: the player stands with 3+ solid neighbors -- pinned at the edge of the
// stage. Leo cannot be dodged there and gains LEO_LEDGE_SPEED at the pricing.
bool leoLedge(const Dungeon &d)
{
    int solid = 0;
    for (int i = d.player->row - 1; i <= d.player->row + 1; i++)
        for (int j = d.player->col - 1; j <= d.player->col + 1; j++)
        {
            if (i == d.player->row && j == d.player->col)
                continue;
            // b450 (owner round-34): a corridor tile CORNERS too. Leo's arena is ringed in
            // corridor (leoCarveGallery), so backed to the ring's edge the player is flushed
            // against corridor, not wall -- count any neighbour that isn't open ROOM floor
            // (a wall OR a corridor cell, both roomIndexOf < 0) toward the corner.
            if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL
                || d.map[i][j].hardness != 0 || roomIndexOf(d, i, j) < 0)
                solid++;
        }
    return solid >= 5; // batch 143 (owner): genuinely cornered -- 5 of the 8 neighbours pin you
}

// One combo hit's stage-carry: the player is dragged a tile toward the corner picked at
// combo start, Leo flowing into the vacated tile -- neither movement costs a turn.
static void leoCarry(Dungeon *d, Monster *mon, int cr, int cc)
{
    PC *pc = d->player;
    int kdr = (cr > pc->row) - (cr < pc->row);
    int kdc = (cc > pc->col) - (cc < pc->col);
    if (kdr == 0 && kdc == 0)
        return; // already IN the corner -- fully routed, nowhere left to shove
    // Batch 157 (owner: he should ALWAYS be routing you into a corner): try the diagonal toward
    // the corner first, then each cardinal component, so a hit shoves the player cornerward
    // whenever ANY cornerward tile is open -- it no longer stalls the moment the diagonal is
    // blocked by a wall or a jutting edge.
    int cand[3][2] = { {kdr, kdc}, {kdr, 0}, {0, kdc} };
    for (int t = 0; t < 3; t++)
    {
        int dr = cand[t][0], dc = cand[t][1];
        if (dr == 0 && dc == 0)
            continue;
        int nr = pc->row + dr, nc = pc->col + dc;
        if (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL)
            continue;
        if (d->map[nr][nc].hardness != 0 || d->map[nr][nc].entity || roomIndexOf(*d, nr, nc) < 0)
            continue; // a wall, a body, or off the stage: this direction is no good
        int oldR = pc->row, oldC = pc->col;
        d->map[oldR][oldC].entity = NULL;
        pc->row = nr;
        pc->col = nc;
        d->map[nr][nc].entity = pc;
        spikePlayerMoved(d, oldR, oldC); // a dragged wearer still plants the trail
        if (!mon->dead)
        { // Leo flows into the vacated tile behind the string
            d->map[mon->row][mon->col].entity = NULL;
            mon->row = oldR;
            mon->col = oldC;
            d->map[oldR][oldC].entity = mon;
            spikeMonsterEntered(d, mon); // ...and the ground can bite HIM mid-string
        }
        return;
    }
}

// The nearest TRUE corner (owner, batch 161): a floor tile in Leo's room boxed by >= 5 of its
// 8 neighbours -- a real dead-end pocket, NOT a room-rectangle corner that a doorway/corridor
// has opened up (the owner: "don't push the player towards a corner that has a path close by").
// Leo herds the player toward the closest such pocket; a player already standing on one is where
// he wants them, so leoCarry shoves nowhere (cr,cc == the player's own tile). Falls back to the
// nearest rectangle corner only when the room has no genuine pocket at all.
static void leoNearestCorner(const Dungeon *d, int pr, int pc, int room, int *cr, int *cc)
{
    *cr = pr;
    *cc = pc;
    if (room < 0)
        return;
    const Room &rm = d->rooms[room];
    int best = -1;
    for (int i = rm.startPos.row; i <= rm.endPos.row; i++)
        for (int j = rm.startPos.col; j <= rm.endPos.col; j++)
        {
            if (i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL)
                continue;
            if (d->map[i][j].hardness != 0 || roomIndexOf(*d, i, j) != room)
                continue;
            int walls = 0;
            for (int a = i - 1; a <= i + 1; a++)
                for (int b = j - 1; b <= j + 1; b++)
                {
                    if (a == i && b == j)
                        continue;
                    if (a < 1 || a > MAX_USE_ROW || b < 1 || b > MAX_USE_COL
                        || d->map[a][b].hardness != 0)
                        walls++;
                }
            if (walls < 5) // not a genuine corner pocket (a corridor has opened it up)
                continue;
            int dist = max(abs(i - pr), abs(j - pc));
            if (best < 0 || dist < best)
            {
                best = dist;
                *cr = i;
                *cc = j;
            }
        }
    if (best >= 0)
        return; // found a real pocket
    // No true corner anywhere in the room: fall back to the nearest rectangle corner.
    int corners[4][2] = { { rm.startPos.row, rm.startPos.col }, { rm.startPos.row, rm.endPos.col },
                          { rm.endPos.row, rm.startPos.col }, { rm.endPos.row, rm.endPos.col } };
    for (int k = 0; k < 4; k++)
    {
        int dist = max(abs(corners[k][0] - pr), abs(corners[k][1] - pc));
        if (best < 0 || dist < best)
        {
            best = dist;
            *cr = corners[k][0];
            *cc = corners[k][1];
        }
    }
}

// The COMBO TREE (owner's route table, verbatim structure). Flat true damage -- the
// shield (brace AND bubble) is slapped down by fair 1, and no hit past it rolls dodge.
// Each hit past the first carries player and Leo toward a corner chosen at the start.
// The caller checks pc->HP (the kill-confirm zeroes it outright).
static void leoCombo(Dungeon *d, Monster *mon)
{
    PC *pc = d->player;
    msgCoalescePause(); // b203: the combo's hit-by-hit reads are deliberate theater (b143)
    if (pc->blocking)
    {
        pc->blocking = 0;
        pc->blockDirR = pc->blockDirC = 0;
        recomputePlayerSpeed(pc);
    }
    pc->bubbleUp = 0; // the shield goes DOWN, whichever kind was up
    playSound(SFX_SNEAK);
    drawDungeon(*d, 1);
    pc->HP -= 3;
    flagDamageFlash(pc);
    coTrackDamage(d, 3);
    // The combo plays out one hit at a time (batch 143, owner): each read is its own held
    // line -- press a key to see the next -- and Leo drags you a tile between them. No more
    // resolving the whole string in a single instant with only a summary to show for it.
    setMessageColor(COLOR_RED, "leo hits you with fair 1... uh oh. (-3, %d/%d HP)",
                    pc->HP > 0 ? pc->HP : 0, pc->maxHP);
    if (pc->HP < LEO_GGS_HP)
    { // the kill confirm -- there is no counterplay past this read
        pc->HP = 0;
        sameTurnGate();
        setMessageColor(COLOR_RED, "He hits you with uair drag-down down smash - GGs.");
        debugLogEvent("GUARD leo kill-confirm (GGs)");
        msgCoalesceResume(); // b203
        return;
    }
    // The corner is picked ONCE per combo: the nearest TRUE 5-wall pocket (batch 161, owner) --
    // never a room-rect corner a corridor has opened up, and if the player already stands on one
    // this resolves to their own tile so leoCarry pins them there instead of shoving them off it.
    int cr, cc;
    int room = roomIndexOf(*d, pc->row, pc->col);
    leoNearestCorner(d, pc->row, pc->col, room, &cr, &cc);
    // route states
    enum { NAIR, RFAIR, RBAIR, DASH, UDRAG, JUGGLE, GRAB, GRABDT, UPTHROW, DOWNTHROW, FHDRAG, DONE };
    int cur, juggleLeft = 0;
    int r0 = generateValue(0, 99);
    if (r0 < 35)
        cur = NAIR;
    else if (r0 < 70)
        cur = RFAIR;
    else if (generateValue(0, 1))
        cur = UDRAG;
    else
    {
        cur = JUGGLE;
        juggleLeft = 1 + generateValue(1, 2); // uair juggle, then one or two more
    }
    char route[200];
    route[0] = '\0';
    int total = 3, hits = 1, guard = 0;
    bool ledgeTold = false, dropped = false;
    while (cur != DONE && pc->HP > 0 && guard++ < 14)
    {
        // b273 (owner): evasion contests EVERY link of the string, not just the opener --
        // each follow-up hit rolls the player's evasion (the shield went down with fair 1,
        // so no block arc; at the LEDGE nothing dodges him, same rule as the poke), and one
        // slipped hit drops the whole routine.
        if (!leoLedge(*d))
        {
            int evaRoll = clamp(playerEvasionPct(*pc, mon->accuracy, false, true)
                                    + duelistEvaBonus(*d), 0, 90); // b755: no library evasion step
            if (generateValue(0, 99) < evaRoll)
            {
                playSound(SFX_DODGE);
                updateVisible(d);
                drawDungeon(*d, 1);
                setMessageColor(COLOR_CYAN, "He dropped the combo... lucky.");
                primeEvadeCounter(pc, mon, 1); // a slipped string is still a dodge (b187)
                debugLogEvent("GUARD leo combo DROPPED at hit %d (eva %d%%)", hits + 1, evaRoll);
                dropped = true;
                break;
            }
        }
        const char *nm = "";
        int dmg = 0, nxt = DONE;
        switch (cur)
        {
        case NAIR:  nm = "sh falling nair"; dmg = 4;
            nxt = generateValue(0, 1) ? RFAIR : RBAIR; break;
        case RFAIR: nm = "rising fair"; dmg = 6; nxt = DASH; break;
        case RBAIR: nm = "rising bair"; dmg = 10; nxt = DONE; break;
        case DASH:  nm = "ff into instant dash attack"; dmg = 10; nxt = DONE; break;
        case UDRAG: nm = "uair drag-down"; dmg = 4; nxt = GRAB; break;
        case GRAB:  nm = "grab"; dmg = 0;
            nxt = generateValue(0, 1) ? UPTHROW : DOWNTHROW; break;
        case GRABDT: nm = "grab"; dmg = 0; nxt = DOWNTHROW; break;
        case UPTHROW: nm = "up throw"; dmg = 5;
            if (generateValue(0, 99) < 40)
                nxt = FHDRAG;
            else
            {
                juggleLeft = generateValue(2, 3);
                nxt = JUGGLE;
            }
            break;
        case DOWNTHROW: nm = "down throw"; dmg = 6;
        {
            int r = generateValue(0, 99);
            if (r < 40)
                nxt = RBAIR;
            else if (r < 80)
                nxt = NAIR;
            else
            {
                juggleLeft = 1 + generateValue(1, 2);
                nxt = JUGGLE;
            }
        }
        break;
        case FHDRAG: nm = "fh uair drag-down on plat"; dmg = 5; nxt = GRABDT; break;
        case JUGGLE: nm = "juggle uair"; dmg = 8;
            juggleLeft--;
            nxt = juggleLeft > 0 ? JUGGLE : DONE;
            break;
        }
        hits++;
        total += dmg;
        if (dmg > 0)
        {
            pc->HP -= dmg;
            flagDamageFlash(pc);
            coTrackDamage(d, dmg);
        }
        snprintf(route + strlen(route), sizeof(route) - strlen(route), "%s%s",
                 route[0] ? " > " : "", nm);
        // Drag you a tile toward the corner, repaint, then announce THIS hit -- setMessageColor
        // auto-holds the PREVIOUS hit's line on a "(press a key)" gate first, so the string reads
        // out one blow at a time with the icons sliding between reads.
        leoCarry(d, mon, cr, cc);
        updateVisible(d);
        drawDungeon(*d, 1);
        playSound(SFX_HURT);
        if (dmg > 0)
            setMessageColor(COLOR_RED, "%s! (-%d, %d/%d HP)", nm, dmg,
                            pc->HP > 0 ? pc->HP : 0, pc->maxHP);
        else
            setMessageColor(COLOR_RED, "%s!", nm); // a grab lands nothing on its own
        if (!ledgeTold && leoLedge(*d))
        {
            ledgeTold = true;
            setMessageColor(COLOR_RED, "You're stuck at ledge! Get out of there!");
        }
        cur = nxt;
    }
    if (!dropped) // the drop branch already played its dodge and repainted (b273)
        playSound(SFX_HURT);
    updateVisible(d);
    drawDungeon(*d, 1);
    if (pc->HP > 0 && !dropped) // a dropped string already ended on the owner's line (b273)
        setMessageColor(COLOR_RED, "You finally wrench free of the combo -- %d hits, %d damage. (%d/%d HP)",
                        hits, total, pc->HP, pc->maxHP);
    debugLogEvent("GUARD leo combo: %d hits for %d [%s]%s -> %d/%d HP",
                  hits, total, route, dropped ? " (dropped)" : "", pc->HP, pc->maxHP);
    if (pc->HP > 0)
    {
        if (pc->chugging > 0)
        {
            pc->chugging = 0;
            sameTurnGate();
            setMessageColor(COLOR_RED, "your chugging was interrupted...");
        }
    }
    msgCoalesceResume(); // b203
}

// Leo's bump: at the LEDGE nothing dodges him; otherwise the normal evasion roll. A
// landed hit is LEO_COMBO_PCT% the combo opener (rooms only), else his rapier poke.
void leoAttack(Dungeon *d, Monster *mon)
{
    PC *pc = d->player;
    bool ledge = leoLedge(*d);
    if (!ledge)
    {
        int evaRoll = clamp(playerEvasionPct(*pc, mon->accuracy,
                                             attackerInBlockArc(*pc, mon->row, mon->col), true)
                                + duelistEvaBonus(*d), 0, 90); // b755: no library evasion step
        if (generateValue(0, 99) < evaRoll)
        {
            drawDungeon(*d, 1);
            playSound(SFX_DODGE);
            sameTurnGate();
            setMessage("you slip leo's blade -- barely.");
            primeEvadeCounter(pc, mon, 1); // batch 187
            return;
        }
    }
    if (generateValue(0, 99) < LEO_COMBO_PCT && roomIndexOf(*d, pc->row, pc->col) >= 0)
    {
        leoCombo(d, mon);
        return;
    }
    int landed = pokemonBlow(d, mon,
                             calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon)),
                             false, true); // the roll above (or the ledge) already decided
    drawDungeon(*d, 1);
    playSound(SFX_HURT);
    sameTurnGate();
    setMessageColor(COLOR_RED, "leo's rapier snaps out for %d%s (%d/%d HP)",
                    landed > 0 ? landed : 0, ledge ? " -- nowhere to slip at the ledge!" : "!",
                    pc->HP > 0 ? pc->HP : 0, pc->maxHP);
    debugLogEvent("GUARD leo poke %d%s -> %d/%d HP", landed, ledge ? " (ledge)" : "",
                  pc->HP, pc->maxHP);
}

// ---- Batch 116 (owner spec): Samyang Buldak 2x -----------------------------------------
// Splash the PLAYER with 2x-spice fire: 2-4 player actions of BULDAK_FIRE_TICK each
// (a fresh splash extends, never shortens). `why` is the message lead-in.
void buldakSplash(Dungeon *d, const char *why)
{
    PC *pc = d->player;
    int turns = generateValue(BULDAK_FIRE_TURNS_MIN, BULDAK_FIRE_TURNS_MAX);
    pc->pcBurnTurns = max(pc->pcBurnTurns, turns);
    playSound(SFX_HURT);
    sameTurnGate();
    setMessageColor(COLOR_RED, "%s -- you catch FIRE! (%d turns of %d)",
                    why, pc->pcBurnTurns, BULDAK_FIRE_TICK);
    debugLogEvent("BULDAK splash: player burning %d turns", pc->pcBurnTurns);
}

// The half-HP POT DUMP: scalding ramen, fire, and BULDAK_STRIP_COUNT worn pieces of
// armor/helmet/gloves/boots torn off (packed if there's room, dropped at the feet if
// not) and SCALD-LOCKED until the bowl itself is picked up (or the floor is left).
void buldakDump(Dungeon *d, Monster *mon)
{
    PC *pc = d->player;
    playSound(SFX_HURT);
    drawDungeon(*d, 1);
    sameTurnGate();
    setMessageColor(COLOR_RED, "It dumps (delicious) scalding hot ramen all over you! You'll burn to death unless you take off something!");
    pc->pcBurnTurns = max(pc->pcBurnTurns, generateValue(BULDAK_FIRE_TURNS_MIN, BULDAK_FIRE_TURNS_MAX));
    int slots[4] = { 3, 4, 6, 7 }; // armor, helmet, gloves, boots
    for (int i = 3; i > 0; i--)
    { // shuffle so WHICH two pieces go is the pot's choice
        int j = generateValue(0, i);
        int t = slots[i]; slots[i] = slots[j]; slots[j] = t;
    }
    int stripped = 0;
    for (int k = 0; k < 4 && stripped < BULDAK_STRIP_COUNT; k++)
    {
        int s = slots[k];
        if (pc->equipment[s].type == NONE)
            continue;
        Item torn = pc->equipment[s];
        pc->equipment[s] = Item();
        // b758 (owner round-65, the Buldak's "slight"): the stripped pieces LAND ON THE FLOOR where
        // they fell, always -- visible, and retrievable once the scald wears off. They used to
        // vanish quietly into the pack, which reads as the pot having eaten your armor even though
        // it had not; and it also removed the one interesting decision the dump creates, which is
        // whether to break off and go pick your breastplate back up mid-fight.
        {
            bool packed = false;
            for (int rad = 0; rad <= 4 && !packed; rad++)
                for (int rr = pc->row - rad; rr <= pc->row + rad && !packed; rr++)
                    for (int cc = pc->col - rad; cc <= pc->col + rad && !packed; cc++)
                    {
                        if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                            continue;
                        if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].item)
                            continue;
                        if (d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>')
                            continue;
                        d->map[rr][cc].item = new Item();
                        *d->map[rr][cc].item = torn;
                        packed = true;
                    }
        }
        stripped++;
        sameTurnGate();
        setMessageColor(COLOR_RED, "you tear %s off before it cooks you -- it lands on the stones beside you.",
                        cleanName(torn.name).c_str());
        debugLogEvent("BULDAK stripped %s (slot %d)", cleanName(torn.name).c_str(), s);
    }
    if (stripped > 0)
    {
        pc->scaldLocked = 1;
        recomputePlayerSpeed(pc);
        recomputeVision(pc);
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "the spice clings to your skin -- nothing goes back ON until you find water.");
    }
    debugLogEvent("BULDAK dump at %d/%d HP: %d piece%s stripped, player burning",
                  mon->HP, mon->guardState2, stripped, stripped == 1 ? "" : "s");
}

// Batch 171 (owner: "samyung buldak did not dump hot soup on me after reaching half hp"): the
// dump used to fire only ON THE BULDAK'S OWN ACTION -- in the logged fight (turns 2141-2143) a
// fast player burst through the entire second half of its 353 HP (riposte to 112, two swings to
// dead) between its spd-11 actions, so the pot never went over. Now it is a REACTION: this runs
// in the player postlude after every player action, the moment the blow that arms it lands.
// A flying player still can't be splashed -- the on-action check in the main loop stays as the
// fallback and fires the dump once they land.
// b645 (owner round-53): the trigger moved off the HP line entirely -- the pot goes over the
// FIRST time the player hits it (applyPlayerAttackMods sets guardState bit 2).
void buldakDumpReactionCheck(Dungeon *d)
{
    for (int i = 0; i < d->numMons; i++)
    {
        Monster *mon = &d->monsters[i];
        if (mon->dead || mon->HP <= 0 || mon->artifactKind != AK_BULDAK)
        {
            continue; // a killing blow needs no dump -- the pot spills with the corpse
        }
        if (mon->guardState & 1)
        {
            continue; // already dumped
        }
        if (!(mon->guardState & 4))
        {
            continue; // b645: the pot goes over on the FIRST blow the player lands, not at half HP
        }
        if (d->player->flying != 0)
        {
            continue; // the broth can't reach a flier; retried on its action after landing
        }
        mon->guardState |= 1;
        buldakDump(d, mon);
    }
}

// ---- Batch 112 (owner spec): Spikeweed Shoes -- the trail bites -----------------------
// The player's move-commit calls this with the tile they LEFT: it sprouts a spikeweed
// (never downgrading a spikerock), while consecutive same-tile waits brew a spikerock
// under the wearer's feet. All of it is transient ground-cover on the current floor.
void spikePlayerMoved(Dungeon *d, int fromR, int fromC)
{
    PC *pc = d->player;
    if (pc->flying > 0 || !playerHasEquipped(*pc, "Spikeweed Shoes"))
    {
        d->spikeStillN = 0;
        return;
    }
    bool moved = pc->row != fromR || pc->col != fromC;
    if (moved)
    {
        d->spikeStillN = 0;
        Cell &c = d->map[fromR][fromC];
        if (c.hardness == 0 && c.type != '<' && c.type != '>' && c.type != GOLD_PILE_TYPE)
        {
            if (d->spikeKind[fromR][fromC] != SPIKE_ROCK)
                d->spikeKind[fromR][fromC] = SPIKE_WEED;
            d->spikeTTL[fromR][fromC] = SPIKE_TTL;
        }
        return;
    }
    if (d->spikeStillR != pc->row || d->spikeStillC != pc->col)
        d->spikeStillN = 0;
    d->spikeStillR = pc->row;
    d->spikeStillC = pc->col;
    d->spikeStillN++;
    if (d->spikeStillN >= SPIKE_ROCK_WAIT)
    {
        Cell &c = d->map[pc->row][pc->col];
        if (c.hardness == 0 && c.type != '<' && c.type != '>' && c.type != GOLD_PILE_TYPE)
        {
            if (d->spikeKind[pc->row][pc->col] != SPIKE_ROCK)
            {
                sameTurnGate();
                setMessageColor(COLOR_YELLOW, "the ground beneath your soles hardens into a SPIKEROCK.");
                debugLogEvent("SPIKE rock brewed at (%d,%d)", pc->row, pc->col);
            }
            d->spikeKind[pc->row][pc->col] = SPIKE_ROCK;
            d->spikeTTL[pc->row][pc->col] = SPIKE_TTL;
        }
    }
}

// The buried potato mine goes off: everything within MINE_RADIUS (Chebyshev) of it --
// the player included -- takes MINE_DMG flat, and (b410) the rock in the crater caves to
// floor. One boom per floor.
static void mineExplode(Dungeon *d)
{
    int mr = d->mineRow, mc = d->mineCol;
    d->mineRow = d->mineCol = -1;
    d->mineArm = 0;
    PC *pc = d->player;
    playSound(SFX_DIG);
    // b410 (owner): a blast beyond the player's sight isn't SEEN -- it's heard and smelled.
    bool seen = pc->visible[mr][mc].hardness == LIT_HARDNESS;
    sameTurnGate();
    if (seen)
        setMessageColor(COLOR_RED, "SPUDOW! The potato mine erupts!");
    else
        setMessageColor(COLOR_YELLOW, "You hear the cavern shake, and the smell of baked potatoes cuts through the dankness - your potato mine has done its work.");
    debugLogEvent("MINE exploded at (%d,%d)%s", mr, mc, seen ? "" : " [unseen]");
    // b410 (owner): the blast tears the rock too -- every wall cell in the crater caves to
    // floor (the map border is bedrock and stands; floor/stairs/gold are hardness 0 already,
    // so they're untouched). Rock never holds an entity, so nothing to displace.
    int caved = 0;
    for (int rr = mr - MINE_RADIUS; rr <= mr + MINE_RADIUS; rr++)
        for (int cc = mc - MINE_RADIUS; cc <= mc + MINE_RADIUS; cc++)
        {
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            Cell &cell = d->map[rr][cc];
            if (cell.hardness > 0 && cell.hardness < BORDER_HARDNESS)
            {
                cell.hardness = 0;
                cell.type = '#';
                caved++;
            }
        }
    if (caved > 0)
    {
        updateVisible(d); // walls fell -- open the new sightlines
        debugLogEvent("MINE caved %d wall cell%s", caved, caved == 1 ? "" : "s");
    }
    int kills = 0, gold = 0;
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &m = d->monsters[i];
        if (m.dead || m.disguised || m.friendly || m.artifactKind == AK_DUMMY
            || garyUntouchable(m))
            continue;
        if (max(abs(m.row - mr), abs(m.col - mc)) > MINE_RADIUS)
            continue;
        m.HP -= MINE_DMG;
        flagDamageFlash(&m);
        if (m.HP <= 0)
        {
            kills++;
            gold += killEntity(&m, d);
        }
    }
    if (pc->flying == 0 && max(abs(pc->row - mr), abs(pc->col - mc)) <= MINE_RADIUS)
    {
        pc->HP -= MINE_DMG;
        flagDamageFlash(pc);
        maybeLowHpAlarm(pc);
        sameTurnGate();
        setMessageColor(COLOR_RED, "the blast catches YOU too! (-%d HP)", MINE_DMG);
        debugLogEvent("MINE caught the player (-%d -> %d/%d)", MINE_DMG, pc->HP, pc->maxHP);
        // b410 (owner FIX): a self-inflicted spudow was never checked for lethality, so the
        // player walked around at negative HP. End it here -- mineExplode fires from a monster's
        // move, off the turn loop's per-attack HP checks, so it must handle its own death (the
        // same outside-runGame death the mimic ambush uses).
        if (pc->HP <= 0)
        {
            playSound(SFX_DEATH);
            debugLogEvent("DEATH player killed by their own potato mine at depth %d", pc->depth);
            playerDeath(*d, "Your own potato mine blew you sky-high. SPUDOW indeed."); // b768: it flushes and repaints
            endwin();
            exit(0);
        }
    }
    if (kills > 0)
    {
        playSound(SFX_KILL);
        sameTurnGate();
        if (seen)
            setMessageColor(COLOR_GREEN, "the blast tears %d foe%s apart! (+%d gold)",
                            kills, kills == 1 ? "" : "s", gold);
        else
            setMessageColor(COLOR_GREEN, "(you are %d gold richer for whatever it caught.)", gold);
    }
}

// b438 (owner round-33): bill monster `m` for the spike on a SPECIFIC tile (r,c) -- shared by
// spikeMonsterEntered (the tile it stands on) and the assassin dash (each tile it crosses).
// ASSASSIN-class monsters (the dashers -- owner spec) land twice as hard.
//
// The no-damage-twice guard: a given spike TILE bites a given monster at most ONCE per player
// turn (keyed on d->totalPlayerTurns, the same per-player-action clock the melee rule uses). So
// a fast boss standing on one spike no longer bleeds several times between the player's actions
// (the reported bug), while DISTINCT tiles each bite -- an assassin dashing across a field takes
// a hit per plant crossed. Tracking the LAST bitten tile suffices: the boss is always on the same
// tile, and a dash crosses distinct tiles in sequence.
void spikeBiteTile(Dungeon *d, Monster *m, int r, int c)
{
    if (m->dead || m->friendly || m->disguised || garyUntouchable(*m))
        return;
    if (guardianAirborne(*m))
        return; // an airborne gargoyle never touches the ground
    int k = d->spikeKind[r][c];
    if (k == SPIKE_NONE)
        return;
    int tile = r * COLS + c;
    if (m->spikeBitTurn == d->totalPlayerTurns && m->spikeBitTile == tile)
        return; // this tile already bit this monster this player-turn -- no double damage
    m->spikeBitTurn = d->totalPlayerTurns;
    m->spikeBitTile = tile;
    int dmg = (k == SPIKE_ROCK) ? SPIKE_ROCK_DMG : SPIKE_WEED_DMG;
    if (monsterClassOf(*m) == MC_ASSASSIN)
        dmg *= SPIKE_ASSASSIN_MULT;
    m->HP -= dmg;
    flagDamageFlash(m);
    const char *plant = (k == SPIKE_ROCK) ? "spikerock" : "spikeweed";
    if (m->HP <= 0)
    {
        // b802 (owner round-77 #3): a planted corridor is the game's quietest killer and its
        // loudest informant -- it used to read out the name of every body that walked into it,
        // rooms away in the pitch dark. The debug log keeps the real name (below).
        std::string who = passiveVictimName(*d, *m);
        playSound(SFX_KILL);
        int bounty = killEntity(m, d);
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "%s is shredded by the %s! (+%d gold)",
                        who.c_str(), plant, bounty);
        debugLogEvent("SPIKE killed %s on the %s (+%d gold)", cleanName(m->name).c_str(), plant, bounty);
        return;
    }
    if (playerSeesMonster(*d, *m)) // b802: was a bare LIT test -- invisibility never counted
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "%s treads on the %s! (-%d)",
                        cleanName(m->name).c_str(), plant, dmg);
    }
    debugLogEvent("SPIKE %s took %d from the %s -> %d HP",
                  cleanName(m->name).c_str(), dmg, plant, m->HP);
}

// A monster just committed onto its new cell: bill it for the armed mine under it, then
// for whatever plant it trod on. Telepaths normally never get here (their pathing senses the
// ground). The spike bill runs through spikeBiteTile (the no-double-bite guard lives there).
void spikeMonsterEntered(Dungeon *d, Monster *m)
{
    if (m->dead || m->friendly || m->disguised || garyUntouchable(*m))
        return;
    if (guardianAirborne(*m))
        return; // an airborne gargoyle never touches the ground
    if (d->mineRow == m->row && d->mineCol == m->col && d->mineArm == 0)
        mineExplode(d);
    if (m->dead)
        return; // the blast already settled it
    spikeBiteTile(d, m, m->row, m->col);
}

// Once per player action: the field withers one notch, and the buried mine arms.
void spikeTick(Dungeon *d)
{
    for (int i = 1; i <= MAX_USE_ROW; i++)
        for (int j = 1; j <= MAX_USE_COL; j++)
            if (d->spikeKind[i][j] != SPIKE_NONE && --d->spikeTTL[i][j] <= 0)
                d->spikeKind[i][j] = SPIKE_NONE;
    if (d->mineRow >= 0 && d->mineArm > 0 && --d->mineArm == 0)
    {
        sameTurnGate();
        setMessage("a muffled pop underfoot -- the potato mine is ARMED.");
        debugLogEvent("MINE armed at (%d,%d)", d->mineRow, d->mineCol);
    }
}

// ---- The Cloak of Levitation: at-will flight (LEVITATION_* in GameConstants) ---------------
// Once per layer clear, 'a' (the artifact-ability key; 'v' until batch 105) lifts the wearer
// into the air with LEVITATION_RANGE flight points.
// While airborne the player is OFF the entity grid: monsters lose sight of them completely (see
// updateMonsterAwareness/calculateNextCell) and cannot strike them. Every airborne action -- a
// one-tile drift, a hover, a strike on the monster directly below ('5'), or a ranged shot --
// spends one flight point; attacks from the air add LEVITATION_ACCURACY_DROP to the target's
// dodge. Flight never crosses solid rock but drifts freely OVER monsters. 'a' again lands early
// (needs a monster-free tile); running dry force-lands, shoving to the nearest open tile if
// something stands below. All airborne actions resolve inside takePlayerInput -- the main loop's
// grid attack/move resolution is skipped for an airborne player.

// Lands the flying player on their current tile, restoring them to the entity grid. Returns
// false (with a message, no state change) if a living monster stands below and the landing
// isn't forced; a FORCED landing instead shoves the player to the nearest open floor cell.
bool cloakLand(Dungeon *d, bool forced)
{
    PC *pc = d->player;
    Entity *below = d->map[pc->row][pc->col].entity;
    if (below && !below->dead)
    {
        if (!forced)
        {
            setMessage("%s is right beneath you -- you can't land here!",
                       cleanName(((Monster *)below)->name).c_str());
            return false;
        }
        // Forced landing over an occupied tile: shove to the nearest open floor cell.
        int bestR = -1, bestC = -1, bestDist = 1 << 20;
        for (int r = 1; r <= MAX_USE_ROW; r++)
            for (int c = 1; c <= MAX_USE_COL; c++)
            {
                if (d->map[r][c].hardness != 0 || d->map[r][c].entity)
                    continue;
                int dist = max(abs(r - pc->row), abs(c - pc->col));
                if (dist < bestDist)
                {
                    bestDist = dist;
                    bestR = r;
                    bestC = c;
                }
            }
        if (bestR >= 0)
        {
            pc->row = bestR;
            pc->col = bestC;
        } // else: no open floor anywhere (degenerate) -- land in place regardless
    }
    pc->flying = 0;
    d->map[pc->row][pc->col].entity = pc; // back on the entity grid
    // b323: back on the ground, normal senses resume -- nobody "knows the flier" anymore.
    for (int i = 0; i < d->numMons; i++)
    {
        d->monsters[i].knowsFlier = false;
    }
    // b323: the shoulder-rider hops down to the nearest open cell beside the player.
    {
        Monster *pk = findPikachu(*d);
        if (pk && !pk->dead && d->map[pk->row][pk->col].entity != (Entity *) pk)
        {
            int br = -1, bc = -1, bd = 1 << 20;
            for (int rr = 1; rr <= MAX_USE_ROW; rr++)
                for (int cc = 1; cc <= MAX_USE_COL; cc++)
                {
                    if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity)
                        continue;
                    int dist = max(abs(rr - pc->row), abs(cc - pc->col));
                    if (dist < bd)
                    {
                        bd = dist;
                        br = rr;
                        bc = cc;
                    }
                }
            if (br >= 0)
            {
                pk->row = br;
                pk->col = bc;
                d->map[br][bc].entity = pk;
            }
        }
    }
    debugLogEvent("FLIGHT landed at (%d,%d) (%s)", pc->row, pc->col, forced ? "forced" : "chosen");
    sameTurnGate();
    setMessageColor(COLOR_GREEN, "The cloak sets you gently back on the ground.");
    return true;
}

// Spends one flight point on the airborne action just taken; hitting zero forces a landing.
// No-op while grounded, so combat paths may call it unconditionally. b323: the spend drains
// the METER too -- running the meter completely dry COLLAPSES the cloak (the 100-action
// lockout, after which it returns at full). Landing early keeps the remainder banked.
void airborneSpend(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->flying <= 0)
        return;
    pc->flying--;
    if (pc->flightMeter > 0)
        pc->flightMeter--;
    bool collapsed = pc->flightMeter == 0;
    if (pc->flying == 0)
        cloakLand(d, true);
    if (collapsed && pc->cloakCooldown == 0)
    {
        pc->cloakCooldown = CLOAK_DEPLETED_LOCKOUT_ACTIONS;
        sameTurnGate();
        setMessageColor(COLOR_RED, "you ran the cloak utterly dry -- it collapses, spent for %d actions.",
                        CLOAK_DEPLETED_LOCKOUT_ACTIONS);
        debugLogEvent("FLIGHT meter depleted -- cloak collapsed for %d actions",
                      CLOAK_DEPLETED_LOCKOUT_ACTIONS);
    }
}

// '5' while hovering directly over a monster: strike straight down at it. A plain single-target
// blow resolved fully here (the airborne player is off-grid, so the main loop must not touch the
// entity grid for this action), at LEVITATION_ACCURACY_DROP extra dodge for the awkward angle.
void airborneStrikeBelow(Dungeon *d, Monster *target)
{
    PC *pc = d->player;
    g_playerActionKind = ACT_MELEE; // a downward strike is arm-work, hit or miss
    if (rollMonsterDodge(target, *d, LEVITATION_ACCURACY_DROP))
    {
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessage("%s slips aside -- your airborne strike misses!", cleanName(target->name).c_str());
        debugLogEvent("MELEE airborne miss %s", cleanName(target->name).c_str());
        return;
    }
    g_maskSneakHit = false;
    int damage = applyPlayerAttackMods(d, target, calculateDamageToMonster(*pc, false));
    target->HP -= damage;
    flagDamageFlash(target);
    announceSneakStrike();
    if (target->HP <= 0)
    {
        bool wasDecoy = target->artifactKind == AK_DUMMY;
        playSound(wasDecoy ? SFX_DODGE : SFX_KILL);
        int bounty = killEntity(target, d);
        sameTurnGate();
        if (wasDecoy)
            setMessageColor(COLOR_YELLOW, "your dive bursts the shape into shimmering light -- a decoy! The real one still lurks.");
        else
            setMessage("you strike from above for %d damage! %s slain! (+%d gold)",
                       damage, cleanName(target->name).c_str(), bounty);
        debugLogEvent(wasDecoy ? "MELEE airborne popped a doppelganger decoy"
                               : "MELEE airborne kill %s (dealt %d, +%d gold)",
                      cleanName(target->name).c_str(), damage, bounty);
        d->map[target->row][target->col].entity = NULL;
    }
    else
    {
        playSound(SFX_HIT);
        sameTurnGate();
        setMessage("you strike from above for %d damage! %s has %s health",
                   damage, cleanName(target->name).c_str(), monsterHpStr(*d, target).c_str());
        debugLogEvent("MELEE airborne hit %s for %d -> %d HP",
                      cleanName(target->name).c_str(), damage, target->HP);
        // b302 (owner): no counterstrike here -- the boss's melee riposte can't reach a flier
        // striking from above (bossCounterstrike now no-ops while airborne anyway).
    }
    maskAttackReveal(*d);
}

// Piercing melee: a weapon with a positive ATTR (stored in Item.special) drives its
// blade through the primary target into up to that many tiles further along the same
// line of attack. Ordinary weapons have ATTR 0 and return 0 (no pierce). The roll is
// taken fresh per swing so a 0+1d2 weapon pierces 1-2 tiles at random.
int meleePierce(const PC *pc)
{
    const Item &w = pc->equipment[WEAPON_SLOT];
    if (w.type == Weapon && (w.special.get_base() != 0 || w.special.get_spread() != 0))
        return w.special.roll();
    return 0;
}

// b785 (owner round-75 #21): how many tiles the AIMED reach thrust covers -- ONE number,
// derived from the weapon's own pierce ATTR: 1 + its top. The Skewering war pike (ATTR 1)
// drives 2 tiles (the owner's asked-for cut from the old reach-2-plus-run-through-1), the
// Halberd (ATTR 2..3) drives 4. Asked as a QUESTION, so unlike meleePierce it must not roll
// (b745: a life window needs both ends; an aim prompt needs a fixed answer). 0 = no thrust.
int playerThrustRange(const PC *pc)
{
    const Item &w = pc->equipment[WEAPON_SLOT];
    if (w.type == Weapon && (w.special.get_base() != 0 || w.special.get_spread() != 0))
    {
        return 1 + w.special.hi();
    }
    return 0;
}

// b694 (owner round-57): how far the player's MELEE actually threatens -- one honest number for
// anything that has to keep out of arm's way. Ordinary steel is adjacent-only; a piercing haft
// threatens its full b785 thrust range now, and the Soulsword's wave lands a 3x3 centred on
// the faced tile, which is two tiles of threat by another road. Ruthless gauntlets add
// the row they add to both.
int playerMeleeReach(const PC *pc)
{
    if (!pc)
    {
        return 1;
    }
    int thrust = playerThrustRange(pc);
    int reach = thrust > 0 ? thrust : (weaponIs(pc, "The Soulsword") ? REACH_ATTACK_DIST : 1);
    if (reach > 1 && hasRuthlessGauntlets(pc))
    {
        reach++; // b546/b651: the gauntlets lengthen a reach; they do not invent one
    }
    return reach;
}

// b546 (owner round-43): ruthless gauntlets -- see the header. hasRuthlessGauntlets gates every
// +1 pierce/row follow-through; ruthlessPierceCell resolves ONE such extra cell.
bool hasRuthlessGauntlets(const PC *pc) { return playerHasEquipped(*pc, "Ruthless gauntlets"); }
int ruthlessPierceCell(Dungeon *d, int r, int c, StrikeLedger &seen, int *slain, int *bounty)
{
    if (r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) { return 0; }
    Entity *e = EntityHere(*d, r, c);
    if (!e || e == (Entity *)d->player) { return 0; }
    Monster *m = (Monster *)e;
    if (m->dead || m->friendly || seen.has(m)) { return 0; } // partner ducks; no body cut twice
    seen.add(m);
    if (guardianAirborne(*m) || rollMonsterDodge(m, *d)) { return 0; } // slipped the follow-through
    bool preSneak = g_maskSneakHit; // the bonus reach must not re-arm the sneak callout the primary owns
    int dmg = applyPlayerAttackMods(d, m, max(1, calculateDamageToMonster(*d->player, false) * RUTHLESS_PIERCE_PCT / 100));
    g_maskSneakHit = preSneak;
    m->HP -= dmg;
    flagDamageFlash(m);
    if (m->HP <= 0)
    {
        int b = killEntity(m, d);
        if (bounty) { *bounty += b; }
        d->map[m->row][m->col].entity = NULL;
        if (slain) { (*slain)++; }
    }
    return dmg;
}

// b777 (owner round-71 #4): THE RUTHLESS CHAIN. "An attack that lands on an enemy adjacent to the
// player will continue into ANY enemy adjacent to that enemy." The gauntlets no longer drive a blow
// one tile further along a LINE -- geometry the player had to pre-arrange bodies into. They now
// follow the bodies: the follow-through leaves the struck foe on whatever side something else is
// standing, which is the difference between a +1 pierce and a butcher working a crowd.
//
// Two rules, both enforced HERE rather than at the five call sites (b716/b772's standing lesson --
// a bound written on the paths you happen to be thinking about is not a bound):
//   * the origin must be IN ARM'S REACH. A blow that landed two tiles out (a pike's lane, the far
//     ring of the Soulsword's wave) has nothing left to carry; the chain is the weight of your own
//     shoulder going through, and that only exists at contact range.
//   * a body is cut once per ACTION. The shared StrikeLedger the caller already keeps for its own
//     dedup is the same ledger the chain adds to, so the sweep and the chain cannot double up and
//     two origins cannot both carry into the foe standing between them.
// The chain is ONE HOP. It does not cascade from the bodies it carries into -- a room full of
// rabble would otherwise be one keypress.
void ruthlessChainFrom(Dungeon *d, int r, int c, StrikeLedger &seen, RuthlessChain &out)
{
    if (!d || !d->player || !hasRuthlessGauntlets(d->player)) { return; }
    if (max(abs(r - d->player->row), abs(c - d->player->col)) != 1) { return; } // not arm's reach
    for (int rr = r - 1; rr <= r + 1; rr++)
    {
        for (int cc = c - 1; cc <= c + 1; cc++)
        {
            if (rr == r && cc == c) { continue; }
            if (rr == d->player->row && cc == d->player->col) { continue; } // never your own cell
            Entity *e = (rr >= 1 && rr <= MAX_USE_ROW && cc >= 1 && cc <= MAX_USE_COL)
                        ? EntityHere(*d, rr, cc) : NULL;
            if (!e || e == (Entity *) d->player || e->dead) { continue; }
            if (((Monster *) e)->friendly) { continue; }        // the partner is never in the way
            if (seen.has((Monster *) e)) { continue; }          // already cut by this action
            // Remember the tile BEFORE resolving -- a slain body leaves the cell empty and the
            // flash would have nothing to paint. `pushed` rather than an unconditional pop: at
            // the array's cap nothing was pushed, and popping then would erase a real earlier hit.
            bool pushed = out.cellCt < RUTHLESS_CHAIN_MAX;
            if (pushed)
            {
                out.cellR[out.cellCt] = rr;
                out.cellC[out.cellCt] = cc;
                out.cellCt++;
            }
            int dmg = ruthlessPierceCell(d, rr, cc, seen, &out.slain, &out.bounty);
            if (dmg > 0) { out.hits++; out.dmg += dmg; }
            else if (pushed) { out.cellCt--; } // dodged or refused: don't light the tile
        }
    }
}

// b777: the chain's own report -- the flash, then ONE line however many bodies it took. Magenta,
// the gauntlets' own colour, so the follow-through never reads as the weapon's doing. b734's rule
// holds: it says the blow carried and how many it found, never what the extra cell was worth.
void ruthlessChainReport(Dungeon *d, const RuthlessChain &ch)
{
    if (ch.hits <= 0) { return; }
    flashChainCells(d, ch);
    sameTurnGate();
    if (ch.slain > 0 && ch.hits == 1)
    {
        setMessageColor(COLOR_MAGENTA, "your gauntlets carry the blow into the next body -- and it falls with the first! (+%d gold)",
                        ch.bounty);
    }
    else if (ch.slain > 0)
    {
        setMessageColor(COLOR_MAGENTA, "your gauntlets carry the blow on through %d more -- %d slain! (+%d gold)",
                        ch.hits, ch.slain, ch.bounty);
    }
    else if (ch.hits == 1)
    {
        setMessageColor(COLOR_MAGENTA, "your gauntlets carry the blow into the next body over!");
    }
    else
    {
        setMessageColor(COLOR_MAGENTA, "your gauntlets carry the blow on through %d more!", ch.hits);
    }
    debugLogEvent("RUTHLESS chain hit %d, slain %d, %d dmg, +%d gold", ch.hits, ch.slain, ch.dmg, ch.bounty);
}

// True if the named artifact occupies the melee weapon slot.
bool weaponIs(const PC *pc, const char *name)
{
    const Item &w = pc->equipment[WEAPON_SLOT];
    return w.type == Weapon && cleanName(w.name) == name;
}
// b321: the blade is The Soulsword now -- the vorpal names stay as internal history (AK_VORPAL,
// resolveVorpalCleave...); only the catalog identity and its texts changed.
bool hasVorpal(const PC *pc) { return weaponIs(pc, "The Soulsword"); }
bool hasDaisho(const PC *pc) { return weaponIs(pc, "Miyamoto's Daisho"); }
// b573 (owner round-45 #25) gave the descent's heavy bruisers (stone golem / cave troll /
// ogre bruiser) a landed-blow SHOVE. b795 (owner round-76): "take away knockback from
// titan-class monsters, give that effect to one of the ascent monsters" -- the shove now
// belongs to the CLOISTER BULL alone (the ascent's charging wall of muscle, where a blow
// that moves you is its whole identity). Still by name/kind: no trait bit spent.
bool monsterShoves(const Monster &m)
{
    if (m.friendly || m.isBoss) { return false; }
    return ascentKindOf(m) == ASC_BULL;
}

// b209/b214: the MULTISHOT fan's side-lane marks. Two rays swing PIXI_MULTI_ANGLE_DEG off
// the player->primary line, each sweeping a two-cell-wide lane out to the crossbow's
// range (rock stops a lane); the first live body in each is that side-bolt's mark.
// Shared by the targeting overlay (selectTarget, b214 -- the owner: show the second/third
// asterisks IN targeting mode, not just after the shot) and the volley's resolution
// (pixiMultishot in PlayerInput).
// b498 (owner round-37): the fan geometry, generalized -- two rays swing `angleDeg` off the
// player->(aimR,aimC) line. `exclude` (the center mark) never counts as a side hit. `out[s]` is
// the first live body in side lane s; `landR/landC` (optional) each ray's LANDING cell (that first
// body, or the last clear tile short of rock/range) -- the free-aim overlay draws those.
void pixiSideTargetsAt(Dungeon *d, int aimR, int aimC, int angleDeg, const Monster *exclude,
                       Monster *out[2], int *landR, int *landC)
{
    PC *pc = d->player;
    out[0] = out[1] = NULL;
    if (landR) { landR[0] = landR[1] = pc->row; }
    if (landC) { landC[0] = landC[1] = pc->col; }
    double th = atan2((double) (aimR - pc->row), (double) (aimC - pc->col));
    int maxDist = rangedMaxDist(pc);
    for (int s = 0; s < 2; s++)
    {
        double a = th + (s == 0 ? 1.0 : -1.0) * angleDeg * M_PI / 180.0;
        double dr = sin(a), dc = cos(a);
        for (int t = 1; t <= maxDist && !out[s]; t++)
        {
            int r = pc->row + (int) lround(dr * t), c = pc->col + (int) lround(dc * t);
            if (r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL)
            {
                break;
            }
            if (d->map[r][c].hardness != 0)
            {
                break; // the side-bolt buries itself in rock
            }
            if (landR) landR[s] = r; // last clear tile so far -- the free-aim landing mark
            if (landC) landC[s] = c;
            // two-wide: the ray's exact cell plus its neighbor across the minor axis
            int r2 = r, c2 = c;
            if (fabs(dr) > fabs(dc))
            {
                c2 = c + (dc >= 0 ? 1 : -1);
            }
            else
            {
                r2 = r + (dr >= 0 ? 1 : -1);
            }
            for (int k = 0; k < 2 && !out[s]; k++)
            {
                int rr = k == 0 ? r : r2, cc = k == 0 ? c : c2;
                if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                {
                    continue;
                }
                Monster *m = (Monster *) d->map[rr][cc].entity;
                if (!m || (Entity *) m == (Entity *) pc || m->dead || m->friendly || m->disguised)
                {
                    continue;
                }
                if (m == exclude || m == out[0])
                {
                    continue;
                }
                out[s] = m;
                if (landR) landR[s] = rr;
                if (landC) landC[s] = cc;
            }
        }
    }
}

void pixiSideTargets(Dungeon *d, const Monster *primary, Monster *out[2])
{
    pixiSideTargetsAt(d, primary->row, primary->col, PIXI_MULTI_ANGLE_DEG, primary, out, NULL, NULL);
}

// b223 (owner: "add targeting asterisks for every target that will get hit by a piercing
// bolt, like with the multishot"): enumerate the bodies the PIERCING IV lane would punch
// through -- the bodies PAST the primary, along the same Bresenham flight line the resolution
// walks (boltOverpenetrate, PlayerInput), up to `maxOut` of them (PIXI_PIERCE_BODIES - 1).
// Rock or the range cap ends the lane. Returns the count written into out[]. The overlay marks
// the potential path; the actual shot may see a body duck and the shaft fly on to the next.
int pixiPierceTargets(Dungeon *d, const Monster *primary, Monster *out[], int maxOut)
{
    PC *pc = d->player;
    int n = 0;
    int maxDist = rangedMaxDist(pc);
    int x = pc->col, y = pc->row;
    int x1 = primary->col, y1 = primary->row;
    int dx = abs(x1 - x), sx = x < x1 ? 1 : -1;
    int dy = -abs(y1 - y), sy = y < y1 ? 1 : -1;
    int err = dx + dy;
    bool past = false;
    while (n < maxOut)
    {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x < 1 || x > MAX_USE_COL || y < 1 || y > MAX_USE_ROW)
        {
            break; // off the map
        }
        if (max(abs(y - pc->row), abs(x - pc->col)) > maxDist)
        {
            break; // the bolt is spent
        }
        if (d->map[y][x].hardness != 0)
        {
            break; // buried in rock
        }
        if (x == x1 && y == y1)
        {
            past = true; // beyond the first mark from the next cell on
            continue;
        }
        if (!past)
        {
            continue;
        }
        Monster *m = (Monster *) d->map[y][x].entity;
        if (!m || (Entity *) m == (Entity *) pc || m->dead || m->friendly || m->disguised)
        {
            continue;
        }
        out[n++] = m;
    }
    return n;
}

// b213 (owner: "the enchantment table should appear in the spawn room of the layer that
// the crossbow was encountered in" -- the b209 floor-1 placement was a miscommunication):
// called the moment the runes wake, with the player STANDING on the crossbow's floor. The
// table rises in that floor's ARRIVAL room (the room holding the stair -- or first-light
// cell -- the player entered by, PC::arriveRow/Col): the nearest open, stair-free,
// item-free, unoccupied cell to the arrival point, preferring cells INSIDE the arrival
// room, then anywhere (degenerate layouts). The b212 lesson still applies: the away-gate
// floor re-roll would rebuild the layout under the table, so changeDepth exempts the
// table's floor from re-rolls while it stands (tableState 1).
// b217 (owner: "do not render crafting table until player has found it themself, they
// must light up the room it is in to see it"): the arrival room is already in the fog
// memory, so the rise would pop the '&' straight onto the player's map. Blank the cell's
// memory (unless they're watching it happen) -- the fog render only draws the table over
// a glyph the player has personally lit since the rise (Render.cpp gates on type != ' ').
// Batch 263 (owner: "the enchantment table makes a HOLE in the map where it spawns, making
// it obvious where it is. Keep the newly spawned table as a floor tile in map memory"): the
// b217 hide BLANKED the cell to unseen (' '/UNSEEN), which read as a gap in the otherwise-
// remembered arrival room -- a dead giveaway. Now the cell KEEPS its remembered floor; the
// tell is gone. Whether the '&' shows is tracked by PC::tableFound (set true the moment the
// player's own light touches the cell) rather than by blanking the fog memory.
static void pixiMarkTableUnfound(PC *pc, int rr, int cc)
{
    // Found immediately only if the player can SEE it rise (it materializes in plain view);
    // otherwise it waits in remembered floor until their light returns to the cell.
    pc->tableFound = (pc->visible[rr][cc].hardness == LIT_HARDNESS);
}

void pixiPlaceTable(Dungeon *d)
{
    PC *pc = d->player;
    pc->tableDepth = pc->depth;
    int r0 = clamp(pc->arriveRow, 1, MAX_USE_ROW), c0 = clamp(pc->arriveCol, 1, MAX_USE_COL);
    int room = roomIndexOf(*d, r0, c0); // -1 = corridor arrival (shouldn't happen: stairs
                                        // live in rooms) -- pass 0 then finds nothing, fine
    for (int pass = 0; pass < 2; pass++)
    { // pass 0: only cells in the arrival room; pass 1: anywhere on the floor
        for (int rad = 0; rad <= MAX_USE_COL; rad++)
        {
            for (int rr = r0 - rad; rr <= r0 + rad; rr++)
            {
                for (int cc = c0 - rad; cc <= c0 + rad; cc++)
                {
                    if (max(abs(rr - r0), abs(cc - c0)) != rad)
                    {
                        continue; // ring cells only: the nearest valid cell wins
                    }
                    if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                    {
                        continue;
                    }
                    if (pass == 0 && (room < 0 || roomIndexOf(*d, rr, cc) != room))
                    {
                        continue; // the owner's spec: IN the spawn room first
                    }
                    if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].item
                        || d->map[rr][cc].entity
                        || d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>')
                    {
                        continue; // (entity check also keeps it from rising under the player)
                    }
                    pc->tableRow = rr;
                    pc->tableCol = cc;
                    pixiMarkTableUnfound(pc, rr, cc);
                    debugLogEvent("PIXI table rises at d%d (%d,%d)%s (arrival %d,%d)",
                                  pc->tableDepth, rr, cc,
                                  pass == 0 ? " in the arrival room" : " outside the arrival room",
                                  r0, c0);
                    return;
                }
            }
        }
    }
    // degenerate: nowhere valid on the whole floor -- take the arrival cell itself so the
    // state machine stays consistent ('&' may sit on a stair; interaction still works).
    pc->tableRow = r0;
    pc->tableCol = c0;
    pixiMarkTableUnfound(pc, r0, c0);
    debugLogEvent("PIXI table fallback onto the arrival cell d%d (%d,%d)", pc->tableDepth, r0, c0);
}

// --- Miyamoto's Daisho: the two-blade exchange --------------------------------------
// Bumping a foe with the Daisho opens a short modal: each blade in turn (Kanesada the
// katana, then Kunihiro the wakizashi) either ATTACKS an adjacent foe of the player's
// choice or GUARDS against one, parrying its melee blows until the player's next action
// (see the bladeGuard parry in the monster-attack path). Choices are made at input time:
// guards take effect immediately (pure player state), attacks are recorded here and
// resolved by the normal melee branch so they share every attack mod, message, sound and
// bounty path. 'q' at any prompt abandons the whole exchange with no time spent (b198).
DaishoPlan g_daishoPlan;

bool keyToDir(int k, int *dr, int *dc)
{
    k = normalizeDirKey(k); // b793: every direction prompt hears arrows through this one funnel
    switch (k)
    {
    case '8': *dr = -1; *dc =  0; return true;
    case '2': *dr =  1; *dc =  0; return true;
    case '4': *dr =  0; *dc = -1; return true;
    case '6': *dr =  0; *dc =  1; return true;
    case '7': *dr = -1; *dc = -1; return true;
    case '9': *dr = -1; *dc =  1; return true;
    case '1': *dr =  1; *dc = -1; return true;
    case '3': *dr =  1; *dc =  1; return true;
    }
    return false;
}

// The gilded doppelganger's flash copies hound the player: called once per real-doppelganger
// action, each standing copy takes one greedy step toward the player. Copies are illusions --
// they never step ONTO the player and never strike (only the real body deals damage), but by
// chasing in lockstep they stay mixed in with it, so the player can't just wait for the one
// moving shape to give the real one away, nor trust that the body in front is the true one.
void moveChainmailDecoys(Dungeon *d)
{
    PC *pc = d->player;
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &dm = d->monsters[i];
        if (dm.dead || dm.artifactKind != AK_DUMMY)
            continue;
        // b682 (owner round-56 #9: "gilded doppelganger copies seem to have bad pathing logic ...
        // I waited for many turns and they did not approach"). The old step was greedy over three
        // offsets -- {dr,dc}, {dr,0}, {0,dc} -- which DEGENERATES: standing in the same row or the
        // same column as the player makes dc (or dr) zero, so all three collapse to a single
        // candidate and the third is the copy's own cell. One body in that one cell and the copy
        // stalls forever; the owner's log has two of them frozen at (7,92) and (7,93) with the
        // player two tiles away, because they were blocking each other's only move. Greedy also
        // had no answer to a corner at all.
        //
        // They climb the player's own non-tunneling distance map now -- the same map every smart
        // hunter uses, already rebuilt each player move -- over all EIGHT neighbours, so they path
        // around walls and around each other. A tie or a sideways step is allowed (<=, not <): an
        // illusion that shuffles is doing its job, and it is what lets a blocked copy slip past
        // the one in front instead of deadlocking against it.
        int **dist = d->nonTunnelDists;
        int here = (dist && dist[dm.row][dm.col] < INT_MAX) ? dist[dm.row][dm.col] : INT_MAX;
        int bestR = -1, bestC = -1, bestD = INT_MAX;
        for (int nr = dm.row - 1; nr <= dm.row + 1; nr++)
        {
            for (int nc = dm.col - 1; nc <= dm.col + 1; nc++)
            {
                if (nr == dm.row && nc == dm.col)
                    continue;
                if (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL)
                    continue;
                if (d->map[nr][nc].hardness != 0)
                    continue; // no phasing through rock
                if (d->map[nr][nc].entity)
                    continue; // don't pile onto another body...
                if (nr == pc->row && nc == pc->col)
                    continue; // ...and never onto the player (a copy lands no blow)
                // No distance map (a fresh floor, before the first player move): fall back to the
                // plain Chebyshev pull, which is at least never degenerate over eight neighbours.
                int cand = dist ? dist[nr][nc]
                                : max(abs(nr - pc->row), abs(nc - pc->col));
                if (cand < bestD)
                {
                    bestD = cand;
                    bestR = nr;
                    bestC = nc;
                }
            }
        }
        int hereRef = dist ? here : max(abs(dm.row - pc->row), abs(dm.col - pc->col));
        if (bestR >= 0 && bestD <= hereRef)
        {
            d->map[dm.row][dm.col].entity = NULL;
            dm.row = bestR;
            dm.col = bestC;
            d->map[bestR][bestC].entity = &dm;
        }
    }
}

// True while any of the gilded doppelganger's flash copies still stands: the whole lineup
// (copies AND the real one) hides its HP readout so the numbers can't out the real body.
bool chainmailDecoysActive(const Dungeon &d)
{
    for (int i = 0; i < d.numMons; i++)
        if (!d.monsters[i].dead && d.monsters[i].artifactKind == AK_DUMMY)
            return true;
    return false;
}

// A monster's HP for player-facing readouts (the target picker, post-hit damage lines):
// "?" for the doppelganger and its copies while the lineup stands, the number otherwise.
// b787 (owner round-75 #16): current OVER spawned -- "34/60" -- wherever the spawn baseline
// is known, so a readout says how wounded a body is, not just how big.
std::string monsterHpStr(const Dungeon &d, const Monster *m)
{
    if ((m->artifactKind == AK_CHAINMAIL || m->artifactKind == AK_DUMMY) && chainmailDecoysActive(d))
        return "?";
    char buf[24];
    if (m->spawnHP > 0)
        snprintf(buf, sizeof(buf), "%d/%d", m->HP, m->spawnHP);
    else
        snprintf(buf, sizeof(buf), "%d", m->HP);
    return buf;
}

// Low-health alarm: fires ONCE when HP crosses below LOW_HP_WARN_PCT of the ceiling --
// the sidebar HP readout flashes red (see drawSidebar) and the alarm tone plays. Re-armed
// once the player heals comfortably clear (10 points of % above the line), so it doesn't
// re-trigger on every hit of a low-HP slog but does on the next real dip.
void maybeLowHpAlarm(PC *pc)
{
    bool low = pc->HP > 0 && pc->HP < LOW_HP_WARN_HP;
    if (low && !pc->lowHpWarned)
    {
        pc->lowHpWarned = true;
        pc->lowHpFlashUntil = nowMs() + LOW_HP_FLASH_MS;
        playSound(SFX_LOWHP);
    }
    else if (!low && pc->HP >= LOW_HP_REARM_HP)
    {
        pc->lowHpWarned = false;
    }
}

// The player normally has just TWO ring fingers (RING_SLOT_A/B). The One Ring's curse
// (oneRingBound) is the only thing that unlocks the extra two slots (RING_SLOT_C/D) for its
// forced four-ring set; without it, slots C/D stay empty and unusable.
int lastUsableRingSlot(const PC *pc)
{
    return pc->oneRingBound ? RING_SLOT_LAST : RING_SLOT_B;
}

// Vision radius an equipped item contributes. A Light source adds its ATTR (special) base;
// the Gold-Laced Chainmail's gilded glow does the same despite being body armor.
int itemVisionBonus(const Item &it)
{
    if (it.type == Light)
        return it.special.get_base();
    if (cleanName(it.name) == "Gold-Laced Chainmail")
        return it.special.get_base();
    return 0;
}

// Recomputes the player's sight radius from scratch (batch 65, owner spec: LIGHT DOESN'T
// STACK -- a belt torch and a held torch light the same hall once, so only the LARGEST
// worn light radius counts). Non-light glows (the chainmail) still add on top, and bought
// vision upgrades are permanent. Every equip/unequip/throw path calls this instead of
// nudging visionDist incrementally (the nudges were what let two torches sum).
void recomputeVision(PC *pc)
{
    int bestLight = 0, glow = 0;
    for (int i = 0; i < EQUIP_SLOTS; i++)
    {
        const Item &it = pc->equipment[i];
        if (it.type == NONE)
            continue;
        int v = itemVisionBonus(it);
        if (v <= 0)
            continue;
        if (it.type == Light)
            bestLight = max(bestLight, v);
        else
            glow += v;
    }
    pc->visionDist = BASE_VISION + pc->visionUpgradesBought + bestLight + glow;
    // crown_ascent_v2: a latched Wick Leech drinks the lamp down to a sliver. This is the
    // b748 single radius site, so every light identity shrinks the same way; the latch
    // sites call recomputeVision + updateVisible the moment it settles or is torn away.
    if (pc->wickLeechIdx >= 0)
        pc->visionDist = max(1, pc->visionDist / ASC_LEECH_LIGHT_DIV);
}

// b748 (owner round-65): the three light identities that need a per-action pass. The other three
// are read where they matter -- the ghostflame's and the bright lantern's rules live in
// canSeePlayer (a light changes who can SEE, which is a sight question, not a turn effect), and
// the torch's identity is that it has none. Called once per player action from the turn loop, so
// each of these is a standing property of walking around with the thing lit, never a keypress.
void applyLightPassives(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->depth < 1) { return; } // the hub has nothing to reveal, follow, or glow through
    // THE PHOSPHORESCENT LANTERN: the cold algae-glow clings to what it touches, so everything
    // alive inside the pool shows through the rock around it. Refreshes the very field the old
    // 's' splash set (Monster::glowTurns), so the through-stone render needed no rework -- but
    // one action's worth at a time, so a foe that leaves the pool fades on its own next beat.
    // b769 (owner round-67 #10: "I like the idea... but it functions as a better chime of warning
    // right now"). It did, and the reason was one line. b748 wrote the identity as "everything
    // alive INSIDE THE POOL", but the test it shipped was a RADIUS -- so the lantern lit every
    // living thing within full vision distance in every direction, however many yards of solid
    // rock lay between, which is a 360-degree monster radar and strictly better than the chime's
    // vague '?' blip. Its own sibling, written in the same batch six lines below, already asks the
    // right question and even says why: "inside the pool is asked of the player's own lit map, not
    // of a radius: LIT_HARDNESS is exactly the set of cells this light reaches, walls already
    // accounted for". The phosphor asks it too now. A ray marks the rock cell it stops ON as lit
    // (rayCasting), so a body standing in the face of the wall beside you still shows through --
    // the rock AROUND your pool, which is the idea the owner likes. Anything deeper is dark again.
    if (playerHasEquipped(*pc, "Phosphorescent lantern"))
    {
        for (int i = 0; i < d->numMons; i++)
        {
            Monster &m = d->monsters[i];
            if (m.dead || m.disguised) { continue; } // a disguise is not a body to light up
            // b792 (owner round-76): the phosphor dust CLINGS inside the player's own smoke.
            // The smoke branch suppresses entity draws for the whole cloud, so a revealed
            // body used to flicker out the moment the bomb popped; a glowing one now stays
            // painted (the glow post-pass draws over the smoke) for as long as the cloud
            // stands and the lantern is worn -- re-armed here every action.
            if (pc->visible[m.row][m.col].hardness != LIT_HARDNESS
                && !inSmokeCloud(*d, m.row, m.col)) { continue; }
            m.glowTurns = max(m.glowTurns, 2); // 2, not 1: the render outlives the monster's own tick
        }
    }
    // THE LANTERN OF REVEALING: nothing keeps a secret inside it. A disguised mimic in the pool
    // is simply a monster standing there, and the gilded doppelganger's flash copies stop being
    // able to hide the real one (that half is a render rule -- see entityColor). Step out of the
    // pool and both tricks work again, which is what makes it a loadout answer and not a patch.
    if (playerHasEquipped(*pc, "Lantern of revealing"))
    {
        Monster *hidden = findDisguisedMimic(*d);
        // "Inside the pool" is asked of the player's own lit map, not of a radius: LIT_HARDNESS is
        // exactly the set of cells this light reaches, walls already accounted for.
        if (hidden && max(abs(hidden->row - pc->row), abs(hidden->col - pc->col)) <= pc->visionDist
            && pc->visible[hidden->row][hidden->col].hardness == LIT_HARDNESS)
        {
            hidden->disguised = false;
            hidden->aware = true;
            hidden->pinned = false;
            hidden->fearTurns = 0;
            hidden->noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
            d->map[hidden->row][hidden->col].item = NULL; // the bait was never real
            d->map[hidden->row][hidden->col].entity = (Entity *)hidden;
            sameTurnGate();
            setMessageColor(COLOR_CYAN,
                            "The shadowless light falls on the treasure and it FLINCHES -- a fearsome enemy stands uncovered!");
            debugLogEvent("LIGHT revealing lantern uncovered the mimic at (%d,%d)", hidden->row, hidden->col);
        }
    }
    // THE REARGUARD LANTERN: hung at the hip its hood faces backward, so every step drags a short
    // bar of hard light down the lane just walked, and pursuit that crosses it goes around where it
    // can and wades at half pace where it can't (b702's ward, re-laid by walking instead of by a
    // keypress and re-cut by b777 -- guardians, the boss and friendlies ignore it exactly as they
    // did). Only a MOVE lays it: swinging a sword does not swing the lantern. Stand still and it
    // burns out, so it buys a retreat, not a moat.
    if (playerHasEquipped(*pc, "Rearguard lantern") && pc->prevRow >= 0 && pc->prevCol >= 0
        && (pc->prevRow != pc->row || pc->prevCol != pc->col))
    {
        int dr = pc->prevRow - pc->row, dc = pc->prevCol - pc->col; // BACK down the lane, not ahead
        if (dr < -1) { dr = -1; } if (dr > 1) { dr = 1; }           // a swap/teleport can jump far:
        if (dc < -1) { dc = -1; } if (dc > 1) { dc = 1; }           // take the direction, not the leap
        d->beamWardCt = 0;
        int r = pc->row, c = pc->col;
        for (int step = 0; step < BULLSEYE_TRAIL_LEN; step++)
        {
            r += dr; c += dc;
            if (r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) { break; }
            if (d->map[r][c].hardness != 0) { break; } // the hood's light stops at the rock
            if (d->map[r][c].entity) { continue; }     // a tile already held was never a step to deny
            d->beamWardR[d->beamWardCt] = r;
            d->beamWardC[d->beamWardCt] = c;
            d->beamWardCt++;
        }
        d->beamWardTurns = d->beamWardCt > 0 ? BULLSEYE_TRAIL_TURNS : 0;
    }
}

// b755 (owner round-65): the Great Library verbs that are a standing state rather than a moment,
// run once per player action beside applyLightPassives.
void applyLibraryPassives(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->depth < 1) { return; }
    if (!playerHasEquipped(*pc, "The Ring of the Great Library")) { return; }
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &m = d->monsters[i];
        if (m.dead) { continue; }
        // SPECTER: the "made solid" window burns down one player action at a time (it is the
        // player's read that holds, so it is the player's clock that spends it).
        if (m.libBaredTurns > 0) { m.libBaredTurns--; }
        // STALKER: YOU FEEL IT BACK. A full card on the telepathic long-range hunters means the
        // hunter is never the only one who knows where the other is -- it shows through stone,
        // anywhere on the floor. Deliberately the mirror of what the class DOES rather than a
        // denial of it: the stalker keeps its telepathy, and now so do you. Reuses glowTurns, the
        // same through-rock render the phosphorescent lantern feeds.
        if (m.friendly || m.disguised) { continue; }
        if (monsterClassOf(m) != MC_STALKER) { continue; }
        if (!libVerbUnlocked(*pc, MC_STALKER)) { continue; }
        m.glowTurns = max(m.glowTurns, 2);
    }
}

// b757 (owner round-65): the blood fiend's SNOWBALL IS SPATIAL now. Standing in a pool of what it
// stole it re-drinks and keeps everything; dragged off its own blood, the stacks bleed back one step
// at a time. Run once per player action beside the other standing passes -- the decay is measured on
// the PLAYER's clock deliberately, so pulling the fight off the pool is what costs it, not merely
// waiting (b713's lesson: state which clock a fraction is measured on).
void applyFiendPools(Dungeon *d)
{
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &m = d->monsters[i];
        if (m.dead || m.artifactKind != AK_KAPPALA) { continue; }
        bool onPool = false;
        for (int si = 0; si < KAPPALA_STAIN_MAX && !onPool; si++)
        {
            if (d->stainTurns[si] > 0 && d->stainRow[si] == m.row && d->stainCol[si] == m.col)
            {
                onPool = true;
            }
        }
        if (onPool)
        {
            continue; // it is drinking again: nothing decays, and the pool's own timer runs on
        }
        // Off its blood: shed one STACK of what it took. guardState counts the stacks it has
        // banked (the fiend never used it for anything else), so the decay can never dig below what
        // it spawned with -- there is no baseline field to keep in step and nothing to drift. That
        // is what keeps this a DENIAL of the snowball rather than a way to make the fight trivial.
        if (m.guardState <= 0) { continue; }
        m.guardState--;
        StatRange fd = m.damage;
        fd.set_base(max(1, fd.get_base() - GUARD_KAPPALA_DMG_STEP));
        m.damage = fd;
        m.speed = max(1, m.speed - GUARD_KAPPALA_SPD_STEP);
        (void) FIEND_DECAY_STEP; // one stack per action IS the step (kept for the constant's note)
    }
}

// b759 (owner round-65): THE KEEPER OF THE ARCHIVES FILES A CARD ON YOU. It reads the loadout the
// player actually brought and answers the STRATEGY of it -- never by copying an item, never by
// negating one. Re-filed on every kill the player makes on its floor (the ledger it has counted
// since batch 113), and once the ledger is long enough it holds TWO pages open at once.
// The read is DERIVED from worn gear rather than from a list of item names: b721's lesson is that a
// written-out list of conditions goes stale, and a name list here would go stale on the next catalog
// addition. Mechanics are weighted first, exactly as the owner asked -- a loadout with real
// mechanics in it gets answered by mechanic; a loadout without gets answered by ITEM TYPE.
// Returns the card, or ARCHIVE_CARD_NONE if there is nothing worth filing.
static int archivesReadLoadout(const PC *pc, int avoid)
{
    int cand[ARCHIVE_CARD_COUNT], ct = 0;
    // -- mechanic-bearing reads first (the owner's "targeted mostly at items with mechanics") --
    if (itemBlocks(pc->equipment[OFFHAND_SLOT]))            { cand[ct++] = ARCHIVE_CARD_FEINT; }
    if (pc->equipment[RANGED_SLOT].type != NONE)            { cand[ct++] = ARCHIVE_CARD_CLOSE; }
    // -- then the two BUILD-SHAPE reads, which need no mechanic at all: this is the "broader
    //    understanding of the player's strategy... based on the item types the player has" half,
    //    and it is what keeps the keeper dangerous to a loadout of pure stat sticks --
    if (playerEvasionPct(*pc) >= ARCHIVE_DODGE_BUILD_PCT)   { cand[ct++] = ARCHIVE_CARD_READ; }
    {
        int def = 0;
        for (int i = 0; i < EQUIP_SLOTS; i++)
        {
            if (i == BELT_SLOT || pc->equipment[i].type == NONE) { continue; }
            def += pc->equipment[i].defense.get_base();
        }
        if (def >= ARCHIVE_ARMOR_BUILD_DEF) { cand[ct++] = ARCHIVE_CARD_MARGIN; }
    }
    if (ct == 0) { return ARCHIVE_CARD_NONE; }
    // Prefer a card it is not already holding, so a rotation actually rotates.
    int pick = -1;
    for (int tries = 0; tries < 8 && pick < 0; tries++)
    {
        int c = cand[generateValue(0, ct - 1)];
        if (c != avoid) { pick = c; }
    }
    return pick < 0 ? cand[0] : pick;
}

static const char *archivesCardLine(int card)
{
    switch (card)
    {
        case ARCHIVE_CARD_FEINT:
            return "The Keeper turns a page and studies your guard. \"...held high and to the right. Noted.\"";
        case ARCHIVE_CARD_CLOSE:
            return "The Keeper turns a page and studies the bow in your hands. \"A patient weapon. I am not patient.\"";
        case ARCHIVE_CARD_READ:
            return "The Keeper turns a page and watches how you move. \"You lean before you go. Everyone does.\"";
        case ARCHIVE_CARD_MARGIN:
            return "The Keeper turns a page and looks through your armor rather than at it. \"There is always a margin.\"";
        default:
            return "The Keeper turns a page, finds nothing worth writing down, and looks almost disappointed.";
    }
}

// Re-file the keeper's card(s). Called from killEntity's ledger hook, so a card turns on exactly the
// beat the player earns it -- the kill IS the page.
void archivesRefile(Dungeon *d, Monster *keeper)
{
    bool two = keeper->guardState2 >= ARCHIVE_TWO_CARD_KILLS;
    int first = archivesReadLoadout(d->player, ARCHIVE_CARD_NONE);
    int second = two ? archivesReadLoadout(d->player, first) : ARCHIVE_CARD_NONE;
    if (second == first) { second = ARCHIVE_CARD_NONE; }
    // guardState carries both cards (low nibble, high nibble): the keeper never used it for anything
    // else, and two nibbles is exactly enough for ARCHIVE_CARD_COUNT.
    keeper->guardState = (second << 4) | first;
    keeper->libBaredTurns = 0; // any marginalia in force is re-decided with the card
    if (first != ARCHIVE_CARD_NONE
        && d->player->visible[keeper->row][keeper->col].hardness == LIT_HARDNESS)
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "%s", archivesCardLine(first));
        if (second != ARCHIVE_CARD_NONE)
        {
            sameTurnGate();
            setMessageColor(COLOR_YELLOW, "%s", archivesCardLine(second));
        }
    }
    debugLogEvent("GUARD Archives filed cards %d/%d (ledger %d)", first, second, keeper->guardState2);
}

// True if the keeper is holding this card open right now.
bool archivesHolds(const Monster &keeper, int card)
{
    if (keeper.artifactKind != AK_ARCHIVES || keeper.dead) { return false; }
    return (keeper.guardState & 0xF) == card || ((keeper.guardState >> 4) & 0xF) == card;
}

// Is ANY living keeper on this floor holding the card? (The one-artifact-per-floor invariant means
// there is at most one keeper, but asking the floor keeps every call site to one line.)
bool archivesFloorHolds(const Dungeon &d, int card)
{
    for (int i = 0; i < d.numMons; i++)
    {
        if (archivesHolds(d.monsters[i], card)) { return true; }
    }
    return false;
}

// Marks a freshly-damaged entity so the renderer flashes it for a moment (see entityColor).
void flagDamageFlash(Entity *e) { e->damageFlashUntil = nowMs() + DAMAGE_FLASH_MS; }

// A vague, flavorful warning of a depth-9 boss's special powers, built from its BOSS_* mask.
// Deliberately cryptic -- it hints at what to expect without spelling the mechanics out.
std::string bossThreatHint(int props)
{
    std::string s;
    auto add = [&](const char *phrase)
    { if(!s.empty()) s += ", "; s += phrase; };
    if (props & BOSS_BYPASS_EVASION)
        add("its gaze tracks your every feint");
    if (props & BOSS_ENRAGE)
        add("every missile that strikes it only stokes its fury");
    if (props & BOSS_ACCURACY_HP)
        add("it is bloated with unnatural vigor");
    if (props & BOSS_COPY_BOOSTS)
        add("it wears your own might like a stolen cloak");
    if (props & BOSS_COUNTERSTRIKE)
        add("it coils, hungry to answer every blow");
    if (props & BOSS_INVIS)
        add("it flickers at the very edge of sight");
    if (props & BOSS_STUN)
        add("its blows look skull-rattling");
    return s;
}

// Majora's Mask sneak bonus: while the player is invisible, a strike on an UNAWARE monster deals
// +MASK_SNEAK_BONUS_PCT% damage. Whether the blow GIVES THE PLAYER AWAY is decided separately and
// once per attack by maskAttackReveal (every onlooker in sight rolls, not just this target), so
// this only computes the damage. Returns the (possibly boosted) damage -- or the b326 PARRY
// sentinel -1, which the sole caller (applyPlayerAttackMods) turns into a clean 0-damage
// whiff before any rider can put points back on it.
// b343: did THIS body's blow carry the sneak bonus? g_maskSneakHit is per-ACTION (a sweep's
// first body can set it and leave it set for the second body's crit roll), so the crit rider
// reads this per-blow flag instead -- reset at the top of every applyMaskSneak call.
static bool g_sneakBlow = false;
// b528 (owner round-41): did the sneak that just landed land on Master Kohga? He gets his own
// theatrical callout instead of the plain "sneakstrike did bonus damage" line -- melee via
// announceSneakStrike, ranged via announceKohgaRangedSneak. Set in applyMaskSneak when the sneak
// lands on an AK_MAJORA target; consumed (cleared) by whichever announce fires.
static bool g_sneakKohga = false;
// b544 (owner round-43): the player behind the readied-blow-on-Kohga callout, stashed here when
// applyMaskSneak flags g_sneakKohga (it has the Dungeon; announceSneakStrike, which prints the
// line, takes no args) so the theatrical text can name the weapon in hand / a food being eaten.
static PC *g_sneakKohgaPC = NULL;
// b544: index of the last Kohga readied-blow line shown, so repeated hide-and-ambush cycles never
// reuse the same one twice running (owner: "ensure a different text is chosen each time").
static int g_kohgaSneakTextLast = -1;
// b556 (owner round-45): forward decl -- the Kohga "take out your food" callout reuses the
// hotpot's real-meal filter (defined lower in this file) so it never names a smoke bomb.
static bool edibleForBroth(const std::string &nm);
// b344: the hidden dagger's opener asks for the whole sneakstrike package on a foe that may
// well be staring right at the wielder -- the blade is the surprise, not the approach.
// b731 (owner round-63 #8): the reaper's-shroud remainder that the blow currently resolving
// broke off. applyMaskSneak clears reaperTurns before the damage lands (so a non-lethal hit
// really does end the veil); if the blow turns out to be a kill, applyPlayerAttackMods adds
// this back to the fresh grant, so a chain of kills STACKS instead of resetting to three.
static int g_reaperCarry = 0;
bool g_forceSneakBlow = false;
bool g_fleetStep = false; // b373: see TurnInternal.hpp
bool playerHasFleetStep() { return g_fleetStep; } // b516: sidebar readout (TurnHandler.hpp)
int applyMaskSneak(Dungeon *d, Monster *target, int dmg)
{
    g_sneakBlow = false;
    // b835: THE predicate, asked before anything below consumes what it reads (the forced
    // opener, the shroud). Its shroud road is closed on a body that sees through the cloth.
    bool sneak = playerSneakOn(*d, target);
    bool forced = g_forceSneakBlow;
    g_forceSneakBlow = false;
    // b564 (owner round-45 #27): a blow struck while the reaper's shroud hides you is a
    // sneakstrike -- same bonus/callout -- and STRIKING breaks the shroud (reaperTurns cleared
    // here, before applyPlayerAttackMods' kill block can RE-grant it on a fresh kill).
    // b835: it breaks on ANY blow, a Nazgul's included -- only the ambush is withheld there.
    bool reaperStrike = d->player->reaperTurns > 0;
    // b731 (owner round-63 #8): if this blow turns out to be a KILL, the window it just broke is
    // owed back on top of the fresh grant rather than thrown away. The clear has to happen HERE
    // (before the damage resolves) so the veil really does break on a non-lethal hit, so the
    // remainder is carried in a one-blow static and consumed by the grant in
    // applyPlayerAttackMods. Cleared unconditionally at the top of every call, so a blow that
    // does not kill leaves nothing behind for the next one to pick up.
    g_reaperCarry = reaperStrike ? d->player->reaperTurns : 0;
    if (reaperStrike) { d->player->reaperTurns = 0; }
    // b323 (owner): a strike from the SKY on a foe that never knew you were up there is a
    // sneakstrike too -- same bonus, same callout (an unaware target under a flier).
    if (sneak)
    {
        // b326 (owner): the ronin shade PARRIES the first masked sneakstrike -- twin blades
        // read the air itself. The whole blow turns aside, it snaps aware, and the
        // once-per-body flag keeps only the FIRST ambush free (a re-hidden player's second
        // try lands like any sneak). The sky-strike stays parryable-proof: masks only.
        if (playerMaskInvisible(*d->player) && target->artifactKind == AK_DAISHO
            && !target->roninParried)
        {
            target->roninParried = true;
            target->aware = true;
            playSound(SFX_DODGE);
            sameTurnGate();
            setMessageColor(COLOR_CYAN, "the ronin shade's blade flicks out and turns your sneakstrike ASIDE -- it was never fooled!");
            debugLogEvent("GUARD ronin shade parried the mask sneakstrike");
            return -1;
        }
        dmg = dmg * (100 + MASK_SNEAK_BONUS_PCT) / 100;
        // b696 (owner round-58 #3): the sneakstrike left no trace in the log, so a report of
        // "every blow was a sneakstrike" could only be argued from damage numbers. Name the
        // SOURCE -- the four roads here look identical on screen and answer to different bugs.
        debugLogEvent("SNEAK %s on %s -> %d dmg",
                      forced ? "forced (opener/pin)"
                             : (reaperStrike && !monsterPiercesShroud(*target, *d)) ? "reaper's shroud"
                             : d->player->flying > 0 ? "from above" : "unseen (mask)",
                      cleanName(target->name).c_str(), dmg);
        g_maskSneakHit = true; // remember so the caller can announce the sneakstrike once
        g_sneakBlow = true;    // b343: and so this blow's crit roll gets the sneak bonus
        g_sneakKohga = (target->artifactKind == AK_MAJORA); // b528: Kohga's own callout, re-read per sneak
        if (g_sneakKohga) { g_sneakKohgaPC = d->player; } // b544: remember who's swinging, for the flavor
    }
    return dmg;
}

// Surfaces the Majora's Mask sneak-strike feedback once per attack action: if any sneak bonus
// landed this attack (g_maskSneakHit), play the heavier SFX_SNEAK thud and show the callout
// (gated after the damage line so both are readable). Clears the flag. No-op otherwise.
void announceSneakStrike()
{
    if (!g_maskSneakHit)
        return;
    g_maskSneakHit = false;
    playSound(SFX_SNEAK);
    sameTurnGate();
    if (g_sneakKohga)
    { // b528 (owner round-41): the readied MELEE blow on a revealed Master Kohga gets his beat.
        g_sneakKohga = false;
        // b544 (owner round-43): one of four theatrical lines, chosen at random and never the same
        // one twice running. Variant 1 names the weapon in hand; variant 3 (only when the player is
        // actually carrying food) names the food being eaten; variants 0/2 need neither.
        PC *pc = g_sneakKohgaPC;
        std::string weapon = "your fists";
        if (pc && pc->equipment[WEAPON_SLOT].type != NONE)
            weapon = cleanName(pc->equipment[WEAPON_SLOT].name);
        std::string food;
        if (pc)
        {
            for (int i = 0; i < pc->itemCt; i++)
            {
                // b556 (owner round-45): only name an ACTUAL meal -- the "raise it to your mouth"
                // line was firing for a smoke bomb (a Food-TYPED utility item you'd never eat).
                // edibleForBroth() is the same real-meal filter the hotpot uses.
                if (pc->inventory[i].type == Food && edibleForBroth(cleanName(pc->inventory[i].name)))
                {
                    food = cleanName(pc->inventory[i].name);
                    break;
                }
            }
        }
        int variants[4], nv = 0;
        variants[nv++] = 0;
        variants[nv++] = 1;
        variants[nv++] = 2;
        if (!food.empty()) { variants[nv++] = 3; } // the food line only when there IS food
        int pool[4], np = 0;
        for (int i = 0; i < nv; i++)
        {
            if (variants[i] != g_kohgaSneakTextLast) { pool[np++] = variants[i]; }
        }
        if (np == 0) { pool[np++] = variants[0]; } // only one option existed: reuse it
        int choice = pool[generateValue(0, np - 1)];
        g_kohgaSneakTextLast = choice;
        switch (choice)
        {
        case 1:
            setMessageColor(COLOR_MAGENTA, "You absentmindedly walk past the cowardly master and present your back squarely to him -- you hear a slight rustle behind you, duck, and swing %s around with savage precision!", weapon.c_str());
            break;
        case 2:
            setMessageColor(COLOR_MAGENTA, "You stop and rummage through your bag, pretending to pay the fat peeler no mind. He raises his arm to strike... but little does he know there's a small reflective tag on your bag in which you've been watching him all along! You dodge perfectly and strike down with savage precision!");
            break;
        case 3:
            setMessageColor(COLOR_MAGENTA, "You sit down sideways to the gluttonous ninja and contentedly take out %s. As you raise it to your mouth, you watch him closely out of the corner of your eye -- he strikes, and you roll out of the way, swinging a blow around with savage precision!", food.c_str());
            break;
        default:
            setMessageColor(COLOR_MAGENTA, "As you approach to strike the Big Banana, he leaps at you suddenly, not realizing his element of surprise is gone -- you dodge, and your readied blow lands with savage precision!");
            break;
        }
        return;
    }
    setMessageColor(COLOR_MAGENTA, "Your sneakstrike did bonus damage!");
}

// b528 (owner round-41): the RANGED sneakstrike callout for a revealed Master Kohga -- the
// nonchalant feint, then the whip-around shot, worded for whatever's in hand: a thrown glaive
// ("twirl a glaive absentmindedly"), a hand-flung knife, or a bow drawn on its ammo. Returns
// true (consuming the sneak flags so the generic announceSneakStrike no-ops) when it was in fact
// a Kohga ranged sneak; false otherwise so the caller can fall back to the ordinary callout.
bool announceKohgaRangedSneak(PC *pc, int shotType)
{
    if (!g_maskSneakHit || !g_sneakKohga)
        return false;
    g_maskSneakHit = false;
    g_sneakKohga = false;
    playSound(SFX_SNEAK);
    sameTurnGate();
    std::string wname = pc->equipment[RANGED_SLOT].type != NONE
                            ? cleanName(pc->equipment[RANGED_SLOT].name) : std::string();
    if (wname == "The Glaive Lord's Quartet")
    {
        setMessageColor(COLOR_MAGENTA, "You twirl a glaive absentmindedly, eyes drifting to the far wall... then whip around and hurl it at Kohga! It lands savagely!");
    }
    else
    { // a bow drawn on its ammo -- singularize ammoName's plural for the callout, pick the article
        std::string am = ammoName(shotType);
        if (am == "throwing knives") { am = "throwing knife"; }
        else if (!am.empty() && am[am.size() - 1] == 's') { am.erase(am.size() - 1); }
        bool vowel = !am.empty() && (am[0] == 'a' || am[0] == 'e' || am[0] == 'i' || am[0] == 'o' || am[0] == 'u');
        setMessageColor(COLOR_MAGENTA, "You nonchalantly nock %s %s and pull it to full draw at the wall... then whip around and fire it at Kohga! It lands savagely!",
                        vowel ? "an" : "a", am.c_str());
    }
    return true;
}

// EVERY player-attack damage number funnels through here (all three melee modes, the ranged
// shot, and the airborne strike): the Majora's-Mask sneak bonus first, then the artifact
// guardians' defensive tricks and on-hit reactions. Called AFTER the dodge roll and BEFORE
// the damage is applied, so `target->HP` is still the pre-blow value.
// Batch 187 (owner: "give 20% extra damage on the turn after evading an attack to that
// particular monster"): every player-evasion proc calls this with the whiffing attacker.
// Latest dodge wins the slot -- the opening is in the player's read of ONE foe's lunge.
void primeEvadeCounter(PC *pc, Monster *mon, int actions)
{
    pc->evadePrimeMon = mon;
    pc->evadePrimeLeft = actions;
    // b380: the whiff that primes the counter also marks the attacker -- and the mark OUTLIVES
    // the one counter: every player attack against it tears +BURR_SNAG_DMG_PCT% until the foe
    // lands a blow and shakes free (cleared at the melee/archer HP-apply seams).
    // b563 (owner round-45 #24): the "dodge into extra damage" identity moved OFF the (now
    // removed) brigandine of burrs and ONTO the cloak of shadows -- a blow lost in the shadows
    // is answered surely and savagely. The Monster::burrSnagged flag is reused verbatim.
    if (mon && !mon->burrSnagged && playerHasEquipped(*pc, "Cloak of shadows"))
    {
        mon->burrSnagged = true;
        sameTurnGate();
        // b783 (owner round-75): "loses your blow" read as broken grammar -- it is the FOE
        // who loses sight of YOU. Say that.
        setMessageColor(COLOR_MAGENTA, "%s loses you in the shadows -- MARKED!",
                        cleanName(mon->name).c_str());
        debugLogEvent("SHADOW %s marked -- its whiff lost in the dark", cleanName(mon->name).c_str());
    }
}

// b376 (owner: "change miss counterstrike to have perfect accuracy rather than a damage
// boost"): while the opening holds, the player's answer against the primed foe CANNOT be
// slipped. Every dodge read for a player attack defers to this -- rollMonsterDodge
// internally, and the flat projectile-reads (deadeye/Leo/gargoyle/REFLEX) at their call
// sites, which bypass rollMonsterDodge. The prime is still SPENT in applyPlayerAttackMods
// on the landed hit, where a brigandine of burrs adds its tearing bonus.
bool evadeCounterAimed(const PC &pc, const Monster *mon)
{
    return pc.evadePrimeLeft > 0 && mon == pc.evadePrimeMon;
}

// b628 (owner round-51 #7: "enemies hit with retiarius's net cannot dodge, even reflex
// monsters"): a foe wrapped in the cords has nowhere to slip TO -- the net's whole promise.
// This is now the predicate every dodge DECISION defers to: rollMonsterDodge internally, and
// the flat projectile-reads (deadeye/Leo/gargoyle/REFLEX) at their call sites, which bypass
// that roll entirely and so were the only way a netted foe could still duck a shot.
// (evadeCounterAimed keeps its narrow meaning -- applyPlayerAttackMods spends the prime by it.)
// b631 (owner round-51 #1): is the bastion plate's LINE up? Its wearer must be planted --
// stoodGround means the last resolved action was anything but a step. TurnHandler's monster
// move filter reads this; the plate's small brace DEF (calculateDamageToPlayer) uses the same
// two conditions.
bool playerBastionLine(const Dungeon &d)
{
    return d.player && d.player->stoodGround && playerHasEquipped(*d.player, "Armor with Drake's likeness");
}

// b646 (owner round-53): the jar of sand's freeze STOPS this monster dead. Ordinary foes are
// stopped; a GUARDIAN is only dragged to half pace (see the monster loop), so it still fights
// its own beats. A stopped body cannot read a blow and cannot answer one.
bool jarStopped(const PC &pc, const Monster *mon)
{
    return mon && pc.frozenHeartTurns > 0 && mon->artifactKind == AK_NONE;
}

bool monsterCannotEvade(const PC &pc, const Monster *mon)
{
    // b764 (owner round-67 #5): a foe LOCKED UP by the shrike's charm cannot dodge either. The
    // charm's whole promise is that terror roots it where it stands for the beat; a rooted body
    // sliding out from under a swing reads as the charm not having worked. fearFrozen is the
    // charm's own flag (the plain `frozen` count is shared with the rod, the quake, the harpoon
    // and the glove slam), so this touches nothing but the terror.
    return evadeCounterAimed(pc, mon) || mon->nettedTurns > 0 || jarStopped(pc, mon)
           || (mon->fearFrozen && mon->frozen > 0);
}

// b409 (owner): Master Kohga's naming banner, factored out of the ambush eruption so every
// reveal path speaks it identically and exactly once (guardHintShown latches it). The caller
// shows its own lead-in first (the sneakstrike line, "caught dead to rights", the glaive's
// killer-instinct line), then this names the foe and its treasure.
void mimicFearsomeBanner(Monster *mim)
{
    if (mim->guardHintShown)
        return;
    mim->guardHintShown = true;
    sameTurnGate();
    setMessageColor(COLOR_RED, "This is a fearsome enemy... it seems to guard a great treasure.");
    messageWaitMore();
    setMessageColor(COLOR_RED, "%s", guardianHint(*mim).c_str());
}

// b424 (owner round-32: "when player sees guardian, fearsome monster text doesn't always
// display", filed alongside the Gary defect): ONE guardian's banner, factored out of the
// postlude sighting scan so the scan, Gary's off-screen send-out shout, and a guardian
// archer's first arrow all speak it identically. Latches guardHintShown; no-op if shown.
void announceGuardianNow(Dungeon &d, Monster &gm)
{
    if (gm.dead || gm.guardHintShown || gm.artifactKind == AK_NONE || gm.artifactKind == AK_DUMMY)
        return;
    gm.guardHintShown = true;
    playSound(SFX_NOTICE);
    sameTurnGate();
    // b224 (owner: "guardian/event text for a layer should ignore the stacked-text
    // protocol for dramatic effect"): the entrance banner shows solo, never folded
    // into the monster-phase box (setMessageDramatic gates each line on its own).
    if (gm.artifactKind == AK_ARCHIVES)
    { // Batch 124 (owner): the Keeper was already announced from afar on arrival
      // -- meeting it face to face, report how much it has LEARNED, not the hint.
        setMessageDramatic(COLOR_RED,
                        "the Keeper has studied your techniques %d time%s -- it will be that much harder to take down.",
                        gm.guardState2, gm.guardState2 == 1 ? "" : "s");
    }
    else if (gm.artifactKind == AK_BLASTOISE)
    { // Batch 125 (owner): Gary's Pokemon get their OWN read, not the fearsome banner.
        setMessageDramatic(COLOR_BLUE, "You sense: this foe has many degrading tricks up its sleeve");
    }
    else if (gm.artifactKind == AK_MEWTWO)
    {
        setMessageDramatic(COLOR_MAGENTA, "You sense: it is extremely powerful, but frail.");
    }
    else if (d.ascentPhase != ASCENT_NONE)
    { // b791 (owner round-76): an ascent warden carries NOTHING (guardItemIdx -1) -- the
      // treasure line was a lie on every layer. It bars the way; say that instead.
        setMessageDramatic(COLOR_RED, "This is a fearsome enemy... it stands between you and the open sky.");
        setMessageDramatic(COLOR_RED, "%s", guardianHint(gm).c_str());
    }
    else
    {
        setMessageDramatic(COLOR_RED, "This is a fearsome enemy... it seems to guard a great treasure.");
        setMessageDramatic(COLOR_RED, "%s", guardianHint(gm).c_str());
    }
    // Batch 165 (owner): ONE banner for the whole Final Wave -- the sighting
    // latches guardHintShown across every zombie at once (so the 20-30 bodies
    // don't each fire the banner), and that same latch is the horde's release cue.
    if (gm.artifactKind == AK_WAVE)
        for (int wj = 0; wj < d.numMons; wj++)
            if (d.monsters[wj].artifactKind == AK_WAVE)
                d.monsters[wj].guardHintShown = true;
    debugLogEvent("GUARD %s sighted at (%d,%d) HP %d",
                  cleanName(gm.name).c_str(), gm.row, gm.col, gm.HP);
}

// b424: the sighting scan itself, factored from the player postlude and now ALSO run just
// before the player's input is taken -- a guardian that stepped into view during the
// monster phase banners BEFORE the player's next action, not one action late (and a fast
// one that ducks back out of the light no longer skips its banner entirely). Disguised
// bodies still announce only through their ambush; the bait-flash tell rides along here.
void announceGuardianSightings(Dungeon &d)
{
    for (int gi = 0; gi < d.numMons; gi++)
    {
        Monster &gm = d.monsters[gi];
        if (gm.artifactKind == AK_NONE || gm.artifactKind == AK_DUMMY)
            continue;
        // b320 (owner): Master Kohga's costume slips -- the FIRST time his bait
        // item enters the player's sight it blinks red once (quick, non-blocking).
        // The hint itself still waits for his ambush; this is the fair tell.
        if (gm.disguised && !gm.baitFlashed && !gm.dead
            && d.player->visible[gm.row][gm.col].hardness == LIT_HARDNESS)
        {
            gm.baitFlashed = true;
            flagBaitFlash(gm.row, gm.col);
            debugLogEvent("GUARD Kohga's bait blinked red at (%d,%d)", gm.row, gm.col);
        }
        if (gm.dead || gm.disguised || gm.guardHintShown)
            continue;
        // b664 (owner round-54): a Meta Knight still held off-stage announces nothing -- his
        // banner is part of the entrance the arena plays when the player walks in.
        if (mkHeldOffstage(d, &gm))
            continue;
        if (d.player->visible[gm.row][gm.col].hardness != LIT_HARDNESS)
            continue;
        announceGuardianNow(d, gm);
    }
}

// b592 (owner round-46 #10): a VENOMOUS monster is immune to the player's poison -- it laughs off
// the venom (once, in green) and the caller skips applying it. Guards every player-poison site.
bool monsterShrugsVenom(Dungeon *d, const Monster *t)
{
    if (!(t->traits & VENOMOUS) || t->dead)
        return false;
    sameTurnGate();
    setMessageColor(COLOR_GREEN, "%s scoffs at your venom -- it's unaffected!", cleanName(t->name).c_str());
    return true;
}

int applyPlayerAttackMods(Dungeon *d, Monster *target, int dmg, int extraCritPct, bool ranged)
{
    g_firstBloodHit = false; // b487: recomputed per blow (the barbute opener sets it below)
    // Gary the champion (batch 114): the blanket net for EVERY player damage path that
    // routes through here (melee, shots, off-hand, sweeps, cleaves) -- nothing touches
    // him while his Pokemon stand. Checked first so no side effect fires on the whiff.
    // b449 (owner round-34): Leo won't be chipped from the doorway -- he's untouchable until the
    // player steps onto his stage. (Off-stage he stands and watches; see calculateNextCell.)
    // b839: both through championGlances, the one question every OTHER damage road asks too.
    if (championGlances(d, target, dmg, ranged ? "a shot" : "a blow", true))
    {
        return 0;
    }
    // b373: the crimson war-cloak pays on foes that already KNOW the wearer -- read the
    // awareness BEFORE the flier/veil blocks below mark this target, so a strike from
    // stealth still counts as the unannounced first blow it is.
    bool wasAware = target->aware;
    // A shell-smashed Blastoise's cracked guard (batch 114): +50% player damage per smash.
    if (target->artifactKind == AK_BLASTOISE && target->guardState > 0)
        dmg += dmg * (target->guardState * 50) / 100;
    // Striking any member of a horde releases that whole horde from its room-hold: the
    // swarm has been engaged, so it may now pour out after the player (batch 44). The Final
    // Wave is EXEMPT (batch 155): it holds until the player draws first blood (a KILL, not a
    // hit), released by the wave handler in runGame instead.
    if ((target->traits & PACK) && target->artifactKind != AK_WAVE)
        for (int i = 0; i < d->numMons; i++)
        {
            Monster &mm = d->monsters[i];
            if (!mm.dead && mm.hordeHeld && (mm.traits & PACK)
                && cleanName(mm.name) == cleanName(target->name))
                mm.hordeHeld = false;
        }
    // b511 (owner round-40): the readied blow against a pinned, unmasked Master Kohga (caught
    // by INSPECTION, not sight -- findDisguisedMimic's pin) is a sneakstrike in its own right:
    // he never saw it coming. Route it through the mask's own sneak package (bonus damage,
    // bonus crit chance, the callout) instead of a bespoke multiplier. target->aware was
    // already forced true at the inspection, so applyMaskSneak's normal !aware gate would
    // otherwise miss it -- force it through. The jaw's grip (pinnedByJaw) is unrelated and
    // stays a clean, bonus-free guaranteed hit.
    if (target->pinned && !target->pinnedByJaw)
        g_forceSneakBlow = true;
    // (b710, owner round-60 #1: "the gatito blade implementation was misinterpreted -- it should
    // act exactly like the hidden dagger ... it should not give the player's first hit with their
    // primary melee weapon any buff". b604 read the hidden dagger's OPENER as a rider on whatever
    // main weapon was wielded, and b696 then bolted a cooldown onto that misreading to slow it
    // down. Both are gone: the opener belongs to the blade's OWN 's' stab, where the dagger
    // always kept it, and it lives in PlayerInput's off-hand stab path now. hiddenDaggerOpened
    // still marks the body, so a foe can only be opened once either way.)
    dmg = applyMaskSneak(d, target, dmg);
    if (dmg < 0)
    {
        return 0; // b326: the ronin shade parried -- nothing lands and no rider revives it
    }
    // b343 (owner): a sneakstrike also finds vitals -- +MASK_SNEAK_CRIT_PCT on this blow's
    // crit roll below, past the cap like the warbow's rider (an unguarded back has no cap).
    if (g_sneakBlow)
    {
        extraCritPct += MASK_SNEAK_CRIT_PCT;
    }
    // b323: any foe HURT by a flier now KNOWS what hangs overhead -- it hunts (a bloon), flees
    // (an intelligent knower), or mills beneath; an archer knower may shoot back at -30 acc.
    // (Set AFTER applyMaskSneak so the first blow from the sky still reads as the ambush.)
    if (d->player->flying > 0)
    {
        target->knowsFlier = true;
        target->aware = true;
    }
    // b324: the One Ring's veil -- being STRUCK pins the veiled player, sightline or not
    // (the onlookers' reveal lives in maskAttackReveal). This foe hunts the unseen for real.
    if (d->player->ringVeil && !target->friendly)
    {
        target->knowsVeiled = true;
        target->aware = true;
    }
    // b402 (owner: "same idea that applies to cloak of levitation should apply to majora's
    // mask"): a strike from behind the mask leaves an INTELLIGENCE foe KNOWING something is
    // there -- it holds that scent (maskMemory) for MASK_MEMORY_TURNS of its own actions past
    // the moment it loses sight, so ducking behind a wall no longer hands back a free
    // sneakstrike on the next lean-out. Set AFTER applyMaskSneak so THIS blow still lands as
    // the ambush; the memory only bites the pop-outs that follow. Refreshed by each fresh hit.
    if (playerMaskInvisible(*d->player) && (target->traits & INTELLIGENCE) && !target->friendly)
    {
        target->maskMemory = MASK_MEMORY_TURNS;
    }
    // b442 (owner round-34): a masked HIT always gives the player away to the STRUCK foe --
    // 100% notice. Onlookers keep their MASK_NOTICE_PERMILLE roll (in maskAttackReveal, which
    // skips already-aware monsters, so this one won't double-roll). Set AFTER applyMaskSneak so
    // THIS blow still lands as the ambush; the target snaps aware for whatever comes next.
    if (playerMaskInvisible(*d->player) && !target->friendly)
    {
        target->aware = true;
    }
    // b329 (owner): The Soulsword severs the Witch-King's strings. A blow on a BENT thrall
    // (preBentSpeed>0 -- Sturm's black-hole banner rides the same bookkeeping, so his
    // thralls cut free too) restores that mind on the spot; and wounding the Witch-King
    // HIMSELF to half his spawn strength snaps every thread on the floor at once.
    if (weaponIs(d->player, "The Soulsword"))
    {
        if (target->preBentSpeed > 0)
        {
            target->traits &= ~target->wraithAddedTraits;
            target->traits |= target->wraithStripped; // b581 (#15): ERRATIC restored
            StatRange od = target->damage;
            od.set_base(target->preBentDmgBase);
            target->damage = od;
            target->speed = target->preBentSpeed;
            target->preBentSpeed = 0;
            target->preBentDmgBase = 0;
            target->wraithAddedTraits = 0;
            target->wraithStripped = 0;
            sameTurnGate();
            setMessageColor(ORANGE_PAIR, "The Soulsword cuts the black thread -- %s's mind is its own again!",
                            cleanName(target->name).c_str());
            debugLogEvent("SOUL severed the bend on %s", cleanName(target->name).c_str());
        }
        if (target->artifactKind == AK_ONE_RING && target->spawnHP > 0
            && (target->HP - dmg) * 2 <= target->spawnHP)
        {
            int freed = 0;
            for (int i = 0; i < d->numMons; i++)
            {
                Monster &om = d->monsters[i];
                if (om.dead || om.preBentSpeed <= 0)
                {
                    continue;
                }
                om.traits &= ~om.wraithAddedTraits;
                om.traits |= om.wraithStripped; // b581 (#15): ERRATIC restored
                StatRange od = om.damage;
                od.set_base(om.preBentDmgBase);
                om.damage = od;
                om.speed = om.preBentSpeed;
                om.preBentSpeed = 0;
                om.preBentDmgBase = 0;
                om.wraithAddedTraits = 0;
                om.wraithStripped = 0;
                freed++;
            }
            if (freed > 0)
            { // freed monsters gate the message, so crossing half only announces once
                sameTurnGate();
                setMessageColor(ORANGE_PAIR, "the Witch-King STAGGERS under the blade -- every bent mind on the floor snaps free!");
                debugLogEvent("SOUL half-health break: %d minds freed", freed);
            }
        }
    }
    // (b656, owner round-53: the batch-72 RIPOSTE -- a caught blow arming the next swing for
    // +25% -- is DELETED, along with PC::riposteReady and RIPOSTE_BONUS_PCT. It was a universal
    // buff attached to blocking itself, invisible in every item's text, and the owner went 400
    // batches without knowing it existed. Blocking pays in the damage it eats. Named boards keep
    // their own answers: the hide's spines, the mirrored greatshield's reflection.)
    // The evade-counter (batch 187, owner; b376 rework): a foe whose blow the player just
    // dodged is open for one action -- the punishing hit (blade OR bow; this foe alone)
    // CANNOT MISS (every dodge read defers to evadeCounterAimed). Spent here on the landed
    // hit, like the riposte above. (b380: the burrs' bonus moved to the persistent SNAG
    // rider below -- the counter itself is the same for everyone again.)
    if (d->player->evadePrimeLeft > 0 && target == d->player->evadePrimeMon)
    {
        d->player->evadePrimeLeft = 0;
        d->player->evadePrimeMon = NULL;
        // b783 (owner round-75: "doesn't always say player dodged a blow before") -- in a
        // crowded phase the dodge's own line can fold into the stacked box's "(+N earlier
        // reports)", so the payoff now names its cause instead of trusting the preamble
        // survived: the line works alone.
        setMessageColor(COLOR_CYAN, "%s's whiff left it open -- you strike back true!",
                        cleanName(target->name).c_str()); // batch 188 (owner's line), b783 context
        debugLogEvent("EVADE-COUNTER sure hit vs %s (punished the whiff)",
                      cleanName(target->name).c_str());
    }
    // b380/b563 (owner round-45 #24): a foe MARKED by the cloak of shadows (it whiffed on the
    // wearer and has not landed a blow since) is answered surely and savagely from EVERY blow,
    // blade or bow, until it lands a hit and shakes free. b612 (owner round-49 #2): the mark no
    // longer adds a separate +% damage rider -- instead it makes the answer a GUARANTEED CRITICAL
    // (folded into the crit roll below, so it names the cloak, plays the sneak sting, and stacks
    // with the Kappala/falcon crit riders). shadowMarked is read at the crit gate.
    // A pair of coconuts (batch 106 as cavalier's greaves; renamed batch 108, owner):
    // CHARGE_MIN_STEPS straight strides put the run's momentum behind the blow -- spent
    // on the first landed sword-arm hit, to the clop of two empty coconut halves.
    if (!ranged && g_playerActionKind == ACT_MELEE && d->player->chargeSteps >= CHARGE_MIN_STEPS
        && playerHasEquipped(*d->player, "Coconut halves"))
    {
        // Batch 241 (owner): the charge only crashes home ALONG the line of travel -- a
        // shoulder lowered galloping north spends nothing on a swing to the east. The
        // target must lie on the stride's own bearing (sign-normalized, so a reach thrust
        // two tiles out on the same line still counts). (b258 retired the rest of b241:
        // an off-line swing no longer preserves the charge -- the postlude drops it.)
        int adr = target->row - d->player->row, adc = target->col - d->player->col;
        int sdr = (adr > 0) - (adr < 0), sdc = (adc > 0) - (adc < 0);
        if (sdr == d->player->chargeDr && sdc == d->player->chargeDc)
        {
            // Batch 258 (owner): the bonus RAMPS -- +CHARGE_RAMP_PCT% per stride past the
            // minimum three. The longer the gallop, the harder the crash.
            int pct = CHARGE_BONUS_PCT
                    + (d->player->chargeSteps - CHARGE_MIN_STEPS) * CHARGE_RAMP_PCT;
            // b414 (owner): the couched point -- a piercing or sweeping weapon turns the
            // gallop into a true lance run, +CHARGE_LANCE_PCT% on top. (The pierce test
            // mirrors meleePierce's without rolling its die.)
            const Item &cw = d->player->equipment[WEAPON_SLOT];
            if ((cw.type == Weapon
                 && (cw.special.get_base() != 0 || cw.special.get_spread() != 0))
                || itemSweeps(cw))
            {
                pct += CHARGE_LANCE_PCT;
            }
            // b733 (owner round-63 #10): the COUCHED LANCE. A pike or a halberd is long enough
            // to tuck under the arm and run behind, which the greatsword and the Soulsword are
            // not -- CHARGE_LANCE_PCT above pays every piercing or sweeping weapon alike, and
            // this pays the two that are actually lances. SHADOW BUFF: it adds no line and no
            // figure; the red three-tile lane in TurnHandler is the whole of its tell.
            if (chargeCouchedWeapon(d->player))
            {
                pct += CHARGE_COUCH_PCT;
            }
            d->player->chargeSteps = 0;
            dmg += max(1, dmg * pct / 100);
            // b414 (owner: "the charge hit costs the player nothing"): the body you crash
            // into is left REELING -- its next answer dies unstruck (the melee/archer/
            // psychic gates all read the flag). Boss and bloons ride through, matching
            // the joust's mass-not-technique exemption.
            if (!target->isBoss && target->artifactKind != AK_ZOMG
                && target->artifactKind != AK_BFB && target->artifactKind != AK_MOAB
                && !mkShrugsOffTempo(target)) // b645: Meta Knight takes the crash and answers anyway
            {
                target->chargeStunned = true;
            }
            playSound(SFX_CHARGE);
            sameTurnGate();
            // b734 (owner round-63 #11): the percentage is GONE from the player-facing line.
            // The owner wants damage read by FEEL rather than arithmetic -- a printed multiplier
            // turns "did that hit hard?" into a sum, and makes the optimal play a calculation.
            // The debug log keeps every figure, which is where the numbers belong.
            setMessageColor(COLOR_YELLOW, "your charge crashes home!");
            debugLogEvent("CHARGE +%d%% vs %s%s", pct, cleanName(target->name).c_str(),
                          chargeCouchedWeapon(d->player) ? " (COUCHED)" : "");
        }
    }
    // XXL Hotpot chef's special (batch 107): a DAMAGE surge feeds every attack, blade or bow.
    if (d->player->potBuffTurns > 0 && (d->player->potBuffKind & 1)) // b146: bit0 = STRENGTH
        dmg += max(1, dmg * d->player->potBuffPct / 100);
    // b352 (owner): the gorecrow's carrion eye -- a foe already staggering (below half its
    // spawn health) takes +CAPE_EXEC_PCT% from every attack verb, blade and bow alike.
    // Placed before the crit so a vital hit multiplies the whole opportunistic blow.
    if (d->player->capeBuff == CAPE_EXECUTE && playerHasEquipped(*d->player, "Kirby's Tablecloth")
        && dmg > 0 && target->spawnHP > 0 && target->HP * 2 < target->spawnHP)
    {
        dmg += max(1, dmg * capeAmp(*d->player, CAPE_EXEC_PCT) / 100);
        debugLogEvent("CAPE carrion eye +%d%% vs wounded %s", capeAmp(*d->player, CAPE_EXEC_PCT),
                      cleanName(target->name).c_str());
    }
    // b373: the first-blood barbute -- the opener's helm, the carrion eye's mirror: a foe
    // still at FULL spawn health takes +FIRSTBLOOD_PCT% from any attack verb. Pre-crit,
    // like the eye, so a vital opener multiplies the whole blow. b421 (owner round-32:
    // "berserker's helm just gets so much more value over time than a one-hit +25% --
    // buff the mechanic a lot"): the opener is now a GUARANTEED critical (the flag feeds
    // the crit roll below) on top of the raised +FIRSTBLOOD_PCT.
    bool firstBloodOpener = false;
    if (dmg > 0 && target->spawnHP > 0 && target->HP >= target->spawnHP
        && playerHasEquipped(*d->player, "First-blood barbute"))
    {
        firstBloodOpener = true;
        g_firstBloodHit = true; // b487: name the barbute when the opener's crit is announced
        dmg += max(1, dmg * FIRSTBLOOD_PCT / 100);
        debugLogEvent("FIRSTBLOOD +%d%% vs untouched %s (opener crits)", FIRSTBLOOD_PCT,
                      cleanName(target->name).c_str());
    }
    // b373: the crimson war-cloak's other half -- a foe that already KNOWS you (wasAware,
    // read at the top) takes +CRIMSON_AWARE_DMG_PCT%. The cloak calls them in; the blows
    // that answer the challenge land harder.
    // b562 (owner round-45 #23): the challenge answers the CROWD. The bonus starts at
    // CRIMSON_MIN_FOES aggro'd foes and grows CRIMSON_AWARE_DMG_PCT per foe past the first,
    // capped at CRIMSON_AWARE_CAP_PCT -- the more that mark you, the harder you answer.
    // b652 (owner round-53): the crowd that counts is the crowd you can SEE (crimsonWarlustStacks).
    if (dmg > 0 && wasAware && !target->friendly
        && playerHasEquipped(*d->player, "Crimson war-cloak"))
    {
        int stacks = crimsonWarlustStacks(*d);
        int pct = crimsonWarlustPct(stacks);
        if (pct > 0)
        {
            dmg += max(1, dmg * pct / 100);
            debugLogEvent("CRIMSON warlust x%d (+%d%%)", stacks, pct);
        }
    }
    // b576 (owner round-45 #32): the duelist's locket pays in damage too -- a melee blow struck
    // while the DUEL holds (exactly one foe in the 3x3) lands +DUELIST_DUEL_DMG.
    if (dmg > 0 && !ranged && duelistDueling(*d))
    {
        dmg += DUELIST_DUEL_DMG;
        debugLogEvent("DUEL +%d dmg (one-on-one)", DUELIST_DUEL_DMG);
    }
    // b565 (owner round-45 #12): the dragonscale SET (aegis + scalemail cuirass) gives the aegis
    // its old bite back -- a blow on a foe the scales have CLAMPED (pinnedByJaw) tears
    // +AEGIS_JAW_DMG_PCT% while both scale pieces hum together.
    if (dmg > 0 && target->pinnedByJaw
        && playerHasEquipped(*d->player, "Dragonscale aegis")
        && playerHasEquipped(*d->player, "Scalemail cuirass"))
    {
        dmg += max(1, dmg * AEGIS_JAW_DMG_PCT / 100);
        debugLogEvent("AEGIS-SET clamp-bite +%d%% vs %s", AEGIS_JAW_DMG_PCT,
                      cleanName(target->name).c_str());
    }
    // Precision crit: worn accuracy converts to a chance the blow lands somewhere vital
    // (+CRIT_BONUS_PCT% damage). This is accuracy's payoff against foes whose dodge it
    // can't whittle -- the zero-dodge brutes and the accuracy-immune boss. extraCritPct
    // (the composite warbow's identity) rides on top, deliberately past CRIT_CAP_PCT.
    // The `ranged` flag keys which arm's accuracy feeds the roll (batch 61): the bow's
    // HIT die sharpens shots alone, never the sword swing.
    // b373: the falcon-eyed burgonet reads openings no accuracy total can -- a flat crit
    // bump on both arms, inside the same roll (unlike the warbow's, it respects no cap
    // exemption -- it simply adds).
    // b538 (owner round-42): the falcon burgonet's crit chance now lives in playerCritPct (so the
    // sidebar's Crit% reflects it); it is no longer added to extraCritPct here (that would double it).
    // b421: the barbute's opener does not roll -- the slit visor already found the vein.
    // b755: b583's "a MASTERED class is an open book -- every blow lands a vital" is retired with
    // the rest of the ring's numbers. A guaranteed crit against a whole CLASS is a bigger hidden
    // multiplier than the five stat steps put together, and it is precisely the anti-button the
    // owner asked to replace. The full card grants that class's VERB instead.
    bool libMastered = false;
    // b612 (owner round-49 #2): a foe marked by the cloak of shadows takes a GUARANTEED crit.
    bool shadowMarked = dmg > 0 && target->burrSnagged
                        && playerHasEquipped(*d->player, "Cloak of shadows");
    // b641 (owner round-52): "buff ring of coiled serpent to have bonus 33% crit chance on a
    // coiled strike". Read BEFORE the coil is spent (that happens just below, on the damage
    // rider), so the same strike that gets the +% damage also gets the +% chance at a vital.
    bool serpentCoiled = d->player->serpentCoil
                         && playerHasEquipped(*d->player, "Ring of the coiled serpent");
    if (serpentCoiled) { extraCritPct += SERPENT_COIL_CRIT_PCT; }
    if (firstBloodOpener || libMastered || shadowMarked || generateValue(0, 99) < playerCritPct(*d->player, ranged) + extraCritPct)
    {
        // b328 (owner): the Kappala sharpens the wearer's cruelty -- crits deal
        // +KAPPALA_CRIT_BONUS_PCT% (2.5x total) instead of the normal 1.5x.
        // b538 (owner round-42): the falcon burgonet adds +FALCON_CRIT_DAM_PCT on top.
        int critDamPct = playerHasEquipped(*d->player, "The Kappala")
                             ? KAPPALA_CRIT_BONUS_PCT : CRIT_BONUS_PCT;
        if (playerHasEquipped(*d->player, "Falcon-eyed burgonet"))
            critDamPct += FALCON_CRIT_DAM_PCT;
        dmg += dmg * critDamPct / 100;
        // b538: the falcon's diving strike STAGGERS -- a crit while wearing the burgonet rocks
        // the foe, its next action coming at half pace (non-boss; the boss's tempo is its own axis).
        if (playerHasEquipped(*d->player, "Falcon-eyed burgonet") && !target->isBoss)
        {
            staggerMonster(target, STAGGER_TURNS, "falcon burgonet crit");
            setMessagePassive("[falcon: %s staggered -- half pace]", cleanName(target->name).c_str());
        }
        playSound(SFX_SNEAK);
        if (ranged)
        {
            // b237 (owner: "critical hits should not interrupt projectile animations"): a
            // projectile crit's standalone line held the NEXT message behind a "(press a
            // key)" gate mid-volley (pierce, multishot, ricochet). The callout now rides
            // the shot's own outcome line (critTag in PlayerInput) -- sound and log stay.
            g_rangedCritHit = true;
        }
        else
        {
            sameTurnGate();
            if (firstBloodOpener) // b487 (owner round-37): name the barbute on its opener crit
                setMessageColor(COLOR_YELLOW, "the first-blood barbute finds %s untouched -- FIRST BLOOD, CRITICAL HIT!",
                                cleanName(target->name).c_str());
            else if (libMastered) // b583 (#42b): the library has mastered this class -- a studied kill
                setMessageColor(COLOR_YELLOW, "you know %s's kind by heart and strike a vital -- CRITICAL HIT!",
                                cleanName(target->name).c_str());
            else if (shadowMarked) // b612 (#2): the marked whiffer, answered out of the dark
                setMessageColor(COLOR_YELLOW, "%s lost your blow in the shadows -- you answer from the dark, CRITICAL HIT!",
                                cleanName(target->name).c_str());
            else
                setMessageColor(COLOR_YELLOW, "you find a gap in %s's guard -- CRITICAL HIT!",
                                cleanName(target->name).c_str());
        }
        debugLogEvent("CRIT vs %s (crit %d%%%s)", cleanName(target->name).c_str(),
                      playerCritPct(*d->player, ranged), firstBloodOpener ? ", first-blood opener" : "");
        // b658 (owner round-53): a crit with THE SOULSWORD tears the soul wide open -- the wave's
        // resolution reads this mark and takes the bleed straight to its deepest stack.
        if (!ranged && playerHasEquipped(*d->player, "The Soulsword"))
        {
            g_soulCritTarget = target;
        }
    }
    // b336 (owner, replacing the bloodstone): the ring of the coiled serpent -- a blow
    // loosed from the COILED stance (armed by the recorder in TurnHandler: an action that
    // neither moved nor swung) bites +SERPENT_STRIKE_PCT%, blade and bow alike, and the
    // strike SPENDS the coil (a cleave feeds only its first body).
    if (d->player->serpentCoil && playerHasEquipped(*d->player, "Ring of the coiled serpent"))
    {
        d->player->serpentCoil = false;
        dmg += max(1, dmg * SERPENT_STRIKE_PCT / 100);
        setMessagePassive("[the serpent strikes: +%d%%]", SERPENT_STRIKE_PCT);
        debugLogEvent("SERPENT strike +%d%% vs %s", SERPENT_STRIKE_PCT,
                      cleanName(target->name).c_str());
    }
    // b746: the bloodletter's ring -- the only item in the catalog that charges the player HP for
    // damage. Melee only (the ring bites the hand that closes, and a bowstring is not a fist), and
    // the toll can never be the thing that kills you: it stops at 1 HP, so spending down is a
    // choice you make rather than a death you walk into. No readout of either figure per b734 --
    // the blow feels heavier and the hand hurts, and that is the whole interface.
    if (!ranged && playerHasEquipped(*d->player, "Bloodletter's ring"))
    {
        int toll = min(BLOODLETTER_HP_COST, max(0, d->player->HP - 1));
        if (toll > 0)
        {
            d->player->HP -= toll;
            dmg += max(1, dmg * BLOODLETTER_DMG_PCT / 100);
            setMessagePassive("[the ring bites your hand]");
            debugLogEvent("BLOODLETTER +%d%% dmg for %d HP -> %d/%d vs %s", BLOODLETTER_DMG_PCT,
                          toll, d->player->HP, d->player->maxHP, cleanName(target->name).c_str());
        }
    }
    // b746: the pendulum charm swings -- it reads the beat off totalPlayerTurns (already serialized,
    // so the rhythm survives a reload) rather than a swing counter, which makes it a rhythm in TIME:
    // waiting a beat changes which half you are on, so the charm is something you can play around
    // instead of something that merely happens. One half leans into the weight of the blow; the
    // other half's tempo bonus is spent at the pricing block in TurnHandler.
    if (playerHasEquipped(*d->player, "Pendulum charm") && (d->totalPlayerTurns % 2) == 0)
    {
        dmg += max(1, dmg * PENDULUM_WEIGHT_PCT / 100);
        debugLogEvent("PENDULUM weighted swing +%d%% vs %s", PENDULUM_WEIGHT_PCT,
                      cleanName(target->name).c_str());
    }
    // Butcher's gloves (batch 109, replacing surgeon's gloves): a blow on a foe already
    // suffering lands +BUTCHER_RIDER_PCT% -- the wound you set working parts wider.
    // b433 (owner round-33: "too specific to get usage" -- only fire/poison builds woke
    // it): the carving edge now opens on ANY hampered foe -- burning, envenomed, frozen,
    // slowed, dazzled, routed, soul-bled, or snagged -- so most control builds trigger it.
    // b721 (owner round-62 #6): that list is no longer written out here. b433 spelled out the
    // seven conditions that existed in round 33, and six more have been built since -- the net,
    // the coconut stun, the dragonscale pin, this very glaive's gash, the phosphor glow, the jar's
    // stop -- none of which the gloves had any way to learn about. monsterHindered is the game's
    // own definition of a hampered foe, the one the 'L' panel reads from, so the rider opens on
    // anything the game is already telling the player is suffering. (Dazzle, the owner's example,
    // was in b433's list and does fire -- the chainmail flash included, which their own logs show;
    // the ones that were quietly missing are the five above.)
    if (!ranged && monsterHindered(*d, *target)
        && playerHasEquipped(*d->player, "Pair of butcher's gloves"))
    {
        dmg += max(1, dmg * BUTCHER_RIDER_PCT / 100);
        // b828 (owner round-80 #8): "...still does not tell the user when an enemy is hit for
        // bonus damage due to being hindered -- this has been requested at least two times
        // already." Both earlier answers were TELLS OF READINESS rather than of the event:
        // b792 lit a sidebar row while a hindered foe stood in reach, and the inspect page
        // names the rider. Neither says "that blow, just now, cut deeper, and here is why" --
        // which is what was asked for twice. It goes through setMessagePassive, b802's one
        // funnel for passive lines: a row of its own in the bottom feed that neither trumps
        // unread text nor costs a keypress, and that sits alongside the blow's own message
        // instead of replacing it. No figure, per b734 -- the WORD is the point (the player can
        // answer "burning", they cannot answer "+35%"), and the debug log keeps the number.
        setMessagePassive("[the butcher's gloves find the wound -- %s is %s]",
                          cleanName(target->name).c_str(),
                          monsterHinderWord(*d, *target).c_str());
        debugLogEvent("BUTCHER +%d%% vs %s (rider open: %s)", BUTCHER_RIDER_PCT,
                      cleanName(target->name).c_str(),
                      monsterHinderWord(*d, *target).c_str());
    }
    // The Sensei's Wraps (batch 109, owner spec): the COMBO. Every landed hit is +1%
    // damage (cap COMBO_CAP_PCT) until a MISS breaks the chain (rollMonsterDodge and the
    // flat projectile-reads reset it). Any hit past the FIRST in the same player action --
    // a sweep's second body, the pierce, the cleave -- lands +COMBO_MULTI_PCT% on top:
    // the wraps love a blade that strikes many. The bonus applies BEFORE this hit's own
    // increment (a combo is built, then spent).
    if (playerHasEquipped(*d->player, "The Sensei's Wraps"))
    {
        int cb = min(d->player->comboHits, COMBO_CAP_PCT);
        if (cb > 0)
            dmg += max(1, dmg * cb / 100);
        if (g_attackHitsThisAction >= 1)
            dmg += max(1, dmg * COMBO_MULTI_PCT / 100);
        if (d->player->comboHits < COMBO_CAP_PCT)
            d->player->comboHits++;
    }
    g_attackHitsThisAction++; // every landed hit counts toward the action's multi-strike read
    // The Great Library (batch 109): the ring's class card sharpens the blow -- flat
    // damage per catalogued kill of this class, and the identify line fires ONCE per body.
    {
        int stacks = libStacksVs(*d->player, *target);
        if (stacks > 0)
        {
            // b755: no damage step, no speed carry. The card's payoff is its VERB (libVerbVs), and
            // the identify line below is the whole of what a partial card does -- it tells you what
            // you are fighting and how far along the page you are.
            if (!target->libSeen)
            {
                target->libSeen = true;
                sameTurnGate();
                // Batch 124 (owner): name the CLASS and the identification stacks only -- the
                // stat numbers live in the sidebar now (inspect the foe with 'L' to read them).
                setMessageColor(COLOR_YELLOW,
                                "The Ring of The Great Library identifies %s as a %s class monster -- studied %d/%d.",
                                cleanName(target->name).c_str(), monClassName(monsterClassOf(*target)),
                                stacks, LIB_STACK_CAP);
            }
        }
        // b755: THE VERBS a FULL card grants, for the three classes whose verb rides the player's
        // own landed blow. Each is a new capability rather than the negation of what the class does.
        int libClass = monsterClassOf(*target);
        if (libVerbUnlocked(*d->player, libClass) && !target->dead)
        {
            if (libClass == MC_TANK && !(target->libVerbUsed & 1))
            { // YOU FIND THE JOINT: your first blow of a fight on an armored thing steals its tempo.
              // Once per body -- a read, not a rhythm.
                target->libVerbUsed |= 1;
                if (!mkShrugsOffTempo(target))
                {
                    staggerMonster(target, STAGGER_TURNS, "library joint");
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "you have read the plates on these -- your blow finds the joint and %s lurches.",
                                    cleanName(target->name).c_str());
                    debugLogEvent("LIB verb TANK: joint-find staggered %s", cleanName(target->name).c_str());
                }
            }
            else if (libClass == MC_SPECTER)
            { // YOUR BLOWS MAKE IT SOLID: while bared, its own strikes stop passing through armor.
                bool fresh = target->libBaredTurns <= 0;
                target->libBaredTurns = LIB_VERB_BARE_TURNS;
                if (fresh)
                {
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "you know what holds this one together -- your blow drags %s into the real for a moment.",
                                    cleanName(target->name).c_str());
                    debugLogEvent("LIB verb SPECTER: bared %s for %d", cleanName(target->name).c_str(),
                                  LIB_VERB_BARE_TURNS);
                }
            }
            else if (libClass == MC_VERMIN && dmg >= target->HP)
            { // THE NEXT ONE OVER DIES TOO: a killing blow on rabble carries into an adjacent one.
              // You know where the next is; the page is memorised. Chosen nearest-first, ONE extra.
                for (int vi = 0; vi < d->numMons; vi++)
                {
                    Monster &vm = d->monsters[vi];
                    if (vm.dead || vm.friendly || vm.disguised || &vm == target) { continue; }
                    if (vm.artifactKind != AK_NONE || vm.isBoss) { continue; }
                    if (monsterClassOf(vm) != MC_VERMIN) { continue; }
                    if (max(abs(vm.row - target->row), abs(vm.col - target->col)) > 1) { continue; }
                    vm.HP = 0;
                    flagDamageFlash(&vm);
                    int vb = killEntity(&vm, d);
                    d->map[vm.row][vm.col].entity = NULL;
                    playSound(SFX_KILL);
                    sameTurnGate();
                    setMessageColor(COLOR_YELLOW, "the same page covers them both -- %s drops beside it. (+%d gold)",
                                    cleanName(vm.name).c_str(), vb);
                    debugLogEvent("LIB verb VERMIN: carry-through killed %s (+%d gold)",
                                  cleanName(vm.name).c_str(), vb);
                    break; // one carry-through per killing blow
                }
            }
        }
    }
    // Nell's CO POWER (batch 109): x1.5 every stat -- damage included, every attack verb.
    if (d->player->coActive > 0)
        dmg += max(1, dmg * CO_POWER_PCT / 100);
    // Kirby's Tablecloth (batch 109): the copied powers that ride each landed MELEE blow.
    if (!ranged && g_playerActionKind == ACT_MELEE
        && playerHasEquipped(*d->player, "Kirby's Tablecloth"))
    {
        if (d->player->capeBuff == CAPE_VENOM && !target->dead && !monsterShrugsVenom(d, target))
        { // b353: a juiced cloth's venom bites twice the turns, against twice the ceiling
            target->poisoned = min(target->poisoned + capeAmp(*d->player, MONSTER_POISON_TURNS),
                                   capeAmp(*d->player, MONSTER_POISON_CAP));
            debugLogEvent("CAPE venom bit %s (%d turns held)", cleanName(target->name).c_str(),
                          target->poisoned);
        }
        if (d->player->capeBuff == CAPE_FIRE && !target->dead && target->burnTurns < BURN_TURNS)
        {
            target->burnTurns = BURN_TURNS;
            target->burnDmg = max(target->burnDmg, capeAmp(*d->player, BURN_DMG)); // b353: juiced = twice as hot
            target->burnHotpot = 0; // Durin's Bane flame, not a broth scald (b151)
            debugLogEvent("CAPE fire lit %s (%d a tick)", cleanName(target->name).c_str(), target->burnDmg);
        }
        if (d->player->capeBuff == CAPE_RUST && !target->dead && target->evasion > 0)
        {
            target->evasion = max(0, target->evasion - capeAmp(*d->player, CAPE_RUST_STEP)); // b327: double while shiny
            debugLogEvent("CAPE rust shredded %s to %d evasion", cleanName(target->name).c_str(),
                          target->evasion);
        }
        // b352 (owner): the pale strangler's grip -- every landed blow saps the mark's
        // speed (the rust pattern, aimed at the legs), floored so nothing stops outright.
        if (d->player->capeBuff == CAPE_GRIP && !target->dead
            && target->speed > CAPE_GRIP_SPEED_FLOOR)
        {
            target->speed = max(CAPE_GRIP_SPEED_FLOOR,
                                target->speed - capeAmp(*d->player, CAPE_GRIP_STEP));
            debugLogEvent("CAPE grip slowed %s to speed %d", cleanName(target->name).c_str(),
                          target->speed);
        }
    }
    // b367 (owner): WUKONG'S BLESSING burns OUTWARD too -- while the window holds, every
    // melee blow the wearer lands leaves furnace-fire working in the wound, a FIERCER burn
    // than the armor's answering flash. max() so it never downgrades a hotter fire.
    if (!ranged && !target->dead && d->player->wukongTurns > 0
        && playerHasEquipped(*d->player, "Gold-Laced Chainmail"))
    {
        bool freshFire = target->burnTurns <= 0;
        target->burnTurns = max(target->burnTurns, WUKONG_MELEE_BURN_TURNS);
        target->burnDmg = max(target->burnDmg, WUKONG_MELEE_BURN_DMG);
        target->burnHotpot = 0; // Laozi's furnace, not a broth scald
        if (freshFire)
        {
            setMessagePassive("[furnace-fire leaps into the wound -- %s catches alight!]",
                              cleanName(target->name).c_str());
        }
        debugLogEvent("WUKONG melee fire lit %s (%dx%d)", cleanName(target->name).c_str(),
                      WUKONG_MELEE_BURN_TURNS, WUKONG_MELEE_BURN_DMG);
    }
    // b564 (owner round-45 #27): the reaper's shroud REBUILT as a killer's vanishing act. A
    // KILLING blow melts the wearer into the shroud -- invisible for REAPER_INVIS_TURNS of the
    // player's own actions (the awareness gate blinds every foe; the map washes white).
    // The next blow you LAND breaks the veil and lands as a certain sneakstrike (applyMaskSneak
    // above, which clears reaperTurns first, so THIS re-grant on a sneak-kill chains cleanly).
    // target->HP is pre-application here, so dmg >= HP means this blow kills.
    // b730 (owner round-63 #7, "reaper's shroud doesn't work with ranged weapons"): the '!ranged'
    // gate is GONE. b564 built the grant melee-only, but nothing else about the cloak was: a shot
    // loosed from inside the shroud has always taken the sneakstrike bonus and always broken the
    // veil (applyMaskSneak runs for ranged too), so an archer paid the shroud's whole cost and
    // could never once collect it. A kill is a kill.
    if (dmg > 0 && target->HP > 0 && dmg >= target->HP
        && playerHasEquipped(*d->player, "Reaper's shroud"))
    {
        // b731 (owner round-63 #8): "getting a kill with reaper's shroud while reaper's shroud
        // invisibility should STACK the turns, not reset to 3." g_reaperCarry holds whatever this
        // very blow broke off a running window (applyMaskSneak took it a moment ago) -- add it
        // back on top of the fresh grant. A kill from OUTSIDE the shroud carries nothing, so an
        // opening kill is still exactly REAPER_INVIS_TURNS. Consumed here either way: a blow that
        // reaches this point and is not a kill never gets to spend it.
        int carry = g_reaperCarry;
        g_reaperCarry = 0;
        d->player->reaperTurns = REAPER_INVIS_TURNS + carry;
        // b676: every fix is lost at once -- except the Witch-King's. He is a spirit himself and
        // an ethereal cloak is his own country; the minds he holds keep their fix through him.
        // b835: unless THIS is the blow that kills him -- he is not dead yet here (HP is still
        // pre-blow), but every thread he holds is about to be cut, so nothing pierces this grant.
        bool wkFalls = target->artifactKind == AK_ONE_RING;
        bool nazgul = false;
        for (int i = 0; i < d->numMons; i++)
        {
            if (monsterSeesInvisible(d->monsters[i])) { continue; } // b838: Mewtwo keeps his -- no Nazgul
            if (!wkFalls && monsterPiercesShroud(d->monsters[i], *d)) { nazgul = true; continue; }
            d->monsters[i].aware = false;
        }
        // b835 (owner round-81 #1: "'the witch king sees through your shroud' fires even if the
        // player hasn't seen the witch king of angmar yet on the dungeon floor"): the line NAMES
        // him, so it is his introduction if it comes first. It waits for the sighting banner
        // (guardHintShown -- announceGuardianNow latches it the first time he is in the light).
        // The pierce itself does not wait: an unmet Witch-King still sees through the cloth.
        bool wkMet = false;
        for (int i = 0; i < d->numMons && !wkMet; i++)
        {
            const Monster &wk = d->monsters[i];
            wkMet = !wk.dead && wk.artifactKind == AK_ONE_RING && wk.guardHintShown;
        }
        playSound(SFX_DODGE);
        sameTurnGate();
        if (carry > 0)
            setMessageColor(COLOR_MAGENTA, "the kill folds another layer of shroud over you -- deeper unseen. (%d)",
                            d->player->reaperTurns);
        else
            setMessageColor(COLOR_MAGENTA, "the kill melts you into the reaper's shroud -- unseen.");
        debugLogEvent("REAPER kill -> invisible %d actions (grant %d + carried %d)",
                      d->player->reaperTurns, REAPER_INVIS_TURNS, carry);
        if (nazgul && wkMet)
        { // its own beat: the one time in the run the shroud does not save you
            setMessageDramatic(COLOR_RED,
                               "The Witch-King sees straight through your ethereal cloak! His shades are aware!");
            debugLogEvent("REAPER shroud PIERCED -- the Witch-King and his thralls keep their fix");
        }
        else if (nazgul)
        {
            debugLogEvent("REAPER shroud PIERCED unannounced -- the Witch-King has not been sighted yet");
        }
    }
    // b684 (owner round-56 #11): the shroud and the Ring together. A KILL taken while the One
    // Ring's veil is up, with a reaper's shroud on the body, wraps the wearer another layer in:
    // nothing senses them at all -- not even the Ring's own presence broadcast, which is
    // normally the flat price of wearing it. Melee or ranged alike -- as, since b730, is the
    // shroud's own invisibility window above; the two are separate grants and stack happily.
    if (dmg > 0 && target->HP > 0 && dmg >= target->HP
        && d->player->ringVeil && !d->player->deepVeil
        && playerHasEquipped(*d->player, "Reaper's shroud"))
    {
        d->player->deepVeil = 1;
        d->player->deepVeilTurn = d->totalPlayerTurns;
        for (int i = 0; i < d->numMons; i++)
        { // every pin, including the ones this very strike was about to place
            if (monsterSeesInvisible(d->monsters[i]))
            {
                continue; // b838: the deep layer is still a veil, and Mewtwo sees through veils
            }
            d->monsters[i].aware = false;
            d->monsters[i].knowsVeiled = false;
        }
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA,
                        "Your shroud wraps you another layer into the darkness... nothing can even sense you now.");
        debugLogEvent("DEEPVEIL granted (kill under the One Ring's veil in a reaper's shroud)");
    }
    // b373: the stormcaller longbow -- a landed shot ARCS off the mark into live foes near
    // it. b419 (owner round-32: "I never saw its ability proc") made the leap
    // STORMBOW_ARC_REACH tiles with max(STORMBOW_ARC_DMG, half the shot). b794 (owner
    // round-76): a real CHAIN now -- up to STORMBOW_CHAIN_MAX hops, each leaping off the
    // LAST body struck (nearest eligible within reach, which also retires the old scan's
    // top-left bias), no body twice. Friendlies, disguises and the keeper never conduct;
    // each hop's kill follows the b349 in-function pattern (killEntity + grid clear).
    if (ranged && dmg > 0
        && cleanName(d->player->equipment[RANGED_SLOT].name) == "Stormcaller longbow")
    {
        int arcDmg = max(STORMBOW_ARC_DMG, dmg / 2);
        Monster *src = target;
        Monster *struckList[STORMBOW_CHAIN_MAX];
        int struckN = 0;
        for (int hop = 0; hop < STORMBOW_CHAIN_MAX; hop++)
        {
            Monster *pick = NULL;
            int pickDist = STORMBOW_ARC_REACH + 1;
            for (int sdr = -STORMBOW_ARC_REACH; sdr <= STORMBOW_ARC_REACH; sdr++)
                for (int sdc = -STORMBOW_ARC_REACH; sdc <= STORMBOW_ARC_REACH; sdc++)
                {
                    if (sdr == 0 && sdc == 0) { continue; }
                    Entity *se = EntityHere(*d, src->row + sdr, src->col + sdc);
                    if (!se || se == (Entity *) d->player || se == (Entity *) target
                        || se == (Entity *) d->shopkeeper) { continue; }
                    Monster *sm = (Monster *) se;
                    if (sm->dead || sm->friendly || sm->disguised) { continue; }
                    bool seen = false;
                    for (int k = 0; k < struckN; k++)
                        if (struckList[k] == sm) { seen = true; break; }
                    if (seen) { continue; }
                    int sd = max(abs(sdr), abs(sdc));
                    if (sd < pickDist) { pickDist = sd; pick = sm; }
                }
            if (!pick) { break; } // the charge finds nothing more to jump to
            // b839: an untouchable Champion (or off-stage Leo) takes nothing -- the callout says
            // so instead of "lightning arcs N into Gary!". He is "not quite there", so the charge
            // passes on through him to the next body rather than dying in him.
            if (championGlances(d, pick, arcDmg, "the stormbow's arc", true))
            {
                struckList[struckN++] = pick;
                src = pick;
                continue;
            }
            pick->HP -= arcDmg;
            flagDamageFlash(pick);
            pick->aware = true;
            playSound(SFX_HIT);
            sameTurnGate();
            setMessageColor(COLOR_CYAN, "%s -- lightning arcs %d into %s!",
                            hop == 0 ? "the shot CRACKS" : "the charge leaps on",
                            arcDmg, cleanName(pick->name).c_str());
            debugLogEvent("STORMBOW arc %d into %s (hop %d)", arcDmg,
                          cleanName(pick->name).c_str(), hop + 1);
            struckList[struckN++] = pick;
            src = pick; // the chain continues from the body just struck
            if (pick->HP <= 0)
            {
                playSound(SFX_KILL);
                killEntity(pick, d);
                d->map[pick->row][pick->col].entity = NULL;
            }
        }
    }
    // b794: the harrier's buff is the STEP-built spool now (harrierTurns, driven at the pricing
    // seam in TurnHandler) -- no shot-seam arming of any kind survives here. The skirmisher's
    // greaves keep g_fleetStep from the dodge side.
    // The poison dagger's COAT (batch 105): a landed sword-arm blow carries venom off the
    // coated edge -- one charge per hit, extending the mark's bleed clock. Only real melee
    // swings spend it: the dagger's own stab already envenoms, and a shot never touches
    // the coated blade. Batch 108 (owner: coat-then-swap "promotes offhand caching and
    // switching too much"): the coat only weeps while the dagger STAYS in the off-hand --
    // the moment it leaves, the charges dry to nothing.
    if (d->player->venomCoatHits > 0
        && cleanName(d->player->equipment[OFFHAND_SLOT].name) != "Poison dagger")
    {
        d->player->venomCoatHits = 0;
        sameTurnGate();
        setMessage("without the dripping blade in hand, the coat dries away.");
        debugLogEvent("VENOM coat dried (dagger left the off-hand)");
    }
    if (!ranged && g_playerActionKind == ACT_MELEE && d->player->venomCoatHits > 0
        && !monsterShrugsVenom(d, target))
    {
        d->player->venomCoatHits--;
        target->poisoned = min(target->poisoned + MONSTER_POISON_TURNS, MONSTER_POISON_CAP);
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "the coated edge weeps into the wound%s",
                        d->player->venomCoatHits == 0 ? " -- the coat is spent." : "!");
        debugLogEvent("VENOM coat bit %s (%d charge%s left)", cleanName(target->name).c_str(),
                      d->player->venomCoatHits, d->player->venomCoatHits == 1 ? "" : "s");
    }
    // A PINNED monster -- a mimic caught mid-pounce by inspection, or an attacker clamped
    // in the dragonscale's jaws (batch 102) -- is caught dead to rights: the player's
    // readied strike lands GUARANTEED (rollMonsterDodge already can't miss it). One-shot --
    // the pin breaks here, whatever set it. The jaw's blow lands clean (batch 105, owner:
    // "remove all bonus damage"). b511: the mimic's own bonus damage now rides the sneakstrike
    // package forced above (applyMaskSneak), not a bespoke multiplier here.
    if (target->pinned)
    {
        target->pinned = false;
        if (target->pinnedByJaw)
        {
            target->pinnedByJaw = false;
            sameTurnGate();
            setMessageColor(COLOR_CYAN, "the jaw's grip breaks -- your blow lands clean.");
        }
        else if (target->artifactKind == AK_MAJORA)
        {
            // The inspection pin only ever clamps Master Kohga (findDisguisedMimic set it).
            // b408 (owner): inspecting him before the strike denies him the counter -- the
            // readied blow IS his turn, so burn his next scheduled action (mirrors b403's
            // step-on-bait ambush). b409 (owner): the player found him first, so the fearsome-
            // enemy banner never fired on an ambush -- name him now, on this first blow.
            // b528 (owner round-41): his own theatrical sneakstrike line ("As you approach to
            // strike the Big Banana...") fires from announceSneakStrike after this, so the
            // generic "caught dead to rights" line is dropped here -- it would only double it.
            target->ambushSpent = true;
            mimicFearsomeBanner(target);
        }
        else
        {
            sameTurnGate();
            setMessageColor(COLOR_CYAN, "it's caught dead to rights -- your readied blow lands savagely!");
        }
    }
    // Samyang Buldak 2x (batch 116; b645 rework): your own landed blow no longer burns YOU
    // back -- it slops the POT. Each landed hit has BULDAK_SPILL_PCT% chance to spread a 2x2
    // ramen field on the floor between you, which cooks you and feeds it. The same blow also
    // arms the pot dump (guardState bit 2): the first hit it takes tips the whole thing over,
    // resolved as a reaction in the player postlude (buldakDumpReactionCheck).
    if (target->artifactKind == AK_BULDAK && !target->dead)
    {
        target->guardState |= 4; // b645: it has been hit -- the dump is owed
        if (generateValue(0, 99) < BULDAK_SPILL_PCT)
        {
            spillRamenField(d, target->row, target->col);
        }
    }
    // b645 (owner round-53): every blow the player lands on Meta Knight is tallied in his
    // guardState. At MK_HITS_TO_BULLET he capes out of reach and opens the bullet hell (his
    // action block in TurnHandler reads the tally and owns the transition).
    if (target->artifactKind == AK_METAKNIGHT && !target->dead)
    {
        target->guardState++;
        // b662 (owner round-54): ...and one blow big enough to take HALF of him opens it on its
        // own, without waiting for the second. A hit like that says the duel is not going his
        // way, and the cape is his answer to that -- the tally is simply filled on the spot.
        int ceiling = target->spawnHP > 0 ? target->spawnHP : target->HP + dmg;
        if (dmg * 2 >= ceiling && target->guardState < MK_HITS_TO_BULLET)
        {
            target->guardState = MK_HITS_TO_BULLET;
            debugLogEvent("GUARD Meta Knight took %d of %d in ONE blow -- the barrage is owed early",
                          dmg, ceiling);
        }
    }
    // b645 (owner round-53): THE CURTAIN. It pours a wall of noodles between itself and any
    // shot taken from BULDAK_CURTAIN_MIN_DIST tiles or further -- always, not just while the
    // player burns (batch 256's heat-shimmer read). Plinking it down from across the room is out.
    if (ranged && target->artifactKind == AK_BULDAK && !target->dead && dmg > 1
        && max(abs(target->row - d->player->row), abs(target->col - d->player->col))
               >= BULDAK_CURTAIN_MIN_DIST)
    {
        dmg = max(1, dmg * (100 - BULDAK_CURTAIN_DR_PCT) / 100);
        setMessagePassive("[It pours a curtain of ramen between itself and the arrow - it does less damage!]");
        debugLogEvent("BULDAK ramen curtain cut the ranged hit to %d", dmg);
    }
    // Batch 113: the Keeper of the Archives has filed your technique -- every page in its
    // kill ledger (guardState2) shaves a flat point off the blow. And Sturm's banner is
    // the mirror of his attack aura: every OTHER monster sheds a fifth of player damage
    // while he stands (the "1.2x defense" -- he himself gets no such cover).
    if (target->artifactKind == AK_ARCHIVES && target->guardState2 > 0)
        dmg = max(1, dmg - target->guardState2 * ARCHIVE_KILL_DEF);
    if (target->artifactKind != AK_STURM && !target->friendly && sturmStands(*d))
        dmg = max(1, dmg * 100 / (100 + STURM_BUFF_PCT));
    // The ronin shade's off-blade turns part of the blow aside -- unless it has committed
    // both swords to the attack (stance 2), leaving nothing in guard.
    if (target->artifactKind == AK_DAISHO && target->guardState < 2 && dmg > 1)
    {
        bool katana = target->guardState == 1; // stance 1 attacks with the wakizashi, guards with the katana
        int cut = dmg * (katana ? DAISHO_PARRY_KATANA_PCT : DAISHO_PARRY_WAKI_PCT) / 100;
        if (cut > 0)
        {
            dmg -= cut;
            sameTurnGate();
            playSound(SFX_PARRY); // b712
            setMessageColor(COLOR_CYAN, "the ronin parries with its %s! (-%d damage)",
                            katana ? "katana" : "wakizashi", cut);
            // ...and answers in the same breath: the FREE blade (the stance's attacking one)
            // ripostes at DAISHO_RIPOSTE_PCT% of a normal hit -- if the shade survives the
            // parried blow, isn't frozen, and the player is in arm's reach. The player's
            // evasion applies as usual, and a riposte never outright kills (1 HP floor):
            // dying inside your own attack would read as a bug, not a duel.
            if (dmg < target->HP && target->frozen == 0
                && abs(target->row - d->player->row) <= 1 && abs(target->col - d->player->col) <= 1)
            {
                const char *freeBlade = katana ? "wakizashi" : "katana";
                if (generateValue(0, 99) < clamp(playerEvasionPct(*d->player, target->accuracy,
                                                                  attackerInBlockArc(*d->player, target->row, target->col), true)
                                                     + duelistEvaBonus(*d), 0, 90))
                {
                    playSound(SFX_DODGE);
                    sameTurnGate();
                    setMessage("the ronin ripostes with its %s -- you twist away!", freeBlade);
                    debugLogEvent("RIPOSTE shade's %s evaded", freeBlade);
                    // batch 187: this dodge fires INSIDE the player's own attack action, whose
                    // postlude burns one window immediately -- prime 2 so it survives to the next.
                    primeEvadeCounter(d->player, target, 2);
                }
                else
                {
                    int rip = calculateDamageToPlayer(*target, *d->player) * DAISHO_RIPOSTE_PCT / 100;
                    if (rip < 1) rip = 1;
                    if (rip >= d->player->HP) rip = d->player->HP - 1; // never the killing blow
                    if (rip > 0)
                    {
                        d->player->HP -= rip;
                        flagDamageFlash(d->player);
                        playSound(SFX_HURT);
                        sameTurnGate();
                        setMessageColor(COLOR_RED, "the ronin ripostes with its %s for %d damage!", freeBlade, rip);
                        debugLogEvent("RIPOSTE shade's %s hit for %d -> %d/%d HP", freeBlade, rip,
                                      d->player->HP, d->player->maxHP);
                    }
                }
            }
        }
    }
    // The bloated hoarder refuses to die while its bag holds another drink: a killing blow
    // leaves it swaying at 1 HP instead (it will drink on its own next action).
    if (target->artifactKind == AK_CHUG && target->guardState > 0 && dmg >= target->HP)
    {
        dmg = target->HP - 1;
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "the monster endured the hit...");
        debugLogEvent("GUARD hoarder endured a killing blow (%d drinks left)", target->guardState);
    }
    // On-hit reactions, only when the blow won't be the killing one:
    if (dmg < target->HP)
    {
        if (target->artifactKind == AK_VORPAL)
        { // the Jabberwock's shriek: every wound calls low-mid-tier monsters out of the dark
            Monster *called[GUARD_VORPAL_MINIONS];
            int n = spawnVorpalMinions(d, target, called, GUARD_VORPAL_MINIONS);
            for (int i = 0; i < n && g_events; i++)
            {
                Event e;
                e.entity = called[i];
                e.turn = g_nowTurn + TURN_BASE / called[i]->speed;
                e.nextLoc = d->map[called[i]->row][called[i]->col];
                enqueue(g_events, e);
            }
            if (n > 0)
            {
                playSound(SFX_NOTICE);
                sameTurnGate();
                setMessageColor(COLOR_RED, "the Jabberwock shrieks -- %d shape%s answer%s its call!",
                                n, n == 1 ? "" : "s", n == 1 ? "s" : "");
            }
        }
        if (target->artifactKind == AK_CHAINMAIL)
        { // the doppelganger's flash: 1-HP copies split off and the real one shuffles itself in
            int n = spawnChainmailCopies(d, target);
            if (n > 0)
            {
                playSound(SFX_NOTICE);
                sameTurnGate();
                setMessageColor(COLOR_YELLOW, "a blinding flash emits from the monster - you're seeing %s! Which one is real?",
                                n == 1 ? "double" : "triple");
            }
        }
    }
    // Batch 261 (owner): every hit on the doppelganger ALSO corrupts your read of the
    // floor -- gold sears across the map, worse with every blow, fading while you leave
    // it be. Deliberately OUTSIDE the killing-blow gate above: popped copies (1 HP, every
    // hit kills) count too, so the warp never tells you which body was real. The lies are
    // render-side only (goldWarpLies in drawDungeon); the real map is never touched.
    if (target->artifactKind == AK_CHAINMAIL || target->artifactKind == AK_DUMMY)
    {
        bool fresh = d->player->goldWarp == 0;
        d->player->goldWarp = min(d->player->goldWarp + generateValue(GOLD_WARP_MIN, GOLD_WARP_MAX),
                                  GOLD_WARP_CAP);
        if (fresh)
        {
            sameTurnGate();
            // b754: name the TELL the first time the gilding lands, and only then. The cadence is
            // discoverable by standing and staring, but a curse whose only counter is an unhinted
            // habit is a tax you can only eat -- which is exactly what the owner asked to change.
            // No number: what the beat IS stays for the player to find (b734).
            setMessageColor(COLOR_YELLOW, "gold sears across your eyes -- the floor begins to LIE. Nothing false holds its shape forever; watch one tile long enough and it will slip.");
        }
        else
        {
            setMessagePassive("[the gilding spreads -- the floor lies deeper (%d)]",
                              d->player->goldWarp);
        }
        debugLogEvent("GOLDWARP stacked to %d", d->player->goldWarp);
    }
    // b467 (owner round-35): the verb off-hands (net/rod) recharge by FIGHTING, not by idle
    // waiting. This is the landed-hit chokepoint for every player attack (melee, shots,
    // sweeps, cleaves), so each connecting blow rebuilds a little of their charge -- an empty
    // room never rewinds them (the old per-action tick in the turn postlude is gone). A crowd
    // hit by a sweep pays that many charges: engaging the fight is what readies the next trick.
    if (d->player->rodCooldown > 0) d->player->rodCooldown--;
    if (d->player->netCooldown > 0) d->player->netCooldown--;
    // crown_ascent_v2: on the climb, the Grief Echo listens at this same landed-hit
    // chokepoint -- the blow's final roll is the sound it drinks (turn/AscentTurn.cpp).
    ascentEchoRecord(d, dmg);
    return dmg;
}

// Mike Tyson's Gloves: a landed melee blow sends the survivor flying 1-2 tiles straight
// back. Batch 65 (owner spec, after the Double-Step stunlock report): the wall-slam stun
// needs REAL flight -- at least one tile traveled before the wall. A foe punched while
// already backed against the wall can't be re-stunned into a corner forever; instead the
// gloves POWER UP: bonus damage (GLOVE_ROPES_BONUS_PCT% of the blow, and this CAN finish
// the kill). Open floor still leaves the target slowed; a body in the way blocks the
// slide without any wall effect. The inert flash copies never move.
void maybeGloveKnockback(Dungeon *d, Monster *target, int dmgLanded)
{
    if (!playerHasEquipped(*d->player, "Mike Tyson's Gloves"))
        return;
    if (target->dead || target->artifactKind == AK_DUMMY)
        return;
    // b839: no rider on an untouchable body -- the ropes bonus floored at 1 and printed "lands
    // flush for 1 bonus damage" on a Champion the blow itself had just glanced off. Silent: the
    // blow that called this already told the player.
    if (championGlances(d, target, 0, "the gloves' rider", false))
        return;
    int dr = (target->row > d->player->row) - (target->row < d->player->row);
    int dc = (target->col > d->player->col) - (target->col < d->player->col);
    if (dr == 0 && dc == 0)
        return; // no line to punch along (airborne strike from directly above)
    // b349 (owner): AGAINST THE ROPES -- a foe already flush against the wall along the
    // punch line has nowhere to go, so the wall becomes the second fist: EVERY landed
    // punch on it (no coin flip -- the coin only ever decided a launch it can't take)
    // adds GLOVE_ROPES_BONUS_PCT% of the blow, called out in red. This replaces the b303
    // "already pinned, wasted blow" dead end; the no-corner-stunlock rule still holds --
    // the wall pays in blood, never in stun.
    {
        int wr = target->row + dr, wc = target->col + dc;
        if (wr < 1 || wr > MAX_USE_ROW || wc < 1 || wc > MAX_USE_COL
            || d->map[wr][wc].hardness != 0)
        {
            int bonus = max(1, dmgLanded * GLOVE_ROPES_BONUS_PCT / 100);
            target->HP -= bonus;
            flagDamageFlash(target);
            sameTurnGate();
            setMessageColor(COLOR_RED, "you've got %s AGAINST THE ROPES -- the blow lands flush for %d bonus damage!",
                            cleanName(target->name).c_str(), bonus);
            debugLogEvent("GLOVES ropes +%d vs %s (wall-braced)", bonus, cleanName(target->name).c_str());
            if (target->HP <= 0)
            {
                playSound(SFX_KILL);
                int bounty = killEntity(target, d);
                d->map[target->row][target->col].entity = NULL;
                sameTurnGate();
                setMessageColor(COLOR_RED, "%s crumples against the wall -- finished! (+%d gold)",
                                cleanName(target->name).c_str(), bounty);
                debugLogEvent("GLOVES ropes finish %s (+%d gold)", cleanName(target->name).c_str(), bounty);
            }
            return; // braced on stone: there is no launch to roll for
        }
    }
    // Batch 100 (owner): the b94 "must be hit back first" anti-kite gate is REVERTED.
    // The knockback is a GLOVE_KNOCKBACK_PCT% coin-flip per landed punch instead -- a
    // launch can't be counted on turn after turn, which breaks the risk-free juggle a
    // different way -- and a launch that does land throws 2-5 tiles, not 1-2.
    if (generateValue(0, 99) >= GLOVE_KNOCKBACK_PCT)
        return; // this punch just... punches
    // b325 (owner): mass rules for the bloons -- a ZOMG never budges, its launch swallowed by
    // tonnage (message fires only on a would-be launch, so it can't spam every punch).
    // b475 (owner round-36: "make bfb unaffected by knockback to make dealing with the
    // multi-character sprite easier -- also somewhat canonical"): the BFB now joins the ZOMG.
    // Neither multi-cell bloon slides under a punch, so their footprints never desync from the
    // anchor mid-launch (the b470 body only re-lays at the event-loop top). MOABs (1x1) still fly.
    if (target->artifactKind == AK_ZOMG || target->artifactKind == AK_BFB)
    {
        sameTurnGate();
        setMessage(target->artifactKind == AK_ZOMG
                       ? "The ZOMG is too huge to get knocked back!"
                       : "The BFB is too massive to get knocked back!");
        return;
    }
    if (leoHoldsFirm(target)) // b448: the finalist won't be launched off his stage
        return;
    int want = generateValue(GLOVE_KNOCKBACK_MIN, GLOVE_KNOCKBACK_MAX), moved = 0;
    int r = target->row, c = target->col;
    bool slammed = false;
    Monster *tangled = NULL; // b753: the body the launch piled into, if any
    for (int s = 0; s < want; s++)
    {
        int nr = r + dr, nc = c + dc;
        if (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL
            || d->map[nr][nc].hardness != 0)
        {
            slammed = true;
            break;
        }
        if (d->map[nr][nc].entity || (nr == d->player->row && nc == d->player->col))
        { // b753: a body in the way is not just a full stop -- the two of them go down together
            Entity *hitEnt = d->map[nr][nc].entity;
            if (hitEnt && hitEnt != (Entity *) d->player && !hitEnt->dead
                && !((Monster *) hitEnt)->friendly)
            {
                tangled = (Monster *) hitEnt;
            }
            break; // bounced off another body: the slide stops, but it's no wall-slam
        }
        r = nr;
        c = nc;
        moved++;
        // b349 (owner): ANIMATE the launch -- the body itself skids tile by tile instead
        // of teleporting to where it lands. The dwell only spends real time on tiles the
        // player can see; an unseen skid resolves instantly.
        d->map[target->row][target->col].entity = NULL;
        target->row = r;
        target->col = c;
        d->map[r][c].entity = target;
        // b792 (owner round-76): a body driven ACROSS the spikes is bitten by every tile
        // it skids over, the way the assassin dash already bills its lane. The per-tile
        // no-double-bite key makes the landing's spikeMonsterEntered below a free re-ask.
        spikeBiteTile(d, target, r, c);
        if (target->dead)
            break; // shredded mid-skid: killEntity has the corpse, the launch is over
        drawDungeon(*d, 1);
        refresh();
        if (d->player->visible[r][c].hardness == LIT_HARDNESS)
        {
            napms(GLOVE_KNOCK_ANIM_MS);
        }
    }
    if (target->dead)
    { // b792: the spikes ended it mid-flight -- their kill line told the story; no slam/
      // stagger text about a corpse, and no rider lands on one.
        debugLogEvent("GLOVES knockback %s died on the spikes %d tile%s in", cleanName(target->name).c_str(),
                      moved, moved == 1 ? "" : "s");
        return;
    }
    sameTurnGate();
    if (slammed && moved > 0)
    { // it TRAVELED into a wall: the tiles the wall ATE (want - moved) become stun, +2 base.
      // b303 (owner: "mike tyson's gloves should still not be able to stunlock"): the stun
      // only lands when the foe was at least a tile off the wall it hits -- a launch with
      // real distance behind it. A foe already flush against the wall never reaches this
      // walk at all (the b349 AGAINST-THE-ROPES branch above pays in damage, never stun),
      // so a wall-pinned target still can't be corner-stunlocked.
        int eaten = want - moved;                        // knockback tiles the wall prevented
        int stun = GLOVE_WALL_STUN_BASE + eaten;         // 2 + eaten
        if (!mkShrugsOffTempo(target))                   // b645: Meta Knight lands on his feet
        {
            target->frozen += stun;
        }
        playSound(SFX_TRIP); // b712: a body into a wall is a thud; SFX_FREEZE was the
                             // Aegis's crystal shimmer borrowed for want of anything better
        // b363 (owner): the count comes off the line -- the TEXT carries how hurt the slam
        // left them instead (stun runs 2..5: base 2 + up to 3 tiles the wall ate).
        const char *slamRead = stun >= 5 ? "it's OUT COLD!!"
                             : stun == 4 ? "it's barely conscious!!"
                             : stun == 3 ? "it's reeling hard!"
                                         : "it's out on its feet!";
        setMessageColor(COLOR_CYAN, "your punch slams %s into the wall -- %s",
                        cleanName(target->name).c_str(), slamRead);
        debugLogEvent("GLOVES wall-slam stunned %s for %d (%d tiles eaten)",
                      cleanName(target->name).c_str(), stun, eaten);
    }
    else if (tangled)
    { // b753 (owner's spec, verbatim): knocked into a MONSTER and they are BOTH tangled, both
      // losing 1-2 actions. A lost action is a STUN (b621's one meaning), not a slow -- the pair
      // are on the floor, not merely off their pace. Rolled ONCE so the two come free together,
      // the way b566's net frees a pair on the same beat. Note it does not matter whether the
      // launched body traveled: a punch that folds two foes into each other is the point.
      // Meta Knight lands on his feet either way (b645), on whichever end of the pile he is.
        int tangle = generateValue(GLOVE_TANGLE_MIN, GLOVE_TANGLE_MAX);
        if (!mkShrugsOffTempo(target))  { target->frozen += tangle; }
        if (!mkShrugsOffTempo(tangled)) { tangled->frozen += tangle; }
        flagDamageFlash(tangled);
        playSound(SFX_TRIP);
        setMessageColor(COLOR_CYAN, "your punch folds %s straight into %s -- they go down in a heap, tangled!",
                        cleanName(target->name).c_str(), cleanName(tangled->name).c_str());
        debugLogEvent("GLOVES tangle: %s into %s, both frozen %d",
                      cleanName(target->name).c_str(), cleanName(tangled->name).c_str(), tangle);
    }
    else if (moved > 0)
    { // open floor: no wall to slam into and nobody to fold them into -- just staggered
        if (!mkShrugsOffTempo(target))                   // b645: ...and never staggers
        {
            target->slowTurns = GLOVE_SLOW_TURNS;
        }
        playSound(SFX_TRIP); // b712: it was silent -- the loudest thing you do, unheard
        setMessage("your punch sends %s staggering back%s!", cleanName(target->name).c_str(),
                   moved > 1 ? " across the room" : "");
    }
    else
    { // moved 0 with nothing behind it to tangle with -- the wall-flush case became the
      // AGAINST-THE-ROPES branch above (b349), so this is a friendly or the player in the way.
        setMessage("your punch rocks %s, but there's a body wedged right behind it.",
                   cleanName(target->name).c_str());
    }
    debugLogEvent("GLOVES knockback %s %d/%d tile%s%s", cleanName(target->name).c_str(), moved, want,
                  moved == 1 ? "" : "s", slammed ? " (slammed)" : " (staggered)");
    if (moved > 0 && !target->dead)
        spikeMonsterEntered(d, target); // batch 112: punched onto the spikes counts as treading
}

// twin instead -- the damage, and every rider that would have come in with it, dies with
// the copy. Zeroes *damage so the caller's `damage > 0` gating skips the whole landing.
// b558 (owner round-45): the jar of sand's FROZEN HEART -- it stops the whole floor for
// FROZEN_HEART_TURNS of the PLAYER's actions (the monster loop forfeits every turn while
// pc->frozenHeartTurns > 0; the counter ticks down once per player action in the postlude).
// The shared stop, with a reason line.
static void frozenHeartStop(Dungeon *d, const char *line)
{
    d->player->frozenHeartTurns = FROZEN_HEART_TURNS;
    // b713 (owner round-61 #1): arm every guardian's wade from a known state. jarHalfStep is a
    // TOGGLE, and it was left wherever the previous freeze on this floor abandoned it -- so a
    // guardian could flip straight to "act" and take a full-speed swing on the very first beat
    // of a stop. False here means the first beat is always the forfeited one.
    for (int i = 0; i < d->numMons; i++)
        d->monsters[i].jarHalfStep = false;
    playSound(SFX_FREEZE);
    sameTurnGate();
    setMessageColor(COLOR_CYAN, "%s", line);
}

// b595 (owner round-46 #11): the per-monster CUMULATIVE trip. Called from the monster-melee path
// with the attacker and the HP the blow just cost -- it tallies each foe's damage over a fight.
// b615 (owner round-49 #5): the trip is a FLAT threshold now -- when one foe's cumulative damage
// EXCEEDS FROZEN_HEART_DMG_TRIP (any number of blows, not one big one), the jar stops the floor.
// And it fires at most ONCE per foe: the tally is set to a spent sentinel (-1) on the trip, so
// that same monster can never freeze the floor again (no re-arm).
void maybeFrozenHeartCumulative(Dungeon *d, Monster *attacker, int blow)
{
    PC *pc = d->player;
    if (pc->HP <= 0 || blow <= 0 || !attacker || pc->frozenHeartTurns > 0
        || !playerHasEquipped(*pc, "Jar of sand (with a cord)"))
        return;
    if (attacker->frozenHeartDmg < 0)
        return; // b615: this foe already tripped the jar once -- never again
    attacker->frozenHeartDmg += blow;
    if (attacker->frozenHeartDmg > FROZEN_HEART_DMG_TRIP)
    {
        attacker->frozenHeartDmg = -1; // b615: SPENT -- once per enemy, no re-arm
        frozenHeartStop(d, "Something in the jar of sand stiffens -- and suddenly, the world stops...");
        debugLogEvent("FROZEN HEART: %s wore the player past %d HP -> floor stopped %d actions (once/foe)",
                      cleanName(attacker->name).c_str(), FROZEN_HEART_DMG_TRIP, FROZEN_HEART_TURNS);
    }
}

// b595 (owner round-46 #11): the HP-FLOOR auto-save. Called from coTrackDamage (the universal
// player-damage hook) after the player's HP drops -- the FIRST time HP falls to
// FROZEN_HEART_HP_FLOOR or below on a given floor, the jar stops the world to buy an escape.
// Once per floor (frozenHeartFloorUsed, re-armed on arrival in enterNewLevel).
void maybeFrozenHeart(Dungeon *d, int blow)
{
    (void) blow; // no longer a single-blow trip -- the cumulative path owns that
    PC *pc = d->player;
    if (pc->HP <= 0 || pc->HP > FROZEN_HEART_HP_FLOOR || pc->frozenHeartTurns > 0
        || pc->frozenHeartFloorUsed || !playerHasEquipped(*pc, "Jar of sand (with a cord)"))
        return;
    pc->frozenHeartFloorUsed = true;
    frozenHeartStop(d, "The jar of sand shudders as your lifeblood runs low -- the world freezes around you...");
    debugLogEvent("FROZEN HEART auto: HP fell to %d (<=%d) -> floor stopped %d actions (once/floor)",
                  pc->HP, FROZEN_HEART_HP_FLOOR, FROZEN_HEART_TURNS);
}

// The boxing kangaroo's mirror of the gloves: its landed blow hurls the PLAYER 1-2 tiles
// (KANGAROO_KNOCKBACK_MAX -- it did NOT inherit the b100 2-5 tile player launch).
// A wall stops them cold (stunned GLOVE_STUN_TURNS); open floor leaves them at half speed
// for GLOVE_SLOW_TURNS actions. Sets *mapDug so the distance maps rebuild off the player's
// new position before the next monster paths toward the old one.
void knockbackPlayer(Dungeon *d, Monster *attacker, bool *mapDug)
{
    PC *pc = d->player;
    if (pc->flying > 0)
        return; // airborne (the cloak's death-save liftoff, b102): nothing to launch off the ground
    if (playerHasEquipped(*pc, "Boots of the unmoved"))
    { // b331: planted feet -- the launch, the slam, the slow, ALL of it finds no purchase
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "your boots hold their ground -- you don't give an inch!");
        debugLogEvent("GUARD kangaroo knockback refused (boots of the unmoved)");
        return;
    }
    int dr = (pc->row > attacker->row) - (pc->row < attacker->row);
    int dc = (pc->col > attacker->col) - (pc->col < attacker->col);
    if (dr == 0 && dc == 0)
        return;
    int want = generateValue(1, KANGAROO_KNOCKBACK_MAX), moved = 0;
    int r = pc->row, c = pc->col;
    bool slammed = false;
    Monster *tangled = NULL; // b753: the body the kangaroo hurled the player into
    for (int s = 0; s < want; s++)
    {
        int nr = r + dr, nc = c + dc;
        if (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL
            || d->map[nr][nc].hardness != 0)
        {
            slammed = true;
            break;
        }
        if (d->map[nr][nc].entity)
        { // b753: the gloves' own rule, mirrored -- thrown INTO a body and you are both tangled.
          // The fight should teach the item, and until now the guardian's launch just stopped dead
          // against a bystander, which taught nothing. A FRIENDLY is spared: Pikachu is not an
          // obstacle to be piled onto, he is an ally being collided with.
            Entity *hitEnt = d->map[nr][nc].entity;
            if (hitEnt && !hitEnt->dead && !((Monster *) hitEnt)->friendly)
            {
                tangled = (Monster *) hitEnt;
            }
            break; // bounced off a body: no farther, no wall-slam
        }
        r = nr;
        c = nc;
        moved++;
    }
    if (moved > 0)
    {
        d->map[pc->row][pc->col].entity = NULL;
        pc->row = r;
        pc->col = c;
        d->map[r][c].entity = pc;
        *mapDug = true; // the flood source moved mid-turn: the distance maps are stale
        updateVisible(d);
    }
    sameTurnGate();
    if (tangled)
    { // b753: BOTH lose 1-2 actions, one roll so the pile comes apart together. This is the one
      // knockback outcome that costs the kangaroo's own side something, which is exactly why the
      // owner's spec is symmetric -- and boots of the unmoved refused the whole launch upstream,
      // so a player who planted their feet never lands in the heap.
        int tangle = generateValue(GLOVE_TANGLE_MIN, GLOVE_TANGLE_MAX);
        pc->stunned = max(pc->stunned, tangle);
        if (!mkShrugsOffTempo(tangled)) { tangled->frozen += tangle; }
        flagDamageFlash(tangled);
        playSound(SFX_HURT);
        setMessageColor(COLOR_RED, "the blow hurls you straight into %s -- you both go down in a heap!",
                        cleanName(tangled->name).c_str());
        debugLogEvent("GUARD kangaroo tangled the player with %s for %d",
                      cleanName(tangled->name).c_str(), tangle);
    }
    else if (slammed && moved > 0)
    { // real flight into the wall: the slam stuns
        pc->stunned = GLOVE_STUN_TURNS;
        playSound(SFX_HURT);
        setMessageColor(COLOR_RED, "the blow slams you into the wall -- you're stunned!");
    }
    else if (slammed)
    { // ALREADY backed against the wall: no stun (batch 81, owner -- mirrors Mike Tyson's
      // gloves' anti-stunlock rule; a logged run died pinned to a wall and re-stunned every
      // turn). It still rattles you off your pace, but you keep your turn and can fight free.
        pc->slowedTurns = GLOVE_SLOW_TURNS;
        recomputePlayerSpeed(pc);
        playSound(SFX_HURT);
        setMessageColor(COLOR_RED, "the blow pins you against the wall -- you reel, slowed!");
    }
    else
    {
        pc->slowedTurns = GLOVE_SLOW_TURNS;
        recomputePlayerSpeed(pc);
        setMessageColor(COLOR_RED, "the blow hurls you backwards -- you reel, slowed!");
    }
    debugLogEvent("GUARD kangaroo knockback %d tile%s%s", moved, moved == 1 ? "" : "s",
                  (slammed && moved > 0) ? " (SLAMMED: stunned)" : " (slowed)");
}

// b573 (owner round-45 #25): the SLIGHT shove some bruisers land on a hit -- the player is
// nudged straight back up to KNOCKBACK_SLIGHT_MAX tiles, and that's ALL: no wall-slam stun, no
// slow, no lost turn (unlike the kangaroo's launch). Boots of the unmoved and flight refuse it.
void slightKnockbackPlayer(Dungeon *d, Monster *attacker, bool *mapDug)
{
    PC *pc = d->player;
    if (pc->flying > 0)
        return;
    if (playerHasEquipped(*pc, "Boots of the unmoved"))
    {
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "your boots hold their ground -- the shove finds no purchase!");
        return;
    }
    int dr = (pc->row > attacker->row) - (pc->row < attacker->row);
    int dc = (pc->col > attacker->col) - (pc->col < attacker->col);
    if (dr == 0 && dc == 0)
        return;
    int r = pc->row, c = pc->col, moved = 0;
    for (int s = 0; s < KNOCKBACK_SLIGHT_MAX; s++)
    {
        int nr = r + dr, nc = c + dc;
        if (nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL
            || d->map[nr][nc].hardness != 0 || d->map[nr][nc].entity)
            break; // a wall or a body stops the slide -- no slam, it just stops
        r = nr; c = nc; moved++;
    }
    if (moved > 0)
    {
        d->map[pc->row][pc->col].entity = NULL;
        pc->row = r; pc->col = c;
        d->map[r][c].entity = pc;
        *mapDug = true; // the flood source moved: distance maps are stale
        updateVisible(d);
        sameTurnGate();
        setMessage("%s's blow shoves you back a step.", cleanName(attacker->name).c_str());
        debugLogEvent("SHOVE %s nudged the player %d tile%s", cleanName(attacker->name).c_str(),
                      moved, moved == 1 ? "" : "s");
    }
}

// b750 (owner round-65): Sonic's Blue High-Tops MOMENTUM, run once per resolved player action with
// the tile they stood on before it. Every SONIC_STEPS_PER_STACK strides along ONE unbroken line is
// +1 to all three paces (cap SONIC_STACK_MAX, applied in recomputePlayerSpeed); any turn-consuming
// action that is not a stride sheds one, down to the player's ordinary speed.
// A TURN keeps the stacks and only restarts the two-stride count: a corner is not a stop, and a
// dungeon made of corners must not make the boots unusable. Standing still, swinging, shooting or
// rummaging is what actually costs a point.
// Lives here rather than inline in the postlude so the state machine can be driven directly by a
// harness -- the momentum is the whole artifact now, and "I read the code and it looked right" is
// not how this round's mechanics get checked.
void applySonicMomentum(Dungeon &d, int pRowPre, int pColPre)
{
    PC *pc = d.player;
    if (!playerHasEquipped(*pc, "Sonic's Blue High-Tops")) { return; }
    int before = pc->sonicStacks;
    int sdr = pc->row - pRowPre, sdc = pc->col - pColPre;
    if (sdr != 0 || sdc != 0)
    {
        if (sdr < -1) { sdr = -1; }
        if (sdr > 1)  { sdr = 1; }  // a homing dash or an ally swap covers ground in one action:
        if (sdc < -1) { sdc = -1; } // take the HEADING out of it, not the length
        if (sdc > 1)  { sdc = 1; }
        if (sdr == pc->sonicDirR && sdc == pc->sonicDirC)
        {
            if (++pc->sonicHalf >= SONIC_STEPS_PER_STACK)
            {
                pc->sonicHalf = 0;
                if (pc->sonicStacks < SONIC_STACK_MAX) { pc->sonicStacks++; }
            }
        }
        else
        { // a new line: this stride is its first, and the old half-step does not carry over
            pc->sonicDirR = sdr;
            pc->sonicDirC = sdc;
            pc->sonicHalf = 1;
        }
    }
    else
    { // not a stride -- the run is broken and a point bleeds off
        if (pc->sonicStacks > 0) { pc->sonicStacks--; }
        pc->sonicHalf = 0;
        pc->sonicDirR = 0;
        pc->sonicDirC = 0;
    }
    if (pc->sonicStacks != before)
    {
        recomputePlayerSpeed(pc);
        debugLogEvent("SONIC momentum %d -> %d (heading %d,%d half %d) speeds mv%d atk%d rng%d",
                      before, pc->sonicStacks, pc->sonicDirR, pc->sonicDirC, pc->sonicHalf,
                      pc->speed, pc->attackSpeed, pc->rangedSpeed);
    }
}

// (b750: applyDoubleStepPace retired. Batch 63's pin set all three of the player's paces to 1.5x
//  the fastest entity in sight -- so the boots' whole promise was a number the player never chose
//  and never saw, and gear speed, haste and weight were all overwritten while they were worn. The
//  owner replaced it with a momentum RAMP built by running in a straight line; the driver is in the
//  player postlude in TurnHandler and the bonus is added in recomputePlayerSpeed like the other two
//  momentum buffs, so nothing overwrites the ordinary speed maths any more.)

// True if the Wicked Lasers(R) Torch artifact is worn. Its light reveals (and would otherwise let
// the player target) monsters clear across the floor through rock, so while it's equipped ranged
// fire is constrained to real line-of-sight and a per-weapon range cap (see selectTarget).
bool playerHasWickedTorch(const PC *pc)
{
    for (int i = 0; i < EQUIP_SLOTS; i++)
        if (pc->equipment[i].type != NONE
            && cleanName(pc->equipment[i].name).find("Wicked Lasers") != std::string::npos)
            return true;
    return false;
}

// Maximum range (Chebyshev tiles) the equipped ranged weapon can fire while the Wicked Lasers
// Torch is letting the player see across the whole floor. (b209: the Pixilated Crossbow caps at 12.)
// Batch 133 (owner): two Gary-Pokemon immunities. Mewtwo shrugs off EVERY status the player
// can inflict ("Its psychic powers are too strong for ___ to have any effect..."); Blastoise
// DOUSES fire ("It doused the fire with its twin pumps!"). Called at the top of the guardian's
// turn (before any debuff is read) and testable in isolation. The strike's own hit damage
// already landed -- only the lingering effect is refused. Returns true if it deflected one.
bool guardianDeflectsDebuffs(Dungeon *d, Monster *m)
{
    if (!m || m->dead)
        return false;
    if (m->artifactKind == AK_MEWTWO
        && (m->poisoned || m->burnTurns || m->slowTurns || m->fearTurns
            || m->dazzled || m->glowTurns || m->frozen || m->fearFrozen))
    {
        const char *eff = m->burnTurns ? "the flames"
                          : m->poisoned ? "the venom"
                          : (m->frozen || m->fearFrozen) ? "petrification"
                          : m->slowTurns ? "the hobble"
                          : m->fearTurns ? "fear"
                          : m->dazzled ? "the dazzle"
                          : "that trick";
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA, "Its psychic powers are too strong for %s to have any effect...", eff);
        m->poisoned = m->burnTurns = m->burnDmg = m->slowTurns = 0;
        m->fearTurns = m->dazzled = m->glowTurns = m->frozen = m->fearFrozen = 0;
        debugLogEvent("MEWTWO shrugged off %s", eff);
        return true;
    }
    if (m->artifactKind == AK_BLASTOISE && m->burnTurns > 0)
    {
        sameTurnGate();
        setMessageColor(COLOR_BLUE, "It doused the fire with its twin pumps!");
        m->burnTurns = 0;
        m->burnDmg = 0;
        debugLogEvent("BLASTOISE doused the fire");
        return true;
    }
    return false;
}

int rangedMaxDist(const PC *pc)
{
    // b793: the by-name table moved to Items.cpp (bowRangeOf) so every display quotes the
    // number this cap enforces. (b784: with no ranged weapon 'r' refuses; NONE -> 1 here.)
    return bowRangeOf(pc->equipment[RANGED_SLOT]);
}

// Travel identity (batch 60): a shot flies a REAL line. Walk the ray from the player
// toward (tr,tc); the first live body on the lane is what the arrow actually finds --
// the chosen mark only takes it if the lane is clear. Rock shouldn't appear on a
// selectTarget-approved lane, but if the discretizations disagree the shot stops there
// (returns NULL: splintered on stone). The doppelganger's flesh-looking decoys count --
// eating an arrow is exactly their job.
Monster *firstMonsterOnRay(Dungeon *d, int tr, int tc)
{
    int x0 = d->player->col, y0 = d->player->row, x1 = tc, y1 = tr;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;)
    {
        if (!(y0 == d->player->row && x0 == d->player->col))
        {
            if (d->map[y0][x0].hardness != 0)
                return NULL; // splintered against stone mid-lane
            Entity *e = d->map[y0][x0].entity;
            if (e && e != (Entity *)d->player && !e->dead && !((Monster *)e)->friendly)
                return (Monster *)e; // (Pikachu ducks his trainer's shots -- batch 107)
        }
        if (x0 == x1 && y0 == y1)
            return NULL; // clear lane to an empty target cell (shouldn't happen for 'r')
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// Clear line of sight between two cells: a Bresenham ray that returns false if any solid rock
// lies on the path (the endpoints themselves aren't required to be floor). Mirrors the monster
// vision trace -- used so the Wicked Lasers Torch can't fire a ranged shot through a wall.
bool clearLineOfSight(const Dungeon &d, int r0, int c0, int r1, int c1)
{
    int x0 = c0, y0 = r0, x1 = c1, y1 = r1;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, x = x0, y = y0;
    while (!(x == x1 && y == y1))
    {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x == x1 && y == y1) break;          // reached the target cell: path is clear
        if (d.map[y][x].hardness != 0) return false; // an intervening wall blocks the shot
    }
    return true;
}

// b829 (owner round-80 #9): the glyph an AREA FLASH paints on one cell, in one place.
//
// The owner: "swinging with the soulsword moves the player '@' back a tile and appears to
// briefly replace its original location with a '^'." Both halves are one bug, and it is a
// beauty. flashVorpalArea read its glyph as
//     d->map[r][c].entity ? ((Monster *) d->map[r][c].entity)->symbol : ...
// and THE PLAYER IS AN ENTITY ON THE MAP. The wave's 3x3 is centred on the tile the player
// faces, so the player's own cell is always inside it -- the flash therefore downcast the PC
// to Monster* and read whatever byte sits at Monster::symbol's offset (116) inside a PC.
// Measured on this build: a zero. And mvaddch of a control character does not print nothing --
// curses renders it in CARET NOTATION, so a NUL comes out as the two cells "^@". The caret
// lands on the player's real tile and the '@' one column to its right, held for 120 ms and
// then repainted correctly. Read from the '@' the player can see, that is exactly "the '@'
// moved and there is a '^' where it was".
//
// flashDazzleArea and flashNovaArea already asked `entity == player` first; flashSweepArea and
// flashRodArea skip the wielder's cell outright, so neither could hit it. Four siblings, four
// separate answers, and the fifth had none -- the shape this repo keeps paying for. One helper
// now, and every flash goes through it, so a future area effect cannot get it wrong again.
char flashGlyphAt(const Dungeon *d, int r, int c)
{
    char g;
    if (d->map[r][c].entity == (Entity *) d->player)
    {
        g = '@';
    }
    else if (d->map[r][c].entity)
    {
        // b827's lesson in the same breath: a multi-cell bloon draws a body glyph per cell,
        // never its bare symbol, so a flash across a ZOMG stamped a 'Z' over its own nose.
        const Monster *m = (const Monster *) d->map[r][c].entity;
        g = monsterIsBloon(*m) ? bloonBodyGlyphAt(*m, r, c) : m->symbol;
    }
    else if (d->map[r][c].item)
    {
        g = d->map[r][c].item->symbol;
    }
    else
    {
        g = d->map[r][c].type;
    }
    // Never hand curses a control character: it prints those in caret notation, which is TWO
    // cells wide and shunts the rest of the row's flash sideways. That is the whole '^@' above,
    // and a belt for anything else that ever arrives here holding a zero.
    if (g < 32 || g == 127) { g = d->map[r][c].type; }
    return g;
}

// Briefly flashes the 3x3 block centred on (ctr,ctc) bright ORANGE, then repaints -- The
// Soulsword's cleaving wave made visible across its whole area of effect, not just the
// struck foes (b321, owner: the wave wears the blade's warm limbo color, not vorpal red).
// b777: the extR/extC parameters are GONE with b546's deeper row -- the wave is the wave again,
// and the gauntlets paint their own chain (flashChainCells) after it.
void flashVorpalArea(Dungeon *d, int ctr, int ctc)
{
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(ORANGE_PAIR) | A_REVERSE);
    for (int rr = ctr - 1; rr <= ctr + 1; rr++)
        for (int cc = ctc - 1; cc <= ctc + 1; cc++)
        {
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            if (d->map[rr][cc].hardness != 0)
                continue; // don't paint solid rock
            mvaddch(rr, cc, flashGlyphAt(d, rr, cc)); // b829: one glyph rule for every flash
        }
    attroff(COLOR_PAIR(ORANGE_PAIR) | A_REVERSE);
    refresh();
    napms(120);
    drawDungeon(*d, 1);
}

// b434 (owner round-33): raycast a greatsword SWEEP so its arc can't wrap AROUND a wall.
// The blade pivots on the wearer through a 180-degree front arc; a tile at 90 degrees from the
// facing (a "side" tile) is reached only if the 45-degree tile between the facing and it is open
// floor -- so sweeping INTO a wall you're flush against no longer clips the foes to either side
// (the owner's 1-wide-hallway "front and behind" hit). The facing tile and the two 45-degree near
// tiles are always reachable (adjacent to the facing in the arc -- nothing to sweep around).
bool sweepArcReaches(const Dungeon *d, int pr, int pcol, int gdr, int gdc, int rr, int cc)
{
    int dr = rr - pr, dc = cc - pcol;
    if (dr == gdr && dc == gdc)
        return true; // the facing tile itself
    int ivr = clamp(gdr + dr, -1, 1), ivc = clamp(gdc + dc, -1, 1);
    if ((ivr == gdr && ivc == gdc) || (ivr == dr && ivc == dc))
        return true; // adjacent to the facing in the arc -- no intervening cell blocks it
    return d->map[pr + ivr][pcol + ivc].hardness == 0; // side tile: the 45-degree cell must be open
}

// The greatsword SWEEP's answer to flashVorpalArea (batch 95, owner): flashes the swept arc
// bright WHITE -- the front hemisphere (3 ahead + 2 sides) around (pr,pcol) for a facing
// (gdr,gdc), the exact cells the blow reaches -- then repaints. Mirrors the vorpal flash's shape
// so the two heavy swings read the same way.
// b777 (owner round-71 #4): THE CHAIN made visible, and it REPLACES b546's deeper-row paint on the
// sweep and the wave (the owner: "remove the old piercing visual on the gauntlets"). The old visual
// drew a SHAPE, because the old mechanic was a shape; this one draws the BODIES the follow-through
// found, because that is what the mechanic is now. Magenta -- the gauntlets' own catalog colour --
// so it never reads as the weapon's white arc or the Soulsword's orange wave.
void flashChainCells(Dungeon *d, const RuthlessChain &ch)
{
    if (ch.cellCt <= 0) { return; }
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(COLOR_MAGENTA) | A_REVERSE);
    for (int i = 0; i < ch.cellCt; i++)
    {
        int rr = ch.cellR[i], cc = ch.cellC[i];
        if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) { continue; }
        if (d->map[rr][cc].hardness != 0) { continue; }
        char glyph = d->map[rr][cc].entity ? ((Monster *) d->map[rr][cc].entity)->symbol
                   : d->map[rr][cc].item    ? d->map[rr][cc].item->symbol
                                            : d->map[rr][cc].type;
        mvaddch(rr, cc, glyph);
    }
    attroff(COLOR_PAIR(COLOR_MAGENTA) | A_REVERSE);
    refresh();
    napms(RUTHLESS_CHAIN_FLASH_MS);
    drawDungeon(*d, 1);
}

// b651 (owner round-53): THE THRUST. A piercing weapon's lane lights up for one beat -- every
// tile the haft passes through wearing the angle of the thrust ('|', '-', '\\' or '/'). The
// tiles the weapon's own pierce covers are WHITE; the extra tile the RUTHLESS GAUNTLETS drive
// it to is RED, so the gauntlets' reach is legible as a thing the gloves did. With the
// gauntlets on, a plain sword thrusts one tile too -- which is why every weapon flashes then,
// all of it red. Painted over whatever stands there; the frame is restored on the way out.
void flashPierceLane(Dungeon *d, int r0, int c0, int dr, int dc, int whiteTiles, int redTiles)
{
    if ((dr == 0 && dc == 0) || whiteTiles + redTiles <= 0)
    {
        return;
    }
    char glyph = (dr == 0) ? '-' : (dc == 0) ? '|' : ((dr > 0) == (dc > 0)) ? '\\' : '/';
    drawDungeon(*d, 1);
    int rr = r0, cc = c0;
    for (int i = 0; i < whiteTiles + redTiles; i++)
    {
        if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
        {
            break;
        }
        if (d->map[rr][cc].hardness != 0)
        {
            break; // the haft stops at rock, and so does its light
        }
        int pair = i < whiteTiles ? COLOR_WHITE : COLOR_RED;
        attron(COLOR_PAIR(pair) | A_BOLD);
        mvaddch(rr, cc, glyph);
        attroff(COLOR_PAIR(pair) | A_BOLD);
        rr += dr;
        cc += dc;
    }
    refresh();
    napms(PIERCE_FLASH_MS);
    drawDungeon(*d, 1);
}

// b777: the `rows` parameter is GONE with b546's deeper row (see flashChainCells).
void flashSweepArea(Dungeon *d, int pr, int pcol, int gdr, int gdc)
{
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(COLOR_WHITE) | A_REVERSE);
    for (int rr = pr - 1; rr <= pr + 1; rr++)
        for (int cc = pcol - 1; cc <= pcol + 1; cc++)
        {
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            if (rr == pr && cc == pcol)
                continue; // the player's own cell isn't swept
            if ((rr - pr) * gdr + (cc - pcol) * gdc < 0)
                continue; // front hemisphere only (matches the sweep's own filter)
            if (!sweepArcReaches(d, pr, pcol, gdr, gdc, rr, cc))
                continue; // b434: the arc can't wrap around a wall to a side tile
            if (d->map[rr][cc].hardness != 0)
                continue; // don't paint solid rock
            mvaddch(rr, cc, flashGlyphAt(d, rr, cc)); // b829: one glyph rule for every flash
        }
    attroff(COLOR_PAIR(COLOR_WHITE) | A_REVERSE);
    refresh();
    napms(120);
    drawDungeon(*d, 1);
}

// The thunderclap rod's CRACK made visible (batch 188, owner: "give thunderclap rod a visual
// flash"): the whole barrel around the player -- Chebyshev ROD_STUN_RADIUS, the exact cells
// the discharge stuns -- flashes bright CYAN (the rod's color), then repaints. Same read as
// the greatsword/vorpal flashes above.
void flashRodArea(Dungeon *d, int pr, int pcol)
{
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(COLOR_CYAN) | A_REVERSE);
    for (int rr = pr - ROD_STUN_RADIUS; rr <= pr + ROD_STUN_RADIUS; rr++)
        for (int cc = pcol - ROD_STUN_RADIUS; cc <= pcol + ROD_STUN_RADIUS; cc++)
        {
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            if (rr == pr && cc == pcol)
                continue; // the wielder stands at the heart of the thunder, unpainted
            if (d->map[rr][cc].hardness != 0)
                continue; // don't paint solid rock
            mvaddch(rr, cc, flashGlyphAt(d, rr, cc)); // b829: one glyph rule for every flash
        }
    attroff(COLOR_PAIR(COLOR_CYAN) | A_REVERSE);
    refresh();
    napms(120);
    drawDungeon(*d, 1);
}

// b321 (owner): a ghost's body is half a lie -- The Soulsword reads the SOUL instead.
// SPECTRAL monsters and risen shades cannot dodge its wave; the follow-up line says why.
static bool monsterIsEthereal(const Monster &m)
{
    return (m.traits & SPECTRAL) || m.isShade;
}

// The Soulsword's SOUL BLEED (b321, owner; replaces b83's permanent internal injury): every
// landed wave hit tears the victim's soul open. The DoT ticks at the start of each of its
// actions (TurnHandler); consecutive hits STACK it (10/20/30 per tick, SOUL_BLEED_MAX_STACKS)
// and deepen the sap on its HIGHEST stat -- speed vs mean damage, judged on the PRE-BLEED
// values stored at the first stack -- by 25/35/45% (min 1). Every hit refreshes the clock;
// when the bleed clots (soulTurns hits 0) soulBleedRestore returns the stored stat.
// b432 (owner round-33): returns which stat this cut sapped -- SOUL_SAP_STRENGTH (2) or
// SOUL_SAP_QUICKNESS (1) -- so the soul-rend line can name it ("its strength/quickness wanes").
// b658 (owner round-53): `toMax` -- a CRITICAL cut with the Soulsword doesn't deepen the bleed
// a stack, it opens the soul all the way (SOUL_BLEED_MAX_STACKS) in one stroke. The pre-bleed
// stat snapshot is still taken on the FIRST stack, whichever way it is reached, so the sap math
// stays honest (that snapshot is why the jump lives here and not at the call site).
int applySoulBleed(Monster *m, bool toMax)
{
    if (m->soulStacks <= 0)
    {
        m->soulPreSpeed = m->speed;
        m->soulPreDmgBase = m->damage.get_base();
        m->soulStacks = 1;
    }
    else if (m->soulStacks < SOUL_BLEED_MAX_STACKS)
    {
        m->soulStacks++;
    }
    if (toMax)
    {
        m->soulStacks = SOUL_BLEED_MAX_STACKS;
    }
    m->soulTurns = SOUL_BLEED_TURNS;
    int pct = SOUL_BLEED_WEAKEN_BASE_PCT + (m->soulStacks - 1) * SOUL_BLEED_WEAKEN_STACK_PCT;
    // Judge the victim's HIGHEST stat on its pre-bleed numbers: mean damage vs speed. (HP is
    // deliberately not a candidate -- shrinking a pool mid-fight reads as nothing on screen.)
    StatRange preDice = m->damage;
    preDice.set_base(m->soulPreDmgBase);
    int preMean = preDice.avg();
    if (preMean >= m->soulPreSpeed)
    {
        int nb = m->soulPreDmgBase - preMean * pct / 100;
        if (nb < 1) { nb = 1; }
        StatRange vd = m->damage;
        vd.set_base(nb);
        m->damage = vd;
        debugLogEvent("SOULBLEED %s stack %d -> dmg base %d (-%d%%)",
                      cleanName(m->name).c_str(), m->soulStacks, nb, pct);
        return SOUL_SAP_STRENGTH;
    }
    int ns = m->soulPreSpeed * (100 - pct) / 100;
    if (ns < 1) { ns = 1; }
    m->speed = ns;
    debugLogEvent("SOULBLEED %s stack %d -> speed %d (-%d%%)",
                  cleanName(m->name).c_str(), m->soulStacks, ns, pct);
    return SOUL_SAP_QUICKNESS;
}

void soulBleedRestore(Monster *m)
{
    if (m->soulStacks <= 0)
    {
        return;
    }
    m->speed = m->soulPreSpeed;
    StatRange vd = m->damage;
    vd.set_base(m->soulPreDmgBase);
    m->damage = vd;
    m->soulStacks = 0;
    m->soulTurns = 0;
    debugLogEvent("SOULBLEED %s clotted -- stats restored (spd %d, dmg base %d)",
                  cleanName(m->name).c_str(), m->soulPreSpeed, m->soulPreDmgBase);
}

// The Soulsword's cleaving wave (nee the Vorpal Blade's snicker-snack), SHARED by the bump
// attack and the 's'/'a' wave (batch 102/313). Strikes EVERY monster in the 3x3 block
// centered on (ctr,ctc) -- the player's own cell excluded -- each with its own dodge roll
// (ethereal foes get NO roll: the blade reads their soul, b321); every surviving victim
// takes SOUL BLEED (b321, replacing b83's internal injury); the wave flashes ORANGE across
// its whole footprint; each struck foe gets its own soul-rend follow-up line; and the riders
// answer exactly as for a bump: the gloves launch the surviving foe on the CENTER cell, a
// counterstriking boss bites back. Callers set g_playerActionKind/g_maskSneakHit first.
void resolveVorpalCleave(Dungeon *d, int ctr, int ctc)
{
    struct VorpHit { std::string name; int dmg; std::string hpAfter; bool slain; int bounty;
                     bool trueStrike; int soulStacks; int sapStat;
                     bool annihilated; }; // b432: sapStat = which stat wanes; b658: the crit's total rend
    VorpHit hitLog[9]; // at most 8 foes in the 3x3 (the ninth cell is the player)
    int nHits = 0;
    g_soulCritTarget = NULL; // b658: this wave's crit mark is its own -- never a stale pointer
    int hits = 0, slain = 0, bountyTot = 0, totDmg = 0, dodged = 0;
    Monster *survBoss = NULL;
    int survBossDmg = 0;
    Monster *survPrimary = NULL; // struck survivor on the SWUNG-AT cell (gloves knockback)
    int survPrimaryDmg = 0;
    StrikeLedger cleaved; // b268: a mid-cleave teleport can't be cut twice in one wave
    // b777: every cell this wave LANDED on, for the ruthless chain. Gathered here and fired AFTER
    // the wave has fully resolved -- run mid-loop it would carry into a body the wave was about to
    // cut itself, at half power, and the ledger would then pass the real cut over.
    int chainR[9], chainC[9], nChain = 0;
    for (int rr = ctr - 1; rr <= ctr + 1; rr++)
    {
        for (int cc = ctc - 1; cc <= ctc + 1; cc++)
        {
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            if (rr == d->player->row && cc == d->player->col)
                continue; // never the player's own cell
            Entity *tgt = EntityHere(*d, rr, cc);
            if (!tgt || tgt == (Entity *)d->player)
                continue;
            Monster *defender = (Monster *)tgt;
            if (defender->dead)
                continue;
            if (defender->friendly)
                continue; // Partner Pikachu ducks under the wave (batch 107)
            if (cleaved.has(defender))
                continue; // b268: already cut by this wave, wherever it now stands
            cleaved.add(defender);
            if (guardianAirborne(*defender))
            {
                dodged++; // the cleave passes beneath the airborne gargoyle
                continue;
            }
            bool trueStrike = monsterIsEthereal(*defender); // b321: no dodge roll for a ghost
            if (!trueStrike && rollMonsterDodge(defender, *d))
            {
                dodged++;
                continue;
            }
            // b329: a soul read UNGUARDED bleeds deeper -- captured BEFORE the attack mods
            // flip the target aware (mask or airborne ambush = a second stack below).
            bool wasUnaware = !defender->aware
                              && (playerMaskInvisible(*d->player) || d->player->flying > 0);
            int dmg = applyPlayerAttackMods(d, defender, calculateDamageToMonster(*d->player, false));
            // b431 (owner): the raw edge falls off SOUL_FALLOFF_PCT% per tile past the adjacent
            // ring -- the blade is strongest in the hand. The soul bleed/sap below is untouched,
            // so a far-ring foe takes a lighter cut but the SAME bleed. (Distance from the PLAYER,
            // not the aimed center: a bump's primary is adjacent = full, its far flanker = 75%.)
            int soulDist = max(abs(rr - d->player->row), abs(cc - d->player->col));
            if (soulDist > 1 && dmg > 0)
                dmg = max(1, dmg * (100 - SOUL_FALLOFF_PCT * (soulDist - 1)) / 100);
            tgt->HP -= dmg;
            flagDamageFlash(tgt);
            totDmg += dmg;
            hits++;
            if (nChain < 9) { chainR[nChain] = rr; chainC[nChain] = cc; nChain++; } // b777
            VorpHit &vh = hitLog[nHits++];
            vh.name = cleanName(defender->name);
            vh.dmg = dmg;
            vh.trueStrike = trueStrike;
            vh.soulStacks = 0;
            vh.sapStat = 0;
            vh.annihilated = false; // b658: set below if a crit opened this soul outright
            if (tgt->HP <= 0)
            {
                vh.slain = true;
                vh.bounty = killEntity(tgt, d);
                vh.hpAfter = "0";
                bountyTot += vh.bounty;
                slain++;
                d->map[rr][cc].entity = NULL;
            }
            else
            {
                vh.slain = false;
                vh.bounty = 0;
                // b321 (owner): the cut tears the SOUL open -- soul bleed stacks with
                // consecutive hits (DoT + highest-stat sap; see applySoulBleed above).
                // Gated on dmg > 0 (b329): a blow that never landed -- the ronin's parry,
                // untouchable Gary -- must not sap a soul it never touched. And a soul
                // read UNGUARDED (wasUnaware: the mask's or the sky's ambush) opens TWO
                // stacks deep.
                if (dmg > 0)
                {
                    // b658: a crit on this body opens the soul to its deepest stack outright.
                    bool annihilated = (g_soulCritTarget == defender);
                    if (annihilated) { g_soulCritTarget = NULL; }
                    vh.sapStat = applySoulBleed(defender, annihilated);
                    if (wasUnaware)
                    {
                        vh.sapStat = applySoulBleed(defender);
                    }
                    vh.annihilated = annihilated;
                }
                vh.soulStacks = defender->soulStacks;
                vh.hpAfter = monsterHpStr(*d, defender);
                if (defender->isBoss)
                {
                    survBoss = defender;
                    survBossDmg = dmg;
                }
                if (rr == ctr && cc == ctc)
                {
                    survPrimary = defender;
                    survPrimaryDmg = dmg;
                }
            }
        }
    }
    // b777 (owner round-71 #4): b546's extra forward 3x3 is GONE. The gauntlets chain out of the
    // bodies the wave actually cut IN ARM'S REACH instead -- the far ring of the wave is already
    // two tiles out and has nothing left to carry (ruthlessChainFrom's own gate), so in practice
    // this is the near ring's follow-through, which is exactly the shoulder-work the gloves are.
    RuthlessChain chain;
    for (int i = 0; i < nChain; i++) { ruthlessChainFrom(d, chainR[i], chainC[i], cleaved, chain); }
    // The wave is visible whether or not it connects (batch 102): the empty-air swing
    // used to flash while the bump attack only flashed on contact -- now both always do.
    flashVorpalArea(d, ctr, ctc);
    announceSneakStrike(); // sneakstrike callout sits ABOVE the cleave summary if a bonus landed
    playSound(slain > 0 ? SFX_KILL : (hits > 0 ? SFX_HIT : SFX_DODGE));
    sameTurnGate();
    if (hits == 0 && dodged == 0)
        setMessage("The Soulsword's wave passes through empty air.");
    else if (hits == 0)
        setMessage("The Soulsword's wave passes through empty air -- %d dodged!", dodged);
    else if (slain > 0)
        setMessage("The Soulsword cleaves %d foe%s for %d damage -- %d slain! (+%d gold)",
                   hits, hits == 1 ? "" : "s", totDmg, slain, bountyTot);
    else
        setMessage("The Soulsword cleaves %d foe%s for %d damage!", hits, hits == 1 ? "" : "s", totDmg);
    debugLogEvent("MELEE soulsword hit %d, slain %d, dodged %d, %d dmg, +%d gold",
                  hits, slain, dodged, totDmg, bountyTot);
    // After the summary, walk each struck foe individually (keypress between lines)
    // so the player sees exactly what landed where. b321: survivors get the SOUL-REND line
    // (bleeding/oozing/gushing tracks the stacks); a read soul says so first.
    for (int hi = 0; hi < nHits; hi++)
    {
        if (hitLog[hi].trueStrike)
        {
            sameTurnGate();
            setMessage("The Soulsword reads %s's soul and strikes it true!", hitLog[hi].name.c_str());
        }
        sameTurnGate();
        if (hitLog[hi].slain)
            setMessage("you dealt %d damage! %s slain! (+%d gold)",
                       hitLog[hi].dmg, hitLog[hi].name.c_str(), hitLog[hi].bounty);
        else
        {
            static const char *soulWord[] = { "bleeding", "bleeding", "oozing", "gushing" };
            int sw = clamp(hitLog[hi].soulStacks, 1, 3);
            // b432 (owner): name the stat this cut sapped so the sap is legible at the hit.
            const char *sap = hitLog[hi].sapStat == SOUL_SAP_STRENGTH ? " -- its strength wanes!"
                            : hitLog[hi].sapStat == SOUL_SAP_QUICKNESS ? " -- its quickness wanes!" : "";
            // b658 (owner round-53): the crit's own line REPLACES the ordinary rend, after the
            // critical-hit callout the crit already printed.
            if (hitLog[hi].annihilated)
                setMessageColor(COLOR_YELLOW, "The Soulsword ANNIHILATES %s's soul! Its essence is gushing!%s (%s HP)",
                                hitLog[hi].name.c_str(), sap, hitLog[hi].hpAfter.c_str());
            else
                setMessage("You rend %s's soul for %d damage! Its essence is %s!%s (%s HP)",
                           hitLog[hi].name.c_str(), hitLog[hi].dmg, soulWord[sw], sap,
                           hitLog[hi].hpAfter.c_str());
        }
    }
    // b777: the chain reports on its own line, below the wave's per-body rends.
    ruthlessChainReport(d, chain);
    // Mike Tyson's Gloves ride even the Soulsword's cleave: the foe on the
    // swung-at cell is sent flying if it survived the wave.
    if (survPrimary && !survPrimary->dead)
        maybeGloveKnockback(d, survPrimary, survPrimaryDmg);
    if (survBoss)
        bossCounterstrike(d, survBoss, survBossDmg);
    g_soulCritTarget = NULL; // b658: a crit that KILLED its mark leaves no pointer behind
}

// The depth-9 boss's BOSS_COUNTERSTRIKE: if `target` is a counterstriking boss that survived
// the player's blow, it retaliates instantly, outside the turn queue. The retaliation reflects
// BOSS_COUNTERSTRIKE_PCT% of the damage the player just dealt (`playerDmg`), so hitting harder
// hurts more -- a glass-cannon swing bites back. Ends the game on death.
void bossCounterstrike(Dungeon *d, Monster *target, int playerDmg)
{
    if (target->dead || !(target->bossProps & BOSS_COUNTERSTRIKE))
        return;
    // b646 (owner round-53): nothing answers a blow while the jar of sand holds the world --
    // the counterstrike is an action, and a stopped body has none.
    if (jarStopped(*d->player, target))
    {
        debugLogEvent("BOSS counterstrike swallowed -- the jar of sand has the floor stopped");
        return;
    }
    // b302 (owner): the counterstrike is a melee riposte -- it cannot lash back at an
    // AIRBORNE player (Cloak of Levitation). The flier struck from above; the boss's
    // answering blow finds only the air where they hung a moment ago.
    if (d->player->flying > 0)
    {
        debugLogEvent("BOSS counterstrike whiffs -- player is airborne");
        return;
    }
    int reflected = playerDmg * BOSS_COUNTERSTRIKE_PCT / 100;
    if (reflected < 1)
        reflected = 1;
    // Cap per proc: uncapped reflection turned the player's own crits into death spikes (a
    // logged sneak-crit reflected 32 into a 100-HP pool; three procs ended the run mid-offense).
    int cap = max(1, d->player->maxHP * BOSS_COUNTERSTRIKE_CAP_PCT / 100);
    if (reflected > cap)
        reflected = cap;
    int dmg = reflected;
    // Batch 170 (owner: "dungeon lord counterstrike should be affected by shields"): the lash-back
    // is steel like any other blow -- a raised shield facing the boss cuts it by its melee block %
    // (the through-cap stays boss-exempt, same as its ordinary blows), and the bubble drinks what
    // gets past the boards. No jar/riposte off it: the player is mid-offense, not braced to punish.
    bool cutByShield = false;
    if (attackerInBlockArc(*d->player, target->row, target->col))
    {
        const Item &sh = d->player->equipment[OFFHAND_SLOT];
        int cut = shieldBlockCut(sh, dmg, false, true); // b529: lash-back is boss-exempt (no through-cap)
        if (cut > 0)
        {
            dmg -= cut;
            cutByShield = true;
        }
    }
    dmg = bubbleAbsorb(d, dmg);
    if (dmg <= 0)
    {
        sameTurnGate();
        setMessage("%s counterstrikes -- your shield drinks the whole blow!",
                   cleanName(target->name).c_str());
        debugLogEvent("BOSS counterstrike fully absorbed");
        return;
    }
    d->player->HP -= dmg;
    flagDamageFlash(d->player);
    playSound(SFX_HURT);
    sameTurnGate();
    // b399 (owner): a counterstrike stun still obeys the no-more-than-BOSS_STUN_MAX_CHAIN rule.
    if ((target->bossProps & BOSS_STUN) && d->player->bossStunChain < BOSS_STUN_MAX_CHAIN
        && generateValue(0, 99) < BOSS_STUN_PCT)
    {
        d->player->stunned = 1;
        d->player->bossStunChain++;
    }
    setMessage("%s counterstrikes for %d%s! You have %d/%d health",
               cleanName(target->name).c_str(), dmg, cutByShield ? " (blocked)" : "",
               d->player->HP, d->player->maxHP);
    debugLogEvent("BOSS counterstrike for %d%s -> %d/%d HP", dmg,
                  cutByShield ? " (blocked)" : "", d->player->HP, d->player->maxHP);
    if (d->player->HP <= 0)
    {
        playSound(SFX_DEATH);
        char endMsg[128];
        snprintf(endMsg, sizeof(endMsg), "You died to %s's counterstrike.", cleanName(target->name).c_str());
        debugLogEvent("DEATH player killed by %s counterstrike at depth %d",
                      cleanName(target->name).c_str(), d->player->depth);
        playerDeath(*d, endMsg);
        endwin();
        exit(0);
    }
}

// A VENOMOUS monster's landed hit has VENOM_PROC_PCT% chance to poison the player:
// VENOM_DMG HP bleeds away at the end of every player turn for VENOM_TURNS turns
// (a fresh bite refreshes the clock). Eating ANY food purges it -- rations double
// as the antidote, so food becomes a tactical resource, not just a heal.
// Pack tactics: true when another live, aware monster of the attacker's species is ALSO
// adjacent to the player (the flanker doesn't need to act -- its presence opens the gap).
bool packFlanking(const Dungeon &d, const Monster *attacker)
{
    for (int rr = d.player->row - 1; rr <= d.player->row + 1; rr++)
    {
        for (int cc = d.player->col - 1; cc <= d.player->col + 1; cc++)
        {
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            Monster *m = (Monster *)d.map[rr][cc].entity;
            if (!m || (Entity *)m == (Entity *)d.player || m == attacker || m->dead || !m->aware)
                continue;
            if (cleanName(m->name) == cleanName(attacker->name))
                return true;
        }
    }
    return false;
}

// True if any packmate of this monster (same species, itself excluded) lies dead on the
// floor. First blood ends pack wariness: the survivors charge as one.
bool packmateDown(const Dungeon &d, const Monster *mon)
{
    for (int i = 0; i < d.numMons; i++)
    {
        const Monster &m = d.monsters[i];
        if (&m == mon || !m.dead)
            continue;
        if (cleanName(m.name) == cleanName(mon->name))
            return true;
    }
    return false;
}

// True if this monster has at least one LIVING packmate anywhere on the floor (a lone
// survivor has nothing left to coordinate with and fights like any other monster).
bool packHasLivingMate(const Dungeon &d, const Monster *mon)
{
    for (int i = 0; i < d.numMons; i++)
    {
        const Monster &m = d.monsters[i];
        if (&m == mon || m.dead || m.artifactKind == AK_DUMMY)
            continue;
        if (cleanName(m.name) == cleanName(mon->name))
            return true;
    }
    return false;
}

// PACK WARINESS (the door-camp counter): would taking (nextR,nextC) put this pack monster
// ALONE in melee with a player holed up in cramped ground? The logged winning runs' top
// action was "wait" -- park in a doorway and let the pack file in one at a time for free
// bounty. A wary monster holds its distance instead; the caller converts the move into a
// hold. Deliberately NOT applied once first blood is drawn (packmateDown -- the caller
// handles the charge), when a packmate is already engaged (joining a fight is the whole
// point of a pack), or when the player stands in the open (>= PACK_WARY_OPEN_MIN open
// adjacent tiles -- flanking ground, exactly where a pack wants the fight).
bool packHoldsBack(const Dungeon &d, const Monster *mon, int nextR, int nextC)
{
    if (!(mon->traits & PACK) || !mon->aware)
        return false;
    int curGap = max(abs(mon->row - d.player->row), abs(mon->col - d.player->col));
    int newGap = max(abs(nextR - d.player->row), abs(nextC - d.player->col));
    if (curGap <= 1 || newGap > 1)
        return false; // already engaged, or the step doesn't close to melee
    if (!packHasLivingMate(d, mon) || packmateDown(d, mon))
        return false;
    if (packFlanking(d, mon))
        return false; // a packmate is already at the player's throat: pile in
    int open = 0;
    for (int rr = d.player->row - 1; rr <= d.player->row + 1; rr++)
        for (int cc = d.player->col - 1; cc <= d.player->col + 1; cc++)
        {
            if (rr == d.player->row && cc == d.player->col)
                continue;
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            if (d.map[rr][cc].hardness == 0)
                open++; // floor counts even when occupied -- geometry, not traffic
        }
    return open < PACK_WARY_OPEN_MIN;
}

// A CORROSIVE monster's landed hit eats into worn armor: flat defense lost (capped),
// recovering 1 point per player action. Quiet after the first bite -- the sidebar
// ARMOR RENT line carries the ongoing signal, like poison's.
void maybeCorrodeArmor(Dungeon *d, const Monster *mon)
{
    if (!(mon->traits & CORROSIVE))
        return;
    // b532 (owner round-42): Captain America's Shield guarantees no monster side effect gets
    // through (poison, armor-eat, ...) -- the vibranium turns corrosion aside every time.
    if (playerHasEquipped(*d->player, "Captain America's Shield"))
    {
        debugLogEvent("SHRED refused (Captain America's Shield)");
        return;
    }
    // The Great Library (batch 109): a cataloged species' corrosion never lands.
    if (libSpecCataloged(*d->player, *mon))
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "The Ring of The Great Library knows this foe's tricks - you avoid getting corroded!");
        debugLogEvent("SHRED avoided (%s cataloged)", cleanName(mon->name).c_str());
        return;
    }
    bool first = d->player->armorShred == 0;
    d->player->armorShred += CORRODE_SHRED_PER_HIT;
    if (d->player->armorShred > CORRODE_SHRED_CAP)
        d->player->armorShred = CORRODE_SHRED_CAP;
    if (first)
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "%s's bite eats into your armor! (it will mend as you act)",
                        cleanName(mon->name).c_str());
    }
    debugLogEvent("SHRED %s rent armor -%d (total -%d)",
                  cleanName(mon->name).c_str(), CORRODE_SHRED_PER_HIT, d->player->armorShred);
}

void maybeApplyVenom(Dungeon *d, Monster *mon)
{
    if (!(mon->traits & VENOMOUS))
        return;
    // b532 (owner round-42): Captain America's Shield guarantees no side effect lands -- the
    // vibranium sheds venom every time (mirrors maybeCorrodeArmor).
    if (playerHasEquipped(*d->player, "Captain America's Shield"))
    {
        debugLogEvent("VENOM refused (Captain America's Shield)");
        return;
    }
    // The Great Library (batch 109): a cataloged species' venom never finds the vein.
    if (libSpecCataloged(*d->player, *mon))
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "The Ring of The Great Library knows this foe's tricks - you avoid getting poisoned!");
        debugLogEvent("VENOM avoided (%s cataloged)", cleanName(mon->name).c_str());
        return;
    }
    if (generateValue(0, 99) >= VENOM_PROC_PCT)
        return;
    // b755 (Great Library, HAZARD verb): a full card on the effect-riders means the trick REBOUNDS
    // -- once per body, the venom it just landed goes into the hazard instead of into you. Not
    // immunity: a redirect, and a budget, so a long fight with a viper still ends in poison.
    if (libVerbVs(*d->player, *mon) && !(mon->libVerbUsed & 2))
    {
        mon->libVerbUsed |= 2;
        mon->poisoned = min(mon->poisoned + MONSTER_POISON_TURNS, MONSTER_POISON_TURNS);
        flagDamageFlash(mon);
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "you have READ this thing -- you turn the fangs aside and %s takes its own venom!",
                        cleanName(mon->name).c_str());
        debugLogEvent("LIB verb HAZARD: venom rebounded onto %s", cleanName(mon->name).c_str());
        return;
    }
    // b373: an oilskin mantle sheds the worst of it -- the venom soaks in for half the turns.
    d->player->poisonTurns = playerHasEquipped(*d->player, "an oilskin mantle")
                                 ? max(1, VENOM_TURNS / OILSKIN_VENOM_DIV) : VENOM_TURNS;
    sameTurnGate();
    setMessageColor(COLOR_GREEN, "%s's venom courses through your veins! (eat any food to purge it)",
                    cleanName(mon->name).c_str());
    debugLogEvent("VENOM player poisoned by %s (%d turns)", cleanName(mon->name).c_str(), VENOM_TURNS);
}

// b744 (owner round-63 #22): PIKACHU'S CHUG DISCHARGE. Everything within CHUG_DISCHARGE_RADIUS
// tiles of the partner blazes yellow for a beat, then takes CHUG_DISCHARGE_DMG and is PARALYZED.
// Painted the same way the chainmail's dazzle is -- reversed colour over whatever holds the cell
// -- but bounded by RADIUS rather than by sight, because the blast does not care what you can see.
// Friendlies are spared, exactly as the chainmail's flash and nova already spare them (b715).
void pikaChugDischarge(Dungeon *d, Monster *pika)
{
    if (!pika || pika->dead) { return; }
    int cr = pika->row, cc0 = pika->col;
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(COLOR_YELLOW) | A_BOLD | A_REVERSE);
    for (int rr = cr - CHUG_DISCHARGE_RADIUS; rr <= cr + CHUG_DISCHARGE_RADIUS; rr++)
        for (int cc = cc0 - CHUG_DISCHARGE_RADIUS; cc <= cc0 + CHUG_DISCHARGE_RADIUS; cc++)
        {
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) { continue; }
            char glyph;
            if (d->map[rr][cc].entity == (Entity *) d->player) { glyph = '@'; }
            else if (d->map[rr][cc].entity)                    { glyph = ((Monster *) d->map[rr][cc].entity)->symbol; }
            else if (d->map[rr][cc].item)                      { glyph = d->map[rr][cc].item->symbol; }
            else                                               { glyph = d->map[rr][cc].type; }
            mvaddch(rr, cc, glyph);
        }
    attroff(COLOR_PAIR(COLOR_YELLOW) | A_BOLD | A_REVERSE);
    refresh();
    napms(CHUG_FLASH_MS);
    drawDungeon(*d, 1);
    int struck = 0, slain = 0, bounty = 0;
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &m = d->monsters[i];
        if (m.dead || m.friendly || m.artifactKind == AK_DUMMY) { continue; }
        if (max(abs(m.row - cr), abs(m.col - cc0)) > CHUG_DISCHARGE_RADIUS) { continue; }
        if (championGlances(d, &m, CHUG_DISCHARGE_DMG, "Pikachu's discharge", true)) { continue; } // b839
        m.HP -= CHUG_DISCHARGE_DMG;
        flagDamageFlash(&m);
        m.aware = true;
        struck++;
        if (m.HP <= 0)
        {
            bounty += killEntity(&m, d);
            slain++;
        }
        else if (!mkShrugsOffTempo(&m))
        {
            m.frozen = max(m.frozen, CHUG_DISCHARGE_PARALYZE);
        }
    }
    playSound(SFX_ZAP);
    sameTurnGate();
    if (struck == 0)
    {
        setMessageColor(COLOR_YELLOW, "The discharge crackles out across an empty floor.");
    }
    else if (slain > 0)
    {
        setMessageColor(COLOR_YELLOW, "The discharge tears through %d foe%s -- %d dropped! (+%d gold)",
                        struck, struck == 1 ? "" : "s", slain, bounty);
    }
    else
    {
        setMessageColor(COLOR_YELLOW, "The discharge tears through %d foe%s, every one of them locked rigid!",
                        struck, struck == 1 ? "" : "s");
    }
    debugLogEvent("CHUG discharge r%d hit %d, slain %d (+%d gold)",
                  CHUG_DISCHARGE_RADIUS, struck, slain, bounty);
}

// The Gold-Laced Chainmail's flash made VISIBLE: the player's whole lit area blazes orange
// for DAZZLE_FLASH_MS -- the on-screen indicator that the armor just went off. Mirrors
// flashVorpalArea, but painted across every lit cell instead of a 3x3.
static void flashDazzleArea(Dungeon *d)
{
    drawDungeon(*d, 1);
    attron(COLOR_PAIR(ORANGE_PAIR) | A_REVERSE);
    for (int rr = 1; rr <= MAX_USE_ROW; rr++)
        for (int cc = 1; cc <= MAX_USE_COL; cc++)
        {
            if (d->player->visible[rr][cc].hardness != LIT_HARDNESS)
                continue; // only the player's current sight blazes
            mvaddch(rr, cc, flashGlyphAt(d, rr, cc)); // b829: one glyph rule for every flash
        }
    attroff(COLOR_PAIR(ORANGE_PAIR) | A_REVERSE);
    refresh();
    napms(DAZZLE_FLASH_MS);
    drawDungeon(*d, 1);
}

// The Gold-Laced Chainmail answers any blow that lands on its wearer with a BLINDING flash:
// every monster currently in the player's sight is dazzled for 1..DAZZLE_TURNS_MAX of its
// own actions (rolled per monster) -- blind erratic stumbles (see calculateNextCell) that
// can never land on the player. Dazzled monsters render ORANGE while it lasts, the lit
// area flashes orange, and the armor sings its own golden "SHING!". b365 (owner): a MELEE
// attacker (passed in; the arrow sites pass NULL) also rolls CHAINMAIL_BURN_PCT% to catch
// alight off the celestial gold -- guaranteed while Wukong's blessing burns.
// b715 (owner round-61 #3): FRIENDLIES are spared, both the blind and the burn -- Partner
// Pikachu and the Shopkeeper stand in the player's own lit sightline by definition, which is
// exactly why a flash keyed on "everything I can see" caught them.
void maybeChainmailFlash(Dungeon *d, Monster *attacker)
{
    if (!playerHasEquipped(*d->player, "Gold-Laced Chainmail"))
        return;
    bool burned = false;
    if (attacker && !attacker->dead && !attacker->friendly && attacker->artifactKind != AK_DUMMY
        && (d->player->wukongTurns > 0 || generateValue(0, 99) < CHAINMAIL_BURN_PCT))
    {
        attacker->burnTurns = max(attacker->burnTurns, BURN_TURNS);
        attacker->burnDmg = max(attacker->burnDmg, CHAINMAIL_BURN_DMG);
        burned = true;
    }
    int dazzledCt = 0;
    for (int i = 0; i < d->numMons; i++)
    {
        Monster &m = d->monsters[i];
        if (m.dead)
            continue;
        // b715 (owner round-61 #3: "pikachu should not be affected by gold chainmail flash").
        // The armor goes off because something hit YOU, and it blinded everything with eyes on
        // the room -- including the partner standing at your shoulder, who then spent his next
        // actions stumbling blind (calculateNextCell's dazzle wander) instead of fighting for
        // you. Your own gear does not blind your own ally. This is the predicate the game's two
        // other player-fired blinds -- the Wicked Lasers nova and the bright lantern's flare --
        // have always used; the chainmail was the one that never learned it.
        if (m.friendly)
            continue;
        if (d->player->visible[m.row][m.col].hardness != LIT_HARDNESS)
            continue; // the flash only blinds what shares the player's lit sightline
        m.dazzled = generateValue(1, DAZZLE_TURNS_MAX);
        dazzledCt++;
    }
    if (dazzledCt > 0 || burned)
    {
        playSound(SFX_DAZZLE);
        flashDazzleArea(d);
        sameTurnGate();
        if (burned)
            setMessageColor(ORANGE_PAIR, "Your chainmail erupts in a blazing flash! %s burned, %d dazzled!",
                            cleanName(attacker->name).c_str(), dazzledCt);
        else
            setMessageColor(ORANGE_PAIR, "Your chainmail erupts in a blinding flash! %d dazzled!", dazzledCt);
        debugLogEvent("FLASH chainmail dazzled %d%s", dazzledCt, burned ? " + lit the attacker" : "");
    }
}

// b365 (owner): the chainmail's 'a' -- WUKONG'S BLESSING. Sun Wukong survived Laozi's
// furnace; his armor remembers. For WUKONG_FURNACE_TURNS player actions every melee
// attacker catches fire GUARANTEED (the CHAINMAIL_BURN_PCT roll waived; the dazzle is
// unchanged), and -- b367 (owner) -- the wearer's own melee blows light their mark with
// a fiercer fire (WUKONG_MELEE_BURN_TURNS x WUKONG_MELEE_BURN_DMG; the block lives in
// applyPlayerAttackMods). Then the gold cools for WUKONG_FURNACE_CD actions. Lighting
// it costs the action; a refusal costs nothing.
bool wukongBlessing(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->wukongTurns > 0)
    {
        setMessage("the blessing already burns -- %d action%s left.",
                   pc->wukongTurns, pc->wukongTurns == 1 ? "" : "s");
        return false;
    }
    if (pc->wukongCooldown > 0)
    {
        setMessage("the gold is still cooling -- %d actions before it can blaze again.",
                   pc->wukongCooldown);
        return false;
    }
    pc->wukongTurns = WUKONG_FURNACE_TURNS;
    pc->wukongCooldown = WUKONG_FURNACE_CD;
    playSound(SFX_DAZZLE);
    setMessageColor(COLOR_YELLOW, "You call on the Monkey King -- the celestial links blaze with remembered furnace-fire! (attackers WILL burn, and your blows carry the flame; %d actions)",
                    WUKONG_FURNACE_TURNS);
    debugLogEvent("WUKONG blessing lit (%d actions, %d cooling after)",
                  WUKONG_FURNACE_TURNS, WUKONG_FURNACE_CD);
    return true;
}

// An ARCHER monster's ranged attack: an AWARE archer with real line of sight and the player
// ARCHER_MIN_RANGE..ARCHER_RANGE Chebyshev tiles away fires instead of moving (adjacent it
// closes to melee like anything else; unaware or blinded it wanders). The arrow respects the
// player's evasion (less the archer's accuracy) and armor mitigation like any blow -- but it
// arrives from OUTSIDE melee reach, so breaking the sightline, closing the gap, or out-ranging
// it are all real answers. Returns true if a shot was taken (hit or dodged) -- the shot is
// the whole action. (b364: the Winter Soldier rides this path too; his shots read as rifle
// rounds, and his own catch/return trick lives in the PLAYER's ranged path, not here.)
// b443 (owner round-34): the incoming enemy arrow made visible -- a projectile glyph walks from
// the shooter (sr,sc) to the player, drawn only on lit cells (a shaft out of the dark shows only
// where it crosses the light). The mirror of PlayerInput's animateRangedShot (shooter -> player).
// b660 (owner round-54): ONE lane animation, generalized out of the enemy arrow above so any
// flying thing can borrow it -- a glyph walks the Bresenham line from (sr,sc) to (tr,tc). A
// `glyph` of 0 takes the direction's own shaft ('-', '|', '\', '/'), the way an arrow reads;
// anything else is drawn as given. Only LIT cells are painted (a shot out of the dark shows
// only where it crosses the light) and the target tile is left to the hit flash that follows.
static void animateBolt(Dungeon *d, int sr, int sc, int tr, int tc, int colorPair, char glyph)
{
    PC *pc = d->player;
    int dxT = tc - sc, dyT = tr - sr;
    if (dxT == 0 && dyT == 0)
        return;
    if (glyph == 0)
    {
        glyph = (abs(dyT) * 2 < abs(dxT)) ? '-'
              : (abs(dxT) * 2 < abs(dyT)) ? '|'
              : ((dyT >= 0) == (dxT >= 0)) ? '\\' : '/';
    }
    int x = sc, y = sr;
    int dx = abs(tc - x), sx = x < tc ? 1 : -1;
    int dy = -abs(tr - y), sy = y < tr ? 1 : -1;
    int err = dx + dy;
    for (int steps = 0; steps < 60; steps++)
    {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x == tc && y == tr)
            break; // arrived -- the hit/dodge flash lands there
        if (x < 1 || x > MAX_USE_COL || y < 1 || y > MAX_USE_ROW)
            break;
        if (d->map[y][x].hardness != 0)
            break;
        if (pc->visible[y][x].hardness != LIT_HARDNESS)
            continue; // the dark leg of the flight: nothing to draw
        if (animSkipping())
            break; // b675: the skip is latched -- drop the remaining frames, not just their waits
        drawDungeon(*d, 1);
        attron(COLOR_PAIR(colorPair) | A_BOLD);
        mvaddch(y, x, glyph);
        attroff(COLOR_PAIR(colorPair) | A_BOLD);
        refresh();
        animPause(RANGED_SHOT_ANIM_MS); // b675
    }
    drawDungeon(*d, 1); // wipe the last in-flight frame before the shot resolves
}

static void animateEnemyShot(Dungeon *d, int sr, int sc)
{
    animateBolt(d, sr, sc, d->player->row, d->player->col, COLOR_WHITE, 0);
}

// Compass phrase for a unit direction ("" for 0,0: the all-around brace has no facing).
const char *dirLabel(int dr, int dc)
{
    static const char *names[3][3] = {
        { "to the NW", "to the N", "to the NE" },
        { "to the W",  "",         "to the E"  },
        { "to the SW", "to the S", "to the SE" },
    };
    return names[dr + 1][dc + 1];
}

bool archerTryShoot(Dungeon *d, Monster *mon, int playerTurn, int powerPct)
{
    PC *pc = d->player;
    if (!(mon->traits & ARCHER) || !mon->aware || mon->dead)
        return false;
    if (mon->fearTurns > 0)
        return false; // a routed archer runs -- it does not stop to shoot (bronze warhorn)
    if (mon->nettedTurns > 0)
        return false; // b566 (#34): a netted archer can't draw -- the cords bind its arms entirely
    if (pc->flying > 0 && !mon->knowsFlier && !monsterIsBloon(*mon))
        return false; // b323: only an archer that KNOWS the flier draws a bead on it
    if (pc->ringVeil && !monsterPlacesVeiled(*mon))
        return false; // b324: no archer looses at a presence it cannot place (the Ring's veil; b838)
    int dist = max(abs(mon->row - pc->row), abs(mon->col - pc->col));
    // The elven deadeye out-ranges every ordinary archer: its bow reaches as far as its
    // (player-matched) eyes do. Everything else keeps the standard ARCHER_RANGE.
    int maxRange = (mon->artifactKind == AK_INFINITY) ? mon->visionRange : ARCHER_RANGE;
    // b238: a RETREATING shot (powerPct < 100) may loose from inside the minimum -- the
    // deadeye fires as the gap opens under his own back-step.
    if ((dist < ARCHER_MIN_RANGE && powerPct >= 100) || dist > maxRange)
        return false;
    // The Keeper of the Archives (batch 113): once the player closes to its melee
    // distance the ledger-bow goes over its shoulder -- it fights with its hands.
    if (mon->artifactKind == AK_ARCHIVES && dist <= ARCHIVE_MELEE_DIST)
        return false;
    if (!clearLineOfSight(*d, mon->row, mon->col, pc->row, pc->col))
        return false;
    // Travel identity cuts both ways (batch 60): an archer whose LANE is fouled by another
    // body -- packmate or rival -- holds its fire rather than shoot a friend in the back.
    // Standing behind one monster is now real cover against the one behind it.
    {
        int x0 = mon->col, y0 = mon->row, x1 = pc->col, y1 = pc->row;
        int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        for (;;)
        {
            if (!(y0 == mon->row && x0 == mon->col))
            {
                if (y0 == pc->row && x0 == pc->col)
                    break; // reached the player: the lane is clear
                Entity *e = d->map[y0][x0].entity;
                if (e && e != (Entity *)pc && !e->dead)
                    return false; // a body in the lane: it holds the shot
            }
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
    // b759 THE CLOSE: while the Keeper holds that card it refuses to trade at range at all -- "a
    // patient weapon; I am not patient". It comes instead, and the approach is the threat. Lateral,
    // not a negation: your bow is untouched, it simply will not stand still and be shot at.
    if (mon->artifactKind == AK_ARCHIVES && archivesHolds(*mon, ARCHIVE_CARD_CLOSE))
        return false;
    if (mon->lastAttackTurn == playerTurn)
        return false; // same one-hit-per-player-turn gate as melee
    // b414 (owner): a foe the gallop just crashed into can't steady a point-blank draw
    // either -- the charge's free exchange covers the archers too.
    if (mon->chargeStunned)
    {
        mon->chargeStunned = false;
        mon->lastAttackTurn = playerTurn;
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "%s is still reeling from your charge -- its shot dies unloosed!",
                        cleanName(mon->name).c_str());
        debugLogEvent("CHARGE stagger eats %s's shot", cleanName(mon->name).c_str());
        return true; // its action was spent reeling
    }
    mon->lastAttackTurn = playerTurn;
    // b424 (owner: guardian text "doesn't always display -- goes with the gary defect"):
    // a guardian archer loosing from beyond the player's light announces itself with its
    // first arrow -- the deadeye no longer snipes a nameless fight (no-op once shown).
    if (mon->artifactKind != AK_NONE)
        announceGuardianNow(*d, *mon);
    // b364: the Winter Soldier shoots a RIFLE, not a bow -- the noun is the whole disguise
    // (same math, same evasion, same block); everything else here still says arrow.
    const char *proj = (mon->artifactKind == AK_AEGIS) ? "rifle round" : "arrow";
    playSound(SFX_RANGED); // the enemy loose is audible too -- the player HEARS incoming fire
    animateEnemyShot(d, mon->row, mon->col); // b443: the shaft flies in, visible where it's lit
    // b443 (owner round-34): if the shooter stands in the dark, the player never sees WHO loosed
    // -- the outcome lines read "something" and the hit names the bearing it came from. A guardian
    // has already announced itself (announceGuardianNow above), so it keeps its name.
    bool seenShooter = pc->visible[mon->row][mon->col].hardness == LIT_HARDNESS
                       || mon->artifactKind != AK_NONE;
    std::string who = seenShooter ? cleanName(mon->name) : std::string("something");
    // The bearing the shot CAME FROM = the shooter's direction relative to the player.
    char fromDir[4];
    { int fi = 0;
      if (mon->row < pc->row) { fromDir[fi++] = 'N'; } else if (mon->row > pc->row) { fromDir[fi++] = 'S'; }
      if (mon->col < pc->col) { fromDir[fi++] = 'W'; } else if (mon->col > pc->col) { fromDir[fi++] = 'E'; }
      fromDir[fi] = '\0'; }
    move(MESSAGE_ROW, 0);
    clrtobot();
    // Unintelligent archers (the skeletal archer / kobold slinger tier) have naturally
    // imperfect aim: the shot itself goes wide ARCHER_LOWTIER_HIT_PCT% of the time, before
    // the player's evasion even matters. Smart archers (dark elf, the deadeye) aim true.
    if (!(mon->traits & INTELLIGENCE) && generateValue(0, 99) >= ARCHER_LOWTIER_HIT_PCT)
    {
        drawDungeon(*d, 1);
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessage("an arrow from %s goes wide of the mark.", who.c_str());
        debugLogEvent("ARCHER %s shot went wide (natural miss)", cleanName(mon->name).c_str());
        return true;
    }
    // Miyamoto's Daisho (batch 58, owner spec): the paired blades cut arrows out of the
    // air -- a flat DAISHO_ARROW_SLICE_PCT% per incoming shot, rolled BEFORE evasion and
    // beyond its cap ("no matter what"): the blades answer whatever the gear misses.
    if (hasDaisho(pc) && generateValue(0, 99) < DAISHO_ARROW_SLICE_PCT)
    {
        drawDungeon(*d, 1);
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "your blades flash -- %s's %s drops in two pieces at your feet!",
                        cleanName(mon->name).c_str(), proj);
        debugLogEvent("DAISHO sliced %s's arrow from the air", cleanName(mon->name).c_str());
        return true;
    }
    // b352 (owner): the razorfiend's copied power -- the cape twitches its wearer aside and
    // the shot swerves. A flat CAPE_REFLEX_PCT% before evasion (the daisho-slice pattern),
    // doubled while the cloth is shiny (capeAmp).
    if (pc->capeBuff == CAPE_REFLEX && playerHasEquipped(*pc, "Kirby's Tablecloth")
        && generateValue(0, 99) < capeAmp(*pc, CAPE_REFLEX_PCT))
    {
        drawDungeon(*d, 1);
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA, "the cape twitches you aside -- %s's %s swerves wide!",
                        cleanName(mon->name).c_str(), proj);
        debugLogEvent("CAPE reflex slipped %s's arrow", cleanName(mon->name).c_str());
        return true;
    }
    // b755 (Great Library, SHARPSHOOTER verb): a full card on the archers means you CATCH the shot
    // -- and the shaft goes in your quiver. Not a dodge: you are up an arrow. Every shot, because
    // reading an archer's release is a standing skill, not a trick with a budget; the counterplay
    // is that a sharpshooter that closes to melee stops being a sharpshooter.
    if (libVerbVs(*pc, *mon))
    {
        // The caught shaft only goes in the quiver if the player's own bow can use it -- an
        // archer's arrow is no use to someone carrying a crossbow. Otherwise it is just caught.
        int caught = -1;
        for (int at = 0; at < AMMO_TYPE_COUNT && caught < 0; at++)
        {
            if (ammoFitsWeapon(pc->equipment[RANGED_SLOT], at)) { caught = at; }
        }
        if (caught >= 0) { pc->ammoByType[caught]++; }
        drawDungeon(*d, 1);
        playSound(SFX_PICKUP);
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "you have read every page on these -- your hand is already where the %s will be. Caught%s",
                        proj, caught >= 0 ? " -- and pocketed." : ".");
        debugLogEvent("LIB verb SHARPSHOOTER: caught %s's %s (ammo type %d)",
                      cleanName(mon->name).c_str(), proj, caught);
        return true;
    }
    // b373: an arrow-catcher's drape -- the hanging folds swallow a flat DRAPE_SLIP_PCT% of
    // incoming projectiles (additive with the cape's reflex twitch, rolled before evasion).
    if (playerHasEquipped(*pc, "an arrow-catcher's drape")
        && generateValue(0, 99) < DRAPE_SLIP_PCT)
    {
        drawDungeon(*d, 1);
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessageColor(COLOR_CYAN, "%s's %s tangles in your drape and drops harmless!",
                        cleanName(mon->name).c_str(), proj);
        debugLogEvent("DRAPE swallowed %s's %s", cleanName(mon->name).c_str(), proj);
        return true;
    }
    // Whether the shot comes at the braced shield's facing (batch 54): gates both the
    // mind's-eye dodge bonus in the evasion roll and the block cut below.
    bool inArc = attackerInBlockArc(*pc, mon->row, mon->col);
    // b323 (owner): shooting a FLIER is harder -- the archer's accuracy is shaved by
    // LEVITATION_ARCHER_ACC_DROP (evasion binds after accuracy subtracts, so the drop
    // reads as extra miss chance inside the same clamp).
    int shotAcc = mon->accuracy - (pc->flying > 0 ? LEVITATION_ARCHER_ACC_DROP : 0);
    // (b755: the class card's flat evasion step is retired -- shots read ordinary evasion now.)
    if (generateValue(0, 99) < clamp(playerEvasionPct(*pc, shotAcc, inArc, true), 0, 90))
    {
        drawDungeon(*d, 1);
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessage("%s %s from %s hisses past your ear!",
                   mon->artifactKind == AK_AEGIS ? "a" : "an", proj, who.c_str());
        debugLogEvent("ARCHER %s shot dodged", cleanName(mon->name).c_str());
        return true;
    }
    int damage = calculateDamageToPlayer(*mon, *pc, monsterBlowDefPct(*d, *mon));
    if (powerPct < 100)
        damage = max(1, damage * powerPct / 100); // b238: loosed on the run -- half force
    // The Archives' bow is the weaker of its two arms (batch 113, owner: "the melee
    // attack is more powerful") -- and Sturm's banner sharpens every OTHER archer's eye.
    if (mon->artifactKind == AK_ARCHIVES)
        damage = max(1, damage * ARCHIVE_BOW_PCT / 100);
    if (mon->artifactKind != AK_STURM && !mon->friendly && sturmStands(*d))
        damage += max(1, damage * STURM_BUFF_PCT / 100);
    // An ASSASSIN archer (the dark elf sharpshooter) places its bolts like a duelist
    // places a point: the landed shot may thread a gap in the armor (batch 52).
    if ((mon->traits & ASSASSIN) && generateValue(0, 99) < MONSTER_CRIT_PCT)
    {
        damage += damage * MONSTER_CRIT_BONUS_PCT / 100;
        sameTurnGate();
        setMessageColor(COLOR_RED, "the bolt threads a gap in your armor -- a VITAL hit!");
        debugLogEvent("CRIT %s vital shot on the player", cleanName(mon->name).c_str());
    }
    // b565 (owner round-45 #4/#12): a scalemail cuirass blunts the incoming shaft by a flat
    // amount -- SCALEMAIL_DRAGON_ARROW_CUT while the dragonscale aegis is braced with it (the
    // scale-set synergy), else SCALEMAIL_ARROW_CUT. Rolled before the shield block; a blunted
    // tip still gets caught on the boards after.
    if (damage > 0 && playerHasEquipped(*pc, "Scalemail cuirass"))
    {
        int cut = playerHasEquipped(*pc, "Dragonscale aegis")
                      ? SCALEMAIL_DRAGON_ARROW_CUT : SCALEMAIL_ARROW_CUT;
        int before = damage;
        damage = max(1, damage - cut);
        if (damage < before)
        {
            sameTurnGate();
            setMessageColor(COLOR_WHITE, "The scalemail blunts the arrow tip!");
            debugLogEvent("SCALEMAIL blunted %d (%d->%d)", cut, before, damage);
        }
    }
    // Off-hand block (branch offhand_mechanics): a braced shield is at its BEST against
    // what it can see coming across the room -- the ranged block percentage is higher
    // than the melee one everywhere, and a blocked shot carries no venom. Batch 54: the
    // shield must be FACING the archer (inArc), and every blocker takes its cut here --
    // the mind's eye's dodge bonus already rode the evasion roll above, and what the eye
    // fails to read it still catches on the boards.
    bool blocked = false;
    if (inArc)
    {
        const Item &sh = pc->equipment[OFFHAND_SLOT];
        // b576 (owner round-45 #33): the mirrored greatshield REFLECTS projectiles -- braced
        // toward the archer, the shot bounces off its curve, fully negated, and flies BACK to
        // strike the shooter for what it would have dealt you. A hard counter to ranged, paid for
        // by having to FACE the shooter (inArc). (Its melee block + all-sides cover are unchanged;
        // the old dazzle-on-melee rider is retired -- it overlapped the Gold-Laced Chainmail.)
        if (cleanName(sh.name) == "Mirrored greatshield")
        {
            int incoming = damage;
            blocked = true;
            damage = 0;
            playSound(SFX_DODGE);
            if (!mon->dead && !mon->isBoss)
            {
                mon->HP -= incoming;
                flagDamageFlash(mon);
                mon->aware = true;
            }
            drawDungeon(*d, 1);
            sameTurnGate();
            if (!mon->isBoss && mon->HP <= 0 && !mon->dead)
            {
                playSound(SFX_KILL);
                int b = killEntity(mon, d);
                d->map[mon->row][mon->col].entity = NULL;
                setMessageColor(COLOR_CYAN, "the mirror hurls the %s back -- it strikes %s down for %d! (+%d gold)",
                                proj, who.c_str(), incoming, b);
            }
            else if (!mon->isBoss)
                setMessageColor(COLOR_CYAN, "the mirror hurls the %s back -- %s takes %d of its own!",
                                proj, who.c_str(), incoming);
            else
                setMessageColor(COLOR_CYAN, "the %s glances off the mirror's curve!", proj);
            debugLogEvent("REFLECT mirrored greatshield bounced %d at %s", incoming, cleanName(mon->name).c_str());
        }
        else
        {
            // b529: flat-or-percent, ranged. The flat boards cut their (higher) ranged flat; the
            // percentage walls keep the b74 through-cap (bosses don't shoot -- no exemption needed).
            int cut = shieldBlockCut(sh, damage, true, false);
            if (cut > 0)
            {
                blocked = true;
                damage -= cut;
                playSound(SFX_DODGE);
                drawDungeon(*d, 1);
                sameTurnGate();
                if (damage <= 0)
                    setMessageColor(COLOR_CYAN, "%s's %s shatters on %s!",
                                    who.c_str(), proj, cleanName(sh.name).c_str());
                else
                    setMessageColor(COLOR_CYAN, "%s swallows most of the %s's force! (-%d damage)",
                                    cleanName(sh.name).c_str(), proj, cut);
                debugLogEvent("BLOCK %s cut %d from %s's arrow (%d through)",
                              cleanName(sh.name).c_str(), cut, cleanName(mon->name).c_str(),
                              damage > 0 ? damage : 0);
            }
        }
    }
    // (a second silhouette absorbed here until batch 106 replaced it)
    // floor's shadow twin can eat it (venom and all; the zeroed damage exits just below).
    if (damage <= 0)
        return true; // the shot was its whole action, fully spent on the shield
    // Shield-bubble armor (batch 109): the bubble drinks the shot before the flesh does.
    damage = bubbleAbsorb(d, damage);
    if (damage <= 0)
    {
        maybeChainmailFlash(d); // the landed (absorbed) shot still answers in light
        return true;
    }
    // Cloak of Levitation death-save (batch 81): a killing shot is survived once per run too,
    // leaving the player at 1 HP (mirrors the melee guard in the event loop).
    bool cloakSaved = false;
    if (damage >= pc->HP && pc->HP > 1 && !pc->cloakDeathSaveUsed
        && playerHasEquipped(*pc, "The Cloak of Levitation"))
    {
        damage = pc->HP - 1;
        pc->cloakDeathSaveUsed = true;
        cloakSaved = true;
    }
    pc->HP -= damage;
    flagDamageFlash(pc);
    coTrackDamage(d, damage); // Nell's meter charges off spilled blood (b109)
    if (damage > 0 && mon->burrSnagged)
    {
        // b380/b563: a landed shot shakes the archer free of the shadow-mark too
        // (b783: spoken now, same reason as the melee seam -- a silent clear made the
        // cloak's next non-message read as a failure to mark).
        mon->burrSnagged = false;
        if (playerHasEquipped(*pc, "Cloak of shadows"))
            setMessageColor(COLOR_MAGENTA, "%s finds you again -- the shadow-mark is lost.",
                            cleanName(mon->name).c_str());
        debugLogEvent("SHADOW %s shakes free (landed a shot)", cleanName(mon->name).c_str());
    }
    if (pc->HP <= 0)
    {
        playSound(SFX_DEATH);
        char endMsg[128];
        if (seenShooter)
            snprintf(endMsg, sizeof(endMsg), "You were shot down by %s from across the room.",
                     cleanName(mon->name).c_str());
        else
            snprintf(endMsg, sizeof(endMsg), "An arrow from the %s dark cut you down where you stood.",
                     fromDir[0] ? fromDir : "");
        debugLogEvent("DEATH player shot by %s for %d at depth %d",
                      cleanName(mon->name).c_str(), damage, pc->depth);
        playerDeath(*d, endMsg);
        endwin();
        exit(0);
    }
    drawDungeon(*d, 1);
    playSound(SFX_HURT);
    sameTurnGate();
    if (seenShooter)
        setMessage("%s shoots you%s for %d! You have %d/%d health",
                   who.c_str(), powerPct < 100 ? " ON THE RUN" : "", damage, pc->HP, pc->maxHP);
    else
        setMessageColor(COLOR_RED, "Something shot you from the %s for %d! You have %d/%d health",
                        fromDir[0] ? fromDir : "dark", damage, pc->HP, pc->maxHP);
    debugLogEvent("ARCHER %s hit player for %d%s -> %d/%d HP",
                  cleanName(mon->name).c_str(), damage, powerPct < 100 ? " (retreating shot)" : "",
                  pc->HP, pc->maxHP);
    if (cloakSaved)
    {
        playSound(SFX_DODGE);
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "The Cloak of Levitation snatches you from death -- you cling to life at 1 HP! (it can do this but once)");
        debugLogEvent("CLOAK death-save fired (shot): player left at 1 HP");
        // Batch 102 (owner): the rescue IS a flight -- a full LEVITATION_RANGE wind, even if
        // this layer's own liftoff is spent (and without spending it). Mirrors the melee
        // guard in the event loop: off the entity grid until landing.
        if (pc->flying <= 0)
        {
            pc->flying = LEVITATION_RANGE;
            d->map[pc->row][pc->col].entity = NULL;
            sameTurnGate();
            setMessageColor(COLOR_GREEN, "-- and sweeps you into the AIR! (%d flight; 'a' lands, '5' strikes below)",
                            pc->flying);
            debugLogEvent("FLIGHT death-save liftoff at (%d,%d) (%d points)", pc->row, pc->col, pc->flying);
        }
    }
    if (pc->chugging > 0)
    { // an arrow in the ribs spills the jug like any other hit
        pc->chugging = 0;
        sameTurnGate();
        setMessageColor(COLOR_RED, "your chugging was interrupted...");
    }
    // Batch 108 (owner shield rework): a blocked shot only strips its venom
    // EFFECT_BLOCK_PCT% of the time -- the boards eat the force, not always the trick.
    if (!blocked || generateValue(0, 99) >= EFFECT_BLOCK_PCT)
        maybeApplyVenom(d, mon); // poisoned arrows, for anything with both traits
    maybeChainmailFlash(d);      // gold-laced chainmail flashes at arrows too
    return true;
}

// BOSS_INVIS, the instant it phases out, doesn't just wink out where it stands -- it makes
// BOSS_INVIS_DASH_STEPS quick erratic lunges (double-speed flavour, run here as one burst) to
// break contact first. Going invisible while toe-to-toe with the player was pointless before:
// the boss would sit in place still trading blows. Now it darts off, so the player loses track
// of it. Pure relocation: each step hops to a random adjacent open floor cell that isn't the
// player's. The caller sets m.invisible BEFORE the dash so every hop happens unseen (the old
// per-hop flicker let the player simply watch where it went); the flicker draw only remains
// for the never-invisible degenerate case.
void bossInvisErraticDash(Dungeon &d, Monster &m)
{
    for (int step = 0; step < BOSS_INVIS_DASH_STEPS; step++)
    {
        int destR = -1, destC = -1;
        for (int k = 0; k < 8 && destR < 0; k++) // sample neighbours until one is open
        {
            int rr = m.row + generateValue(-1, 1);
            int cc = m.col + generateValue(-1, 1);
            if (rr == m.row && cc == m.col)
                continue;
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            if (d.map[rr][cc].hardness != 0)
                continue; // walls block the dash (no tunnelling)
            if (rr == d.player->row && cc == d.player->col)
                continue; // never dash onto the player
            if (d.map[rr][cc].entity)
                continue; // nor onto another monster
            destR = rr;
            destC = cc;
        }
        if (destR < 0)
            break; // boxed in -- stop dashing
        d.map[m.row][m.col].entity = NULL;
        m.row = destR;
        m.col = destC;
        d.map[destR][destC].entity = &m;
        if (!m.invisible && !animSkipping())
        {
            drawDungeon(d, 1);
            animPause(70); // a quick half-beat flicker per hop -- the "double speed" of the dash
        }
    }
}

// Restless spirits (batch 42/44): raise ONE of this floor's dead as a shade -- gray, telepathic,
// intelligent, half damage, no bounty -- placed on a random open cell OUTSIDE the player's
// sight. Guardians and the boss never qualify. A dead shade CAN rise again (indefinite respawn),
// so the pool is "any dead ordinary monster, shade or not"; the shade transformation only runs
// on the FIRST rise (re-rises keep the already-halved damage and the "shade of" name). The shade
// reuses its corpse's monster slot (no array growth) and schedules its first action through the
// same g_events seam the Jabberwock's minions use. Returns true if one rose.
// b480 (owner round-36): the shard set is complete -- fuse it into the Heart. The owner: "the
// fusing text at the end should remain the same," so this is the b28 fuse text verbatim (moved off
// the layer-clear trigger to the tenth-shard-collected trigger). Adds the Heart to the pack, or
// drops it at the player's feet if the pack is full.
void fuseHeart(Dungeon *d)
{
    if (d->heartFused || d->heartItemIdx < 0)
        return;
    d->heartFused = true;
    Item &heart = d->errorCheck.at(d->heartItemIdx);
    sameTurnGate();
    setMessageColor(COLOR_CYAN, "As you pick up the shard, it starts glowing blue - the other shards fly out of your bag...");
    messageWaitMore();
    playSound(SFX_PICKUP);
    if (d->player->itemCt < d->player->maxInventory)
    {
        // b524 (owner round-41: "after the shards fuse and that text is displayed, display the
        // normal item obtained text"): compute the same "if worn" preview an ordinary pickup shows
        // BEFORE the Heart joins the pack (acquireStatPreview's preview-time convention).
        std::string prev = acquireStatPreview(d->player, heart, true); // stacked (b606)
        d->player->inventory[d->player->itemCt++] = heart;
        setMessageColor(COLOR_CYAN, "...and fuse into an incredible diamond - the Heart of the Ocean!");
        messageWaitMore(); // hold the fuse line, then the normal obtained line lands after it
        if (soulMagicAmpsItem(*d->player, heart)) // b432: amplified magic previews in orange
            setMessageColor(ORANGE_PAIR, "Item obtained: the Heart of the Ocean%s%s",
                            prev.empty() ? "" : "\n", prev.c_str()); // b625: the preview owns its rows
        else
            setMessage("Item obtained: the Heart of the Ocean%s%s",
                       prev.empty() ? "" : "\n", prev.c_str());
    }
    else
    { // pack full: the diamond drops at (or beside) the player's feet
        bool placed = false;
        for (int rr = d->player->row - 1; rr <= d->player->row + 1 && !placed; rr++)
            for (int cc = d->player->col - 1; cc <= d->player->col + 1 && !placed; cc++)
            {
                if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].item) continue;
                if (d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>') continue;
                d->map[rr][cc].item = &heart;
                placed = true;
            }
        setMessageColor(COLOR_CYAN, "...and fuse into an incredible diamond - the Heart of the Ocean! It falls at your feet (pack full).");
    }
    d->player->jewelShards = 0;
    d->player->shardWeight = 0;
    recomputePlayerSpeed(d->player);
    debugLogEvent("HEART fused at depth %d", d->player->depth);
}

// b480 (owner round-36): collect the hidden jewel shard under the player's feet (if any). Shared by
// the wait-on-tile path (TurnHandler postlude) and the 'I'-inspect-while-standing path (PlayerInput)
// -- the owner: "collected the same as the first one." The first shard read shows the introductory
// text (the b28 line, now surfaced on collection); the tenth fuses the Heart. Returns true if one
// was collected.
bool collectHeartShardUnderPlayer(Dungeon *d)
{
    if (d->player->depth != d->heartDepth || d->heartFused)
        return false;
    int idx = -1;
    for (int k = 0; k < d->heartShardCt; k++)
        if (d->heartShardR[k] == d->player->row && d->heartShardC[k] == d->player->col) { idx = k; break; }
    if (idx < 0)
        return false;
    d->heartShardR[idx] = d->heartShardR[d->heartShardCt - 1]; // swap-remove
    d->heartShardC[idx] = d->heartShardC[d->heartShardCt - 1];
    d->heartShardFlashed[idx] = d->heartShardFlashed[d->heartShardCt - 1]; // b482: keep tallies aligned
    d->heartShardCt--;
    d->player->jewelShards++;
    if (d->heartMonsTotal > 0)
        d->player->shardWeight = d->heartWeightBase * d->player->jewelShards / d->heartMonsTotal;
    recomputePlayerSpeed(d->player);
    debugLogEvent("HEART collected shard at (%d,%d) -> %d/%d",
                  d->player->row, d->player->col, d->player->jewelShards, d->heartMonsTotal);
    if (d->player->jewelShards >= HEART_SHARD_TOTAL)
    { // the last shard completes the set -- fuse (its own text)
        fuseHeart(d);
        return true;
    }
    playSound(SFX_PICKUP);
    sameTurnGate();
    if (!d->heartIntroShown)
    {
        d->heartIntroShown = true;
        // b582 (owner round-45 #19): the first shard resolves the mystery into a discovery. The
        // dramatic "What's that?" twice-blink moved to the floor's INTRO reveal in b616 (owner
        // round-49 #6, heartRevealIntroShard) -- it fired there on the distant shard the player
        // was pointed at, so picking THIS first one up just names it (no second blocking blink).
        setMessageColor(COLOR_CYAN, "You look down and see a glimmer in the dust - it's a shard of some magnificent jewel! Maybe there's more around... (jewel shards x%d/%d)",
                        d->player->jewelShards, d->heartMonsTotal);
    }
    else
        setMessageColor(COLOR_CYAN, "You pry another jewel shard loose from the dust! (jewel shards x%d/%d)",
                        d->player->jewelShards, d->heartMonsTotal);
    return true;
}

// b816: `atRow`/`atCol` (>= 0) ask for a shade to rise AT a given spot -- the nearest free
// tile to it -- instead of the default "somewhere the player cannot see". The Amazon Lich
// Queen's court answers at her side, in plain view, which is the whole point of it; the
// restless clock still calls this with no hint and gets b309's unseen-cell search. One funnel,
// because everything below the placement (the half-strength transform, the rename, the enqueue)
// is the part that must never be written twice.
bool raiseShade(Dungeon *d, int atRow, int atCol)
{
    if (!g_events)
        return false;
    // b478 (owner round-36): carrying the Heart of the Ocean stills the restless dead -- no shade
    // ever rises while it rides in the pack or on the neck. Silent (the owner: "does not notify").
    if (playerHasEquipped(*d->player, "The Heart of the Ocean"))
        return false;
    for (int hi = 0; hi < d->player->itemCt; hi++)
        if (cleanName(d->player->inventory[hi].name) == "The Heart of the Ocean")
            return false;
    int cands[MONSTER_HARD_CAP + 2], n = 0;
    for (int i = 0; i < d->numMons && n < (int)(sizeof(cands) / sizeof(cands[0])); i++)
    {
        Monster &m = d->monsters[i];
        if (!m.dead || m.isBoss || m.artifactKind != AK_NONE || m.friendly)
            continue; // dead ordinary monsters AND dead shades both qualify (indefinite)
        cands[n++] = i;
    }
    if (n == 0)
        return false; // nothing dead to raise here
    Monster &m = d->monsters[cands[generateValue(0, n - 1)]];
    // A spawn cell the player can't see: open floor, no entity, unlit, beyond vision range.
    int r = -1, c = -1;
    if (atRow >= 0 && atCol >= 0)
    { // a summoner named the spot: the nearest open tile to it, outward in rings
        for (int rad = 1; rad <= 4 && r < 0; rad++)
            for (int rr = atRow - rad; rr <= atRow + rad && r < 0; rr++)
                for (int cc = atCol - rad; cc <= atCol + rad && r < 0; cc++)
                {
                    if (max(abs(rr - atRow), abs(cc - atCol)) != rad) { continue; }
                    if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) { continue; }
                    if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity) { continue; }
                    if (rr == d->player->row && cc == d->player->col) { continue; }
                    r = rr; c = cc;
                }
        if (r < 0) { return false; } // no room at the summoner's side: the call simply fails
    }
    for (int k = 0; k < 600 && r < 0; k++)
    {
        int rr = generateValue(1, MAX_USE_ROW), cc = generateValue(1, MAX_USE_COL);
        if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity)
            continue;
        if (d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>')
            continue; // not on a stair
        if (d->player->visible[rr][cc].hardness == LIT_HARDNESS)
            continue; // never in the player's current sight
        int cheb = max(abs(rr - d->player->row), abs(cc - d->player->col));
        if (cheb <= d->player->visionDist)
            continue;
        r = rr;
        c = cc;
    }
    if (r < 0)
    {
        // b309 (owner: "held wait for a very long time and the ghosts never came"): the
        // random search above only accepts UNSEEN ground (unlit AND beyond vision). A player
        // flooding the floor with light -- or standing central on a small/open floor -- can
        // leave NO such cell, so shades never rose and the restless clock did nothing. Fall
        // back to the FARTHEST eligible open cell from the player (lit or not) so a spirit
        // still coalesces at the edge of the light rather than the mechanic silently stalling.
        int bestDist = 1;
        for (int rr = 1; rr <= MAX_USE_ROW; rr++)
            for (int cc = 1; cc <= MAX_USE_COL; cc++)
            {
                if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity)
                    continue;
                if (d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>')
                    continue;
                int cheb = max(abs(rr - d->player->row), abs(cc - d->player->col));
                if (cheb > bestDist) { bestDist = cheb; r = rr; c = cc; }
            }
        if (r < 0)
            return false; // truly nowhere to stand (degenerate floor) -- wait for the next window
        debugLogEvent("SHADE no unseen cell -- falling back to farthest open (%d,%d), cheb %d", r, c, bestDist);
    }
    bool firstRise = !m.isShade; // the shade transformation is idempotent: only apply it once
    m.dead = 0;
    d->deadMons--;
    m.row = r;
    m.col = c;
    d->map[r][c].entity = &m;
    m.HP = m.spawnHP > 0 ? m.spawnHP : 1;
    if (firstRise)
    {
        m.isShade = true;
        // half strength: it is only an echo of the flesh (b622: halve the whole range, ends
        // and spread alike, so a shade's blow keeps its shape at half the weight)
        StatRange dm(m.damage.get_base() / SHADE_DMG_DIV, m.damage.get_spread() / SHADE_DMG_DIV);
        m.damage = dm;
        m.traits |= TELEPATHY | INTELLIGENCE;               // it KNOWS where you are
        m.color = GRAY_PAIR;
        m.name = "the shade of " + cleanName(m.name) + " "; // keep the one-terminator convention
    }
    m.aware = true;
    m.frozen = 0;
    m.dazzled = 0;
    // b803: a shade is a GRAY THING YOU CAN SEE -- it never inherits the concealment its flesh
    // died wearing. Latent until the climb started raising ascent bodies (the Seam Haunt spends
    // its whole life invisible inside a wall), but true of any hidden corpse on any floor.
    m.invisible = 0;
    m.chargeStunned = false; // the shade rises clear-headed (b414)
    m.lastAttackTurn = -1;
    Event ev;
    ev.entity = &m;
    ev.turn = g_nowTurn + TURN_BASE / max(1, (int)m.speed);
    ev.nextLoc = d->map[m.row][m.col]; // mirror the minion enqueue (a valid starting cell)
    enqueue(g_events, ev);
    debugLogEvent("SHADE rose: %s at (%d,%d) | HP %d dmg %s spd %d (floor action %d)",
                  cleanName(m.name).c_str(), r, c, m.HP, m.damage.text().c_str(), m.speed,
                  d->floorActions[d->player->depth]);
    return true;
}

// ==== batch 107: Partner Pikachu / the Glaive Lord's Quartet / the XXL Hotpot Bowl ====

// The live 'p' on this floor's roster, dead (in the ball) or standing. NULL if this
// floor's array has never held him.
Monster *findPikachu(Dungeon &d)
{
    for (int i = 0; i < d.numMons; i++)
        if (d.monsters[i].friendly)
            return &d.monsters[i];
    return NULL;
}

// True while the XXL Hotpot Bowl rides in the pack (food is carried, never worn) -- or,
// since b354, under the tablecloth (clothHoldsBowl): the dregs, the scald and the servings
// all keep working from inside the cloth.
bool playerCarriesBowl(const PC *pc)
{
    for (int i = 0; i < pc->itemCt; i++)
        if (pc->inventory[i].type == Food && cleanName(pc->inventory[i].name) == "The XXL Hotpot Bowl")
            return true;
    return clothHoldsBowl(*pc);
}

// Nearest open floor cell to the player for the ally to pop out on. Rings out from the heel;
// the radius is generous (PIKA_PLACE_RADIUS) because a descent's arrival stair can be boxed in
// -- and Old Henrick stands on the one open neighbor for his modal greet -- so the old radius-3
// search would fail and leave Pikachu stuck in the ball until the player wandered into open
// ground (owner report: "after descending to level 6 Pikachu stopped following me").
static bool placeAllyNear(Dungeon *d, Monster *m)
{
    for (int rad = 1; rad <= PIKA_PLACE_RADIUS; rad++)
        for (int rr = d->player->row - rad; rr <= d->player->row + rad; rr++)
            for (int cc = d->player->col - rad; cc <= d->player->col + rad; cc++)
            {
                if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                    continue;
                if (max(abs(rr - d->player->row), abs(cc - d->player->col)) != rad)
                    continue; // ring by ring, nearest first
                if (d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity || d->map[rr][cc].item)
                    continue;
                m->row = rr;
                m->col = cc;
                d->map[rr][cc].entity = m;
                return true;
            }
    return false;
}

// Reconciles the ball with the floor: the pokeball equipped (and the partner conscious)
// means a live 'p' beside the player; anything else means he rests in the ball (dead=1 --
// his queue event idles, perpetual, so revival never double-enqueues). PC::pikaHP is the
// canonical health; the live body mirrors it. Called on equip changes, floor arrival,
// and feeding -- cheap and idempotent.
void pikachuSync(Dungeon *d, bool stairs)
{
    PC *pc = d->player;
    Monster *pika = findPikachu(*d);
    // Batch 125: only a REVEALED ball (renamed "Partner Pikachu's Pokeball" on its first toss)
    // puts the partner on the floor -- an un-tossed "Mysterious Pokeball" keeps him hidden
    // until the player equips it and the reveal sequence runs (equipFromPack).
    // Batch 126: pikaReturned keeps him stowed after flight (or a voluntary recall) until the
    // player calls him back out with 'a'.
    bool wantOut = pc->depth >= 1 && pc->pikaHP > 0 && !pc->pikaReturned
                   && pc->equipment[OFFHAND_SLOT].type != NONE
                   && cleanName(pc->equipment[OFFHAND_SLOT].name) == "Partner Pikachu's Pokeball";
    if (wantOut && (!pika || pika->dead))
    {
        bool isNew = (pika == NULL);
        if (isNew)
        {
            if (d->numMons >= maxMonsterSlots(d))
                return; // a packed floor: he waits in the ball for the next chance
            Monster m = Monster();
            // b306 (owner: "partner pikachu breaks when a ranged shot is free-aimed past it...
            // becomes a ranged monster"): the default Monster() ctor leaves traits = -1 (EVERY
            // bit set -- ARCHER, TUNNELING, ERRATIC, VENOM, REFLEX, SPECTRAL...). His friendly
            // heel/zap AI short-circuits on `friendly` so it never mattered for movement, but
            // those stray traits leaked into other paths (the ARCHER "becomes a ranged monster"
            // tell). He is a plain-natured partner: no traits at all.
            m.traits = 0;
            m.name = "Partner Pikachu ";
            m.description = "Your partner. He would not leave."; // b764 (#4): the trailing space that
            // used to feed cleanName is gone with the call that ate it
            m.symbol = 'p';
            m.color = COLOR_YELLOW;
            m.speed = PIKA_SPEED;
            m.HP = pc->pikaHP;
            m.spawnHP = pikaMaxHP(*pc);
            m.friendly = true;
            m.noBounty = true;
            d->monsters[d->numMons] = m;
            pika = &d->monsters[d->numMons];
            d->numMons++;
        }
        else
        {
            pika->dead = 0;
            d->deadMons--;
            pika->HP = pc->pikaHP;
        }
        if (!placeAllyNear(d, pika))
        { // nowhere to stand -- back in the ball until the next sync
            if (isNew)
                d->numMons--; // roll the just-created slot back off the array (nothing was placed)
            else
            {
                pika->dead = 1;
                d->deadMons++; // undo the revive's deadMons-- above
            }
            return;
        }
        pika->frozen = 0;
        pika->dazzled = 0;
        pika->fearTurns = 0;
        pika->burnTurns = 0;
        pika->poisoned = 0;
        if (isNew && g_events)
        { // his one perpetual event (floor rebuilds re-enqueue him with everyone else)
            Event e;
            e.entity = pika;
            e.turn = g_nowTurn + TURN_BASE / PIKA_SPEED;
            e.nextLoc = d->map[pika->row][pika->col];
            enqueue(g_events, e);
        }
        playSound(SFX_PICKUP);
        if (stairs) // b425 (owner's exact line): arriving by stairs gets the stairwell pop
            setMessageColor(COLOR_YELLOW,
                            "\"Piiikachu!\" Your partner pikachu pops out of the stairs behind you. (%d/%d HP)",
                            pika->HP, pikaMaxHP(*pc));
        else
            setMessageColor(COLOR_YELLOW, "Pika pika! -- your partner pops out at your heel. (%d/%d HP)",
                            pika->HP, pikaMaxHP(*pc));
        debugLogEvent("ALLY Pikachu out at (%d,%d) HP %d", pika->row, pika->col, pika->HP);
    }
    else if (!wantOut && pika && !pika->dead)
    {
        pc->pikaHP = pika->HP > 0 ? pika->HP : 0;
        d->map[pika->row][pika->col].entity = NULL;
        pika->dead = 1;
        d->deadMons++;
        setMessage("Pikachu returns to the ball.");
        debugLogEvent("ALLY Pikachu recalled (HP %d)", pc->pikaHP);
    }
}

// A monster's blow on the player's ally: raw damage dice, no mitigation -- Pikachu wears
// no armor. At 0 HP he FAINTS (never dies): off the grid, into the ball, until fed ('a').
void monsterStrikesAlly(Dungeon *d, Monster *bully, Monster *ally, int playerTurn)
{
    // b308 (owner: a logged Levitation run showed a will-o'-wisp "hitting" Partner Pikachu
    // while he was recalled in the ball, then the floor froze): a fainted/stowed partner is
    // off the entity grid and MUST NOT be struck -- doing so double-counts deadMons and
    // re-clears an already-empty cell, desyncing the board. Never touch a dead ally.
    if (ally->dead)
        return;
    // Batch 126 (owner): no double-striker gets two swings at the partner -- at most one blow
    // on Pikachu per player turn, whatever the attacker's speed or its double-strike rule.
    if (bully->lastAllyHitTurn == playerTurn)
        return;
    bully->lastAllyHitTurn = playerTurn;
    // Batch 293 (owner): Partner Pikachu is light on his feet -- PIKA_EVASION_PCT% of blows
    // aimed at him simply whiff (the attempt is still spent for the turn, per the gate above).
    if (generateValue(0, 99) < PIKA_EVASION_PCT)
    {
        if (d->player->visible[ally->row][ally->col].hardness == LIT_HARDNESS)
        {
            playSound(SFX_DODGE);
            setMessage("%s lunges at Pikachu, but he darts aside!", cleanName(bully->name).c_str());
        }
        debugLogEvent("ALLY Pikachu dodged %s", cleanName(bully->name).c_str());
        return;
    }
    int dmg = bully->damage.roll();
    // b739 (owner round-63 #17): "pikachu should be affected by monster attacking effects like
    // poison, death damage, etc." He was taking a raw damage die and nothing else -- every rider
    // a monster carries stopped at the player. The two that make sense on a partner who wears no
    // armour and can be poisoned come across now, on exactly the player's own terms:
    //   ASSASSIN  -- a precision killer crits him as it crits his trainer.
    //   VENOMOUS  -- a landed bite poisons him at VENOM_PROC_PCT, and Monster::poisoned is
    //                already ticked by the DoT block at the head of every one of his actions,
    //                so no new bookkeeping is needed to make it bleed.
    // (CORROSIVE is deliberately left out: it shreds ARMOR, and he wears none. SPECTRAL likewise
    //  -- it discounts defense, and his is zero already, so both are no-ops on him by nature.)
    bool crit = (bully->traits & ASSASSIN) && generateValue(0, 99) < MONSTER_CRIT_PCT;
    if (crit)
        dmg += dmg * MONSTER_CRIT_BONUS_PCT / 100;
    // b744 (owner round-63 #22): the Chug Jug's doubled DEFENSE. Pikachu has no armour and no
    // defense stat, so it lands as a flat cut off every blow aimed at him -- the same shape a
    // shield's flat block takes, and like a shield it never negates a hit outright.
    if (d->player->pikaChug)
        dmg -= CHUG_PIKA_DEF;
    if (dmg < 1)
        dmg = 1;
    ally->HP -= dmg;
    flagDamageFlash(ally);
    bool seen = d->player->visible[ally->row][ally->col].hardness == LIT_HARDNESS;
    bool envenomed = false;
    if ((bully->traits & VENOMOUS) && ally->HP > 0 && generateValue(0, 99) < VENOM_PROC_PCT)
    {
        envenomed = ally->poisoned <= 0; // only announce the FIRST bite; a refresh is silent
        ally->poisoned = min(ally->poisoned + MONSTER_POISON_TURNS, MONSTER_POISON_CAP);
        debugLogEvent("ALLY %s envenomed Pikachu (%d turns)", cleanName(bully->name).c_str(), ally->poisoned);
    }
    if (ally->HP <= 0)
    {
        d->player->pikaHP = 0;
        d->player->pikaAttacking = 0; // batch 127: fainted -- he can't keep harrying
        d->player->pikaTarget = NULL;
        d->map[ally->row][ally->col].entity = NULL;
        ally->dead = 1;
        d->deadMons++;
        playSound(SFX_HURT);
        sameTurnGate();
        setMessageColor(COLOR_RED, "%s knocks your partner out cold -- Pikachu FAINTED! ('a' to feed him back up)",
                        cleanName(bully->name).c_str());
        debugLogEvent("ALLY Pikachu fainted to %s (hit %d)", cleanName(bully->name).c_str(), dmg);
        return;
    }
    d->player->pikaHP = ally->HP;
    if (seen)
    {
        playSound(SFX_HIT);
        sameTurnGate();
        setMessage(crit ? "%s lands a vicious blow on Pikachu for %d! (%d/%d HP)"   // b739
                        : "%s strikes Pikachu for %d! (%d/%d HP)", // b292: plain combat dialogue
                   cleanName(bully->name).c_str(), dmg, ally->HP, pikaMaxHP(*d->player));
        if (envenomed) // b739: its own beat -- a poisoned partner is a clock the player must answer
        {
            sameTurnGate();
            setMessageColor(COLOR_GREEN, "the bite festers -- Pikachu is POISONED!");
        }
    }
    debugLogEvent("ALLY %s hit Pikachu for %d -> %d/%d", cleanName(bully->name).c_str(),
                  dmg, ally->HP, pikaMaxHP(*d->player));
}

// Batch 127: Partner Pikachu's THUNDERBOLT, fired from HIS OWN turn now (attack mode). Slows
// the mark 1 speed (boss exempt), sometimes paralyzes it for an action, and draws its grudge
// onto Pikachu (allyAggro). Handles the kill (bounty + corpse) and voices the result. The
// caller checks garyUntouchable and range before calling.
void pikachuZap(Dungeon *d, Monster *pika, Monster *zt)
{
    // b660 (owner round-54): the bolt is SEEN. It walks Pikachu's lane to the mark exactly the
    // way an arrow does -- a bright yellow '*' per tile, drawn only where the player's light
    // reaches -- so a zap from across the room reads as a shot and not as a number appearing.
    if (pika)
    {
        animateBolt(d, pika->row, pika->col, zt->row, zt->col, COLOR_YELLOW, '*');
    }
    int zdmg = generateValue(PIKA_ZAP_MIN, PIKA_ZAP_MAX);
    // b744 (owner round-63 #22): the Chug Jug's doubled ATTACK rides every bolt, forever.
    if (d->player->pikaChug) { zdmg += CHUG_PIKA_DMG; }
    // b580 (owner round-45 #30): the CHEF'S SPECIAL surge -- while it burns, the bolt hits
    // +PIKA_HOTPOT_DMG_PCT% and ALWAYS locks the target rigid.
    bool surge = d->player->pikaBuffTurns > 0;
    if (surge)
        zdmg += zdmg * PIKA_HOTPOT_DMG_PCT / 100;
    zt->aware = true;
    zt->allyAggro = PIKA_AGGRO_ACTIONS;
    // b653 (owner round-53): striking a horde member RELEASES that horde -- the same rule the
    // player's own blows follow (applyPlayerAttackMods). Without it, Pikachu could stand outside
    // a bloatling nest and pick it apart one body at a time while the rest sat room-held: a free
    // win button on every pack in the game. The swarm has been engaged; it may pour out now.
    if ((zt->traits & PACK) && zt->artifactKind != AK_WAVE)
    {
        for (int i = 0; i < d->numMons; i++)
        {
            Monster &mm = d->monsters[i];
            if (!mm.dead && mm.hordeHeld && (mm.traits & PACK)
                && cleanName(mm.name) == cleanName(zt->name))
            {
                mm.hordeHeld = false;
            }
        }
    }
    bool para = false;
    if (!zt->isBoss)
    {
        zt->speed = max(1, zt->speed - 1); // the charge lingers in the muscles
        // b742 (owner round-63 #20): ...and the shock itself leaves the body reeling for a
        // couple of its actions. The permanent -1 above is a stat sap with no duration, so
        // nothing in the game could ever ask "is it slowed right now" -- monsterHindered had
        // no field to read, which is why a butcher's-gloves swing after a zap did nothing.
        // This is the game's own half-pace stagger, so the 'L' panel says it, the gloves fire
        // on it, and it survives a reload (b708) without one new saved field.
        staggerMonster(zt, PIKA_ZAP_STAGGER, "Pikachu's bolt");
        para = surge || generateValue(0, 99) < PIKA_PARALYZE_PCT;
        if (para)
            zt->frozen = max(zt->frozen, 1);
    }
    zt->HP -= zdmg;
    flagDamageFlash(zt);
    bool seen = d->player->visible[zt->row][zt->col].hardness == LIT_HARDNESS;
    if (zt->HP <= 0)
    {
        playSound(SFX_KILL);
        int zb = killEntity(zt, d);
        d->map[zt->row][zt->col].entity = NULL;
        sameTurnGate();
        // Batch 292 (owner): Pikachu's combat lines read as ordinary attack dialogue now
        // (plain setMessage, not the yellow "artifact" callout) -- they fold into the same
        // monster-phase box as every other blow instead of standing apart.
        setMessage("Pikachu's thunderbolt drops %s! (+%d gold)",
                   cleanName(zt->name).c_str(), zb);
    }
    else if (seen)
    {
        playSound(SFX_ZAP); // b712: the bolt is electricity, not a fist
        sameTurnGate();
        setMessage("Pikachu's thunderbolt hits %s for %d%s! it has %s health",
                   cleanName(zt->name).c_str(), zdmg,
                   para ? " (paralyzed)" : " (slowed)",
                   monsterHpStr(*d, zt).c_str());
    }
    debugLogEvent("ALLY zap %s for %d%s (speed now %d)", cleanName(zt->name).c_str(),
                  zdmg, para ? " +paralyze" : "", zt->dead ? 0 : zt->speed);
}

// The Glaive Lord's orbiters (batch 107): once per player action, every grounded foe
// pressing against the player is shaved. Silent but for kills -- the damage flash tells.
void glaiveHalo(Dungeon *d)
{
    PC *pc = d->player;
    // Batch 239 (owner): airborne, the quartet orbits UP THERE with you -- monsters walking
    // under an airborne player are out of the halo's reach (the liftoff message says so).
    if (pc->flying > 0)
        return;
    int hits = 0;
    for (int rr = pc->row - 1; rr <= pc->row + 1; rr++)
        for (int cc = pc->col - 1; cc <= pc->col + 1; cc++)
        {
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
                continue;
            if (rr == pc->row && cc == pc->col)
                continue;
            Entity *e = d->map[rr][cc].entity;
            if (!e || e == (Entity *)pc || e->dead)
                continue;
            Monster *m = (Monster *)e;
            if (m->friendly || guardianAirborne(*m) || garyUntouchable(*m))
                continue;
            int dmg = GLAIVE_HALO_DMG; // batch 121/163 (owner): a flat GLAIVE_HALO_DMG per orbiting shave
            m->HP -= dmg;
            flagDamageFlash(m);
            m->aware = true; // steel in the ribs leaves no doubt
            hits++;
            if (m->HP <= 0)
            {
                std::string who = passiveVictimName(*d, *m); // b802: before the corpse
                playSound(SFX_KILL);
                int bounty = killEntity(m, d);
                d->map[m->row][m->col].entity = NULL;
                sameTurnGate();
                setMessageColor(COLOR_CYAN, "the orbiting glaives carve %s apart! (+%d gold)",
                                who.c_str(), bounty);
            }
            else if (playerSeesMonster(*d, *m))
            { // b527 (owner round-41): the shave's passive damage reports in the bottom feed --
              // one row, no keypress (killing blows still get their loud cyan line above).
                // b554 (owner round-44): passive-damage feed shows the foe's remaining HP too, like
                // the venom/bleed ticks already do.
                // b718 (owner round-62 #3): ...and, like them, only for a body the player can SEE.
                // This was the one Glaive Lord readout that named its target unconditionally -- a
                // foe pressed against the player in an unlit cell reported its name and its exact
                // remaining HP every single action.
                setMessagePassive("[glaives: %s -%d, %d left]", cleanName(m->name).c_str(), dmg, m->HP);
            }
        }
    if (hits > 0)
        debugLogEvent("GLAIVE halo shaved %d", hits);
    // b409 (owner): the orbiting glaives find what the eye can't. A disguised Master Kohga sits
    // OFF the entity grid (its cell shows only the bait item), so the shave loop above passes
    // over it -- but three moon-curved blades sweeping the player's shoulders don't miss a body
    // pressed to them. If Kohga is within the halo (adjacent), he takes the shave. Then: if the
    // player can SEE the bait tile, the killer instinct UNCOVERS him (reveal + fearsome banner,
    // normal attack mode); shaved from beyond the player's sight he stays hidden, quietly
    // wounded. (A corpse can't hide, so a killing shave always reveals and drops the treasure.)
    Monster *hidden = findDisguisedMimic(*d);
    if (hidden && max(abs(hidden->row - pc->row), abs(hidden->col - pc->col)) == 1)
    {
        hidden->HP -= GLAIVE_HALO_DMG;
        bool inSight = pc->visible[hidden->row][hidden->col].hardness == LIT_HARDNESS;
        bool slain = hidden->HP <= 0;
        debugLogEvent("GLAIVE halo shaved the hidden mimic (%d/%d HP)%s", hidden->HP,
                      hidden->spawnHP, inSight ? " [seen]" : " [unseen]");
        if (inSight || slain)
        {
            hidden->disguised = false;
            hidden->aware = true;
            hidden->pinned = false;
            hidden->fearTurns = 0;
            hidden->noticeFlashUntil = nowMs() + NOTICE_FLASH_MS;
            d->map[hidden->row][hidden->col].item = NULL; // the bait was never real
            d->map[hidden->row][hidden->col].entity = (Entity *)hidden;
            flagDamageFlash(hidden);
            sameTurnGate();
            setMessageColor(COLOR_CYAN, "The killer instinct of the fourth glaive has uncovered a fearsome enemy!");
            if (slain)
            {
                playSound(SFX_KILL);
                int bounty = killEntity(hidden, d);
                d->map[hidden->row][hidden->col].entity = NULL;
                sameTurnGate();
                setMessageColor(COLOR_CYAN, "...and the orbiting glaives carve it apart! (+%d gold)", bounty);
            }
            else
            {
                mimicFearsomeBanner(hidden); // name him once; he now fights normally (aware)
            }
        }
        // else: shaved from beyond the player's sight -- he stays disguised, quietly wounded.
    }
}

// Artifact pickup rites (batch 107). Returns nonzero if the ground item never reaches the
// pack: 1 = consumed (clear the floor cell), 0 = ordinary pickup. The Hotpot drinks every
// EDIBLE (utility "foods" -- bombs, draughts, the Jug -- keep their own use); the Quartet
// reclaims its fallen sister.
// The pot's/tablecloth's shared edible filter: real MEALS only -- the bowl itself and the
// utility "foods" (smoke bomb, the bottles, Chug Jug) stay usable from the hand (b257
// extracted the twice-copied name chain).
static bool edibleForBroth(const std::string &nm)
{
    return nm != "The XXL Hotpot Bowl" && nm != "Smoke bomb"
        && nm != "Draught of swiftness" && nm != "Chug Jug"
        && nm != "Stoneskin draught" && nm != "Quicksilver philter";
}

// b351 (owner: "the chug jug is currently not correctly stored in the tablecloth like other
// foods, it still appears in user inventory"): what the CLOTH holds is wider than what the
// broth drinks -- the Chug Jug rides under the tablecloth too (drunk back out through the
// 'a' pantry; the b327 hand-over line was pure flavor and the jug stayed a pack weight).
static bool clothBanksItem(const std::string &nm)
{
    return edibleForBroth(nm) || nm == "Chug Jug";
}

// Batch 257 (owner): the one shared broth deposit -- dungeon-pickup intercepts and the
// bowl-pickup pack sweep both feed the pot through here. False = the pot refused (brim,
// or a curdle-worthy roll) and the food stays wherever it was. b354: `quiet` suppresses
// only the ACCEPT line (refusals always speak) -- callers with their own hand-over text
// (the cloth's "cook you up something nice", the bank migration's summary) pass true.
bool potDepositFood(Dungeon *d, const Item &it, bool quiet)
{
    PC *pc = d->player;
    std::string nm = cleanName(it.name);
    // b751: the brim is the BOWL's -- the good broth and the evil top layer share it (before
    // this the evil layer was uncounted here AND unbounded where it was made, so a brimmed pot
    // could still take on sludge and the "12" in the inspect panel was only ever half the story).
    if (pc->potServings + pc->potEvilServings + 2 > POT_SERVINGS_CAP)
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "The hotpot is full to the brim - %s will have to wait.",
                        nm.c_str());
        return false;
    }
    StatRange sp = it.special;
    int heal = sp.roll();
    if (heal < 0)
    { // Dubious finds never enter the broth (b172) -- the pot just refuses
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "the broth curdles at the very sight of the %s -- the pot refuses it.",
                        nm.c_str());
        return false;
    }
    // Batch 257 (owner): the pot is ONE BROTH. The find's full worth (two servings' count)
    // pours into the pooled bank and every ladle draws the AVERAGE -- no more lurching from
    // a 33 HP cheeseburger serving to a 130 HP potion serving. The b172 dilution worry is
    // answered by CONSERVATION: the crumb adds exactly what the crumb was worth, and the
    // pot's total heal never changes shape, only its spread.
    pc->potServingVal[0] += heal * 2;
    pc->potServings += 2;
    pc->potStreak++;
    playSound(SFX_PICKUP);
    if (!quiet)
    {
        const char *awaits = pc->potStreak >= HOTPOT_RATA_STREAK   ? " -- RATATOUILLE awaits"
                           : pc->potStreak >= HOTPOT_CRITIC_STREAK ? " -- the CRITIC'S DELIGHT awaits"
                           : pc->potStreak >= HOTPOT_CHEF_STREAK   ? " -- the CHEF'S SPECIAL awaits" : "";
        // b483 (owner round-37): the +N% broth bonus is now a HIDDEN value -- show only the
        // serving count and, when applicable, the special-meal tell.
        setMessageColor(ORANGE_PAIR, "You put %s in the hotpot bowl - it smells delicious! (%d simmering%s)",
                        nm.c_str(), pc->potServings, awaits);
    }
    debugLogEvent("HOTPOT +%s (%d servings, %d banked, streak %d)", nm.c_str(),
                  pc->potServings, pc->potServingVal[0], pc->potStreak);
    recomputePlayerSpeed(pc); // b500: the fuller pot weighs the march down
    return true;
}

// b354 (owner): "any food already stored in Kirby's tablecloth when the hotpot is obtained
// is placed in the hotpot, which itself is in the tablecloth." One summary line for the
// whole migration; curdle-worthy (dubious) finds stay banked -- the pot refuses them as
// ever -- and the Chug Jug never migrates (it is not broth material, clothBanksItem).
static void clothMigrateBankToPot(Dungeon *d)
{
    PC *pc = d->player;
    int moved = 0;
    msgCoalesceBegin();
    for (int i = 0; i < pc->clothFoodCt;)
    {
        Item &it = pc->clothFood[i];
        if (it.type != Food || !edibleForBroth(cleanName(it.name)))
        {
            i++;
            continue;
        }
        if (pc->potServings + pc->potEvilServings + 2 > POT_SERVINGS_CAP) // b751: one shared brim
        {
            sameTurnGate();
            setMessageColor(COLOR_YELLOW, "the pot is full to the brim -- the rest stays under the cloth.");
            break;
        }
        if (potDepositFood(d, it, true))
        {
            for (int q = i; q < pc->clothFoodCt - 1; q++)
                pc->clothFood[q] = pc->clothFood[q + 1];
            pc->clothFoodCt--;
            moved++;
        }
        else
        {
            i++; // curdled: it stays banked, move along
        }
    }
    if (moved > 0)
    {
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA, "the tablecloth tips its whole larder into the pot -- %d meal%s go%s in to simmer.",
                        moved, moved == 1 ? "" : "s", moved == 1 ? "es" : "");
        debugLogEvent("TABLECLOTH larder -> pot: %d meals (%d servings)", moved, pc->potServings);
    }
    msgCoalesceEnd();
}

// Batch 257 (owner): "picking up xxl hotpot bowl should immediately send all food to it."
// The moment the bowl lands in the pack, every meal already carried pours into the broth
// (brim and curdle rules hold -- refused finds stay in the pack; a full pot ends the sweep
// with one line). The deposit lines box up through the coalescer: one keypress, however
// deep the larder.
void potSweepPack(Dungeon *d)
{
    PC *pc = d->player;
    if (!playerCarriesBowl(pc))
    {
        return;
    }
    msgCoalesceBegin();
    int moved = 0;
    bool brimmed = false;
    for (int i = 0; i < pc->itemCt;)
    {
        Item &it = pc->inventory[i];
        if (it.type != Food || !edibleForBroth(cleanName(it.name)))
        {
            i++;
            continue;
        }
        if (pc->potServings + pc->potEvilServings + 2 > POT_SERVINGS_CAP) // b751: one shared brim
        {
            brimmed = true;
            break; // one brim line below, not one per leftover meal
        }
        if (potDepositFood(d, it))
        {
            removeInventoryItem(pc, i);
            moved++;
        }
        else
        {
            i++; // curdled: it stays in the pack, move along
        }
    }
    if (brimmed)
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "the pot is full to the brim -- the rest of your larder stays packed.");
    }
    msgCoalesceEnd();
    if (moved > 0)
    {
        recomputePlayerSpeed(pc); // the pack is lighter -- the broth carries no weight
        debugLogEvent("HOTPOT bowl-pickup sweep potted %d meal%s", moved, moved == 1 ? "" : "s");
    }
}

// b278 (owner: "kirby's tablecloth should automatically store food in the player's
// inventory when first equipped, just like the hotpot"): equipping the cloth sweeps the
// pack's meals under it -- the same edible filter as its pickup banking (b131) and the
// pot's sweep (b257), one hand-over line per meal, one overflow line if the bank brims.
// Runs on every equip (harmless when the pack holds no meals).
static void clothSweepPack(Dungeon *d)
{
    PC *pc = d->player;
    if (!playerHasEquipped(*pc, "Kirby's Tablecloth"))
    {
        return;
    }
    // b327 gave the cloth-arriving-SECOND greetings; b351/b354 (owner) make them real
    // hand-overs. The bowl is scooped FIRST (the envious line rides the move, so it fires
    // once ever -- a re-equip finds no bowl in the pack and says nothing), the banked
    // larder migrates into its broth, and the pack's meals pour after via potSweepPack.
    for (int i = 0; i < pc->itemCt; i++)
    {
        if (cleanName(pc->inventory[i].name) == "The XXL Hotpot Bowl"
            && pc->clothFoodCt < CLOTH_FOOD_MAX)
        {
            pc->clothFood[pc->clothFoodCt++] = pc->inventory[i];
            removeInventoryItem(pc, i);
            setMessageColor(COLOR_MAGENTA, "The tablecloth eyes your hotpot enviously - you let it hold the hotpot to watch over it. No doubt it'll micromanage the cooking.");
            messageWaitMore();
            debugLogEvent("TABLECLOTH holds the XXL Hotpot Bowl (equip sweep)");
            clothMigrateBankToPot(d);
            break; // one bowl in any run
        }
    }
    bool bowlIn = clothHoldsBowl(*pc);
    if (bowlIn)
    {
        potSweepPack(d); // meals -> broth (the pot's own deposit lines; brim/curdle hold)
    }
    msgCoalesceBegin();
    int moved = 0;
    bool brimmed = false;
    for (int i = 0; i < pc->itemCt;)
    {
        Item &it = pc->inventory[i];
        std::string held = cleanName(it.name);
        // With the bowl inside, meals belong to the broth (potted above, or refused and
        // staying packed) -- only the jug still banks under the cloth itself.
        if (it.type != Food || !clothBanksItem(held) || (bowlIn && edibleForBroth(held)))
        {
            i++;
            continue;
        }
        if (pc->clothFoodCt >= CLOTH_FOOD_MAX)
        {
            brimmed = true;
            break; // one brim line below, not one per leftover meal
        }
        pc->clothFood[pc->clothFoodCt++] = it;
        std::string bare = cleanName(it.name);
        if (bare == "Chug Jug")
        { // b351: the jug's own hand-over line (the b327 flavor, now attached to the deed)
            if (!pc->clothShiny)
            {
                setMessageColor(COLOR_MAGENTA, "The tablecloth is ecstatic, flapping around like a kid jumping for joy - you hand the Chug Jug over, giving it a wary look, and it sobers a bit and solemnly takes it.");
            }
            else
            {
                setMessageColor(COLOR_MAGENTA, "the tablecloth takes the Chug Jug under itself -- for safekeeping, of course.");
            }
            removeInventoryItem(pc, i);
            moved++;
            continue;
        }
        if (bare.rfind("a ", 0) == 0)        bare = bare.substr(2);
        else if (bare.rfind("an ", 0) == 0)  bare = bare.substr(3);
        else if (bare.rfind("the ", 0) == 0) bare = bare.substr(4);
        setMessageColor(COLOR_MAGENTA, "The tablecloth perks up -- you hand the %s over. For safekeeping, of course.",
                        bare.c_str());
        removeInventoryItem(pc, i);
        moved++;
    }
    if (brimmed)
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "the cloth can hold no more -- the rest of your larder stays packed.");
    }
    msgCoalesceEnd();
    if (moved > 0)
    {
        playSound(SFX_PICKUP);
        recomputePlayerSpeed(pc); // the pack is lighter -- banked meals carry no weight
        debugLogEvent("TABLECLOTH equip sweep banked %d meal%s (%d/%d)",
                      moved, moved == 1 ? "" : "s", pc->clothFoodCt, CLOTH_FOOD_MAX);
    }
}

int interceptPickup(Dungeon *d, const Item &it)
{
    PC *pc = d->player;
    std::string nm = cleanName(it.name);
    // b496 (owner round-37): Dubious food meets the hotpot. The broth would ordinarily curdle at
    // it, but the player may DUMP it anyway -- a coin toss on whether it merely spoils some servings
    // or curdles the top layer into SUPER-EVIL SOUP. Only while carrying the bowl (hand or cloth).
    if (nm == "Dubious food" && playerCarriesBowl(pc))
    {
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "This food looks (and smells) like bad hotpot stock... put it in the hotpot anyway? (y/n)");
        if (!isYesKey(gameGetch()))
            return 0; // kept out of the pot -- it takes a normal pack slot
        playSound(SFX_QUESTION);
        // b556 (owner round-45): dubious food NEVER ruins servings anymore -- dumping it in the pot
        // ALWAYS curdles the top layer into super-evil soup (the odds of the soup are now 100%).
        int made = generateValue(EVIL_SOUP_MAKE_MIN, EVIL_SOUP_MAKE_MAX);
        // b751 (owner round-65: "cap servings at 12"). The GOOD servings were already capped at
        // POT_SERVINGS_CAP -- b484 set that brim and every food path checks it. The evil layer
        // never did: potEvilServings was simply added to, so a pot already full to the brim could
        // take on unbounded green sludge, each serving adding POT_SERVING_WEIGHT of freight and
        // another slosh to throw. The brim is the BOWL's, not the good broth's, so the two layers
        // share it -- what fits, fits, and a pot with no room says so and keeps the food.
        int potRoom = POT_SERVINGS_CAP - pc->potServings - pc->potEvilServings;
        if (potRoom <= 0)
        {
            sameTurnGate();
            setMessage("the pot is full to the brim -- there is nowhere for it to go.");
            return 0; // kept out: it takes a normal pack slot, like a refused dump
        }
        if (made > potRoom) { made = potRoom; }
        pc->potEvilServings += made;
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "You watch in horror as the slimy goo of the dubious food turns the whole top layer of the hotpot a violent green. It smells beyond rancid - you feel your skin itching from its very fumes. No way you're eating this, but that doesn't mean it's without use... [%d serving%s converted to super-evil soup!]",
                        made, made == 1 ? "" : "s");
        messageWaitMore();
        debugLogEvent("HOTPOT dubious -> %d SUPER-EVIL servings (%d total)", made, pc->potEvilServings);
        recomputePlayerSpeed(pc); // b500: ruin lightens / evil soup adds -- either way re-weigh the pot
        return 1; // the dubious food is spent either way
    }
    // b327 gave the tablecloth OPINIONS about the other artifacts of appetite; b351 (owner)
    // makes the hand-over REAL: the jug goes under the cloth like any other food (weightless
    // there -- the bank never counts toward encumbrance) and is drunk back out via 'a'.
    if (nm == "Chug Jug" && playerHasEquipped(*pc, "Kirby's Tablecloth")
        && pc->clothFoodCt < CLOTH_FOOD_MAX)
    {
        pc->clothFood[pc->clothFoodCt++] = it;
        playSound(SFX_PICKUP);
        if (!pc->clothShiny)
        {
            setMessageColor(COLOR_MAGENTA, "The tablecloth is ecstatic, flapping around like a kid jumping for joy - you hand the Chug Jug over, giving it a wary look, and it sobers a bit and solemnly takes it.");
        }
        else
        { // a shiny cloth already had its share of the juice -- it just minds the bottle
            setMessageColor(COLOR_MAGENTA, "the tablecloth takes the Chug Jug under itself -- for safekeeping, of course.");
        }
        debugLogEvent("TABLECLOTH stores the Chug Jug (%d/%d)", pc->clothFoodCt, CLOTH_FOOD_MAX);
        return 1;
    }
    // b354 (owner): the bowl itself goes UNDER the cloth -- weightless, out of the pack --
    // and the cloth's whole banked larder is handed on into the broth. The envious line
    // rides the MOVE, so it can only ever fire once (afterwards the bowl is never in the
    // pack again; unequip/re-equip finds nothing to greet).
    if (nm == "The XXL Hotpot Bowl" && playerHasEquipped(*pc, "Kirby's Tablecloth")
        && pc->clothFoodCt < CLOTH_FOOD_MAX)
    {
        pc->clothFood[pc->clothFoodCt++] = it;
        playSound(SFX_PICKUP);
        setMessageColor(COLOR_MAGENTA, "The tablecloth eyes your new hotpot enviously - you let it hold the hotpot to watch over it. No doubt it'll micromanage the cooking.");
        messageWaitMore();
        // b397 (owner: 'getting hotpot after cape cancels the cooling water effect which
        // allows player to put armor back on'): the bowl's water douses the Buldak's scald
        // whether it rides in HAND or under the CLOTH. The hand-pickup path (TurnHandler)
        // lifts the lock; the intercept-under-cloth path skipped it, stranding the player
        // scald-locked. Lift it here too so armor can go back on.
        if (pc->scaldLocked || pc->pcBurnTurns > 0)
        {
            pc->scaldLocked = 0;
            pc->pcBurnTurns = 0;
            playSound(SFX_HEAL);
            sameTurnGate();
            setMessageColor(COLOR_CYAN, "There's water in the bowl - you immediately douse yourself and revel in the coolness.");
            debugLogEvent("BULDAK doused: scald-lock lifted (bowl under the cloth)");
        }
        debugLogEvent("TABLECLOTH holds the XXL Hotpot Bowl");
        clothMigrateBankToPot(d);
        potSweepPack(d); // any meals still riding the PACK (a brimmed bank) pour too
        return 1;
    }
    if (nm == "Fallen glaive")
    {
        bool hasQuartet = (pc->equipment[RANGED_SLOT].type != NONE
                           && cleanName(pc->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet");
        for (int i = 0; !hasQuartet && i < pc->itemCt; i++)
            if (cleanName(pc->inventory[i].name) == "The Glaive Lord's Quartet")
                hasQuartet = true;
        if (hasQuartet)
        {
            pc->glaiveOut = 0;
            playSound(SFX_PICKUP);
            setMessageColor(COLOR_CYAN, "the fallen glaive leaps back to its sisters -- the quartet is whole.");
            debugLogEvent("GLAIVE reclaimed");
            return 1;
        }
        return 0; // without its sisters it is dead weight -- pocketable junk
    }
    // b354 (owner): with the pot riding UNDER the cloth, a new meal goes straight through
    // the cloth's hands into the broth -- the owner's line replaces the pot's own (quiet
    // deposit). A refusal (brim, curdle) falls through: the cloth banks it instead.
    if (it.type == Food && edibleForBroth(nm)
        && playerHasEquipped(*pc, "Kirby's Tablecloth") && clothHoldsBowl(*pc))
    {
        if (potDepositFood(d, it, true))
        {
            std::string bare = nm;
            if (bare.rfind("a ", 0) == 0)        bare = bare.substr(2);
            else if (bare.rfind("an ", 0) == 0)  bare = bare.substr(3);
            else if (bare.rfind("the ", 0) == 0) bare = bare.substr(4);
            playSound(SFX_PICKUP);
            setMessageColor(COLOR_MAGENTA, "The tablecloth perks up -- you hand the %s over. It'll cook you up something nice.",
                            bare.c_str());
            debugLogEvent("TABLECLOTH -> pot: %s (%d simmering)", nm.c_str(), pc->potServings);
            return 1;
        }
    }
    // Batch 131 (owner): Kirby's Tablecloth banks every edible "for safekeeping" -- it never
    // clutters the pack; the wearer eats it back out through 'a'. Same edible filter as the pot
    // (utility "foods" -- smoke bomb, draught, the bowl -- stay usable in hand; the jug and
    // the bowl have their own hand-over cases above since b351/b354). The cloth takes
    // precedence over the pot on the odd run that carries both.
    if (it.type == Food && edibleForBroth(nm) // b210: bottles, not meals
        && playerHasEquipped(*pc, "Kirby's Tablecloth") && pc->clothFoodCt < CLOTH_FOOD_MAX)
    {
        pc->clothFood[pc->clothFoodCt++] = it;
        std::string bare = nm; // "you hand the ration of beef over" -- drop the display article
        if (bare.rfind("a ", 0) == 0)        bare = bare.substr(2);
        else if (bare.rfind("an ", 0) == 0)  bare = bare.substr(3);
        else if (bare.rfind("the ", 0) == 0) bare = bare.substr(4);
        playSound(SFX_PICKUP);
        setMessageColor(COLOR_MAGENTA, "The tablecloth perks up -- you hand the %s over. For safekeeping, of course.",
                        bare.c_str());
        debugLogEvent("TABLECLOTH stores %s (%d/%d)", nm.c_str(), pc->clothFoodCt, CLOTH_FOOD_MAX);
        return 1;
    }
    if (it.type == Food && edibleForBroth(nm) && playerCarriesBowl(pc))
    {
        // Batch 257: the deposit itself (brim/curdle rules and the owner's line) is shared
        // with the bowl-pickup sweep -- a refusal falls back to the normal pickup.
        return potDepositFood(d, it) ? 1 : 0;
    }
    return 0;
}

// b464 (owner round-35): pick up the item on the player's own tile if there is now room.
// Factored out of the turn-loop postlude so the equip/use/ammo-load handlers can call it too:
// wearing a pack item or eating one frees a slot, and a step-onto item that wouldn't fit before
// should come up AT ONCE, not wait for the next turn. Returns 1 = grabbed (or an interceptor
// took it), 0 = an item is here but the pack is still full, -1 = nothing to grab.
int grabFloorItemHere(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->flying != 0 || !d->map[pc->row][pc->col].item)
        return -1;
    Item *ground = d->map[pc->row][pc->col].item;
    if (pc->depth >= 1 && pc->depth <= MAX_DEPTH && !ground->isArtifact)
    { // spend the floor's loot ledger (mirrors the postlude)
        d->floorLootLeft[pc->depth] -= itemValue(*ground);
        if (d->floorLootLeft[pc->depth] < 0) d->floorLootLeft[pc->depth] = 0;
    }
    if (interceptPickup(d, *ground))
    { // the hotpot drank it / the quartet reclaimed its sister
        d->map[pc->row][pc->col].item = NULL;
        return 1;
    }
    if (ground->type == Ammo)
    { // ammo stacks into the shared pool, not a carry slot
        int at = ammoTypeOf(*ground);
        int qty = ground->special.roll();
        if (qty < 1) qty = 1;
        if (qty > FLOOR_AMMO_MAX) qty = FLOOR_AMMO_MAX;
        pc->ammoByType[at] += qty;
        pc->ammo += qty;
        playSound(SFX_PICKUP);
        setMessage("Picked up %d %s (%d total)", qty, ammoName(at).c_str(), pc->ammo);
        debugLogEvent("PICKUP ammo %d %s (total %d)", qty, ammoName(at).c_str(), pc->ammo);
        d->map[pc->row][pc->col].item = NULL;
        return 1;
    }
    if (pc->itemCt < pc->maxInventory)
    {
        std::string prev = acquireStatPreview(pc, *ground, true); // what would wearing it change? (stacked, b606)
        pc->inventory[pc->itemCt] = *ground;
        pc->itemCt++;
        int spdPre = pc->speed;
        recomputePlayerSpeed(pc);
        std::string shift = packWeightSlowText(pc, cleanName(ground->name), spdPre, pc->speed);
        shift = shiftBelowPreview(prev, shift); // b617: own row under a vertical "if worn" listing
        playSound(SFX_PICKUP);
        // b628 (owner round-51 #6): the net is a thrown weapon you go and FETCH -- walking back
        // over it with an empty off-hand readies it again instead of burying it in the pack for
        // a separate 'w'. Only with the hand actually free (a two-hander grips both, and a
        // shield or torch already in that hand is a choice the player made). It replaces the
        // ordinary "Item obtained" line rather than gating a keypress behind it.
        if (cleanName(pc->inventory[pc->itemCt - 1].name) == "Retiarius's net"
            && pc->equipment[OFFHAND_SLOT].type == NONE
            && !itemTwoHanded(pc->equipment[WEAPON_SLOT]))
        {
            int netIdx = pc->itemCt - 1;
            std::string ndelta = equipStatDelta(pc, OFFHAND_SLOT, Item(), pc->inventory[netIdx]);
            bool worn = equipFromPack(d, netIdx, false);
            clearMessage(); // equipFromPack's own "equipped." line gives way to the retrieval's
            if (worn)
                setMessageColor(COLOR_CYAN, "You retrieve the retiarius's net, ready to ensnare again.%s",
                                stackedDeltaTail(ndelta).c_str());
            else
                setMessage("Item obtained: a retiarius's net"); // refused (scald-lock, and the like)
            debugLogEvent("PICKUP retiarius's net%s", worn ? " auto-equipped to the off-hand" : "");
            d->map[pc->row][pc->col].item = NULL;
            return 1;
        }
        // b625 (owner round-51 #2): the stacked preview starts on its OWN row rather than
        // trailing the name behind a " -- " (the horizontal lead-in was a leftover from the
        // one-line era; every listing reads per-row now).
        // b712 (owner round-60 #3): the line that announces a find is painted in the item's
        // CLASS colour, so what you just picked up reads at a glance. b714 (owner round-61 #2)
        // narrowed that to the one class worth the ink -- an ARTIFACT, in gold; everything else
        // announces itself plainly. The soul-amp orange still wins where it applies: it is
        // saying something about THIS run's magic, which the class colour cannot.
        int cls = itemClassPair(*ground);
        if (soulMagicAmpsItem(*pc, *ground)) // b432: amplified magic previews in orange
            setMessageColor(ORANGE_PAIR, "Item obtained: %s%s%s%s", cleanName(ground->name).c_str(),
                            prev.empty() ? "" : "\n", prev.c_str(), shift.c_str());
        else if (cls >= 0)
            setMessageColor(cls, "Item obtained: %s%s%s%s", cleanName(ground->name).c_str(),
                            prev.empty() ? "" : "\n", prev.c_str(), shift.c_str());
        else
            setMessage("Item obtained: %s%s%s%s", cleanName(ground->name).c_str(),
                       prev.empty() ? "" : "\n", prev.c_str(), shift.c_str());
        debugLogEvent("PICKUP item %s", cleanName(ground->name).c_str());
        d->map[pc->row][pc->col].item = NULL;
        if (cleanName(pc->inventory[pc->itemCt - 1].name) == "The XXL Hotpot Bowl")
        { // the bowl's water douses the Buldak's spice the moment it's in hand (b116)
            if (pc->scaldLocked || pc->pcBurnTurns > 0)
            {
                pc->scaldLocked = 0;
                pc->pcBurnTurns = 0;
                playSound(SFX_HEAL);
                sameTurnGate();
                setMessageColor(COLOR_CYAN, "There's water in the bowl - you immediately douse yourself and revel in the coolness.");
                debugLogEvent("BULDAK doused: scald-lock lifted");
            }
            potSweepPack(d); // b257: the bowl drinks the pack's larder on pickup
        }
        // b793 (owner round-76): "picking up a new item give a y/n to view the description
        // immediately". NEW means a make this run has never held (the b784 SEEN ledger), so
        // the question is asked exactly once per template -- the obtained line (with its
        // if-worn preview) holds first, then one y/n opens the full inspect panel.
        if (!templateSeen(d, pc->inventory[pc->itemCt - 1]))
        {
            messageWaitMore();
            setMessageColor(COLOR_CYAN, "you don't know this make -- turn it over in your hands? (y/n)");
            drawDungeon(*d, 1);
            if (isYesKey(gameGetch()))
            {
                markTemplateSeen(d, pc->inventory[pc->itemCt - 1]);
                inspectItem(pc->inventory[pc->itemCt - 1], pc);
            }
            clearMessage();
            drawDungeon(*d, 1);
        }
        return 1;
    }
    return 0; // an item is here but the pack is full
}

// Batch 172 gave each serving its own FIFO value so a crumb couldn't water down banked beef.
// Batch 257 (owner): every ladle draws the AVERAGE instead -- the pot is one broth -- but the
// pot's TOTAL is conserved exactly (potServingVal[0] is the pooled bank; the save layout is
// unchanged and legacy per-serving values fold into the bank at load), so the b172 dilution
// never returns: the crumb only ever adds what the crumb was worth. Callers apply the streak
// bonus and their own cleanup (streak reset is the sitting's business, not the ladle's).
int potTakeServing(PC *pc)
{
    if (pc->potServings <= 0)
    {
        return 0;
    }
    int serve = (pc->potServingVal[0] + pc->potServings / 2) / pc->potServings;
    if (serve > pc->potServingVal[0])
    {
        serve = pc->potServingVal[0]; // tiny-bank rounding must never overdraw the broth
    }
    pc->potServingVal[0] -= serve;
    pc->potServings--;
    return serve;
}


// Sauron's curse: equipping the One Ring conjures the three PHANTOM rings -- speed, damage,
// protection -- onto the other three ring fingers and locks ALL ring slots on -- none of them
// can ever be unequipped again (see the 't' handler's oneRingBound guard).
// b836 (owner round-81 #3: "I had a ring of protection and speed on when I acquired the one ring,
// then when I equipped the one ring I now have two rings of speed and one ring of damage and the
// ring of protection in my inventory"): the phantoms only ever filled whatever fingers were FREE,
// in a fixed order, so a worn ring kept its finger and pushed the last phantom off the hand, and
// the ring the band had just displaced sat in the pack. The owner's rule instead: "the one ring
// consumes all rings in the player's inventory and currently equipped, and adds half their stats
// to the phantom rings' stats as a shadow buff." Every other ring, worn or packed, is swallowed
// FIRST, so the three phantoms always land whole; half of what the swallowed rings carried pours
// into the phantom that owns that axis (damage + accuracy -> the damage ring, defense + dodge ->
// protection, the stride + both arms' pace -> speed). A SHADOW buff: the swallowing is said, what
// it paid is not (b734) -- the debug log keeps the figures.
void bindOneRing(Dungeon *d)
{
    PC *pc = d->player;
    if (pc->oneRingBound)
    {
        return;
    }
    pc->oneRingBound = true;
    // What the swallowed rings carried, summed with base and spread kept apart and halved ONCE at
    // the end, so two small rings do not each lose their odd point to rounding.
    int dmgB = 0, dmgS = 0, accB = 0, accS = 0, evaB = 0, evaS = 0, defB = 0, defS = 0;
    int moveB = 0, armsB = 0; // SPEED and the speed ring's SPECIAL are flat stats (b622)
    std::vector<std::string> eaten;
    auto swallow = [&](const Item &r)
    {
        dmgB += r.damage.get_base();   dmgS += r.damage.get_spread();
        accB += r.accuracy.get_base(); accS += r.accuracy.get_spread();
        evaB += r.evasion.get_base();  evaS += r.evasion.get_spread();
        defB += r.defense.get_base();  defS += r.defense.get_spread();
        moveB += r.speed.get_base();
        // SPECIAL is each item's own knob (the vigor ring's tick interval, ...); only the ring of
        // speed's is a stat -- both arms' pace, read by name in recomputePlayerSpeed.
        if (cleanName(r.name) == "Ring of speed")
        {
            armsB += r.special.get_base();
        }
        eaten.push_back(cleanName(r.name));
    };
    bool bandKept = false;
    for (int rs = RING_SLOT_FIRST; rs <= RING_SLOT_LAST; rs++)
    {
        Item &worn = pc->equipment[rs];
        if (worn.type == NONE)
        {
            continue;
        }
        if (!bandKept && cleanName(worn.name) == "The One Ring")
        {
            bandKept = true; // the band itself stays on its finger
            continue;
        }
        swallow(worn);
        worn = Item();
    }
    for (int i = 0; i < pc->itemCt; i++)
    {
        if (pc->inventory[i].type == Ring)
        {
            swallow(pc->inventory[i]);
        }
    }
    for (int i = pc->itemCt - 1; i >= 0; i--) // backwards: removal shifts the rows after it
    {
        if (pc->inventory[i].type == Ring)
        {
            removeInventoryItem(pc, i);
        }
    }
    auto addHalf = [](StatRange &s, int base, int spread)
    {
        s.set_base(s.get_base() + base / 2);
        s.set_spread(s.get_spread() + spread / 2);
    };
    static const char *rings[] = {"Ring of speed", "Ring of damage", "Ring of protection"};
    for (int k = 0; k < 3; k++)
    {
        int slot = -1;
        for (int rs = RING_SLOT_FIRST; rs <= RING_SLOT_LAST; rs++)
        {
            if (pc->equipment[rs].type == NONE)
            {
                slot = rs;
                break;
            }
        }
        if (slot < 0)
        {
            break; // cannot happen now that every other ring is gone -- kept as the guard it was
        }
        for (size_t i = 0; i < d->errorCheck.size(); i++)
        {
            if (cleanName(d->errorCheck.at(i).name) == rings[k])
            {
                pc->equipment[slot] = d->errorCheck.at(i);
                break;
            }
        }
        Item &ph = pc->equipment[slot];
        if (ph.type == NONE)
        {
            continue;
        }
        if (k == 0)
        {
            ph.speed.set_base(ph.speed.get_base() + moveB / 2);
            ph.special.set_base(ph.special.get_base() + armsB / 2);
        }
        else if (k == 1)
        {
            addHalf(ph.damage, dmgB, dmgS);
            addHalf(ph.accuracy, accB, accS);
        }
        else
        {
            addHalf(ph.defense, defB, defS);
            addHalf(ph.evasion, evaB, evaS);
        }
    }
    recomputePlayerSpeed(pc);
    if (eaten.empty())
    {
        setMessageColor(COLOR_YELLOW, "The One Ring blazes! Phantom rings coil onto your every finger -- and refuse to come off. You are bound.");
    }
    else
    {
        // ONE line, not two: the shop relays only the last message an equip leaves behind, and
        // "You are bound" is the part that must not be lost.
        std::string list;
        for (size_t i = 0; i < eaten.size(); i++)
        {
            if (i > 0)
            {
                list += (i + 1 == eaten.size()) ? " and " : ", ";
            }
            list += eaten[i];
        }
        bool one = eaten.size() == 1;
        setMessageColor(COLOR_YELLOW, "The One Ring blazes! Your %s %s and %s drawn into it -- and phantom rings coil onto your every finger, refusing to come off. You are bound.",
                        list.c_str(), one ? "blackens" : "blacken", one ? "is" : "are");
    }
    debugLogEvent("ONE RING bound: swallowed %d ring(s) -> shadow dmg +%d..%d acc +%d..%d eva +%d..%d def +%d..%d move +%d arms +%d",
                  (int) eaten.size(), dmgB / 2, dmgB / 2 + dmgS / 2, accB / 2, accB / 2 + accS / 2,
                  evaB / 2, evaB / 2 + evaS / 2, defB / 2, defB / 2 + defS / 2, moveB / 2, armsB / 2);
    playSound(SFX_EQUIP);
}

// The net change to the player's effective movement speed if `newItem` (type NONE = the
// slot is being emptied) takes over `slot`. Runs the REAL recomputePlayerSpeed on a scratch
// copy in both states rather than hand-mirroring its formula -- the mirror kept drifting
// (it missed the boots-of-striding / solid-suspenders carry relief, so a playtested swap
// reported "+1 speed" that was actually +3). Preview-time convention (see the 'w' case):
// newItem has already LEFT the inventory and the displaced item is not yet back in it.
int equipSpeedDelta(const PC *pc, int slot, const Item &newItem, int *atkDelta, int *rngDelta,
                    int *newMvAbs)
{
    // (The packed base-1000 diff below assumes all three speeds stay under 1000 and
    //  positive -- the clamps in recomputePlayerSpeed guarantee it.)
    auto speedWith = [&](bool useNew)
    {
        // PC::equipment and PC::inventory are raw Item* pointers, so `PC tmp = *pc` is a
        // SHALLOW copy -- tmp's pointers alias the LIVE player's arrays. Writing through
        // them below would actually equip/stash the item (the pickup preview literally
        // wore the item AND left it in the pack). Repoint tmp at local buffers first so the
        // scratch loadout is truly independent, then mutate and recompute speed on that.
        PC tmp = *pc;
        Item eqBuf[EQUIP_SLOTS];
        Item invBuf[INVENTORY_CAP + 1];
        for (int i = 0; i < EQUIP_SLOTS; i++)
            eqBuf[i] = pc->equipment[i];
        int n = pc->itemCt < INVENTORY_CAP ? pc->itemCt : INVENTORY_CAP;
        for (int i = 0; i < n; i++)
            invBuf[i] = pc->inventory[i];
        tmp.equipment = eqBuf;
        tmp.inventory = invBuf;
        tmp.itemCt = n;
        tmp.equipment[slot] = useNew ? newItem : pc->equipment[slot];
        // the one swapped item rides in the pack in whichever state it isn't worn
        const Item &swapToCarry = useNew ? pc->equipment[slot] : newItem;
        if (swapToCarry.type != NONE && tmp.itemCt < pc->maxInventory)
            tmp.inventory[tmp.itemCt++] = swapToCarry;
        recomputePlayerSpeed(&tmp);
        // all three speeds packed for the diff (each clamped well under 1000)
        return (long) tmp.speed * 1000000 + tmp.attackSpeed * 1000 + tmp.rangedSpeed;
    };
    long with = speedWith(true), without = speedWith(false);
    if (rngDelta)
        *rngDelta = (int) (with % 1000 - without % 1000); // batch 57: the draw-arm shift
    if (atkDelta)
        *atkDelta = (int) (with / 1000 % 1000 - without / 1000 % 1000);
    if (newMvAbs)
        *newMvAbs = (int) (with / 1000000); // b786: where the march would actually LAND
    return (int) (with / 1000000 - without / 1000000);
}

// Builds a compact "Dmg +2  Def +1  Eva +10%" summary of how swapping `oldItem`
// (type NONE = the slot was empty) for `newItem` in `slot` shifts the player's worn-gear
// stats. Most deltas use the StatRange average (statAvg); the Spd delta is the REAL net
// speed change (equipSpeedDelta), so it reflects the slowdown from added weight as well as
// the item's SPEED stat. Only nonzero deltas are listed; returns "" if nothing changed.
// b432 (owner round-33): does the wielded Soulsword's limbo ether amplify THIS item's
// contributions? True for a magic-slot item (amulet or any ring) while the blade is in hand.
// Callers paint the equip/pickup line orange; the delta below reads amplified and labeled.
bool soulMagicAmpsItem(const PC &pc, const Item &it)
{
    return soulswordMagicActive(pc) && soulMagicSlot(typeToEqSlot(it.type));
}

std::string equipStatDelta(const PC *pc, int slot, const Item &oldItem, const Item &newItem)
{
    bool hadOld = oldItem.type != NONE;
    std::string out;
    // b432: while The Soulsword is wielded, a magic-slot item's numbers ride the x1.25 amp
    // (SOUL_MAGIC_AMP_PCT) in the real combat math -- so the preview must show the AMPLIFIED
    // deltas, else the "if worn" line understates an enchanted ring/amulet's true worth.
    bool soulMag = soulMagicSlot(slot) && soulswordMagicActive(*pc);
    auto amp = [&](int v) { return soulMag ? v + v * SOUL_MAGIC_AMP_PCT / 100 : v; };
    auto add = [&](const char *label, const StatRange &nw, const StatRange &od, const char *suffix)
    {
        int delta = amp(nw.avg()) - (hadOld ? amp(od.avg()) : 0);
        if (delta == 0)
            return;
        char buf[40];
        snprintf(buf, sizeof(buf), "%s%s%d%s  ", label, delta > 0 ? "+" : "", delta, suffix);
        out += buf;
    };
    // A belt-hung light contributes light ALONE (batch 55): its HIT/DODGE StatRange lie dormant
    // on the belt, so a belt equip must not claim their stats -- only the Vis line below.
    bool beltMuted = slot == BELT_SLOT;
    // An off-hand blade's damage die belongs to the 's' stab alone (batch 53) -- it is not
    // a passive Dmg gain on the swing, so it must not read as one here (same rule as the
    // gated shield dodge below; the stab's own hit line is where its worth shows).
    if (newItem.type != OffHand && oldItem.type != OffHand && !beltMuted)
        add("Dmg ", newItem.damage, oldItem.damage, "");
    if (!beltMuted)
    {
        add("Def ", newItem.defense, oldItem.defense, "");
        add("Acc ", newItem.accuracy, oldItem.accuracy, "");
    }
    // A blocking shield's dodge only applies while braced, so it must not read as a passive
    // Eva gain here (batch 51) -- count such evasion as 0 for the delta. The block message
    // announces the benefit at the moment it actually matters instead.
    if (!beltMuted)
    {
        int nwEva = itemEvasionGatedToBlock(newItem) ? 0 : amp(newItem.evasion.avg());
        int odEva = (hadOld && !itemEvasionGatedToBlock(oldItem)) ? amp(oldItem.evasion.avg()) : 0;
        int evaDelta = nwEva - odEva;
        if (evaDelta != 0)
        {
            char buf[40];
            snprintf(buf, sizeof(buf), "Eva %s%d%%  ", evaDelta > 0 ? "+" : "", evaDelta);
            out += buf;
        }
    }
    // Three-way speed (batch 57): report every real net shift (incl. weight's bite on Mv).
    // The Sonic's Blue High-Tops keep their plumbing secret (batch 63): no speed deltas are
    // reported when they're worn, being put on, or being taken off -- the pin ignores
    // gear anyway, so any number here would be a lie about what the swap actually does.
    bool dsQuiet = playerHasEquipped(*pc, "Sonic's Blue High-Tops")
                || cleanName(newItem.name) == "Sonic's Blue High-Tops"
                || (hadOld && cleanName(oldItem.name) == "Sonic's Blue High-Tops");
    int atkD = 0, rngD = 0, mvAbs = 0;
    int spd = dsQuiet ? 0 : equipSpeedDelta(pc, slot, newItem, &atkD, &rngD, &mvAbs);
    if (spd != 0)
    {
        char b[48];
        snprintf(b, sizeof(b), "MvSpd %s%d%s  ", spd > 0 ? "+" : "", spd,
                 mvAbs == MIN_PLAYER_SPEED ? " (min)" : "");
        out += b;
    }
    // b786 (owner round-75 #18): a load that would land ON the floor while the march is
    // ALREADY there previews as no change at all -- which hides that the weight vanished
    // into the pin. Say the state whenever the pin is where the swap would leave you.
    else if (!dsQuiet && mvAbs == MIN_PLAYER_SPEED && pc->moveSpeedBase == MIN_PLAYER_SPEED
             && newItem.weight.avg() > 0)
    {
        out += "MvSpd at min  ";
    }
    if (atkD != 0)
    {
        char b[32];
        snprintf(b, sizeof(b), "AtkSpd %s%d  ", atkD > 0 ? "+" : "", atkD);
        out += b;
    }
    if (rngD != 0)
    {
        char b[32];
        snprintf(b, sizeof(b), "RngSpd %s%d  ", rngD > 0 ? "+" : "", rngD);
        out += b;
    }
    // b793 (owner round-76): a bow swap shows the REACH it buys or costs -- the number the
    // target picker enforces (bowRangeOf), previewed the same way every other stat is.
    if (newItem.type == Ranged || oldItem.type == Ranged)
    {
        int rNew = newItem.type == Ranged ? bowRangeOf(newItem) : 0;
        int rOld = oldItem.type == Ranged ? bowRangeOf(oldItem) : 0;
        if (rNew != rOld)
        {
            char b[48];
            if (rNew >= 1000)      snprintf(b, sizeof(b), "Range: the whole floor  ");
            else if (rOld == 0)    snprintf(b, sizeof(b), "Range %d  ", rNew);
            else if (rNew == 0)    snprintf(b, sizeof(b), "Range %d -> none  ", rOld >= 1000 ? 99 : rOld);
            else                   snprintf(b, sizeof(b), "Range %d -> %d  ", rOld >= 1000 ? 99 : rOld, rNew);
            out += b;
        }
    }
    // b603/b605 (owner round-47 #4, round-48 #2): while a Roman breastplate is worn, DEFENSE is
    // a THIRD of your melee damage (Entities.cpp, b729) -- a derived guard the item's own Def die never carries.
    // Show the REAL Def swing for ANY equip that changes it: putting the breastplate ON (before: no
    // derived guard; after: meleePost/2), taking it OFF, or swapping a weapon while it's worn.
    // b603 only handled the last case (breastplate already worn, a different slot swapped) and so
    // read Def +0 when the breastplate ITSELF was previewed -- the bug the owner reported. Compute
    // the derived Roman guard in the CURRENT state vs the post-swap state (equipment[slot]=newItem)
    // via a localized swap-in / restore, so all of expectedMeleeDamage's amplifiers count and every
    // case falls out of one subtraction.
    if (playerHasEquipped(*pc, "Roman breastplate")
        || cleanName(oldItem.name) == "Roman breastplate"
        || cleanName(newItem.name) == "Roman breastplate")
    {
        PC *mut = const_cast<PC *>(pc);
        auto romanGuard = [&]() {
            return playerHasEquipped(*pc, "Roman breastplate") ? expectedMeleeDamage(pc) / ROMAN_DEF_DIVISOR : 0;
        };
        int derivedPre = romanGuard();
        Item saved = mut->equipment[slot];
        mut->equipment[slot] = newItem;
        int derivedPost = romanGuard();
        mut->equipment[slot] = saved;
        int rdef = derivedPost - derivedPre;
        if (rdef != 0)
        {
            char buf[48];
            snprintf(buf, sizeof(buf), "Def %s%d (Roman breastplate)  ", rdef > 0 ? "+" : "", rdef);
            out += buf;
        }
    }
    // Weight itself is a hidden stat: the player only ever feels it through the Spd delta.
    // b519 (owner round-41): the Wicked Lasers Torch grants effectively boundless sight -- its
    // "if worn" line reads INFINITE rather than a raw +100, matching the torch's whole identity
    // (it lights a corridor to its very end). Only when it's the item COMING ON; swapping it out
    // for a lesser light still shows the honest negative delta.
    if (cleanName(newItem.name).find("Wicked Lasers") != std::string::npos)
        out += "Vis INFINITE  ";
    else if (newItem.type == Light || oldItem.type == Light)
    {
        // b602 (owner round-47 #2): a light's Vis line must show the REAL sight change, not the
        // item's whole radius. recomputeVision keeps only the BRIGHTEST worn light (belt or hand
        // never sum), so putting on a light no brighter than one already carried gains nothing --
        // the old code claimed the full radius, which is why holding a lesser light with a torch
        // already on the belt read as a big +vis when the player actually gained none. Diff the
        // best worn-light radius with the swapped item in the slot against the current best.
        auto bestLightWith = [&](const Item &slotItem)
        {
            int best = (slotItem.type == Light) ? itemVisionBonus(slotItem) : 0;
            for (int i = 0; i < EQUIP_SLOTS; i++)
            {
                if (i == slot)
                    continue;
                if (pc->equipment[i].type == Light)
                    best = max(best, itemVisionBonus(pc->equipment[i]));
            }
            return best;
        };
        int visDelta = bestLightWith(newItem) - bestLightWith(oldItem);
        if (visDelta != 0)
        {
            char buf[40];
            snprintf(buf, sizeof(buf), "Vis %s%d  ", visDelta > 0 ? "+" : "", visDelta);
            out += buf;
        }
    }
    // b432 (owner): flag the amplification in words -- the numbers above already read
    // amplified; the caller paints the line orange to match the sidebar's convention.
    if (soulMag && !out.empty())
        out += "(Soulsword's Magic)";
    return out;
}

// Equips inventory[packIdx] into its slot, with every rule the 'w' key enforces (two-handed
// stows, ring-finger hunting, flight-cloak lock, the One Ring's curse). Food/Ammo are NOT
// handled here -- the 'w' key eats/loads those before calling this. Returns true if the item
// went on. redraw=false suppresses the dungeon repaint (the shop repaints its own screen).
// b626 (owner round-51 #9: "equipping a light in Henrick's shop does not display the 'belt or
// offhand' text at the appropriate height, cutting off other text involving the player's
// inventory and Henrick's wares"). Code shared by the dungeon and the shop -- equipFromPack --
// used to paint its questions at MESSAGE_ROW and clrtobot() under them. On the shop screen that
// row sits in the middle of Henrick's lists, so the question appeared adrift AND erased whatever
// the wares/sell columns had written below it. Route every such prompt through the screen that
// currently owns the terminal: the shop paints it in its own footer, the dungeon at MESSAGE_ROW.
static void modalPrompt(const char *text)
{
    if (shopScreenActive())
    {
        shopScreenPrompt(text);
        return;
    }
    move(MESSAGE_ROW, 0);
    clrtobot();
    printw("%s", text);
    refresh();
}

static void modalPromptClear()
{
    if (shopScreenActive())
    {
        shopScreenPrompt(""); // the shop repaints itself clean; its footer hint stays
        return;
    }
    move(MESSAGE_ROW, 0);
    clrtobot();
}

// Batch 125 (owner): the FIRST time the Mysterious Pokeball is equipped it reveals its partner --
// the toss-out sequence, a fresh Pikachu popped onto a blank tile at the player's side, and the
// ball renamed to "Partner Pikachu's Pokeball" for good (that rename is what pikachuSync keys the
// partner's presence off). b653 (owner round-53): factored out of equipFromPack so the SHOP can
// defer it -- the toss-out is a thing that happens on the floor, and played over Henrick's counter
// it narrates a Pikachu appearing on a map the player is not currently looking at.
static bool g_pikaRevealPending = false;

void revealPikaBall(Dungeon *d, bool redraw)
{
    int slot = OFFHAND_SLOT;
    if (d->player->equipment[slot].type == NONE
        || cleanName(d->player->equipment[slot].name) != "Mysterious Pokeball")
    {
        return; // it left the hand between the arming and the reveal
    }
    sameTurnGate();
    setMessageColor(COLOR_YELLOW, "You toss the Pokeball on the ground...");
    messageWaitMore();
    setMessageColor(COLOR_YELLOW, "...and the cutest little Pikachu you've ever seen pops out!");
    d->player->equipment[slot].name = "Partner Pikachu's Pokeball "; // trailing space: cleanName strips one
    if (d->player->pikaHP <= 0)
    {
        d->player->pikaHP = pikaMaxHP(*d->player); // a fresh partner arrives at full health
    }
    pikachuSync(d); // pops him out beside the player right now
    if (redraw)
    {
        drawDungeon(*d, 1);
    }
}

// b653: play a reveal the shop held back, once the dungeon has the screen again.
void runPendingPikaReveal(Dungeon *d)
{
    if (!g_pikaRevealPending)
    {
        return;
    }
    g_pikaRevealPending = false;
    revealPikaBall(d, true);
}

// b657 (owner round-53): "selling a preloaded heavy crossbow slightly breaks things -- every
// time the user tries to change ammo with whatever new bow they equip fires the 'ammo already
// preloaded, are you sure' prompt". The racked bolt was PC state that outlived the weapon that
// held it. It cannot: the windlass belongs to the crossbow. Whenever the ranged slot changes to
// anything that is not a preload bow, the bolt comes back out into the quiver (b488 made the
// preload spend real ammo, so it must be returned, not vanished) and the flag clears.
bool isPreloadBow(const PC *pc)
{
    std::string n = cleanName(pc->equipment[RANGED_SLOT].name);
    return n == "Pixilated Crossbow" || n == "Heavy crossbow";
}

void syncCrossbowPreload(Dungeon *d)
{
    PC *pc = d->player;
    if (!pc->crossbowPreloaded || isPreloadBow(pc))
    {
        return;
    }
    if (pc->crossbowPreloadAmmo >= 0 && pc->crossbowPreloadAmmo < AMMO_TYPE_COUNT)
    {
        pc->ammoByType[pc->crossbowPreloadAmmo]++;
        pc->ammo++;
        setMessagePassive("[you pull the racked %s back out of the windlass]",
                          ammoName(pc->crossbowPreloadAmmo).c_str());
    }
    debugLogEvent("PRELOAD cleared -- the crossbow left the hand");
    pc->crossbowPreloaded = false;
    pc->crossbowPreloadAmmo = -1;
}

// b661 (owner round-54): the reaper's stillness lives in the CAPE, not in the body wearing it.
// Change what hangs from your shoulders while the shroud hides you -- swap another cloak in,
// or simply take the shroud off -- and the invisibility pours out of you the instant the cloth
// leaves. (Any change to the cloak slot does it: the wind was the shroud's to give, so nothing
// else can hold it once the shroud is gone.) Silent when no shroud is running.
static void reaperCapeChangeDispel(Dungeon *d, bool redraw)
{
    if (!d->player || d->player->reaperTurns <= 0)
    {
        return;
    }
    d->player->reaperTurns = 0;
    sameTurnGate();
    setMessageColor(COLOR_MAGENTA,
                    "The reaper's stillness flows out of your body into the dungeon floor.");
    debugLogEvent("REAPER shroud invisibility dispelled by a cape change");
    if (redraw)
    {
        drawDungeon(*d, 1); // the shroud's screen wash lifts with it
    }
}

// Extracted from PlayerInput's 'w' case so Henrick's fitting room shares one code path.
bool equipFromPack(Dungeon *d, int packIdx, bool redraw)
{
    Item toEquip = d->player->inventory[packIdx];
    int slot = typeToEqSlot(toEquip.type);
    if (slot == -1)
    { // not equippable: leave it in the inventory (don't delete it)
        setMessage("this item cannot be equipped.");
        return false;
    }
    // Batch 116 (the Buldak's pot dump): the scald-lock holds the four body slots shut
    // until the bowl's water douses it (or the floor is left).
    if (d->player->scaldLocked && (slot == 3 || slot == 4 || slot == 6 || slot == 7))
    {
        setMessageColor(COLOR_RED, "You're scalding with spice! You can't put it on!");
        return false;
    }
    // Mid-flight, swapping the Cloak of Levitation out of the cloak slot would
    // leave the player hanging on nothing.
    if (d->player->flying > 0 && slot == typeToEqSlot(Cloak))
    {
        setMessage("not while it's carrying you -- land first ('a').");
        return false;
    }
    // b748 (owner round-65: "take away... the ability to be held in the offhand (permanently
    // in belt)"). Batch 55's belt-or-hand question is gone with the stat lines and the tricks
    // that were the only reasons to answer "hand" -- a light hangs from the belt, full stop,
    // and typeToEqSlot already says so. (b468's "a light may be held under a two-handed
    // weapon" exception dies with it: there is nothing to hold.)
    // Two-handed rules: nothing goes in the off-hand while a 2H weapon is wielded, and
    // wielding a 2H weapon stows whatever the off-hand held (pack space allowing).
    if (slot == OFFHAND_SLOT && itemTwoHanded(d->player->equipment[WEAPON_SLOT]))
    {
        setMessage("both hands grip %s -- stow it first.",
                   cleanName(d->player->equipment[WEAPON_SLOT].name).c_str());
        return false;
    }
    if (slot == WEAPON_SLOT && itemTwoHanded(toEquip)
        && d->player->equipment[OFFHAND_SLOT].type != NONE) // b748: no light is ever in that hand
    {
        // Equipping frees toEquip's pack slot, but the old weapon AND the off-hand
        // item both need somewhere to go: make sure the second slot exists.
        int freed = 1; // toEquip leaves the pack
        int needed = (d->player->equipment[WEAPON_SLOT].type != NONE ? 1 : 0) + 1;
        if (d->player->itemCt - freed + needed > d->player->maxInventory)
        {
            setMessage("no room to stow your off-hand gear -- your pack is full.");
            return false;
        }
    }
    // A two-handed equip moves THREE items at once (new weapon in; old weapon and
    // off-hand item out), so its stat preview must diff the whole worn loadout --
    // snapshot the totals before anything moves (see wornTotals/totalsDelta below).
    bool twoHandSwap = slot == WEAPON_SLOT && itemTwoHanded(toEquip)
                    && d->player->equipment[OFFHAND_SLOT].type != NONE;
    WornTotals preTotals = wornTotals(d->player);
    removeInventoryItem(d->player, packIdx);
    if (twoHandSwap)
    {
        Item offOld = d->player->equipment[OFFHAND_SLOT];
        d->player->equipment[OFFHAND_SLOT] = Item();
        d->player->inventory[d->player->itemCt++] = offOld;
        // b748: a light is never what gets stowed here any more -- it hangs from the belt,
        // and a greatsword no longer means walking dark. Vision still settles once, below.
        sameTurnGate();
        setMessage("%s needs both hands -- you stow %s.",
                   cleanName(toEquip.name).c_str(), cleanName(offOld.name).c_str());
    }
    if (slot == RING_SLOT_A)
    { // rings: drop into the first free ring slot (normally 10..11; 10..13 once bound)
        int free = -1;
        for (int rs = RING_SLOT_FIRST; rs <= lastUsableRingSlot(d->player); rs++)
            if (d->player->equipment[rs].type == NONE)
            {
                free = rs;
                break;
            }
        if (free >= 0)
            slot = free; // an open finger
        else if (d->player->oneRingBound)
        {                                                        // all four taken AND bound: can't swap a cursed ring out
            d->player->inventory[d->player->itemCt++] = toEquip; // give it back
            setMessageColor(COLOR_RED, "Your ring fingers are bound by the One Ring -- there is no room, and nothing will come off.");
            return false;
        } // else: not bound, all full -> slot stays RING_SLOT_A and swaps normally
    }
    // Snapshot whatever currently occupies the slot (type NONE if empty) so we can
    // report the net stat change of the swap in the bottom message window. A
    // two-handed equip instead diffs the whole loadout AFTER both hands settle,
    // so the stowed off-hand item's stats show up in the preview too.
    Item oldItem = d->player->equipment[slot];
    // b836: the equip that BINDS the One Ring shows no delta -- bindOneRing is about to swallow
    // every other ring and lay the phantoms, so "band vs the ring it displaced" would be a lie
    // (it read "Def -22" as the phantom ring of protection went on), and the true net figure
    // would print the swallowed rings' shadow buff.
    bool bindsRing = cleanName(toEquip.name) == "The One Ring" && !d->player->oneRingBound;
    std::string delta = (twoHandSwap || bindsRing) ? "" : equipStatDelta(d->player, slot, oldItem, toEquip);
    if (oldItem.type != NONE)
    {
        d->player->inventory[d->player->itemCt] = oldItem;
        d->player->itemCt++;
    }
    d->player->equipment[slot] = toEquip;
    // Whatever hand-work rearranged the off-hand, the old shield's stance went with it
    // (batch 72) -- a fresh blocker starts lowered, and a torch holds no guard at all.
    if ((slot == OFFHAND_SLOT || twoHandSwap) && d->player->blocking)
    {
        d->player->blocking = 0;
        d->player->blockDirR = d->player->blockDirC = 0;
        debugLogEvent("BLOCK stance dropped (off-hand swapped)");
    }
    playSound(SFX_EQUIP);
    recomputePlayerSpeed(d->player);       // SPEED bonus + new weight penalty
    if (twoHandSwap)
        delta = totalsDelta(preTotals, wornTotals(d->player));
    // b432 (owner): a magic-slot item worn under the Soulsword shows its AMPLIFIED delta,
    // and the whole line goes orange to match the sidebar's "SOULSWORD'S MAGIC" convention.
    bool soulMag = soulMagicAmpsItem(*d->player, toEquip);
    // b625 (owner round-51 #2): the swap's stats stack ONE PER ROW under the line, exactly like
    // the "if worn" preview a pickup shows -- the horizontal run was the odd listing out.
    std::string dtail = stackedDeltaTail(delta);
    if (oldItem.type != NONE)
    {
        if (twoHandSwap)
            sameTurnGate(); // hold the "you stow ..." line until it's been read
        if (soulMag)
            setMessageColor(ORANGE_PAIR, "%s swapped with %s.%s", cleanName(oldItem.name).c_str(),
                            cleanName(toEquip.name).c_str(), dtail.c_str());
        else
            setMessage("%s swapped with %s.%s", cleanName(oldItem.name).c_str(),
                       cleanName(toEquip.name).c_str(), dtail.c_str());
    }
    else
    {
        if (twoHandSwap)
            sameTurnGate();
        int eqCls = itemClassPair(toEquip); // b712/b714: same class colour as the pickup line
        if (soulMag)
            setMessageColor(ORANGE_PAIR, "%s equipped.%s", cleanName(toEquip.name).c_str(), dtail.c_str());
        else if (eqCls >= 0)
            setMessageColor(eqCls, "%s equipped.%s", cleanName(toEquip.name).c_str(), dtail.c_str());
        else
            setMessage("%s equipped.%s", cleanName(toEquip.name).c_str(), dtail.c_str());
    }
    int visPre = d->player->visionDist;
    recomputeVision(d->player); // from scratch: lights take the MAX, never the sum (b65)
    if (d->player->visionDist != visPre)
    {
        updateVisible(d); // recompute the lit area with the new radius
        if (redraw)
            drawDungeon(*d, 1);
    }
    // Batch 125 (owner): the FIRST time the Mysterious Pokeball is equipped it reveals its
    // partner -- the toss-out sequence, a fresh Pikachu popped onto a blank tile at the
    // player's side, and the ball renamed to "Partner Pikachu's Pokeball" for good (that
    // rename is what pikachuSync keys the partner's presence off).
    if (slot == OFFHAND_SLOT && cleanName(d->player->equipment[slot].name) == "Mysterious Pokeball")
    {
        // b653 (owner round-53): not over Henrick's counter. The toss-out is a thing that happens
        // ON THE FLOOR -- played out on the shop screen it describes a Pikachu appearing somewhere
        // the player cannot see. Equipping it in the shop arms the reveal instead; runPendingPikaReveal
        // plays it the moment the shop screen gives the dungeon back.
        if (shopScreenActive())
        {
            g_pikaRevealPending = true;
            debugLogEvent("ALLY pokeball equipped at the counter -- reveal held until the shop closes");
        }
        else
        {
            revealPikaBall(d, redraw);
        }
    }
    // b278 (owner): donning Kirby's Tablecloth sweeps the pack's meals under it, the way
    // picking the bowl up fills the pot (b257). Every equip runs it; no meals, no lines.
    if (slot == typeToEqSlot(Cloak) && cleanName(toEquip.name) == "Kirby's Tablecloth")
        clothSweepPack(d);
    // Equipping the One Ring triggers Sauron's curse: it summons a full set of rings
    // onto the player's hands and locks every ring slot on (see bindOneRing).
    if (cleanName(toEquip.name) == "The One Ring")
        bindOneRing(d);
    // b407 (owner): the moment Majora's Mask and the Wicked Lasers Torch meet on the body, the
    // beam's passive sear -- which b406 turned into a stealth-breaking alert -- is at odds with
    // the mask's whole plan. Offer to dial the heat down on the equip that COMPLETES the pair
    // (either piece), only while the heat is still up. The artifact 'a' menu turns it back on.
    if (!d->player->torchHeatOff && playerMaskInvisible(*d->player) && playerHasWickedTorch(d->player)
        && (cleanName(toEquip.name) == "Majora's Mask"
            || cleanName(toEquip.name).find("Wicked Lasers") != std::string::npos))
    {
        modalPrompt("Your scorching beam is sure to alert monsters! Dial the heat down? (y/Enter = yes; any other key = no)");
        int hk = gameGetch();
        modalPromptClear();
        if (isYesKey(hk))
        {
            d->player->torchHeatOff = true;
            setMessageColor(COLOR_CYAN, "You dial the beam down to a soft glow -- it lights your way without giving you away ('a' turns the heat back up).");
            debugLogEvent("TORCH heat dialed OFF on mask+torch equip");
        }
        if (redraw)
            drawDungeon(*d, 1);
    }
    // b565 (owner round-45 #12): the dragonscale SET hums the moment both scale pieces meet on
    // the body -- announced on the COMPLETING equip (the item just worn is one of the pair).
    {
        std::string en = cleanName(toEquip.name);
        if ((en == "Dragonscale aegis" || en == "Scalemail cuirass")
            && playerHasEquipped(*d->player, "Dragonscale aegis")
            && playerHasEquipped(*d->player, "Scalemail cuirass"))
        {
            sameTurnGate();
            setMessageColor(COLOR_GREEN, "Your shield and armor hum with energy -- they're powering each other up!");
            debugLogEvent("SET dragonscale aegis + scalemail cuirass complete");
        }
        // b565 (owner round-45 #11): the SPELUNKER'S TRIO -- announced when the third piece lands.
        if ((en == "Prospector's gloves" || en == "Signet of the bounty board"
             || en == "Headhunter's helm")
            && playerHasSpelunkerTrio(*d->player))
        {
            sameTurnGate();
            setMessageColor(COLOR_YELLOW, "You have obtained the spelunker's trio! All income +50%%!");
            debugLogEvent("SET spelunker's trio complete (+%d%% income)", SPELUNKER_INCOME_PCT);
        }
    }
    // b661 (owner round-54): a cape swapped in over a running shroud drops the invisibility.
    if (slot == typeToEqSlot(Cloak))
    {
        reaperCapeChangeDispel(d, redraw);
    }
    return true;
}

// Unequips `slot` (caller guarantees it's occupied and the pack has room), with the 't'
// key's rules (the One Ring's bind, the mid-flight cloak lock). Returns true on success.
// Extracted from PlayerInput's 't' case so Henrick's fitting room shares one code path.
bool unequipSlot(Dungeon *d, int slot, bool redraw)
{
    // The One Ring's curse locks every ring slot on -- they cannot be removed.
    if (d->player->oneRingBound && slot >= RING_SLOT_FIRST && slot <= RING_SLOT_LAST)
    {
        setMessageColor(COLOR_RED, "The ring won't budge - the One Ring suddenly feels frigid and as you start to panic the voice of Sauron seems to slither into your ears: \"you shall be the first of the new order of Nazgul... you will herald the doom of Middle Earth!\"");
        return false;
    }
    // Mid-flight, the cloak is the only thing holding the player up.
    if (d->player->flying > 0
        && cleanName(d->player->equipment[slot].name) == "The Cloak of Levitation")
    {
        setMessage("the cloak is the only thing between you and the floor -- land first ('a').");
        return false;
    }
    // b398 (owner): "unequipping kirby's tablecloth with the hotpot inside should unequip
    // both, and properly deny the unequip if there's no space." Taking off the cloth pulls
    // the XXL Hotpot Bowl back OUT into the pack alongside the cloth, so it needs room for
    // TWO items. Refuse the whole removal if the pack can't hold both. (Normal banked food
    // stays under the cloth -- the wearer keeps possession of it, restored on the next equip.)
    bool clothBowlOut = (cleanName(d->player->equipment[slot].name) == "Kirby's Tablecloth")
                        && clothHoldsBowl(*d->player);
    if (clothBowlOut && d->player->itemCt + 2 > d->player->maxInventory)
    {
        setMessage("no room to set down BOTH the tablecloth and the hotpot bowl -- free a pack slot first.");
        return false;
    }
    // Preview the stat change BEFORE the slot is cleared: removing gear can speed
    // the player back up (shed weight) as well as drop its combat stats.
    std::string undelta = equipStatDelta(d->player, slot, d->player->equipment[slot], Item());
    std::string untail = stackedDeltaTail(undelta); // b625: one stat per row, like the pickup preview
    setMessage("unequipped %s.%s", cleanName(d->player->equipment[slot].name).c_str(), untail.c_str());
    d->player->inventory[d->player->itemCt] = d->player->equipment[slot];
    d->player->itemCt++;
    d->player->equipment[slot] = Item();
    if (clothBowlOut)
    { // b398: pull the bowl out of the cloth's bank into the pack (the room check above
      // guaranteed the slot). Its broth/servings ride on the PC, so playerCarriesBowl keeps
      // finding it in the pack; normal banked food stays under the cloth.
        for (int i = 0; i < d->player->clothFoodCt; i++)
        {
            if (cleanName(d->player->clothFood[i].name) == "The XXL Hotpot Bowl")
            {
                d->player->inventory[d->player->itemCt++] = d->player->clothFood[i];
                for (int q = i; q < d->player->clothFoodCt - 1; q++)
                {
                    d->player->clothFood[q] = d->player->clothFood[q + 1];
                }
                d->player->clothFoodCt--;
                setMessage("unequipped Kirby's Tablecloth; the XXL Hotpot Bowl comes back to your pack.%s",
                           untail.c_str());
                break;
            }
        }
    }
    if (slot == OFFHAND_SLOT && d->player->blocking)
    { // the stance leaves with the shield (batch 72)
        d->player->blocking = 0;
        d->player->blockDirR = d->player->blockDirC = 0;
        debugLogEvent("BLOCK stance dropped (off-hand unequipped)");
    }
    syncCrossbowPreload(d); // b657: no racked bolt survives the crossbow leaving the hand
    recomputePlayerSpeed(d->player); // drop this slot's SPEED bonus + weight penalty
    int visPre = d->player->visionDist;
    recomputeVision(d->player); // a second light may still be shining (belt vs hand, b65)
    if (d->player->visionDist != visPre)
    { // shrink the lit area immediately, don't wait for the next move
        updateVisible(d);
        if (redraw)
            drawDungeon(*d, 1);
    }
    // b661 (owner round-54): taking the cape off ends the shroud's invisibility on the spot.
    if (slot == typeToEqSlot(Cloak))
    {
        reaperCapeChangeDispel(d, redraw);
    }
    return true;
}

// Suffix for any action message whose action shifted the player's REAL speed (picking up /
// dropping / destroying / buying / selling weight, effects expiring): "" when unchanged, else
// a compact "(speed N -> M)". Callers capture speed, recomputePlayerSpeed, then diff -- so
// every stat-shifting action reports itself in the bottom text (playtest request).
// With the Sonic's Blue High-Tops on, ALWAYS "" (batch 63): the pin ignores gear and weight, so
// any number here would leak the artifact's secret plumbing while describing nothing real.
std::string speedShiftText(const PC *pc, int before, int after)
{
    if (playerHasEquipped(*pc, "Sonic's Blue High-Tops"))
        return "";
    // b786 (owner round-75 #18): landing ON the floor is worth a word of its own -- and a
    // change that VANISHED into the floor (before == after == the minimum) even more so,
    // because that silence used to read as "the weight cost nothing".
    if (before == after)
        return after == MIN_PLAYER_SPEED ? std::string("  (you can go no slower)") : std::string("");
    char b[64];
    snprintf(b, sizeof(b), "  (speed %d -> %d%s)", before, after,
             after == MIN_PLAYER_SPEED ? " -- as slow as you can go" : "");
    return std::string(b);
}

// b617 (owner round-49 #7: "'___ weigh down your pack' ... give it its own row"): the pickup line
// pins the pack-weight / speed-shift text on after the "if worn" preview. When that preview is the
// VERTICAL (stacked) form -- prev carries a '\n' -- the shift used to trail the LAST stat token on
// its row; now it drops onto a fresh row of its own. Strips the horizontal leading separator (the
// " -- " or the two-space run) before the newline. A horizontal preview (or none) is left as-is.
std::string shiftBelowPreview(const std::string &prev, const std::string &shift)
{
    if (shift.empty() || prev.find('\n') == std::string::npos)
        return shift;
    size_t i = 0;
    while (i < shift.size() && (shift[i] == ' ' || shift[i] == '-'))
        i++;
    return "\n" + shift.substr(i);
}

// b472 (owner round-36: "instead of 'you feel slower' display '___ weighs down your pack'
// then the speed slowdown"): when a freshly-acquired item is what dropped the move pace,
// NAME the culprit so the player knows which pickup burdened them. Falls back to the plain
// speed diff when the pace held/rose (or Double-Step hides the numbers -- speedShiftText's
// own guard). itemName is expected already cleanName'd.
std::string packWeightSlowText(const PC *pc, const std::string &itemName, int before, int after)
{
    if (after < before && !playerHasEquipped(*pc, "Sonic's Blue High-Tops"))
    {
        char b[128];
        // b503 (owner round-38): a real " -- " separator (matching the stat-preview sep) instead of
        // the old two-space run-on, so the pickup line doesn't read as sloppily crammed together.
        snprintf(b, sizeof(b), " -- %s weighs down your pack. (speed %d -> %d)",
                 itemName.c_str(), before, after);
        return std::string(b);
    }
    return speedShiftText(pc, before, after);
}

// One-line "were you to wear it" preview for a just-acquired item (walk-on pickup and
// shop buy): diffs against whatever currently occupies the item's slot (first open ring
// finger for rings). Returns "" for non-equippable types or a stat-identical swap.
// Call BEFORE the item joins the pack (equipSpeedDelta's preview-time convention).
// b606 (owner round-48 #3): fold the "Dmg +2  Def -1  ..." horizontal run into one stat PER row,
// so a stacked "if worn" preview reads vertically like the drop/equip/expunge menu. equipStatDelta
// joins its stats with two spaces (and a "(Roman breastplate)" tail keeps its single inner space),
// so splitting on the double-space cleanly separates them; feedPrintWrapped hard-breaks on '\n'.
std::string stackStatDelta(const std::string &horiz)
{
    std::string out;
    size_t i = 0;
    while (i < horiz.size())
    {
        size_t sep = horiz.find("  ", i);
        std::string tok = horiz.substr(i, sep == std::string::npos ? std::string::npos : sep - i);
        if (!tok.empty())
        {
            if (!out.empty())
                out += "\n";
            out += tok;
        }
        if (sep == std::string::npos)
            break;
        i = sep + 2;
    }
    return out;
}

// b625 (owner round-51 #2: "equipping items should show stat changes in separate rows like
// if-equipped stats on pickup"): the tail an equip/unequip/swap line hangs under itself --
// "" when nothing changed, else a hard row break and one stat per row. The pickup preview and
// the equip report now read in the same shape.
std::string stackedDeltaTail(const std::string &delta)
{
    if (delta.empty())
        return "";
    return "\n" + stackStatDelta(delta);
}

std::string acquireStatPreview(PC *pc, const Item &it, bool stacked)
{
    int slot = typeToEqSlot(it.type);
    if (slot < 0)
        return "";
    // b430 (owner round-33): if the player already wears this very item, say so plainly.
    // Picking up a duplicate of what's worn used to read as an EMPTY preview -- identical
    // stats mean a zero delta, so equipStatDelta returned "" and the pickup line showed no
    // hint at all. Item names are unique per catalog, so a name match anywhere in the worn
    // gear is exactly "you already have one of these on".
    std::string nm = cleanName(it.name);
    for (int s = 0; s < EQUIP_SLOTS; s++)
        if (pc->equipment[s].type != NONE && cleanName(pc->equipment[s].name) == nm)
            return "(Already equipped)";
    if (slot == RING_SLOT_A)
        for (int rs = RING_SLOT_FIRST; rs <= lastUsableRingSlot(pc); rs++)
            if (pc->equipment[rs].type == NONE)
            {
                slot = rs;
                break;
            }
    std::string delta = equipStatDelta(pc, slot, pc->equipment[slot], it);
    if (delta.empty())
        return "";
    // b606 (owner round-48 #3): a pickup shows its stats stacked one per row; the shop footer (a
    // single raw mvprintw row) keeps the horizontal run. feedPrintWrapped turns the '\n's into rows.
    if (stacked)
        return "if worn:\n" + stackStatDelta(delta);
    return "if worn: " + delta;
}

// A snapshot of the player's whole worn-gear stat block, for equip actions that touch
// MORE than one slot at once (wielding a two-hander stows the off-hand item too, so the
// per-slot preview above misses the off-hand's exit). Speed is the real recomputed value,
// so weight shifts between pack and hands are reflected.
WornTotals wornTotals(PC *pc)
{
    WornTotals t;
    t.dmg = pc->damage.avg();
    t.def = t.acc = t.eva = 0;
    for (int i = 0; i < EQUIP_SLOTS; i++)
    {
        if (pc->equipment[i].type == NONE)
            continue;
        if (i == BELT_SLOT)
            continue; // a belt-hung light contributes light alone (batch 55)
        if (i != RANGED_SLOT && i != OFFHAND_SLOT) // an off-hand blade's die is the stab's, not
            t.dmg += pc->equipment[i].damage.avg(); // the swing's (batch 53); like the sidebar
        t.def += pc->equipment[i].defense.avg();
        t.acc += pc->equipment[i].accuracy.avg();
        // Skip a blocking shield's gated dodge -- it isn't standing evasion, so it shouldn't
        // show up as an Eva swing in the two-hand-swap totals delta (batch 51).
        if (!itemEvasionGatedToBlock(pc->equipment[i]))
            t.eva += pc->equipment[i].evasion.avg();
    }
    recomputePlayerSpeed(pc); // idempotent; makes the three speed totals trustworthy mid-swap
    t.spd = pc->speed;
    t.atkspd = pc->attackSpeed;
    t.rngspd = pc->rangedSpeed;
    return t;
}

// Formats the nonzero differences between two worn-totals snapshots in the same
// "Dmg +2  Def -1 ..." shape equipStatDelta uses. Returns "" if nothing changed.
std::string totalsDelta(const WornTotals &a, const WornTotals &b)
{
    std::string out;
    auto add = [&](const char *label, int delta, const char *suffix)
    {
        if (delta == 0)
            return;
        char buf[40];
        snprintf(buf, sizeof(buf), "%s%s%d%s  ", label, delta > 0 ? "+" : "", delta, suffix);
        out += buf;
    };
    add("Dmg ", b.dmg - a.dmg, "");
    add("Def ", b.def - a.def, "");
    add("Acc ", b.acc - a.acc, "");
    add("Eva ", b.eva - a.eva, "%");
    add("MvSpd ", b.spd - a.spd, "");
    add("AtkSpd ", b.atkspd - a.atkspd, "");
    add("RngSpd ", b.rngspd - a.rngspd, "");
    return out;
}

// b777 (owner round-71 #6: "the drop and equip menus still cover part of the map when the player has
// many items equipped/in inventory"). This laid one slot per ROW from the top of the screen after a
// clear() -- fourteen slots is fourteen rows and the board went away entirely. The board is the
// thing the player is deciding against, so it stays: the panel is COLUMNS in the feed area under
// MESSAGE_ROW now, exactly as wide as it needs to be and never one row higher. Same shape as
// promptItemIndex below -- one rule for both menus, since they are the same complaint.
// The caller owns MESSAGE_ROW itself (the prompt); this paints from MESSAGE_ROW + 1 down.
void drawEquipmentPanel(PC *pc)
{
    int slots[EQUIP_SLOTS], n = 0;
    for (int i = 0; i < EQUIP_SLOTS; i++)
    {
        // b587 (owner round-46 #3): the 3rd/4th ring fingers exist only under the One Ring's
        // curse -- don't list phantom empty Ring C/D slots in the normal two-ring game.
        if (i >= RING_SLOT_FIRST && i > lastUsableRingSlot(pc) && pc->equipment[i].type == NONE)
            continue;
        slots[n++] = i;
    }
    int maxy, maxx;
    getmaxyx(stdscr, maxy, maxx);
    int listRows = max(1, maxy - (MESSAGE_ROW + 1));       // rows we may use, and no more
    int nCols = max(1, (n + listRows - 1) / listRows);
    int perCol = max(1, (n + nCols - 1) / nCols);          // even the columns out
    int colW = max(16, min(maxx / nCols, 46));
    attron(COLOR_PAIR(COLOR_YELLOW));
    for (int k = 0; k < n; k++)
    {
        int i = slots[k];
        std::string what;
        if (pc->equipment[i].type != NONE)
        {
            what = cleanName(pc->equipment[i].name);
            if (i == WEAPON_SLOT && itemTwoHanded(pc->equipment[i]))
                what += hasDaisho(pc) ? " (both hands)" : " (2H)";
        }
        else if (i == OFFHAND_SLOT && itemTwoHanded(pc->equipment[WEAPON_SLOT]))
        {
            what = "(held by the two-hander)";
        }
        else
        {
            what = "(empty)";
        }
        int rr = MESSAGE_ROW + 1 + (k % perCol), cc = (k / perCol) * colW;
        if (rr >= maxy || cc + 8 >= maxx) { continue; } // a terminal too small to hold this column
        mvprintw(rr, cc, "%c) %-9s %.*s", i + 'a', eqSlotToString(i).c_str(),
                 max(1, colW - 14), what.c_str());
    }
    attroff(COLOR_PAIR(COLOR_YELLOW));
    refresh();
}

// Prints `prompt` plus the numbered pack list, then reads a validated inventory index,
// re-asking on an out-of-range key. Returns the chosen index, or ESC_SENTINEL if the
// player escaped. Callers must ensure itemCt > 0 first. Shared by inspect/drop/expunge/
// equip so the picker UI lives in one place. (The 'U' use command filters to Food and
// keeps its own loop.)
int promptItemIndex(PC *pc, const char *prompt, bool equippableOnly)
{
    // b526 (owner round-41: "make the equip/drop/expunge menus list one item per row"): the old
    // comma-run printed every item on one line that wrapped mid-word clear across the terminal.
    // Lay the prompt on its own row and each item on the row below it, indexed by its real pack
    // slot (food is hidden while equippableOnly, so the numbers can skip -- the number is what you
    // type).
    // b777 (owner round-71 #6: "the drop and equip menus still cover part of the map"): b526's
    // fallback for a list that won't fit was to grow the box UP from the terminal bottom, and with a
    // full ten-slot pack it always didn't fit -- eleven rows into the six the feed area has -- so
    // the picker ate five rows of board every single time. It never grows up now. It goes WIDE: as
    // many columns as it takes to fit the pack under MESSAGE_ROW, which for a full pack on the
    // minimum terminal is two. The board stays.
    int idxs[INVENTORY_CAP], shown = 0;
    for (int i = 0; i < pc->itemCt && shown < INVENTORY_CAP; i++)
    {
        if (equippableOnly && pc->inventory[i].type == Food) { continue; } // food can't be equipped
        idxs[shown++] = i;
    }
    int maxy, maxx;
    getmaxyx(stdscr, maxy, maxx);
    int listRows = max(1, maxy - (MESSAGE_ROW + 1));
    int nCols = max(1, (shown + listRows - 1) / listRows);
    int perCol = max(1, (shown + nCols - 1) / nCols);
    int colW = max(14, min(maxx / nCols, 40));
    move(MESSAGE_ROW, 0);
    clrtobot();
    mvprintw(MESSAGE_ROW, 0, "%s (input a number 0-9)", prompt);
    for (int k = 0; k < shown; k++)
    {
        int rr = MESSAGE_ROW + 1 + (k % perCol), cc = (k / perCol) * colW;
        if (rr >= maxy || cc + 5 >= maxx) { continue; }
        mvprintw(rr, cc, "%d: %.*s", idxs[k], max(1, colW - 4),
                 cleanName(pc->inventory[idxs[k]].name).c_str());
    }
    refresh();
    int index;
    for (;;)
    {
        index = charToInt(gameGetch());
        if (index == ESC_SENTINEL)
            break;
        bool valid = index >= 0 && index < pc->itemCt && !(equippableOnly && pc->inventory[index].type == Food); // reject the hidden food slots too
        if (valid)
            break;
        // The complaint rides the PROMPT's row rather than a row of its own: there is no spare row
        // under a full pack, and the prompt is the thing being re-asked anyway.
        move(MESSAGE_ROW, 0);
        clrtoeol();
        mvprintw(MESSAGE_ROW, 0, "index %d is invalid -- %s (0-9, 'q' cancels)", index, prompt);
        refresh();
    }
    move(MESSAGE_ROW, 0);
    clrtobot();
    return index;
}

// Adds a picked-up Ammo item to the player's shared ammo pool: rolls its quantity
// (floored at 1), classifies it, and credits both the per-type stash and the total.
// Returns the rounds added; *outType receives the AMMO_* index for the caller's message.
int addAmmo(PC *pc, const Item &it, int *outType)
{
    int qty = it.special.roll();
    if (qty < 1)
        qty = 1;
    int at = ammoTypeOf(it);
    pc->ammoByType[at] += qty;
    pc->ammo += qty;
    if (outType)
        *outType = at;
    return qty;
}

// b351: the Chug Jug's channel START, factored out of useFoodItem so the tablecloth's pantry
// (clothPantry, where the jug now lives) can pour the same drink. The share prompt, the shiny
// pour, the first CHUG! and the channel arming all live here; the jug itself stays banked/packed
// until the completion in runGame drains it.
bool chugBeginChannel(Dungeon *d)
{
    PC *pc = d->player;
    // b327 (owner): the worn tablecloth asks for its share before the first gulp. A
    // yes pours half the jug over it -- one fewer CHUG! turn, HALF the completion's
    // healing and stat effects (chugShared), and the cloth turns SHINY for good
    // (richer feed, doubled powers -- see clothShiny/capeAmp). A no just chugs.
    if (playerHasEquipped(*pc, "Kirby's Tablecloth") && !pc->clothShiny)
    {
        move(MESSAGE_ROW, 0);
        clrtobot();
        printw("It droops a little, sad to relinquish the Chug Jug. Give it some of the juice? (y/n)");
        refresh();
        int k = gameGetch();
        move(MESSAGE_ROW, 0);
        clrtobot();
        if (isYesKey(k))
        {
            pc->clothShiny = true;
            pc->chugShared = true;
            playSound(SFX_POTION); // b779: juice poured is juice drunk (by the cloth)
            setMessageColor(COLOR_MAGENTA, "You proffer the tablecloth some of the juice - it excitedly bobs up and down, and you pour half of the Chug Jug on it. The tablecloth looks shinier now, and more energetic.");
            messageWaitMore();
            debugLogEvent("USE Chug Jug: half poured on the cloth (SHINY)");
        }
    }
    pc->chugging = CHUG_JUG_TURNS - 1 - (pc->chugShared ? 1 : 0);
    playSound(SFX_POTION); // b779: the jug is the game's biggest drink
    setMessageColor(COLOR_GREEN, "CHUG!");
    debugLogEvent("USE Chug Jug: begin %d-turn chug%s", CHUG_JUG_TURNS - (pc->chugShared ? 1 : 0),
                  pc->chugShared ? " (shared)" : "");
    messageWaitMore();
    return true; // turn consumed; effect applied only when the channel completes
}

// b496 (owner round-37): SUPER-EVIL SOUP floor hazard. sloshEvilField lays a 2x2 corrosive patch
// (eating through rock), addEvilField adds/refreshes one tile, tickEvilFields burns everything
// standing in a patch once a turn and counts each tile down. All state is the Dungeon's transient
// evilField* arrays (unsaved -> no save break). Render reads the arrays directly (green tiles).
void addEvilField(Dungeon *d, int r, int c)
{
    for (int i = 0; i < d->evilFieldCt; i++)
        if (d->evilFieldR[i] == r && d->evilFieldC[i] == c) { d->evilFieldTurns[i] = EVIL_FIELD_TURNS; return; }
    if (d->evilFieldCt >= EVIL_FIELD_MAX) return; // no room to track more -- drop the overflow tile
    d->evilFieldR[d->evilFieldCt] = r; d->evilFieldC[d->evilFieldCt] = c;
    d->evilFieldTurns[d->evilFieldCt] = EVIL_FIELD_TURNS; d->evilFieldCt++;
}
void sloshEvilField(Dungeon *d, int r, int c)
{
    bool corroded = false;
    for (int dr = 0; dr <= 1; dr++)
        for (int dc = 0; dc <= 1; dc++)
        {
            int rr = r + dr, cc = c + dc;
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
            if (d->map[rr][cc].hardness >= BORDER_HARDNESS) continue;          // never the outer wall
            if (d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>') continue; // never a stair
            if (d->map[rr][cc].hardness != 0) { d->map[rr][cc].hardness = 0; d->map[rr][cc].type = '#'; corroded = true; } // rock -> floor
            addEvilField(d, rr, cc);
        }
    if (corroded) updateVisible(d);
    playSound(SFX_HURT);
    drawDungeon(*d, 1);
    sameTurnGate();
    if (corroded)
        setMessageColor(COLOR_GREEN, "You slosh the super-evil soup across the ground -- The super evil soup melts the rock to nothing!");
    else
        setMessageColor(COLOR_GREEN, "You slosh the super-evil soup across the ground -- it hisses and eats at the stone, a rancid green pool.");
    debugLogEvent("EVIL SOUP sloshed a 2x2 field at (%d,%d)%s", r, c, corroded ? " (corroded rock)" : "");
}
void tickEvilFields(Dungeon *d)
{
    if (d->evilFieldCt <= 0) return;
    for (int i = 0; i < d->evilFieldCt;)
    {
        int r = d->evilFieldR[i], c = d->evilFieldC[i];
        Entity *e = (r >= 1 && r <= MAX_USE_ROW && c >= 1 && c <= MAX_USE_COL) ? d->map[r][c].entity : NULL;
        if (e == (Entity *)d->player)
        {
            d->player->HP -= EVIL_FIELD_DMG;
            flagDamageFlash(d->player);
            setMessagePassive("[the super-evil soup sears your feet -%d]", EVIL_FIELD_DMG);
            if (d->player->HP <= 0)
            {
                playSound(SFX_DEATH);
                playerDeath(*d, "You stood in your own super-evil soup until it dissolved you.");
                endwin();
                exit(0);
            }
        }
        else if (e && !((Monster *)e)->dead && !((Monster *)e)->friendly
                 && !championGlances(d, (Monster *)e, EVIL_FIELD_DMG, "the evil soup", false)) // b839: silent tick
        {
            Monster *m = (Monster *)e;
            m->HP -= EVIL_FIELD_DMG;
            flagDamageFlash(m);
            m->aware = true;
            if (m->HP <= 0) { monsterKillsMonster(d, m); } // no player bounty -- the floor did it
        }
        if (--d->evilFieldTurns[i] <= 0)
        { // expired: swap-remove
            d->evilFieldR[i] = d->evilFieldR[d->evilFieldCt - 1];
            d->evilFieldC[i] = d->evilFieldC[d->evilFieldCt - 1];
            d->evilFieldTurns[i] = d->evilFieldTurns[d->evilFieldCt - 1];
            d->evilFieldCt--;
        }
        else i++;
    }
}

// b645 (owner round-53): the Samyang Buldak's SPILLED RAMEN. Every blow the player lands on
// the pot has BULDAK_SPILL_PCT% chance to slop it over: a 2x2 patch of broth on the floor at
// its feet, laid out with the super-evil soup's geometry but NOT its corrosion -- noodles
// pool, they don't eat stone. The player who stands in it cooks for RAMEN_FIELD_PLAYER_DMG a
// turn; the Buldak that stands in it EATS, RAMEN_FIELD_BULDAK_HEAL a turn (never past the HP
// it spawned with). Transient Dungeon state, like the soup fields -- no save break.
void addRamenField(Dungeon *d, int r, int c)
{
    for (int i = 0; i < d->ramenFieldCt; i++)
    {
        if (d->ramenFieldR[i] == r && d->ramenFieldC[i] == c)
        {
            d->ramenFieldTurns[i] = RAMEN_FIELD_TURNS; // a fresh spill refreshes the puddle
            return;
        }
    }
    if (d->ramenFieldCt >= RAMEN_FIELD_MAX)
    {
        return; // no room to track more -- drop the overflow tile
    }
    d->ramenFieldR[d->ramenFieldCt] = r;
    d->ramenFieldC[d->ramenFieldCt] = c;
    d->ramenFieldTurns[d->ramenFieldCt] = RAMEN_FIELD_TURNS;
    d->ramenFieldCt++;
}
void spillRamenField(Dungeon *d, int r, int c)
{
    // Anchor the 2x2 so it covers (r,c) and leans toward the player -- the spill lands
    // between the two of you, which is the whole point of it.
    int ar = r, ac = c;
    if (d->player->row < r) { ar = r - 1; }
    if (d->player->col < c) { ac = c - 1; }
    int laid = 0;
    for (int dr = 0; dr <= 1; dr++)
    {
        for (int dc = 0; dc <= 1; dc++)
        {
            int rr = ar + dr, cc = ac + dc;
            if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) { continue; }
            if (d->map[rr][cc].hardness != 0) { continue; }               // broth pools on FLOOR only
            if (d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>') { continue; }
            addRamenField(d, rr, cc);
            laid++;
        }
    }
    if (laid <= 0)
    {
        return; // nowhere for it to go (all rock): the slop simply doesn't take
    }
    playSound(SFX_HURT);
    drawDungeon(*d, 1);
    sameTurnGate();
    setMessageColor(COLOR_RED, "your blow slops the pot -- scalding ramen spreads across the floor!");
    debugLogEvent("BULDAK spilled a %d-tile ramen field at (%d,%d)", laid, ar, ac);
}
void tickRamenFields(Dungeon *d)
{
    if (d->ramenFieldCt <= 0)
    {
        return;
    }
    for (int i = 0; i < d->ramenFieldCt;)
    {
        int r = d->ramenFieldR[i], c = d->ramenFieldC[i];
        Entity *e = (r >= 1 && r <= MAX_USE_ROW && c >= 1 && c <= MAX_USE_COL) ? d->map[r][c].entity : NULL;
        if (e == (Entity *)d->player)
        {
            d->player->HP -= RAMEN_FIELD_PLAYER_DMG;
            flagDamageFlash(d->player);
            setMessagePassive("[the spilled ramen scalds your feet -%d]", RAMEN_FIELD_PLAYER_DMG);
            if (d->player->HP <= 0)
            {
                playSound(SFX_DEATH);
                playerDeath(*d, "You were boiled alive in a puddle of 2x-spice ramen.");
                endwin();
                exit(0);
            }
        }
        else if (e && !((Monster *)e)->dead && ((Monster *)e)->artifactKind == AK_BULDAK)
        {
            Monster *m = (Monster *)e;
            int cap = m->spawnHP > 0 ? m->spawnHP : m->HP;
            if (m->HP < cap)
            {
                m->HP = min(cap, m->HP + RAMEN_FIELD_BULDAK_HEAL);
                if (d->player->visible[r][c].hardness == LIT_HARDNESS)
                {
                    setMessagePassive("[the Buldak slurps its own spill back up +%d (%d HP)]",
                                      RAMEN_FIELD_BULDAK_HEAL, m->HP);
                }
                debugLogEvent("BULDAK fed on its ramen field: +%d -> %d HP", RAMEN_FIELD_BULDAK_HEAL, m->HP);
            }
        }
        if (--d->ramenFieldTurns[i] <= 0)
        { // expired: swap-remove
            d->ramenFieldR[i] = d->ramenFieldR[d->ramenFieldCt - 1];
            d->ramenFieldC[i] = d->ramenFieldC[d->ramenFieldCt - 1];
            d->ramenFieldTurns[i] = d->ramenFieldTurns[d->ramenFieldCt - 1];
            d->ramenFieldCt--;
        }
        else
        {
            i++;
        }
    }
}

// ---- b645 (owner round-53): Meta Knight's BULLET HELL --------------------------------
// The knives are not entities and hold no place in the event queue: each carries a
// precomputed Bresenham lane and advances one tile every MK_KNIFE_STEP_MS of WALL CLOCK.
// tickMetaKnives is driven from the input-idle tick (so they fly while the player thinks),
// from the player's turn postlude, and from mkVolley's own watch-the-volley-leave beat.
bool metaKnivesFlying(const Dungeon *d)
{
    return d && d->mkKnifeCt > 0;
}

// b647 (owner round-53): a knife's wall-clock pace. The jar of sand cannot STOP Meta Knight
// (b646 -- guardians only wade), but it drags his steel: while the freeze burns, every knife
// in the air and every knife thrown flies at MK_JAR_SLOW_PCT% speed.
// b691 (owner round-57): "have the eruptions and blades speed up over the course of the barrage."
// One scale, read by everything of his that runs on the wall clock -- knife flight, eruption
// fuses, and the cadence both leave on -- so the phase ACCELERATES as a whole instead of one
// part of it drifting out of time with the rest. Dungeon::mkRampPct climbs 0..100 across the
// barrage's own clock (mkHellTick keeps it) and shortens every interval by up to
// MK_PACE_RAMP_PCT. The ramp is HELD when the phase closes, so the last volley's steel finishes
// its flight at the speed it was thrown; the next open resets it.
long mkPaceScaleMs(const Dungeon *d, long baseMs)
{
    int ramp = d ? clamp(d->mkRampPct, 0, 100) : 0;
    long ms = baseMs * (100 - MK_PACE_RAMP_PCT * ramp / 100) / 100;
    return max(1L, ms);
}

long mkKnifeStepMs(const Dungeon *d)
{
    long ms = mkPaceScaleMs(d, MK_KNIFE_STEP_MS);
    if (d && d->player && d->player->frozenHeartTurns > 0)
    {
        ms = ms * 100 / MK_JAR_SLOW_PCT;
    }
    return ms;
}

// b647: is the barrage open? It is a real-time window, not a monster stance.
bool mkHellOpen(const Dungeon *d)
{
    return d && d->mkHellUntilMs > 0;
}

// b647: while anything of Meta Knight's is running on the wall clock -- knives in the air OR
// the barrage's own volley cadence -- the input loop must keep waking to drive it.
bool mkRealtimeRunning(const Dungeon *d)
{
    return metaKnivesFlying(d) || mkHellOpen(d)
           || (d && (d->mkHellFreezePending || d->mkEruptCt > 0));
}

// The floor's Meta Knight, if he still stands.
static Monster *findMetaKnight(Dungeon *d)
{
    for (int i = 0; i < d->numMons; i++)
    {
        if (!d->monsters[i].dead && d->monsters[i].artifactKind == AK_METAKNIGHT)
        {
            return &d->monsters[i];
        }
    }
    return NULL;
}

// ---- b663 (owner round-54): THE ARENA ------------------------------------------------
// The room Meta Knight holds has edges now (Dungeon::mkArena*, set when he is placed). Two
// things hang off them, and both wait until the player has actually walked in:
//   * the whole arena LIGHTS, permanently -- there is no dark corner of his room to read a
//     lane from, and it stays lit after he falls (updateVisible paints it);
//   * the arena SEALS -- a step for the corridor is answered by the cape, which puts the
//     player back on open floor inside. That one ends with him: a dead Meta Knight has no
//     cape to throw, and the floor must stay finishable.
bool mkArenaHolds(const Dungeon *d, int r, int c)
{
    return d && mkArenaHoldsAt(*d, r, c);
}

// b664 (owner round-54): THE ENTRANCE. Meta Knight was never on the floor -- he arrives, on the
// step that carries the player into his arena, and the fight opens on him rather than on a shape
// that had been standing in the dark all along. Three beats, each held for a keypress (nothing is
// moving yet, so a gate here costs the player nothing), with his glyph blinking on the middle one
// so the eye finds him before the first blow.
static void mkEntranceCutscene(Dungeon *d, Monster *mk)
{
    msgCoalescePause(); // scripted theater: these lines are read one at a time, never stacked
    setMessageColor(COLOR_MAGENTA,
                    "Torches gutter alight around the whole room at once -- and every one of them is behind you.");
    messageWaitMore();
    setMessageColor(COLOR_MAGENTA,
                    "A scrap of the dark at the far wall detaches itself, unfolds a cape, and drops to the floor without a sound.");
    for (int blink = 0; blink < 3; blink++)
    {
        drawDungeon(*d, 1);
        napms(110);
        if (d->player->visible[mk->row][mk->col].hardness == LIT_HARDNESS)
        {
            attron(COLOR_PAIR(COLOR_MAGENTA) | A_BOLD);
            mvaddch(mk->row, mk->col, mk->symbol);
            attroff(COLOR_PAIR(COLOR_MAGENTA) | A_BOLD);
            refresh();
            napms(150);
        }
    }
    drawDungeon(*d, 1);
    messageWaitMore();
    setMessageColor(COLOR_MAGENTA,
                    "Meta Knight raises Galaxia and levels it at you. \"You have come far enough. Draw your weapon -- I will not strike an unready foe.\"");
    messageWaitMore();
    msgCoalesceResume();
    mk->guardHintShown = false;
    announceGuardianNow(*d, *mk); // the fearsome banner is the entrance's last beat
    debugLogEvent("GUARD Meta Knight ENTRANCE played at (%d,%d)", mk->row, mk->col);
}

// Once per player action: the first step inside is what lights the room, arms the seal, and --
// b664 -- puts Meta Knight on the floor at last.
void mkArenaCheckEntered(Dungeon *d)
{
    if (!d || !d->player || d->mkArenaEntered || d->mkArenaR0 < 0)
    {
        return;
    }
    if (!mkArenaHolds(d, d->player->row, d->player->col))
    {
        return;
    }
    Monster *mk = findMetaKnight(d); // read BEFORE the flag flips: this is what was held off-stage
    d->mkArenaEntered = true;
    updateVisible(d);
    drawDungeon(*d, 1);
    debugLogEvent("GUARD Meta Knight arena ENTERED at (%d,%d) -- lit for good",
                  d->player->row, d->player->col);
    if (mk)
    {
        playSound(SFX_NOTICE);
        mkEntranceCutscene(d, mk);
    }
}

// The cape's answer to a step out of the arena. Returns true if the player was thrown back
// (and has been moved); false leaves the step alone.
bool mkArenaCapeYouBack(Dungeon *d, int destR, int destC)
{
    if (!d || !d->player || !d->mkArenaEntered || d->mkArenaR0 < 0)
    {
        return false;
    }
    if (!mkArenaHolds(d, d->player->row, d->player->col) || mkArenaHolds(d, destR, destC))
    {
        return false; // already outside, or still headed somewhere inside: no business here
    }
    // b688 (owner round-57): "corridor blocking fires when the player is not stepping on a
    // corridor." The seal was measured against the arena RECTANGLE alone, and every tile just
    // outside a room's rectangle is its WALL -- so bumping the rim of his own room read as a
    // break for the door, and the cape answered a step that was never going anywhere. The seal
    // fires only on a step that would actually LEAVE: real walkable floor, and nobody standing
    // on it (a blow at a body in the doorway is a blow, not an exit). A wall bump falls through
    // to the ordinary no-op -- or, with a miner's pick in hand, to the swing it always was.
    if (!nonTunnelingLocValid(destR, destC, *d) || d->map[destR][destC].entity)
    {
        return false;
    }
    Monster *mk = findMetaKnight(d);
    if (!mk)
    {
        return false; // he is dead; the room is just a lit room now
    }
    // Any open arena tile that isn't the one being left and isn't already occupied (his own
    // tile carries him as an entity, so he is excluded by the same test).
    int tr = -1, tc = -1, seen = 0;
    for (int r = d->mkArenaR0; r <= d->mkArenaR1; r++)
    {
        for (int c = d->mkArenaC0; c <= d->mkArenaC1; c++)
        {
            if (d->map[r][c].hardness != 0 || d->map[r][c].entity)
            {
                continue;
            }
            if (generateValue(0, seen++) == 0) // reservoir pick: every open tile equally likely
            {
                tr = r;
                tc = c;
            }
        }
    }
    playSound(SFX_DAZZLE);
    sameTurnGate();
    setMessageColor(COLOR_MAGENTA,
                    "As you make for the corridor, a dark silhouette flits across your vision and the world suddenly turns upside down -- Meta Knight used his cape to teleport you!");
    if (tr >= 0)
    {
        int fromR = d->player->row, fromC = d->player->col;
        d->map[fromR][fromC].entity = NULL;
        d->player->row = tr;
        d->player->col = tc;
        d->map[tr][tc].entity = d->player;
        d->player->prevRow = -1; // nothing walked here: Pikachu has no wake to heel into
        d->player->prevCol = -1;
        spikePlayerMoved(d, fromR, fromC);
        updateVisible(d);
        drawDungeon(*d, 1);
        debugLogEvent("GUARD Meta Knight caped the player back into the arena: (%d,%d) -> (%d,%d)",
                      fromR, fromC, tr, tc);
    }
    else
    { // a wall-to-wall press of bodies: the step is still refused, he just has nowhere to put you
        debugLogEvent("GUARD Meta Knight arena has no open tile -- the step is refused in place");
    }
    return true;
}

// b672 (owner round-55): while the duel is on, the rest of the floor HOLDS ITS BREATH. Every
// monster standing outside the arena stops -- no step, no wander, no assassin's dash -- and stops
// silently: no message, no cue, nothing to read. The player is sealed in a room with a boss whose
// whole pressure runs on the wall clock, and a razorfiend arriving through the door mid-barrage is
// not difficulty, it is a second game played at the same time. It ends when he does.
// (Anything already INSIDE the arena keeps its turn: that is the fight.)
bool mkDuelHoldsMonster(const Dungeon *d, const Monster *m)
{
    if (!d || !m || d->mkArenaR0 < 0 || !d->mkArenaEntered)
    {
        return false;
    }
    if (m->artifactKind == AK_METAKNIGHT || m->dead)
    {
        return false;
    }
    if (m->friendly)
    {
        return false; // b673: the hold answers INTERFERENCE. Partner Pikachu heels a tile behind
                      // the player, so on the step that seals the arena he is very often still in
                      // the corridor -- freezing him there would strand the ally for the whole
                      // duel and, since the seal only lifts with Meta Knight, for good if the
                      // player then took the stairs. Henrick reads friendly too and never moves.
    }
    if (mkArenaHoldsAt(*d, m->row, m->col))
    {
        return false;
    }
    return findMetaKnight((Dungeon *)d) != NULL; // the hold is his; it lifts when he falls
}

// b667 (owner round-54): may the cape put him down on (r,c)? Once a floor has an arena, the
// answer outside it is no -- the whole point of holding him off-stage (b664) was to keep the duel
// inside the room the seal is measured against, and a cape chasing a player standing in the
// doorway could undo that in one turn. On a floor with no arena (he was never placed) nothing is
// restricted. Note the STANDOFF picker enforces this itself by only scanning the arena.
bool mkCapeMayLand(const Dungeon &d, int r, int c)
{
    return d.mkArenaR0 < 0 || mkArenaHolds(&d, r, c);
}

// b665 (owner round-54): where a cape thrown WHILE THE BARRAGE RUNS may land. Knives at point
// blank cannot be dodged -- dodging one is a matter of not standing in its lane, and there is no
// lane inside arm's reach -- and a landing next to the player turns the phase back into the melee
// trade it exists to interrupt. So the tile must be at least MK_HELL_MIN_DIST away, inside the
// arena when there is one, open, and on a clear line so he still has something to throw down.
// Ties are broken toward MK_BULLET_DIST, his opening range. False = the room offers nothing and
// the caller leaves him standing where he is.
bool mkStandoffTile(Dungeon *d, const Monster *mk, int *outR, int *outC)
{
    int r0 = d->mkArenaR0 >= 0 ? d->mkArenaR0 : 1;
    int r1 = d->mkArenaR0 >= 0 ? d->mkArenaR1 : MAX_USE_ROW;
    int c0 = d->mkArenaR0 >= 0 ? d->mkArenaC0 : 1;
    int c1 = d->mkArenaR0 >= 0 ? d->mkArenaC1 : MAX_USE_COL;
    int bestGap = -1, seen = 0, tr = -1, tc = -1;
    for (int r = r0; r <= r1; r++)
    {
        for (int c = c0; c <= c1; c++)
        {
            if (d->map[r][c].hardness != 0)
            {
                continue;
            }
            if (d->map[r][c].entity && d->map[r][c].entity != (Entity *)mk)
            {
                continue;
            }
            int dist = max(abs(r - d->player->row), abs(c - d->player->col));
            if (dist < MK_HELL_MIN_DIST)
            {
                continue;
            }
            if (!clearLineOfSight(*d, d->player->row, d->player->col, r, c))
            {
                continue; // no lane to throw down is no use to him
            }
            int gap = abs(dist - MK_BULLET_DIST);
            if (bestGap < 0 || gap < bestGap)
            {
                bestGap = gap;
                seen = 1;
                tr = r;
                tc = c;
            }
            else if (gap == bestGap && generateValue(0, seen++) == 0)
            {
                tr = r; // reservoir pick among the equally-good tiles
                tc = c;
            }
        }
    }
    if (tr < 0)
    {
        return false;
    }
    *outR = tr;
    *outC = tc;
    return true;
}

// b693 (owner round-57): "Meta Knight teleports away from ALL arrow shots." Not a dodge roll --
// a refusal. The cape is his answer to a lane, and an arrow is nothing but a lane; a boss whose
// whole identity is "you cannot pin me down" has no business being plinked from across his own
// room while he waits. The call site fires this AFTER the shaft's flight animation has walked
// right up to his tile, so what the player watches is the arrow arriving and the cape opening
// on the last beat -- not a shape that had already gone before the shot left the string.
// He lands on a standoff tile (open, in the arena, with a lane back to the player), so slipping
// a shot always OPENS the range rather than closing it. Returns false if there is nowhere to go,
// and then the shot resolves as an ordinary one -- boxed in, he takes it.
bool mkSlipArrow(Dungeon *d, Monster *mk)
{
    if (!d || !mk || mk->dead || mk->artifactKind != AK_METAKNIGHT)
    {
        return false;
    }
    int tr = -1, tc = -1;
    if (!mkStandoffTile(d, mk, &tr, &tc) || (tr == mk->row && tc == mk->col))
    {
        return false;
    }
    d->map[mk->row][mk->col].entity = NULL;
    mk->row = tr;
    mk->col = tc;
    d->map[tr][tc].entity = mk;
    playSound(SFX_SNEAK);
    updateVisible(d);
    drawDungeon(*d, 1);
    sameTurnGate();
    setMessageColor(COLOR_MAGENTA,
                    "the shaft is a hand's breadth from him and the cape SNAPS shut -- Meta Knight is across the room, and your arrow buries itself in nothing.");
    debugLogEvent("GUARD Meta Knight slipped an arrow to (%d,%d), dist %d", tr, tc,
                  max(abs(tr - d->player->row), abs(tc - d->player->col)));
    spikeMonsterEntered(d, mk);
    return true;
}

// Lay one knife's lane: Bresenham from (fromR,fromC) toward (toR,toC), continued past the
// target along the same slope out to MK_KNIFE_RANGE tiles. `delayMs` staggers the launch
// (the drill rush's stream). The origin tile itself is not part of the lane.
static bool mkThrowKnife(Dungeon *d, int fromR, int fromC, int toR, int toC, long delayMs)
{
    if (d->mkKnifeCt >= MK_KNIFE_MAX)
    {
        return false; // the air is full -- drop the extra knife rather than overrun the arrays
    }
    if (toR == fromR && toC == fromC)
    {
        return false;
    }
    int k = d->mkKnifeCt;
    int len = 0;
    // Step along the ray in floating-point increments normalized to the longer axis, which
    // is exactly the lane the ranged cursor draws (b627) -- one tile per step, no gaps.
    double dr = toR - fromR, dc = toC - fromC;
    double span = max(fabs(dr), fabs(dc));
    double sr = dr / span, sc = dc / span;
    double curR = fromR, curC = fromC;
    for (int step = 1; step <= MK_KNIFE_RANGE; step++)
    {
        curR += sr;
        curC += sc;
        int rr = (int)(curR + (curR < 0 ? -0.5 : 0.5)), cc = (int)(curC + (curC < 0 ? -0.5 : 0.5));
        if (rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
        {
            break;
        }
        if (d->map[rr][cc].hardness != 0)
        {
            break; // the lane stops at the first wall: a knife buries itself there
        }
        if (len > 0 && d->mkKnifePathR[k][len - 1] == rr && d->mkKnifePathC[k][len - 1] == cc)
        {
            continue;
        }
        d->mkKnifePathR[k][len] = rr;
        d->mkKnifePathC[k][len] = cc;
        len++;
    }
    if (len <= 0)
    {
        return false; // flush against a wall in that direction -- nothing to throw into
    }
    d->mkKnifeLen[k] = len;
    d->mkKnifeStep[k] = -1; // not yet on the map; the first tick puts it on tile 0
    d->mkKnifeNextMs[k] = nowMs() + delayMs;
    d->mkKnifeCt++;
    return true;
}

// Remove knife k (swap-remove; the caller must not advance its index past it).
static void mkDropKnife(Dungeon *d, int k)
{
    int last = d->mkKnifeCt - 1;
    if (k != last)
    {
        for (int i = 0; i < d->mkKnifeLen[last]; i++)
        {
            d->mkKnifePathR[k][i] = d->mkKnifePathR[last][i];
            d->mkKnifePathC[k][i] = d->mkKnifePathC[last][i];
        }
        d->mkKnifeLen[k] = d->mkKnifeLen[last];
        d->mkKnifeStep[k] = d->mkKnifeStep[last];
        d->mkKnifeNextMs[k] = d->mkKnifeNextMs[last];
    }
    d->mkKnifeCt--;
}

// One knife has reached the player's tile.
// b662 (owner round-54): a knife in the air is NOT an attack roll. It cannot be dodged and it
// cannot be armored against -- the only answer is not to be standing where it is going, which
// is the whole game of a bullet hell. So: no evasion read, no defense mitigation, MK_KNIFE_DMG_PCT%
// of his raw damage die straight off the player's HP. Returns nothing -- death ends the run here,
// the way the soup field's does (this runs outside the turn loop, so it cannot return into it).
static void mkKnifeStrikesPlayer(Dungeon *d)
{
    PC *pc = d->player;
    Monster *mk = NULL;
    for (int i = 0; i < d->numMons; i++)
    {
        if (!d->monsters[i].dead && d->monsters[i].artifactKind == AK_METAKNIGHT)
        {
            mk = &d->monsters[i];
            break;
        }
    }
    int dmg = 1;
    if (mk)
    {
        dmg = max(1, mk->damage.roll() * MK_KNIFE_DMG_PCT / 100);
    }
    pc->HP -= dmg;
    flagDamageFlash(pc);
    coTrackDamage(d, dmg);
    playSound(SFX_HIT);
    setMessagePassive("[a thrown knife bites clean through your guard -%d (%d/%d HP)]",
                      dmg, max(pc->HP, 0), pc->maxHP);
    debugLogEvent("GUARD Meta Knight knife hit %d -> %d/%d HP", dmg, pc->HP, pc->maxHP);
    if (pc->HP <= 0)
    {
        playSound(SFX_DEATH);
        playerDeath(*d, "Meta Knight's knives cut you out of the air.");
        endwin();
        exit(0);
    }
    maybeLowHpAlarm(pc);
}

void tickMetaKnives(Dungeon *d)
{
    if (!d || d->mkKnifeCt <= 0 || !d->player)
    {
        return;
    }
    long now = nowMs();
    bool moved = false;
    for (int k = 0; k < d->mkKnifeCt;)
    {
        bool gone = false;
        // A knife may owe several tiles if the player sat on a menu -- walk the whole debt,
        // so flight speed is real time, not frames drawn.
        while (!gone && now >= d->mkKnifeNextMs[k])
        {
            int next = d->mkKnifeStep[k] + 1;
            if (next >= d->mkKnifeLen[k])
            {
                gone = true; // spent its range
                break;
            }
            d->mkKnifeStep[k] = next;
            d->mkKnifeNextMs[k] += mkKnifeStepMs(d);
            moved = true;
            int r = d->mkKnifePathR[k][next], c = d->mkKnifePathC[k][next];
            if (r == d->player->row && c == d->player->col)
            {
                mkKnifeStrikesPlayer(d);
                gone = true;
            }
        }
        if (gone)
        {
            mkDropKnife(d, k);
        }
        else
        {
            k++;
        }
    }
    if (moved)
    {
        drawDungeon(*d, 1);
    }
}

// ---- b671 (owner round-55): THE GROUND ERUPTION ---------------------------------------
// The 360-degree ring of sword beams is gone -- it was scenery: eight knives leaving on eight
// rays, of which at most one was ever a question for the player. What replaces it is a second
// kind of pressure that asks the opposite question. A knife says "not that lane"; an eruption
// says "not that tile", and it says so a full second in advance, twice, in red. Dodging steel
// is reading lanes; dodging the floor is reading ground -- and a duel that alternates the two
// is a duel where neither read carries the whole fight.
//
// Mechanically they mirror the knives exactly: not entities, no place in the queue, a stage and
// a wall clock each. Transient, so a save/load simply clears the floor.

// Is this tile already fusing?
static bool mkEruptMarked(const Dungeon *d, int r, int c)
{
    for (int i = 0; i < d->mkEruptCt; i++)
    {
        if (d->mkEruptR[i] == r && d->mkEruptC[i] == c)
        {
            return true;
        }
    }
    return false;
}

static void mkLightErupt(Dungeon *d, int r, int c)
{
    if (d->mkEruptCt >= MK_ERUPT_MAX)
    {
        return;
    }
    int k = d->mkEruptCt++;
    d->mkEruptR[k] = r;
    d->mkEruptC[k] = c;
    d->mkEruptStage[k] = 0;
    d->mkEruptNextMs[k] = nowMs() + mkPaceScaleMs(d, MK_ERUPT_FLASH_ON_MS); // b691
}

static void mkDropErupt(Dungeon *d, int k)
{
    int last = d->mkEruptCt - 1;
    if (k != last)
    {
        d->mkEruptR[k] = d->mkEruptR[last];
        d->mkEruptC[k] = d->mkEruptC[last];
        d->mkEruptStage[k] = d->mkEruptStage[last];
        d->mkEruptNextMs[k] = d->mkEruptNextMs[last];
    }
    d->mkEruptCt--;
}

// One WAVE. b703 (owner round-58 #8): the tiles are drawn from THE WHOLE ARENA, not from a ring
// around the player. The ring was aimed at where the player stood when the wave was picked, and
// since a movement key resolves the instant it is pressed while the fuse burns on the wall clock,
// a player circling at speed simply left the 5x5 before it went up -- the pattern was outrun, not
// answered. A wave now lights MK_ERUPT_ARENA_PCT of the room's open floor: there is no "away" to
// run to, so the question becomes which tiles are lit, which is a question footwork can answer
// honestly. (A floor with no arena rect -- there should be none, but the guard is cheap -- keeps
// the old ring, and both keep the tile underfoot at MK_ERUPT_ON_PLAYER_PCT, because standing
// still is the one answer the eruption exists to refuse.)
// The last thing the picker does is check that the player still has somewhere to step: if every
// tile around them came up marked, one mark is put out. A pattern with no out is not a pattern,
// it is a damage tick with extra steps -- and that guard matters far more now that a wave can
// take a quarter of the room.
static int mkEruptWave(Dungeon *d, Monster *mk)
{
    PC *pc = d->player;
    int room = MK_ERUPT_MAX - d->mkEruptCt;
    if (room <= 0)
    {
        return 0;
    }
    bool arena = d->mkArenaR0 >= 0;
    int r0 = arena ? d->mkArenaR0 : pc->row - MK_ERUPT_RADIUS;
    int r1 = arena ? d->mkArenaR1 : pc->row + MK_ERUPT_RADIUS;
    int c0 = arena ? d->mkArenaC0 : pc->col - MK_ERUPT_RADIUS;
    int c1 = arena ? d->mkArenaC1 : pc->col + MK_ERUPT_RADIUS;
    int cr[MK_ERUPT_MAX * 4];
    int cc[MK_ERUPT_MAX * 4];
    int ct = 0;
    int open = 0; // open arena floor, marked or not -- the share is taken of the ROOM, not of what is left
    for (int r = r0; r <= r1; r++)
    {
        for (int c = c0; c <= c1; c++)
        {
            if (r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL)
            {
                continue;
            }
            if (d->map[r][c].hardness != 0)
            {
                continue;
            }
            if (arena && !mkArenaHoldsAt(*d, r, c))
            {
                continue; // the floor he can raise is the floor he holds
            }
            open++;
            if (mkEruptMarked(d, r, c))
            {
                continue; // already fusing
            }
            if (mk && r == mk->row && c == mk->col)
            {
                continue; // he does not blow up his own footing
            }
            if (r == pc->row && c == pc->col)
            {
                continue; // handled on its own terms below
            }
            if (ct >= (int) (sizeof(cr) / sizeof(cr[0])))
            {
                continue;
            }
            cr[ct] = r;
            cc[ct] = c;
            ct++;
        }
    }
    int want = arena ? max(MK_ERUPT_PER_WAVE, open * MK_ERUPT_ARENA_PCT / 100) : MK_ERUPT_PER_WAVE;
    want = min(want, room);
    if (want <= 0)
    {
        return 0;
    }
    int lit = 0;
    if (d->map[pc->row][pc->col].hardness == 0 && !mkEruptMarked(d, pc->row, pc->col)
        && (d->mkArenaR0 < 0 || mkArenaHoldsAt(*d, pc->row, pc->col))
        && generateValue(0, 99) < MK_ERUPT_ON_PLAYER_PCT)
    {
        mkLightErupt(d, pc->row, pc->col);
        lit++;
    }
    for (int i = 0; i < ct && lit < want; i++) // partial Fisher-Yates over the candidates
    {
        int j = generateValue(i, ct - 1);
        int tr = cr[j], tc = cc[j];
        cr[j] = cr[i];
        cc[j] = cc[i];
        cr[i] = tr;
        cc[i] = tc;
        mkLightErupt(d, tr, tc);
        lit++;
    }
    // ...and leave a way off. An open, unmarked tile the player can reach in one step.
    bool anyOut = false;
    for (int r = pc->row - 1; r <= pc->row + 1 && !anyOut; r++)
    {
        for (int c = pc->col - 1; c <= pc->col + 1; c++)
        {
            if ((r == pc->row && c == pc->col) || r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL)
            {
                continue;
            }
            if (d->map[r][c].hardness != 0 || d->map[r][c].entity)
            {
                continue;
            }
            if (!mkEruptMarked(d, r, c))
            {
                anyOut = true;
                break;
            }
        }
    }
    if (!anyOut)
    {
        for (int k = 0; k < d->mkEruptCt; k++)
        {
            if (max(abs(d->mkEruptR[k] - pc->row), abs(d->mkEruptC[k] - pc->col)) == 1
                && !d->map[d->mkEruptR[k]][d->mkEruptC[k]].entity)
            {
                debugLogEvent("GUARD Meta Knight eruption wave left no out -- (%d,%d) put back out",
                              d->mkEruptR[k], d->mkEruptC[k]);
                mkDropErupt(d, k);
                break;
            }
        }
    }
    if (lit > 0)
    {
        playSound(SFX_DIG);
        setMessageColor(COLOR_RED,
                        "Meta Knight drives Galaxia into the floor -- the stone around you cracks and glows RED!");
        debugLogEvent("GUARD Meta Knight volley: ERUPTION (%d tiles)", lit);
    }
    return lit;
}

// One eruption has gone up under the player.
static void mkEruptStrikesPlayer(Dungeon *d, Monster *mk)
{
    PC *pc = d->player;
    int dmg = mk ? max(1, mk->damage.roll() * MK_ERUPT_DMG_PCT / 100) : 1;
    pc->HP -= dmg;
    flagDamageFlash(pc);
    coTrackDamage(d, dmg);
    playSound(SFX_HIT);
    setMessagePassive("[the floor ERUPTS beneath you -%d (%d/%d HP)]", dmg, max(pc->HP, 0), pc->maxHP);
    debugLogEvent("GUARD Meta Knight eruption hit %d -> %d/%d HP", dmg, pc->HP, pc->maxHP);
    if (pc->HP <= 0)
    {
        playSound(SFX_DEATH);
        playerDeath(*d, "Meta Knight brought the floor of his own hall down on you.");
        endwin();
        exit(0);
    }
    maybeLowHpAlarm(pc);
}

// The eruptions' wall clock, driven from metaKnightTick beside the knives.
void tickMetaErupts(Dungeon *d)
{
    if (!d || d->mkEruptCt <= 0 || !d->player)
    {
        return;
    }
    Monster *mk = findMetaKnight(d);
    long now = nowMs();
    bool moved = false;
    for (int k = 0; k < d->mkEruptCt;)
    {
        bool gone = false;
        while (!gone && now >= d->mkEruptNextMs[k])
        {
            int st = ++d->mkEruptStage[k];
            moved = true;
            if (st == 4)
            { // it goes up NOW -- and the only question it ever asked is who is standing here
                d->mkEruptNextMs[k] += MK_ERUPT_BOOM_MS; // (the blast's own frame time: not ramped)
                if (d->mkEruptR[k] == d->player->row && d->mkEruptC[k] == d->player->col)
                {
                    mkEruptStrikesPlayer(d, mk);
                }
            }
            else if (st > 4)
            {
                gone = true;
            }
            else
            {
                d->mkEruptNextMs[k] += mkPaceScaleMs(d, (st == 1 || st == 3) ? MK_ERUPT_FLASH_OFF_MS
                                                                            : MK_ERUPT_FLASH_ON_MS); // b691
            }
        }
        if (gone)
        {
            mkDropErupt(d, k);
        }
        else
        {
            k++;
        }
    }
    if (moved)
    {
        drawDungeon(*d, 1);
    }
}

// b669 (owner round-55): where a knife is actually AIMED. Every knife used to be thrown at the
// player's own tile, so the whole barrage was one question asked over and over -- are you still
// standing there? MK_SCATTER_PCT of them now go at the ground around the player instead, up to
// `spread` tiles off, which puts steel through the tiles a sidestep would have reached. The
// lane runs on past its aim point either way, so a scattered knife is still a knife the player
// may have to answer -- it just isn't one they can answer by having already moved.
static void mkAimPoint(Dungeon *d, int spread, int *outR, int *outC)
{
    PC *pc = d->player;
    *outR = pc->row;
    *outC = pc->col;
    // b703 (owner round-58 #8): LEAD the target. A knife thrown at a moving player's own tile is
    // dodged by continuing to move, and circling him was free for exactly that reason -- the aim
    // was always one step stale. MK_LEAD_PCT of knives are thrown MK_LEAD_TILES ahead down the
    // player's LAST step instead (prevRow/prevCol is the tile they just vacated), so a steady
    // circle carries them into the lane rather than out of it. Not all of them, deliberately: a
    // barrage that only ever leads is dodged by standing still, which is this same bug mirrored.
    // The lead is taken BEFORE the scatter below, which then wanders around the led point -- the
    // two stack into "steel through the ground you are about to be standing on".
    if (pc->prevRow >= 0 && pc->prevCol >= 0 && generateValue(0, 99) < MK_LEAD_PCT)
    {
        int dr = pc->row - pc->prevRow, dc = pc->col - pc->prevCol;
        if (dr != 0 || dc != 0)
        {
            int lr = clamp(pc->row + dr * MK_LEAD_TILES, 1, MAX_USE_ROW);
            int lc = clamp(pc->col + dc * MK_LEAD_TILES, 1, MAX_USE_COL);
            *outR = lr;
            *outC = lc;
        }
    }
    if (spread <= 0 || generateValue(0, 99) >= MK_SCATTER_PCT)
    {
        return;
    }
    // b703: the scatter wanders around whatever the aim point ALREADY is -- the player's tile
    // when the knife wasn't led, the tile ahead of them when it was. Basing it on pc->row/col
    // here would have thrown the lead away on the MK_SCATTER_PCT of knives that scatter.
    int baseR = *outR, baseC = *outC;
    for (int tries = 0; tries < 12; tries++)
    {
        int rr = baseR + generateValue(-spread, spread);
        int cc = baseC + generateValue(-spread, spread);
        if ((rr == baseR && cc == baseC) || rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL)
        {
            continue;
        }
        *outR = rr;
        *outC = cc;
        return;
    }
}

// One VOLLEY of KNIVES. Two patterns, drawn at random, both aimed reads: the FAN and the DRILL
// RUSH stream down a single lane. b671 (owner round-55): the 8-ray SWORD BEAM ring is DELETED --
// it looked like a boss pattern and behaved like none, since seven of its eight rays left down
// lanes the player was not standing in and the eighth was just a worse fan. Its slot in the
// duel went to the ground eruption. b647 (owner round-53): this NEVER blocks -- the old
// watch-the-volley-leave hold (and the keypress gates under it) is what made the whole phase
// feel like the game had slowed down. The knives are visible because they fly on their own
// clock; nothing has to stop for them to be seen.
void mkVolley(Dungeon *d, Monster *mk)
{
    PC *pc = d->player;
    int pattern = generateValue(0, 1);
    int thrown = 0;
    if (pattern == 0)
    { // THE FAN -- the aimed lane plus one to either side of the player
        int baseR = 0, baseC = 0;
        mkAimPoint(d, 1, &baseR, &baseC); // b669: the whole fan may sit a tile off true
        for (int i = 0; i < MK_FAN_KNIVES; i++)
        {
            int off = i - MK_FAN_KNIVES / 2;
            int tr = baseR, tc = baseC;
            if (abs(mk->row - pc->row) >= abs(mk->col - pc->col))
            {
                tc += off * 2; // he faces along the rows: spread across the columns
            }
            else
            {
                tr += off * 2;
            }
            thrown += mkThrowKnife(d, mk->row, mk->col, clamp(tr, 1, MAX_USE_ROW), clamp(tc, 1, MAX_USE_COL), 0) ? 1 : 0;
        }
        setMessageColor(COLOR_MAGENTA, "Meta Knight fans a spray of knives at you!");
        debugLogEvent("GUARD Meta Knight volley: FAN (%d knives)", MK_FAN_KNIVES);
    }
    else
    { // THE DRILL RUSH -- a stream down one lane, each knife a beat behind the last
        for (int i = 0; i < MK_DRILL_KNIVES; i++)
        {
            int tr = 0, tc = 0;
            mkAimPoint(d, MK_SCATTER_TILES, &tr, &tc); // b669: the stream wanders off true
            // b691: the launch stagger rides the ramp too, so the drill keeps b669's spacing
            // (one gap comfortably longer than a knife's step) at every speed the phase runs at.
            thrown += mkThrowKnife(d, mk->row, mk->col, tr, tc,
                                   (long) i * mkPaceScaleMs(d, MK_DRILL_GAP_MS))
                          ? 1
                          : 0;
        }
        setMessageColor(COLOR_MAGENTA, "Meta Knight drills a stream of knives straight down the lane!");
        debugLogEvent("GUARD Meta Knight volley: DRILL (%d knives)", MK_DRILL_KNIVES);
    }
    playSound(SFX_RANGED);
    d->mkHellKnivesLeft -= thrown; // b647: the phase's ammo, not a per-turn allowance
    drawDungeon(*d, 1);
}

// b647 (owner round-53): OPEN the barrage. From here it is the wall clock's business -- volleys
// leave on their own cadence whether the player moves or not, and nothing in the phase asks for
// a keypress (a "(press a key)" hold with knives in the air is a hold on the player's hands).
void mkOpenBulletHell(Dungeon *d)
{
    long now = nowMs();
    d->mkHellUntilMs = now + MK_HELL_MS;
    d->mkHellNextVolleyMs = now + MK_HELL_LEADIN_MS;
    d->mkHellKnivesLeft = MK_HELL_KNIVES;
    d->mkHellBeat = 0;
    d->mkRampPct = 0; // b691: every barrage opens at walking pace and winds up from there
    msgSetNoGate(true);
    // b671: guardState2 counts the barrages he has OPENED (it used to be a redundant is-it-open
    // flag -- mkHellOpen answers that off the wall clock). The count is what picks the beat:
    // knives, then the floor, then both. It rides an already-saved field, so no save break.
    Monster *mk = findMetaKnight(d);
    int beat = 1;
    if (mk)
    {
        mk->guardState2++;
        beat = ((mk->guardState2 - 1) % 3) + 1;
    }
    debugLogEvent("GUARD Meta Knight bullet hell OPEN (%d ms, %d knives) -- barrage %d, beat %d (%s)",
                  MK_HELL_MS, MK_HELL_KNIVES, mk ? mk->guardState2 : 0, beat,
                  beat == 1 ? "knives" : beat == 2 ? "eruptions" : "both");
}

// ...and CLOSE it: on the clock, on the ammo, or with his death. The tally of landed blows
// resets, so MK_HITS_TO_BULLET more of them open the next barrage -- the fight cycles between
// his blade and his knives instead of ending in one long rain.
void mkCloseBulletHell(Dungeon *d, const char *why)
{
    if (!mkHellOpen(d))
    {
        return;
    }
    // "time" / "out of knives" are the phase ending on its own terms; everything else is the
    // floor being taken out from under it (stairs, a load, his death) and stays quiet.
    bool spent = why && (strcmp(why, "time") == 0 || strcmp(why, "out of knives") == 0);
    d->mkHellUntilMs = 0;
    d->mkHellNextVolleyMs = 0;
    d->mkHellKnivesLeft = 0;
    Monster *mk = findMetaKnight(d);
    if (mk)
    {
        mk->guardState = 0;  // the next MK_HITS_TO_BULLET blows open it again
        // b671: guardState2 is the BARRAGE COUNT now and is never reset -- it is what carries
        // the duel from knives to the floor to both.
        // The phase ENDING is worth a line; the phase being torn down underneath the player
        // (stairs, a load, his death) is not -- those close it silently. Spoken while the gates
        // are still suppressed, so it doesn't hand the player a "(press a key)" for the pile of
        // knife reports behind it.
        // b689 (owner round-57): ...and the line has to match what the barrage actually WAS.
        // "His knives run dry" was spoken at the end of every phase including the one that
        // threw no knives at all -- beat 2 is the floor, and a floor does not run out of blades.
        if (spent)
        {
            int beat = ((max(1, mk->guardState2) - 1) % 3) + 1;
            setMessageColor(COLOR_MAGENTA,
                            beat == 2
                                ? "The tremors die out -- Meta Knight wrenches Galaxia up out of the stone and comes for you."
                                : beat == 3
                                      ? "The last knife clatters down, the floor goes still -- Meta Knight settles, blade up, and comes for you."
                                      : "Meta Knight's knives run dry -- he settles, blade up, and comes for you.");
        }
    }
    // b666 (owner round-54): HANDS OFF for a beat. Dodging a barrage means moving, and a player
    // moving fast is holding keys down -- the instant the knives stop, that momentum would spend
    // three or four real turns walking them somewhere they never chose to go. So a phase that
    // ends on its own terms owes MK_HELL_COOLDOWN_MS of frozen input.
    // b670 (owner round-55): but the phase stops THROWING before the air is clear, and the freeze
    // used to run the moment it did -- so the player's hands locked while the last four or five
    // knives were still crossing the room, which is the one moment they most need them. The beat
    // is now a DEBT (mkHellFreezePending), paid by mkPayHellFreeze once the last knife has landed.
    // Until then the player plays on and Meta Knight simply stands (mkPhaseBusy holds him).
    if (spent)
    {
        d->mkHellFreezePending = true;
        drawDungeon(*d, 1);
    }
    else
    { // the floor taken out from under the phase: nothing it lit is owed a detonation
        d->mkHellFreezePending = false;
        d->mkEruptCt = 0;
        msgSetNoGate(false);
    }
    debugLogEvent("GUARD Meta Knight bullet hell CLOSED (%s)%s", why,
                  spent ? " -- freeze owed until the air clears" : "");
}

// b670: is the barrage's aftermath still running? The phase has stopped throwing but its steel is
// in the air (or its hands-off beat is unpaid). Callers that ask "is Meta Knight busy" want this
// as well as mkHellOpen -- above all his own turn, which must stand still rather than walk into
// the tail of his own volley.
bool mkPhaseBusy(const Dungeon *d)
{
    return mkHellOpen(d) || metaKnivesFlying(d)
           || (d && (d->mkHellFreezePending || d->mkEruptCt > 0));
}

// b670: pay the owed hands-off beat -- and only once the air is genuinely empty. The buffer is
// dropped on both sides; the knives are ticked inside the loop even though there should be none
// left, because a wall-clock system that stops ticking is a system that accumulates a debt and
// then teleports. Safe to call from anywhere that drives the real time.
static void mkPayHellFreeze(Dungeon *d)
{
    if (!d->mkHellFreezePending || metaKnivesFlying(d) || d->mkEruptCt > 0)
    {
        return; // b671: a fusing tile is unlanded steel too -- the beat waits for it as well
    }
    d->mkHellFreezePending = false;
    drawDungeon(*d, 1);
    flushinp(); // whatever was mashed while the knives flew dies here
    // b690 (owner round-57): the beat was a TIMED freeze, and a timed freeze is indistinguishable
    // from a hang -- the player's hands stop working for a second with nothing on screen saying
    // why. It is an ACKNOWLEDGEMENT now: the row asks, and only 'y' or Enter answers. Every other
    // key is swallowed, so the momentum the freeze existed to absorb still cannot spend a turn --
    // and the phase ends when the player says it does, however long they need to read the floor.
    // The gates stay suppressed until the prompt is answered: the prompt IS the gate, and the
    // close line ("...he settles, blade up") has been standing through the whole tail already.
    setMessageColor(COLOR_MAGENTA, "The air goes still. (press 'y' or Enter to fight on)");
    refresh();
    timeout(-1);
    for (;;)
    {
        int c = gameGetch();
        if (c != ERR && isYesKey(c))
        {
            break;
        }
    }
    flushinp(); // ...and so does whatever was pressed while the prompt stood
    msgSetNoGate(false);
    clearMessage();
    drawDungeon(*d, 1);
    debugLogEvent("GUARD Meta Knight hands-off beat acknowledged (air clear)");
}

// The phase's own heartbeat. Called from every place the knives are ticked (the input-idle
// loop, the turn postlude), so the barrage keeps throwing while the player stands and thinks.
void mkHellTick(Dungeon *d)
{
    if (!d || !d->player || !mkHellOpen(d))
    {
        return;
    }
    Monster *mk = findMetaKnight(d);
    if (!mk)
    {
        mkCloseBulletHell(d, "he fell");
        return;
    }
    long now = nowMs();
    if (now >= d->mkHellUntilMs || d->mkHellKnivesLeft <= 0)
    {
        mkCloseBulletHell(d, now >= d->mkHellUntilMs ? "time" : "out of knives");
        return;
    }
    // b691: the phase's own clock IS the ramp. It is kept here, on every tick rather than every
    // volley, so a knife already crossing the room speeds up with the rest of the barrage --
    // the acceleration is the phase's, not each projectile's.
    long elapsed = MK_HELL_MS - (d->mkHellUntilMs - now);
    d->mkRampPct = clamp((int) (elapsed * 100 / max(1, MK_HELL_MS)), 0, 100);
    // b694 (owner round-57): "in bullet hell mode he teleports away from the player when they
    // get within their melee attack distance." b665 already refused to LAND him inside arm's
    // reach, but nothing answered a player who simply walked in afterwards -- and standing in
    // his face is the one place a barrage cannot be dodged, because at contact range there is
    // no lane to step out of. The threat is read off the player's own weapon (playerMeleeReach),
    // so a halberd or the Soulsword's wave pushes him further out than a dagger does, and
    // ruthless gauntlets push him further still. Checked on the TICK rather than on the volley
    // beat: waiting up to a volley's gap to answer would hand over a free blow, which is
    // precisely the thing being complained about.
    int dist = max(abs(mk->row - d->player->row), abs(mk->col - d->player->col));
    int reach = playerMeleeReach(d->player);
    if (dist <= reach)
    {
        int tr = -1, tc = -1;
        // The landing must actually be OUT of reach. MK_HELL_MIN_DIST is 3 and a halberd in
        // ruthless gauntlets threatens 3, so on a cramped arena the standoff picker can hand
        // back a tile still inside the player's arc -- and blinking to it would re-trip this
        // test on the very next tick, forever. If he cannot get clear he stays and fights.
        if (mkStandoffTile(d, mk, &tr, &tc) && !(tr == mk->row && tc == mk->col)
            && max(abs(tr - d->player->row), abs(tc - d->player->col)) > reach)
        {
            d->map[mk->row][mk->col].entity = NULL;
            mk->row = tr;
            mk->col = tc;
            d->map[tr][tc].entity = mk;
            playSound(SFX_SNEAK);
            updateVisible(d);
            drawDungeon(*d, 1);
            setMessageColor(COLOR_MAGENTA,
                            "you close inside his guard and the cape takes him -- Meta Knight will not trade blows while the knives fly.");
            debugLogEvent("GUARD Meta Knight broke contact to (%d,%d) -- player closed to %d (reach %d)",
                          tr, tc, dist, reach);
            spikeMonsterEntered(d, mk);
            dist = max(abs(mk->row - d->player->row), abs(mk->col - d->player->col));
        }
    }
    if (now < d->mkHellNextVolleyMs)
    {
        return;
    }
    if (dist <= 1 || !monsterSeesPlayer(*mk, *d) || d->player->flying > 0)
    {
        // in arm's reach (or out of his sight) he duels instead -- the beat is skipped
        d->mkHellNextVolleyMs = now + mkPaceScaleMs(d, MK_VOLLEY_GAP_MS);
        return;
    }
    // b671 (owner round-55): WHICH KIND of pressure this barrage is. The duel runs in three
    // beats and guardState2 counts the barrages he has opened: the first is knives, the second
    // is the floor, the third is both at once -- and then it comes round again. A boss that
    // asks the same question every time is a boss you solve once.
    int beat = ((max(1, mk->guardState2) - 1) % 3) + 1;
    bool erupt = (beat == 2) || (beat == 3 && (d->mkHellBeat % 2) == 1);
    d->mkHellBeat++;
    if (erupt)
    { // a wave's fuse outlasts a volley's gap, so it gets its own, longer cadence
        d->mkHellNextVolleyMs = now + mkPaceScaleMs(d, MK_ERUPT_WAVE_GAP_MS); // b691
        if (mkEruptWave(d, mk) > 0)
        {
            d->mkHellKnivesLeft -= MK_ERUPT_AMMO_COST;
            drawDungeon(*d, 1);
        }
        return;
    }
    d->mkHellNextVolleyMs = now + mkPaceScaleMs(d, MK_VOLLEY_GAP_MS); // b691
    mkVolley(d, mk);
}

// b647: the one entry point the rest of the game drives Meta Knight's real time from -- the
// barrage's volley cadence first, then every knife already in the air.
void metaKnightTick(Dungeon *d)
{
    mkHellTick(d);
    tickMetaKnives(d);
    tickMetaErupts(d);  // b671: the floor keeps its own clock beside the steel
    mkPayHellFreeze(d); // b670: last, and only if the air came clear on this tick
}

// b645: no tempo effect touches Meta Knight -- stagger, hobble, root, stun, freeze, the jar's
// floor-stop, the venom's drag. Callers ask first and then do nothing to him. The shrug is
// rate-limited so a flurry of them doesn't paper the row over.
bool mkShrugsOffTempo(Monster *m)
{
    if (!m || m->artifactKind != AK_METAKNIGHT || m->dead)
    {
        return false;
    }
    static long lastSaidMs = 0;
    long now = nowMs();
    if (now - lastSaidMs > 3000)
    {
        lastSaidMs = now;
        sameTurnGate();
        setMessageColor(COLOR_MAGENTA, "Meta Knight seems unaffected by your speed tricks.");
    }
    debugLogEvent("GUARD Meta Knight shrugged off a tempo effect");
    return true;
}

// b484 (owner round-37): the highest-VALUE broth-worthy food waiting in the pack -- the one
// offered when a sitting frees room in a brimmed pot. Dubious finds (negative heal) are skipped:
// the pot would only curdle at them. Returns the inventory index, or -1 if none waits.
static int bestBrothFoodInPack(const PC *pc)
{
    int best = -1, bestVal = -1;
    for (int i = 0; i < pc->itemCt; i++)
    {
        const Item &it = pc->inventory[i];
        if (it.type != Food || !edibleForBroth(cleanName(it.name))) continue;
        if (it.special.avg() < 0) continue; // dubious (hurts on average) -- the pot refuses it
        int v = itemValue(it);
        if (v > bestVal) { bestVal = v; best = i; }
    }
    return best;
}

// The XXL Hotpot sitting (batch 107/146, owner): one serving a sitting; the bonus grew with
// every find dropped in since the last meal and resets once served. The streak at the
// sitting also ripens a special-meal TIER: 2 finds in a row = Chef's Special (1 stat
// x1.5/10t), 4 = Critic's Delight (2 stats x2/20t), 6 = Ratatouille (all four x2.5/40t).
// b354: factored out of useFoodItem so the tablecloth's pantry (where the bowl now rides)
// serves the exact same meal. The bowl itself never leaves wherever it sits.
bool potServeSitting(Dungeon *d)
{
    PC *pc = d->player;
    // b496 (owner round-37): SUPER-EVIL SOUP floats on top -- you can't ladle past it to the good
    // broth. A hard warning; if the player insists, it bites back (and CAN kill -- self-inflicted,
    // so it uses the TurnSupport death path, not TurnHandler's static playerDeath).
    if (pc->potEvilServings > 0)
    {
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "You glance into the hotpot and immediately retch, your eyes watering from the vile liquid. This would be a terrible idea to eat. [still eat? y/n]");
        if (!isYesKey(gameGetch()))
            return false; // wisely declined -- no turn spent
        pc->potEvilServings--;
        pc->HP -= EVIL_SOUP_EAT_DMG;
        flagDamageFlash(d->player);
        playSound(SFX_HURT);
        drawDungeon(*d, 1);
        sameTurnGate();
        setMessageColor(COLOR_RED, "You force down a mouthful of super-evil soup -- it BURNS all the way down for %d damage! (%d/%d HP)",
                        EVIL_SOUP_EAT_DMG, pc->HP > 0 ? pc->HP : 0, pc->maxHP);
        debugLogEvent("HOTPOT ate super-evil soup: -%d HP (%d/%d), %d evil left",
                      EVIL_SOUP_EAT_DMG, pc->HP, pc->maxHP, pc->potEvilServings);
        if (pc->HP <= 0)
        {
            playSound(SFX_DEATH);
            playerDeath(*d, "You ate your own super-evil soup. What did you THINK would happen?");
            endwin();
            exit(0);
        }
        recomputePlayerSpeed(pc); // b500: one less serving of soup to lug
        return true; // the retch (and the swallow) was the turn
    }
    if (pc->potServings <= 0)
    {
        setMessage("the pot sits empty -- every food you pick up goes into the broth.");
        return false; // nothing eaten, no turn spent
    }
    if (pc->HP > pc->maxHP)
    {
        setMessage("your body is bursting with chug juice - you feel like you'd explode if you ate anything else");
        return false;
    }
    int per = potTakeServing(pc); // batch 172: the oldest serving, at its OWN banked value
    int bonus = HOTPOT_BASE_BONUS_PCT + HOTPOT_BONUS_STEP_PCT * pc->potStreak;
    int amt = per * (100 + bonus) / 100;
    // b327 (owner): the worn tablecloth "holds" the pot and micromanages the cooking --
    // everything the pot gives runs +CLOTH_HOTPOT_BONUS_PCT% (the serving here, the tier
    // buff below, and the 'a' scald in hotpotFire).
    bool clothWatches = playerHasEquipped(*pc, "Kirby's Tablecloth");
    if (clothWatches)
    {
        amt += amt * CLOTH_HOTPOT_BONUS_PCT / 100;
    }
    // b146: the streak at this sitting decides the special TIER -- 2 in a row = Chef's
    // Special (1 stat), 4 = Critic's Delight (2 stats), 6 = Ratatouille (all four).
    int streakAtEat = pc->potStreak;
    int tier = streakAtEat >= HOTPOT_RATA_STREAK   ? 3
             : streakAtEat >= HOTPOT_CRITIC_STREAK ? 2
             : streakAtEat >= HOTPOT_CHEF_STREAK   ? 1 : 0;
    pc->potStreak = 0;
    int restored = clamp(amt, 0, pc->maxHP - pc->HP);
    pc->HP += restored;
    playSound(SFX_HEAL);
    setMessage("You sit down and have some nice steaming hotpot. %d health regained.", restored);
    debugLogEvent("HOTPOT serving: +%d HP (%d/%d), %d servings left, bonus +%d%%, tier %d",
                  restored, pc->HP, pc->maxHP, pc->potServings, bonus, tier);
    if (pc->poisonTurns > 0)
    { // a wholesome meal doubles as the antidote, hotpot most of all
        pc->poisonTurns = 0;
        sameTurnGate();
        setMessageColor(COLOR_GREEN, "the broth purges the venom from your blood.");
    }
    if (tier > 0)
    {
        // Build the stat bitmask: Chef's 1 stat, Critic's 2, Ratatouille all 4.
        int want = tier == 3 ? 4 : (tier == 2 ? 2 : 1);
        int mask = 0, picked = 0;
        while (picked < want)
        {
            int b = 1 << generateValue(0, 3);
            if (mask & b) continue;
            mask |= b;
            picked++;
        }
        pc->potBuffKind = mask;
        pc->potBuffPct  = tier == 3 ? HOTPOT_RATA_PCT   : (tier == 2 ? HOTPOT_CRITIC_PCT   : HOTPOT_CHEF_PCT);
        pc->potBuffTurns = tier == 3 ? HOTPOT_RATA_TURNS : (tier == 2 ? HOTPOT_CRITIC_TURNS : HOTPOT_CHEF_TURNS);
        if (clothWatches)
        {
            pc->potBuffPct += pc->potBuffPct * CLOTH_HOTPOT_BONUS_PCT / 100; // b327
        }
        if (pc->potBuffKind & 4)
            recomputePlayerSpeed(pc);
        static const char *kinds[4] = { "STRENGTH", "TOUGHNESS", "SWIFTNESS", "FOCUS" };
        char statList[64];
        statList[0] = '\0';
        for (int b = 0; b < 4; b++)
            if (mask & (1 << b))
                snprintf(statList + strlen(statList), sizeof(statList) - strlen(statList),
                         "%s%s", statList[0] ? "+" : "", kinds[b]);
        const char *tierName = tier == 3 ? "RATATOUILLE" : (tier == 2 ? "CRITIC'S DELIGHT" : "CHEF'S SPECIAL");
        playSound(SFX_HEAL);
        sameTurnGate();
        setMessageColor(COLOR_YELLOW, "%s! %s surge%s through you (%d.%dx for %d turns)!",
                        tierName, statList, (want == 1 ? "s" : ""),
                        (100 + pc->potBuffPct) / 100, ((100 + pc->potBuffPct) / 10) % 10, pc->potBuffTurns);
        debugLogEvent("HOTPOT %s: mask 0x%x +%d%% for %d", tierName, mask, pc->potBuffPct, pc->potBuffTurns);
    }
    // b484 (owner round-37): if this sitting just freed a food's worth of room in a brimmed
    // pot, offer to top it back up with the best food still waiting in the pack.
    // b751: ...and "there is room now" is asked of the WHOLE pot, or a bowl brimming with green
    // sludge offers to add a cheeseburger that potDepositFood will then refuse.
    if (pc->potServings + pc->potEvilServings == POT_SERVINGS_CAP - 2)
    {
        int bi = bestBrothFoodInPack(pc);
        if (bi >= 0)
        {
            std::string bn = cleanName(pc->inventory[bi].name);
            sameTurnGate();
            setMessageColor(COLOR_YELLOW, "There's room in the hotpot now - add %s? (y/n)", bn.c_str());
            int k = gameGetch();
            if (isYesKey(k))
            {
                Item food = pc->inventory[bi];
                for (int q = bi; q < pc->itemCt - 1; q++) pc->inventory[q] = pc->inventory[q + 1];
                pc->itemCt--;
                potDepositFood(d, food, false); // its own "you put X in the hotpot" line
                recomputePlayerSpeed(pc);       // the pack got lighter
            }
        }
    }
    recomputePlayerSpeed(pc); // b500: a ladled-down pot rides lighter on the march
    return true; // the sitting is the turn; the bowl stays
}

// Consume the Food item in inventory slot `index` (heal, or take damage from spoiled food),
// handling the Chug Jug's multi-turn channel. Factored out of the old 'U' handler so the unified
// equip/use menu ('w') can route consumables here while gear falls through to the equip path.
// Returns true if a consumable was actually used -- eating, drinking, or throwing one is
// an ACTION and costs the player's turn (a free mid-combat heal made low-HP fights
// spam-eat ping-pong instead of decisions). Browsing/refusals return false (no turn).
bool useFoodItem(Dungeon *d, int index)
{
    Item toUse = d->player->inventory[index];
    if (toUse.type != Food)
        return false; // safety: only food is consumed here
    // The Chug Jug: a one-of-a-kind brew. It permanently raises attack and defense, and OVERHEALS
    // past the HP ceiling (the only thing that may). While still bursting (HP > maxHP), no other
    // food will go down. Drinking it is a CHUG_JUG_TURNS-turn channel (finished in the player-turn
    // handler), so the jug stays wherever it rides (pack, or the cloth's bank since b351) until
    // the channel completes. Shared with clothPantry via chugBeginChannel.
    if (cleanName(toUse.name) == "Chug Jug")
    {
        return chugBeginChannel(d);
    }
    // The XXL Hotpot Bowl (batch 107/146, owner): the pot serves what the pot holds --
    // whether it rides the pack or (b354) the tablecloth's bank, via potServeSitting.
    if (cleanName(toUse.name) == "The XXL Hotpot Bowl")
    {
        return potServeSitting(d);
    }
    // A smoke bomb: the escape button. Every monster loses the player instantly and stays
    // blind for SMOKE_TURNS player turns (see updateMonsterAwareness); the player's own
    // attack disperses it early. Pure disengage -- Majora's Mask owns the stealth-strike
    // niche. The cloud cuts BOTH ways: everything within SMOKE_CLOUD_RADIUS of the blast
    // is hidden from the player too (blue tiles; see inSmokeCloud/drawDungeon).
    if (cleanName(toUse.name) == "Smoke bomb")
    {
        d->player->smokeTurns = SMOKE_TURNS;
        d->smokeRow = d->player->row; // the cloud hangs where the bomb burst
        d->smokeCol = d->player->col;
        // b401 (owner: "using smoke bomb while in sight of master kohga should trigger the item
        // hide mechanic"): an erupted, HUNTING Kohga takes the smoke as his cue to vanish -- he
        // slinks off and lies back down as fresh bait in another room, so the bomb RESETS the
        // fight, not just breaks it off. Captured BEFORE the blanket blind below zeroes aware
        // (only an already-found, aware mimic flees; a still-disguised one has nothing to flee).
        Monster *fleeMimic = NULL;
        for (int i = 0; i < d->numMons; i++)
        {
            Monster &m = d->monsters[i];
            if (!m.dead && m.artifactKind == AK_MAJORA && !m.disguised && m.aware)
            {
                fleeMimic = &m;
                break;
            }
        }
        for (int i = 0; i < d->numMons; i++)
        {
            d->monsters[i].aware = false;
            d->monsters[i].sawMaskedPlayer = false;
        }
        removeInventoryItem(d->player, index);
        playSound(SFX_SNEAK);
        setMessageColor(COLOR_CYAN, "FOOM -- thick smoke swallows the hall. Nothing can see you -- or be seen. (%d turns)",
                        SMOKE_TURNS);
        debugLogEvent("USE smoke bomb (%d turns)", SMOKE_TURNS);
        if (fleeMimic)
        {
            mimicRedisguise(d, fleeMimic);
            if (fleeMimic->disguised)
            {
                fleeMimic->fearTurns = 0; // the smoke did the running for him
                messageWaitMore();
                setMessageColor(COLOR_YELLOW, "Master Kohga melts into the smoke -- gone. Where could he have slipped off to?");
                debugLogEvent("GUARD Kohga used a smoke bomb's cover to re-hide");
            }
        }
        return true;
    }
    // A draught of swiftness: flat bonus speed for a stretch -- chase a straggler down,
    // kite a bruiser, or sprint for the stairs.
    if (cleanName(toUse.name) == "Draught of swiftness")
    {
        d->player->hasteTurns = HASTE_TURNS;
        recomputePlayerSpeed(d->player);
        removeInventoryItem(d->player, index);
        playSound(SFX_POTION); // b779: a drink, not a meal
        setMessageColor(COLOR_CYAN, "The draught crackles down your throat -- the world slows around you. (+%d speed, %d turns)",
                        HASTE_SPEED_BONUS, HASTE_TURNS);
        debugLogEvent("USE draught of swiftness (+%d spd, %d turns)", HASTE_SPEED_BONUS, HASTE_TURNS);
        return true;
    }
    // A stoneskin draught (batch 210): a tank window on demand.
    if (cleanName(toUse.name) == "Stoneskin draught")
    {
        d->player->stoneTurns = STONESKIN_TURNS;
        removeInventoryItem(d->player, index);
        playSound(SFX_POTION); // b779: a drink, not a meal
        setMessageColor(COLOR_CYAN, "Your skin sets like quarry rock. (+%d defense, %d turns)",
                        STONESKIN_DEF, STONESKIN_TURNS);
        debugLogEvent("USE stoneskin draught (+%d def, %d turns)", STONESKIN_DEF, STONESKIN_TURNS);
        return true;
    }
    // A quicksilver philter (batch 210): borrowed evasion for the worst ten actions.
    if (cleanName(toUse.name) == "Quicksilver philter")
    {
        d->player->quickTurns = QUICKSILVER_TURNS;
        removeInventoryItem(d->player, index);
        playSound(SFX_POTION); // b779: a drink, not a meal
        setMessageColor(COLOR_CYAN, "The silver rolls through you -- you feel a half-step removed. (+%d%% evasion, %d turns)",
                        QUICKSILVER_EVA_PCT, QUICKSILVER_TURNS);
        debugLogEvent("USE quicksilver philter (+%d eva, %d turns)", QUICKSILVER_EVA_PCT, QUICKSILVER_TURNS);
        return true;
    }
    int amt = toUse.special.roll(); // negative ATTR rolls (e.g. dubious food) hurt you
    if (amt > 0 && d->player->HP > d->player->maxHP)
    {
        setMessage("your body is bursting with chug juice - you feel like you'd explode if you ate anything else");
        return false; // food not consumed, no turn spent
    }
    if (amt >= 0)
    {
        int restored = clamp(amt, 0, d->player->maxHP - d->player->HP);
        d->player->HP += restored;
        playSound(SFX_HEAL);
        setMessage("%s was delicious. %d health regained.", cleanName(toUse.name).c_str(), restored);
        debugLogEvent("USE %s: +%d HP -> %d/%d", cleanName(toUse.name).c_str(),
                      restored, d->player->HP, d->player->maxHP);
        if (d->player->poisonTurns > 0)
        { // any wholesome meal doubles as the antidote
            d->player->poisonTurns = 0;
            sameTurnGate();
            setMessageColor(COLOR_GREEN, "the meal purges the venom from your blood.");
            debugLogEvent("VENOM cured by eating");
        }
    }
    else
    {
        int hurt = -amt;
        d->player->HP -= hurt;
        playSound(SFX_HURT);
        setMessage("%s was rotten! You retch and take %d damage.", cleanName(toUse.name).c_str(), hurt);
        debugLogEvent("USE %s: -%d HP -> %d/%d", cleanName(toUse.name).c_str(),
                      hurt, d->player->HP, d->player->maxHP);
        if (d->player->HP <= 0)
        {
            char endMsg[128];
            snprintf(endMsg, sizeof(endMsg), "You were killed by eating %s.", cleanName(toUse.name).c_str());
            debugLogEvent("DEATH player killed by eating %s at depth %d",
                          cleanName(toUse.name).c_str(), d->player->depth);
            playSound(SFX_DEATH);
            playerDeath(*d, endMsg);
            endwin();
            exit(0);
        }
    }
    removeInventoryItem(d->player, index);
    return true;
}
