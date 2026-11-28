#ifndef ENTITIES_H
#define ENTITIES_H

//preventing cyclic/circular dependency
struct Dungeon;
typedef struct Dungeon Dungeon;
struct Cell;
typedef struct Cell Cell;
struct Room;
typedef struct Room Room;

#include <string>
#include "StatRange.hpp"
#include "Items.hpp"
#include "GameConstants.hpp" // AMMO_TYPE_COUNT and friends for PC's ammo fields

#define INTELLIGENCE 0b1000
#define TELEPATHY 0b0100
#define TUNNELING 0b0010
#define ERRATIC 0b0001
#define ARCHER 0b10000   // shoots the player from range with line of sight (ABIL ARCHER)
#define VENOMOUS 0b100000 // its landed hits may poison the player (ABIL VENOM)
#define REFLEX 0b1000000  // glass-cannon ambusher: flat dodge vs projectiles + an opening lunge (ABIL REFLEX)
#define SPECTRAL 0b10000000    // half-real blows: only SPECTRAL_DEF_PCT% of player defense counts
#define CORROSIVE 0b100000000  // landed hits shred armor (PC::armorShred, decays per action)
#define VOLATILE 0b1000000000  // bursts on death: sprays an adjacent player (never lethal)
#define PACK 0b10000000000     // pack tactics: +damage with a same-species packmate adjacent
#define ASSASSIN 0b100000000000 // precision killer: a landed blow or arrow may crit --
                                // MONSTER_CRIT_PCT% for +MONSTER_CRIT_BONUS_PCT% damage
#define SKITTISH 0b1000000000000  // batch 77: timid -- panics and FLEES the first time its HP
                                  // drops below SKITTISH_HP_PCT% (once per life, then cornered)
#define FRENZY 0b10000000000000   // batch 77: below FRENZY_HP_PCT% HP it flies into a rage --
                                  // faster and hitting harder, a wounded brute's last stand
#define CRUSHER 0b100000000000000 // batch 178 (owner spec): GUARD-CRUSHER -- its landed blow TEARS
                                  // a braced shield aside (stance down + stagger). b282: two-beat
                                  // now -- the first smash BENDS the frame (warning line), the
                                  // next one rips it down (PC::guardWeakened; fresh brace resets).
                                  // Titan-class: slow, high HP, hard-hitting (+ the boss by isBoss)
#define OPPORTUNIST 0b1000000000000000 // batch 179 (owner spec): lurks just out of reach (b837: one
                                  // tile past the player's melee reach if INTELLIGENT, else 3),
                                  // commits only when the player is ENGAGED with another monster,
                                  // bloodied, or has wounded it; cornered, it turns and fights
#define LOANED_INT  0b10000000000000000  // b274: INTELLIGENCE on loan for the MkLeo match --
#define LOANED_TELE 0b100000000000000000 // b274: TELEPATHY on loan. Markers ride the saved traits
                                  // word so Leo's death strips EXACTLY what was borrowed
// b772 (owner round-67 #13: the deep floors' foes "don't work together... and they tend to fall
// one by one in duels"). Two verbs, both purely about WHERE bodies are and WHO knows about you --
// deliberately neither resembles nor negates any player item, per the owner's standing caution.
#define HERALD  0b1000000000000000000  // it CALLS: the first time it sees the player it wakes every
                                       // hostile within HERALD_CALL_RADIUS and hands them the
                                       // player's position. Meeting one is meeting the room.
#define FLANKER 0b10000000000000000000 // it WILL NOT QUEUE: while an ally is already in contact it
                                       // refuses to close, circling at FLANK_HOLD_DIST to come at
                                       // the player from a bearing the engaged ally does not hold.
                                       // In a corridor there is nowhere to circle, so holding a
                                       // doorway stays exactly as good a tactic as it ever was.

// Artifact-guardian kinds (Monster::artifactKind). Every artifact that spawns on a floor
// arrives with a themed guardian (spawned by Guardians.cpp; behaviors wired in TurnHandler).
// AK_DUMMY marks the gilded doppelganger's 1-HP flash copies -- inert, never enqueued.
#define AK_NONE      0
#define AK_VORPAL    1  // the Jabberwock: spawns 2 low-mid monsters every time it is hit
#define AK_AEGIS     2  // Medusa: her gaze may petrify the player mid-swing
#define AK_CLOAK     3  // a marble gargoyle: 3 actions grounded, 3 airborne (melee-proof aloft)
#define AK_ONE_RING  4  // a ringwraith: on first seeing the player it bends every mind on the floor
#define AK_TORCH     5  // a lidless eye: sees across the floor, radiates burning heat
#define AK_MAJORA    6  // a mimic: disguised as prize loot, ambush sneakstrikes, re-hides
// (7 retired, batch 106: AK_MJOLNIR's storm giant left with its hammer -- the number stays vacant)
#define AK_BOOTS     8  // a quicksilver wraith: 2x the player's speed, strikes twice per turn
#define AK_GLOVES    9  // a boxing kangaroo: its blows knock the player across the room
#define AK_CHUG      10 // a bloated hoarder: endures killing blows, drinks from its bag, eats allies
#define AK_INFINITY  11 // an elven deadeye: fleeing sniper, flat 60% dodge vs projectiles
#define AK_KAPPALA   12 // a blood fiend: lifesteal, grows stronger/faster with every blow it lands
#define AK_CHAINMAIL 13 // a gilded doppelganger: hits split off 1-HP flash copies, shuffles itself
#define AK_DAISHO    14 // a ronin shade: rolls attack/defense stances between its two blades
#define AK_DUMMY     15 // a chainmail flash copy: 1 HP, never moves, never acts
#define AK_KEEPER    16 // a relic keeper: no tricks, just vault-plate and patience -- the
                        // stock guardian for any artifact that hasn't earned a bespoke one
// Batch 113 (owner spec): the artifact guardians become NAMED fights.
#define AK_GUTSU     17 // Gutsu (the Sensei's Wraps): 2-4 hit BURSTS, +1 dmg per landed
                        // hit / -1 per miss (guardState, cap GUTSU_COMBO_CAP)
#define AK_METAKNIGHT 18 // Meta Knight (Kirby's Tablecloth): teleports BEHIND a raised
                        // shield, 25% parry-stagger, 10% crit, speed 15
#define AK_ARCHIVES  19 // the Keeper of the Archives (Great Library): announced on floor
                        // ARRIVAL (counts as seen); every player kill on the floor feeds
                        // it (+dmg/+eva/+crit/+def, +1 spd per 4; guardState2 = kills);
                        // bow until the player closes to 2, 25% guard slip
#define AK_STURM     20 // Sturm (Nell's CO Charm): METEOR STRIKE on first sight (rock-
                        // shattering, floor-wide alert), buffs every monster with
                        // intelligence + x1.2 attack/defense while he stands
#define AK_GARY      21 // Gary (Partner Pikachu, batch 114): UNTOUCHABLE champion who
                        // keeps his distance and sends out his Pokemon (guardState:
                        // 0 unseen, 1 Blastoise out, 2 Mewtwo out, 3 BEATEN -- 50 HP,
                        // puny arms, and running)
#define AK_BLASTOISE 22 // Gary's first: hydro pump / ice beam / shell smash x2
                        // (guardState = smashes used; each one is +50% player damage
                        // taken too) / liquidation (guardState2 bit 1 = the player's
                        // defense soaks at 2/3 until it faints)
#define AK_MEWTWO    23 // Gary's second: psychic / future sight (guardState2 = player
                        // actions until the unseen blow lands) / shadow ball / nasty
                        // plot x2 (guardState = plots used)
#define AK_ZOMG      24 // ZOMG (the Glaive Lord's Quartet, batch 115): 500 HP marching
                        // balloon -- its touch SHOVES the player a tile (10 dmg); shoved
                        // into a wall = the run ends. Pops into 4 BFBs.
#define AK_BFB       25 // a BFB: 200 HP, same shove (5 dmg; wall-pinned = 50). Pops
                        // into 4 MOABs.
#define AK_MOAB      26 // a MOAB: 100 HP, ordinary 10-15 blows. The LAST of the whole
                        // family to die drops the artifact (Dungeon::bloonPrizeIdx escrow).
#define AK_BULDAK    27 // Samyang Buldak 2x (the XXL Hotpot Bowl, batch 116): melee near
                        // it burns BOTH ways (25% per landed hit, either direction); at
                        // half HP it DUMPS the pot -- fire + two armor pieces stripped and
                        // scald-locked until the bowl itself is picked up (guardState bit 1
                        // = dump spent; guardState2 = spawn HP)
#define AK_LEO       28 // MkLeo (shield-bubble armor, batch 117): room-bound duelist --
                        // 25% parry (guardState = +50%-speed actions banked), 60% flat
                        // projectile read, patience-waits (guardState2 bit 1) and punishes
                        // the approach, 15% of landed hits open the SSBU combo tree,
                        // ledge-pinned players can't dodge him (+3 speed)
#define AK_WAVE      29 // the Final Wave (Spikeweed Shoes, batch 118): 20-30 gray zombies
                        // raised in a freshly-carved room (every corridor widened to 2);
                        // the horde holds until ONE sees the player, then releases whole
                        // and eight flankers gain a special strain of intelligence
                        // (guardState 1 = flanker); the shoes pass carrier-to-carrier and
                        // drop off the last zombie down

// Monster CLASSES (batch 109, the Ring of the Great Library -- owner: "this will require
// classifying monsters"). Every catalog species maps to one class (monsterClassOf, by
// name; shades classify as their living species). Guardians, the boss, and the friendly
// partner are classless (-1): the library files no card on the unique.
#define MC_NONE        (-1)
#define MC_VERMIN       0  // early-hall rabble: rats, bats, grubs, goblins, the projector...
#define MC_TANK         1  // high health, generally slower: Titan, Trump, stone golem, Bruce Willis...
#define MC_ASSASSIN     2  // everything that can DASH (owner rule): shadow assassin, grave dancer...
#define MC_STALKER      3  // telepathic long-range hunters: C++ Program, hunting horror...
#define MC_SPECTER      4  // the armor-ignoring dead: lich queen, wraith knight, rust wight...
#define MC_SHARPSHOOTER 5  // the archers: skeletal archer, kobold slinger
#define MC_HAZARD       6  // effect-riders: vipers, basilisks, wisps, slimes, bloatlings...
#define LIB_CLASS_COUNT 7
#define LIB_SPEC_COUNT  8  // special-effect species the library can catalog in-depth

// Kirby's Tablecloth copied powers (batch 109; PC::capeBuff). One at a time; a swallow
// with a power REPLACES the old. Effects live in the stat functions + applyPlayerAttackMods.
#define CAPE_NONE    0
#define CAPE_VENOM   1  // widow stalker / basilisk: landed melee blows envenom
#define CAPE_DASH    2  // any assassin: 'a' with no adjacent foe = a straight dash
#define CAPE_RUST    3  // rust wight: every landed blow shreds the target's evasion
#define CAPE_BRUTE   4  // ogre bruiser / cave troll: +50% power, -50% accuracy
#define CAPE_CRIT    5  // dark elf / dire shade: +15% crit chance
#define CAPE_EVA     6  // will-o'-wisp / wraith knight: +15% evasion
#define CAPE_DEF     7  // stone golem / titan: +15 defense
#define CAPE_MOVSPD  8  // hunting horror: +4 movement speed
#define CAPE_ATKSPD  9  // Bruce Willis: +4 attack speed
#define CAPE_DMG     10 // grass mud horse: +15 melee damage
#define CAPE_RNGSPD  11 // SpongeBob: +4 ranged attack speed
#define CAPE_RNGDMG  12 // C++ program: +15 ranged damage
#define CAPE_FIRE    13 // Durin's Bane: every landed melee blow sets the mark alight
#define CAPE_ALLSPD  14 // amazon lich queen: +2 to all three paces
#define CAPE_REFLEX  15 // b352 razorfiend: incoming arrows/bolts may swerve wide
#define CAPE_EXECUTE 16 // b352 gorecrow: bonus damage vs foes below half HP
#define CAPE_GRIP    17 // b352 pale strangler: every landed blow saps the target's speed
#define CAPE_LAST    CAPE_GRIP // the sidebar's clamp bound -- keep in step with the list

// typedef enum MonsterType {
//     Humanoid, Giant, Dragon
// } MonsterType;

class Entity {
    public:
        int row, col, speed, dead, HP; StatRange damage;
        long damageFlashUntil = 0; // wall-clock ms until which this entity flashes "hurt"
};

class Monster : public Entity {
    public:
        int traits, color; std::string name, description; int rarity; char symbol;
        int lastAttackTurn; // player-turn index of this monster's last hit on the PC (-1 = never)
        int lastAllyHitTurn;// batch 126: player-turn of its last blow on Partner Pikachu -- one
                            // per player turn, so no double-striker gets two swings at the partner
        int isBoss;         // the depth-9 boss; killing it wins the game
        int evasion;        // innate dodge: % chance to duck the PC's blow (offset by PC accuracy); 0 = never dodges
        int accuracy;       // subtracted from the PC's evasion% before their dodge roll (depth-scaled + optional ACC); 0 = none
        bool aware;         // has noticed the player and is hostile (gates Majora's Mask invisibility)
        long noticeFlashUntil; // wall-clock ms until which the red '!' "notice" alert shows over this monster
        int bossProps;      // depth-9 boss special-property bitmask (BOSS_* in GameConstants); 0 otherwise
        int invisible;      // BOSS_INVIS: currently phased out of sight (can't be seen/targeted)
        int frozen;         // the Aegis: this many of the monster's upcoming turns are skipped (no move/attack)
        int nettedTurns;    // b566 (a retiarius's net #34): rooted in the cords this many PLAYER actions --
                            // it cannot step (may still swing if adjacent; archers are muzzled entirely);
                            // ticks in the player postlude so a pair caught by one net frees at once
        bool jarHalfStep;   // b646 (owner round-53): the jar of sand's freeze STOPS ordinary monsters
                            // but only HALVES a guardian's pace -- this toggles each of its actions
                            // while the freeze burns, so it forfeits every other one. Transient.
        bool netStagger;    // b599 (owner round-47 #3): a netted foe forfeits every OTHER of its actions
                            // (this toggles each turn), which halves how often it can swing -- the cords
                            // foul the arms, so the net slows attack speed 50%. Transient (re-arms on load).
        int depthDmgApplied; // flat depth damage bonus baked into this monster's StatRange at spawn
                             // (scaleMonsters); killEntity backs it out to price the bounty
        int dazzled;        // Gold-Laced Chainmail flash: this many upcoming actions are blind
                            // erratic stumbles (can't shoot, can't step onto the player)
        int poisoned;       // poison dagger (branch offhand_mechanics): bleeds MONSTER_POISON_DMG
                            // at the start of each of this many upcoming actions (transient --
                            // deliberately not serialized; a save/load shakes the venom off)
        int fearTurns;      // bronze warhorn (branch offhand_mechanics): routed -- spends this many
                            // of its actions fleeing the player (transient, like poisoned)
        int burnTurns;      // set ALIGHT (batch 55: thrown torch / Wicked beam): burns burnDmg
                            // at the start of each of this many actions (transient, like poisoned)
        int burnDmg;        // HP each burn tick takes (batch 65: the thrown torch's little fire
                            // ticks softer than a fire arrow's; 0 falls back to BURN_DMG)
        int burnHotpot;     // batch 151: this burn is a hotpot-broth scald (the XXL Hotpot 'a'
                            // dump) -- drives the "couldn't handle the heat" kill line. Transient
                            // (not saved), cleared when the burn lapses or a fresh burn overrides.
        int bleedTurns;     // b277: a thrown glaive's gash -- bleeds bleedPerTurn at the start of
                            // each of this many actions (transient, like poisoned: a save/load
                            // staunches it; NOT serialized, so no save-layout change)
        int bleedPerTurn;   // ...the per-action toll: maxHP/GLAIVE_BLEED_DIVISOR, min 1, capped
                            // at GLAIVE_BLEED_CAP (300+ HP bleeds 10/turn, 150 HP bleeds 5)
        int fearFrozen;     // this frozen spell is the Aegis's TERROR (batch 69): drives the
                            // "shook off its fear" line when it lapses -- a Tyson stun stays
                            // silent (transient, like poisoned; the cyan tint keys off frozen)
        int guardAimR, guardAimC; // b756: a tile this guardian has MARKED and the player can see it
                            // mark -- the marble gargoyle's chosen landing spot, and (b757) the
                            // elven deadeye's ranged tile. -1 = nothing marked. Saved: a telegraph
                            // a reload erases is a telegraph the player never gets to answer.
        int libVerbUsed;    // b755: BITMASK of Great-Library verbs already spent on this body --
                            // bit0 the TANK joint-find (first blow of a fight), bit1 the HAZARD
                            // rebound. Saved: b708's rule is that a once-per-body budget a reload
                            // refunds is a budget the player gets twice.
        int libBaredTurns;  // b755: SPECTER verb -- actions this specter stays SOLID, its blows
                            // passing through no armor while the count runs (saved with the rest
                            // of the control layer)
        bool heraldCalled;  // b772: a HERALD shouts ONCE per life -- this is that latch. Zeroed in
                            // BOTH ctors and serialized (b708: control state a reload drops is
                            // refunded in the player's favour, and a re-shout is a free second wake).
        int glowTurns;      // phosphorescent splash (batch 55): drawn cyan THROUGH WALLS for this
                            // many of its actions -- nowhere to hide (transient)
        int artifactKind;   // AK_*: which artifact this guardian protects (AK_NONE = ordinary monster)
        bool guardHintShown;// the "This is a fearsome enemy..." banner has been shown for it
        bool disguised;     // Kohga only: currently lying on the floor as an item (off the entity grid)
        bool baitFlashed;   // b320: Kohga's costume already slipped (the one-time red blink of his
                            // bait item the first time it enters the player's sight); never saved --
                            // after a load the blink harmlessly re-fires once
        bool ambushSpent;   // b403 (owner): Kohga just sprung his bait sneakstrike -- his NEXT
                            // scheduled action is burned so that ambush IS his turn (a faster
                            // mimic used to get the free blow AND an immediate follow-up strike).
                            // Consumed once in the turn loop; transient, never saved.
        bool knowsFlier;    // b323: it KNOWS the player is airborne -- it saw the liftoff
                            // (INTELLIGENCE + sight) or got hit from the air. Intelligent knowers
                            // FLEE the flier; archer knowers shoot at -30 accuracy. Cleared for
                            // everyone on landing; transient, never saved
        bool knowsVeiled;   // b324: the One Ring's veil -- the player's own attack pinned them
                            // (struck, or watched the strike land): this monster hunts the unseen
                            // player for real. Cleared when the veil drops; transient, never saved
        bool perceptTold;   // b356: the "especially perceptive -- the mask does not fool it"
                            // warning has fired for this monster; transient, never saved (a
                            // reload may harmlessly re-warn once)
        bool roninParried;  // b326: the ronin shade has spent its once-per-body PARRY of a
                            // Majora's-Mask sneakstrike; transient, never saved (a load re-arms it)
        bool pinned;        // caught dead to rights (mimic inspection / dragonscale jaw): skips its
                            // actions and can't dodge until the player's next blow on it breaks the pin
        bool pinnedByJaw;   // batch 105: this pin is the dragonscale's CLAMP -- the breaking blow is
                            // guaranteed but lands CLEAN (no +GUARD_AMBUSH_BONUS_PCT rider). Transient.
        int maskStare;      // batch 105/b607: consecutive own-actions a monster has kept the masked
                            // player in view -- a THINKING one sees through at MASK_STARE_ACTIONS, a
                            // DULL one at MASK_STARE_DUMB_ACTIONS. Transient (deliberately not serialized).
        int maskMemory;     // b402 (owner): an INTELLIGENCE foe the masked player has HIT keeps the
                            // scent this many more of its own actions after losing sight (counts down
                            // in updateMonsterAwareness) instead of forgetting at once -- the Cloak's
                            // knowsFlier idea for the mask. Transient, never serialized.
        bool rememberTold;  // b442 (owner round-34): one-shot latch for the "X remembers your
                            // presence!" line -- set when a mask-memory/knows-flier foe holds the
                            // player through a sight break, cleared on regaining direct sight so a
                            // fresh break re-arms it. Transient, never serialized.
        bool friendly;      // batch 107: Partner Pikachu -- fights FOR the player. Never counts
                            // toward the floor clear, never targeted by the player, never dies
                            // (faints: dead=1 + PC::pikaHP=0 until fed). Serialized since vJ.
        int allyAggro;      // batch 107: actions left hunting the player's ALLY instead of the
                            // player (set by a thunderbolt; transient like poisoned)
        int guardState;     // per-kind scratch: gargoyle fly phase / hoarder drinks left / ronin stance /
                            // wraith strikes-this-turn / ringwraith+eye announce flags
        int guardState2;    // second scratch: hoarder spawn HP / lidless eye burns dealt
        int mkEngaged;      // b692 (owner round-57): Meta Knight has COMMITTED. He arrives with his
                            // sword levelled and does not move until the player closes to
                            // MK_ENGAGE_DIST; 0 = still standing his ground. Transient (a load
                            // mid-duel simply asks for the approach again), so no save break --
                            // and, b226/b584's lesson, zeroed in BOTH constructors.
        int guardAdjTurns;  // batch 154: Mewtwo -- consecutive actions the player has stood adjacent
                            // (it blinks away at 2); transient combat scratch, not saved
        int spectator;      // batch 158: this monster is watching the MkLeo match from the doorway
                            // (cheered once, won't enter/attack, plugs the exit); transient, not saved
        int slowTurns;      // Mike Tyson's Gloves: this many of its next actions run at half speed
        // b438 (owner round-33: spikeweed broke the no-damage-twice rule for the boss): the last
        // spike TILE that bit this monster and the player-turn it bit -- so the SAME tile can't
        // bill twice in one player-turn (a fast boss standing on spike), while DISTINCT tiles
        // each bite (an assassin dashing across a field). Transient, not saved.
        int spikeBitTile;   // encoded row*COLS+col, -1 = none
        int spikeBitTurn;   // totalPlayerTurns when spikeBitTile last bit
        // (b382: pinActions/pinImmune -- the b207 crossbow NAIL and its b377 refractory --
        // retired with the OVERWATCH rework.)
        bool burrSnagged;   // b380 (brigandine of burrs): this foe whiffed on the wearer and hangs
                            // caught on the weave -- every player attack tears +BURR_SNAG_DMG_PCT%
                            // until it lands a blow and rips free (transient, not saved)
        bool chargeStunned;   // b414 (coconut halves, owner: "the charge hit costs the player
                              // nothing"): the gallop just crashed into this foe -- its next
                              // answer dies unstruck (one blow; transient, not saved). b621
                              // renamed it from chargeStaggered: eating an action is a STUN;
                              // a STAGGER halves pace (slowTurns) and never skips a turn.
        int visionRange;    // Chebyshev sight radius (MONSTER_VISION_RANGE unless a guardian overrides)
        int guardItemIdx;   // guardian only: errorCheck index of the artifact it carries -- dropped
                            // on its cell when it dies (-1 = carries nothing)
        int worth;          // bounty basis fixed at spawn: sqrt(natural HP x natural mean damage),
                            // taken before depth scaling (0 = unset; killEntity falls back to damage)
        bool isShade;       // a restless spirit risen from this floor's dead (batch 42): gray,
                            // telepathic, half damage, pays NO bounty and spends no ledger
        int spawnHP;        // HP as spawned (post depth-scaling) -- what a shade rises with
        bool hordeHeld;     // PACK/horde monster that hasn't been attacked yet: holds inside its
                            // spawn room until the player strikes any of its kind (batch 44)
        bool noBounty;      // batch 81: pays NO gold on death and spends no floor ledger -- for
                            // endlessly-summoned bodies (the Jabberwock's minions) and the bloated
                            // hoarder's escorts, so a summon fountain can't be farmed for gold
        long questionFlashUntil; // wall-clock ms until which a blue '?' shows (it half-spotted a masked player)
        bool sawMaskedPlayer;    // currently sees a masked (invisible) player -- rising edge fires the '?' double-take
        bool hiddenDaggerOpened; // batch 93: per-foe "opener already spent" flag. b561 parked it (Gatito
                                 // era); b604 (round-48 #1) LIVE again -- the Gatito blade's first blow on
                                 // this foe is a sneakstrike, marked here so it fires once per body
        int gatitoTurns;         // b561 (a Gatito blade): blows this foe has traded with the wearer; at
                                 // GATITO_TURNS its next blow is parried + a perfect-crit riposte (transient)
        bool libSeen;            // batch 109 (Great Library): the ring's identify line has fired
                                 // for this monster (once per body; transient, never saved)
        // Ringwraith bend-restore (batch 93): when the wraith bends a mind it stores the pre-bend
        // speed/damage-base and exactly which traits it ADDED, so the wraith's DEATH can restore
        // every thrall to its normal state. preBentSpeed > 0 is the "is bent" marker.
        int preBentSpeed; int preBentDmgBase; int wraithAddedTraits;
        int wraithStripped;   // b581 (Witch-King #15): trait bits the mind-bend REMOVED (ERRATIC) --
                              // restored when the thrall is freed (parallels wraithAddedTraits)
        // Soul bleed (b321, The Soulsword): stacks/turns of the leaking soul, plus the stored
        // pre-bleed speed and damage base so the sapped stat is RESTORED when the bleed clots.
        // Serialized since vd (a mid-bleed save must not make the sap permanent).
        int soulTurns; int soulStacks; int soulPreSpeed; int soulPreDmgBase;
        bool spottedByPlayer;    // batch 75: currently in the PLAYER's view -- rising edge (out of
                                 // sight -> in sight) holds a brief focus beat (transient, never saved)
        // Short trail of recently-walked cells (row*COLS+col), a ring buffer, so a smart
        // monster that has lost the player wanders onto fresh ground instead of pacing.
        int trail[WANDER_TRAIL_LEN]; int trailHead; int trailLen;
        // b470 (owner round-35): a MULTI-CELL bloon body. A ZOMG fills a 2x3 block (6 cells),
        // a BFB a 1x2 (2 cells), so the player can't slip past it in a corridor -- it corks and
        // widens the hall as it marches. m.row/m.col is the FRONT-near anchor (the cell the
        // engine moves); the rest of the footprint is re-stamped around it each event
        // (restampAllBloons). All TRANSIENT (both ctors, NOT serialized -> no save break):
        // bodyFacing = the cardinal the front points (dir of travel); bodyR/C/Glyph = the cells
        // currently stamped (for clean clearing) and the char each draws; MOABs stay 1x1.
        int bodyR[6]; int bodyC[6]; char bodyGlyph[6]; int bodyCt; int bodyFacing;
        bool carriesShard; // b480 (owner round-36): the strongest monster on the Heart floor bears
                           // ONE jewel shard, dropped to the floor at its corpse (transient, both ctors)
        int frozenHeartDmg; // b595 (jar of sand #11): HP this monster has worn off the player over the
                           // current fight; when it EXCEEDS FROZEN_HEART_DMG_TRIP it trips the jar once,
                           // then holds a spent sentinel (-1) so this foe never freezes the floor again (b615).
                           // Transient (zeroed in both ctors, not serialized).
        Monster(int traits, int row, int col, int speed, std::string name, std::string description,
            int color, int HP, int rarity, char symbol, StatRange damage);
        // b226 (owner: "every monster on every layer was frozen -- they didn't move but they
        // did attack"): this ctor MUST zero every field the parameterized one does. It was
        // missing pinActions (a field since retired, b382), so the builtinMonsters() templates (built via `Monster m =
        // Monster()`) carried one garbage stack word into EVERY spawned copy for the whole
        // run -- a positive value read as a permanent b207 crossbow-nail (fights in place,
        // never steps). dead/HP/row/col/speed/damageFlashUntil were indeterminate too.
        Monster() {traits = -1; dead = 0; HP = 0; row = -1; col = -1; speed = 1;
            burrSnagged = false; chargeStunned = false; damageFlashUntil = 0;
            spikeBitTile = -1; spikeBitTurn = -1;
            lastAttackTurn = -1; lastAllyHitTurn = -1; isBoss = 0; evasion = 0; accuracy = 0; aware = false;
            noticeFlashUntil = 0; bossProps = 0; invisible = 0; frozen = 0; depthDmgApplied = 0;
            dazzled = 0; poisoned = 0; fearTurns = 0; burnTurns = 0; burnDmg = 0; burnHotpot = 0; fearFrozen = 0;
            glowTurns = 0; bleedTurns = 0; bleedPerTurn = 0;
            libVerbUsed = 0; libBaredTurns = 0; // b755 (and b584's standing lesson: BOTH ctors)
            guardAimR = -1; guardAimC = -1; // b756: nothing marked
            questionFlashUntil = 0; sawMaskedPlayer = false; spottedByPlayer = false; trailHead = 0; trailLen = 0;
            hiddenDaggerOpened = false; preBentSpeed = 0; preBentDmgBase = 0; wraithAddedTraits = 0; gatitoTurns = 0;
            soulTurns = 0; soulStacks = 0; soulPreSpeed = 0; soulPreDmgBase = 0;
            libSeen = false;
            artifactKind = AK_NONE; guardHintShown = false; disguised = false; baitFlashed = false;
            ambushSpent = false;
            knowsFlier = false; knowsVeiled = false; roninParried = false; pinned = false;
            perceptTold = false; heraldCalled = false; // b772 (b226/b584: BOTH ctors)
            pinnedByJaw = false; maskStare = 0; maskMemory = 0; rememberTold = false; friendly = false; allyAggro = 0;
            guardState = 0; guardState2 = 0; guardAdjTurns = 0; spectator = 0; slowTurns = 0; visionRange = MONSTER_VISION_RANGE;
            mkEngaged = 0; // b692: MUST be zeroed here too (b226/b584) -- garbage reads as COMMITTED
            guardItemIdx = -1; worth = 0; isShade = false; spawnHP = 0; hordeHeld = false; noBounty = false;
            nettedTurns = 0; netStagger = false; jarHalfStep = false; wraithStripped = 0; // b566/b599/b581/b646: MUST be zeroed here
            // too (b226 lesson) -- a garbage nettedTurns reads as a permanent net and freezes every copy
            frozenHeartDmg = 0; // b595 (#11): likewise -- garbage here would trip the jar on spawn
            bodyCt = 0; bodyFacing = 0; carriesShard = false;}; // b470/b480: transient
};

// one equipment slot for each: WEAPON, OFFHAND, RANGED, ARMOR, HELMET, CLOAK, GLOVES,
// BOOTS, AMULET, BELT (index 9 -- a light hangs there at full radius, passives dormant;
// batch 55), and two for RING. Holding a light in the OFF HAND instead wakes its passives
// and its 's' trick. The PC also gets carry slots; equipped items do not impact carry.
class PC : public Entity {
    public:
        Cell** visible; Item* equipment; Item* inventory; int itemCt; int visionDist; int currentRoom;
        int maxInventory;     // live pack capacity (starts INVENTORY_START, grows to INVENTORY_CAP via shop)
        int kills; int depth; // cumulative across levels, for the end-of-game stats screen
        int ammo;             // total ammunition (sum of ammoByType; kept for quick checks/display)
        int ammoByType[AMMO_TYPE_COUNT]; // shots held of each ammo type
        int activeAmmo;       // index of the ammo type currently loaded
        int gold;             // shop currency
        int maxHP;            // HP ceiling (raised by shop upgrades; starts at MAX_HP)
        int hpUpgradesBought, visionUpgradesBought; // shop upgrade counts (prices double per buy)
        int arrowUpgradesBought, boltUpgradesBought; // ammo restocks bought (prices scale additively)
        int sharpenBought, temperBought; // smith services bought (prices scale linearly; the bonus
                                         // lives on the honed item INSTANCE -- swapping gear abandons it)
        int packUpgradesBought; // +1 pack-slot upgrades bought (price DOUBLES per buy)
        // b390: staminaUpgradesBought (the sprint stamina upgrade, once serialized as v10) is
        // GONE with sprint -- its removal from the save block is this round's version break.
        int attackSpeed;      // three-way speed (batch 57): how fast the SWORD arm works --
                              // prices melee swings and every 's' verb in the event queue.
                              // Entity::speed stays the MOVEMENT speed. Recomputed alongside it
                              // (recomputePlayerSpeed); derived, so never serialized.
        int rangedSpeed;      // ...and the DRAW arm: prices shots alone. The bow's own SPEED
                              // die (the crossbow's negative crank) lands here and ONLY here --
                              // a slow windlass never drags the sword. Derived, never saved.
        int moveSpeedBase;    // b291: the gear-and-weight MARCH speed, captured in
                              // recomputePlayerSpeed BEFORE stance/sprint/haste/last-stand so
                              // it reflects the persistent build. Feeds playerEvasionPct
                              // (MOVE_SPEED_EVA_PER per point off BASE_PLAYER_SPEED). Derived,
                              // never serialized.
        bool freeShop;        // vestigial: the Heart-of-the-Ocean trade no longer grants a free shop (always false)
        int stunned;          // BOSS_STUN: this many upcoming player actions are skipped
        int bossStunChain;    // b399 (owner): consecutive player actions lost to a BOSS stun.
                              // A boss can't stun past BOSS_STUN_MAX_CHAIN in a row -- once the
                              // chain hits the cap the next boss stun is refused until the player
                              // gets a free action (which resets it). Transient (never serialized).
        int permaDamage;      // permanent flat attack bonus (Chug Jug); added to every attack
        int permaDefense;     // permanent flat defense bonus (Chug Jug); added to mitigation
        int permaSpeed;       // b362 (owner): permanent flat bonus to ALL THREE speeds (Chug
                              // Jug: +2 each, +1 if shared) -- added in recomputePlayerSpeed
                              // with the gear, so it feeds moveSpeedBase/evasion too. Saved (vf).
        int wukongTurns;      // b365: WUKONG'S BLESSING is lit -- this many player actions of
                              // guaranteed ignition for melee attackers (chainmail 'a'). Saved (vf).
        int wukongCooldown;   // b365: actions of cooling before the blessing can blaze again
                              // (ticks only while wukongTurns is 0). Saved (vf).
        bool clothShiny;      // b327: the tablecloth drank half the Chug Jug -- its feed and its
                              // copied powers run rich forever (see capeAmp). Serialized since vd.
        bool chugShared;      // b327: THIS jug's channel was shared with the cloth -- the
                              // completion applies HALF healing/effects, then clears this
        bool oneRingBound;    // the One Ring's curse is active: all ring slots are locked on
        int ringVeil;         // b324: the One Ring's veil is UP ('a' toggle): the player is half in
                              // the wraith-world -- unseen (+ONE_RING_VEIL_EVA_PCT evasion), the map
                              // gray, and the Ring drinking ONE_RING_VEIL_DRAIN HP per action.
                              // Serialized since vd.
        int deepVeil;         // b684 (owner round-56 #11): the shroud + the Ring. A kill taken with
                              // the veil UP while a reaper's shroud is worn wraps the player another
                              // layer in: nothing senses them at all -- not even the Ring's own
                              // presence broadcast, which is normally the price of wearing it. Ends
                              // when the veil drops or the player attacks. TRANSIENT (not saved --
                              // no break; a reload lands on an ordinary veil, which is the safe way
                              // to be wrong about it).
        int deepVeilTurn;     // the player-turn it was granted on, so the very blow that BUYS the
                              // layer is not also read as the attack that spends it
        bool burstingChugJug; // overhealed past maxHP by the Chug Jug; blocks further healing
        int kappalaTurns;     // remaining player turns of the Kappala's blood-rage (+dmg/+speed); 0 = inactive
        int kappalaStacks;    // Kappala kills feeding the current rage; each stacks +KAPPALA_BUFF_PCT% off base stats
        bool kappalaProc;     // a Kappala kill fired this turn; the main loop surfaces its message/sound once
        bool kappalaFarProc;  // b328: a kill spilled OUT OF REACH this turn -- the main loop voices
                              // "too far away to feed the Kappala" once (transient, never saved)
        bool kappalaCleanse;  // that kill OVERHEALED while poisoned: the surplus burned the venom
                              // out (batch 59) -- one extra message line rides the proc, then clears
        int cloakCooldown;        // batch 185 (owner): player actions before the Cloak of Levitation
                                  // flies again (was the once-per-layer bool cloakLevitationUsed --
                                  // same save slot; a legacy 0/1 reads as <=1 action of rest)
        bool cloakDeathSaveUsed;  // batch 81 (owner): the cloak's once-per-GAME death rescue -- a
                                  // lethal blow while it is worn leaves the wearer at 1 HP instead
                                  // of dead. Unlike the flight above it does NOT recharge on layer clear.
        int reaperTurns;          // batch 106 (a reaper's shroud): player actions of kill-wind left
                                  // (+move/+atk in recomputePlayerSpeed); each kill re-lights it.
                                  // Saved in the slot silhouetteUsed held (v18).
        int gatitoOpenerCd;       // RETIRED b710 (the settle went with b604's primary-weapon opener)
                                  // -- kept as an always-zero field, still written and read, so the
                                  // correction costs no second save break in as many rounds (vz/v59).
        int pixiEnchant;          // Pixilated Crossbow (b209): 0 unenchanted, 1 PIERCING IV,
                                  // 2 MULTISHOT (saved -- vZ)
        int tableState;           // b209/b213 enchanting table: 0 not yet risen, 1 standing,
                                  // 2 spent and gone (saved -- vZ)
        int tableDepth;           // b213 (owner): the table rises in the ARRIVAL room of the
        int tableRow, tableCol;   // floor the crossbow was first held on -- its floor + cell
                                  // (saved -- vZ)
        bool tableFound;          // b263 (owner): the player has LIT the table's cell since it
                                  // rose -- the '&' hides in remembered fog until then, but the
                                  // cell itself now stays remembered FLOOR (no tell-tale hole in
                                  // the map where it spawned). Saved (vb).
        bool crossbowPreloaded;   // b265 (owner): the Pixilated Crossbow's 'a' has a bolt racked
                                  // -- the NEXT shot looses at PIXI_PRELOAD_TIME_PCT of the draw.
        int crossbowPreloadAmmo;  // b488 (owner round-37): the AMMO_ type spent to rack that bolt
                                  // (transient, unsaved; -1 = none / an old save -> shot spends normally).
                                  // Saved (vb); colored ranged-speed readout while it holds.
        int arriveRow, arriveCol; // where the player ENTERED the current floor (the arrival
                                  // stair, or the run's first-light cell on floor 1) -- the
                                  // "spawn room" anchor the table placement reads (saved -- vZ)
        bool whistleUsed;         // batch 101 (vestigial since b558): the old whistle's per-floor
                                  // freeze flag; the jar of sand no longer reads it (kept for save layout)
        int frozenHeartTurns;     // b558 (a jar of sand's FROZEN HEART): player actions the whole floor
                                  // stays frozen; transient (not saved)
        bool frozenHeartFloorUsed; // b595 (#11): the jar's HP<=FROZEN_HEART_HP_FLOOR auto-activation has
                                  // fired on THIS floor already (reset on floor arrival; transient)
        int loiterRow, loiterCol; // b815 (owner round-79 #5): the LOITER WATCH. Where the player
        int loiterActions;        // settled, how many actions they have spent inside LOITER_RADIUS
        bool loiterRoused;        // of it, and whether the dead have started rising for it. Leaving
                                  // the circle quiets them and re-anchors. SAVED ('K'/v69): a reload
                                  // that reset the count would be the save-scum b708 exists to stop.
        int flying;           // Cloak of Levitation flight points left (>0 = airborne, OFF the entity grid;
                              // every airborne action -- move, hover, strike, shot -- spends one)
        int flightMeter;      // b323: the cloak's WIND (0..LEVITATION_RANGE). Liftoff flies on what's
                              // banked; grounded, +1 per CLOAK_METER_REGEN_ACTIONS actions; running it
                              // to 0 mid-flight collapses it (cloakCooldown = the 100-action lockout,
                              // after which it returns at FULL). Serialized since vd.
        int flightRegen;      // b323: grounded actions accumulated toward the next breath (0..4; vd)
        int poisonTurns;      // venom: lose VENOM_DMG HP at the end of each player turn while > 0; any food cures
        int harrierTurns;     // b794 (harrier's recurve): CONSECUTIVE steps taken with the bow in
                              // hand (capped HARRIER_SPOOL_STEPS; at cap the draw arm quickens).
                              // Same saved int b570 used -- only the meaning moved, not the layout.
                              // (= the bow's draw-speed bonus, added to the march in recomputePlayerSpeed);
                              // transient like blocking (reset to 0 on load), ticks in the player postlude
        int smokeTurns;       // smoke bomb: while > 0 no monster can see the player (attacking disperses it)
        int stoneTurns;       // b210 a stoneskin draught: +STONESKIN_DEF defense while > 0 (saved vZ)
        int quickTurns;       // b210 a quicksilver philter: +QUICKSILVER_EVA_PCT evasion while > 0 (saved vZ)
        int hasteTurns;       // draught of swiftness: +HASTE_SPEED_BONUS speed while > 0
        int chugging;         // Chug Jug channel: stages of drinking left (0 = not drinking); damage interrupts it
        int armorShred;       // CORROSIVE bites: flat defense lost (capped); recovers 1/action
        Entity* bladeGuard[2]; // Miyamoto's Daisho guards: the foe each blade (0 = Kanesada, 1 =
                               // Kunihiro) is parrying, set by the two-blade exchange and cleared
                               // at the player's next action (NULL = that blade is not guarding)
        bool daishoKatanaNext; // b572 (daisho DUAL TEMPO): the next bump strikes with the slow KATANA
                               // (true) or the fast WAKIZASHI (false); toggles each strike. Transient.
        int slowedTurns;      // the boxing kangaroo's blow: player speed halved for this many actions
        int blocking;         // off-hand block: 's' raised a shield -- incoming in-arc hits are
                              // cut by itemBlockPct and stripped of special effects. A STANCE
                              // since batch 72 (Plan A): it PERSISTS until lowered ('s' again),
                              // a ranged shot, an off-hand swap, or -- for the planted all-around
                              // shields -- any step. Costs weight-scaled sword-arm tempo (b177)
                              // while held (transient; never saved -- re-brace after a load)
        int blockDirR, blockDirC; // batch 54: the brace's FACING (unit deltas). The shield only
                              // answers attacks from the three tiles it is turned toward
                              // (attackerInBlockArc); all-around shields leave these 0. Transient
                              // like `blocking` -- cleared whenever the stance drops.
        int meteorBrace;      // batch 166 (owner): 'b' braces a shield OVERHEAD against Sturm's
                              // meteors -- it soaks its itemBlockPct off the blast but defends NO
                              // adjacent attacker (mutually exclusive with `blocking`; transient,
                              // never saved -- re-raise after a load)
        int guardWeakened;    // b282: a titan's smash has bent the braced frame -- the NEXT
                              // crusher blow tears the stance down (the b178 one-shot rip is
                              // now a two-beat telegraph). Cleared by a fresh brace and by the
                              // tear-down itself (transient, never saved)
        bool overwatchArmed;  // b382 (heavy crossbow): 'o' set the loaded bolt watching a lane --
                              // the FIRST foe to step into it takes the shot on ITS turn
                              // (overwatchTryFire). Held rests keep the set; any step or
                              // weapon-work drops it (transient, never saved; changeDepth clears)
        int overwatchDr, overwatchDc; // ...the watched lane's unit compass bearing
        Monster* evadePrimeMon; // batch 187: the foe whose blow the player just dodged -- open to
                                // the evade-counter (b376: the next attack on it CANNOT be dodged
                                // -- evadeCounterAimed; applyPlayerAttackMods spends it; b380: the
                                // burrs' bonus rides Monster::burrSnagged now, not this prime)...
        int evadePrimeLeft;     // ...for this many more player actions (the postlude burns it
                                // down; changeDepth clears it -- transient, never saved)
        int hornCooldown;     // bronze warhorn: player actions left before it can sound again
                              // (ticks in the main loop; transient like blocking, never saved)
        int rodCooldown;      // thunderclap rod (batch 138): player actions before it recharges;
                              // ticks with hornCooldown, transient (never saved), same as the horn
        int netCooldown;      // b374 (a duelist's net 's'): actions before the cord is rewound;
                              // ticks with hornCooldown, transient like it
        int lightCooldown;    // held light's 's' trick (batch 55): player actions before the one
                              // light in hand can perform again (shared -- only one can be held;
                              // the thrown torch is exempt). Ticks with hornCooldown; transient.
                              // The Wicked Lasers NOVA ('a', batch 105) shares this clock too.
        int venomCoatHits;    // batch 105 (poison dagger 's' at empty air): landed sword-arm
                              // blows left that carry the coat's venom. Transient, never saved.
        int chargeSteps;      // a pair of coconuts (batch 106): consecutive same-direction
        int chargeDr, chargeDc; // grounded strides, and the line they run (unit deltas).
                              // Transient like blocking -- a load starts the run over.
        bool serpentCoil;     // b336 (ring of the coiled serpent, on the b259 stoodGround
                              // machinery): an action that neither moved nor swung coiled
                              // the ring; the next blow spends it, a step drops it.
                              // Transient, never saved.
        int stillTurns;       // b573 (boots of the unmoved #25): consecutive actions the player has NOT
                              // moved (reset to 0 on any step); >1 sharpens aim by BOOTS_UNMOVED_ACC. Transient.
        int stompStride;      // b574 (stomping boots #26): strides taken toward the next STOMP; at
                              // STOMP_STRIDE_INTERVAL the landing stuns+routs adjacent foes. Transient.
        int wickLeechIdx;     // crown_ascent_v2 (Wick Leech): d->monsters index of the leech
                              // latched on the light, -1 = none. TRANSIENT (a load drops the
                              // latch; the standing leech simply settles again next action) --
                              // the load epilogue resets it beside evadePrimeMon.
        int mistHaze;         // b777 (Mistwalker's mantle, owner round-71 #5): player actions the haze
                              // stays armed. Set to MIST_HAZE_TURNS by BREAKING CONTACT -- a step that
                              // took you out of the reach of a foe that had you -- and spent whole by
                              // the blow it eats. Transient like serpentCoil/stillTurns: a reload
                              // starts you unhazed, which can only ever cost the player, never gift
                              // them, so b708's no-refund rule is satisfied without a save break.
        int mistSpentCd;      // b794 (owner round-76, the kiting fix): player actions until a SPENT
                              // haze may re-arm (MIST_REARM_ACTIONS at the spend). Transient like
                              // mistHaze and for the same reason -- a reload can only cost you.
        int lastActionKind;   // b758: the ACT_* kind of the player's previous resolved action, so the
                              // ronin shade can READ them -- repeat yourself and it is already there.
                              // Saved: the read is the fight, and a reload must not blank it.
        int strafing;         // b753: Mike Tyson's Gloves -- 1 while the LAST action was a circling
                              // step (shadow footwork at 1.5x pace). b363 made the buff deliberately
                              // secret; the owner asked for it on the sidebar, so it needs a flag to
                              // read. Cleared by any action that is not a circling step. Transient:
                              // a reload starts you flat-footed, which is the honest default.
        int skirmishStacks;   // b577 (skirmisher's greaves #7): MOMENTUM stacks (0..SKIRMISH_STACK_MAX) --
                              // a step in a fight adds one, a still turn sheds one; each = +1 atk/rng
                              // speed + SKIRMISH_DMG_PER melee damage. Transient (reset to 0 on load).
        bool stoodGround;     // b373 (bastion plate): the just-resolved player action was
                              // anything but a step (set at the pricing block) -- the plate
                              // braces +BASTION_BRACE_DEF while it holds. Transient, never saved.
        int pikaHP;           // batch 107 (Partner Pikachu): his canonical HP, carried across
                              // floors and saves (the live 'p' mirrors it). 0 = fainted.
        int pikaChug;         // b744 (owner round-63 #22): 1 once Partner Pikachu has drunk the
                              // Chug Jug. PERMANENT and saved -- it raises his ceiling by
                              // CHUG_PIKA_MAXHP (pikaMaxHP), adds CHUG_PIKA_DMG to every bolt,
                              // cuts CHUG_PIKA_DEF off every blow aimed at him, draws his sprite
                              // BOLD and gives his status check its own line. THE ROUND-63 SAVE BREAK.
        int pikaBuffTurns;    // b580 (#30): player actions of Pikachu's CHEF'S SPECIAL surge left
                              // (fed a special-meal serving) -- his zap hits harder + always paralyzes. Transient.
        int prevRow, prevCol; // batch 126: the tile the player just stepped OFF -- Partner
                              // Pikachu heels into it so he follows directly behind, never
                              // askew (transient; -1 until the first move, not serialized)
        int pikaReturned;     // batch 126: 1 while Pikachu is stowed in the ball by unconventional
                              // travel (flight); he stays in until the player lands AND presses 'a'
        int pikaAttacking;    // batch 127: 1 while Pikachu is in ATTACK MODE ('s' toggles it) --
                              // he autonomously kites pikaTarget at range, zapping and backing off
        Monster* pikaTarget;  // batch 127: the foe he is harrying (transient; cleared when it dies,
                              // leaves the player's sight, or the floor changes -- never serialized)
        int glaiveOut;        // batch 107 (Glaive Lord's Quartet): the fourth glaive lies on
                              // some floor ("Fallen glaive"); the throw is locked until fetched
        int potServings;      // batch 107 (XXL Hotpot Bowl): servings simmering in the pot
        int potEvilServings;  // b496 (owner round-37): servings of SUPER-EVIL SOUP floating on top of
                              // the broth (from Dubious food) -- inedible, but a doubled scald or a
                              // corrosive floor-slosh. Transient (unsaved) -> no save break.
        int potServingVal[POT_SERVING_VAL_SLOTS]; // batch 172: each serving keeps ITS OWN heal value,
                              // eaten FIFO (replaces the pooled potBank whose average let a
                              // weak find water down banked beef; serving = own value x bonus)
        int potStreak;        // ...foods added since the last sitting (drives the bonus)
        int potBuffTurns;     // ...special-meal player actions left (0 = none)
        int potBuffKind;      // ...which stats surged: BITMASK bit0 dmg / bit1 def / bit2 speed / bit3 acc (b146)
        int potBuffPct;       // ...the surge size in % (b146: chef's 50 / critic's 100 / Ratatouille 150)
        // --- batch 109 (owner spec): five artifacts -----------------------------------
        int bubbleHP;         // shield-bubble armor: absorb pool left (saved). 0 while popped.
        int bubbleDown;       // ...actions until the popped bubble reboots at FULL (saved)
        int bubbleCalm;       // ...actions since the last hit taken (drives regen; transient)
        int bubbleUp;         // ...batch 111: the bubble is RAISED ('a' toggles). It only
                              // absorbs while up and only regens while down. Transient like
                              // blocking -- a load starts lowered.
        int bubbleLock;       // ...shieldstun: this many player actions must pass before the
                              // raised bubble may be toggled off (set by hits; transient)
        int bubbleStruck;     // ...owner: the raised bubble caught a blow since the last player
                              // action -- suppresses that turn's held-decay (transient, per-tick),
                              // and b752's PARRY WINDOW: lowering the bubble while this is set is a
                              // perfect shield rather than an ordinary drop
        int bubbleParryDmg;   // ...b752: what the bubble spent on the blow now inside that window,
                              // refunded on a parry (saved -- a window a reload must not re-open)
        Monster* bubbleParryFoe; // ...b752: who threw it, to stagger on the parry. Transient like
                              // pikaTarget: a pointer is never serialized, so a reload simply
                              // parries nobody (the refund still lands)
        int capeBuff;         // Kirby's Tablecloth: the copied power (CAPE_*; saved). Dormant
                              // whenever the cloth itself isn't worn.
        Item* clothFood;      // batch 131: Kirby's Tablecloth's food bank -- every edible picked
        int clothFoodCt;      // up while it is worn is stashed here (up to CLOTH_FOOD_MAX) and
                              // eaten back out via 'a'. Heap array (new'd in the ctor); saved.
        int comboHits;        // the Sensei's Wraps: landed hits since the last MISS (saved;
                              // +1%/hit damage, bonus capped at COMBO_CAP_PCT)
        int libKills[LIB_CLASS_COUNT]; // Great Library: kills catalogued per monster class
                              // while the ring is worn (saved; buff stacks cap LIB_STACK_CAP)
        int libSpecKills[LIB_SPEC_COUNT]; // ...kills per special-effect species (saved;
                              // at LIB_SPEC_KILLS the trick is cataloged and AVOIDED entirely)
        bool mineUsed;        // batch 112 (Spikeweed Shoes): this floor's potato mine has
                              // been planted; re-arms (false) on every floor arrival (saved)
        int goldWarp;         // b261 (gilded doppelganger): stacked gold-warp -- the map
                              // LIES while it holds (Render), fed by hits on the guardian
                              // or its copies, bled one per non-hitting action. Saved (vb).
        int pcBurnTurns;      // batch 116 (the Buldak): the PLAYER is on fire -- loses
                              // BULDAK_FIRE_TICK HP at the end of each of this many player
                              // actions (saved; the bowl's water or a stair douses it)
        int scaldLocked;      // batch 116: the pot-dump's spice lock -- armor/helmet/
                              // gloves/boots slots refuse to equip until the bowl is
                              // picked up (or the floor is left). Saved.
        int coPoints;         // Nell's CO Charm: meter 0..CO_POINTS_MAX (saved)
        int coKillPar;        // ...kill parity toward the next point (every 2nd kill; saved)
        int coDmgBank;        // ...damage taken toward the next 10%-of-max-HP point (saved)
        int coActive;         // ...CO POWER actions left (x1.5 every stat; saved)
        // b390: sprintTurns (the 'S' speed-burst counter, never saved) removed with sprint.
        // b750 (owner round-65): Sonic's Blue High-Tops MOMENTUM, replacing batch 63's speed pin
        // (doubleStepRef and applyDoubleStepPace retired with it). Every SONIC_STEPS_PER_STACK
        // strides along one unbroken line adds a stack; any turn-consuming action that is not a
        // stride sheds one. All three saved -- b708's rule is that a reload may not quietly reset
        // a live buff, and a run built over twenty tiles is exactly that.
        int sonicStacks;      // ...+1 to all three paces each (0..SONIC_STACK_MAX)
        int sonicDirR, sonicDirC; // ...the direction of the run in progress (0,0 = not running)
        int sonicHalf;        // ...strides banked along the current line toward the next stack
        int jewelShards;      // Heart-of-the-Ocean floor: jewel fragments collected (sidebar counter,
                              // bypasses the 10-slot pack; fuse into the Heart when the layer clears)
        int shardWeight;      // carried weight those shards add (their fraction of the Heart's weight)
        long lowHpFlashUntil; // wall-clock ms until which the sidebar HP readout flashes red
        bool lowHpWarned;     // the low-HP alarm has fired for the current dip (re-armed on recovery)
        bool torchHeatOff;    // b407 (owner): the Wicked Lasers beam's passive sear is dialed OFF --
                              // offered when the mask meets the torch (the beam's alert breaks
                              // stealth); toggled back on from the artifact 'a' menu. Transient
                              // (NOT saved -- a reload defaults the heat back ON, re-offered on equip).
        // b784 (owner round-75, the shop's unseen-ware preview): the SEEN ledger -- 1 per catalog
        // template the player has ever held, worn, or read on an inspect page this run. Keyed by
        // the template's position in Dungeon::errorCheck (catalog order; stable within a build --
        // a save break re-keys it, which is fine: it is knowledge, not power). Saved ('J'/v68);
        // the postlude sweep in runGame is the single marking funnel, plus the inspect pages.
        unsigned char tplSeen[TPL_SEEN_MAX];
        PC(int r, int c, const Dungeon& d);
};

void placeMonsters(Dungeon& d);
// True if the named artifact (matched by cleanName, e.g. "The Kappala") occupies any equip slot.
bool playerHasEquipped(const PC& pc, const char* name);
bool playerHasSpelunkerTrio(const PC& pc); // b565 (#11): prospector gloves + guild signet + headhunter helm
bool playerCarriesOneRing(const PC& pc);   // b677 (#4): the Ring worn OR packed -- the silent shade-ward
// b652 (owner round-53): the crimson war-cloak's WARLUST -- how many foes are BOTH lit in the
// player's own vision and already aware of them (the old count took every aware body on the
// floor, so a telepath two rooms away or a stair-landing woke the cloak with nothing in sight).
// crimsonWarlustPct turns that count into the damage % the challenge is paying.
int crimsonWarlustStacks(const Dungeon& d);
int crimsonWarlustPct(int stacks);
bool clothHoldsBowl(const PC& pc); // b354: the XXL Hotpot Bowl rides in the tablecloth's bank
// b323: the bloon family (ZOMG/BFB/MOAB) -- mass, not eyes; they hit fliers and never miss.
bool monsterIsBloon(const Monster& m);
// The Soulsword's magic amplifier (b321): x1.25 to amulet/ring-slot contributions while the
// blade is wielded. soulAmp passes `v` through untouched for every other slot / weapon.
bool soulswordMagicActive(const PC& pc);
bool soulMagicSlot(int slot);
int soulAmp(const PC& pc, int slot, int v);
int capeAmp(const PC& pc, int v);     // b327: a shiny tablecloth doubles its copied powers
bool isPikaBall(const Item& it);      // batch 125: the "Mysterious Pokeball"/"Partner Pikachu's Pokeball"
bool pikaBallEquipped(const PC& pc);  // batch 125: that ball riding the off hand
// b744 (owner round-63 #22): Partner Pikachu's CEILING. PIKA_HP_MAX is his base; a partner who
// has drunk the Chug Jug carries CHUG_PIKA_MAXHP more of it, permanently. Every heal cap and
// every "x/y HP" readout asks this rather than the constant, so the glow shows in his numbers.
int pikaMaxHP(const PC& pc);
int killEntity(Entity* dead, Dungeon* d); // returns the gold bounty awarded
// b724 (owner round-63 #1): the one body an airborne player cannot see -- whatever stands on
// the tile directly BENEATH the disc. The flying '@' is drawn by coordinate and paints over the
// entity grid, so a wanderer that strolls under the cloak is completely hidden, and the '5'
// hover strike (the cloak's whole offensive payoff) had no tell at all. Returns that live
// hostile, or NULL. Friendlies, the Shopkeeper and a still-disguised mimic are glide-over
// bodies -- the airborne resolution refuses to strike them -- so they are never "beneath".
Monster* bodyBeneathFlier(const Dungeon& d);
void kappalaDrink(Dungeon* d); // b328: the full blood-drink (heal/cleanse/rage) -- an adjacent
                               // kill grants it in killEntity; treading a bloodstain grants it too
int monsterEffort(const Monster& m); // bounty basis: sqrt(HP x mean damage) -- call at spawn, pre-depth-scaling
void removeInventoryItem(PC* pc, int index);
int calculateDamageToMonster(const PC& pc, bool ranged, bool bareHand = false); // ranged & melee use separate weapons; bareHand = a hand-flung knife ignores the drawn bow (b465)
// Miyamoto's Daisho, per-blade (batch 83): katana = the weapon's DAMAGE die, wakizashi = a
// separate hardcoded 45+3d5; both add the same fists/perma/worn-gear a normal swing gets.
int daishoBladeDamage(const PC& pc, bool katana);
// Off-hand strike ('s') damage (branch offhand_mechanics): the blade's OWN die plus worn
// boosts that aren't a hand weapon (rings/amulets/gloves/...). The main weapon, the bow,
// and the player's unarmed base all stay out of it -- the stab is the dagger's, not yours.
int calculateOffhandDamage(const PC& pc);
// defensePct scales how much of the player's defense the blow respects (100 = all of it;
// a SPECTRAL blow passes only SPECTRAL_DEF_PCT).
int calculateDamageToPlayer(const Entity& monst, const PC& pc, int defensePct = 100);
// b560: the player's CURRENT expected melee damage (fists + melee gear + % buffs). Defined in
// TurnSupport.cpp; declared here so the Roman breastplate's def=melee/2 can read it from the
// combat calc, the sidebar, and inspect (also declared in TurnInternal.hpp for the turn files).
int expectedMeleeDamage(const PC *pc);
// Player's total chance (percent, 0..EVASION_CAP_PCT) to completely avoid an incoming hit,
// summed from the evasion stat of every equipped item. inBlockArc: whether the attack comes
// at the braced shield's facing (batch 54) -- a block-gated dodge die (the mind's eye) only
// joins the roll for attacks the shield is actually turned toward. Non-combat callers (HUD,
// debug) leave it true and see the full braced potential.
// b622 (owner round-50 #3): `rolled` draws each worn piece's evasion FRESH from its range --
// what every real dodge check passes. The readouts (sidebar, shop, debug) leave it false and
// get the AVERAGE, so the number on screen is the promise, not a flicker.
int playerEvasionPct(const PC& pc, int attackerAccuracy = 0, bool inBlockArc = true, bool rolled = false);
// b336 (a duelist's locket): +DUELIST_EVA_PCT against melee while EXACTLY one live foe
// (not a friend, an illusion, or a still-disguised mimic) stands within reach; else 0.
// Added on top of playerEvasionPct at the melee dodge sites, inside their 0..90 clamps.
int duelistEvaBonus(const Dungeon& d);
bool duelistDueling(const Dungeon& d); // b576 (#32): exactly one foe in the 3x3 + locket worn
// Batch 54: true if a braced off-hand blocker answers an attack coming from (ar,ac) -- the
// shield covers the three tiles of its facing (dot of the attack's unit offset with the
// brace direction >= 1); the all-around shields (itemBlocksAllAround) cover every side.
// False whenever the player isn't blocking or the off-hand isn't a blocker at all.
// (Lives here since batch 74: the AI's shield-flanking and the VOLATILE burst mitigation
// need the same geometry the turn engine uses.)
bool attackerInBlockArc(const PC &pc, int ar, int ac);
// Batch 61: accuracy is split like damage -- melee (default) ignores the RANGED slot's HIT
// die; ranged=true counts the bow plus only itemBoostsRanged gear (rings/amulets).
// b622: `rolled` draws each worn piece's accuracy fresh (every attack); false = the average.
int playerAccuracy(const PC& pc, bool ranged = false, bool rolled = false);
// b746 / b778: the moonsteel longsword is held AND no Light is carried in either slot that can
// hold one (off hand, belt). The one condition behind both of the blade's effects -- the accuracy
// bonus in playerAccuracy and the undodgeable swing in rollMonsterDodge. Melee-vs-ranged is the
// caller's gate, not this predicate's: a bow aims with eyes whatever the sword is doing.
bool moonsteelUnlit(const PC& pc);
// Precision crits (batch 46): percent chance a player attack lands critical (+CRIT_BONUS_PCT%
// damage) -- playerAccuracy / CRIT_ACC_DIV, capped at CRIT_CAP_PCT. Accuracy's second job, so
// HIT gear pays off against zero-dodge brutes and the accuracy-immune boss alike.
int playerCritPct(const PC& pc, bool ranged = false);
int monsterDodgePct(const Monster& m, const PC& pc, bool ranged = false, bool rolled = false);
// Batch 109 (the Ring of the Great Library): a species' class (MC_*; MC_NONE for the
// boss, guardians, and the friendly partner -- shades classify as their living species).
int monsterClassOf(const Monster& m);
const char* monClassName(int mc);
// Stacks the worn ring holds against this monster's class (0 unless worn and classed).
int libStacksVs(const PC& pc, const Monster& m);
// b583 (owner round-45 #42b): the class this foe belongs to IF the worn ring has MASTERED it
// (its card is full, LIB_STACK_CAP kills) -- else -1. A mastered class can't dodge the player's
// blows and every hit against it finds a vital (a guaranteed critical).
// b755: is this class's card FULL, i.e. has its VERB woken? (Replaces libMasteredClass, whose
// "mastered = undodgeable" payoff was retired as an anti-button.)
bool libVerbUnlocked(const PC& pc, int monsterClass);
bool libVerbVs(const PC& pc, const Monster& m);
// Index into PC::libSpecKills for a special-effect species (-1 = no tracked trick), and
// whether the worn ring has already cataloged that trick (>= LIB_SPEC_KILLS kills).
int libSpecIndexOf(const Monster& m);
bool libSpecCataloged(const PC& pc, const Monster& m);
// True while Majora's Mask is worn: monsters that haven't noticed the player can't see them.
bool playerMaskInvisible(const PC& pc);
// Records that a monster walked onto (row,col) in its short wander trail, and reports
// whether a cell is already in that trail. Used so smart monsters sweep fresh ground.
void pushMonsterTrail(Monster* m, int row, int col);
bool monsterTrailHas(const Monster& m, int row, int col);
// Recomputes pc->speed from base + equipped SPEED bonuses - equipped weight penalty.
// Call after any equip/unequip so a heavier loadout always means fewer turns.
void recomputePlayerSpeed(PC* pc);

#endif