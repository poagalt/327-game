#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <ncurses.h>

#include <string>
#include "Entities.hpp"
#include "GeneralUtil.hpp"
#include "MapComponents.hpp"
#include "GameConstants.hpp"
#include "DebugLog.hpp"
#include "Guardians.hpp" // batch 115: killEntity splits a popped ZOMG/BFB (bloonSplit)
#include "TurnInternal.hpp" // b759: the kill ledger turns the Keeper of the Archives' page
#include "Render.hpp"    // b634: the shrike's charm voices its rout on the passive feed
#include "Ascent.hpp"    // crown_ascent_v2: the ascent pays no bounty (one gate, in the funnel)

// b500: recomputePlayerSpeed weighs simmering hotpot servings only while the bowl is carried.
// playerCarriesBowl lives in the turn-files seam (TurnInternal.hpp); forward-declare it here.
bool playerCarriesBowl(const PC *pc);
// b647: Meta Knight's bullet hell runs on the wall clock and lives in the turn-files seam
// (TurnInternal.hpp); forward-declare its shutdown here, the way playerCarriesBowl is done.
void mkCloseBulletHell(Dungeon *d, const char *why);


PC::PC(int r, int c, const Dungeon& d) {
    speed = 10; attackSpeed = 10; rangedSpeed = 10; moveSpeedBase = 10; row = r; col = c;
    visible = (Cell**) mallocPlus(ROWS * sizeof(Cell*));
    for (int i = 0; i < ROWS; i++) {
        visible[i] = (Cell*) mallocPlus(COLS * sizeof(Cell));
    }
    dead = 0;
    damage = StatRange(1, 3); HP = MAX_HP; maxHP = MAX_HP; itemCt = 0; // b622: the bare fist is 1..4
    // new[] (not malloc) so each Item's std::string members are constructed -- the
    // pickup/equip copy-assigns into these slots, which is UB (segfault) on raw malloc.
    equipment = new Item[EQUIP_SLOTS]; inventory = new Item[INVENTORY_CAP];
    clothFood = new Item[CLOTH_FOOD_MAX]; clothFoodCt = 0; // batch 131: Kirby's Tablecloth bank
    maxInventory = INVENTORY_START; packUpgradesBought = 0; // b390: staminaUpgradesBought removed w/ sprint
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        equipment[i].type = NONE;
    }
    currentRoom = -1;
    visionDist = BASE_VISION;
    kills = 0; depth = 1;
    for(int i = 0; i < AMMO_TYPE_COUNT; i++) ammoByType[i] = 0;
    ammoByType[AMMO_ARROW] = STARTING_AMMO;
    ammo = STARTING_AMMO;
    activeAmmo = AMMO_ARROW;
    gold = STARTING_GOLD;
    hpUpgradesBought = 0; visionUpgradesBought = 0; arrowUpgradesBought = 0; boltUpgradesBought = 0;
    sharpenBought = 0; temperBought = 0;
    freeShop = false;
    stunned = 0; bossStunChain = 0; permaDamage = 0; permaDefense = 0; permaSpeed = 0; wukongTurns = 0; wukongCooldown = 0; oneRingBound = false; ringVeil = 0; deepVeil = 0; deepVeilTurn = -1; burstingChugJug = false;
    clothShiny = false; chugShared = false;
    kappalaTurns = 0; kappalaStacks = 0; kappalaProc = false; kappalaFarProc = false; kappalaCleanse = false; cloakCooldown = 0; cloakDeathSaveUsed = false; flying = 0;
    flightMeter = LEVITATION_RANGE; flightRegen = 0; // b323: the cloak arrives with a full wind
    pixiEnchant = 0; tableState = 0; tableDepth = 0; tableRow = 0; tableCol = 0; // b209/b213:
    tableFound = false;                                      // b263: discovery flag
    crossbowPreloaded = false;                               // b265: the crossbow preload
    crossbowPreloadAmmo = -1;                                 // b488: which ammo was racked (transient)
    arriveRow = 0; arriveCol = 0;                            // the Pixilated Crossbow's book
    poisonTurns = 0; harrierTurns = 0; smokeTurns = 0; hasteTurns = 0; chugging = 0; armorShred = 0;
    stoneTurns = 0; quickTurns = 0; // b210: the tactical bottles
    bladeGuard[0] = NULL; bladeGuard[1] = NULL; daishoKatanaNext = false; // b572: first daisho bump is a waki jab
    slowedTurns = 0; blocking = 0; blockDirR = 0; blockDirC = 0; meteorBrace = 0; evadePrimeMon = NULL; evadePrimeLeft = 0; overwatchArmed = false; overwatchDr = 0; overwatchDc = 0; hornCooldown = 0; rodCooldown = 0; lightCooldown = 0; venomCoatHits = 0; jewelShards = 0; shardWeight = 0;
    sonicStacks = 0; sonicDirR = 0; sonicDirC = 0; sonicHalf = 0; // b750: no run under way
    netCooldown = 0; // b374: the net verb off-hand cooldown (transient)
    guardWeakened = 0; // b282: transient like the block flags -- never saved
    whistleUsed = false; reaperTurns = 0; frozenHeartTurns = 0; frozenHeartFloorUsed = false;
    loiterRow = row; loiterCol = col; loiterActions = 0; loiterRoused = false; // b815
    gatitoOpenerCd = 0; // retired b710: never set again, still serialized (see Entities.hpp)
    chargeSteps = 0; chargeDr = 0; chargeDc = 0;
    pikaHP = PIKA_HP_MAX; glaiveOut = 0; prevRow = -1; prevCol = -1; pikaReturned = 0;
    pikaAttacking = 0; pikaTarget = NULL;
    potServings = 0; potStreak = 0; potBuffTurns = 0; potBuffKind = 0; potBuffPct = 0;
    pikaBuffTurns = 0; // b580 (#30): Pikachu's chef's-special surge (transient)
    pikaChug = 0;      // b744 (#22): the Chug Jug has not been drunk (PERMANENT once set; saved)
    for(int i = 0; i < POT_SERVING_VAL_SLOTS; i++) { potServingVal[i] = 0; } // b496: zero all serialized slots
    for(int i = 0; i < TPL_SEEN_MAX; i++) { tplSeen[i] = 0; } // b784: nothing has been seen yet (saved)
    potEvilServings = 0; // b496: no super-evil soup yet (transient)
    bubbleHP = SHIELD_BUBBLE_MAX; bubbleDown = 0; bubbleCalm = 0; bubbleUp = 0; bubbleLock = 0; bubbleStruck = 0;
    bubbleParryDmg = 0; bubbleParryFoe = NULL; // b752: no parry window open
    capeBuff = CAPE_NONE; comboHits = 0;
    for(int i = 0; i < LIB_CLASS_COUNT; i++) { libKills[i] = 0; }
    for(int i = 0; i < LIB_SPEC_COUNT; i++) { libSpecKills[i] = 0; }
    mineUsed = false; pcBurnTurns = 0; scaldLocked = 0; serpentCoil = false; goldWarp = 0;
    stoodGround = false; // b373: the bastion plate's brace flag (transient)
    stillTurns = 0;      // b573: consecutive stood-still actions (boots of the unmoved)
    stompStride = 0;     // b574: strides toward the next stomping-boots STOMP
    wickLeechIdx = -1;   // crown_ascent_v2: nothing pale has settled on the lamp
    mistHaze = 0;        // b777: the Mistwalker's mantle is unarmed until you break contact
    mistSpentCd = 0;     // b794: ...and its spent-haze re-arm cooldown starts clear
    lastActionKind = 0;  // b758: ACT_MOVE -- nothing read off the player yet (the ACT_* names
                         //       live in the turn seam, which Entities does not include)
    strafing = 0;        // b753: not circling anyone yet
    skirmishStacks = 0;  // b577: skirmisher's-greaves momentum stacks
    torchHeatOff = false; // b407: the Wicked Lasers beam sear starts ON (transient, never saved)
    coPoints = 0; coKillPar = 0; coDmgBank = 0; coActive = 0;
    lowHpFlashUntil = 0; lowHpWarned = false;
    damageFlashUntil = 0;
    for(int i = 0; i < ROWS; i++) {
        for(int j = 0; j < COLS; j++) {
            visible[i][j] = init_cell(-1, -1, ' ', UNSEEN_HARDNESS, NULL);
        }
    }
}

Monster::Monster(int traits, int row, int col, int speed, std::string name, std::string description,
    int color, int HP, int rarity, char symbol, StatRange damage) : traits(traits), name(name), description(description),
        color(color), rarity(rarity), symbol(symbol)
{
    this->HP = HP; this->row = row; this->col = col; this->speed = speed; this->damage = damage;
    dead = 0;
    lastAttackTurn = -1;
    lastAllyHitTurn = -1;
    isBoss = 0;
    evasion = 0; // overwritten from the template's DODGE die by builtinMonsters() when present
    accuracy = 0; // overwritten from the optional ACC field + depth scaling at spawn
    aware = false; noticeFlashUntil = 0; bossProps = 0; invisible = 0;
    frozen = 0; depthDmgApplied = 0; dazzled = 0; poisoned = 0; fearTurns = 0;
    burnTurns = 0; burnDmg = 0; burnHotpot = 0; fearFrozen = 0; glowTurns = 0;
    libVerbUsed = 0; libBaredTurns = 0; // b755: no library verb spent on this body yet
    guardAimR = -1; guardAimC = -1;      // b756: no telegraphed tile
    bleedTurns = 0; bleedPerTurn = 0;
    questionFlashUntil = 0; sawMaskedPlayer = false; spottedByPlayer = false;
    hiddenDaggerOpened = false; preBentSpeed = 0; preBentDmgBase = 0; wraithAddedTraits = 0; wraithStripped = 0; gatitoTurns = 0;
    soulTurns = 0; soulStacks = 0; soulPreSpeed = 0; soulPreDmgBase = 0;
    libSeen = false;
    artifactKind = AK_NONE; guardHintShown = false; disguised = false; baitFlashed = false;
    ambushSpent = false;
    knowsFlier = false; knowsVeiled = false; roninParried = false; pinned = false;
    perceptTold = false; heraldCalled = false; // b772 (b226/b584: BOTH ctors)
    pinnedByJaw = false; maskStare = 0; maskMemory = 0; rememberTold = false; friendly = false; allyAggro = 0;
    nettedTurns = 0; // b566 (owner round-45 #34): actions left rooted in a retiarius's net
    netStagger = false; // b599 (#3): the net's every-other-turn attack-speed stagger toggle
    jarHalfStep = false; // b646 (#1): the jar's every-other-turn half pace for GUARDIANS
    guardState = 0; guardState2 = 0; guardAdjTurns = 0; spectator = 0; slowTurns = 0; burrSnagged = false; chargeStunned = false; visionRange = MONSTER_VISION_RANGE;
    mkEngaged = 0; // b692 (owner round-57): Meta Knight stands his ground until the player closes
    spikeBitTile = -1; spikeBitTurn = -1; // b438: per-tile spike no-double-bite key
    guardItemIdx = -1; worth = 0; isShade = false; hordeHeld = false; noBounty = false;
    spawnHP = HP; // scaleMonsters/depthScaleMinion refresh this after the depth ramp
    damageFlashUntil = 0;
    trailHead = 0; trailLen = 0;
    bodyCt = 0; bodyFacing = 0; // b470: multi-cell bloon body (transient, re-stamped each event)
    carriesShard = false;       // b480: set on the strongest monster of the Heart floor
    frozenHeartDmg = 0;         // b595 (#11): cumulative HP this monster has worn off the player
}

// Total evasion (percent miss chance) granted by worn gear, LESS the attacking monster's
// accuracy, capped so the player can always still be hit. Each item's evasion stat is read
// directly as a percentage. attackerAccuracy defaults to 0 for callers that just want the
// player's raw evasion (the HUD, debug readout); combat passes the real attacker's accuracy.
int playerEvasionPct(const PC& pc, int attackerAccuracy, bool inBlockArc, bool rolled) {
    int pct = 0;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc.equipment[i].type == NONE) continue;
        if(i == BELT_SLOT) continue; // a belt-hung light contributes light ALONE (batch 55):
                                     // the ghostflame's shadow-dance only fools blows when HELD
        // Branch offhand_mechanics: a blocking shield's evasion BONUS only counts while it is
        // braced ('s') -- reading a fight from behind a shield takes the shield UP (the mind's
        // eye identity). Batch 54 adds the FACING: the gated die only joins the roll for
        // attacks coming at the shield's arc (inBlockArc). itemEvasionGatedToBlock captures
        // the gating (the Aegis keeps its dodge passively; bulk PENALTIES like the kite
        // shield's -8 always count -- a shield is never LESS clumsy for hanging idle).
        if((!pc.blocking || !inBlockArc) && itemEvasionGatedToBlock(pc.equipment[i]))
            continue;
        // b622: a dodge check draws this piece's evasion fresh; a readout takes its average.
        pct += soulAmp(pc, i, rolled ? pc.equipment[i].evasion.roll() : pc.equipment[i].evasion.avg());
    }
    // A quicksilver philter (batch 210): borrowed lightness, briefly -- any build can
    // buy ten actions of slipperiness from a bottle. The normal cap still rules below.
    if(pc.quickTurns > 0)
        pct += QUICKSILVER_EVA_PCT;
    // Kirby's Tablecloth (batch 109): the wisp/wraith-knight power flickers the body aside.
    if(pc.capeBuff == CAPE_EVA && playerHasEquipped(pc, "Kirby's Tablecloth"))
        pct += capeAmp(pc, CAPE_EVA_PCT); // b327: double while shiny
    // Nell's CO POWER (batch 109): x1.5 every stat while it burns.
    if(pc.coActive > 0)
        pct += pct * CO_POWER_PCT / 100;
    // Batch 291 (owner): fast feet dodge, slow feet don't. Every point of persistent march
    // speed off BASE_PLAYER_SPEED nudges evasion +/- MOVE_SPEED_EVA_PER. Kept OUT of the CO
    // x1.5 above (footwork isn't a stat the CO buff multiplies) and applied at build speed,
    // so the term is steady mid-fight rather than flickering with every sprint or stance.
    pct += (pc.moveSpeedBase - BASE_PLAYER_SPEED) * MOVE_SPEED_EVA_PER;
    // b324: the One Ring's veil -- a thing half in the wraith-world is barely there to hit.
    // A flat +30 atop the ring's own 20 dodge (50 total, owner spec); deliberately OUTSIDE
    // the CO x1.5 above -- absence is not a stat the CO POWER can inflate.
    if(pc.ringVeil)
        pct += ONE_RING_VEIL_EVA_PCT;
    pct -= attackerAccuracy;
    return clamp(pct, 0, EVASION_CAP_PCT);
}

// b336 (a duelist's locket, replacing the bulwark): blade to blade, one on one, the wearer
// reads the whole fight. The DUEL holds while EXACTLY one live foe stands in the 3x3 around the
// player -- a second body crowding in (or the first one dying) drops it instantly. Friends,
// doppelganger illusions and still-disguised mimics don't count as foes.
// b576 (owner round-45 #32): the duel now pays TWICE -- +DUELIST_EVA_PCT against melee AND
// +DUELIST_DUEL_DMG melee damage (applyPlayerAttackMods). Both read this one predicate.
bool duelistDueling(const Dungeon& d) {
    const PC* pc = d.player;
    if(!playerHasEquipped(*pc, "Duelist's locket")) { return false; }
    int foes = 0;
    for(int dr = -1; dr <= 1; dr++) {
        for(int dc = -1; dc <= 1; dc++) {
            if(dr == 0 && dc == 0) { continue; }
            int r = pc->row + dr, c = pc->col + dc;
            if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) { continue; }
            const Entity* e = d.map[r][c].entity;
            if(!e || e == (const Entity*) pc) { continue; }
            const Monster* m = (const Monster*) e;
            if(m->dead || m->friendly || m->disguised || m->artifactKind == AK_DUMMY) { continue; }
            foes++;
        }
    }
    return foes == 1;
}
int duelistEvaBonus(const Dungeon& d) {
    return duelistDueling(d) ? DUELIST_EVA_PCT : 0;
}

// True if the player is currently wearing Majora's Mask, which renders them invisible to
// monsters that have not yet noticed them. Checked by the monster AI, the renderer, and the
// sneak-attack damage bonus in combat.
bool playerMaskInvisible(const PC& pc) {
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(pc.equipment[i].type != NONE && cleanName(pc.equipment[i].name) == "Majora's Mask")
            return true;
    return false;
}

// True if the player has the named artifact equipped in any slot (cleanName strips the data
// file's trailing CR, so pass the bare name, e.g. "The Kappala" or "The Cloak of Levitation").
bool playerHasEquipped(const PC& pc, const char* name) {
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(pc.equipment[i].type != NONE && cleanName(pc.equipment[i].name) == name)
            return true;
    return false;
}

// b677 (owner round-56 #4): true if the One Ring is anywhere on the player -- worn OR carried in
// the pack. Sauron's ring does not need to be on a finger to weigh on the dead: this is a SHADOW
// BUFF (the owner's word), never announced, never on the sidebar. The restless shades of a
// cleared floor simply never come for someone who has it (see monsterShunsRingBearer).
bool playerCarriesOneRing(const PC& pc) {
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(pc.equipment[i].type != NONE && cleanName(pc.equipment[i].name) == "The One Ring")
            return true;
    for(int i = 0; i < pc.itemCt; i++)
        if(pc.inventory[i].type != NONE && cleanName(pc.inventory[i].name) == "The One Ring")
            return true;
    return false;
}

// b565 (owner round-45 #11): the SPELUNKER'S TRIO -- prospector's gloves + the guild signet +
// the headhunter's helm on the body together pay SPELUNKER_INCOME_PCT% more on ALL gold income
// (kill bounty and floor piles alike; applied at every d->player->gold += site).
bool playerHasSpelunkerTrio(const PC& pc) {
    return playerHasEquipped(pc, "Prospector's gloves")
        && playerHasEquipped(pc, "Signet of the bounty board")
        && playerHasEquipped(pc, "Headhunter's helm");
}

// b652 (owner round-53): the crimson war-cloak's WARLUST. One count, read by the combat math
// and by the sidebar alike, so the number the player is shown is the number that lands.
//
// The bug it fixes: this used to count every AWARE monster on the floor. Telepaths know you
// from across the map and stairs land you on a floor whose hunters are already awake, so the
// player arrived on a new level to "x4" with nothing in sight. A challenge has to be answered
// by someone you can SEE -- so a foe counts only while it is lit in the player's own vision
// AND already knows about them.
int crimsonWarlustStacks(const Dungeon& d) {
    if(!d.player || !playerHasEquipped(*d.player, "Crimson war-cloak")) { return 0; }
    int n = 0;
    for(int i = 0; i < d.numMons; i++) {
        const Monster& m = d.monsters[i];
        if(m.dead || m.friendly || !m.aware) { continue; }
        if(d.player->visible[m.row][m.col].hardness != LIT_HARDNESS) { continue; }
        n++;
    }
    return n;
}

// The damage % those stacks are worth right now (0 below CRIMSON_MIN_FOES).
int crimsonWarlustPct(int stacks) {
    if(stacks < CRIMSON_MIN_FOES) { return 0; }
    int pct = CRIMSON_AWARE_DMG_PCT * (stacks - 1);
    return pct > CRIMSON_AWARE_CAP_PCT ? CRIMSON_AWARE_CAP_PCT : pct;
}

// b354 (owner): true while the XXL Hotpot Bowl rides in the TABLECLOTH's bank (the cloth
// "holds" it -- weightless, out of the pack; the servings still live on the PC as ever).
// Lives here so the renderer's sidebar can read it without the turn-engine's own header.
bool clothHoldsBowl(const PC& pc) {
    for(int i = 0; i < pc.clothFoodCt; i++)
        if(cleanName(pc.clothFood[i].name) == "The XXL Hotpot Bowl")
            return true;
    return false;
}

// b323 (owner): the bloon family -- ZOMG, BFB, MOAB. They are mass, not eyes: they track and
// strike an AIRBORNE player like anything grounded (a zeppelin doesn't care about altitude),
// and (b325) their shoves bypass the accuracy check entirely.
bool monsterIsBloon(const Monster& m) {
    return m.artifactKind == AK_ZOMG || m.artifactKind == AK_BFB || m.artifactKind == AK_MOAB;
}

// --- The Soulsword's magic amplifier (b321, owner) ---------------------------------------
// While The Soulsword is the wielded weapon, the thin ether of limbo it exudes amplifies the
// player's MAGICAL gear: everything worn in the amulet slot or any ring slot contributes
// x1.25 (SOUL_MAGIC_AMP_PCT). The rule is deliberately SLOT-based -- pendants/amulets and
// rings are the game's enchanted-trinket categories -- so mundane armor never rides it.
// soulAmp is applied at every per-slot aggregation site (damage, off-hand damage, defense,
// accuracy, evasion, speed), keeping the sidebar readouts and combat math in agreement.
bool soulswordMagicActive(const PC& pc) {
    return pc.equipment[WEAPON_SLOT].type != NONE
        && cleanName(pc.equipment[WEAPON_SLOT].name) == "The Soulsword";
}
bool soulMagicSlot(int slot) {
    return slot == AMULET_SLOT || (slot >= RING_SLOT_FIRST && slot <= RING_SLOT_LAST);
}
int soulAmp(const PC& pc, int slot, int v) {
    if(soulMagicSlot(slot) && soulswordMagicActive(pc)) {
        return v + v * SOUL_MAGIC_AMP_PCT / 100;
    }
    return v;
}
// b327: a SHINY tablecloth (it drank half the Chug Jug) runs every copied power DOUBLE.
// Callers pass each CAPE_* benefit through here; the ogre-power's accuracy malus stays
// deliberately un-amped (doubling a self-penalty is no gift).
int capeAmp(const PC& pc, int v) {
    return pc.clothShiny ? v * 2 : v;
}

// b328: the Kappala's full blood-drink -- flat heal, venom cleanse (b59/b305), rage refresh
// + stack, proc flag for the main loop's once-per-turn message. Shared by killEntity (an
// ADJACENT kill) and the bloodstain tread in runGame; state only, no messages here.
void kappalaDrink(Dungeon* d) {
    int heal = KAPPALA_HEAL_FLAT;
    if(d->player->poisonTurns > 0) {
        d->player->poisonTurns = 0;
        d->player->kappalaCleanse = true; // the main loop voices it with the proc line
        debugLogEvent("KAPPALA drink burned the poison out");
    }
    // (b360, owner audit: a Chug Jug overheal (HP > maxHP) fails BOTH arms below -- the
    // drink never heals into, past, or against a burst. Rage/cleanse still land.)
    if(d->player->HP + heal < d->player->maxHP) d->player->HP += heal;
    else if(d->player->HP < d->player->maxHP)   d->player->HP = d->player->maxHP;
    d->player->kappalaTurns = KAPPALA_BUFF_TURNS; // any drink refreshes the rage to full duration
    if(d->player->kappalaStacks < KAPPALA_BUFF_MAX_STACKS) d->player->kappalaStacks++; // ...and stacks
    d->player->kappalaProc = true;
}

// Batch 125: Partner Pikachu's ball. It drops off Champion Gary as "Mysterious Pokeball";
// the first time it is equipped it reveals its partner and renames itself to "Partner
// Pikachu's Pokeball". Either name IS the Pikachu ball -- every check keys off this, not a
// literal string, so the mid-run rename never breaks detection.
bool isPikaBall(const Item& it) {
    if(it.type == NONE) return false;
    std::string n = cleanName(it.name);
    return n == "Mysterious Pokeball" || n == "Partner Pikachu's Pokeball";
}

// True while the Pikachu ball rides the off hand (where the partner lives).
bool pikaBallEquipped(const PC& pc) {
    return pc.equipment[OFFHAND_SLOT].type != NONE && isPikaBall(pc.equipment[OFFHAND_SLOT]);
}

// b744 (owner round-63 #22): see Entities.hpp -- the Chug Jug permanently raises the partner's
// ceiling, so nothing may cap or report his health against the bare constant.
int pikaMaxHP(const PC& pc) {
    return PIKA_HP_MAX + (pc.pikaChug ? CHUG_PIKA_MAXHP : 0);
}

// b724 (owner round-63 #1): what stands directly under the flying disc. See Entities.hpp --
// the airborne '@' hides it, so the map glyph, the sidebar and the feed all read this one
// predicate rather than each re-deriving "is there something down there".
Monster* bodyBeneathFlier(const Dungeon& d) {
    if(!d.player || d.player->flying <= 0) return NULL;
    Entity* e = d.map[d.player->row][d.player->col].entity;
    if(!e || e == (Entity*) d.player) return NULL;
    if(d.shopkeeper && e == (Entity*) d.shopkeeper) return NULL;
    Monster* m = (Monster*) e;
    if(m->dead || m->friendly || m->disguised) return NULL;
    return m;
}

// Total accuracy granted by worn gear (sum of each item's HIT/accuracy stat). This offsets
// a monster's innate DODGE: the chance a nimble monster ducks the PC's blow is its evasion
// minus this, so kitting out for accuracy makes dodgy monsters easier to land hits on.
// Batch 61: accuracy follows the melee/ranged damage split -- a SWING never aims with the
// bow (the composite warbow's HIT die was feeding melee crits), and a SHOT aims with the
// bow plus only the gear that boosts ranged (rings/amulets), never the sword arm's kit.
// b746 / b778: the moonsteel longsword's ONE condition -- the blade is in hand and NOTHING that
// could hold a light is holding one (the off hand and the belt are the only two slots a Light can
// sit in). Both of its effects read this, so the rule is written once: b746's accuracy bonus below,
// and b778's undodgeable swing in rollMonsterDodge. Says nothing about melee-vs-ranged -- that gate
// belongs to each caller, because the blade's promise is about the SWING and a bow still needs eyes.
bool moonsteelUnlit(const PC& pc) {
    return playerHasEquipped(pc, "Moonsteel longsword")
           && pc.equipment[OFFHAND_SLOT].type != Light && pc.equipment[BELT_SLOT].type != Light;
}

int playerAccuracy(const PC& pc, bool ranged, bool rolled) {
    int acc = 0;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(i == BELT_SLOT) continue; // a beam must be AIMED: the bullseye/revealing lanterns'
                                     // HIT only counts held in the off-hand, never belt-hung (b55)
        if(pc.equipment[i].type == NONE) continue;
        if(!ranged && i == RANGED_SLOT) continue;                        // the swing ignores the bow
        if(ranged && i != RANGED_SLOT && !itemBoostsRanged(pc.equipment[i])) continue;
        // b622: an attack draws this piece's accuracy fresh; a readout takes its average.
        acc += soulAmp(pc, i, rolled ? pc.equipment[i].accuracy.roll() : pc.equipment[i].accuracy.avg());
    }
    // b573 (owner round-45 #25): the boots of the unmoved sharpen aim while you HOLD your ground
    // (stood still more than one action) -- a flat BOOTS_UNMOVED_ACC, before FOCUS/CO scale it.
    if(pc.stillTurns > 1 && playerHasEquipped(pc, "Boots of the unmoved"))
        acc += BOOTS_UNMOVED_ACC;
    // b746: the moonsteel longsword is SURER IN THE DARK -- carrying no light source in either the
    // off hand or the belt, the blade aims for you. The only item in the catalog that pays you for
    // going unlit, so "drop the lamp" becomes a build rather than a mistake (it reads naturally with
    // the reaper's shroud and the cloak of shadows, which both want to be unseen). Melee only: a bow
    // still needs eyes. (b778 makes the unlit swing UNDODGEABLE as well -- see rollMonsterDodge.)
    if(!ranged && moonsteelUnlit(pc))
        acc += MOONSTEEL_DARK_ACC;
    // XXL Hotpot chef's special (batch 107): FOCUS -- the aim counts half again.
    if(pc.potBuffTurns > 0 && (pc.potBuffKind & 8)) // b146: bit3 = FOCUS
        acc += acc * pc.potBuffPct / 100;
    // Kirby's Tablecloth (batch 109): the ogre/troll power swings wild -- all power, no aim.
    // (b327: deliberately NOT capeAmp'd -- a shiny cloth doubles the power, not the wildness.)
    if(pc.capeBuff == CAPE_BRUTE && playerHasEquipped(pc, "Kirby's Tablecloth"))
        acc -= acc * CAPE_BRUTE_PCT / 100;
    // Nell's CO POWER (batch 109): x1.5 every stat while it burns.
    if(pc.coActive > 0)
        acc += acc * CO_POWER_PCT / 100;
    return acc;
}

// Accuracy's second job: surplus precision converts to critical hits. Every point of worn
// HIT feeds this, so accuracy gear pays off even against the zero-dodge majority (and the
// boss, whose innate dodge ignores accuracy). Rolled per attack in applyPlayerAttackMods.
int playerCritPct(const PC& pc, bool ranged) {
    // b538 (owner round-42): the falcon burgonet's flat crit rides on top of every path here (so
    // the sidebar's Crit% reflects it) -- it is no longer added separately in applyPlayerAttackMods.
    int falcon = playerHasEquipped(pc, "Falcon-eyed burgonet") ? FALCON_CRIT_PCT : 0;
    // Nell's CO Charm (batch 109): her super luck OVERRIDES the accuracy math -- a flat
    // CO_CRIT_FLAT% worn, CO_CRIT_FLAT_ACTIVE% while the CO POWER burns. Flat both ways.
    if(playerHasEquipped(pc, "Nell's CO Charm"))
        return (pc.coActive > 0 ? CO_CRIT_FLAT_ACTIVE : CO_CRIT_FLAT) + falcon;
    int pct = clamp(playerAccuracy(pc, ranged) / CRIT_ACC_DIV, 0, CRIT_CAP_PCT);
    // Kirby's Tablecloth (batch 109): the dark elf / dire shade power finds the seams.
    if(pc.capeBuff == CAPE_CRIT && playerHasEquipped(pc, "Kirby's Tablecloth"))
        pct += capeAmp(pc, CAPE_CRIT_PCT); // b327: double while shiny
    // b279 (owner): the Sensei's Wraps FLOW sharpens the eye -- +1% crit per 2 combo,
    // live for as long as the chain holds (replaces the b201 attack-speed rider).
    if(pc.comboHits > 0 && playerHasEquipped(pc, "The Sensei's Wraps"))
        pct += min(pc.comboHits, COMBO_CAP_PCT) / 2;
    pct += falcon; // b538: the burgonet's flat crit, on top like the cape/combo riders
    return pct;
}

// Percent chance a monster dodges the player's blow: its innate evasion reduced by the
// player's accuracy, clamped so even a fast monster can always still be hit. Batch 109:
// the Great Library's per-class accuracy stacks whittle it further.
int monsterDodgePct(const Monster& m, const PC& pc, bool ranged, bool rolled) {
    // The depth-9 boss's evasion is a flat innate dodge that the player's accuracy can't whittle
    // down -- stacking HIT gear lands blows on ordinary monsters but never on the boss.
    if(m.isBoss) return clamp(m.evasion, 0, MONSTER_EVASION_CAP_PCT);
    // b583 (owner round-45 #42b): a MASTERED class can no longer slip a blow -- the library has
    // read its every move, so the player's attacks against it simply cannot be dodged.
    // (b755: b583's "a MASTERED class cannot dodge you" and the ring's flat accuracy step are
    //  both retired -- an undodgeable blow is the purest anti-button there is, and the owner asked
    //  for capabilities instead. A full card is a VERB now; see libVerbUnlocked.)
    int acc = playerAccuracy(pc, ranged, rolled);
    // b404 (owner): while Master Kohga is FLEEING (fearTurns) he weaves as he runs -- a flat
    // bonus to his dodge against PROJECTILES only, so a bow can't cut him down mid-bolt. Melee
    // is untouched; the global cap still applies so he stays hittable.
    int flee = (ranged && m.artifactKind == AK_MAJORA && m.fearTurns > 0) ? MIMIC_FLEE_RANGED_DODGE : 0;
    // b456 (owner round-34: "some monsters should have melee/bow dodge SPLIT"): a SPECTRAL foe is
    // half-real -- a physical shaft passes through where a blade still bites, so ghosts dodge BOWS
    // better than melee (+SPECTRAL_BOW_DODGE on ranged only). Not the dashers -- their REFLEX bow
    // read already owns that split (the owner: don't add evasion to the dashing monsters).
    int spectral = (ranged && (m.traits & SPECTRAL) && !(m.traits & (REFLEX | ASSASSIN)))
                       ? SPECTRAL_BOW_DODGE : 0;
    return clamp(m.evasion - acc + flee + spectral, 0, MONSTER_EVASION_CAP_PCT);
}

// --- the Ring of the Great Library (batch 109, owner spec) ------------------------------
// Every catalog species files under one CLASS (owner's seed examples: Titan/Trump/golem/
// Willis = TANK; everything that can dash = ASSASSIN; the telepathic long-range hunters =
// STALKER -- the rest extrapolated). Shades classify as their living species: the library
// knows the dead too. Uniques (boss, guardians, the partner) get no card.
static const struct { const char* name; int mc; } MON_CLASSES[] = {
    { "Junior Barbarian", MC_VERMIN },  { "Overhead Projector", MC_VERMIN },
    { "a giant rat", MC_VERMIN },       { "a goblin skirmisher", MC_VERMIN },
    { "a goblin cutthroat", MC_VERMIN }, // b387: the de-ranged mid-band goblin (was a skirmisher)
    { "a cave bat", MC_VERMIN },        { "a burrowing grub", MC_VERMIN },
    { "C Program", MC_VERMIN },         { "Rory Gilmore", MC_VERMIN },
    { "Titan", MC_TANK },               { "Donald Trump", MC_TANK },
    { "Bruce Willis", MC_TANK },        { "a stone golem", MC_TANK },
    { "SpongeBob SquarePants", MC_TANK },{ "David Bowie", MC_TANK },
    { "Grass Mud Horse", MC_TANK },     { "a cave troll", MC_TANK },
    { "an ogre bruiser", MC_TANK },
    { "a shadow assassin", MC_ASSASSIN },{ "a grave dancer", MC_ASSASSIN },
    { "a dark elf sharpshooter", MC_ASSASSIN }, // owner rule: anything that dashes is an ASSASSIN
    { "a razorfiend", MC_ASSASSIN },
    { "Durin's Bane", MC_STALKER },     { "C++ Program", MC_STALKER },
    { "a hunting horror", MC_STALKER }, { "Tsukino Usagi", MC_STALKER },
    { "Amazon Lich Queen", MC_SPECTER },{ "a wraith knight", MC_SPECTER },
    { "a dire shade", MC_SPECTER },     { "a rust wight", MC_SPECTER },
    { "Casper the Friendly Ghost", MC_SPECTER }, { "Slimer", MC_SPECTER },
    { "a skeletal archer", MC_SHARPSHOOTER }, { "a kobold slinger", MC_SHARPSHOOTER },
    { "a basilisk", MC_HAZARD },        { "a pit viper", MC_HAZARD },
    { "a will-o'-wisp", MC_HAZARD },    { "Slime", MC_HAZARD },
    { "a bloatling", MC_HAZARD },       { "Hardware Bug", MC_HAZARD },
    { "a widow stalker", MC_HAZARD },
    { "a gorecrow", MC_VERMIN },        // batch 180: the new lurkers file with the flock...
    { "a pale strangler", MC_STALKER }, // ...and the patient hunters, respectively
};

const char* monClassName(int mc) {
    switch(mc) {
        case MC_VERMIN:       return "VERMIN";
        case MC_TANK:         return "TANK";
        case MC_ASSASSIN:     return "ASSASSIN";
        case MC_STALKER:      return "STALKER";
        case MC_SPECTER:      return "SPECTER";
        case MC_SHARPSHOOTER: return "SHARPSHOOTER";
        case MC_HAZARD:       return "HAZARD";
    }
    return "?";
}

// The species name a monster files under: its clean name, with a shade's "the shade of "
// honorific stripped so the spirit shares its living species' card.
static std::string libSpeciesName(const Monster& m) {
    std::string n = cleanName(m.name);
    const std::string shadePfx = "the shade of ";
    if(n.compare(0, shadePfx.size(), shadePfx) == 0) n = n.substr(shadePfx.size());
    return n;
}

int monsterClassOf(const Monster& m) {
    if(m.isBoss || m.artifactKind != AK_NONE || m.friendly) return MC_NONE;
    std::string n = libSpeciesName(m);
    for(size_t i = 0; i < sizeof(MON_CLASSES) / sizeof(MON_CLASSES[0]); i++) {
        if(n == MON_CLASSES[i].name) return MON_CLASSES[i].mc;
    }
    return MC_NONE; // an unlisted species (future additions) simply has no card yet
}

int libStacksVs(const PC& pc, const Monster& m) {
    if(!playerHasEquipped(pc, "The Ring of the Great Library")) return 0;
    int mc = monsterClassOf(m);
    if(mc < 0) return 0;
    return min(pc.libKills[mc], LIB_STACK_CAP);
}

// b583's libMasteredClass is retired in b755: "mastered" now means the class's VERB is unlocked,
// which is asked with libVerbUnlocked below rather than by handing out an undodgeable blow.
// A class's card is FULL at LIB_STACK_CAP catalogued kills; that is when its verb wakes.
bool libVerbUnlocked(const PC& pc, int monsterClass) {
    if(monsterClass < 0 || monsterClass >= LIB_CLASS_COUNT) { return false; }
    if(!playerHasEquipped(pc, "The Ring of the Great Library")) { return false; }
    return pc.libKills[monsterClass] >= LIB_STACK_CAP;
}
bool libVerbVs(const PC& pc, const Monster& m) {
    return libVerbUnlocked(pc, monsterClassOf(m));
}

// The special-effect species the library can catalog in-depth (LIB_SPEC_KILLS kills =
// the player avoids that species' trick entirely). Index order IS the save layout of
// PC::libSpecKills -- append only.
static const char* LIB_SPECIES[LIB_SPEC_COUNT] = {
    "a pit viper", "a widow stalker", "a basilisk",       // venom (basilisk corrodes too)
    "a rust wight", "Hardware Bug",                       // corrosion
    "Slime", "a will-o'-wisp", "a bloatling",             // death-burst
};

int libSpecIndexOf(const Monster& m) {
    std::string n = libSpeciesName(m);
    for(int i = 0; i < LIB_SPEC_COUNT; i++) {
        if(n == LIB_SPECIES[i]) return i;
    }
    return -1;
}

bool libSpecCataloged(const PC& pc, const Monster& m) {
    if(!playerHasEquipped(pc, "The Ring of the Great Library")) return false;
    int idx = libSpecIndexOf(m);
    return idx >= 0 && pc.libSpecKills[idx] >= LIB_SPEC_KILLS;
}

// Ring-buffer push of the monster's latest position onto its wander trail.
void pushMonsterTrail(Monster* m, int row, int col) {
    int code = row * COLS + col;
    m->trail[m->trailHead] = code;
    m->trailHead = (m->trailHead + 1) % WANDER_TRAIL_LEN;
    if(m->trailLen < WANDER_TRAIL_LEN) m->trailLen++;
}

bool monsterTrailHas(const Monster& m, int row, int col) {
    int code = row * COLS + col;
    for(int i = 0; i < m.trailLen; i++) if(m.trail[i] == code) return true;
    return false;
}

// Damage the player deals to a monster. Melee and ranged draw on DIFFERENT weapons:
// a melee swing never benefits from the equipped bow's damage die, and a ranged shot
// never benefits from the melee weapon / off-hand. Generic gear (rings, amulet, gloves,
// etc.) contributes to both. Melee also adds the player's base (unarmed) damage; a
// ranged shot's power comes from the bow, not from fists.
int calculateDamageToMonster(const PC& pc, bool ranged, bool bareHand) {
    int ret = ranged ? 0 : pc.damage.roll();
    ret += pc.permaDamage; // permanent flat attack bonus (e.g. Chug Jug), applies to both modes
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(i == BELT_SLOT) continue; // a belt-hung light sharpens nothing (batch 55)
        if(ranged && (i == WEAPON_SLOT || i == OFFHAND_SLOT)) continue; // bow ignores melee arms
        if(!ranged && i == RANGED_SLOT) continue;                       // swing ignores the bow
        if(ranged && bareHand && i == RANGED_SLOT) continue; // b465: a hand-flung knife gets NO bow die (magic trinkets still count)
        // Batch 53: the off-hand's damage die belongs to the 's' stab ALONE
        // (calculateOffhandDamage) -- a sheathed hidden dagger sharpens nothing.
        if(!ranged && i == OFFHAND_SLOT) continue;
        // A shot's power is the bow's plus MAGICAL enchantment only (rings/amulets -- see
        // itemBoostsRanged). Mundane clothing (a spiked helm, damage-statted boots) sharpens
        // a swing but never a shot: worn-gear stacking had made ranged the best answer to
        // everything (the 2026-07 logs' winning build one-shot deep monsters from range).
        if(ranged && i != RANGED_SLOT && !itemBoostsRanged(pc.equipment[i])) continue;
        ret += soulAmp(pc, i, pc.equipment[i].damage.roll()); // b321: Soulsword x1.25 magic
    }
    // The Kappala's blood-rage: each stacked kill leaves the player hitting harder in BOTH modes
    // for the next few turns -- MELEE by KAPPALA_MELEE_PCT% per stack and RANGED by the (smaller)
    // KAPPALA_RANGED_PCT% per stack. The bonus is a flat percentage of the base damage `ret`
    // computed above, so stacks add linearly (off pre-rage stats) rather than compounding.
    if(pc.kappalaTurns > 0) {
        int pct = (ranged ? KAPPALA_RANGED_PCT : KAPPALA_MELEE_PCT) * pc.kappalaStacks;
        ret += ret * pct / 100;
    }
    // Kirby's Tablecloth (batch 109): the copied powers that sharpen the arms. Static
    // boosts live HERE so the sidebar readout and the cloth's own one-blow swallow
    // threshold both see them (the per-target/per-hit boosts ride applyPlayerAttackMods).
    if(playerHasEquipped(pc, "Kirby's Tablecloth")) {
        if(!ranged && pc.capeBuff == CAPE_DMG)    ret += capeAmp(pc, CAPE_DMG_BONUS);
        if(ranged  && pc.capeBuff == CAPE_RNGDMG) ret += capeAmp(pc, CAPE_RNGDMG_BONUS);
        if(!ranged && pc.capeBuff == CAPE_BRUTE)  ret += ret * capeAmp(pc, CAPE_BRUTE_PCT) / 100;
    }
    // b577 (owner round-45 #7): the skirmisher's greaves' MOMENTUM -- every stack (a step taken
    // in a fight) adds SKIRMISH_DMG_PER to a MELEE swing (its atk-speed halves ride in
    // recomputePlayerSpeed). Read here so the Melee sidebar readout reflects it too.
    if(!ranged && pc.skirmishStacks > 0 && playerHasEquipped(pc, "Skirmisher's greaves"))
        ret += SKIRMISH_DMG_PER * pc.skirmishStacks;
    return ret;
}

// Miyamoto's Daisho rolls a DIFFERENT die per blade (batch 83): the katana is the weapon's own
// DAMAGE die (75+3d5), the wakizashi a separate hardcoded die (45+3d5, DAISHO_WAKI_DAM_*). Both
// add the SAME fists/perma/worn-gear a normal swing gets -- this mirrors calculateDamageToMonster
// but swaps which blade die is in play. Callers guard that the daisho is the equipped weapon.
int daishoBladeDamage(const PC& pc, bool katana) {
    int ret = pc.damage.roll() + pc.permaDamage;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(i == BELT_SLOT || i == RANGED_SLOT || i == OFFHAND_SLOT) continue; // same skips as melee calc
        if(pc.equipment[i].type == NONE) continue;
        if(i == WEAPON_SLOT)
            ret += katana ? pc.equipment[i].damage.roll()
                          : StatRange(DAISHO_WAKI_DAM_LO, DAISHO_WAKI_DAM_SPREAD).roll();
        else
            ret += pc.equipment[i].damage.roll();
    }
    if(pc.kappalaTurns > 0) // match calculateDamageToMonster's blood-rage bonus
        ret += ret * (KAPPALA_MELEE_PCT * pc.kappalaStacks) / 100;
    return ret;
}

// Off-hand strike ('s') damage (branch offhand_mechanics, batch 53): SEPARATE from the main
// melee swing. The stab is the off-hand blade's own damage die plus every worn boost that
// isn't a hand weapon (rings, amulets, gloves, a spiked helm...) -- the main weapon, the
// bow, and the player's unarmed base contribute NOTHING. A dagger in the off hand is a
// utility tool with its own modest edge, not a second copy of your sword.
int calculateOffhandDamage(const PC& pc) {
    int ret = pc.permaDamage;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(i == WEAPON_SLOT || i == RANGED_SLOT) continue;
        if(i == BELT_SLOT) continue; // a belt-hung light sharpens nothing (batch 55)
        ret += soulAmp(pc, i, pc.equipment[i].damage.roll()); // b321: the wielded Soulsword's
                                                              // ether reaches this hand too
    }
    // The Kappala's blood-rage quickens this hand too, same as a full melee swing.
    if(pc.kappalaTurns > 0)
        ret += ret * (KAPPALA_MELEE_PCT * pc.kappalaStacks) / 100;
    // (b546: grips of the second hand's off-hand 's' bonus retired with the glove -- ruthless
    // gauntlets replace it with a +1 melee pierce/row, resolved at the attack sites.)
    return ret;
}

// Defense mitigates damage with diminishing returns rather than a flat subtraction:
// a hit of `roll` against total defense D lands roll*K/(K+D) (min 1). There is no damage
// floor -- a dedicated tank CAN grind hits down toward 1, the defensive counterpart to a
// dodge build taking 0 on an evade. The diminishing curve is the only limit on stacking DEF.
int calculateDamageToPlayer(const Entity& monst, const PC& pc, int defensePct) {
    int roll = monst.damage.roll();
    if(roll <= 0) return 0;
    int defense = pc.permaDefense; // permanent flat defense bonus (e.g. Chug Jug)
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(i == BELT_SLOT) continue; // a belt-hung light guards nothing (batch 55)
        if(pc.equipment[i].type != NONE) {
            defense += soulAmp(pc, i, pc.equipment[i].defense.roll()); // b321: Soulsword x1.25 magic
        }
    }
    defense -= pc.armorShred; // CORROSIVE bites: rent armor protects less until it recovers
    // b373: the bastion plate rewards holding ground -- any action that wasn't a step
    // (stoodGround, set at the pricing block) braces the plate for extra defense. The
    // walking-fortress counterpart to evasion's stay-mobile game.
    if(pc.stoodGround && playerHasEquipped(pc, "Armor with Drake's likeness")) {
        defense += BASTION_BRACE_DEF;
    }
    // b636 (owner round-52): the boots of the unmoved brace the same way they steady the aim --
    // off the SAME planted count (stillTurns > 1) the accuracy bonus reads, not the plate's
    // per-action stoodGround, so the two stances stay distinguishable in play.
    if(pc.stillTurns > 1 && playerHasEquipped(pc, "Boots of the unmoved")) {
        defense += BOOTS_UNMOVED_BRACE;
    }
    if(defense < 0) defense = 0;
    if(pc.stoneTurns > 0) defense += STONESKIN_DEF; // b210: the stoneskin draught holds
    // XXL Hotpot chef's special (batch 107): TOUGHNESS -- worn defense counts half again.
    if(pc.potBuffTurns > 0 && (pc.potBuffKind & 2)) // b146: bit1 = TOUGHNESS
        defense += defense * pc.potBuffPct / 100;
    // Kirby's Tablecloth (batch 109): the golem/titan power sets like stone.
    if(pc.capeBuff == CAPE_DEF && playerHasEquipped(pc, "Kirby's Tablecloth"))
        defense += capeAmp(pc, CAPE_DEF_BONUS); // b327: double while shiny
    // The Great Library (batch 109): the ring reads THIS attacker's class card -- every
    // catalogued kill of its kind hardens the guard against it. (Every caller's `monst`
    // is a Monster; the Entity type is just this signature's history.)
    // (b755: the ring's flat defense step is GONE. It was the largest hidden term in the player's
    //  real defense and invisible to scaleBossToPlayer, which solves the depth-9 boss's damage
    //  against worn defense alone -- so the ring was silently making that fight wrong.)
    // Nell's CO POWER (batch 109): x1.5 every stat while it burns.
    if(pc.coActive > 0)
        defense += defense * CO_POWER_PCT / 100;
    // b560 (owner round-45): the Roman breastplate DERIVES your DEFENSE from your melee damage --
    // b729 (owner round-63 #6): a third of it, not a half (ROMAN_DEF_DIVISOR) --
    // "the best defense is superb offense". expectedMeleeDamage already carries CO/kappala/cape, so
    // it rides in AFTER the CO multiplier (no double-count); other items' defense stacked above.
    if(playerHasEquipped(pc, "Roman breastplate")) { defense += expectedMeleeDamage(&pc) / ROMAN_DEF_DIVISOR; }
    defense = defense * defensePct / 100; // e.g. a SPECTRAL blow is only half-real
    int mitigated = roll * DEF_MITIGATION_K / (DEF_MITIGATION_K + defense);
    return max(mitigated, 1);
}

// Batch 54: a braced shield is turned SOMEWHERE now. It answers an attack only if the
// attack comes at the three tiles of its facing: the unit offset toward the attacker,
// dotted with the brace direction, is >= 1 (exactly the facing tile and its two shoulders,
// for cardinal and diagonal facings alike). The room-covering shields (tower, mirrored
// greatshield) skip the geometry and guard every side. (Moved here from the turn engine in
// batch 74 -- MonsterAI's flanking and killEntity's burst mitigation share it now.)
bool attackerInBlockArc(const PC &pc, int ar, int ac)
{
    if (!pc.blocking || !itemBlocks(pc.equipment[OFFHAND_SLOT]))
        return false;
    if (itemBlocksAllAround(pc.equipment[OFFHAND_SLOT]))
        return true;
    int odr = (ar > pc.row) - (ar < pc.row); // unit offset toward the attacker (sign only,
    int odc = (ac > pc.col) - (ac < pc.col); // so a distant archer resolves the same way)
    // Batch 111 (owner): the tower shield covers seven of the eight directions -- its one
    // weak point is DIRECTLY AT THE PLAYER'S BACK, the single bearing exactly opposite the
    // planted facing. Everything else breaks on the boards.
    if (itemBlockBackGap(pc.equipment[OFFHAND_SLOT]))
        return !(odr == -pc.blockDirR && odc == -pc.blockDirC);
    // b608 (owner round-48 #7): the buckler is small -- it stops only the ONE tile straight ahead
    // (the exact braced bearing), not the front-three arc. A blow from either front-diagonal slips it.
    if (itemBlockFrontOnly(pc.equipment[OFFHAND_SLOT]))
        return odr == pc.blockDirR && odc == pc.blockDirC;
    // b532 (owner): Captain America's Shield covers the flanks -- dot >= 0 catches the front
    // three tiles AND the two pure sides (dot 0), leaving only the three back tiles (dot < 0).
    // Every other board keeps the front-three facing arc (dot >= 1).
    int dot = odr * pc.blockDirR + odc * pc.blockDirC;
    return itemBlockSideCover(pc.equipment[OFFHAND_SLOT]) ? dot >= 0 : dot >= 1;
}


// Three-way speed: one pass computes all three speeds.
// MOVEMENT speed (pc->speed) = base + move-feeding SPEED dice - weight/WEIGHT_SPEED_DIVISOR;
// ATTACK/RANGED speed = base + their feeding SPEED dice, weight-FREE (batch 63, owner spec:
// a loaded back slows the MARCH alone -- how fast you swing or draw is the tool's own SPEED
// die, so a heavy crossbow drags the walk through its 20 weight and the draw through its -4
// die, and never the sword arm). Item StatRange route by slot, ONE pace per die since batch 68
// (speedBoostsMove/speedBoostsAttack/speedBoostsRangedAtk; only Double-Step feeds all three,
// and only because its pin overwrites them all anyway). The situational
// modifiers -- winded/kangaroo halving, haste, the Kappala's rage -- hit ALL speeds: they
// are states of the whole body, not of one pair of limbs. Carried (un-equipped) items add
// CARRY_WEIGHT_PCT% of their weight, so stashing a heavy weapon never dodges encumbrance.
void recomputePlayerSpeed(PC* pc) {
    int mv = BASE_PLAYER_SPEED, atk = BASE_PLAYER_SPEED, rng = BASE_PLAYER_SPEED, weight = 0, carried = 0;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc->equipment[i].type == NONE) continue;
        int s = pc->equipment[i].speed.get_base();
        if(i == BELT_SLOT) s = 0; // a belt-hung light's passives sleep (batch 55) -- weight still rides
        s = soulAmp(*pc, i, s);   // b321: the Soulsword's ether quickens enchanted trinkets too
        if(speedBoostsMove(pc->equipment[i]))      mv  += s;
        if(speedBoostsAttack(pc->equipment[i]))    atk += s;
        if(speedBoostsRangedAtk(pc->equipment[i])) rng += s;
        // Multi-pace trinkets (batch 78): a single routed die can't feed two arms differently,
        // so these carry a SECOND per-pace bonus in their SPECIAL die base (baked per run in
        // builtinItems). The ring of speed's SPEED already routed to the feet above; here its
        // SPECIAL feeds BOTH arms. The cloak's SPEED does NOT route to the feet (speedBoostsMove
        // is false for it) -- its SPEED feeds the melee arm and its SPECIAL the draw arm.
        std::string nm = cleanName(pc->equipment[i].name);
        if(nm == "Ring of speed") {
            atk += soulAmp(*pc, i, pc->equipment[i].special.get_base()); // b321: rings ride the amp
            rng += soulAmp(*pc, i, pc->equipment[i].special.get_base());
        } else if(nm == "The Cloak of Levitation") {
            atk += pc->equipment[i].speed.get_base();
            rng += pc->equipment[i].special.get_base();
        } else if(nm == "The Heart of the Ocean") {
            // b478 (owner round-36): the Heart quickens the two ARMS, not the feet -- SPEED feeds
            // the melee swing, SPECIAL the draw (both baked per run in builtinItems).
            atk += pc->equipment[i].speed.get_base();
            rng += pc->equipment[i].special.get_base();
        } else if(nm == "Boots of striding") {
            // Batch 102 (owner): prize-class boots earn a second pace -- the long stride
            // carries through the shoulders too. Their SPEED die still feeds the march
            // above; the sword arm takes this flat by-name bonus.
            atk += STRIDING_ATKSPD_BONUS;
        } else if(nm == "Quicksilver saber") {
            // Batch 316 (owner): the striding boots' mirror -- fencing steel carries the
            // whole body. Its SPEED die still paces the swing above; the feet take this
            // flat by-name bonus (which b291 then reads into evasion, on-identity).
            mv += QUICKSILVER_MOVE_BONUS;
        } else if(nm == "Prospector's gloves" && itemTwoHanded(pc->equipment[WEAPON_SLOT])) {
            // b474 (owner round-36): the two-handed grip -- a strong worker's hands swing a
            // heavy weapon faster, so the 2H tempo toll eases while these are worn. Only a
            // real two-hander wakes it; a 1H swing or a bare fist gets nothing.
            atk += PROSPECTOR_2H_ATKSPD;
        }
        // b466 (owner round-35): the steel breastplate's old SPECIAL-base sword-arm drag is
        // gone -- a cuirass guards the torso, not the swing. Only its SPEED die still drags
        // the march (routed to the feet above), so the tank plate is a one-axis toll now.
        weight += pc->equipment[i].weight.get_base();
    }
    for(int i = 0; i < pc->itemCt; i++)
        carried += pc->inventory[i].weight.get_base();
    carried += pc->shardWeight; // jewel shards ride in the bag (their share of the Heart's weight)
    // b500 (owner round-38): a loaded hotpot is freight too -- every simmering serving (good broth
    // and the super-evil soup floating on top alike) drags the march, so a brimful pot slows you.
    // Only while the bowl is actually with you (hand or under-cloth) -- a dropped bowl leaves no
    // phantom weight even though the servings linger on the PC until it is reclaimed.
    if(playerCarriesBowl(pc))
        carried += (pc->potServings + pc->potEvilServings) * POT_SERVING_WEIGHT;
    // (b330 retired the b60 "thrown steel is carried steel" heft: knives ride weightless
    // like every other ammo -- their new identity is silence, not freight.)
    int carriedWt = carried * CARRY_WEIGHT_PCT / 100;
    // b559 (owner round-45): the solid suspenders HOLD UP half the pack -- half the carried weight is
    // negated before it drags the march (on top of their flat -20 relief in the itemLightensLoad loop).
    if(playerHasEquipped(*pc, "Solid suspenders")) { carriedWt -= carriedWt / 2; }
    weight += carriedWt;
    // b362 (owner): the Chug Jug's permanent speed rides with the gear -- all three paces,
    // before the weight drag and the b291 moveSpeedBase capture, so it feeds evasion too.
    mv  += pc->permaSpeed;
    atk += pc->permaSpeed;
    rng += pc->permaSpeed;
    // Boots of striding carry the load for you: their ATTR shaves flat points off the total
    // weight before it bites into speed (their identity vs the winged sandals' dodge).
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(itemLightensLoad(pc->equipment[i]))
            weight -= pc->equipment[i].special.get_base();
    if(weight < 0) weight = 0;
    mv  -= weight / WEIGHT_SPEED_DIVISOR; // weight drags the MARCH alone (batch 63)
    mv  = max(mv,  MIN_PLAYER_SPEED);
    atk = max(atk, MIN_PLAYER_SPEED);
    rng = max(rng, MIN_PLAYER_SPEED);
    // Batch 291 (owner): the persistent gear-and-weight march speed feeds evasion
    // (playerEvasionPct). Captured HERE -- after weight, before the stance toll and every
    // transient burst below -- so it tracks the build, not the moment.
    pc->moveSpeedBase = mv;
    // The shield stance (batch 72, Plan A): while the guard is up, the sword arm swings
    // slower -- persistent mitigation is paid in tempo. The draw arm is untouched only
    // because a shot DROPS the stance outright (see runGame). Batch 74 (owner spec, paired
    // with the block buffs): the MARCH pays a smaller toll too -- you can walk behind a
    // raised shield, but not at an open stride. Batch 177 (owner picked lever W1/L1 from
    // the shield-dominance analysis: weight taxed only the march, which a stationary
    // turtle never pays): the tempo toll now scales with the SHIELD'S OWN HEFT --
    // base + weight x 3/2, capped: buckler ~14%, kite ~20% (the old flat 20), mirrored
    // greatshield ~23%, tower ~31%. Heavy boards buy their bigger block % in swing speed.
    if(pc->blocking > 0) {
        int shWt = pc->equipment[OFFHAND_SLOT].weight.get_base();
        int stancePct = min(STANCE_ATKSPD_BASE_PCT + shWt * 3 / 2, STANCE_ATKSPD_MAX_PCT);
        atk = max(atk - atk * stancePct / 100, 3);
        mv  = max(mv  - mv  * STANCE_MOVESPD_PCT / 100, 3);
    }
    // b794 (owner round-76, replacing b570's shot-then-run burst): the harrier's recurve is a
    // RUN-then-shoot bow now -- two consecutive steps SPOOL the draw (+HARRIER_SPOOL_ATKSPD to
    // the draw arm), and any action that is not a step lets it out, the shot itself included.
    // harrierTurns = consecutive steps taken with the bow in hand (the postlude drives it).
    // A burst, not the build: below moveSpeedBase like every momentum buff here.
    if(pc->harrierTurns >= HARRIER_SPOOL_STEPS
       && cleanName(pc->equipment[RANGED_SLOT].name) == "Harrier's recurve")
        rng += HARRIER_SPOOL_ATKSPD;
    // b577 (owner round-45 #7): the skirmisher's greaves' MOMENTUM quickens BOTH arms by its
    // stack count (its melee-damage half rides calculateDamageToMonster). A burst, not the build,
    // so it sits below moveSpeedBase like the harrier's.
    if(pc->skirmishStacks > 0 && playerHasEquipped(*pc, "Skirmisher's greaves")) {
        atk += pc->skirmishStacks;
        rng += pc->skirmishStacks;
    }
    // b750 (owner round-65): Sonic's Blue High-Tops -- every two strides along one line is +1 to
    // ALL THREE paces, and anything that is not a stride bleeds one back off (the driver lives in
    // the player postlude). Below moveSpeedBase, like the two momentum buffs above, so a running
    // start does not also feed evasion -- and so the boots' old pin, which overwrote the paces
    // AFTER this function ran and never fed evasion either, is not quietly given a new power.
    if(pc->sonicStacks > 0 && playerHasEquipped(*pc, "Sonic's Blue High-Tops")) {
        mv  += pc->sonicStacks;
        atk += pc->sonicStacks;
        rng += pc->sonicStacks;
    }
    // The boxing kangaroo's haymaker (and other slows) leaves the WHOLE player reeling at
    // half pace for a few actions (slowedTurns, decremented once per action in the main loop).
    if(pc->slowedTurns > 0) {
        mv  = max(mv  / 2, 3);
        atk = max(atk / 2, 3);
        rng = max(rng / 2, 3);
    }
    // XXL Hotpot chef's special (batch 107): SWIFTNESS -- every pace at half again.
    if(pc->potBuffTurns > 0 && (pc->potBuffKind & 4)) { // b146: bit2 = SWIFTNESS
        mv  += mv  * pc->potBuffPct / 100;
        atk += atk * pc->potBuffPct / 100;
        rng += rng * pc->potBuffPct / 100;
    }
    // (b422: the reaper's shroud kill-wind is RETIRED -- the owner read it as the Kappala's
    //  blood-rage in gray. Its new identity, the scythe's follow-through, lives at the
    //  applyPlayerAttackMods overkill seam; PC::reaperTurns stays serialized but unset.)
    // Kirby's Tablecloth (batch 109): the copied powers that live in the legs and arms.
    if(playerHasEquipped(*pc, "Kirby's Tablecloth")) {
        if(pc->capeBuff == CAPE_MOVSPD) mv  += capeAmp(*pc, CAPE_MOVSPD_BONUS);
        if(pc->capeBuff == CAPE_ATKSPD) atk += capeAmp(*pc, CAPE_ATKSPD_BONUS);
        if(pc->capeBuff == CAPE_RNGSPD) rng += capeAmp(*pc, CAPE_RNGSPD_BONUS);
        if(pc->capeBuff == CAPE_ALLSPD) { int a = capeAmp(*pc, CAPE_ALLSPD_BONUS); mv += a; atk += a; rng += a; }
    }
    // Nell's CO POWER (batch 109): x1.5 every stat while it burns.
    if(pc->coActive > 0) {
        mv  += mv  * CO_POWER_PCT / 100;
        atk += atk * CO_POWER_PCT / 100;
        rng += rng * CO_POWER_PCT / 100;
    }
    // A draught of swiftness quickens everything while it lasts (recomputed every
    // re-enqueue, so it appears when drunk and lapses on its own).
    if(pc->hasteTurns > 0) {
        mv  += HASTE_SPEED_BONUS;
        atk += HASTE_SPEED_BONUS;
        rng += HASTE_SPEED_BONUS;
    }
    // b390: sprint's movement-pace burst (+SPRINT_SPEED_PCT% mv) removed with the mechanic.
    // The Kappala's blood-rage also quickens the player by KAPPALA_SPEED_PCT% per stacked kill,
    // off the gear-and-weight speeds just computed. Recomputed at every player re-enqueue,
    // so it swells with kills and evaporates when the rage lapses (kappalaTurns hits 0).
    if(pc->kappalaTurns > 0) {
        mv  += mv  * (KAPPALA_SPEED_PCT * pc->kappalaStacks) / 100;
        atk += atk * (KAPPALA_SPEED_PCT * pc->kappalaStacks) / 100;
        rng += rng * (KAPPALA_SPEED_PCT * pc->kappalaStacks) / 100;
    }
    pc->speed = mv;
    pc->attackSpeed = atk;
    pc->rangedSpeed = rng;
}

// b817 (owner round-79 #7: "there definitely should be at least one monster per room on most
// floors"). Every body used to pick a room UNIFORMLY AT RANDOM, and uniform placement of N
// bodies over R rooms leaves about e^(-N/R) of the rooms empty -- 37% even when there is exactly
// one body per room to go around. Measured across the owner's own logs: 30-46% of rooms held
// nothing on EVERY floor, worst at depth 8. The counts were never really the problem; the
// scatter was. So the bodies SEED first: each room gets one before any room gets a second,
// walking a shuffled order so which room fills first is still a roll. Past that it is the old
// uniform scatter, which is what makes a floor read as clumped-but-populated rather than
// gridded. Packs are the deliberate exception and keep their together-rule ahead of this.
void placeMonsters(Dungeon& d) {
    // The seeding order: every room but the player's, shuffled (Fisher-Yates).
    int seedRoom[128], seedN = 0;
    for(int k = 0; k < d.numRooms && seedN < 128; k++) {
        if(k != d.player->currentRoom) { seedRoom[seedN++] = k; }
    }
    for(int k = seedN - 1; k > 0; k--) {
        int j = generateValue(0, k);
        int t = seedRoom[k]; seedRoom[k] = seedRoom[j]; seedRoom[j] = t;
    }
    int seedNext = 0; // rooms [0, seedNext) have been handed a body
    for(int i = 0; i < d.numMons; i++) {
        int r, c, index;
        if(seedNext < seedN) {
            index = seedRoom[seedNext++]; // an unseeded room takes this one
        } else {
            for(index = generateValue(0, d.numRooms - 1); index == d.player->currentRoom; index = generateValue(0, d.numRooms - 1)) {
                //
            }
        }
        // A PACK monster spawns with its packmates: if a same-species one is already placed,
        // take its room instead of a random one (pack tactics needs the numbers TOGETHER).
        if(d.monsters[i].traits & PACK) {
            for(int j = 0; j < i; j++) {
                if(cleanName(d.monsters[j].name) != cleanName(d.monsters[i].name)) continue;
                for(int k = 0; k < d.numRooms; k++) {
                    const Room& rm = d.rooms[k];
                    if(d.monsters[j].row >= rm.startPos.row && d.monsters[j].row <= rm.endPos.row
                       && d.monsters[j].col >= rm.startPos.col && d.monsters[j].col <= rm.endPos.col
                       && k != d.player->currentRoom) { index = k; break; }
                }
                break;
            }
        }
        Room toPlace = d.rooms[index];
        // Re-roll a free cell in the chosen room; on a dense deep floor a small room can
        // fill, so cap the tries and fall back to scanning ANY open floor cell. Without
        // this the do/while could spin forever once a room is packed with monsters.
        int tries = 0;
        do {
            r = generateValue(toPlace.startPos.row, toPlace.endPos.row);
            c = generateValue(toPlace.startPos.col, toPlace.endPos.col);
        } while(d.map[r][c].entity && ++tries < 200);
        if(d.map[r][c].entity) { // room was full: take the first open floor cell anywhere
            bool found = false;
            for(int rr = 1; rr <= MAX_USE_ROW && !found; rr++)
                for(int cc = 1; cc <= MAX_USE_COL && !found; cc++)
                    if(d.map[rr][cc].hardness == 0 && !d.map[rr][cc].entity
                       && d.map[rr][cc].type != '<' && d.map[rr][cc].type != '>') {
                        r = rr; c = cc; found = true;
                    }
        }
        d.monsters[i].col = c;
        d.monsters[i].row = r;
        d.map[r][c].entity = &d.monsters[i]; // mark occupied so later monsters don't stack here
    }
}

// Removes inventory slot `index`, shifting the remaining items down by one and
// clearing the freed tail slot. (The old inline version reused one index and
// scrambled item order.)
void removeInventoryItem(PC* pc, int index) {
    for(int i = index + 1; i < pc->itemCt; i++) {
        pc->inventory[i - 1] = pc->inventory[i];
    }
    pc->inventory[pc->itemCt - 1] = Item();
    pc->itemCt--;
}

// Bounty basis: the effort a kill takes, sqrt(natural HP x natural mean damage). Computed at
// spawn (before scaleMonsters inflates HP and damage with depth) and stored on the monster.
// Damage alone let the one-shot glass cannons (shadow assassin, razorfiend) pay max bounty
// for a single safe ranged shot; the HP blend prices durability -- the time a kill actually
// costs -- alongside threat.
int monsterEffort(const Monster& m) {
    int hp = m.HP > 1 ? m.HP : 1;
    int dmg = m.damage.avg();
    if(dmg < 1) dmg = 1;
    return (int) sqrt((double) hp * (double) dmg);
}

int killEntity(Entity* dead, Dungeon* d) {
    // Partner Pikachu cannot die (batch 107, owner): whatever lands the "killing" blow,
    // he only FAINTS -- into the ball until fed. No bounty, no kill credit, no shade.
    if(dead != (Entity*) d->player && ((Monster*) dead)->friendly) {
        d->map[dead->row][dead->col].entity = NULL;
        dead->dead = 1;
        d->deadMons++;
        boardMarkStale(); // b786: the partner's glyph must leave the frame too
        d->player->pikaHP = 0;
        d->player->pikaAttacking = 0; // b739: a fainted partner cannot keep harrying (the
        d->player->pikaTarget = NULL; //       melee path cleared these; the DoT paths did not)
        debugLogEvent("ALLY Pikachu fainted (killing blow absorbed)");
        return 0;
    }
    d->map[dead->row][dead->col].entity = NULL;
    dead->dead = 1;
    d->deadMons++;
    boardMarkStale(); // b786: the drawn frame still shows this body -- the next message
                      // hold repaints before it blocks (killEntity itself stays curses-silent)
    // b534 (owner round-42): a kill the chime radar is pointing at must not leave the '?'
    // hanging there through the next few ping-holds -- drop the blip on the spot. b792 (owner
    // round-76, the ghost '?'): matched by IDENTITY now, not coordinates -- a foe that walked
    // (or was knocked) off its sampled tile before dying never matched the old test.
    if(d->chimeBlipMonIdx >= 0 && d->chimeBlipMonIdx < d->numMons
       && (Entity*) &d->monsters[d->chimeBlipMonIdx] == dead) {
        d->chimeBlipR = -1;
        d->chimeBlipMonIdx = -1;
    }
    else if(d->chimeBlipR == dead->row && d->chimeBlipC == dead->col) {
        d->chimeBlipR = -1;
        d->chimeBlipMonIdx = -1;
    }
    d->lastKillArtifactKind = ((Monster*) dead)->artifactKind; // b495: the elven deadeye killed LAST buys grace
    // crown_ascent_v2: ascent species with a death rider (ember bursts, a widow's rage --
    // turn/AscentTurn.cpp) fire it here, past the grid clear, before any bounty math.
    // killEntity stays curses-silent: the hook only sets state the turn loop voices.
    if(d->ascentPhase == ASCENT_CLIMB) ascentOnKill(d, (Monster*) dead);
    // b645: Meta Knight's knives are HIS -- the barrage falls out of the air with him rather
    // than leaving orphaned steel flying at the player from a corpse.
    if(((Monster*) dead)->artifactKind == AK_METAKNIGHT) {
        d->mkKnifeCt = 0;
        mkCloseBulletHell(d, "he fell"); // b647: and the phase's clock dies with him
    }
    // The ringwraith's death frees every mind it bent (batch 93, owner): restore each thrall's
    // pre-bend speed and damage base, and strip ONLY the traits the wraith added (a foe that was
    // naturally smart/telepathic keeps its own). preBentSpeed>0 is the bent marker.
    // Batch 113: Sturm's black-hole banner rides the SAME machinery (he grants INTELLIGENCE
    // with the same bookkeeping), so his death runs the same restore. His x1.2 attack/defense
    // aura needs no undoing -- it reads sturmStands() live and dies with him.
    if(((Monster*) dead)->artifactKind == AK_ONE_RING || ((Monster*) dead)->artifactKind == AK_STURM) {
        int freed = 0;
        for(int i = 0; i < d->numMons; i++) {
            Monster& om = d->monsters[i];
            if(om.preBentSpeed <= 0) continue;
            om.traits &= ~om.wraithAddedTraits;
            om.traits |= om.wraithStripped; // b581 (#15): give ERRATIC back to a freed thrall
            StatRange od = om.damage; od.set_base(om.preBentDmgBase); om.damage = od;
            om.speed = om.preBentSpeed;
            om.preBentSpeed = 0; om.preBentDmgBase = 0; om.wraithAddedTraits = 0; om.wraithStripped = 0;
            freed++;
        }
        if(freed > 0) debugLogEvent("GUARD %s died -- %d minds return to normal",
                                    ((Monster*) dead)->artifactKind == AK_STURM ? "Sturm" : "Witch-King", freed);
    }
    // A doppelganger flash copy is an illusion, not a life: popping one earns no bounty, counts
    // as no kill, drops nothing and spends no floor ledger. (When the REAL body falls its own
    // killEntity runs in full and the surviving copies shatter with it -- see below.)
    if(((Monster*) dead)->artifactKind == AK_DUMMY) return 0;
    d->player->kills++; // cumulative kill count for the end screen (deadMons resets per level)
    // (b422: the shroud's kill hook is gone -- see the scythe follow-through in
    //  applyPlayerAttackMods. Kills no longer light any wind.)
    // The Ring of the Great Library (batch 109): a kill made WHILE WORN is catalogued --
    // its class card gains a stack (buffs vs that class, cap LIB_STACK_CAP), and a
    // special-effect species inches toward the in-depth entry that voids its trick.
    // Messages ride Dungeon plumbing: killEntity stays curses-silent.
    if(playerHasEquipped(*d->player, "The Ring of the Great Library")) {
        int mc = monsterClassOf(*(Monster*) dead);
        if(mc >= 0 && d->player->libKills[mc] < LIB_STACK_CAP) {
            d->player->libKills[mc]++;
            // b583 (owner round-45 #42b): the card just FILLED -- this class is mastered. Note it
            // so the turn loop can voice the milestone (killEntity stays curses-silent).
            if(d->player->libKills[mc] == LIB_STACK_CAP)
                d->libMasterNote = monClassName(mc);
        }
        int spec = libSpecIndexOf(*(Monster*) dead);
        if(spec >= 0 && d->player->libSpecKills[spec] < LIB_SPEC_KILLS) {
            d->player->libSpecKills[spec]++;
            if(d->player->libSpecKills[spec] == LIB_SPEC_KILLS)
                d->libCatalogNote = cleanName(((Monster*) dead)->name);
        }
    }
    // Nell's CO Charm (batch 109): every CO_KILLS_PER_POINT kills while worn is a point.
    if(playerHasEquipped(*d->player, "Nell's CO Charm") && d->player->coPoints < CO_POINTS_MAX
       && d->player->coActive == 0 && ++d->player->coKillPar >= CO_KILLS_PER_POINT) {
        d->player->coKillPar = 0;
        if(++d->player->coPoints == CO_POINTS_MAX) d->coReady = true;
    }
    // The Keeper of the Archives (batch 113): every kill the player makes on its floor is
    // a page in its ledger -- the keeper itself grows (+dmg/+eva now; its crit % and flat
    // damage cut read guardState2 live; +1 speed per ARCHIVE_SPD_PER_KILLS pages).
    for(int i = 0; i < d->numMons; i++) {
        Monster& ar = d->monsters[i];
        if(ar.dead || ar.artifactKind != AK_ARCHIVES) continue;
        ar.guardState2++;
        StatRange ad = ar.damage; ad.set_base(ad.get_base() + ARCHIVE_KILL_DMG); ar.damage = ad;
        ar.evasion = min(ar.evasion + ARCHIVE_KILL_EVA, MONSTER_EVASION_CAP_PCT);
        if(ar.guardState2 % ARCHIVE_SPD_PER_KILLS == 0) ar.speed++;
        debugLogEvent("GUARD Archives ledger: %d page%s (dmg base %d, eva %d, spd %d)",
                      ar.guardState2, ar.guardState2 == 1 ? "" : "s",
                      ad.get_base(), ar.evasion, ar.speed);
        // b759 (owner round-65): and it TURNS A PAGE ON YOU. The kill IS the page, so the card
        // re-files on exactly the beat the player earns it -- and past ARCHIVE_TWO_CARD_KILLS it
        // holds two open at once. This is the whole answer to "no ONE item may define your run":
        // a build that is one item gets read once and beaten; a build that is a loadout has more
        // pages than the keeper can hold.
        archivesRefile(d, &ar);
        break;
    }
    // Bounty = effort fixed at spawn (see monsterEffort above), capped so guardians, the boss
    // and the deep HP-sponges all peg the same ceiling. A spawn path that never set worth
    // degrades to the old damage proxy (base damage with the depth ramp backed out).
    int effort = ((Monster*) dead)->worth;
    if(effort <= 0) {
        effort = ((Monster*) dead)->damage.avg() - ((Monster*) dead)->depthDmgApplied; // b622: mean blow
        if(effort < 1) effort = 1;
    }
    if(effort > GOLD_KILL_EFFORT_CAP) effort = GOLD_KILL_EFFORT_CAP;
    int bounty = GOLD_KILL_BASE + effort + generateValue(0, GOLD_KILL_SPREAD);
    // Swarm (PACK) bodies pay a quarter each: an infested floor's worth of rats used to
    // out-earn a floor of real monsters simply by body count.
    if(((Monster*) dead)->traits & PACK) {
        bounty /= PACK_GOLD_DIVISOR;
        if(bounty < 1) bounty = 1;
    }
    // A shade is only a spirit: it pays NO bounty (its living self already did) and its
    // death spends no ledger below either. A noBounty body (Jabberwock minion, hoarder
    // escort) is the same for gold purposes -- an endless summon can't be farmed (batch 81).
    // crown_ascent_v2: and the ASCENT pays nothing at all -- one gate here in the funnel,
    // so every spawner (layer rosters, guardian minions, bloon splits) is covered at once.
    if(((Monster*) dead)->isShade || ((Monster*) dead)->noBounty
       || d->ascentPhase != ASCENT_NONE) bounty = 0;
    // The kill premium. b426 (owner round-32) made the guild pay its BEST premium once per
    // corpse rather than a stack, because signet + headhunter together printed "a ridiculous
    // amount of money". b650 (owner round-53) reverses that: "allow spelunker's trio items
    // money increasing effects to stack" -- three slots spent on income should read as three
    // slots spent, and the trio is a deliberate build, not an accident of loot. The signet
    // (b383, +BOUNTY_SIGNET_PCT) and the helm (b101, +HEADHUNTER_BOUNTY_PCT) ADD, and the
    // trio's own +SPELUNKER_INCOME_PCT rides on top. Never conjures gold from a 0.
    if(bounty > 0 && d->player) {
        int premiumPct = 0;
        if(playerHasEquipped(*d->player, "Signet of the bounty board"))
            premiumPct += BOUNTY_SIGNET_PCT;
        if(playerHasEquipped(*d->player, "Headhunter's helm"))
            premiumPct += HEADHUNTER_BOUNTY_PCT;
        if(premiumPct > 0)
            bounty += max(1, bounty * premiumPct / 100);
        // b565 (owner round-45 #11): the spelunker's trio pays +SPELUNKER_INCOME_PCT% on top.
        if(playerHasSpelunkerTrio(*d->player))
            bounty += max(1, bounty * SPELUNKER_INCOME_PCT / 100);
    }
    d->player->gold += bounty; // bounty, reported to the player by the caller
    // Floor re-roll bookkeeping: every kill marks the floor (an artifact never re-rolls
    // onto a farmed floor), and a rabble kill SPENDS the floor's worth ledger, so a
    // regenerated floor can never pay out more total bounty than its first roll held.
    if(d->player->depth >= 1 && d->player->depth <= MAX_DEPTH) {
        int dep = d->player->depth;
        d->floorKilledOn[dep] = true;
        if(((Monster*) dead)->artifactKind == AK_NONE && !((Monster*) dead)->isBoss
           && !((Monster*) dead)->isShade && !((Monster*) dead)->noBounty) {
            d->floorWorthLeft[dep] -= ((Monster*) dead)->worth;
            if(d->floorWorthLeft[dep] < 0) d->floorWorthLeft[dep] = 0;
        }
    }
    // A VOLATILE monster bursts as it dies: an adjacent player takes VOLATILE_BURST_PCT% of a
    // natural damage roll (normal mitigation, and never the killing blow -- dying inside your
    // own swing reads as a bug, not a hazard). State + damage only here; the main loop
    // surfaces the message/sound via Dungeon::burstDmg, like the guardian-drop callout.
    if((((Monster*) dead)->traits & VOLATILE) && d->player->HP > 1
       && abs(dead->row - d->player->row) <= 1 && abs(dead->col - d->player->col) <= 1
       && libSpecCataloged(*d->player, *(Monster*) dead)) {
        // The Great Library (batch 109): the species' burst is CATALOGED -- the player
        // read the swelling and simply isn't standing in it. -2 keys the avoid message.
        d->burstDmg = -2;
        d->burstName = cleanName(((Monster*) dead)->name);
        debugLogEvent("BURST %s's blast AVOIDED (Great Library catalog)", d->burstName.c_str());
    }
    else if((((Monster*) dead)->traits & VOLATILE) && d->player->HP > 1
       && abs(dead->row - d->player->row) <= 1 && abs(dead->col - d->player->col) <= 1) {
        int spray = calculateDamageToPlayer(*dead, *d->player) * VOLATILE_BURST_PCT / 100;
        // Batch 108 (owner: "shields entirely negate death damage"): a braced shield turned
        // toward the burster no longer takes a percentage cut with a through-cap -- the
        // boards drink the WHOLE blast. Popping a bloatling from behind a raised shield is
        // the textbook way to do it, and now it costs nothing at all.
        d->burstBlocked = false;
        if(attackerInBlockArc(*d->player, dead->row, dead->col)
           && itemBlockPct(d->player->equipment[OFFHAND_SLOT], false) > 0) {
            spray = 0;
            d->burstBlocked = true;
            debugLogEvent("BURST %s's blast swallowed WHOLE by %s",
                          cleanName(((Monster*) dead)->name).c_str(),
                          cleanName(d->player->equipment[OFFHAND_SLOT].name).c_str());
        }
        if(spray >= d->player->HP) spray = d->player->HP - 1;
        if(spray > 0) {
            d->player->HP -= spray;
            d->player->damageFlashUntil = nowMs() + DAMAGE_FLASH_MS;
            d->burstDmg = spray;
            d->burstName = cleanName(((Monster*) dead)->name);
            debugLogEvent("BURST %s death-spray for %d -> %d/%d HP",
                          d->burstName.c_str(), spray, d->player->HP, d->player->maxHP);
        } else if(d->burstBlocked) {
            // Fully swallowed: no damage to surface, but the save deserves its line.
            d->burstDmg = -1; // sentinel: the main loop voices "the shield drinks the blast"
            d->burstName = cleanName(((Monster*) dead)->name);
        }
    }
    // b739 (owner round-63 #17): "pikachu should be affected by monster attacking effects like
    // poison, DEATH DAMAGE, etc." A VOLATILE burster standing beside the partner used to pop
    // harmlessly past him -- the blast only ever looked for the player. It sprays him too now,
    // on his own terms: no shield to drink it (he carries none), and never lethal outright --
    // like every other blow he takes, the last point is left and only the DoT or the next hit
    // can put him down. Resolved separately from the player's spray, so a burst between the two
    // of them catches BOTH, which is what standing beside a bloatling should cost.
    if((((Monster*) dead)->traits & VOLATILE) && dead != (Entity*) d->player) {
        Monster* pk = NULL;
        for(int i = 0; i < d->numMons; i++) {
            Monster& mm = d->monsters[i];
            if(mm.dead || !mm.friendly || &mm == (Monster*) dead) continue;
            if(abs(mm.row - dead->row) <= 1 && abs(mm.col - dead->col) <= 1) { pk = &mm; break; }
        }
        if(pk && pk->HP > 1) {
            int spray = ((Monster*) dead)->damage.roll() * VOLATILE_BURST_PCT / 100;
            if(spray >= pk->HP) spray = pk->HP - 1; // he is never burst outright
            if(spray > 0) {
                pk->HP -= spray;
                d->player->pikaHP = pk->HP;
                pk->damageFlashUntil = nowMs() + DAMAGE_FLASH_MS; // flagDamageFlash lives in the turn layer
                debugLogEvent("BURST %s death-spray caught Pikachu for %d -> %d/%d",
                              cleanName(((Monster*) dead)->name).c_str(), spray, pk->HP, pikaMaxHP(*d->player));
                if(d->player->visible[pk->row][pk->col].hardness == LIT_HARDNESS) {
                    setMessageColor(COLOR_RED, "the burst catches Pikachu for %d! (%d/%d HP)",
                                    spray, pk->HP, pikaMaxHP(*d->player));
                }
            }
        }
    }
    if(((Monster*) dead)->isBoss) d->bossDefeated = true; // the boss kill wins the game
    // The Kappala drinks the slain monster's blood -- IF it can reach it. b328 (owner): only
    // a kill ADJACENT to the player feeds it directly; a far kill spills a red BLOODSTAIN on
    // the corpse's tile (KAPPALA_STAIN_TURNS player actions) that treading grants the same
    // drink. State only here -- messages surface once per turn in the main loop.
    if(playerHasEquipped(*d->player, "The Kappala")) {
        int dr = ((Monster*) dead)->row - d->player->row;
        int dc = ((Monster*) dead)->col - d->player->col;
        if(abs(dr) <= 1 && abs(dc) <= 1) {
            kappalaDrink(d);
        } else {
            int slot = 0;
            for(int si = 0; si < KAPPALA_STAIN_MAX; si++) {
                if(d->stainTurns[si] <= 0) { slot = si; break; }
                if(d->stainTurns[si] < d->stainTurns[slot]) { slot = si; } // else evict the stalest
            }
            d->stainRow[slot] = ((Monster*) dead)->row;
            d->stainCol[slot] = ((Monster*) dead)->col;
            d->stainTurns[slot] = KAPPALA_STAIN_TURNS;
            d->player->kappalaFarProc = true; // the main loop voices the spill once
            debugLogEvent("KAPPALA kill out of reach -- bloodstain at (%d,%d)",
                          d->stainRow[slot], d->stainCol[slot]);
        }
    }
    // (b648, owner round-53: the shrike's charm's kill-rout is GONE -- it is a standing fear
    // aura now, rolled per monster action in the turn loop. Nothing about a kill triggers it.)
    // Batch 118: the Final Wave carries its prize COLLECTIVELY -- a fallen carrier passes
    // the shoes to a living packmate, so the LAST zombie down is the one that drops them.
    if(((Monster*) dead)->artifactKind == AK_WAVE && ((Monster*) dead)->guardItemIdx >= 0) {
        for(int i = 0; i < d->numMons; i++) {
            Monster& zm = d->monsters[i];
            if(zm.dead || zm.artifactKind != AK_WAVE || &zm == (Monster*) dead) continue;
            zm.guardItemIdx = ((Monster*) dead)->guardItemIdx;
            ((Monster*) dead)->guardItemIdx = -1;
            debugLogEvent("GUARD Final Wave carrier fell -- the shoes pass on");
            break;
        }
    }
    // Batch 115: bloons SPLIT. The Quartet goes into escrow when the ZOMG pops and rides
    // down the family tree; the LAST of the family to die inherits the drop below.
    {
        int akind = ((Monster*) dead)->artifactKind;
        // b470: drop the dead bloon's multi-cell body first, so its stale trailer cells never
        // orphan a split child placed onto one (and never dangle at a freed monster).
        if(akind == AK_ZOMG || akind == AK_BFB || akind == AK_MOAB)
            clearBloonBody(d, (Monster*) dead);
        if(akind == AK_ZOMG || akind == AK_BFB)
            bloonSplit(d, (Monster*) dead);
        if((akind == AK_ZOMG || akind == AK_BFB || akind == AK_MOAB) && d->bloonPrizeIdx >= 0) {
            bool familyStands = false;
            for(int i = 0; i < d->numMons && !familyStands; i++) {
                Monster& bm = d->monsters[i];
                if(!bm.dead && (bm.artifactKind == AK_ZOMG || bm.artifactKind == AK_BFB
                                || bm.artifactKind == AK_MOAB))
                    familyStands = true;
            }
            if(!familyStands) { // the whole family is rubber scraps: the prize falls HERE
                ((Monster*) dead)->guardItemIdx = d->bloonPrizeIdx;
                d->bloonPrizeIdx = -1;
                // Batch 120 (owner): every bloon is noBounty, so the 21-body family paid
                // nothing along the way. The LAST kill instead pays ONE ordinary-guardian
                // bounty (pegged at the effort cap, like any guardian) -- not the old pile.
                int fam = GOLD_KILL_BASE + GOLD_KILL_EFFORT_CAP + generateValue(0, GOLD_KILL_SPREAD);
                int famPct = 0; // b650: the same stack applies to the family bounty
                if(playerHasEquipped(*d->player, "Headhunter's helm"))
                    famPct += HEADHUNTER_BOUNTY_PCT;
                if(playerHasEquipped(*d->player, "Signet of the bounty board"))
                    famPct += BOUNTY_SIGNET_PCT;
                if(famPct > 0)
                    fam += max(1, fam * famPct / 100);
                if(playerHasSpelunkerTrio(*d->player)) // b565 (#11): the trio's cut on the family bounty too
                    fam += max(1, fam * SPELUNKER_INCOME_PCT / 100);
                d->player->gold += fam;
                bounty += fam; // so the caller's "+N gold" line reflects the payout
                debugLogEvent("GUARD bloon family extinct -- the Quartet drops + %dg guardian bounty", fam);
            }
        }
    }
    // An artifact guardian carries its treasure ON it: the artifact drops where it fell
    // (nudged to the nearest open cell if that one is taken). The floor never spawns the
    // artifact itself, so slaying the guardian is the only way to claim it. State only --
    // the main loop surfaces the drop message once the caller's "slain!" line has shown.
    if(((Monster*) dead)->guardItemIdx >= 0) {
        Item& prize = d->errorCheck.at(((Monster*) dead)->guardItemIdx);
        bool placed = false;
        for(int rad = 0; rad <= 4 && !placed; rad++)
            for(int rr = dead->row - rad; rr <= dead->row + rad && !placed; rr++)
                for(int cc = dead->col - rad; cc <= dead->col + rad && !placed; cc++) {
                    if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                    if(d->map[rr][cc].hardness != 0 || d->map[rr][cc].item) continue;
                    if(d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>') continue;
                    d->map[rr][cc].item = &prize;
                    placed = true;
                }
        if(placed) {
            d->guardDropIdx = ((Monster*) dead)->guardItemIdx;
            // (b394 split the flavour here between an artifact guardian's treasure and a HUNTED
            // bounty head's payout. The bounty head is gone at b778 and every remaining carrier --
            // the Final Wave's relay, the bloon family's escrow, a plain guardian -- is a real
            // guardian, so there is only the one line left to say.)
        }
        ((Monster*) dead)->guardItemIdx = -1; // dropped exactly once
    }
    // b274 (owner): the match ends and the crowd goes home. Every loaned trait comes back
    // off (exactly what the LOANED_* markers say was borrowed), and the actual SPECTATORS
    // scatter to random rooms -- never the player's room, never inside their sight radius
    // (bodies materializing in view reads wrong). State only -- the main loop voices the
    // parting line off leoCrowdGone once the caller's "slain!" has shown.
    if(((Monster*) dead)->artifactKind == AK_LEO) {
        int pcRoom = roomIndexOf(*d, d->player->row, d->player->col);
        for(int i = 0; i < d->numMons; i++) {
            Monster& sm = d->monsters[i];
            if(sm.dead || &sm == (Monster*) dead) continue;
            if(sm.traits & LOANED_INT)  sm.traits &= ~(INTELLIGENCE | LOANED_INT);
            if(sm.traits & LOANED_TELE) sm.traits &= ~(TELEPATHY | LOANED_TELE);
            if(!sm.spectator) continue;
            sm.spectator = 0;
            sm.aware = false; // the show is over -- it drifts back to its own business
            int nr = -1, nc = -1;
            for(int t = 0; t < 120 && nr < 0; t++) {
                int ri = generateValue(0, d->numRooms - 1);
                if(ri == pcRoom) continue;
                const Room& rm = d->rooms[ri];
                int rr = generateValue(rm.startPos.row, rm.endPos.row);
                int cc = generateValue(rm.startPos.col, rm.endPos.col);
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if(d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity) continue;
                if(max(abs(rr - d->player->row), abs(cc - d->player->col))
                   <= d->player->visionDist) continue;
                nr = rr; nc = cc;
            }
            if(nr >= 0) {
                d->map[sm.row][sm.col].entity = NULL;
                sm.row = nr; sm.col = nc;
                d->map[nr][nc].entity = &sm;
            }
            d->leoCrowdGone++;
        }
        if(d->leoCrowdGone > 0)
            debugLogEvent("GUARD leo match over: %d spectators dispersed", d->leoCrowdGone);
    }
    // The gilded doppelganger's flash copies are bound to it: when the real one falls,
    // every standing copy shatters (no bounty -- they were never real).
    if(((Monster*) dead)->artifactKind == AK_CHAINMAIL) {
        for(int i = 0; i < d->numMons; i++) {
            Monster& dm = d->monsters[i];
            if(dm.dead || dm.artifactKind != AK_DUMMY) continue;
            d->map[dm.row][dm.col].entity = NULL;
            dm.dead = 1;
            d->deadMons++;
        }
    }
    // b480 (owner round-36): the Heart floor's shards are no longer one-per-kill. Only the
    // STRONGEST body bears a shard (carriesShard, set at generation); on its death that shard
    // drops to the FLOOR at the corpse -- a hidden shard collected like the rest (wait on / inspect
    // its tile), not auto-banked. The other shards were hidden in the floor at generation.
    if(d->player->depth == d->heartDepth && !d->heartFused && ((Monster*) dead)->carriesShard) {
        Monster* dm = (Monster*) dead;
        int cap = (int)(sizeof(d->heartShardR) / sizeof(d->heartShardR[0]));
        // b789 (owner round-75: "heart of the ocean shards can still spawn on corridor
        // sometimes"): b510 and b523 both pinned GENERATED shards to genuine room floor ('.'),
        // but the strongest body's carried shard dropped wherever the corpse fell -- and that
        // body chases the player down corridors. Third sibling of the same rule: if the corpse
        // is not on room floor, the shard skitters to the NEAREST '.' tile instead (ring
        // search; the corpse tile stands only if no room floor exists in reach).
        int sr = dm->row, sc = dm->col;
        if(d->map[sr][sc].type != '.') {
            bool found = false;
            for(int rad = 1; rad <= 8 && !found; rad++)
                for(int rr = dm->row - rad; rr <= dm->row + rad && !found; rr++)
                    for(int cc = dm->col - rad; cc <= dm->col + rad && !found; cc++) {
                        if(max(abs(rr - dm->row), abs(cc - dm->col)) != rad) continue;
                        if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                        if(d->map[rr][cc].type != '.' || d->map[rr][cc].hardness != 0) continue;
                        if(d->map[rr][cc].item) continue;
                        sr = rr; sc = cc; found = true;
                    }
        }
        bool dup = false;
        for(int k = 0; k < d->heartShardCt; k++)
            if(d->heartShardR[k] == sr && d->heartShardC[k] == sc) { dup = true; break; }
        if(!dup && d->heartShardCt < cap) {
            d->heartShardR[d->heartShardCt] = sr; d->heartShardC[d->heartShardCt] = sc;
            d->heartShardCt++;
        }
        dm->carriesShard = false;
        debugLogEvent("HEART the strongest body dropped its shard at (%d,%d)%s", sr, sc,
                      (sr != dm->row || sc != dm->col) ? " (skittered off the corridor)" : "");
    }
    // Clearing a dungeon level (every REAL monster dead) earns a fresh shop stock.
    // Batch 134 (owner): count only real foes -- Partner Pikachu (friendly) and risen shades
    // must not keep the floor "uncleared" forever, or Henrick never restocks. Mirrors
    // allRealMonstersDead (TurnHandler), which the layer-clear fanfare already uses.
    if(d->player->depth >= 1) {
        bool anyReal = false, allDead = true;
        for(int i = 0; i < d->numMons; i++) {
            const Monster& rm = d->monsters[i];
            if(rm.friendly || rm.isShade) continue;
            anyReal = true;
            if(!rm.dead) { allDead = false; break; }
        }
        if(anyReal && allDead)
            d->shopNeedsRestock = true;
    }
    return bounty;
}