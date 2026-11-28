#ifndef TURNINTERNAL_H
#define TURNINTERNAL_H

#include <string>
#include "MapComponents.hpp"
#include "Queue.hpp"

// Internal seams of the turn engine, shared by TurnSupport.cpp (combat/UI helpers),
// PlayerInput.cpp (takePlayerInput) and TurnHandler.cpp (runGame, the event loop).
// Nothing here is for the rest of the game -- Render/Shop/etc. see TurnHandler.hpp.

// -- cross-file turn state (definitions in TurnSupport.cpp) --
extern bool g_maskSneakHit;     // a mask sneak-strike landed during the current attack
extern bool g_forceSneakBlow;   // b344: the NEXT blow through applyMaskSneak is a sneakstrike
                                // regardless of awareness (the hidden dagger's opener);
                                // consumed and cleared by that one call
extern bool g_fleetStep;        // b373: a promised light step (harrier's recurve landed shot /
                                // skirmisher's greaves slipped blow) -- the next real step runs
                                // at x1.5 pace and spends the promise (priced in runGame)
extern bool g_freeAimDuckedAlly; // b306: a free-aimed shot passed OVER Partner Pikachu with no
                                 // enemy behind him -- the caller voices "you call out your shot"
// b658 (owner round-53): the body a Soulsword CRIT landed on this action. The wave's resolution
// reads it, takes that foe's soul bleed straight to SOUL_BLEED_MAX_STACKS, and swaps the ordinary
// rend line for the ANNIHILATES callout. Cleared as the wave consumes it.
extern Monster *g_soulCritTarget;
extern bool g_rangedCritHit;    // b237: a projectile crit this attack -- the callout rides the
                                // outcome line instead of gating the volley with its own keypress
extern bool g_firstBloodHit;    // b487: the first-blood barbute's opener landed this blow (names the crit)
extern bool g_capThrowFlight;   // b350: this ranged action was the Cap's Shield throw -- one-armed
                                // disc work, so the postlude's "both hands to the shot" stance-drop
                                // skips it (a held brace survives the throw); reset with the action kind
extern PriorityQueue *g_events; // live event queue, for mid-combat spawns
extern int g_nowTurn;           // current queue time, for scheduling those spawns
extern int g_lastMonsterDodgePct; // b456: dodge % the last rollMonsterDodge weighed (hit/miss flavour)
extern bool g_stateLoaded;      // a quick-load just rebuilt the queue (skip re-enqueue)
extern bool g_zomgDigHeard;     // b783: the ZOMG's red first-hear line spoke on this floor
extern bool g_ascentTraveled;   // crown_ascent_v2: an ascent stair ride just rebuilt the
                                // queue -- same skip as g_stateLoaded, needed because the
                                // threshold and climb entries land on the SAME depth number
// Percent of a normal action's time the player's JUST-RESOLVED action costs (branch
// offhand_mechanics: the hidden dagger's 's' stab runs at HIDDEN_DAGGER_TIME_PCT = a
// 1.5x-speed attack). Read and reset to 100 by the re-enqueue in runGame.
extern int g_playerActionTimePct;
// Two-type speed (branch two_type_speed_experiment): what KIND of action the player's
// just-resolved event was, so the re-enqueue can price it -- a step off movement speed,
// a fight action off attack speed at FIGHT_TIME_PCT, a shot at BOW_DRAW_TIME_PCT of a
// swing. Set by the resolution paths; consumed and reset to ACT_MOVE by runGame.
#define ACT_MOVE 0
#define ACT_MELEE 1
#define ACT_RANGED 2
#define ACT_OFFHAND 3 // an off-hand ITEM's 's' verb (batch 95): priced off its OWN speed
                      // (g_offhandSpeed, default OFFHAND_ACTION_SPEED) rather than the main
                      // weapon's attack speed -- a heavy main hand no longer slows a shield brace
                      // or a dagger flick. Two-hander WEAPON 's' moves stay ACT_MELEE.
extern int g_playerActionKind;
extern int g_offhandSpeed; // the off-hand action's speed for this beat (set alongside ACT_OFFHAND)
extern int g_attackHitsThisAction; // batch 109: landed hits in the current action (the
                                   // wraps' multi-strike bonus); reset in the postlude
extern bool g_chargeStride;        // b258: the just-resolved player action was a coconut-charge
                                   // stride (build or restart) -- anything else drops the charge
                                   // in the postlude; set at move-commit, cleared there too
extern int g_libSpdCarry;          // batch 109: Great Library attack-speed stacks earned by
                                   // the action just resolved; spent+cleared at the pricing
// (Batches 54.1/54.2 history: an attack-frequency gate lived here -- first per TURN_BASE
// round, then per-monster. Both cuts were deleted: refusing a player's attack outright
// reads as a confiscated turn, and the full-beat FIGHT_TIME_PCT pricing already caps DPS
// the same way base-game speed always has. Attacks are priced in TIME, never forbidden.)

// Miyamoto's Daisho two-blade exchange: chosen in PlayerInput, resolved in the melee
// branch of the event loop.
#define DAISHO_ATTACK 1
#define DAISHO_GUARD 2
struct DaishoPlan { bool active; int mode[2]; Monster *target[2]; };
extern DaishoPlan g_daishoPlan;

struct WornTotals
{
    int dmg, def, acc, eva, spd, atkspd, rngspd; // spd = movement; atkspd = sword arm;
                                                 // rngspd = draw arm (batch 57)
};

// b268 (owner report, --artifact chainmail log): the gilded doppelganger's on-hit flash
// (spawnChainmailCopies) TELEPORTS the real body mid-resolution, so any attack that walks
// CELLS -- the sweep's flankers, a pierce/reach lane, the maul quake, the vorpal cleave,
// the glaive recall -- could find the same monster again at its new address and wound it
// twice in one action. Each such path keeps a ledger of the bodies it has already struck
// and passes repeats over. (Pointer-tracked paths -- the glaive throw's visited list, the
// multishot fan's primary exclusion -- were already immune.)
// b777: 24, not 16. The ruthless CHAIN carries out of every body a sweep or a wave already cut,
// so one action can legitimately touch a sweep's five plus a hop's worth off each of them; at 16
// the overflow silently stopped deduping and a body could be cut twice.
struct StrikeLedger
{
    Monster *seen[24]; // more bodies than any one action can touch
    int ct;
    StrikeLedger() : ct(0) {}
    bool has(const Monster *m) const
    {
        for (int i = 0; i < ct; i++)
        {
            if (seen[i] == m)
            {
                return true;
            }
        }
        return false;
    }
    void add(Monster *m)
    {
        if (ct < (int) (sizeof(seen) / sizeof(seen[0])))
        {
            seen[ct++] = m;
        }
    }
};

// b777 (owner round-71 #4): one player action's running tally for THE RUTHLESS CHAIN -- the
// gauntlets' follow-through out of every body the blow landed on in arm's reach. Threaded through
// a whole attack (a sweep chains out of each flanker it cut) and reported ONCE at the end, so a
// five-body sweep does not cost five keypresses. cellR/cellC are the tiles the chain actually took,
// kept for the flash; hits/dmg/slain/bounty fold into the attack's own totals where the caller
// wants them to.
struct RuthlessChain
{
    int hits, dmg, slain, bounty;
    int cellR[RUTHLESS_CHAIN_MAX], cellC[RUTHLESS_CHAIN_MAX];
    int cellCt;
    RuthlessChain() : hits(0), dmg(0), slain(0), bounty(0), cellCt(0) {}
};

// -- the player-input phase (PlayerInput.cpp) --
Cell takePlayerInput(PC *pc, Dungeon *d, PriorityQueue *queue);
// b382 (heavy crossbow OVERWATCH): called from the move-commit seam for EVERY monster
// step -- if the armed lane's first body is the mover, the bolt takes it on its turn.
// Lives in PlayerInput.cpp beside the shot machinery it borrows (ammo pick, dodge
// chain, riders, flight animation).
void overwatchTryFire(Dungeon *d, Monster *mover);
// b592 (owner round-46 #10): a VENOMOUS monster can't be poisoned by the player -- you can't
// out-venom a thing that IS venom. Returns true (and prints the scoff, once) if the foe shrugs
// it off, so the caller skips its poison application.
bool monsterShrugsVenom(Dungeon *d, const Monster *t);
// True while the just-resolved player action was the 'o' arming beat itself -- the
// postlude's drop rule (any step or weapon-work lowers the set) must not eat the set
// the same beat it was made. Reset by the postlude.
extern bool g_overwatchSetThisAction;

// -- helpers (TurnSupport.cpp), in definition order --
void sameTurnGate();
void initEventQueue(Dungeon *d, PriorityQueue *queue);
void enterNewLevel(Dungeon *d, PriorityQueue *queue);
bool keyToDelta(char key, int *dRow, int *dCol);
// b793: arrow keys / nav-cluster corners (Home PgUp End PgDn, and the numpad's own
// KEY_A1..KEY_C3 with Num Lock off) -> the numpad char they mean; other keys unchanged.
// Call on a fresh getch value BEFORE any switch that understands '1'..'9'.
int normalizeDirKey(int key);
int distToPlayer2(const Monster *m, const Dungeon &d);
// wantFreeAim (ranged only, batch 70): when given, an empty sky or the 'f' key returns NULL
// with *wantFreeAim = true -- the caller hands the shot to freeAimRay instead of aborting.
// litOnly (batch 129): when true, ONLY monsters in the player's lit vision are targetable --
// the "answer an out-of-sight shooter" exception is suppressed. The Glaive Lord's throw uses
// this so its infinite range can't cycle to enemies the player can't actually see.
Monster *selectTarget(Dungeon &d, const char *prompt, char confirmKey, bool rangedFilter = false,
                      bool *wantFreeAim = NULL, bool litOnly = false);
// b807 (owner round-78 #1): the loot lying in sight, and the picker that points at it -- what
// selectTarget is for bodies. floorItemsInSight fills `out` (nearest first) with every tile the
// map is currently DRAWING an item glyph on, and returns how many there are; pass out=NULL to
// only count them (the 'i' panel advertises the floor pick only when there is something to
// point at). selectFloorItem runs the cycle-and-mark loop over that same list and returns the
// chosen item (NULL = cancelled), filling *outRow/*outCol with where it lies. groundItemKnown
// answers the KNOWLEDGE question the two inspect pages fork on.
struct FloorPick { Item *it; int row, col; };
int floorItemsInSight(const Dungeon &d, FloorPick *out, int cap);
Item *selectFloorItem(Dungeon &d, int *outRow, int *outCol);
bool groundItemKnown(const Dungeon &d, const Item &it, int row, int col);
// Targetless fire (batch 70): swing a red ray around the compass ('4'/'6'), 'r' looses.
// True = loosed: *victim is the first live body on the physical lane (NULL = the shot flies
// into the dark) and (*landR,*landC) is where it stops. False = cancelled. b420: *hitWall
// (when given) reports that the committed lane died on rock -- the harpoon's wall anchor.
bool freeAimRay(Dungeon *d, Monster **victim, int *landR, int *landC, bool *hitWall = NULL);
// Shield-bubble armor (batch 109): routes incoming attack damage through the worn bubble;
// returns what gets through. Call AFTER block cuts, BEFORE the HP loss / death-saves.
// b752: `from` is whoever threw the blow, so a PARRY on the next action can stagger them. Optional
// because several callers are not monsters at all (a hazard tick, a field, the boss's own script) --
// those still open the parry window and still refund, they just leave nobody to punish.
int bubbleAbsorb(Dungeon *d, int damage, Monster *from = NULL);
// Nell's CO Charm (batch 109): damage the player just took charges the meter.
void coTrackDamage(Dungeon *d, int damage);
// The player's current melee damage as an expected value (the sidebar's Melee arithmetic) --
// the tablecloth's one-blow swallow line.
int expectedMeleeDamage(const PC *pc);
Cell teleport(const Dungeon &d);
// b835: takes the DUNGEON, not the PC -- its sneak rule asks whether the body pierces the reaper's
// shroud (monsterPiercesShroud), and a Witch-King thrall is only a piercer while he stands.
bool rollMonsterDodge(Monster *m, const Dungeon &d, int extraDodge = 0, bool meleeSwing = true, bool ranged = false);
// b621 (owner round-50 #2): THE stagger. A staggered foe's next `turns` actions run at HALF
// PACE (Monster::slowTurns). It is never a lost action -- that is a stun (frozen /
// chargeStunned). `source` names the effect in the debug log.
void staggerMonster(Monster *m, int turns = STAGGER_TURNS, const char *source = "");
bool cloakLand(Dungeon *d, bool forced);
void airborneSpend(Dungeon *d);
void airborneStrikeBelow(Dungeon *d, Monster *target);
int meleePierce(const PC *pc);
// b694 (owner round-57): the tiles the player's melee actually threatens (1, or REACH_ATTACK_DIST
// for a piercing haft / the Soulsword's wave, +1 for ruthless gauntlets). Never rolls.
int playerMeleeReach(const PC *pc);
int playerThrustRange(const PC *pc); // b785: 1 + the weapon's pierce ATTR top (0 = cannot thrust)
// b546 (owner round-43): ruthless gauntlets. True when they're worn; ruthlessPierceCell strikes one
// cell (r,c) at RUTHLESS_PIERCE_PCT power if a live, un-cut (StrikeLedger `seen`) hostile stands
// there, folding a kill's bounty into *bounty and bumping *slain (either may be NULL). Returns the
// damage dealt. Shared by every melee attack's +1 pierce/row follow-through.
bool hasRuthlessGauntlets(const PC *pc);
int ruthlessPierceCell(Dungeon *d, int r, int c, StrikeLedger &seen, int *slain, int *bounty);
// b777 (owner round-71 #4): THE RUTHLESS CHAIN -- the gauntlets' mechanic since this batch. Call
// ruthlessChainFrom once per body the action LANDED on, passing the action's own StrikeLedger and
// one shared RuthlessChain; it carries the blow into every un-cut hostile adjacent to that body and
// accumulates. Both gates (gauntlets worn, origin adjacent to the player) live inside it, so a
// caller may fire it for every body it struck without sorting them first. Call
// ruthlessChainReport once at the end for the flash and the single summary line.
void ruthlessChainFrom(Dungeon *d, int r, int c, StrikeLedger &seen, RuthlessChain &out);
void ruthlessChainReport(Dungeon *d, const RuthlessChain &ch);
// b777: the chain made visible -- the tiles it carried into, flashed MAGENTA (the gauntlets' own
// colour, distinct from the weapon's white sweep / orange wave), then repainted.
void flashChainCells(Dungeon *d, const RuthlessChain &ch);
bool weaponIs(const PC *pc, const char *name);
bool hasVorpal(const PC *pc);
bool hasDaisho(const PC *pc);
void pixiPlaceTable(Dungeon *d); // b213: raise the enchanting table in the arrival room of
                                 // the floor the crossbow was first held on
void pixiSideTargets(Dungeon *d, const Monster *primary, Monster *out[2]); // b214: the
                                 // multishot fan's side-lane marks (targeting + resolution)
// b498: the generalized fan -- rays `angleDeg` off the player->(aimR,aimC) line. Free-aim uses the
// narrower angle and the landing cells; `exclude` (the center mark) never counts as a side hit.
void pixiSideTargetsAt(Dungeon *d, int aimR, int aimC, int angleDeg, const Monster *exclude,
                       Monster *out[2], int *landR, int *landC);
int pixiPierceTargets(Dungeon *d, const Monster *primary, Monster *out[], int maxOut); // b223:
                                 // bodies the PIERCING IV lane punches through, for the overlay
bool keyToDir(int k, int *dr, int *dc);
bool chainmailDecoysActive(const Dungeon &d);
void moveChainmailDecoys(Dungeon *d);
std::string monsterHpStr(const Dungeon &d, const Monster *m);
void maybeLowHpAlarm(PC *pc);
int lastUsableRingSlot(const PC *pc);
int itemVisionBonus(const Item &it);
void recomputeVision(PC *pc); // sight from scratch: lights take the MAX, glows add (b65)
void applyLightPassives(Dungeon *d); // b748: the belted light's standing identity, once per action
void applyLibraryPassives(Dungeon *d); // b755: the Great Library's standing verbs, once per action
void applyFiendPools(Dungeon *d);      // b757: the blood fiend keeps its stacks only on its own blood
// b759: the Keeper of the Archives reads the player's LOADOUT and answers its strategy. archivesRefile
// turns a page (called from the kill ledger); the two predicates ask what it is holding.
void archivesRefile(Dungeon *d, Monster *keeper);
bool archivesHolds(const Monster &keeper, int card);
bool archivesFloorHolds(const Dungeon &d, int card);
void flagDamageFlash(Entity *e);
std::string bossThreatHint(int props);
int applyMaskSneak(Dungeon *d, Monster *target, int dmg);
// b811: would a blow on this body right now be a sneakstrike? (mask/flight on an unaware foe,
// the reaper's shroud, or a forced opener) -- the shared question behind the no-slip rule and
// the damage bonus. Ask it BEFORE the blow resolves: applyMaskSneak consumes what it reads.
// b835: the shroud's road is closed on a body that sees through it (monsterPiercesShroud).
bool playerSneakOn(const Dungeon &d, const Monster *m);
void announceSneakStrike();
// b528: Master Kohga's ranged sneakstrike callout (weapon-aware). True if it fired (a Kohga ranged
// sneak), consuming the flags so a following announceSneakStrike no-ops; false to fall back to it.
bool announceKohgaRangedSneak(PC *pc, int shotType);
// b784: the SEEN ledger (PC::tplSeen, keyed by errorCheck position). markTemplateSeen is called
// by the runGame postlude sweep (everything held/worn) and by the inspect pages; templateSeen is
// what the shop's ware preview asks.
int itemTemplateIndex(const Dungeon *d, const Item &it);
void markTemplateSeen(Dungeon *d, const Item &it);
bool templateSeen(const Dungeon *d, const Item &it);
// extraCritPct: flat crit chance added on top of the accuracy-derived playerCritPct for
// THIS attack only (the composite warbow's ranged identity -- see WARBOW_CRIT_BONUS_PCT).
// ranged: which arm's accuracy feeds the crit roll (batch 61) -- the shot aims with the
// bow's HIT, the swing with everything but it.
int applyPlayerAttackMods(Dungeon *d, Monster *target, int dmg, int extraCritPct = 0, bool ranged = false);
// b409 (owner): Master Kohga's two-line "fearsome enemy... guards a treasure" naming banner,
// shown ONCE per life (guardHintShown). Every reveal path -- the ambush eruption, an inspect-
// then-strike, the glaive's uncovering -- shows its own lead-in line, then calls this to name
// him. Coalescer-safe (messageWaitMore flushes rather than blocking mid-flight).
void mimicFearsomeBanner(Monster *mim);
// b424 (owner round-32): guardian banner plumbing, factored so every reveal road speaks it.
// announceGuardianNow = one guardian's boss-style banner + hint (latches guardHintShown,
// no-op if already shown; handles the Keeper/Blastoise/Mewtwo special reads and the Final
// Wave mass-latch). announceGuardianSightings = the lit-cell sighting scan over the floor
// (bait-flash tell included) -- run from the player postlude AND just before input.
void announceGuardianNow(Dungeon &d, Monster &gm);
void announceGuardianSightings(Dungeon &d);
// Batch 187 (owner): a dodged blow opens ITS attacker to the evade-counter. `actions` is how
// many player actions the window survives -- 1 from a monster's own turn (the normal case);
// 2 when the dodge happens INSIDE a player action (the shade ronin's riposte), because that
// same action's postlude burns one immediately.
void primeEvadeCounter(PC *pc, Monster *mon, int actions);
// b376: true while the primed evade-counter aims at `mon` -- that attack cannot be dodged.
// rollMonsterDodge checks it internally; the flat projectile-reads that BYPASS
// rollMonsterDodge (deadeye/Leo/gargoyle/REFLEX sites) must ask first at their own site.
bool evadeCounterAimed(const PC &pc, const Monster *mon);
bool monsterCannotEvade(const PC &pc, const Monster *mon); // b628: + a netted foe cannot dodge
// b768 (owner round-67 #17): THE ONE WAY A RUN ENDS IN DEATH. b159 built the freeze frame --
// repaint with fog OFF so an off-screen archer or an ambushing mimic is revealed, stamp the death
// line, flushinp() so a held movement key cannot skip it, and hold for a keypress -- and then
// twelve other death sites went on calling showEndScreen directly, which cuts straight to the
// cleared-layer recap. That recap OMITS the floor the player died on (a death floor is never
// marked cleared), so those deaths showed nothing at all. Every one of them routes through here.
void playerDeath(const Dungeon &d, const char *outcome);
// b646 (owner round-53): true while the jar of sand's freeze holds this monster STOPPED. Only
// ordinary foes stop -- guardians are merely halved -- and a stopped body neither dodges nor
// answers a blow (it feeds monsterCannotEvade and gags the boss's counterstrike).
bool jarStopped(const PC &pc, const Monster *mon);
bool playerBastionLine(const Dungeon &d); // b631: the bastion plate is planted -- nothing breaks contact
// dmgLanded: the blow that triggered the punch -- feeds the "against the ropes" bonus (b65).
void maybeGloveKnockback(Dungeon *d, Monster *target, int dmgLanded);
void knockbackPlayer(Dungeon *d, Monster *attacker, bool *mapDug);
// b573 (#25): the slight shove a few bruisers land on a hit -- <=KNOCKBACK_SLIGHT_MAX tiles, no stagger.
void slightKnockbackPlayer(Dungeon *d, Monster *attacker, bool *mapDug);
bool monsterShoves(const Monster &m); // b573 (#25): the by-name bruisers whose blow shoves
// (b750: applyDoubleStepPace retired with batch 63's Sonic speed pin -- see TurnSupport.)
// b750: Sonic's Blue High-Tops momentum -- one call per resolved player action, given the tile they
// stood on before it. Named rather than inline so a harness can drive the state machine directly.
void applySonicMomentum(Dungeon &d, int pRowPre, int pColPre);
bool playerHasWickedTorch(const PC *pc);
int rangedMaxDist(const PC *pc);
bool guardianDeflectsDebuffs(Dungeon *d, Monster *m); // batch 133: Mewtwo (all effects) / Blastoise (fire)
Monster *firstMonsterOnRay(Dungeon *d, int tr, int tc); // travel identity (b60): first body in the lane
bool clearLineOfSight(const Dungeon &d, int r0, int c0, int r1, int c1);
// b655 (owner round-53): the visible conditions on a monster, comma-joined ("burning, staggered,
// fleeing"), for the 'L' inspect panel. Empty when nothing is wrong with it. Visible tells only.
std::string monsterStatusLine(const Monster &m);
// b721 (owner round-62 #6): is this foe HAMPERED -- every condition the game itself counts as one
// (the same set monsterStatusLine puts into words, plus the jar's floor-wide stop, minus ENRAGED
// and "unaware", which are not hindrances). The butcher's gloves' rider asks this instead of
// carrying its own hand-written list, which had gone six conditions out of date.
bool monsterHindered(const Dungeon &d, const Monster &m);
// b828 (owner round-80 #8): the first hindrance a body is carrying, in one word -- what the
// butcher rider's feed line names as its reason. A mirror of monsterHindered, in its order.
std::string monsterHinderWord(const Dungeon &d, const Monster &m);
// b718 (owner round-62 #3): can the player actually SEE this monster right now -- alive, in a
// cell their own light reaches, and neither invisible nor wearing a disguise. The one predicate
// every passive damage readout asks before it names a foe (see the DoT ticks and glaiveHalo);
// each of them used to decide for itself, and the orbiting glaives' line never asked at all.
bool playerSeesMonster(const Dungeon &d, const Monster &m);
// b819 (owner round-80 #2): is the player IN A FIGHT -- any live hostile that is aware of them
// and that they can see. The loiter watch freezes while this holds: waiting is the correct play
// in a fight, and pricing it there priced the wrong thing.
bool playerInAFight(const Dungeon &d);
// b802 (owner round-77 #3): what a PASSIVE line may call this body -- its own name while the
// player can see it, "something" otherwise. Ask before killEntity runs (a corpse is never seen).
std::string passiveVictimName(const Dungeon &d, const Monster &m);
// b829 (owner round-80 #9): the glyph an AREA FLASH paints on one cell -- '@' for the player
// (the PC is an Entity on the map, and casting it to Monster* read a NUL that curses printed as
// the two cells "^@"), a bloon's per-cell body glyph, else the body/item/terrain there. Every
// flash asks this; four of the five used to answer it for themselves and the fifth got it wrong.
char flashGlyphAt(const Dungeon *d, int r, int c);
// b651 (owner round-53): the piercing lane's one-beat flash -- whiteTiles at the weapon's own
// pierce, then redTiles for the ruthless gauntlets' extra tile, all wearing the thrust's angle.
void flashPierceLane(Dungeon *d, int r0, int c0, int dr, int dc, int whiteTiles, int redTiles);
// b777: b546's ruthless extra-row parameters are gone from both -- the gauntlets paint bodies now
// (flashChainCells), not a shape, so these two draw exactly the weapon's own area again.
void flashVorpalArea(Dungeon *d, int ctr, int ctc);
void flashSweepArea(Dungeon *d, int pr, int pcol, int gdr, int gdc); // greatsword sweep white flash (b95)
void flashRodArea(Dungeon *d, int pr, int pcol); // thunderclap rod cyan crack (b188)
void bossCounterstrike(Dungeon *d, Monster *target, int playerDmg);
bool packFlanking(const Dungeon &d, const Monster *attacker);
bool packmateDown(const Dungeon &d, const Monster *mon);
bool packHasLivingMate(const Dungeon &d, const Monster *mon);
bool packHoldsBack(const Dungeon &d, const Monster *mon, int nextR, int nextC);
void maybeCorrodeArmor(Dungeon *d, const Monster *mon);
// b755: NON-const now -- the Great Library's HAZARD verb rebounds the venom onto the biter,
// which means marking its per-body verb ledger and poisoning it.
void maybeApplyVenom(Dungeon *d, Monster *mon);
void maybeChainmailFlash(Dungeon *d, Monster *attacker = NULL); // b365: melee sites pass the
                                                                // attacker (25% ignition);
                                                                // arrow sites pass NULL
bool wukongBlessing(Dungeon *d); // b365: the chainmail's 'a' -- guaranteed-ignition window
// b558 (owner round-45): the jar of sand's FROZEN HEART. b595 (owner round-46 #11): this hook is now
// the HP-FLOOR auto-save -- called from coTrackDamage (the universal player-damage hook); the FIRST
// time HP falls to FROZEN_HEART_HP_FLOOR on a floor it stops the world (once per floor). The per-foe
// cumulative trip lives in maybeFrozenHeartCumulative. (blow is ignored now.)
void maybeFrozenHeart(Dungeon *d, int blow);
// b595 (owner round-46 #11): the jar of sand's per-monster CUMULATIVE trip -- call from a monster's
// melee with the attacker and the HP its blow cost. b615 (owner round-49 #5): trips when that foe's
// cumulative damage over the fight EXCEEDS FROZEN_HEART_DMG_TRIP -- at most ONCE per foe (no re-arm).
void maybeFrozenHeartCumulative(Dungeon *d, Monster *attacker, int blow);
// Batch 102 (owner: "the ability should act the same as an attack"): the snicker-snack 3x3
// cleave centered on (ctr,ctc), injuries/flash/riders and all -- shared by the bump attack
// (TurnHandler) and the Vorpal Blade's 's' wave (PlayerInput).
void resolveVorpalCleave(Dungeon *d, int ctr, int ctc);
// b321: The Soulsword's SOUL BLEED -- stack/refresh on a landed wave hit; restore the sapped
// stat when the bleed clots (the per-action tick lives in TurnHandler's DoT block).
int applySoulBleed(Monster *m, bool toMax = false); // b432: returns which stat it sapped -- 1 quickness, 2 strength
void soulBleedRestore(Monster *m);
// powerPct < 100 = the elven deadeye's RETREATING SHOT (b238): loosed mid-stride at reduced
// force, allowed even inside ARCHER_MIN_RANGE (he fires as the gap opens). One shot per
// player turn either way (lastAttackTurn).
bool archerTryShoot(Dungeon *d, Monster *mon, int playerTurn, int powerPct = 100);
// (attackerInBlockArc moved to Entities.hpp in batch 74: MonsterAI's shield-flanking and
// killEntity's burst mitigation share the turn engine's block-arc geometry now.)
// Compass phrase for a unit direction: "to the NE", "to the S", ... ("" for 0,0 -- the
// all-around brace has no facing). Static storage; do not free.
const char *dirLabel(int dr, int dc);
void bossInvisErraticDash(Dungeon &d, Monster &m);
// restless spirits: raise one of the floor's dead as a shade. b816: pass a spot to have it
// rise THERE (the nearest open tile) rather than out of the player's sight.
bool raiseShade(Dungeon *d, int atRow = -1, int atCol = -1);
// Batch 112 (Spikeweed Shoes): the ground-cover machinery. spikePlayerMoved plants the
// trail (or brews a spikerock) at the player's move-commit; spikeMonsterEntered bills a
// monster that just landed on a plant (or the armed mine); spikeTick withers the field
// one notch per player action; spikeClearAll wipes it (stairs, loads).
void spikePlayerMoved(Dungeon *d, int fromR, int fromC);
void spikeMonsterEntered(Dungeon *d, Monster *m);
void spikeBiteTile(Dungeon *d, Monster *m, int r, int c); // b438: bill a spike at a specific tile
void spikeTick(Dungeon *d);
// Batch 113 (named guardians): Gutsu's 2-4 swing burst (the caller checks pc->HP after --
// a lethal burst ends the run at the call site); sturmStands = Sturm's floor-wide banner.
void gutsuBurst(Dungeon *d, Monster *mon);
bool sturmStands(const Dungeon &d);
bool chargeCouchedWeapon(const PC *pc);              // b733: a pike or a halberd -- couchable
bool chargeAimedAlong(const PC *pc, int dr, int dc); // b733: a live charge on this bearing
bool sturmOnFloor(const Dungeon &d); // b725: the plain "is the meteor-caller alive here" test --
                                     // sturmStands waits for him to open, which is the wrong gate
                                     // for a stance the player wants up BEFORE the first barrage
// Batch 114 (Gary's Pokemon battle): pokemonStands scans for a live monster of an AK
// kind; blastoiseSmash is the shell-smash self-buff; blastoiseAttack resolves its melee
// move choice (caller checks pc->HP); mewtwoAct is Mewtwo's ranged turn -- returns 0 =
// didn't act (move normally), 1 = acted (its whole action; caller re-enqueues and
// checks pc->HP). garyUntouchable = the champion phase's blanket immunity.
bool pokemonStands(const Dungeon &d, int kind);
bool garyUntouchable(const Monster &m);
// b839: THE untouchable question for every damage road -- Gary's champion phase or Leo off his
// stage. True = the body takes nothing (the caller skips its damage). `tell` = speak the callout
// (once per player action); a passive per-action tick passes false and skips him silently.
bool championGlances(Dungeon *d, Monster *m, int dmg, const char *what, bool tell);
void blastoiseSmash(Dungeon *d, Monster *mon);
void blastoiseAttack(Dungeon *d, Monster *mon);
int mewtwoAct(Dungeon *d, Monster *mon, int playerTurn);
// The defensePct an incoming monster blow should use: SPECTRAL half-realness composed
// with Blastoise's liquidation soak (2/3 defense while it stands, batch 114).
int monsterBlowDefPct(const Dungeon &d, const Monster &attacker);
// One special monster blow on the player -- evasion, shield arc, bubble, cloak death-save,
// the meter -- returns damage landed (-1 = dodged); the caller checks pc->HP. Built for the
// Pokemon moves; crown_ascent_v2 opened it to the ascent bestiary (turn/AscentTurn.cpp).
int pokemonBlow(Dungeon *d, Monster *mon, int dmg, bool ignoreShield, bool undodgeable);
// Batch 116 (Samyang Buldak 2x): splash the player with 2x-spice fire; the pot dump (fire
// + two armor pieces scald-locked off), which b645 re-triggers on the player's FIRST landed
// blow instead of at half HP.
void buldakSplash(Dungeon *d, const char *why);
void buldakDump(Dungeon *d, Monster *mon);
void buldakDumpReactionCheck(Dungeon *d); // batch 171: the pot goes over as a REACTION
// b645 (owner round-53): the Buldak's SPILLED RAMEN -- a 2x2 patch that cooks the player
// standing in it and feeds the Buldak standing in it (RAMEN_FIELD_* in GameConstants).
void spillRamenField(Dungeon *d, int r, int c); // slop a 2x2 patch covering (r,c)
void addRamenField(Dungeon *d, int r, int c);   // add/refresh one hazard tile
void tickRamenFields(Dungeon *d);               // per player action: cook, feed, count down
// b645 (owner round-53): Meta Knight's BULLET HELL. mkVolley throws one pattern of knives;
// tickMetaKnives walks every knife forward by WALL CLOCK (independent of the turn order) and
// resolves anything that reaches the player; metaKnivesFlying gates the input-idle fast tick.
void mkVolley(Dungeon *d, Monster *mk);
void tickMetaKnives(Dungeon *d);
bool metaKnivesFlying(const Dungeon *d);
// b647 (owner round-53): the barrage is a REAL-TIME phase. mkOpenBulletHell starts its clock,
// mkHellTick throws its volleys off the wall clock (not off player turns) and closes it when
// its time or its knives run out, and metaKnightTick is the single entry point every driver
// calls (the input-idle loop, the turn postlude). mkKnifeStepMs is a knife's pace -- halved
// by the jar of sand's freeze, which is the one thing that slows him (b646).
long mkKnifeStepMs(const Dungeon *d);
// b691 (owner round-57): the barrage ACCELERATES. One scale on Dungeon::mkRampPct shortens every
// interval Meta Knight's wall clock owns, so the whole phase winds up together.
long mkPaceScaleMs(const Dungeon *d, long baseMs);
bool mkHellOpen(const Dungeon *d);
// b670 (owner round-55): ...and is its AFTERMATH still running -- knives in the air, or the
// owed hands-off beat unpaid? Through that tail Meta Knight stands still.
bool mkPhaseBusy(const Dungeon *d);
// b671 (owner round-55): the GROUND ERUPTION -- arena tiles that flash red twice and go up.
// Ticked beside the knives off the same wall clock; mkEruptsFusing is the "any lit" test.
void tickMetaErupts(Dungeon *d);
// b672 (owner round-55): true while the duel holds this monster still -- anything outside the
// arena once the player has walked in, for as long as Meta Knight stands. Silently.
bool mkDuelHoldsMonster(const Dungeon *d, const Monster *m);
bool mkRealtimeRunning(const Dungeon *d);
void mkOpenBulletHell(Dungeon *d);
void mkCloseBulletHell(Dungeon *d, const char *why);
void mkHellTick(Dungeon *d);
void metaKnightTick(Dungeon *d);
// b663 (owner round-54): THE ARENA (Dungeon::mkArena*). mkArenaHolds tests the bounds;
// mkArenaCheckEntered runs once per player action and lights the room for good the first time
// the player is standing inside it; mkArenaCapeYouBack answers a step out of it -- true means
// the cape fired and the player has already been moved back onto arena floor.
bool mkArenaHolds(const Dungeon *d, int r, int c);
// b665 (owner round-54): a landing spot for a cape thrown while the barrage runs -- open, inside
// the arena, on a clear line, and never closer than MK_HELL_MIN_DIST to the player.
bool mkStandoffTile(Dungeon *d, const Monster *mk, int *outR, int *outC);
// b693 (owner round-57): the cape answers an arrow. Called from the ranged path once the shaft's
// flight has been drawn up to his tile; true = he is gone and the shot hits nothing.
bool mkSlipArrow(Dungeon *d, Monster *mk);
// b667: may a cape put him down on this tile at all? No, if the floor has an arena and the tile
// lies outside it -- the duel stays in the room the seal is measured against.
bool mkCapeMayLand(const Dungeon &d, int r, int c);
void mkArenaCheckEntered(Dungeon *d);
bool mkArenaCapeYouBack(Dungeon *d, int destR, int destC);
// True for a foe no tempo effect can touch (Meta Knight). Prints his shrug -- rate-limited,
// so a flurry of hobbles doesn't spam the row -- and the caller then does NOTHING to him.
bool mkShrugsOffTempo(Monster *m);
// Batch 117 (MkLeo): leoLedge = the player has 3+ solid neighbors (he can't be dodged
// there and quickens); leoAttack resolves his bump -- poke or the full SSBU combo tree
// (the caller checks pc->HP afterwards: the kill-confirm ends the run at the call site).
bool leoLedge(const Dungeon &d);
void leoAttack(Dungeon *d, Monster *mon);
// (spikeClearAll lives in MapComponents -- changeDepth and the save loader call it.)
// Batch 107 (owner artifacts): Partner Pikachu / the Glaive Lord's Quartet / the Hotpot.
Monster *findPikachu(Dungeon &d);          // the floor's friendly 'p' (dead or standing)
bool playerCarriesBowl(const PC *pc);      // the XXL Hotpot Bowl rides in the pack
void pikachuSync(Dungeon *d, bool stairs = false); // reconcile ball vs floor (idempotent,
                                           // cheap); stairs=true speaks the b425 stairwell
                                           // pop line (the '>' handler calls it directly)
void monsterStrikesAlly(Dungeon *d, Monster *bully, Monster *ally, int playerTurn);
void pikachuZap(Dungeon *d, Monster *pika, Monster *zt); // batch 127: his thunderbolt, from his own turn
void pikaChugDischarge(Dungeon *d, Monster *pika); // b744: the Chug Jug's one-off blast
void glaiveHalo(Dungeon *d);               // the three orbiters shave adjacent foes
int interceptPickup(Dungeon *d, const Item &it); // 1 = pot/quartet consumed it
int grabFloorItemHere(Dungeon *d); // b464: pick up the on-tile item if room; 1=took, 0=full, -1=none
int potTakeServing(PC *pc); // b257: draw one serving at the pot's AVERAGE (bank in potServingVal[0])
bool potDepositFood(Dungeon *d, const Item &it, bool quiet = false); // b257: shared broth deposit
                                   // (brim/curdle rules); b354: quiet = caller owns the accept line
void potSweepPack(Dungeon *d); // b257: bowl pickup pours the pack's meals into the broth
// b496 (owner round-37): super-evil-soup floor hazard (sloshed from the pot).
void sloshEvilField(Dungeon *d, int r, int c); // lay a 2x2 corrosive patch, eating rock
void addEvilField(Dungeon *d, int r, int c);   // add/refresh one hazard tile
void tickEvilFields(Dungeon *d);               // per-turn: burn what stands in a patch, count down
void bindOneRing(Dungeon *d);
// Returns the MOVE-speed shift of the swap; *atkDelta (if given) receives the
// attack-speed shift (two-type speed: both react to weight and to routed SPEED dice).
int equipSpeedDelta(const PC *pc, int slot, const Item &newItem, int *atkDelta = NULL, int *rngDelta = NULL,
                    int *newMvAbs = NULL); // b786: the post-swap ABSOLUTE move pace (min-speed pin check)
std::string equipStatDelta(const PC *pc, int slot, const Item &oldItem, const Item &newItem);
std::string speedShiftText(const PC *pc, int before, int after); // "" or "  (speed N -> M)";
                                                                 // always "" with Double-Step on (b63)
std::string packWeightSlowText(const PC *pc, const std::string &itemName, int before, int after); // b472
std::string shiftBelowPreview(const std::string &prev, const std::string &shift); // b617: own row under a vertical "if worn"
std::string stackStatDelta(const std::string &horiz); // b606: "Dmg +2  Def -1" -> one stat per row
std::string stackedDeltaTail(const std::string &delta); // b625: "" or "\n" + the stacked rows
void fuseHeart(Dungeon *d);                       // b480: the shard set completes -> the Heart
bool collectHeartShardUnderPlayer(Dungeon *d);    // b480: wait/inspect a shard tile to collect it
std::string acquireStatPreview(PC *pc, const Item &it, bool stacked = false);
bool soulMagicAmpsItem(const PC &pc, const Item &it); // b432: Soulsword amplifies this magic item?
bool sweepArcReaches(const Dungeon *d, int pr, int pcol, int gdr, int gdc, int rr, int cc); // b434
bool leoUntouchable(const Dungeon &d, const Monster &m); // b449: Leo unhittable until you're on his stage
bool leoHoldsFirm(Monster *m); // b448: refuse a force-move of Leo (returns true + prints the line)
bool playerOnLeoStage(const Dungeon &d); // b452: player standing in a live Leo's room?
void leoThresholdWarn(Dungeon &d); // b451: the "no backing down" warning at the arena's edge
bool equipFromPack(Dungeon *d, int packIdx, bool redraw = true);
// b653 (owner round-53): the Pokeball's first-equip toss-out. Equipping it at Henrick's counter
// ARMS the reveal instead of playing it over the shop screen; runPendingPikaReveal plays it as
// openShop hands the terminal back to the dungeon.
void revealPikaBall(Dungeon *d, bool redraw);
// b657 (owner round-53): the windlass belongs to the crossbow. If the ranged slot no longer holds
// a preload bow, the racked bolt returns to the quiver and the flag clears -- otherwise a sold
// crossbow left every later bow asking "already preloaded, are you sure?" forever.
void syncCrossbowPreload(Dungeon *d);
bool isPreloadBow(const PC *pc); // b568/b657: the Pixilated Crossbow or the heavy crossbow
void runPendingPikaReveal(Dungeon *d);
bool unequipSlot(Dungeon *d, int slot, bool redraw = true);
WornTotals wornTotals(PC *pc);
std::string totalsDelta(const WornTotals &a, const WornTotals &b);
void drawEquipmentPanel(PC *pc);
int promptItemIndex(PC *pc, const char *prompt, bool equippableOnly = false);
int addAmmo(PC *pc, const Item &it, int *outType);
bool useFoodItem(Dungeon *d, int index);
bool chugBeginChannel(Dungeon *d); // b351: the jug's channel start -- shared by the 'U' path
                                   // (jug in the pack) and the cloth pantry (jug in the bank)
bool potServeSitting(Dungeon *d);  // b354: one hotpot sitting -- shared by 'U' (bowl in the
                                   // pack) and the cloth pantry (bowl under the tablecloth)

#endif
