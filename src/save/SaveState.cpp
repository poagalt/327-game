#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>    // findLatestSave's scan -- mingw-w64 ships this, so it needs no shim
#include <sys/stat.h>
#include "Platform.hpp"

#include "SaveState.hpp"
#include "DungeonGenerator.hpp"
#include "Entities.hpp"
#include "Items.hpp"
#include "GeneralUtil.hpp"
#include "GameConstants.hpp"
#include "DebugLog.hpp"
#include "Ascent.hpp" // crown_ascent_v2: the 'H' block + the mid-CLIMB bestiary re-swap

// b647: Meta Knight's bullet hell runs on the wall clock and lives in the turn-files seam
// (TurnInternal.hpp); forward-declare its shutdown here, the way playerCarriesBowl is done.
void mkCloseBulletHell(Dungeon *d, const char *why);

// Binary format, version-stamped by the magic. Everything is written with the wI/wS/wD
// primitives below, so the reader can't drift from the writer. Pointers are serialized
// as REFERENCES: an item on the ground is an index into d->errorCheck (the master item
// list, rebuilt identically by the data-file parse) or an inline copy for the heap-alloc'd
// drops; a cell's entity is the index of its monster within that level's monster array
// (the player and shopkeeper get sentinels and are re-placed on load).
// b815 (owner round-79 #5): SAVE BREAK 'J' -> 'K' (v69) -- the loiter watch joins the block.
static const char MAGIC[8] = { '3','2','7','G','S','A','V','K' }; // 'K' (v69, branch crown_ascent_v2):
// b784 (owner round-75): SAVE BREAK 'H' -> 'J' ('I' stays reserved as mapgen's next, per the 'H'
// note below). Three catalog rows left the game whole (the bandolier, the brace of knives, the
// throwing-knife marker -- owner: "remove knives and the bandolier entirely"), two templates
// renamed (Skewering war pike, hammerhead arrows), and the PC grew the b784 SEEN ledger
// (tplSeen[TPL_SEEN_MAX], written after ammoByType) -- catalog indices, names, and the PC block
// all shifted at once, so every 'H' save is rejected.
// 'H' (v67, branch crown_ascent_v2):
// crown_ascent_v2 (branch, 2026-08-02): SAVE BREAK 'F' -> 'H'. Mainline convention: skip 'G',
// which mapgen_variety_v2 owns; mapgen's next is 'I'. THE ASCENT rebuilds the endgame whole --
// no Dungeon Lord, a threshold antechamber below depth 9, nine climbed layers with their own
// bestiary and per-layer guardians -- and a reload must hold all of it: the phase, the
// threshold's read/revealed/rite latches, the run's guardian ledger (which wardens the climb
// may still draw), and the Wallwright's standing masonry (real terrain whose TTL and owner
// would otherwise orphan into permanent rock). Written into the run-wide Dungeon block after
// maxClearedDepth. fable_end 'F' saves are rejected, as every break rejects.
// 'F' (v65, batch 766, ROUND 67):
// b766 (owner round-67 #6/#7, the item renaming): SAVE BREAK 'D' -> 'F'. Mainline skips 'E', which
// mapgen_variety_v2 owns; mapgen's next is 'G'.
// An item's NAME is not a label in this game -- it is the key. Every mechanic in the codebase is
// reached by string compare (playerHasEquipped(pc, "Bastion plate"), weaponIs, itemSweeps, the
// namedMechanicPower table, the shop's gates), and the name is written into the save verbatim.
// Renaming 120 of the 140 templates therefore does something far worse than cosmetic to an old
// save: it loads cleanly, shows the player their gear, and every named mechanic on it silently
// stops firing -- a bastion plate that no longer plants, a hotpot with no bowl, a Kappala that
// never rages. There is no honest migration either, because #6 REUSES a name: a vD save holding
// "armor with Drake's likeness" means the heavy slab, and that string now means the planted
// plate. A rename table would hand the player the wrong armour. Old saves are rejected.
// 'D' (v63, batch 748, ROUND 65):
// b748 (owner round-65, the light rework): SAVE BREAK 'B' -> 'D'. Mainline skips 'C', which
// mapgen_variety_v2 owns; mapgen's next is 'E'. Two reasons, and the round declares the break at
// its FIRST save-affecting batch rather than its last so every later batch can add the state its
// mechanic honestly needs instead of packing coordinates into a spare int:
//   (1) a light may no longer sit in OFFHAND_SLOT. Every vB save written since round 55 may hold
//       one there, and loaded against this build that light would be worn in a slot whose stat
//       aggregators, 's' handler and two-handed rules have all stopped knowing about it -- an
//       unreachable, unremovable item with no code path left to describe it.
//   (2) the round's guardian reworks each carry new per-monster state (a telegraphed landing tile,
//       a pre-aimed lane, a bag's position, a filed card). b708's whole lesson was that control
//       state a reload does not carry gets REFUNDED in the player's favour, so these are written.
// Old vB saves are rejected outright, which costs the owner nothing they had not already planned:
// rounds 54-64 were down for a re-run before this round began.
// vB (v61, batch 744, ROUND 63):
// b744 (owner round-63 #22, the Chug Jug fed to Partner Pikachu): SAVE BREAK 'z' -> 'B'. Mainline
// skips 'A', which mapgen_variety_v2 owns, so the two branches never load each other's bytes;
// mapgen's next is 'C'. PC::pikaChug is a new PERMANENT field written in the middle of the PC
// block -- it raises the partner's HP ceiling, his damage and his guard for the rest of the run,
// so it cannot be transient and it cannot be appended after the fact without shifting the layout.
// Old saves must be rejected outright: read against this layout they would take pikaReturned's
// successor as the chug flag and slide every field after it.
// vz (v59, batch 708, ROUND 59):
// b708 (owner round-59 #5, "fix save states"): SAVE BREAK 'x' -> 'z' (mainline skips 'y', which
// mapgen_variety_v2 owns, so the two branches never load each other's bytes; mapgen's next is 'A').
// Found by diffing every declared field of Dungeon/PC/Monster against this file. Three classes of
// state were transient that must not be, and every one of them a reload silently RESET IN THE
// PLAYER'S FAVOUR: cooldowns (lantern, warhorn, rod, net, Gatito opener), per-floor latches
// (frozenHeartFloorUsed -- the jar's once-a-floor auto-freeze), and carried state (the shield
// bubble's raised stance and shieldstun, b399's boss-stunlock cap, every accumulating buff). On
// the monster side the whole remaining CONTROL layer was transient -- fear, burr-snag, charge stun,
// net stagger, the Gatito's per-body ledger -- so a save and reload scrubbed the board clean; this
// is exactly the class of bug b536 fixed for damage-over-time. The multi-cell bloon FOOTPRINT went
// with them, which quietly re-opened b506 on every load (the blimp's trailer stopped counting as
// occupied and the player walked through its body again). Every field above shifts the layout, so
// old saves must be rejected outright.
// vx (v57, batch 663, ROUND 54):
// b663 (owner round-54): SAVE BREAK 'v' -> 'x' (mainline skips 'w', which mapgen_variety_v2 owns, so
// the two branches never load each other's bytes; mapgen's next is 'y'). The break persists Meta
// Knight's ARENA -- its bounds (Dungeon::mkArenaR0/C0/R1/C1) and whether the player has stepped
// inside it (mkArenaEntered). Both must survive a reload mid-duel: without them the room goes dark
// again and its seal opens, which would make saving inside the fight a way out of it.
// b621 (owner round-50): SAVE BREAK 't' -> 'v' (mainline skips 'u', which mapgen_variety_v2 owns, so
// the two branches never load each other's bytes; mapgen's next is 'w'). Monster::missStreak is
// DELETED from the layout with the miss-streak system, and b622 replaces every StatRange triple
// (base/number/sides) with a two-int RANGE (base/spread) -- both shift every field after them, so
// old saves must be rejected outright. This ONE letter covers the whole round-50 break.
// b557 (owner round-45): SAVE BREAK 'r' -> 't' (mainline skips 's', which mapgen_variety_v2 owns, so
// the two branches never load each other's bytes; mapgen's next is 'u'). This round REMOVED catalog
// items (a grapnel and line, a censer of embers, an executioner's falchion, a heavy maul) -- every
// ground-item index shifts, so old saves must be rejected outright.
// b552 (owner round-44): SAVE BREAK 'p' -> 'r' (mainline skips 'q', which mapgen_variety_v2 owns, so
// the two branches never load each other's bytes; mapgen's next is 's'). The break persists the
// RANDOM Heart-of-the-Ocean floor (Dungeon::heartFloor) the tale chose, so the choice survives a
// save/load made between telling the tale and reaching that floor.
// b536 (owner round-42): SAVE BREAK 'n' -> 'p' (mainline skips 'o', which mapgen_variety_v2 owns, so
// the two branches never load each other's bytes; mapgen's next is 'q'). The break persists monster
// damage-over-time (fire burnTurns/burnDmg/burnHotpot, venom poisoned, glaive bleedTurns/bleedPerTurn)
// + pinnedByJaw, all previously transient and lost across a save/load, and the new henrickTraded chime
// gate. (Old marker: vn/v47 batch 502 ROUND 38; vl/v45 batch 390 ROUND 26.)
                                                                  // SPRINT REMOVED WHOLE -- the v10
                                                                  // staminaUpgradesBought word is
                                                                  // dropped from the PC block, shifting
                                                                  // every field after it, so vj/vk
                                                                  // loaders reject. Mainline skips 'k'
                                                                  // (mapgen_variety_v2's round-25
                                                                  // letter) straight to 'l'; mapgen
                                                                  // takes 'm' on this round's merge (it
                                                                  // carries Cell::rubble atop the same
                                                                  // sprint drop). Next mainline break:
                                                                  // 'n'.
                                                                  // (vj (v43, b383+, ROUND 25): the
                                                                  // mid-band fill -- 4 gear + 3 mid
                                                                  // monsters, both catalog counts
                                                                  // moved.)
                                                                  // (vh (v41, b373+, ROUND 23): the
                                                                  // catalog fill-out, 12+2 gear.)
                                                                  // (vf (v39, b362+, ROUND 21):
                                                                  // PC grew permaSpeed and the b365
                                                                  // Wukong furnace pair.)
                                                                  // (vd (v37, b321+, ROUND 18):
                                                                  // Monster grew the soul-bleed
                                                                  // quartet and the round's catalog
                                                                  // reworks re-wrote item identities.)
                                                                  // (vb (v35, b259+): ring of thorns
                                                                  // joined the catalog + b261 goldWarp,
                                                                  // b263 tableFound. 'Y'/v32 and 'a'/
                                                                  // v34 were mapgen's rubble line.)
                                                                  // (vX (v31, batch 172): the hotpot's
                                                                  // pooled potBank became per-serving
                                                                  // potServingVal[POT_SERVINGS_CAP].)
                                                                  // ('W'/v30 is crown's merge of the
                                                                  // b148-168 rounds; speed skipped to
                                                                  // 'X' so the letters don't collide.)
                                                                  // (vV (v29, batch 146): the hotpot
                                                                  // grew a potBuffPct field (tiered
                                                                  // special meals).) (vT/v27 was b138's
                                                                  // ammoByType[] growth; 'U'/v28 is
                                                                  // crown's merge; speed skips to 'V'.)
                                                                  // (Earlier: 'S'/v26
                                                                  // is crown's; speed skips to 'T'.)
                                                                  // (vP/'P' was b125's Pokeball rename;
                                                                  // 'Q'/v24 is crown_ascent's -- 'Q'
                                                                  // skipped here so the letters don't
                                                                  // collide across branches. crown
                                                                  // bumps to 'S'/v26 after this merge.)
                                                                  // (vN/v21 was Spikeweed Shoes +
                                                                  // PC.mineUsed.)
                                                                  // vL (v20, batch 109): five new
                                                                  // artifacts appended to the catalog
                                                                  // (surgeon's gloves REPLACED in place by
                                                                  // butcher's gloves) + the PC's bubble/
                                                                  // cape/combo/library/CO block.
                                                                  // vJ (v18, batch 106): Mjolnir removed
                                                                  // and Hermes/silhouette replaced -> the
                                                                  // item catalog's saved INDICES shifted;
                                                                  // the silhouetteUsed slot now carries
                                                                  // PC.reaperTurns. ('I'/'K' are crown_
                                                                  // ascent's -- skipped here; 'M' is next
                                                                  // there.)
                                                                  // vH (v17, batch 101): 9 ammo types
                                                                  // and Dungeon.boltBuysLeft.
                                                                  // vF (v15, batch 93): + Monster.hiddenDaggerOpened
                                                                  // and the ringwraith bend-restore trio.
                                                                  // vE (v14, batch 81): + Monster.noBounty
                                                                  // and PC.cloakDeathSaveUsed. vD was the
                                                                  // shelf special-variety sellout mask (batch 61)
                                                                  // slot -- a v10 save could hold slot 9
                                                                  // (v10: stamina; v9: shade clear-anchor)

#define ENT_NONE   (-1)
#define ENT_SHOP   (-3)
#define ITEM_NONE  (-1)
#define ITEM_HEAP  (-2)

// ---- primitives -----------------------------------------------------------------

static void wI(FILE* f, int v)        { fwrite(&v, sizeof(int), 1, f); }
static int  rI(FILE* f)               { int v = 0; if(fread(&v, sizeof(int), 1, f) != 1) v = 0; return v; }
static void wL(FILE* f, long v)       { fwrite(&v, sizeof(long), 1, f); }
static long rL(FILE* f)               { long v = 0; if(fread(&v, sizeof(long), 1, f) != 1) v = 0; return v; }

static void wS(FILE* f, const std::string& s) {
    wI(f, (int) s.size());
    fwrite(s.data(), 1, s.size(), f);
}
static std::string rS(FILE* f) {
    int n = rI(f);
    if(n < 0 || n > 4096) n = 0; // corrupt length: read nothing rather than exploding
    std::string s(n, '\0');
    if(n > 0 && fread(&s[0], 1, n, f) != (size_t) n) s.clear();
    return s;
}

// b622: a stat is two ints now (base + spread), not a dice triple -- part of this round's break.
static void wD(FILE* f, const StatRange& d) { wI(f, d.get_base()); wI(f, d.get_spread()); }
static StatRange rD(FILE* f) { int b = rI(f), sp = rI(f); return StatRange(b, sp); }

// ---- items ----------------------------------------------------------------------

static void writeItem(FILE* f, const Item& it) {
    wI(f, (int) it.type);
    wS(f, it.name); wS(f, it.description);
    wI(f, it.color); wI(f, it.rarity); wI(f, it.isArtifact); wI(f, it.eligible);
    wI(f, it.genCount); wI(f, (int) it.symbol);
    wD(f, it.damage); wD(f, it.accuracy); wD(f, it.evasion); wD(f, it.defense);
    wD(f, it.weight); wD(f, it.speed); wD(f, it.special); wD(f, it.value);
}
static Item readItem(FILE* f) {
    Item it;
    it.type = (ItemType) rI(f);
    it.name = rS(f); it.description = rS(f);
    it.color = rI(f); it.rarity = rI(f); it.isArtifact = rI(f); it.eligible = rI(f);
    it.genCount = rI(f); it.symbol = (char) rI(f);
    it.damage = rD(f); it.accuracy = rD(f); it.evasion = rD(f); it.defense = rD(f);
    it.weight = rD(f); it.speed = rD(f); it.special = rD(f); it.value = rD(f);
    return it;
}

// A ground item is usually an alias into errorCheck; dropped items are heap copies.
static void writeItemRef(FILE* f, Dungeon* d, const Item* it) {
    if(!it) { wI(f, ITEM_NONE); return; }
    if(!d->errorCheck.empty()) {
        const Item* base = &d->errorCheck[0];
        if(it >= base && it < base + d->errorCheck.size()) {
            wI(f, (int) (it - base));
            return;
        }
    }
    wI(f, ITEM_HEAP);
    writeItem(f, *it);
}
static Item* readItemRef(FILE* f, Dungeon* d) {
    int ref = rI(f);
    if(ref == ITEM_NONE) return NULL;
    if(ref == ITEM_HEAP) { Item* it = new Item(); *it = readItem(f); return it; }
    if(ref >= 0 && ref < (int) d->errorCheck.size()) return &d->errorCheck.at(ref);
    return NULL; // out-of-range reference: drop the item rather than crash
}

// ---- monsters -------------------------------------------------------------------

static void writeMonster(FILE* f, const Monster& m) {
    wI(f, m.traits); wI(f, m.row); wI(f, m.col); wI(f, m.speed);
    wS(f, m.name); wS(f, m.description);
    wI(f, m.color); wI(f, m.HP); wI(f, m.rarity); wI(f, (int) m.symbol);
    wD(f, m.damage);
    wI(f, m.dead); wI(f, m.lastAttackTurn); wI(f, m.isBoss); wI(f, m.evasion); wI(f, m.accuracy);
    wI(f, m.aware ? 1 : 0); wI(f, m.bossProps); wI(f, m.invisible); wI(f, m.frozen);
    wI(f, m.depthDmgApplied); wI(f, m.dazzled); // b621: missStreak deleted (the break)
    wI(f, m.artifactKind); wI(f, m.guardHintShown ? 1 : 0); wI(f, m.disguised ? 1 : 0);
    wI(f, m.pinned ? 1 : 0); wI(f, m.guardState); wI(f, m.guardState2); wI(f, m.slowTurns);
    wI(f, m.visionRange); wI(f, m.guardItemIdx); wI(f, m.sawMaskedPlayer ? 1 : 0);
    wI(f, m.worth);
    wI(f, m.isShade ? 1 : 0); wI(f, m.spawnHP); // v8: restless shades
    wI(f, m.hordeHeld ? 1 : 0); // v8: horde room-hold
    wI(f, m.noBounty ? 1 : 0);  // v14: summoned/escort bodies pay no gold
    wI(f, m.hiddenDaggerOpened ? 1 : 0);                 // v15: hidden dagger opener already spent
    wI(f, m.preBentSpeed); wI(f, m.preBentDmgBase); wI(f, m.wraithAddedTraits); // v15: ringwraith bend-restore
    wI(f, m.wraithStripped); // vt (b581, round 45 #15): trait bits the bend removed (ERRATIC), for the free-restore
    wI(f, m.friendly ? 1 : 0); // vJ (batch 107): Partner Pikachu rides the monster array
    wI(f, m.soulTurns); wI(f, m.soulStacks); wI(f, m.soulPreSpeed); wI(f, m.soulPreDmgBase); // vd (b321): soul bleed
    wI(f, m.carriesShard ? 1 : 0); // vn (b502): the strongest body on the Heart floor bears one shard
    // vp (b536, ROUND 42): damage-over-time was transient and vanished across a save/load -- persist
    // fire (burnTurns/burnDmg/burnHotpot), venom (poisoned), and the glaive gash (bleedTurns/bleedPerTurn),
    // plus pinnedByJaw so a saved clamp-pin keeps its "clean kind" (the already-saved pinned's partner).
    wI(f, m.burnTurns); wI(f, m.burnDmg); wI(f, m.burnHotpot);
    wI(f, m.poisoned);
    wI(f, m.bleedTurns); wI(f, m.bleedPerTurn);
    wI(f, m.pinnedByJaw ? 1 : 0);
    wI(f, m.nettedTurns); // vt (b566, round 45 #34): actions left rooted in a retiarius's net
    // vz (b708, ROUND 59): the SAME CLASS OF BUG b536 fixed for damage-over-time, found by
    // diffing every declared field against this file. Every remaining CONTROL effect was
    // transient, so a save and reload scrubbed the board clean: a netted, routed, snagged,
    // stunned foe came back free. And the multi-cell bloon FOOTPRINT (bodyR/C/Glyph/Ct/Facing)
    // was transient too, which quietly re-opened b506 on every load -- the blimp's trailer
    // stopped counting as occupied and the player walked straight through its body again.
    wI(f, m.fearTurns); wI(f, m.fearFrozen);
    wI(f, m.burrSnagged ? 1 : 0); wI(f, m.chargeStunned ? 1 : 0);
    wI(f, m.gatitoTurns); wI(f, m.netStagger ? 1 : 0); wI(f, m.glowTurns);
    wI(f, m.libVerbUsed); wI(f, m.libBaredTurns); // b755: the per-body library-verb ledger
    wI(f, m.guardAimR); wI(f, m.guardAimC); // b756: the telegraphed tile (gargoyle landing / deadeye lane)
    wI(f, m.guardAdjTurns); wI(f, m.jarHalfStep ? 1 : 0);
    wI(f, m.roninParried ? 1 : 0); wI(f, m.ambushSpent ? 1 : 0);
    wI(f, m.heraldCalled ? 1 : 0); // vF (b772, ROUND 67): a HERALD's shout is once per LIFE, so the
                                   // latch has to survive a reload -- b708's lesson exactly (control
                                   // state a save drops comes back refunded in the player's favour,
                                   // and here that refund is a whole second wake of the floor).
    wI(f, m.bodyCt); wI(f, m.bodyFacing);
    for(int b = 0; b < 6; b++) { wI(f, m.bodyR[b]); wI(f, m.bodyC[b]); wI(f, (int) m.bodyGlyph[b]); }
    // (v16 wrote knockLastAttack here; the anti-kite gate was reverted in batch 100 and v17 drops it)
}
static void readMonster(FILE* f, Monster* out) {
    int traits = rI(f), row = rI(f), col = rI(f), speed = rI(f);
    std::string name = rS(f), desc = rS(f);
    int color = rI(f), HP = rI(f), rarity = rI(f);
    char symbol = (char) rI(f);
    StatRange dmg = rD(f);
    *out = Monster(traits, row, col, speed, name, desc, color, HP, rarity, symbol, dmg);
    out->dead = rI(f); out->lastAttackTurn = rI(f); out->isBoss = rI(f);
    out->evasion = rI(f); out->accuracy = rI(f);
    out->aware = rI(f) != 0; out->bossProps = rI(f); out->invisible = rI(f); out->frozen = rI(f);
    out->depthDmgApplied = rI(f); out->dazzled = rI(f);
    out->artifactKind = rI(f); out->guardHintShown = rI(f) != 0; out->disguised = rI(f) != 0;
    out->pinned = rI(f) != 0; out->guardState = rI(f); out->guardState2 = rI(f);
    out->slowTurns = rI(f); out->visionRange = rI(f); out->guardItemIdx = rI(f);
    out->sawMaskedPlayer = rI(f) != 0;
    out->worth = rI(f);
    out->isShade = rI(f) != 0; out->spawnHP = rI(f); // v8
    out->hordeHeld = rI(f) != 0; // v8
    out->noBounty = rI(f) != 0;  // v14
    out->hiddenDaggerOpened = rI(f) != 0;                // v15
    out->preBentSpeed = rI(f); out->preBentDmgBase = rI(f); out->wraithAddedTraits = rI(f);
    out->wraithStripped = rI(f); // vt (b581, #15)
    out->friendly = rI(f) != 0; // vJ // v15
    // (v16 read knockLastAttack here; dropped in v17 with the batch-100 revert)
    out->soulTurns = rI(f); out->soulStacks = rI(f); // vd (b321): soul bleed
    out->soulPreSpeed = rI(f); out->soulPreDmgBase = rI(f);
    out->carriesShard = rI(f) != 0; // vn (b502): the borne Heart shard
    out->burnTurns = rI(f); out->burnDmg = rI(f); out->burnHotpot = rI(f); // vp (b536): fire DoT
    out->poisoned = rI(f);                                                 // vp: venom DoT
    out->bleedTurns = rI(f); out->bleedPerTurn = rI(f);                    // vp: glaive gash DoT
    out->pinnedByJaw = rI(f) != 0;                                         // vp: clamp-pin kind
    out->nettedTurns = rI(f);                                             // vt (b566, #34): retiarius's-net root
    // vz (b708, ROUND 59): the rest of the control effects, and the multi-cell body footprint
    out->fearTurns = rI(f); out->fearFrozen = rI(f);
    out->burrSnagged = rI(f) != 0; out->chargeStunned = rI(f) != 0;
    out->gatitoTurns = rI(f); out->netStagger = rI(f) != 0; out->glowTurns = rI(f);
    out->libVerbUsed = rI(f); out->libBaredTurns = rI(f); // b755
    out->guardAimR = rI(f); out->guardAimC = rI(f); // b756
    out->guardAdjTurns = rI(f); out->jarHalfStep = rI(f) != 0;
    out->roninParried = rI(f) != 0; out->ambushSpent = rI(f) != 0;
    out->heraldCalled = rI(f) != 0; // vF (b772)
    out->bodyCt = rI(f); out->bodyFacing = rI(f);
    for(int b = 0; b < 6; b++) {
        out->bodyR[b] = rI(f); out->bodyC[b] = rI(f); out->bodyGlyph[b] = (char) rI(f);
    }
}

// ---- the save directory ---------------------------------------------------------

static void saveDir(char* buf, size_t len) {
    // b773: the folder comes from Platform, never a hand-built $HOME path. Forward slashes are
    // correct on BOTH -- every Windows file API accepts them.
    // b774: platformDocumentsDir(), not platformHomeDir() + "/Documents". With OneDrive's Known
    // Folder Move on (the Windows 11 default, and on for the owner) the real Documents folder is
    // %USERPROFILE%\OneDrive\Documents; the old path wrote saves into a bare %USERPROFILE%\Documents
    // that nothing else uses, so `p` appeared to work and `-l` could never find what it wrote.
    snprintf(buf, len, "%s/327game/saves", platformDocumentsDir());
}

bool findLatestSave(char* outPath, size_t outLen) {
    char dir[400];
    saveDir(dir, sizeof(dir));
    DIR* dp = opendir(dir);
    if(!dp) return false;
    time_t best = 0;
    bool found = false;
    struct dirent* e;
    while((e = readdir(dp))) {
        const char* dot = strrchr(e->d_name, '.');
        if(!dot || strcmp(dot, ".sav") != 0) continue;
        char full[700];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if(stat(full, &st) != 0) continue;
        if(!found || st.st_mtime > best) {
            best = st.st_mtime;
            snprintf(outPath, outLen, "%s", full);
            found = true;
        }
    }
    closedir(dp);
    return found;
}

// ---- save -----------------------------------------------------------------------

static void writeLevel(FILE* f, Dungeon* d, const LevelState& L) {
    wI(f, L.numRooms);
    for(int i = 0; i < L.numRooms; i++) {
        wI(f, L.rooms[i].startPos.row); wI(f, L.rooms[i].startPos.col);
        wI(f, L.rooms[i].numRows); wI(f, L.rooms[i].numCols);
    }
    wI(f, L.numMons); wI(f, L.deadMons);
    for(int i = 0; i < L.numMons; i++) writeMonster(f, L.monsters[i]);
    for(int r = 0; r < ROWS; r++)
        for(int c = 0; c < COLS; c++) {
            const Cell& cl = L.map[r][c];
            wI(f, (int) cl.type); wI(f, cl.hardness);
            // entity: a monster's index in L.monsters, the shopkeeper, or nothing (the
            // player is never on a snapshotted grid -- saveLevel clears them first)
            int ent = ENT_NONE;
            if(cl.entity == (const Entity*) &d->shopkeeperObj) ent = ENT_SHOP;
            else if(cl.entity && L.monsters && cl.entity >= (const Entity*) &L.monsters[0]
                    && cl.entity < (const Entity*) &L.monsters[L.numMons])
                ent = (int) ((const Monster*) cl.entity - &L.monsters[0]);
            wI(f, ent);
            writeItemRef(f, d, cl.item);
        }
    for(int r = 0; r < ROWS; r++)
        for(int c = 0; c < COLS; c++) {
            // fog memory: only the type glyph and the hardness sentinel are ever read back
            wI(f, (int) L.visible[r][c].type); wI(f, L.visible[r][c].hardness);
        }
}

bool saveGameState(Dungeon* d, char* outPath, size_t outLen) {
    PC* pc = d->player;
    // Fold the ACTIVE level into its levels[] slot so the save sees one uniform shape.
    // saveLevel clears the player off the live entity grid -- restore them right after.
    saveLevel(d, pc->depth);
    if(pc->flying == 0) d->map[pc->row][pc->col].entity = pc;

    char dir[400];
    saveDir(dir, sizeof(dir));
    platformMakeDirs(dir); // may already exist; b773 creates MISSING PARENTS too, so a
                           // Windows copy unzipped outside ~/Documents/327game can save
    // b774: (long long), not (long) -- `long` is 32 bits on Windows, so the old cast narrowed
    // a time_t and only happened to still fit.
    snprintf(outPath, outLen, "%s/save_%lld.sav", dir, (long long) time(NULL));
    FILE* f = fopen(outPath, "wb");
    if(!f) return false;

    fwrite(MAGIC, 1, sizeof(MAGIC), f);
    // master item list: mutable per-run state only (the templates come from the data file)
    wI(f, (int) d->errorCheck.size());
    for(size_t i = 0; i < d->errorCheck.size(); i++) {
        wI(f, d->errorCheck.at(i).eligible);
        wI(f, d->errorCheck.at(i).genCount);
    }

    // ---- the player ----
    wI(f, pc->row); wI(f, pc->col); wI(f, pc->speed); wI(f, pc->HP); wI(f, pc->maxHP);
    wI(f, pc->visionDist); wI(f, pc->currentRoom); wI(f, pc->kills); wI(f, pc->depth);
    wI(f, pc->ammo); wI(f, pc->activeAmmo); wI(f, pc->gold);
    for(int t = 0; t < AMMO_TYPE_COUNT; t++) wI(f, pc->ammoByType[t]);
    // b784 ('J'/v68): the SEEN ledger -- which catalog templates the player has held/read.
    fwrite(pc->tplSeen, 1, TPL_SEEN_MAX, f);
    wI(f, pc->hpUpgradesBought); wI(f, pc->visionUpgradesBought);
    wI(f, pc->arrowUpgradesBought); wI(f, pc->boltUpgradesBought);
    wI(f, pc->sharpenBought); wI(f, pc->temperBought);
    wI(f, pc->packUpgradesBought); wI(f, pc->maxInventory); // v8: pack-slot upgrades
    // b390 (v45/'l'): the v10 staminaUpgradesBought word is GONE -- sprint was removed whole.
    // Dropping it from the block is this round's save break.
    wI(f, pc->freeShop ? 1 : 0); wI(f, pc->stunned); wI(f, pc->permaDamage); wI(f, pc->permaDefense);
    wI(f, pc->permaSpeed); // vf (b362): the jug's permanent all-pace bonus
    wI(f, pc->wukongTurns); wI(f, pc->wukongCooldown); // vf (b365): the chainmail's furnace
    wI(f, pc->oneRingBound ? 1 : 0); wI(f, pc->ringVeil); // vd (b324): the wraith-veil toggle rides with its curse
    wI(f, pc->clothShiny ? 1 : 0); wI(f, pc->chugShared ? 1 : 0); // vd (b327): the cloth's gift survives a save (mid-channel too)
    wI(f, pc->burstingChugJug ? 1 : 0);
    wI(f, pc->kappalaTurns); wI(f, pc->kappalaStacks); wI(f, pc->cloakCooldown); // b185: was the used-bool
    wI(f, pc->cloakDeathSaveUsed ? 1 : 0); // v14: cloak's once-per-game death rescue
    wI(f, pc->reaperTurns); wI(f, pc->whistleUsed ? 1 : 0); // vJ: kill-wind + per-floor whistle
    wI(f, pc->pikaHP); wI(f, pc->glaiveOut); // vJ (batch 107): partner + thrown-glaive state
    wI(f, pc->potServings); // vJ: the hotpot
    for(int i = 0; i < POT_SERVING_VAL_SLOTS; i++) { wI(f, pc->potServingVal[i]); } // vX (b172): per-serving
    wI(f, pc->potStreak);   // values replaced the pooled potBank (a weak find watered down the average)
    wI(f, pc->potBuffTurns); wI(f, pc->potBuffKind); wI(f, pc->potBuffPct); // potBuffPct: vV (b146)
    // vL (batch 109): the five artifacts' persistent state.
    wI(f, pc->bubbleHP); wI(f, pc->bubbleDown); // the shield-bubble (calm clock is transient)
    wI(f, pc->capeBuff); wI(f, pc->comboHits);  // the tablecloth's power + the wraps' combo
    for(int i = 0; i < LIB_CLASS_COUNT; i++) wI(f, pc->libKills[i]);   // the library's cards
    for(int i = 0; i < LIB_SPEC_COUNT; i++) wI(f, pc->libSpecKills[i]);
    wI(f, pc->coPoints); wI(f, pc->coKillPar); wI(f, pc->coDmgBank); wI(f, pc->coActive);
    wI(f, pc->mineUsed ? 1 : 0); // vN (batch 112): the floor's potato mine is spent
    wI(f, pc->pcBurnTurns); wI(f, pc->scaldLocked); // vN (batch 116): the Buldak's spice
    wI(f, pc->goldWarp); // vb (b261): the doppelganger's gold-warp survives a save
    wI(f, pc->pixiEnchant); wI(f, pc->tableState);  // vZ (b209/b213): the Pixilated
    wI(f, pc->tableDepth);                          // Crossbow's enchant + the table in the
    wI(f, pc->tableRow); wI(f, pc->tableCol);       // arrival room of the floor it was found
    wI(f, pc->tableFound ? 1 : 0);                  // vb (b263): the table's discovery flag
    wI(f, pc->crossbowPreloaded ? 1 : 0);           // vb (b265): the crossbow's racked bolt
    wI(f, pc->arriveRow); wI(f, pc->arriveCol);     // on + the current floor's arrival anchor
    wI(f, pc->stoneTurns); wI(f, pc->quickTurns);   // vZ (b210): the tactical bottles
    wI(f, pc->flightMeter); wI(f, pc->flightRegen); // vd (b323): the cloak's wind meter
    wI(f, pc->flying); wI(f, pc->poisonTurns); wI(f, pc->smokeTurns); wI(f, pc->hasteTurns);
    wI(f, pc->chugging); wI(f, pc->slowedTurns); wI(f, pc->armorShred);
    wI(f, pc->jewelShards); wI(f, pc->shardWeight);
    wD(f, pc->damage);
    for(int i = 0; i < EQUIP_SLOTS; i++) writeItem(f, pc->equipment[i]);
    wI(f, pc->itemCt);
    for(int i = 0; i < pc->itemCt; i++) writeItem(f, pc->inventory[i]);
    wI(f, pc->clothFoodCt); // vR (batch 131): Kirby's Tablecloth food bank
    for(int i = 0; i < pc->clothFoodCt; i++) writeItem(f, pc->clothFood[i]);

    // ---- vz (b708, ROUND 59): the player state a save/load used to REFUND ----
    // Found the same way as the monster block above: by diffing every declared PC field
    // against this file. Three kinds of thing were transient that must not be.
    //   COOLDOWNS -- a cooldown a reload clears is a save-scum. Save beside the bullseye
    //     lantern's bar of light, load, lay another. Same for the warhorn, the thunderclap
    //     rod, the net and the Gatito's opener. (Several of these carried a comment SAYING
    //     they were never saved; that was a decision made before they gated real abilities.)
    //   PER-FLOOR LATCHES -- frozenHeartFloorUsed is a once-per-floor auto-save. Reloading
    //     handed it back, which is the most valuable thing in the game to get twice.
    //   CARRIED STATE -- the shield-bubble's raised stance and its shieldstun, the boss
    //     stunlock cap (b399 exists to stop a 2-in-a-row chain and a reload reset it), the
    //     crossbow's racked ammo TYPE, and every accumulating buff: momentum, stomp strides,
    //     stillness, the coconut charge line, venom coats, the deep veil.
    wI(f, pc->hornCooldown); wI(f, pc->rodCooldown); wI(f, pc->netCooldown);
    wI(f, pc->lightCooldown); wI(f, pc->gatitoOpenerCd); // gatitoOpenerCd retired b710: always 0,
                                                         // the slot stays so vz/v59 still loads
    wI(f, pc->frozenHeartTurns); wI(f, pc->frozenHeartFloorUsed ? 1 : 0);
    // 'K'/v69 (b815): the loiter watch. A reload that reset the count would hand back a fresh
    // camping window, which is the exact save-scum b708 exists to prevent.
    wI(f, pc->loiterRow); wI(f, pc->loiterCol); wI(f, pc->loiterActions);
    wI(f, pc->loiterRoused ? 1 : 0);
    wI(f, pc->bubbleUp); wI(f, pc->bubbleLock); wI(f, pc->bubbleStruck); wI(f, pc->bubbleCalm);
    wI(f, pc->bubbleParryDmg); // b752: the open parry window's refund (the FOE is a pointer -- not saved)
    wI(f, pc->bossStunChain); wI(f, pc->crossbowPreloadAmmo);
    wI(f, pc->skirmishStacks); wI(f, pc->stompStride); wI(f, pc->stillTurns);
    // b750: Sonic's momentum. A run built over twenty tiles is a live buff, and b708's rule is that
    // a reload may not quietly hand one back or take one away -- so the heading and the half-step
    // ride along with the stack count, not just the total.
    wI(f, pc->sonicStacks); wI(f, pc->sonicDirR); wI(f, pc->sonicDirC); wI(f, pc->sonicHalf);
    wI(f, pc->lastActionKind); // b758: what the ronin shade last read off you
    wI(f, pc->serpentCoil ? 1 : 0); wI(f, pc->stoodGround ? 1 : 0);
    wI(f, pc->venomCoatHits); wI(f, pc->chargeSteps); wI(f, pc->chargeDr); wI(f, pc->chargeDc);
    wI(f, pc->harrierTurns); wI(f, pc->deepVeil); wI(f, pc->deepVeilTurn);
    wI(f, pc->pikaBuffTurns); wI(f, pc->pikaReturned);
    wI(f, pc->pikaChug); // vB (b744): Partner Pikachu has drunk the Chug Jug -- PERMANENT
    wI(f, pc->guardWeakened); wI(f, pc->meteorBrace); wI(f, pc->evadePrimeLeft);
    wI(f, pc->torchHeatOff ? 1 : 0); wI(f, pc->kappalaCleanse ? 1 : 0);
    wI(f, pc->potEvilServings);

    // ---- run-wide dungeon bookkeeping ----
    wI(f, d->dungeonMons); wI(f, d->bossDefeated ? 1 : 0);
    wI(f, d->shopStockCt);
    for(int i = 0; i < d->shopStockCt; i++) wI(f, d->shopStock[i]);
    wI(f, d->shopNeedsRestock ? 1 : 0); wI(f, d->heartTradeDeclined ? 1 : 0);
    wI(f, d->arrowBuysLeft); // v12: the AMMO shelf's per-restock arrow ration
    wI(f, d->boltBuysLeft);  // v16: ...and the bolt ration
    wI(f, d->specialSold);   // v13: which special varieties sold out this stock cycle
    wI(f, d->bloonPrizeIdx); // vN (batch 115): the Quartet in bloon-family escrow
    wI(f, d->bossAnnounced ? 1 : 0); wI(f, d->layersCleared); wI(f, d->artifactDrought);
    wI(f, d->totalPlayerTurns); wI(f, d->maxClearedDepth);
    // 'H' (crown_ascent_v2): THE ASCENT's run state -- the phase, the threshold latches,
    // the guardian ledger, and the Wallwright's standing masonry (see the break note atop).
    wI(f, d->ascentPhase);
    wI(f, (int) d->guardiansMet);
    wI(f, d->thresholdRead ? 1 : 0);
    wI(f, d->thresholdStair ? 1 : 0);
    wI(f, d->thresholdSecretDone ? 1 : 0);
    wI(f, d->ascWallCt);
    for(int i = 0; i < d->ascWallCt && i < ASC_WALL_MAX; i++) {
        wI(f, d->ascWallR[i]); wI(f, d->ascWallC[i]);
        wI(f, d->ascWallTtl[i]); wI(f, d->ascWallOwner[i]);
        wI(f, (int) d->ascWallWas[i]);
    }
    for(int i = 0; i <= MAX_DEPTH; i++) {
        wI(f, d->floorWorthLeft[i]); wI(f, d->floorLootLeft[i]);
        wI(f, d->floorKilledOn[i] ? 1 : 0); wI(f, d->floorArtifactBanned[i] ? 1 : 0);
        wI(f, d->floorLeftAtTurn[i]);
        wI(f, d->floorActions[i]); wI(f, d->restlessThreshold[i]); // v8: restless clock
        wI(f, d->clearedAtAction[i]); // v9: shade clock's clear-anchor
        wI(f, d->greetDone[i] ? 1 : 0); // v8: Henrick's one-offer-per-depth latch
    }
    for(int i = 0; i <= MAX_DEPTH; i++) wI(f, d->levelCleared[i] ? 1 : 0);
    wI(f, d->fullMapLit ? 1 : 0); wI(f, d->arrivalStairOrdinal);
    wI(f, d->heartDepth); wI(f, d->heartMonsTotal); wI(f, d->heartWeightBase);
    wI(f, d->heartItemIdx); wI(f, d->heartAnnounce ? 1 : 0); wI(f, d->heartFused ? 1 : 0);
    wI(f, d->heartShardProc); wI(f, d->guardDropIdx);
    // vn (b502, owner round-38): the Heart-of-the-Ocean shard hunt survives save/load now. The
    // story flags, the trade state, and every uncollected fragment tile + its glint tally ride
    // along (jewelShards/shardWeight already live on the PC record; carriesShard on the monster).
    wI(f, d->heartStoryTold ? 1 : 0); wI(f, d->heartFloor); // vr (b552): the random Heart floor
    wI(f, d->heartShardsPlaced ? 1 : 0);
    wI(f, d->heartIntroShown ? 1 : 0); wI(f, d->heartTradeState);
    wI(f, d->henrickTraded ? 1 : 0); // vp (b536): the chime radar gate persists
    // vx (b663, owner round-54): Meta Knight's arena -- its bounds and whether it has been
    // entered (which is what lights it for good and seals it).
    wI(f, d->mkArenaR0); wI(f, d->mkArenaC0); wI(f, d->mkArenaR1); wI(f, d->mkArenaC1);
    wI(f, d->mkArenaEntered ? 1 : 0);
    wI(f, d->heartShardCt);
    for(int i = 0; i < d->heartShardCt && i < 16; i++) {
        wI(f, d->heartShardR[i]); wI(f, d->heartShardC[i]); wI(f, d->heartShardFlashed[i]);
    }
    wI(f, d->smokeRow); wI(f, d->smokeCol); // v8: live smoke-cloud center
    wI(f, d->shopkeeperObj.row); wI(f, d->shopkeeperObj.col);
    // b745: the shopkeeper's per-run stock disposition salt takes the long-standing RESERVED
    // long -- that is what a reserved slot is for, so the run identity costs no new field and NO
    // SAVE BREAK. A vB save written before b745 has 0 here, which pickStock reads as "draw a
    // fresh salt" (the shelf is due a restock on load anyway).
    wL(f, (long) d->shopSalt);

    // ---- every generated level ----
    for(int lvl = 0; lvl <= MAX_DEPTH; lvl++) {
        wI(f, d->levels[lvl].generated ? 1 : 0);
        if(d->levels[lvl].generated) writeLevel(f, d, d->levels[lvl]);
    }
    bool ok = fflush(f) == 0;
    fclose(f);
    debugLogEvent("SAVE wrote %s (%s)", outPath, ok ? "ok" : "I/O ERROR");
    return ok;
}

// ---- load -----------------------------------------------------------------------

static bool readLevel(FILE* f, Dungeon* d, LevelState* L) {
    int numRooms = rI(f);
    if(numRooms < 0 || numRooms > 100) return false;
    L->rooms = (Room*) mallocPlus(100 * sizeof(Room));
    L->numRooms = numRooms;
    for(int i = 0; i < numRooms; i++) {
        int sr = rI(f), sc = rI(f), nr = rI(f), nc = rI(f);
        L->rooms[i] = init_room(init_cell(sr, sc, '.', 0, NULL), nr, nc);
    }
    int numMons = rI(f), deadMons = rI(f);
    int cap = maxMonsterSlots(d);
    if(numMons < 0 || numMons > cap) { free(L->rooms); L->rooms = NULL; return false; }
    L->monsters = new Monster[cap];
    L->numMons = numMons;
    L->deadMons = deadMons;
    for(int i = 0; i < numMons; i++) readMonster(f, &L->monsters[i]);
    for(int r = 0; r < ROWS; r++)
        for(int c = 0; c < COLS; c++) {
            char type = (char) rI(f);
            int hardness = rI(f);
            int ent = rI(f);
            Entity* e = NULL;
            if(ent == ENT_SHOP) e = &d->shopkeeperObj;
            else if(ent >= 0 && ent < numMons) e = &L->monsters[ent];
            L->map[r][c] = init_cell(r, c, type, hardness, e);
            L->map[r][c].item = readItemRef(f, d);
        }
    for(int r = 0; r < ROWS; r++)
        for(int c = 0; c < COLS; c++) {
            char type = (char) rI(f);
            int hardness = rI(f);
            L->visible[r][c] = init_cell(r, c, type, hardness, NULL);
        }
    L->generated = true;
    return true;
}

bool loadGameState(Dungeon* d, const char* path) {
    FILE* f = fopen(path, "rb");
    if(!f) return false;
    char magic[8];
    if(fread(magic, 1, sizeof(magic), f) != sizeof(magic) || memcmp(magic, MAGIC, sizeof(MAGIC)) != 0) {
        fclose(f);
        return false;
    }
    int itemCount = rI(f);
    if(itemCount != (int) d->errorCheck.size()) { // the compiled catalogs changed since the save: refs are junk
        fclose(f);
        debugLogEvent("LOAD %s rejected: %d items in save vs %zu parsed", path, itemCount, d->errorCheck.size());
        return false;
    }
    for(int i = 0; i < itemCount; i++) {
        d->errorCheck.at(i).eligible = rI(f);
        d->errorCheck.at(i).genCount = rI(f);
    }

    // Tear down every generated level (the fresh-run hub included); the file rebuilds them.
    for(int lvl = 0; lvl <= MAX_DEPTH; lvl++) {
        LevelState& L = d->levels[lvl];
        if(!L.generated) continue;
        if(L.rooms) {
            for(int i = 0; i < L.numRooms; i++) {
                for(int j = 0; j < L.rooms[i].numRows; j++) free(L.rooms[i].grid[j]);
                free(L.rooms[i].grid);
            }
            free(L.rooms);
            L.rooms = NULL;
        }
        if(L.monsters) { delete[] L.monsters; L.monsters = NULL; }
        L.generated = false;
    }
    d->rooms = NULL;
    d->monsters = NULL;

    // ---- the player ----
    PC* pc = d->player;
    pc->row = rI(f); pc->col = rI(f); pc->speed = rI(f); pc->HP = rI(f); pc->maxHP = rI(f);
    pc->visionDist = rI(f); pc->currentRoom = rI(f); pc->kills = rI(f); pc->depth = rI(f);
    pc->ammo = rI(f); pc->activeAmmo = rI(f); pc->gold = rI(f);
    for(int t = 0; t < AMMO_TYPE_COUNT; t++) pc->ammoByType[t] = rI(f);
    // b784 ('J'/v68): the SEEN ledger (mirrors the write).
    if(fread(pc->tplSeen, 1, TPL_SEEN_MAX, f) != TPL_SEEN_MAX) { memset(pc->tplSeen, 0, TPL_SEEN_MAX); }
    pc->hpUpgradesBought = rI(f); pc->visionUpgradesBought = rI(f);
    pc->arrowUpgradesBought = rI(f); pc->boltUpgradesBought = rI(f);
    pc->sharpenBought = rI(f); pc->temperBought = rI(f);
    pc->packUpgradesBought = rI(f); pc->maxInventory = rI(f); // v8
    pc->maxInventory = clamp(pc->maxInventory, INVENTORY_START, INVENTORY_CAP);
    // b390 (v45/'l'): staminaUpgradesBought (v10) no longer read -- removed with sprint.
    pc->freeShop = rI(f) != 0; pc->stunned = rI(f); pc->permaDamage = rI(f); pc->permaDefense = rI(f);
    pc->permaSpeed = rI(f); // vf (b362)
    pc->wukongTurns = rI(f); pc->wukongCooldown = rI(f); // vf (b365)
    pc->oneRingBound = rI(f) != 0; pc->ringVeil = rI(f); // vd (b324)
    pc->clothShiny = rI(f) != 0; pc->chugShared = rI(f) != 0; // vd (b327)
    pc->burstingChugJug = rI(f) != 0;
    pc->kappalaTurns = rI(f); pc->kappalaStacks = rI(f); pc->cloakCooldown = rI(f); // b185: legacy 0/1 = <=1 action
    pc->cloakDeathSaveUsed = rI(f) != 0; // v14
    pc->reaperTurns = rI(f); pc->whistleUsed = rI(f) != 0; // vJ
    pc->pikaHP = rI(f); pc->glaiveOut = rI(f); // vJ (batch 107)
    pc->potServings = rI(f);
    for(int i = 0; i < POT_SERVING_VAL_SLOTS; i++) { pc->potServingVal[i] = rI(f); } // vX (b172)
    { // b257: the pot pools now -- fold any legacy per-serving FIFO values into the bank
      // at potServingVal[0] (idempotent: new-format saves carry zeros past slot 0).
        int bank = 0;
        for(int i = 0; i < POT_SERVING_VAL_SLOTS; i++) { bank += pc->potServingVal[i]; pc->potServingVal[i] = 0; }
        pc->potServingVal[0] = bank;
    }
    pc->potStreak = rI(f);
    pc->potBuffTurns = rI(f); pc->potBuffKind = rI(f); pc->potBuffPct = rI(f); // vV (b146)
    // vL (batch 109): the five artifacts' persistent state.
    pc->bubbleHP = rI(f); pc->bubbleDown = rI(f);
    pc->capeBuff = rI(f); pc->comboHits = rI(f);
    for(int i = 0; i < LIB_CLASS_COUNT; i++) pc->libKills[i] = rI(f);
    for(int i = 0; i < LIB_SPEC_COUNT; i++) pc->libSpecKills[i] = rI(f);
    pc->coPoints = rI(f); pc->coKillPar = rI(f); pc->coDmgBank = rI(f); pc->coActive = rI(f);
    pc->mineUsed = rI(f) != 0; // vN (batch 112)
    pc->pcBurnTurns = rI(f); pc->scaldLocked = rI(f); // vN (batch 116)
    pc->goldWarp = rI(f); // vb (b261)
    pc->pixiEnchant = rI(f); pc->tableState = rI(f);  // vZ (b209/b213)
    pc->tableDepth = rI(f);
    pc->tableRow = rI(f); pc->tableCol = rI(f);
    pc->tableFound = rI(f) != 0;                      // vb (b263)
    pc->crossbowPreloaded = rI(f) != 0;               // vb (b265)
    pc->arriveRow = rI(f); pc->arriveCol = rI(f);
    pc->stoneTurns = rI(f); pc->quickTurns = rI(f);   // vZ (b210)
    pc->flightMeter = rI(f); pc->flightRegen = rI(f); // vd (b323): the cloak's wind meter
    pc->flying = rI(f); pc->poisonTurns = rI(f); pc->smokeTurns = rI(f); pc->hasteTurns = rI(f);
    pc->chugging = rI(f); pc->slowedTurns = rI(f); pc->armorShred = rI(f);
    pc->jewelShards = rI(f); pc->shardWeight = rI(f);
    pc->damage = rD(f);
    for(int i = 0; i < EQUIP_SLOTS; i++) pc->equipment[i] = readItem(f);
    pc->itemCt = rI(f);
    if(pc->itemCt < 0 || pc->itemCt > INVENTORY_CAP) pc->itemCt = 0;
    for(int i = 0; i < pc->itemCt; i++) pc->inventory[i] = readItem(f);
    pc->clothFoodCt = rI(f); // vR (batch 131): Kirby's Tablecloth food bank
    if(pc->clothFoodCt < 0 || pc->clothFoodCt > CLOTH_FOOD_MAX) pc->clothFoodCt = 0;
    for(int i = 0; i < pc->clothFoodCt; i++) pc->clothFood[i] = readItem(f);
    // vz (b708): mirrors the write block exactly -- same order, same count.
    pc->hornCooldown = rI(f); pc->rodCooldown = rI(f); pc->netCooldown = rI(f);
    pc->lightCooldown = rI(f); pc->gatitoOpenerCd = rI(f);
    pc->frozenHeartTurns = rI(f); pc->frozenHeartFloorUsed = rI(f) != 0;
    pc->loiterRow = rI(f); pc->loiterCol = rI(f); pc->loiterActions = rI(f); // 'K'/v69 (b815)
    pc->loiterRoused = rI(f) != 0;
    pc->bubbleUp = rI(f); pc->bubbleLock = rI(f); pc->bubbleStruck = rI(f); pc->bubbleCalm = rI(f);
    pc->bubbleParryDmg = rI(f); pc->bubbleParryFoe = NULL; // b752
    pc->bossStunChain = rI(f); pc->crossbowPreloadAmmo = rI(f);
    pc->skirmishStacks = rI(f); pc->stompStride = rI(f); pc->stillTurns = rI(f);
    pc->sonicStacks = rI(f); pc->sonicDirR = rI(f); pc->sonicDirC = rI(f); pc->sonicHalf = rI(f); // b750
    pc->lastActionKind = rI(f); // b758
    pc->serpentCoil = rI(f) != 0; pc->stoodGround = rI(f) != 0;
    pc->venomCoatHits = rI(f); pc->chargeSteps = rI(f); pc->chargeDr = rI(f); pc->chargeDc = rI(f);
    pc->harrierTurns = rI(f); pc->deepVeil = rI(f); pc->deepVeilTurn = rI(f);
    pc->pikaBuffTurns = rI(f); pc->pikaReturned = rI(f);
    pc->pikaChug = rI(f); // vB (b744)
    pc->guardWeakened = rI(f); pc->meteorBrace = rI(f); pc->evadePrimeLeft = rI(f);
    pc->torchHeatOff = rI(f) != 0; pc->kappalaCleanse = rI(f) != 0;
    pc->potEvilServings = rI(f);
    pc->evadePrimeMon = NULL; // a raw pointer into the old monster array -- never restored
    pc->kappalaProc = false; pc->kappalaFarProc = false; pc->lowHpWarned = false; pc->lowHpFlashUntil = 0;

    // ---- run-wide dungeon bookkeeping ----
    d->dungeonMons = rI(f); d->bossDefeated = rI(f) != 0;
    d->shopStockCt = clamp(rI(f), 0, SHOP_ITEM_SLOTS);
    for(int i = 0; i < d->shopStockCt; i++) d->shopStock[i] = rI(f);
    d->shopNeedsRestock = rI(f) != 0; d->heartTradeDeclined = rI(f) != 0;
    d->arrowBuysLeft = clamp(rI(f), 0, SHOP_ARROW_MAX_BUYS); // v12
    d->boltBuysLeft = clamp(rI(f), 0, SHOP_BOLT_MAX_BUYS);   // v16
    d->specialSold = rI(f);                                  // v13
    d->bloonPrizeIdx = rI(f);                                // vN (batch 115)
    d->bossAnnounced = rI(f) != 0; d->layersCleared = rI(f); d->artifactDrought = rI(f);
    d->totalPlayerTurns = rI(f); d->maxClearedDepth = rI(f);
    // 'H' (crown_ascent_v2): THE ASCENT's run state (mirrors the write, same order + count).
    d->ascentPhase = rI(f);
    d->guardiansMet = (unsigned) rI(f);
    d->thresholdRead = rI(f) != 0;
    d->thresholdStair = rI(f) != 0;
    d->thresholdSecretDone = rI(f) != 0;
    d->ascWallCt = rI(f);
    if(d->ascWallCt < 0 || d->ascWallCt > ASC_WALL_MAX) d->ascWallCt = 0; // defensive
    for(int i = 0; i < d->ascWallCt; i++) {
        d->ascWallR[i] = rI(f); d->ascWallC[i] = rI(f);
        d->ascWallTtl[i] = rI(f); d->ascWallOwner[i] = rI(f);
        d->ascWallWas[i] = (char) rI(f);
    }
    for(int i = 0; i <= MAX_DEPTH; i++) {
        d->floorWorthLeft[i] = rI(f); d->floorLootLeft[i] = rI(f);
        d->floorKilledOn[i] = rI(f) != 0; d->floorArtifactBanned[i] = rI(f) != 0;
        d->floorLeftAtTurn[i] = rI(f);
        d->floorActions[i] = rI(f); d->restlessThreshold[i] = rI(f); // v8
        d->clearedAtAction[i] = rI(f); // v9
        d->greetDone[i] = rI(f) != 0; // v8
    }
    for(int i = 0; i <= MAX_DEPTH; i++) d->levelCleared[i] = rI(f) != 0;
    d->fullMapLit = rI(f) != 0; d->arrivalStairOrdinal = rI(f);
    d->heartDepth = rI(f); d->heartMonsTotal = rI(f); d->heartWeightBase = rI(f);
    d->heartItemIdx = rI(f); d->heartAnnounce = rI(f) != 0; d->heartFused = rI(f) != 0;
    d->heartShardProc = rI(f); d->guardDropIdx = rI(f);
    // vn (b502): the Heart shard hunt read back (mirrors the write above, same order + count).
    d->heartStoryTold = rI(f) != 0; d->heartFloor = rI(f); // vr (b552): the random Heart floor
    d->heartShardsPlaced = rI(f) != 0;
    d->heartIntroShown = rI(f) != 0; d->heartTradeState = rI(f);
    d->henrickTraded = rI(f) != 0; // vp (b536): the chime radar gate persists
    // vx (b663): Meta Knight's arena read back (mirrors the write above, same order + count).
    d->mkArenaR0 = rI(f); d->mkArenaC0 = rI(f); d->mkArenaR1 = rI(f); d->mkArenaC1 = rI(f);
    d->mkArenaEntered = rI(f) != 0;
    d->heartShardCt = rI(f);
    for(int i = 0; i < d->heartShardCt && i < 16; i++) {
        d->heartShardR[i] = rI(f); d->heartShardC[i] = rI(f); d->heartShardFlashed[i] = rI(f);
    }
    if(d->heartShardCt < 0 || d->heartShardCt > 16) d->heartShardCt = 0; // defensive: valid saves are <=16
    d->smokeRow = rI(f); d->smokeCol = rI(f); // v8
    d->shopkeeperObj.row = rI(f); d->shopkeeperObj.col = rI(f);
    d->shopSalt = (unsigned) rL(f); // b745: 0 from a pre-b745 vB save -> pickStock draws a fresh one

    // ---- every generated level ----
    for(int lvl = 0; lvl <= MAX_DEPTH; lvl++) {
        if(rI(f) == 0) continue;
        if(!readLevel(f, d, &d->levels[lvl])) { fclose(f); return false; }
    }
    fclose(f);

    // Activate the level the save was taken on: alias its arrays, restore its fog, and
    // put the player (and shopkeeper linkage) back on the live grid.
    int depth = clamp(pc->depth, 1, MAX_DEPTH); // no depth 0 anymore -- the hub is gone
    LevelState& L = d->levels[depth];
    if(!L.generated) return false; // corrupt: the active depth wasn't in the file
    memcpy(d->map, L.map, sizeof(d->map));
    for(int i = 0; i < ROWS; i++)
        memcpy(pc->visible[i], L.visible[i], COLS * sizeof(Cell));
    d->rooms = L.rooms; d->numRooms = L.numRooms;
    d->monsters = L.monsters; d->numMons = L.numMons; d->deadMons = L.deadMons;
    // Henrick never waits around: if the save was taken mid-greet, his cell (ENT_SHOP in
    // the snapshot) is scrubbed -- he packed up while you were away. Without this the cell
    // blocked movement with no keeper behind it.
    shopkeeperPackUp(d);
    if(pc->flying == 0) d->map[pc->row][pc->col].entity = pc; // airborne stays off-grid
    refreshDistanceMaps(d);
    spikeClearAll(d); // batch 112: the ground cover is transient -- a load starts it bare
    d->ramenFieldCt = 0; // b645: spilled ramen and knives in flight are transient too --
    d->mkKnifeCt = 0;    // a load starts the floor dry and the air empty
    d->mkHellFreezePending = false; // b670: ...and owing no hands-off beat
    d->mkEruptCt = 0; d->mkHellBeat = 0; // b671: ...and with the floor cold
    mkCloseBulletHell(d, "a load"); // b647: ...and with no barrage running on the wall clock
    d->evilFieldCt = 0;
    // Batch 127: Pikachu's attack target is a live-floor pointer, never serialized -- a load
    // starts him at heel (prevRow/prevCol reset too, so his first follow-step isn't stale).
    pc->pikaAttacking = 0; pc->pikaTarget = NULL; pc->prevRow = -1; pc->prevCol = -1;
    // crown_ascent_v2: the climb's transients. The latch drops (the standing leech simply
    // settles again), the telegraph marks rebuild from live monster state next tick, the
    // rite restarts, and -- load-bearing -- a mid-CLIMB save must re-swap the bestiary:
    // d->baddies was rebuilt by generateStart as the DESCENT catalog, and every mid-fight
    // minion call draws from it.
    pc->wickLeechIdx = -1;
    d->ascMarkCt = 0;
    d->ascNote = "";
    d->thresholdWalkIdx = 0;
    if(d->ascentPhase == ASCENT_CLIMB) d->baddies = ascentMonsters();
    debugLogEvent("LOAD restored %s (depth %d, turn state reset)", path, depth);
    return true;
}
