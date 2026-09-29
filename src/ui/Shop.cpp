#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ncurses.h>

#include "Shop.hpp"
#include "Entities.hpp"
#include "Items.hpp"
#include "GeneralUtil.hpp"
#include "GameConstants.hpp"
#include "Render.hpp"
#include "Sound.hpp"
#include "DebugLog.hpp"
#include "TurnInternal.hpp" // acquireStatPreview + the shared equip/unequip helpers
#include "DungeonGenerator.hpp" // b429: itemMinDepth -- the shelf obeys the b370 life windows

// Truncate a display name so the columns don't overrun.
static std::string fit(const std::string& name, int width) {
    std::string n = cleanName(name);
    if((int)n.size() > width) n = n.substr(0, width);
    return n;
}

// A shop upgrade's price doubles with each purchase, so it climbs quickly. Only VISION still
// uses it (a pure luxury); everything else scales linearly (below) so repeat buys stay
// affordable into the mid-late game instead of pricing themselves out by the 3rd purchase.
static int upgradeCost(int base, int timesBought) {
    return base * (1 << min(timesBought, SHOP_UPGRADE_MAX_SHIFT));
}

// Linear price ramp: base, base+step, base+2*step, ... Used for max HP, pack slots, ammo
// restocks, and the smith services -- repeatable purchases that track the income curve.
static int linearCost(int base, int step, int timesBought) {
    return base + step * timesBought;
}

// Buy price, floored so 0-value items (food) still cost something. Artifacts are never
// stocked at any price -- every one is carried by its dungeon guardian instead. (freeShop
// is vestigial: the Heart-of-the-Ocean trade no longer grants a free shop.)
static int buyPrice(const Item& it, bool freeShop) {
    if(freeShop) return 0;
    return max(itemValue(it), SHOP_MIN_PRICE);
}

// Sell price: the itemValue/SELL_DIVISOR trickle, but never LESS than SHOP_SELL_PCT% of what
// the same item would COST to buy -- selling loot the player can't use shouldn't feel like
// a scam (player request: floor the sale at half the buy price).
static int sellPrice(const Item& it) {
    int base = max(itemValue(it) / SELL_DIVISOR, 1);
    int floorPct = buyPrice(it, false) * SHOP_SELL_PCT / 100;
    return max(base, floorPct);
}

// Inventory slot holding an item with the given clean name, or -1 if absent.
static int findInventoryByName(const PC* pc, const char* name) {
    for(int i = 0; i < pc->itemCt; i++)
        if(cleanName(pc->inventory[i].name) == name) return i;
    return -1;
}

// The AMMO shelf (batch 60, owner spec): opens once AMMO_SHELF_MIN_CLEARED layers are
// cleared (shopping at depth 4). Arrows moved here at a FLAT price, rationed to
// SHOP_ARROW_MAX_BUYS bundles per restock (Dungeon::arrowBuysLeft); bolts keep their
// linear ramp once BOLT_UNLOCK_LAYER falls. The SPECIALS (never floor loot) are drawn at random
// from this whole table (b569 retired the mild-to-wild unlock order), as many rows as the depth
// allows (b807's specialSlots) -- quantity and price priced to power.
static const struct { int type; char key; int qty, cost; } SPECIAL_AMMO[] = {
    { AMMO_BARBED,  'B', SHOP_BARBED_QTY,  SHOP_BARBED_COST  },
    { AMMO_FIRE,    'F', SHOP_FIRE_QTY,    SHOP_FIRE_COST    },
    { AMMO_HAMMER,  'M', SHOP_HAMMER_QTY,  SHOP_HAMMER_COST  },
    { AMMO_LEECH,   'W', SHOP_LEECH_QTY,   SHOP_LEECH_COST   }, // batch 101: the sustain shot.
                                                                // 'W' for leechWOOD (batch 102:
                                                                // 'E' was already the Stamina
                                                                // upgrade AND missing from the
                                                                // shelf dispatch -- unbuyable)
    { AMMO_LANTERN, 'L', SHOP_LANTERN_QTY, SHOP_LANTERN_COST }, // (slides one unlock later)
    { AMMO_HARPOON, 'R', SHOP_HARPOON_QTY, SHOP_HARPOON_COST }, // batch 138: the winch shaft --
                                                                // soft hit, hauls the mark to you.
                                                                // 'R' for the REEL (batch 181:
                                                                // 'H' was the max-HP upgrade AND
                                                                // missing from the shelf dispatch
                                                                // -- unbuyable, the 'E' bug again)
};
#define SPECIAL_AMMO_KINDS ((int)(sizeof(SPECIAL_AMMO) / sizeof(SPECIAL_AMMO[0])))
static bool ammoShelfOpen(const Dungeon* d) { return d->maxClearedDepth >= AMMO_SHELF_MIN_CLEARED; }
// b569 (owner round-45 #9: "randomize which special arrows are available on each level -- the
// harpoon was never available before d8/9 and barbed+fire were always at low levels"): the
// depth-ramped unlock ORDER is retired. Once the shelf opens, the WHOLE pool is eligible and
// specialShown() draws SHOP_SPECIAL_SLOTS of them at random, reshuffled each layer cleared -- so
// any variety (harpoon included) can turn up at any depth, and no variety is a fixture.
static int specialUnlocked(const Dungeon* d) {
    if(!ammoShelfOpen(d)) return 0;
    return SPECIAL_AMMO_KINDS;
}
// b440 (owner round-34: "only two special arrow types are ever available at a time and they
// rotate randomly, using the same ramping logic for how many are available"): the shelf shows
// min(specialUnlocked, SHOP_SPECIAL_SLOTS) kinds -- the ramp still decides HOW MANY (1 at the
// first unlock, 2 thereafter) -- but WHICH kinds is a pseudo-random pick from the whole unlocked
// pool, seeded by maxClearedDepth so the selection is STABLE within a stock cycle and ROTATES
// when a layer is cleared (a new maxClearedDepth reshuffles it). No new serialized state, so no
// save break -- the pick is recomputed the same way on load. Replaces the old newest-first window.
// b735 (owner round-63 #12): "I never see leechwood arrows in the shop -- did I request this
// removed or is it a glitch?" A GLITCH, and a total one. b569's shuffle was seeded from
// maxClearedDepth and NOTHING ELSE, so the shelf was a pure function of depth: the same two
// varieties at the same depth in every run this game has ever played. Working the seven
// reachable depths (3..9) through it by hand gives barbed 5, fire 5, hammer 3, harpoon 2 --
// and leechwood 0, lantern 0. Two of the six varieties were unbuyable in 100% of runs, and
// the harpoon was nearly so, which is the same complaint the owner filed at b569.
//
// The fix folds the RESTOCK into the seed. shopStock is drawn fresh whenever the shelf
// restocks, it differs run to run, and it is SERIALIZED -- so the pick is stable within a
// stock cycle, rotates when a layer is cleared (exactly b569's intent), and survives a
// save/load without one new saved field or any save break.
static unsigned shelfSeed(const Dungeon* d) {
    unsigned seed = (unsigned)d->maxClearedDepth * 2654435761u + 40503u;
    for(int i = 0; i < d->shopStockCt; i++) {
        seed = seed * 1103515245u + (unsigned)(d->shopStock[i] + 1) * 2654435761u;
    }
    return seed;
}
// b807 (owner round-78 #2: "shop should have no special arrows on depth 4, one special arrow type
// on depth 5, and then 2 on depth 6 and beyond"). How many special rows the shelf carries THIS
// visit. The b440 comment above has claimed a ramp ("1 at the first unlock, 2 thereafter") since
// b569 retired the unlock order, but nothing implemented one: specialUnlocked returns the whole
// pool the instant the shelf opens, so min(n, SHOP_SPECIAL_SLOTS) has been a flat 2 at every
// counter from d4 down. Keyed off the DEPTH the player is shopping at -- the thing the owner named
// -- while the shelf's open/closed gate stays on the cleared layer that has always run it.
static int specialSlots(const Dungeon* d) {
    if(!ammoShelfOpen(d) || !d->player) { return 0; }
    if(d->player->depth < SHOP_SPECIAL_FIRST_DEPTH)  { return 0; }
    if(d->player->depth < SHOP_SPECIAL_SECOND_DEPTH) { return 1; }
    return SHOP_SPECIAL_SLOTS;
}
static bool specialShown(const Dungeon* d, int idx) {
    int n = specialUnlocked(d);
    if(idx < 0 || idx >= n) return false;
    int slots = min(n, specialSlots(d));
    if(slots <= 0) return false; // b807: the shallow counters carry no specials at all
    if(slots >= n) return true; // everything unlocked fits -- show it all
    // Seeded Fisher-Yates over [0,n); the first `slots` entries are on the shelf this cycle.
    unsigned seed = shelfSeed(d);
    int order[SPECIAL_AMMO_KINDS];
    for(int i = 0; i < n; i++) { order[i] = i; }
    for(int i = n - 1; i > 0; i--) {
        seed = seed * 1103515245u + 12345u;
        int j = (int)((seed >> 16) % (unsigned)(i + 1));
        int t = order[i]; order[i] = order[j]; order[j] = t;
    }
    for(int k = 0; k < slots; k++) { if(order[k] == idx) { return true; } }
    return false;
}

// b745 (round 64): the reachable itemPower top of each equip slot, measured over the STOCKABLE
// set -- non-artifact, rarity>0, and NON-PRIZE. Excluding prize loot matters: the ring slot's
// only template above power 12 is the prize `ring of speed` at 26, and counting it would set the
// ring floor above every ordinary ring and re-close the slot the fix exists to open. Measured
// from errorCheck rather than tabulated so adding a catalog item retunes the floors for free.
static void shelfSlotTops(const Dungeon* d, int tops[], int* catalogTop) {
    for(int t = 0; t <= (int) NONE; t++) { tops[t] = 0; }
    *catalogTop = 0;
    for(size_t i = 0; i < d->errorCheck.size(); i++) {
        const Item& it = d->errorCheck.at(i);
        if(it.isArtifact || it.rarity <= 0) continue;
        if(itemValue(it) >= HIGH_VALUE_RRTY || itemIsBuildDefining(it)) continue;
        int pw = itemPower(it), t = (int) it.type;
        if(pw > tops[t]) { tops[t] = pw; }
        if(pw > *catalogTop) { *catalogTop = pw; }
    }
}
// b760 (round 66, owner: "it feels like the player is getting a lot less items than before...
// even when given a good item loadout") -- b745 PROJECTED THE BAND'S FLOOR INTO THE SLOT AND LEFT
// EVERY OTHER SELECTOR IN CATALOG UNITS. Scaling the floor down per slot is what opened armor,
// rings, helmets and gloves to the shelf, and that part worked (measured, shelf DEFENSE per shelf
// rose 8.7 -> 16.4 at layer 5). But the CEILING stayed absolute, and no ring or glove has ever
// come near it, so inside those slots tierFit collapsed to one constant: every candidate from the
// slot's floor to its top scored SHOP_FIT_IN alike, and the draw fell through to RARITY -- which
// is highest on the weakest templates in the slot. Measured against b722, the shelf's strongest
// single ware fell 40.2 -> 30.8 power at layer 5 and 57.4 -> 41.9 at layer 9, and the offence it
// carried HALVED (55.98 -> 28.05 total damage at layer 5). Henrick stopped selling anything the
// player wanted to swap TO, which is most of the "less items" feeling: the wares were there, the
// gear was not.
//
// The fix is the symmetric one, and it deletes a function rather than adding a term: project the
// ITEM into the band's units instead of the band into the item's. pw * catalogTop / slotTop reads
// "how far up its OWN slot this template sits, expressed as if it were a weapon", so one global
// floor and one global ceiling now grade every slot -- and the ceiling finally bites in the slots
// b745 opened, which is the missing upper end of exactly the kind b745 itself was written about.
// A layer's band is then a readable statement: layer 5 sells the top half of every slot; layer 2
// sells the bottom two thirds of every slot.
//
// Utility slots (light, food, ammo) sit at power ~1 by construction, so scaling them yields
// nonsense; they keep their raw power against the unscaled floor -- which no utility passes --
// and are exempt from tierFit entirely at the draw (shelfIsUtility), bounded by a COUNT instead.
static int shelfSlotPower(int pw, ItemType type, const int tops[], int catalogTop) {
    // b796 (owner round-76: "bows seem to be far more common in the shop than on the dungeon
    // floor" -- measured true: the recurve stood on 43% of runs' shelves, the heavy crossbow
    // 30%, while the floor deals bows at ~8% of its items). The b760 projection is WHY: bows'
    // raw power (17..44) already spans the whole band the way weapons do, and scaling them
    // x catalogTop/slotTop (~x1.6) pinned the slot's top templates AT the ceiling -- tierFit
    // 400, the shelf's maximum, on every layer 5+ shelf. RANGED keeps its raw power: it is
    // the one slot whose catalog was never compressed, so the projection had nothing to
    // repair there and everything to inflate.
    if(type == Ranged) { return pw; }
    int top = tops[(int) type];
    if(catalogTop <= 0 || top < SHOP_SLOT_FLOOR_MIN_TOP) { return pw; }
    return pw * catalogTop / top;
}
// How many templates the layer's gates leave genuinely IN BAND -- the deterministic gates only
// (window, price, slot floor, ceiling), non-prize, since the prize band is gated separately and
// capped at one. This is the number b736 found to be 3 at a deep shelf; pickStock now holds it
// at SHOP_MIN_BAND_POOL by stepping the floor down, so the rarity weights always have something
// to choose among.
static int shelfBandPool(const Dungeon* d, int nextLayer, int powerFloor, int powerCeil,
                         int priceCeil, const int tops[], int catalogTop) {
    int n = 0;
    for(size_t i = 0; i < d->errorCheck.size(); i++) {
        const Item& it = d->errorCheck.at(i);
        if(it.isArtifact || it.rarity <= 0) continue;
        if(nextLayer < itemMinDepth(it)) continue;
        if(itemValue(it) >= HIGH_VALUE_RRTY || itemIsBuildDefining(it)) continue;
        if(buyPrice(it, false) > priceCeil) continue;
        int pw = shelfSlotPower(itemPower(it), it.type, tops, catalogTop); // b760: in band units
        if(pw < powerFloor) continue;
        if(pw > powerCeil) continue;
        n++;
    }
    return n;
}

// b745 (round 64, owner: "it may be easier to do a complete overhaul of how henrick puts up
// items -- a lot has changed in the game while he has stayed probably quite similar to very old
// stages of the game's development"). It had. The old pickStock was REJECTION SAMPLING: draw a
// random catalog index, run it through eight independent probabilistic gates, repeat up to 6000
// times until `target` slots filled. Three consequences, all of them measured:
//
//   1. RARITY WAS NOT A WEIGHT, IT WAS A SPEED. With thousands of attempts against five slots,
//      any item with a nonzero pass chance was near-certain to be offered; a low RRTY only made
//      the loop spin longer. That is the mechanism behind b632's lesson ("lowering every RRTY
//      together does NOTHING; the draw renormalizes") -- it was a property of the sampler.
//   2. NOBODY COULD REASON ABOUT THE OUTPUT. The shelf's composition was the emergent product of
//      eight scattered rolls, which is why b429, b513, b735 and b736 were four separate patches
//      to this one function, each fixing a different symptom of the same design.
//   3. IT HAD NO MEMORY. A full re-roll every layer clear meant no run identity (every run's
//      Henrick was the same shopkeeper) and no cost to declining a ware (it would be re-rolled).
//
// The replacement is what everyone always assumed this function did: BUILD AN EXPLICIT CANDIDATE
// LIST, give each candidate ONE readable weight, and DRAW WITHOUT REPLACEMENT. Every hard rule the
// old gates enforced is preserved and cited at its new site; every soft gate became a term of the
// weight. What is new is the last two terms -- the per-run disposition (run identity) and the slot
// spread (a varied SHELF, which is a different thing from a varied catalog).
//
// The weight, in one place:
//     rarity  x  tierFit  x  disposition  x  slotSpread  /  (1 + offeredBefore)
//
#define SHOP_CAND_MAX 256
struct ShelfCandidate { int idx; long weight; ItemType type; bool prize; };

// Utility wares -- food, ammunition, light, flasks. A DIFFERENT PRODUCT CLASS: they all sit at
// itemPower ~1 by construction, so judging them against the layer's power band is meaningless
// (measured: it drove Henrick's food from 2.08 offers per run to 0.32, which is not a balance
// decision anyone made). They are exempt from tierFit and bounded by a slot COUNT instead, so a
// shelf can carry a steak without the shelf becoming a pantry.
static bool shelfIsUtility(ItemType t) {
    return t == Food || t == Ammo || t == Light || t == Flask;
}

// tierFit: how well an item's power sits in the layer's band. Replaces the SHOP_UNDERTIER_* skip
// ramp and the flat 85% over-ceiling skip -- both were per-roll skip CHANCES, which is meaningless
// once the sampler retries, and both are expressible as a multiplier that actually holds.
// b760: `pw` arrives already projected into band units by shelfSlotPower, so ONE floor and ONE
// ceiling grade every equip slot -- the taper below is what finally distinguishes the leather
// gauntlets from the good pair, which under b745's constant-in-slot fit scored identically.
static long shelfTierFit(int pw, int powerFloor, int powerCeil) {
    if(pw > powerCeil) { return SHOP_FIT_OVER; }           // too strong for the tier: heavily suppressed
    if(pw >= powerFloor) {
        // b760: IN BAND IS A GRADIENT, NOT A VERDICT. Under b745 every candidate from the floor to
        // the ceiling scored one constant, so within a slot the draw fell through to rarity -- and
        // rarity is highest on the weakest templates, which is how a shelf of five wares came to
        // carry leather gauntlets and a worn cap on floor 3. Ramp the fit from SHOP_FIT_IN at the
        // floor to SHOP_FIT_TOP at the ceiling: Henrick still deals in every slot (the slot spread
        // is what varies the shelf), but what he puts in each one is near the top of what that
        // layer is allowed to sell, which is the whole reason to walk into the shop.
        if(powerCeil <= powerFloor) { return SHOP_FIT_IN; }
        long span = powerCeil - powerFloor;
        long pos = min((long) pw, (long) powerCeil) - powerFloor;
        return SHOP_FIT_IN + (SHOP_FIT_TOP - SHOP_FIT_IN) * pos / span;
    }
    if(powerFloor <= 0) { return SHOP_FIT_IN; }
    // Under the floor: taper by how far under, squared so a marginally-under basic still shows up
    // sometimes and genuine depth-1 trash on a deep shelf effectively never does.
    long num = (long) pw * SHOP_FIT_IN;
    long fit = num * num / ((long) powerFloor * powerFloor * SHOP_FIT_IN);
    return max(fit, (long) SHOP_FIT_UNDER_MIN);
}

// The per-run stock disposition: what THIS run's Henrick happens to deal in. A share of the
// catalog is simply UNSTOCKED for the whole run -- he found none -- and the rest is scarce,
// normal or plentiful. This is the term that makes two runs' shelves different sets rather than
// different orderings of one set, which is the actual complaint ("player does not run into the
// same items every run"). Coverage is protected at the draw site: if dispositions leave too few
// candidates the whole term is dropped for that shelf.
static long shelfDisposition(unsigned salt, int idx) {
    unsigned h = salt ^ ((unsigned) idx * 2654435761u);
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
    int roll = (int) (h % 100u);
    if(roll < SHOP_DISPO_NONE_PCT)                           { return 0; }
    if(roll < SHOP_DISPO_NONE_PCT + SHOP_DISPO_SCARCE_PCT)   { return SHOP_DISPO_SCARCE; }
    if(roll < SHOP_DISPO_NONE_PCT + SHOP_DISPO_SCARCE_PCT
            + SHOP_DISPO_NORMAL_PCT)                         { return SHOP_DISPO_NORMAL; }
    return SHOP_DISPO_PLENTY;
}

// Picks the shop's stock: distinct, non-artifact items. The number of slots and the
// item-power floor both scale with how many dungeon layers the player has cleared, so
// progress unlocks more and stronger goods. Only called when the stock is stale (first
// open, or after the player clears a level).
static void pickStock(Dungeon* d) {
    d->arrowBuysLeft = SHOP_ARROW_MAX_BUYS; // every restock refills the arrow crate (batch 60)
    d->boltBuysLeft = SHOP_BOLT_MAX_BUYS;   // ...and the bolt crate (batch 94)
    d->specialSold = 0;                     // ...and restocks every special variety (batch 61)
    // Stock for the layer PAST the deepest one the player has cleared (maxClearedDepth+1;
    // clearing floor 3 with floor 2 skipped still stocks floor-4 wares): mirror that
    // layer's own item-selection rules from placeItems -- the depth rarity gate (plus the
    // deep-level rarity bonus) and an item-power WINDOW -- so the wares track floor tier.
    // The floor rises so basics drop out as the player progresses; the ceiling rises with
    // depth so strong/pricey gear only appears once the player is deep (and rich) enough to
    // want and afford it, rather than dangling unbuyable endgame items on floor 1.
    int nextLayer   = clamp(d->maxClearedDepth + 1, 1, MAX_DEPTH);
    int target      = clamp(SHOP_ITEM_SLOTS_BASE + d->maxClearedDepth * 3 / 4, SHOP_ITEM_SLOTS_BASE, SHOP_ITEM_SLOTS);
    // Batch 176 (owner picked the shop rework): from DEEP_ITEM_LEVEL the dungeon sells power,
    // not Henrick. Deep shelves THIN (nobody restocks down here -- the stock target tapers one
    // slot per layer past d5, floored at SHOP_DEEP_MIN_SLOTS), the power ceiling FREEZES at its
    // d5 value (serviceable mid gear, consumables, ammo and services keep scaling; the shelf
    // never carries build-deciders again), and the prize band is EXCLUDED outright below --
    // with the b173 prize pity, treasure is a thing you FIND, not buy. Shops at d1-4 unchanged.
    if(nextLayer > DEEP_ITEM_LEVEL)
        target = max(SHOP_DEEP_MIN_SLOTS, target - (nextLayer - DEEP_ITEM_LEVEL));
    int powerFloor  = min(d->maxClearedDepth * SHOP_POWER_PER_LAYER, SHOP_POWER_FLOOR_MAX);
    int powerCeil   = SHOP_POWER_CEIL_BASE + min(nextLayer, DEEP_ITEM_LEVEL) * SHOP_POWER_PER_LAYER;
    int priceCeil   = SHOP_PRICE_CEIL_BASE + d->maxClearedDepth * SHOP_PRICE_CEIL_PER_LAYER;
    int rarityBonus = nextLayer >= DEEP_ITEM_LEVEL ? DEEP_RARITY_BONUS : 0;
    // b745: measure the slot tops, then hold the in-band pool at SHOP_MIN_BAND_POOL by stepping
    // the floor down. Without this the deep shelf's band was ONE template wide and no rarity
    // number anywhere could have changed what it sold.
    int slotTops[(int) NONE + 1], catalogTop = 0;
    shelfSlotTops(d, slotTops, &catalogTop);
    int bandPool = shelfBandPool(d, nextLayer, powerFloor, powerCeil, priceCeil, slotTops, catalogTop);
    int relaxed = 0;
    while(bandPool < SHOP_MIN_BAND_POOL && powerFloor > 0) {
        powerFloor = max(0, powerFloor - SHOP_BAND_RELAX_STEP);
        relaxed++;
        bandPool = shelfBandPool(d, nextLayer, powerFloor, powerCeil, priceCeil, slotTops, catalogTop);
    }
    debugLogEvent("SHOP stock d%d: target %d floor %d (relaxed %d) ceil %d price %d | band pool %d",
                  nextLayer, target, powerFloor, relaxed, powerCeil, priceCeil, bandPool);
    // b513 (owner round-40): the prize slot had drifted to "basically guaranteed" from
    // SHOP_PRIZE_MIN_LAYER on -- the fill loop below tries up to 6000 candidate draws per
    // refresh, so even a single-digit per-draw rarity chance was landing one almost every
    // time. Roll ONCE per refresh whether the prize slot is even open this cycle.
    bool prizeSlotOpen = generateValue(0, 99) < SHOP_PRIZE_APPEAR_PCT;
    if(d->shopSalt == 0) { d->shopSalt = (unsigned) generateValue(1, 1000000000); } // b745: pre-b745 save, or a fresh run

    // ---- STICKY STOCK (b745) ---------------------------------------------------------------
    // The old function reset shopStockCt to 0 here, so every layer clear re-rolled the whole
    // shelf. Two things were wrong with that: declining a ware cost nothing (it would be
    // re-offered, or replaced by an equivalent), and a run saw far more of the catalog than any
    // one shopkeeper should carry. Henrick now KEEPS what did not sell -- purchases already
    // remove their slot -- and only rotates part of the shelf per layer. What he keeps must still
    // suit the new layer, so anything that fails the layer's hard rules is cleared out first.
    int kept = 0;
    for(int i = 0; i < d->shopStockCt; i++) {
        int idx = d->shopStock[i];
        if(idx < 0 || idx >= (int) d->errorCheck.size()) { continue; }
        const Item& st = d->errorCheck.at(idx);
        if(st.isArtifact || st.rarity <= 0) { continue; }
        if(shelfIsUtility(st.type)) { continue; } // b745: consumables and commodities are RESTOCKED,
                                                 // not carried. A torch has a d1-9 window, so left
                                                 // sticky it never sold, never aged out, and sat on
                                                 // the one utility slot from d3 to d9 (measured).
        if(nextLayer < itemMinDepth(st)) { continue; }         // not yet in its life window
        if(nextLayer > itemMaxDepth(st) + SHOP_WINDOW_GRACE) { continue; } // b745: ...or aged out of it.
                                                               // Without this the sticky pass hauled
                                                               // depth-1 wares to floor 9 forever:
                                                               // measured, a torch and a NERF dagger
                                                               // rode one shelf from d2 to d5 and a
                                                               // chainmail coif from d2 to d9.
        if(buyPrice(st, false) > priceCeil) { continue; }      // no longer affordable-by-tier
        if(itemPower(st) > powerCeil
           && !(itemValue(st) >= HIGH_VALUE_RRTY || itemIsBuildDefining(st))) { continue; }
        d->shopStock[kept++] = idx;
    }
    d->shopStockCt = kept;
    for(int r = 0; r < SHOP_ROTATE_PER_LAYER && d->shopStockCt > 0; r++) {
        int drop = generateValue(0, d->shopStockCt - 1);       // make room so the shelf still moves
        for(int j = drop; j < d->shopStockCt - 1; j++) { d->shopStock[j] = d->shopStock[j + 1]; }
        d->shopStockCt--;
    }
    while(d->shopStockCt > target) { d->shopStockCt--; }       // deep shelves THIN (b176)

    // ---- BUILD THE CANDIDATE LIST ---------------------------------------------------------
    // Hard rules only -- everything that is a flat yes/no about whether Henrick could be holding
    // this at all. Each carries the batch that established it.
    ShelfCandidate cand[SHOP_CAND_MAX];
    int nc = 0;
    bool anyDispo = false;
    for(size_t i = 0; i < d->errorCheck.size() && nc < SHOP_CAND_MAX; i++) {
        const Item& it = d->errorCheck.at(i);
        if(it.isArtifact) continue;   // artifacts are NEVER sold -- guardian drops only
        if(it.rarity <= 0) continue;  // b375: rarity-0 ground MARKERS (a fallen glaive, a thrown
                                      // knife) are not wares
        // b429 (owner round-33: a composite warbow on the d3/d4 shelf, "too early for something
        // that powerful"): the b370 life window binds the shelf too -- Henrick finds his wares in
        // the same dungeon, so nothing reaches the shelf before the floor tier that introduces it.
        // b745: ...AND NOTHING AFTER THE TIER THAT RETIRES IT. b429 fixed only the window's lower
        // end; the shelf had never once consulted itemMaxDepth, though the dungeon's own placement
        // has always checked both ends. Measured: a NERF(R) dagger (window d1-4, value 11) was on
        // shelves at every depth through 9. That single missing check is most of what the retired
        // SHOP_UNDERTIER_* ramp was compensating for -- it was using a POWER heuristic to guess at
        // staleness the life window already states outright. SHOP_WINDOW_GRACE lets his stock run a
        // touch older than the floor's (he restocks from what he found on the way down), no more.
        if(nextLayer < itemMinDepth(it)) continue;
        if(nextLayer > itemMaxDepth(it) + SHOP_WINDOW_GRACE) continue;
        if(buyPrice(it, false) > priceCeil) continue; // affordability gate: nothing unbuyable
        bool already = false;                         // already on the shelf from the sticky pass
        for(int k = 0; k < d->shopStockCt; k++) { if(d->shopStock[k] == (int) i) { already = true; } }
        if(already) continue;
        // Batch 221/235 + b736: prize loot and BUILD-DEFINERS are not shelf stock. Layers
        // SHOP_PRIZE_MIN_LAYER+ may carry exactly ONE, gated by a single per-cycle appear roll
        // (b513 -- under the old sampler a single-digit chance landed one nearly every refresh).
        // Handled as its own pass after the ordinary fill, so it can never crowd the shelf.
        bool prize = itemValue(it) >= HIGH_VALUE_RRTY || itemIsBuildDefining(it);
        if(prize && (nextLayer < SHOP_PRIZE_MIN_LAYER || !prizeSlotOpen)) continue;

        // ---- the weight, in one expression ----
        // b429: the deep-shelf rarity lift is capped at the item's OWN rarity, so it can at most
        // double an item's odds -- common wares take the near-full lift, rare gear stays rare.
        // b513: prize loot takes SHOP_TREASURE_RARITY_BONUS (a cut) instead of the lift.
        int effRarity = prize ? SHOP_TREASURE_RARITY_BONUS : min(rarityBonus, it.rarity);
        long w = max(1, it.rarity + effRarity);
        {   // b760: utility is exempt from the BAND (power ~1 by construction), but it must still
            // be scored on the same scale as gear or the tier ramp below would price it off the
            // shelf -- b745's food fix (2.08 -> 0.32 offers per run, restored) undone by accident.
            // It sits at the band's midpoint: as attractive as a merely-adequate piece of gear.
            int bandPw = shelfSlotPower(itemPower(it), it.type, slotTops, catalogTop);
            long fit = shelfIsUtility(it.type) ? SHOP_FIT_UTILITY
                                               : shelfTierFit(bandPw, powerFloor, powerCeil);
            w = w * fit / SHOP_FIT_IN;
        }
        long dispo = shelfDisposition(d->shopSalt, (int) i);
        if(dispo > 0) { anyDispo = true; }
        w = w * dispo / SHOP_DISPO_NORMAL;
        w = w / (1 + it.genCount / SHOP_REPEAT_DECAY_PER); // mild: copies already generated this run
        if(w < 0) { w = 0; }
        cand[nc].idx = (int) i; cand[nc].weight = w; cand[nc].type = it.type; cand[nc].prize = prize;
        nc++;
    }
    // COVERAGE GUARD: the disposition term is allowed to zero out most of the catalog, so if it
    // has left too little to stock a shelf, drop that term for this shelf rather than showing the
    // player an empty counter. (The same guard covers a catalog too small for the dispositions.)
    int live = 0;
    for(int i = 0; i < nc; i++) { if(cand[i].weight > 0 && !cand[i].prize) { live++; } }
    if(live < target - d->shopStockCt + SHOP_DISPO_RELAX_MARGIN || !anyDispo) {
        for(int i = 0; i < nc; i++) {
            if(cand[i].weight > 0) { continue; }
            const Item& it = d->errorCheck.at(cand[i].idx);
            int effRarity = cand[i].prize ? SHOP_TREASURE_RARITY_BONUS : min(rarityBonus, it.rarity);
            long w = max(1, it.rarity + effRarity);
            int bandPw = shelfSlotPower(itemPower(it), it.type, slotTops, catalogTop); // b760
            long fit = shelfIsUtility(it.type) ? SHOP_FIT_UTILITY
                                               : shelfTierFit(bandPw, powerFloor, powerCeil);
            w = w * fit / SHOP_FIT_IN;
            cand[i].weight = max(w, 1L);
        }
    }

    // ---- WEIGHTED DRAW WITHOUT REPLACEMENT ------------------------------------------------
    // One pick per empty slot. After each pick the SLOT SPREAD term divides down every remaining
    // candidate sharing that equip slot, so a shelf does not come out four weapons deep -- the
    // deep pool used to be half weapons and the player's other five slots went unserved for the
    // whole back half of a run. This is the term that makes the SHELF varied, as distinct from
    // making the catalog varied.
    int utilityOn = 0;
    for(int i = 0; i < d->shopStockCt; i++) {
        if(shelfIsUtility(d->errorCheck.at(d->shopStock[i]).type)) { utilityOn++; }
    }

    // ---- THE HEADLINE WARE (b760) ----------------------------------------------------------
    // The slot spread deliberately scatters a five-ware shelf across ten equip slots, which is
    // what the owner asked for in round 64 -- but scattering alone means the shelf's STRONGEST
    // offering is whatever the scatter happened to land on. Measured across b745's shelves, the
    // best single ware fell from power 40.2 to 30.8 at layer 5 and 57.4 to 41.9 at layer 9: a
    // varied shelf with nothing on it worth the walk. So one slot per shelf is the headline, drawn
    // before the spread starts and weighted by the CUBE of the item's position in the band, which
    // makes it near-certain to be something at the top of what this layer may sell. The other
    // wares stay varied; the shelf keeps a reason to exist. Skipped if the sticky pass already
    // carried a top-of-band ware over -- Henrick does not need two headliners.
    if(d->shopStockCt < target && powerCeil > powerFloor) {
        bool haveHeadline = false;
        for(int i = 0; i < d->shopStockCt; i++) {
            const Item& st = d->errorCheck.at(d->shopStock[i]);
            if(shelfIsUtility(st.type)) { continue; }
            int bp = shelfSlotPower(itemPower(st), st.type, slotTops, catalogTop);
            if(bp - powerFloor >= (powerCeil - powerFloor) * SHOP_HEADLINE_BAR_PCT / 100) { haveHeadline = true; }
        }
        long total = 0;
        std::vector<long> hw(nc, 0);
        for(int i = 0; i < nc; i++) {
            if(cand[i].prize || cand[i].weight <= 0 || shelfIsUtility(cand[i].type)) { continue; }
            const Item& it = d->errorCheck.at(cand[i].idx);
            int bp = shelfSlotPower(itemPower(it), it.type, slotTops, catalogTop);
            long pos = clamp(bp - powerFloor, 0, powerCeil - powerFloor);
            long span = powerCeil - powerFloor;
            // cube of the band position, kept in range by dividing through span each step
            long emph = pos * pos / span * pos / span;
            hw[i] = cand[i].weight * max(emph, 1L);
            total += hw[i];
        }
        if(!haveHeadline && total > 0) {
            long roll = (long) generateValue(0, (int) min(total - 1, (long) 2000000000));
            for(int i = 0; i < nc; i++) {
                if(hw[i] <= 0) { continue; }
                roll -= hw[i];
                if(roll < 0) {
                    d->shopStock[d->shopStockCt++] = cand[i].idx;
                    debugLogEvent("SHOP headline d%d: %s (band %d of %d..%d)", nextLayer,
                                  cleanName(d->errorCheck.at(cand[i].idx).name).c_str(),
                                  shelfSlotPower(itemPower(d->errorCheck.at(cand[i].idx)),
                                                 cand[i].type, slotTops, catalogTop),
                                  powerFloor, powerCeil);
                    ItemType picked = cand[i].type;
                    cand[i].weight = 0;
                    for(int k = 0; k < nc; k++) {
                        if(cand[k].type == picked) { cand[k].weight = cand[k].weight * SHOP_SLOT_SPREAD_PCT / 100; }
                    }
                    break;
                }
            }
        }
    }

    while(d->shopStockCt < target) {
        if(utilityOn >= SHOP_UTILITY_MAX_SLOTS) { // the pantry bound: gear owns the rest of the shelf
            for(int i = 0; i < nc; i++) { if(shelfIsUtility(cand[i].type)) { cand[i].weight = 0; } }
        }
        long total = 0;
        for(int i = 0; i < nc; i++) { if(!cand[i].prize) { total += cand[i].weight; } }
        if(total <= 0) { break; }
        long roll = (long) generateValue(0, (int) min(total - 1, (long) 2000000000));
        int pick = -1;
        for(int i = 0; i < nc; i++) {
            if(cand[i].prize) { continue; }
            roll -= cand[i].weight;
            if(roll < 0) { pick = i; break; }
        }
        if(pick < 0) { break; }
        d->shopStock[d->shopStockCt++] = cand[pick].idx;
        ItemType picked = cand[pick].type;
        if(shelfIsUtility(picked)) { utilityOn++; }
        cand[pick].weight = 0; // without replacement
        for(int i = 0; i < nc; i++) {
            if(cand[i].type == picked) { cand[i].weight = cand[i].weight * SHOP_SLOT_SPREAD_PCT / 100; }
        }
    }

    // ---- THE ONE PRIZE OFFERING (b235/b513/b736) -------------------------------------------
    // Its own pass, after the ordinary shelf is built, so the splurge is genuinely an extra
    // rather than something that competed for the shelf's ordinary slots.
    if(prizeSlotOpen && nextLayer >= SHOP_PRIZE_MIN_LAYER) {
        bool haveOne = false;
        for(int i = 0; i < d->shopStockCt; i++) {
            const Item& st = d->errorCheck.at(d->shopStock[i]);
            if(itemValue(st) >= HIGH_VALUE_RRTY || itemIsBuildDefining(st)) { haveOne = true; }
        }
        long total = 0;
        for(int i = 0; i < nc; i++) { if(cand[i].prize) { total += cand[i].weight; } }
        if(!haveOne && total > 0) {
            long roll = (long) generateValue(0, (int) min(total - 1, (long) 2000000000));
            for(int i = 0; i < nc; i++) {
                if(!cand[i].prize) { continue; }
                roll -= cand[i].weight;
                if(roll < 0) {
                    if(d->shopStockCt < SHOP_ITEM_SLOTS) { d->shopStock[d->shopStockCt++] = cand[i].idx; }
                    else                                 { d->shopStock[SHOP_ITEM_SLOTS - 1] = cand[i].idx; }
                    break;
                }
            }
        }
    }
    debugLogEvent("SHOP stock d%d: %d wares (kept %d) | target %d floor %d(relax %d) ceil %d price %d | cand %d live %d",
                  nextLayer, d->shopStockCt, kept, target, powerFloor, relaxed, powerCeil, priceCeil, nc, live);

    // Early-game affordability guarantee: a fresh delver banks ~100g, but the roll above can
    // land the whole stock in the 150-180g band. Through SHOP_CHEAP_MAX_LAYERS cleared layers,
    // force at least SHOP_CHEAP_SLOTS wares to cost SHOP_CHEAP_PRICE or less, replacing the
    // priciest picks with random cheap items (power floor waived -- basics are the point).
    if(d->maxClearedDepth <= SHOP_CHEAP_MAX_LAYERS) {
        int cheap = 0;
        for(int i = 0; i < d->shopStockCt; i++)
            if(buyPrice(d->errorCheck.at(d->shopStock[i]), false) <= SHOP_CHEAP_PRICE) cheap++;
        int cguard = 0;
        while(cheap < SHOP_CHEAP_SLOTS && cguard < 4000 && d->shopStockCt > 0) {
            cguard++;
            int idx = generateValue(0, d->errorCheck.size() - 1);
            Item& it = d->errorCheck.at(idx);
            if(it.isArtifact || !it.eligible) continue;
            if(buyPrice(it, false) > SHOP_CHEAP_PRICE) continue;
            if(generateValue(0, 99) >= it.rarity) continue; // still respect base rarity
            bool dup = false;
            for(int i = 0; i < d->shopStockCt; i++) if(d->shopStock[i] == idx) dup = true;
            if(dup) continue;
            // Swap out the most expensive current slot.
            int worst = 0;
            for(int i = 1; i < d->shopStockCt; i++)
                if(buyPrice(d->errorCheck.at(d->shopStock[i]), false)
                   > buyPrice(d->errorCheck.at(d->shopStock[worst]), false)) worst = i;
            d->shopStock[worst] = idx;
            cheap++;
        }
    }

    // Batch 190 (owner): at the mid-game-wall layers (stocked-for d6-8), half of Henrick's
    // restocks carry the big healing consumable. It DISPLACES the priciest ware when the
    // shelf is full, so the guarantee trades shelf power for survivability rather than
    // adding to it -- the strong finds stay exploration's. (d9 stocks are the boss layer's;
    // no guarantee there.)
    // b779: that consumable is the FILET MIGNON PHO -- b766's rename of "a healing potion".
    // This search was the rename sweep's one missed literal, so from b766 until now the
    // guarantee matched NOTHING and the mid-game shop never carried its promised heal.
    if(nextLayer >= SHOP_HEAL_MIN_LAYER && nextLayer <= SHOP_HEAL_MAX_LAYER
       && generateValue(0, 99) < SHOP_HEAL_STOCK_PCT) {
        int healIdx = -1;
        for(int i = 0; i < (int)d->errorCheck.size(); i++) {
            if(cleanName(d->errorCheck.at(i).name) == "Filet mignon pho") { healIdx = i; break; }
        }
        bool have = false;
        for(int i = 0; healIdx >= 0 && i < d->shopStockCt; i++) {
            if(d->shopStock[i] == healIdx) { have = true; }
        }
        if(healIdx >= 0 && !have) {
            if(d->shopStockCt < target) {
                d->shopStock[d->shopStockCt++] = healIdx;
            } else if(d->shopStockCt > 0) {
                int worst = 0; // the draught takes the most expensive slot -- gear makes way
                for(int i = 1; i < d->shopStockCt; i++) {
                    if(buyPrice(d->errorCheck.at(d->shopStock[i]), false)
                       > buyPrice(d->errorCheck.at(d->shopStock[worst]), false)) { worst = i; }
                }
                d->shopStock[worst] = healIdx;
            }
        }
    }
}

// b704: the odds harness's seam onto the shelf. tools/item_odds.cpp sets maxClearedDepth and
// asks for a restock so the published shop odds are pickStock's OWN output -- the alternative
// (re-implementing the six gates above in the tool) is a page that quietly goes stale the first
// time anyone retunes a gate. Nothing in the game calls this; openShop still restocks itself.
void shopRestockNow(Dungeon* d) {
    pickStock(d);
    d->shopNeedsRestock = false;
}

// A kindly old shopkeeper: crinkled smiling eyes and a long white beard.
// (He used to wear round spectacles -- "(o o)" -- but they made him look
// like a monkey, per the shop's most loyal customer. The glasses are gone;
// batch 54 gave his face its side bars back and took the '-quotes off his
// nose, per the same discerning eye.)
static const char* SHOPKEEPER_ART[] = {
    "    .-\"\"\"-.",
    "   / .---. \\",
    "   |  - -  |",
    "   |   -   |",
    "   \\ \\___/ /",
    "  /`-.___.-'\\",
    "  |  W W W  |",
};

// Word-wraps Old Henrick's speech at `width` columns, printing successive lines at
// (row++, col). Returns the row after the last printed line. Breaks on word boundaries.
static int printSpeech(int row, int col, int width, const char* text) {
    std::string line, word, s = text;
    s += ' ';
    for(size_t i = 0; i < s.size(); i++) {
        if(s[i] != ' ') { word += s[i]; continue; }
        if(!line.empty() && (int)(line.size() + 1 + word.size()) > width) {
            mvprintw(row++, col, "%s", line.c_str());
            line.clear();
        }
        if(!line.empty()) line += ' ';
        line += word;
        word.clear();
    }
    if(!line.empty()) mvprintw(row++, col, "%s", line.c_str());
    return row;
}

// b737 (owner round-63 #13): "add a TEMPORARY counter for turns and time spent in henrick's UI
// for playtesting heart of the ocean." The tale's trigger is HEART_STORY_SHOP_MS of wall clock in
// a SINGLE visit (b701/b502) plus a depth-scaled action tally (b749) and the player has no way to
// see how close they are, which makes testing it a matter of counting under your breath. The
// stopwatch is a file-static rather than a new Dungeon field: a visit-scoped clock is transient by
// nature (b701's own note -- a save/load mid-visit is not a thing that happens) and this way there
// is NO save-format change to unpick when the readout comes out.
// DELETE THE READOUT AND ITS USES when the Heart floor is done being tested -- but note that as of
// b749 the ACTION TALLY IS PART OF THE TRIGGER, living in Dungeon::heartShopActions where it is
// serialized. It is not part of this readout and must survive its removal.
static long g_heartVisitStartMs = 0; // wall clock at which this visit's counter opened
static int  g_heartPlaytestRow  = 0; // screen row the readout last painted on (so a poll tick can
                                     // repaint JUST that row without clearing the whole counter)
int heartStoryActionsNeeded(int depth); // b749: the depth-scaled half of the trigger (below)

// b737 (TEMPORARY): paint the playtest readout. Split out of drawShop so the b716 poll loop can
// refresh it every HEART_TALE_POLL_MS -- the clock has to be seen RUNNING while the player stands
// still, which is exactly the case the tale's trigger is about. Delete with the statics above.
static void drawHeartPlaytestLine(Dungeon* d) {
    if(g_heartVisitStartMs <= 0 || g_heartPlaytestRow <= 0) { return; }
    long secs = (nowMs() - g_heartVisitStartMs) / 1000;
    move(g_heartPlaytestRow, 0);
    clrtoeol();
    attron(COLOR_PAIR(COLOR_MAGENTA));
    if(d->heartStoryTold)
        mvprintw(g_heartPlaytestRow, 2, "[playtest] visit: %d actions, %lds -- TALE TOLD (Heart on floor %d)",
                 d->heartShopActions, secs, d->heartFloor);
    else
        // b749: BOTH halves, since either can be the one still outstanding -- the tally is the
        // depth-scaled bar for THIS floor, so the readout has to say which floor's bar it is.
        mvprintw(g_heartPlaytestRow, 2, "[playtest] visit: %d/%d actions (d%d), %lds/%lds to the tale",
                 d->heartShopActions, heartStoryActionsNeeded(d->player->depth), d->player->depth,
                 secs, (long)(HEART_STORY_SHOP_MS / 1000));
    attroff(COLOR_PAIR(COLOR_MAGENTA));
    refresh();
}

static void drawShop(Dungeon* d, const char* msg) {
    PC* pc = d->player;
    clear();
    // Two columns: BUY keeps the whole left side (so long ware names never get chopped);
    // the You/EQUIPPED panel sits right, with SELL stacked BENEATH it. (The old third
    // column squeezed the buy names to 22 chars -- "Gauntlets of the duelist" lost its
    // tail -- and the sell list is short enough to share the right column.)
    int LX = 2;
    int YX = 55; // You/EQUIPPED/SELL panel, pinned beside the BUY column (nudged 50->55 so the
                 // wider upgrade lines -- pack slot -- no longer collide with this column)
    const char* buyHdr   = "-- BUY: upgrades (prices rise each purchase) --";
    const char* waresHdr = "-- BUY: wares (restock by clearing a level) --";
    int hdrEnd = LX + (int)strlen(buyHdr);        // speech wraps flush with the buy header's end
    int wareW  = clamp(hdrEnd - LX - 12, 22, 34); // ware-name width, chop-proof for current stock

    const char* title = "===  T H E   S H O P  ===";
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(0, max(0, (min(COLS, YX + 41) - (int)strlen(title)) / 2), "%s", title);
    attroff(COLOR_PAIR(COLOR_YELLOW));

    // shopkeeper portrait (left) + speech, wrapped so no line runs past the buy header
    attron(COLOR_PAIR(COLOR_YELLOW));
    for(int i = 0; i < 7; i++) mvprintw(2 + i, 2, "%s", SHOPKEEPER_ART[i]);
    attroff(COLOR_PAIR(COLOR_YELLOW));
    attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(3, 18, "Old Henrick, the Shopkeeper"); attroff(COLOR_PAIR(COLOR_CYAN));
    int sw = hdrEnd - 18, sr = 5;
    if(pc->freeShop) {
        sr = printSpeech(sr, 18, sw, "\"For you, my friend, the price is always nothing.\"");
        sr = printSpeech(sr, 18, sw, "\"Take whatever your heart desires -- it's all yours.\"");
    } else {
        sr = printSpeech(sr, 18, sw, "\"Well met, traveler! Come in out of the cold.\"");
        sr = printSpeech(sr, 18, sw, "\"Have a look at my wares -- take your time, take your time.\"");
    }

    // right column: player status, the full equipped loadout, then the sell list --
    // stacked so the buy column keeps the whole width to itself.
    attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(2, YX, "-------------- YOU --------------"); attroff(COLOR_PAIR(COLOR_CYAN));
    mvprintw(3, YX, "Gold   %6dg", pc->gold);
    mvprintw(4, YX, "HP     %d/%d", pc->HP, pc->maxHP);
    // Batch 299 (owner): the wide YOU panel lists what the player holds of EACH ammo type
    // (short names, the active type flagged *), not just the active count -- so a shopper can
    // see their whole quiver before deciding what to restock.
    {
        static const char* ammoShort[AMMO_TYPE_COUNT] =
            { "arrow", "bolt", "stone", "knife", "barbed", "fire", "hammer", "lantern", "leech", "harpoon" };
        char ammoLine[128];
        int off = snprintf(ammoLine, sizeof(ammoLine), "Ammo:");
        bool any = false;
        for(int t = 0; t < AMMO_TYPE_COUNT; t++) {
            if(pc->ammoByType[t] <= 0 && t != pc->activeAmmo) continue;
            off += snprintf(ammoLine + off, sizeof(ammoLine) - off, " %s %d%s",
                            ammoShort[t], pc->ammoByType[t], t == pc->activeAmmo ? "*" : "");
            any = true;
            if(off > 88) break; // keep the line inside the panel (YX=55 .. screen edge)
        }
        if(!any) snprintf(ammoLine + off, sizeof(ammoLine) - off, " (none)");
        mvprintw(5, YX, "%s", ammoLine);
    }
    mvprintw(6, YX, "Depth  %d   Kills %d", pc->depth, pc->kills);
    // The Mv/Atk/Rng trio is the three-way SPEED (move / melee draw / bow draw) -- label it
    // as such so a shopper doesn't read them as attack/damage numbers (owner: "make it clear").
    if(playerHasEquipped(*pc, "Sonic's Blue High-Tops")) // the artifact keeps its numbers secret (b63)
        mvprintw(7, YX, "Vision %d  Speed: SONIC", pc->visionDist);
    else
        mvprintw(7, YX, "Vision %d  Speed Mv%d Atk%d Rng%d", pc->visionDist, pc->speed, pc->attackSpeed, pc->rangedSpeed);
    // Combat totals so a shopper can judge a purchase against what they field right now
    // (mirrors the in-dungeon sidebar; melee Atk excludes the bow, per calculateDamage).
    int atk = pc->damage.avg() + pc->permaDamage, def = pc->permaDefense, acc = 0;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc->equipment[i].type == NONE) continue;
        if(i != RANGED_SLOT) atk += pc->equipment[i].damage.avg();
        def += pc->equipment[i].defense.avg();
        acc += pc->equipment[i].accuracy.avg();
    }
    // b593 (owner round-46 #12): the Roman breastplate's defense is DERIVED from your melee damage (b729: a third) -- the
    // in-dungeon sidebar and inspect already fold it in, but this shop readout only summed defense
    // DICE (the breastplate's is 0), so its guard "didn't appear" while shopping. Mirror it here too.
    if(playerHasEquipped(*pc, "Roman breastplate")) { def += expectedMeleeDamage(pc) / ROMAN_DEF_DIVISOR; }
    mvprintw(8, YX, "Atk    %d   Def %d", atk, def);
    mvprintw(9, YX, "Acc    %d   Eva %d%%", acc, playerEvasionPct(*pc));
    int er = 11;
    attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(er++, YX, "----- EQUIPPED ('w' fit / 't' remove) -----"); attroff(COLOR_PAIR(COLOR_CYAN));
    // b788 (owner round-75 #13): EVERY wearable slot shows, empty ones as N/A, so the player
    // can see at a glance which slots a ware would fill. The letters still label only the
    // WORN rows in list order (pressing 't' then the letter removes that one; the letters are
    // read only inside that sub-prompt, never at the top level). The One Ring's extra fingers
    // (ring slots C/D) only appear while something occupies them.
    int worn = 0;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc->equipment[i].type == NONE) {
            if(i >= RING_SLOT_A + 2) continue; // the cursed spare fingers stay off an empty list
            // b821 (owner round-80 #4): a two-hander's off-hand is not EMPTY, it is FULL of the
            // same weapon -- "N/A" read as "you have a free hand, buy something for it", which is
            // the opposite of true, and the shop is exactly where that misreading costs gold. The
            // sidebar has said "(pinned by the two-hander)" since b80; the counter says it the way
            // the owner asked for, by naming the weapon that fills the hand. No letter: there is
            // nothing here to 't' off on its own -- unequipping the weapon frees both hands.
            if(i == OFFHAND_SLOT && itemTwoHanded(pc->equipment[WEAPON_SLOT])) {
                mvprintw(er++, YX, "   %-8s %s (two-handed)", eqSlotToString(i).c_str(),
                         fit(pc->equipment[WEAPON_SLOT].name, 18).c_str());
                continue;
            }
            attron(A_DIM);
            mvprintw(er++, YX, "   %-8s N/A", eqSlotToString(i).c_str());
            attroff(A_DIM);
            continue;
        }
        mvprintw(er++, YX, "%c) %-8s %s", 'a' + worn, eqSlotToString(i).c_str(), fit(pc->equipment[i].name, 32).c_str());
        worn++;
    }

    // SELL sits directly beneath the equipped panel (same column).
    attron(COLOR_PAIR(COLOR_CYAN));
    if(pc->itemCt > 0) mvprintw(er++, YX, "---------- SELL (a-%c) ----------", 'a' + pc->itemCt - 1);
    else               mvprintw(er++, YX, "------------- SELL -------------");
    attroff(COLOR_PAIR(COLOR_CYAN));
    if(pc->itemCt == 0) {
        mvprintw(er++, YX, "(nothing to sell)");
    } else {
        for(int i = 0; i < pc->itemCt; i++) {
            mvprintw(er++, YX, "%c) %-30s %5dg", i + 'a', fit(pc->inventory[i].name, 30).c_str(),
                sellPrice(pc->inventory[i]));
        }
        // (b784: the loose-knife 'K' buyback left with the knives.)
    }

    // left column: BUY
    // b777 (owner round-71 #2: "henrick's shop ui message is cut off, the last 'time' doesn't
    // appear"). It was not cut off -- it was PAINTED OVER. His greeting wraps to 30 columns and
    // the second line runs to three rows (".. take your time, take your / time.""), which lands on
    // row 9; the BUY header was hard-coded to start at row 9 and spans columns 2..47, straight
    // through the speech's column 18. Start the buy column BELOW whatever the speech actually
    // used (never above the portrait's last row, 8) instead of at a constant that happened to fit
    // the shorter of the two greetings.
    int lr = max(9, sr);
    attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(lr++, LX, "%s", buyHdr); attroff(COLOR_PAIR(COLOR_CYAN));
    mvprintw(lr++, LX, "H) +%-2d max HP            %5dg", SHOP_HP_BONUS, linearCost(SHOP_HP_COST, SHOP_HP_COST_STEP, pc->hpUpgradesBought));
    mvprintw(lr++, LX, "V) +1 vision             %5dg", upgradeCost(SHOP_VISION_COST, pc->visionUpgradesBought));
    if(pc->maxInventory >= INVENTORY_CAP)
        mvprintw(lr++, LX, "P) +1 pack slot          MAX (%d)", pc->maxInventory);
    else
        mvprintw(lr++, LX, "P) +1 pack slot          %5dg  (now %d)",
                 linearCost(SHOP_PACK_COST, SHOP_PACK_STEP, pc->packUpgradesBought), pc->maxInventory);
    // b390 (owner round-26): sprint removed whole -- the 'E) +1 sprint turn' Stamina shelf
    // is gone with it (the letter 'E' is now retired from the upgrade menu).
    // The AMMO shelf (batch 60): its own block, opened at depth 4. Arrows flat + rationed,
    // bolts on their old ramp once unlocked, specials one variety per further layer clear.
    if(ammoShelfOpen(d)) {
        attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(lr++, LX, "------- AMMO ---------"); attroff(COLOR_PAIR(COLOR_CYAN));
        if(d->arrowBuysLeft > 0)
            mvprintw(lr++, LX, "A) +%-2d arrows           %5dg  (%d left this stock)",
                     SHOP_ARROW_QTY, SHOP_ARROW_COST, d->arrowBuysLeft);
        else
            mvprintw(lr++, LX, "A) arrows                SOLD OUT (clear a layer)");
        if(d->levelCleared[BOLT_UNLOCK_LAYER]) {
            if(d->boltBuysLeft > 0) // batch 94: bolts ration 2/layer like arrows
                mvprintw(lr++, LX, "O) +%-2d bolts            %5dg  (%d left this stock)",
                         SHOP_BOLT_QTY, SHOP_BOLT_COST, d->boltBuysLeft);
            else
                mvprintw(lr++, LX, "O) bolts                 SOLD OUT (clear a layer)");
        }
        for(int i = 0; i < specialUnlocked(d); i++) {
            if(!specialShown(d, i)) { continue; } // b440: only this cycle's rotating pick
            if(d->specialSold & (1 << i))
                mvprintw(lr++, LX, "%c) %-19s SOLD OUT (clear a layer)", SPECIAL_AMMO[i].key,
                         ammoName(SPECIAL_AMMO[i].type).c_str());
            else
                mvprintw(lr++, LX, "%c) +%-2d %-16s %5dg", SPECIAL_AMMO[i].key, SPECIAL_AMMO[i].qty,
                         ammoName(SPECIAL_AMMO[i].type).c_str(), SPECIAL_AMMO[i].cost);
        }
    }
    // (b796, owner round-76: the smith services -- S) sharpen / T) temper -- are gone from
    // the counter. The keys are dead below too; sharpenBought/temperBought stay serialized
    // so the save layout holds, and gear already honed keeps its edge.)
    lr++;
    attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(lr++, LX, "%s", waresHdr); attroff(COLOR_PAIR(COLOR_CYAN));
    if(d->shopStockCt == 0) {
        mvprintw(lr++, LX, "(sold out - clear a dungeon level to restock)");
    } else {
        for(int i = 0; i < d->shopStockCt; i++) {
            Item& it = d->errorCheck.at(d->shopStock[i]);
            int price = buyPrice(it, pc->freeShop);
            if(it.type == Ammo) {
                // Show approximate shot count so the player knows what they're buying.
                int approxQty = it.special.avg(); if(approxQty < 1) approxQty = 1;
                if(pc->freeShop) mvprintw(lr++, LX, "%d) %-*s ~%2d shots   FREE", i + 1, wareW - 10, fit(it.name, wareW - 10).c_str(), approxQty);
                else mvprintw(lr++, LX, "%d) %-*s ~%2d shots %5dg", i + 1, wareW - 10, fit(it.name, wareW - 10).c_str(), approxQty, price);
            } else {
                // b788 (owner round-75 #13): say which slot the ware would occupy, right on
                // the row ("[Helmet]"); consumables carry no slot and show none.
                int slot = typeToEqSlot(it.type);
                char slotTag[16] = "";
                if(slot >= 0) snprintf(slotTag, sizeof(slotTag), "[%s]", eqSlotToString(slot).c_str());
                if(pc->freeShop) mvprintw(lr++, LX, "%d) %-*s %-10s   FREE", i + 1, wareW - 10, fit(it.name, wareW - 10).c_str(), slotTag);
                else mvprintw(lr++, LX, "%d) %-*s %-10s %5dg", i + 1, wareW - 10, fit(it.name, wareW - 10).c_str(), slotTag, price);
            }
        }
    }

    int pr = max(lr, er) + 1; // footer sits below the taller column
    if(msg && msg[0]) {
        // b626 (owner round-51 #2/#9): the footer honours hard row breaks, so a relayed equip
        // line's stat delta stacks one per row here exactly as it does in the dungeon feed.
        attron(COLOR_PAIR(COLOR_YELLOW));
        int maxy, maxx; getmaxyx(stdscr, maxy, maxx); (void) maxx;
        std::string line;
        for(const char* p = msg; ; p++) {
            if(*p == '\n' || *p == '\0') {
                if(pr < maxy - 1) mvprintw(pr++, 2, "%s", line.c_str()); // keep the key hint's row
                line.clear();
                if(*p == '\0') break;
            } else line += *p;
        }
        attroff(COLOR_PAIR(COLOR_YELLOW));
    }
    attron(COLOR_PAIR(COLOR_GREEN));
    mvprintw(pr, 2, "Press a listed key to buy/sell. 'q' or '-' to leave.");
    attroff(COLOR_PAIR(COLOR_GREEN));
    // b737 (owner round-63 #13) -- TEMPORARY PLAYTEST READOUT. The Heart tale needs
    // HEART_STORY_SHOP_MS of wall clock inside ONE visit, and nothing on screen said how far
    // along you were, which made testing it a matter of counting under your breath. Actions this
    // visit, seconds this visit, and the target -- and once the tale HAS been told it says so and
    // names the floor, because the trigger only fires once a run.
    g_heartPlaytestRow = pr + 1;
    drawHeartPlaytestLine(d);
    refresh();
}

// Word-wrapped flavor text for a purchase page; returns the row after the last one written.
// Breaks fall on word boundaries so the page reads cleanly. Batch 75 (owner: item text was
// breaking mid-paragraph, e.g. the ghostflame candle): the catalog descriptions carry HARD
// newlines authored at ~74 columns, and the old loop honored them AND re-wrapped at 70 -- so a
// source newline landing inside a wrapped line dumped a lone word ("the", "bearer") onto its own
// row. A source '\n' is SOFT (treated as a space) so the paragraph re-flows purely by this width;
// only a BLANK line in the source (\n\n) forces a real paragraph break.
// b697: pulled out of confirmPurchase whole so the AMMO confirmation page lays its description
// out by exactly the same rules -- "the same as item purchases" has to mean the same code.
// b764 (owner round-67 #4): the shop's own wrapper is retired -- it and the inspect panel now
// share wrapDescription(), so a description reads identically wherever it is shown. This one
// flowed EVERY single \n as a space, which was right for prose and wrong for the heavy
// crossbow's indented enchantment list; the shared layout keeps a preformatted line intact.

// A full-screen description page shown before a purchase: name, category, and the
// b788 (owner round-75 #12): which stats a template moves, SIGNS ONLY -- the unseen-ware
// preview. Derived from the catalog line itself, so it never leaks a number: "+dmg, +acc,
// -mvspd". Weight always reads as -mvspd (that is the only thing weight does to the player).
static std::string itemStatSigns(const Item& it) {
    std::string out;
    auto tag = [&](int avg, const char* name) {
        if(avg == 0) return;
        if(!out.empty()) out += ", ";
        out += (avg > 0 ? "+" : "-");
        out += name;
    };
    tag(it.damage.avg(), "dmg");
    tag(it.accuracy.avg(), "acc");
    tag(it.evasion.avg(), "eva");
    tag(it.defense.avg(), "def");
    tag(it.speed.avg(), "spd");
    tag(-it.weight.avg(), "mvspd"); // heavier = slower, always
    return out;
}

// item's flavor text plus the price and a confirm prompt. Returns true if the player
// confirms the buy. b788: the "deliberately NO exact stats" rule is now CONDITIONAL on the
// b784 SEEN ledger -- a template the player has held/worn/read shows the real fitted delta;
// an unfamiliar one shows only which stats it would move (signs, not numbers).
static bool confirmPurchase(Dungeon* d, const Item& it, int price) {
    clear();
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(0, 2, "===============  ITEM  ===============");
    attroff(COLOR_PAIR(COLOR_YELLOW));
    attron(COLOR_PAIR(COLOR_CYAN));
    mvprintw(2, 2, "%s", cleanName(it.name).c_str());
    attroff(COLOR_PAIR(COLOR_CYAN));
    if(it.type == Ammo) {
        int approxQty = it.special.avg(); if(approxQty < 1) approxQty = 1;
        mvprintw(3, 2, "Type: %s  (~%d shots)", typeToString(it.type).c_str(), approxQty);
    } else {
        mvprintw(3, 2, "Type: %s", typeToString(it.type).c_str());
    }
    if(typeToEqSlot(it.type) >= 0) {
        if(templateSeen(d, it)) {
            // a known make: the same fitted preview a pickup shows, real numbers included
            std::string prev = acquireStatPreview(d->player, it, false);
            if(!prev.empty()) mvprintw(4, 2, "%s", prev.c_str());
        } else {
            std::string signs = itemStatSigns(it);
            if(!signs.empty()) {
                attron(A_DIM);
                mvprintw(4, 2, "unfamiliar make -- it would move: %s", signs.c_str());
                attroff(A_DIM);
            }
        }
    }
    int row = wrapDescription(it.description, 6, 2, 70);
    row++;
    mvprintw(row++, 2, "Price: %dg", price);
    attron(COLOR_PAIR(COLOR_GREEN));
    mvprintw(row + 1, 2, "Buy this? (y or Enter to confirm, any other key to cancel)");
    attroff(COLOR_PAIR(COLOR_GREEN));
    refresh();
    return isYesKey(gameGetch());
}

// b697 (owner round-58 #1: "give ammo purchases a confirmation window the same as item purchases
// (with description, etc)"). Every shelf key from 'A' to the rotating specials spent the player's
// gold on the keystroke itself -- a fat-fingered 'F' beside 'T' was 100g gone with nothing shown
// and nothing to say no to, while a 40g dagger got a full page and a prompt. Same page, same
// rules: the shot's name, how many the batch holds and what it costs each, the flavor (ammunition
// has no catalog entry, so ammoDescription carries it), the price, and the same y/Enter confirm.
// The one honest addition is what the player already owns of that type, because unlike a piece of
// gear ammunition STACKS and "do I need more" is the actual question being asked.
static bool confirmAmmoPurchase(const PC* pc, int ammoType, int qty, int price) {
    clear();
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(0, 2, "===============  AMMUNITION  ===============");
    attroff(COLOR_PAIR(COLOR_YELLOW));
    attron(COLOR_PAIR(COLOR_CYAN));
    mvprintw(2, 2, "%d %s", qty, ammoName(ammoType).c_str());
    attroff(COLOR_PAIR(COLOR_CYAN));
    mvprintw(3, 2, "Type: Ammunition  (you carry %d)", pc->ammoByType[ammoType]);
    int row = wrapDescription(ammoDescription(ammoType), 5, 2, 70);
    row++;
    mvprintw(row++, 2, "Price: %dg  (%dg per shot)", price, qty > 0 ? price / qty : price);
    attron(COLOR_PAIR(COLOR_GREEN));
    mvprintw(row + 1, 2, "Buy this? (y or Enter to confirm, any other key to cancel)");
    attroff(COLOR_PAIR(COLOR_GREEN));
    refresh();
    return isYesKey(gameGetch());
}

// b481 (owner round-36): the Heart of the Ocean is Old Henrick's obsession -- the whole point of
// the tale he tells. If the player walks in carrying it, he recognizes it at once and makes his
// offer: hand over the Heart and CHOOSE TWO of three artifacts he lays out (guaranteed
// non-colliding with each other AND with whatever the player already holds). REFUSE and he storms
// off up the stairs for good (heartTradeState 1 -> he never greets again). No free healing potion
// on the trade anymore (owner). Shown on shop entry while the Heart is held; returns true if the
// trade is made. `heartIdx` is the Heart's inventory slot.
static void heartShopBanner() {
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(0, 2, "===============  THE SHOP  ===============");
    for(int i = 0; i < 7; i++) mvprintw(2 + i, 2, "%s", SHOPKEEPER_ART[i]);
    attroff(COLOR_PAIR(COLOR_YELLOW));
}
// b494 (owner round-37): the two-artifact payout needs pack room. If surrendering the Heart
// didn't free enough, Henrick offers to buy the player's gear back until there IS space. A modal
// sell loop (mirrors the shop's confirm + artifact double-confirm); 'q' stops and the leftover
// prize drops at the player's feet (the old overflow behavior, kept as the fallback).
static void heartMakeRoom(Dungeon* d, int needed) {
    PC* pc = d->player;
    while(pc->maxInventory - pc->itemCt < needed && pc->itemCt > 0) {
        clear();
        attron(COLOR_PAIR(COLOR_YELLOW));
        mvprintw(0, 2, "===========  MAKE ROOM FOR YOUR PRIZES  ===========");
        attroff(COLOR_PAIR(COLOR_YELLOW));
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(2, 2, "\"You'll want room in that pack for these, friend -- sell me something to make space?\"");
        attroff(COLOR_PAIR(COLOR_CYAN));
        int shortBy = needed - (pc->maxInventory - pc->itemCt);
        mvprintw(3, 2, "(free %d/%d slots; %d more needed. 'q' stops -- any prize that won't fit drops at your feet.)",
                 pc->maxInventory - pc->itemCt, pc->maxInventory, shortBy);
        for(int i = 0; i < pc->itemCt; i++)
            mvprintw(5 + i, 4, "%c) %-32s %dg", 'a' + i, fit(pc->inventory[i].name, 32).c_str(),
                     sellPrice(pc->inventory[i]));
        attron(COLOR_PAIR(COLOR_GREEN));
        mvprintw(6 + pc->itemCt, 2, "Sell which item? (a-%c, 'q' to stop)", 'a' + pc->itemCt - 1);
        attroff(COLOR_PAIR(COLOR_GREEN));
        refresh();
        int k = gameGetch();
        if(k == 'q' || k == '-') break;
        if(k >= 'a' && k < 'a' + pc->itemCt) {
            int idx = k - 'a';
            int price = sellPrice(pc->inventory[idx]);
            std::string nm = fit(pc->inventory[idx].name, 30);
            char q[128];
            snprintf(q, sizeof(q), "Sell %s for %dg? (y or Enter / any other key)", nm.c_str(), price);
            mvprintw(8 + pc->itemCt, 2, "%s", q); refresh();
            bool confirmed = isYesKey(gameGetch());
            if(confirmed && pc->inventory[idx].isArtifact) { // one-of-a-kind: ask twice (b260)
                mvprintw(9 + pc->itemCt, 2, "%s is ONE OF A KIND -- no buying it back. Really sell? (y or Enter)", nm.c_str());
                refresh();
                confirmed = isYesKey(gameGetch());
            }
            if(confirmed) {
                pc->gold += price;
                if(cleanName(pc->inventory[idx].name) == "The Glaive Lord's Quartet") pc->glaiveOut = 0;
                removeInventoryItem(pc, idx);
                recomputePlayerSpeed(pc);
                playSound(SFX_GOLD);
                debugLogEvent("SHOP heart make-room: sold %s for %dg (gold %d)", nm.c_str(), price, pc->gold);
            }
        }
    }
}
// b600 (owner round-47 #8): Henrick covets the Heart whether it's packed OR worn. heartIdx is its
// pack index (or -1); heartSlot is its equipment slot (or -1); exactly one is >= 0. The surrender
// step below pulls it from wherever it sits.
// b789 (owner round-75 #23): one of Henrick's laid-out treasures as a little colored SPRITE --
// a jeweled case with the artifact's own map glyph at its heart, aura turning while the player
// decides. `frame` drives the shimmer; the caller's poll loop advances it on the wall clock.
static void drawArtifactSprite(int top, int left, const Item& it, int frame) {
    static const char AURA[] = { '.', '*', '\'', '+' };
    char a = AURA[frame % 4], b = AURA[(frame + 2) % 4];
    attron(COLOR_PAIR(it.color) | A_BOLD);
    mvprintw(top,     left, " %c       %c ", a, b);
    mvprintw(top + 1, left, "  /=====\\");
    mvprintw(top + 2, left, "  |  %c  |", it.symbol);
    mvprintw(top + 3, left, "  \\=====/");
    mvprintw(top + 4, left, " %c       %c ", b, a);
    attroff(COLOR_PAIR(it.color) | A_BOLD);
}

// b789 (owner round-75 #22): the per-treasure page -- sprite, flavor, and a real yes/no; the
// same courtesy an ordinary 40g dagger has had since b697. `claimed` flips the question to a
// release. Animates while it waits; returns true on y/Enter.
static bool heartOfferDetail(const Item& it, bool claimed) {
    int frame = 0;
    while(true) {
        // b822 (owner round-80 #7: "text in the artifact trade menu flickers some"). It did, and
        // the cause is this one call. curses' clear() is erase() PLUS clearok(): it tells the
        // next refresh to blank the physical terminal and repaint every cell from nothing,
        // throwing away the diff. Harmless once per page -- but this is an ANIMATION LOOP, so it
        // fired every HEART_SPRITE_FRAME_MS and the entire page (banner, name, the whole wrapped
        // description) blanked and came back several times a second while the player read it.
        // erase() clears the BUFFER only; refresh then diffs and, since all that actually changed
        // is the four aura characters, writes four characters. The sprite still spins.
        erase();
        attron(COLOR_PAIR(COLOR_YELLOW));
        mvprintw(0, 2, "===========  HENRICK'S SPECIAL WARES  ===========");
        attroff(COLOR_PAIR(COLOR_YELLOW));
        drawArtifactSprite(2, 4, it, frame);
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(4, 20, "%s", cleanName(it.name).c_str());
        attroff(COLOR_PAIR(COLOR_CYAN));
        int row = wrapDescription(it.description, 8, 2, 70);
        attron(COLOR_PAIR(COLOR_GREEN));
        mvprintw(row + 1, 2, claimed
                 ? "Set this one back down? (y or Enter to release it, any other key keeps it)"
                 : "Claim this treasure? (y or Enter to claim, any other key to look again)");
        attroff(COLOR_PAIR(COLOR_GREEN));
        refresh();
        int k = gameGetchTimed(HEART_SPRITE_FRAME_MS);
        frame++;
        if(k == ERR) continue;
        return isYesKey(k);
    }
}

static bool heartOfTheOceanTrade(Dungeon* d, int heartIdx, int heartSlot, char* outMsg, size_t outLen) {
    PC* pc = d->player;
    // --- the recognition ---
    clear(); heartShopBanner();
    int sr = printSpeech(3, 22, 52, "Old Henrick's gaze snaps to the diamond you carry. \"Well hello young traveler, care to trade som- what is that you have there? You - you found it?!\"");
    attron(A_DIM); mvprintw(sr + 1, 22, "(press a key)"); attroff(A_DIM);
    refresh(); gameGetch();
    // --- the plea + the prompt ---
    clear(); heartShopBanner();
    sr = printSpeech(3, 22, 52, "\"You MUST let me have it! I'll make it well worth your while, I assure you!\"");
    attron(COLOR_PAIR(COLOR_GREEN));
    // b518 (owner round-41: "cut-scene text collides with his image"): the prompt was printed at
    // col 2 on sr+2 (~row 7), straight through Henrick's portrait (rows 2-8). Drop it clear below
    // the art -- max(sr+2, 10) keeps it under both the speech and the 7-line face, whichever runs
    // longer.
    mvprintw(max(sr + 2, 10), 2, "Trade the Heart of the Ocean to Henrick? (y or Enter to accept, any other key to keep it)");
    attroff(COLOR_PAIR(COLOR_GREEN));
    refresh();
    if(!isYesKey(gameGetch())) {
        // --- REFUSE: Henrick storms off up the stairs, for good ---
        clear(); heartShopBanner();
        attron(COLOR_PAIR(COLOR_RED));
        int er = printSpeech(3, 22, 52, "Henrick stiffens. \"I see how it is. I should've known better than to trust the likes of you... but no matter. You'll regret it more than you could ever imagine.\" He shoots you one last malice-filled glare, then disappears up the dungeon stairs.");
        attroff(COLOR_PAIR(COLOR_RED));
        attron(A_DIM); mvprintw(er + 1, 22, "(press a key)"); attroff(A_DIM);
        refresh(); gameGetch();
        d->heartTradeState = 1;       // he never greets on any later floor
        d->heartTradeDeclined = true; // and never re-offers here
        playSound(SFX_QUESTION);
        debugLogEvent("SHOP heart trade REFUSED -- Henrick gone for good");
        if(outMsg && outLen) outMsg[0] = '\0';
        return false;
    }

    // --- ACCEPT: assemble THREE mutually-non-colliding artifacts that also don't clash with what
    // the player owns, then let them claim TWO of them. ---
    int pool[128], pn = 0;
    for(size_t i = 0; i < d->errorCheck.size() && pn < 128; i++) {
        if(!d->errorCheck.at(i).isArtifact) continue;
        if(cleanName(d->errorCheck.at(i).name) == "The Heart of the Ocean") continue;
        pool[pn++] = (int) i;
    }
    for(int i = pn - 1; i > 0; i--) { int j = generateValue(0, i); int t = pool[i]; pool[i] = pool[j]; pool[j] = t; }
    int offered[3], on = 0;
    for(int i = 0; i < pn && on < 3; i++) {
        Item& cand = d->errorCheck.at(pool[i]);
        if(artifactCollidesWithOwned(cand, *pc)) continue;
        bool clash = false;
        for(int j = 0; j < on; j++) if(artifactPairCollides(cand, d->errorCheck.at(offered[j]))) { clash = true; break; }
        if(clash) continue;
        offered[on++] = pool[i];
    }
    // Pathological fallback (every candidate collided with the OWNED loadout): relax the
    // owned-collision only -- b686: never a copy of something already carried, and b789
    // (Tyson's gloves + Sensei's wraps arrived together): NEVER relax the PAIR rule; the
    // three offers may not contest a slot among themselves, whatever the player wears.
    if(on == 0) {
        for(int i = 0; i < pn && on < 3; i++) {
            Item& cand = d->errorCheck.at(pool[i]);
            const std::string cn = cleanName(cand.name);
            bool owned = false;
            for(int s = 0; s < EQUIP_SLOTS && !owned; s++)
                owned = pc->equipment[s].type != NONE && cleanName(pc->equipment[s].name) == cn;
            for(int s = 0; s < pc->itemCt && !owned; s++)
                owned = cleanName(pc->inventory[s].name) == cn;
            if(owned) continue;
            bool clash = false;
            for(int j = 0; j < on; j++)
                if(artifactPairCollides(cand, d->errorCheck.at(offered[j]))) { clash = true; break; }
            if(!clash) offered[on++] = pool[i];
        }
    }
    if(on == 0) return false;
    // b789 (owner round-75 #22): the pick is a CONVERSATION now. A letter opens that
    // treasure's own page (sprite + flavor + a real yes/no); a claimed letter releases it;
    // and once two are chosen the trade still waits for one FINAL confirmation naming both
    // -- the Heart leaves the player's hands exactly once, on an answer given twice.
    int want = on < 2 ? on : 2;
    int claimed[2], got = 0;
    bool taken[3] = { false, false, false };
    int frame = 0;
    while(true) {
        erase(); // b822: the three-treasure page animates too -- same fix, same reason
        attron(COLOR_PAIR(COLOR_YELLOW));
        mvprintw(0, 2, "===========  HENRICK'S SPECIAL WARES  ===========");
        attroff(COLOR_PAIR(COLOR_YELLOW));
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(2, 2, "\"For the Heart, take your pick of TWO of these three treasures.\"");
        attroff(COLOR_PAIR(COLOR_CYAN));
        for(int i = 0; i < on; i++) {
            drawArtifactSprite(4, 4 + i * 24, d->errorCheck.at(offered[i]), frame + i);
            mvprintw(10, 4 + i * 24, "%c) %s", 'a' + i,
                     fit(d->errorCheck.at(offered[i]).name, 19).c_str());
            if(taken[i]) {
                attron(COLOR_PAIR(COLOR_GREEN));
                mvprintw(11, 7 + i * 24, "(claimed)");
                attroff(COLOR_PAIR(COLOR_GREEN));
            }
        }
        attron(COLOR_PAIR(COLOR_GREEN));
        if(got < want)
            mvprintw(13, 2, "Choose %d more -- a letter shows the treasure's page; a claimed letter releases it.", want - got);
        else
            mvprintw(13, 2, "Both chosen -- y or Enter seals the trade; a claimed letter releases it.");
        attroff(COLOR_PAIR(COLOR_GREEN));
        refresh();
        int k = gameGetchTimed(HEART_SPRITE_FRAME_MS);
        frame++;
        if(k == ERR) continue;
        if(k >= 'a' && k < 'a' + on) {
            int idx = k - 'a';
            if(taken[idx]) {
                if(heartOfferDetail(d->errorCheck.at(offered[idx]), true)) {
                    taken[idx] = false; // released: pull it back out of the claims
                    int w = 0;
                    for(int g = 0; g < got; g++)
                        if(claimed[g] != offered[idx]) claimed[w++] = claimed[g];
                    got = w;
                }
            } else if(got < want && heartOfferDetail(d->errorCheck.at(offered[idx]), false)) {
                taken[idx] = true;
                claimed[got++] = offered[idx];
            }
            continue;
        }
        if(got == want && isYesKey(k)) {
            // --- the FINAL confirmation, both prizes named, the price stated plainly ---
            clear();
            attron(COLOR_PAIR(COLOR_YELLOW));
            mvprintw(0, 2, "===========  THE TRADE  ===========");
            attroff(COLOR_PAIR(COLOR_YELLOW));
            for(int g = 0; g < got; g++) {
                drawArtifactSprite(2, 4 + g * 30, d->errorCheck.at(claimed[g]), g);
                mvprintw(8, 4 + g * 30, "%s", fit(d->errorCheck.at(claimed[g]).name, 26).c_str());
            }
            attron(COLOR_PAIR(COLOR_CYAN));
            mvprintw(10, 2, "\"These two, then -- and the Heart of the Ocean is MINE, for good.\"");
            attroff(COLOR_PAIR(COLOR_CYAN));
            attron(COLOR_PAIR(COLOR_GREEN));
            mvprintw(12, 2, "Seal the trade? (y or Enter trades the Heart away; any other key reconsiders)");
            attroff(COLOR_PAIR(COLOR_GREEN));
            refresh();
            if(isYesKey(gameGetch()))
                break; // sealed -- fall through to the execution below
        }
    }

    // --- execute: surrender the Heart, gain the chosen artifacts. NO free potion (owner). ---
    // b600 (owner round-47 #8): pull the Heart from the pack OR the amulet slot, whichever holds it.
    if(heartSlot >= 0) { pc->equipment[heartSlot] = Item(); recomputeVision(pc); } // worn: strip the slot
    else               { removeInventoryItem(pc, heartIdx); }                       // packed: frees a slot
    // b494 (owner round-37): two prizes need two slots -- if the Heart's freed slot isn't enough,
    // Henrick buys the player's gear back to make room before the prizes land.
    if(pc->maxInventory - pc->itemCt < got)
        heartMakeRoom(d, got);
    std::string names;
    for(int g = 0; g < got; g++) {
        Item reward = d->errorCheck.at(claimed[g]);
        d->errorCheck.at(claimed[g]).eligible = 0; // claimed: don't also place/sell it elsewhere
        bool stored = false;
        if(pc->itemCt < pc->maxInventory) { pc->inventory[pc->itemCt++] = reward; stored = true; }
        if(!stored) { // pack full: drop it at (or beside) the player's feet
            for(int rr = pc->row - 1; rr <= pc->row + 1 && !stored; rr++)
                for(int cc = pc->col - 1; cc <= pc->col + 1 && !stored; cc++) {
                    if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                    if(d->map[rr][cc].hardness != 0 || d->map[rr][cc].item) continue;
                    if(d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>') continue;
                    d->map[rr][cc].item = &d->errorCheck.at(claimed[g]); stored = true;
                }
        }
        if(g) names += " and ";
        names += cleanName(reward.name);
    }
    recomputePlayerSpeed(pc); // Heart out, rewards in -> refresh carried weight
    playSound(SFX_EQUIP);
    d->heartTradeState = 2; // b551 (owner round-44): the Heart is traded -- his greeting warms
                            // from here on ("Hello there my boy!...") on every later floor.
    debugLogEvent("SHOP heart trade -> %s", names.c_str());
    if(outMsg)
        snprintf(outMsg, outLen, "Henrick cradles the diamond. \"A fair trade, friend. Enjoy your prizes -- the %s!\"", names.c_str());
    return true;
}

// b629 (owner round-51 #8: "after the Heart of the Ocean cutscene is triggered, any of the next
// artifact-viable layers (>= depth 5 and < depth 9) have an EQUAL chance of being the heart
// layer"): the pick is a flat draw again -- b586's fixed depth 8 is retired, and unlike b552's
// original random pick, every eligible floor carries the SAME weight. Eligible means artifact
// country (>= ARTIFACT_MIN_DEPTH, and never the boss floor), still AHEAD of the player, and not
// yet built -- there is nothing to add a Heart to on a floor that already exists. Returns 0 when
// no floor qualifies, which is also what gates whether the tale can be told at all.
// The pity clock is deliberately untouched here: the artifact drought keeps ticking normally on
// the floors between the tale and the Heart (they roll their own artifacts as ever), and only the
// Heart's actual placement zeroes it -- planFloorArtifact does that where it forces the Heart in.
static int pickHeartFloor(Dungeon* d) {
    int cands[MAX_DEPTH + 1], n = 0;
    for(int f = ARTIFACT_MIN_DEPTH; f < MAX_DEPTH; f++) {
        if(f <= d->player->depth) continue;  // the tale must commit a floor still ahead
        if(d->levels[f].generated) continue; // already built -> no Heart to add
        cands[n++] = f;
    }
    if(n == 0) return 0;
    return cands[generateValue(0, n - 1)]; // flat: every candidate floor equally likely
}

// b479 (owner round-36): Henrick's secret tale. Told when the player has dawdled more than
// HEART_STORY_SHOP_MS of real time in his shop (b701) while a random Heart floor still lies ahead -- three keypress-gated
// beats, full-screen. Sets heartStoryTold, the ONE thing that spawns the Heart of the Ocean
// (planFloorArtifact forces it onto the floor pickHeartFloor drew). Purely narrative -- no refusal.
static void henrickTellsTale(Dungeon* d) {
    (void) d;
    static const char* beats[3] = {
        "Old Henrick gives you a curious look. \"You've certainly been "
        "here for a while... got time for a story?\"",
        "\"Thanks for obliging an old man. There is a story passed down through my "
        "family that tells of a jewel of unimaginable splendor, its name lost to "
        "time. It says that my ancestor had possession of it in this very cavern, "
        "but died before he could escape. I have been searching for it my whole "
        "life, but I'm afraid I'm too old to go looking for it now... would you do "
        "me a great favor and keep an eye out for it?\"",
        "\"A thousand thanks, lad. Rest assured you'll be well recompensed if you "
        "find it.\""
    };
    static const char* prompts[3] = { "(press a key)", "(Nod yes)", "(press a key)" };
    for(int b = 0; b < 3; b++) {
        clear();
        // b793 (owner round-76): the tale was the one Henrick screen with no Henrick on it --
        // the same portrait the shop and the Heart trade wear, with the speech beside it
        // (col 17: clear of the art's 13-col footprint, same as the trade's layout rule).
        attron(COLOR_PAIR(COLOR_YELLOW));
        for(int a = 0; a < 7; a++) mvprintw(2 + a, 2, "%s", SHOPKEEPER_ART[a]);
        attroff(COLOR_PAIR(COLOR_YELLOW));
        int end = printSpeech(3, 17, 58, beats[b]);
        if(b == 0) {
            // b507 (owner round-39): a player who dawdled 20+ actions in the shop is mashing keys
            // fast and would blow straight past the opening line. Show it with NO prompt, hold it
            // HEART_TALE_FIRST_DELAY_MS, drain whatever they hammered during the wait, and only THEN
            // invite the keypress -- the story can't start unread.
            refresh();
            napms(HEART_TALE_FIRST_DELAY_MS);
            flushinp();
        }
        attron(A_DIM);
        // Below the speech AND below the portrait -- b518's lesson was a prompt printed
        // straight through the art when the text ran short.
        int pr = end + 2 > 10 ? end + 2 : 10;
        mvprintw(pr, 17, "%s", prompts[b]);
        attroff(A_DIM);
        refresh();
        gameGetch();
    }
    playSound(SFX_QUESTION);
    debugLogEvent("SHOP Henrick told his tale -- the Heart will appear on floor %d", d->heartFloor);
}

// b749 (owner round-65): how many weighted counter actions this visit must also see. Scaled on
// the DEPTH the player is shopping at, because "slightly unusual, on the high side" is a different
// number on floor 2 (200 gold, four wares) than on floor 8 (a full loadout to re-fit). Measured
// against HEART_STORY_FLOOR rather than MAX_DEPTH: the tale needs a floor still AHEAD to put the
// Heart on, so the deepest visit that can ever tell it is the one at HEART_STORY_FLOOR -- which is
// where the owner's tested ~20 belonged. b776 (owner round-70 #3) replaces b770's per-depth term
// with a FLAT one: b770 multiplied "two turns per floor" by the depth and so raised the SLOPE
// (2.5 -> 4.5 actions per floor, deepest visit 36), where the owner meant a net +2 on every layer.
// b810 (owner round-79 #2: "slightly more on the first few depths and slightly less on the later
// depths") FLATTENS that ramp by stating its two ENDS and interpolating between them, instead of
// b776's slope-plus-floor-plus-flat-term arrangement in which nothing named the shallow end at
// all. Both anchors are real, meaningful counters -- the player's very first visit and the last
// one that can still tell the tale -- so a retune moves a figure someone can reason about.
// Result: d2->10, d3->11, d4->13, d5->15, d6->16, d7->18, d8->20.
int heartStoryActionsNeeded(int depth) {
    const int lo = HEART_STORY_SHALLOW_FLOOR, hi = HEART_STORY_FLOOR;
    int span = hi - lo;
    if(span <= 0) { return HEART_STORY_ACTIONS_DEEP; } // degenerate range: the deep bar stands
    int at = clamp(depth, lo, hi); // a visit deeper than the tale's last floor still bars at DEEP
    return HEART_STORY_ACTIONS_SHALLOW
           + (HEART_STORY_ACTIONS_DEEP - HEART_STORY_ACTIONS_SHALLOW) * (at - lo) / span;
}

// b716 (owner round-62 #1): the tale's conditions -- a Heart floor still ahead, HEART_STORY_SHOP_MS
// of ONE visit, and (b749) a depth-scaled tally of things actually DONE at the counter. The clock
// comes true with the player doing nothing, which is why this is polled rather than tested at the
// bottom of a keypress; the tally cannot, so whichever is slower is what the player waits on.
// Tell it if it is owed; return true if it was told, so the caller repaints what the cutscene covered.
static bool maybeTellHeartTale(Dungeon* d, long visitStartMs) {
    if(d->heartStoryTold) { return false; }
    if(nowMs() - visitStartMs < HEART_STORY_SHOP_MS) { return false; }
    if(d->heartShopActions < heartStoryActionsNeeded(d->player->depth)) { return false; }
    int floor = pickHeartFloor(d); // 0 = nothing ahead can host it, so there is no tale to tell
    if(floor <= 0) { return false; }
    d->heartFloor = floor;
    d->heartStoryTold = true;
    henrickTellsTale(d);
    return true;
}

// The counter's wait for a key. Ordinarily a plain blocking gameGetch -- but while the tale's
// clock is still running it comes back every HEART_TALE_POLL_MS so the loop can re-test it,
// which is what makes the tale fire ON the ninetieth second instead of on the next keystroke.
static int shopWaitKey(Dungeon* d, long visitStartMs) {
    long left = d->heartStoryTold ? -1 : HEART_STORY_SHOP_MS - (nowMs() - visitStartMs);
    // Nothing left to watch for -- the tale is told, or the clock has already run out and
    // maybeTellHeartTale (called just above, every time) declined it because no floor ahead can
    // host the Heart. Block like any other prompt; polling an unreachable condition would spin.
    if(left <= 0) { return gameGetch(); }
    return gameGetchTimed((int) (left > HEART_TALE_POLL_MS ? HEART_TALE_POLL_MS : left));
}

// b626 (owner round-51 #9): the shop screen, while it owns the terminal. Shared code that
// raises a modal prompt (equipFromPack's belt-or-hand question) asks for it through
// shopScreenActive/shopScreenPrompt instead of painting at MESSAGE_ROW.
static Dungeon* g_shopScreen = NULL;
bool shopScreenActive() { return g_shopScreen != NULL; }
void shopScreenPrompt(const char* msg) {
    if(g_shopScreen) { drawShop(g_shopScreen, msg); }
}

void openShop(Dungeon* d) {
    PC* pc = d->player;
    henrickHealsPika(d); // b743: the standing favour, for a bump that opens the counter directly
    if(d->shopNeedsRestock) { pickStock(d); d->shopNeedsRestock = false; }
    // b626: wide enough for a relayed equip line whose stat delta now stacks one per row (b625).
    char msg[512] = "";
    g_shopScreen = d;

    // Special Heart-of-the-Ocean offer, presented while the player still holds the Heart -- but
    // only until they turn it down once. A single decline sets heartTradeDeclined so Henrick
    // doesn't pester them with the same offer on every subsequent shop visit.
    {
        int heartIdx = findInventoryByName(pc, "The Heart of the Ocean");
        // b600 (owner round-47 #8): the Heart is an amulet -- the player may be WEARING it. Henrick
        // still wants it, so look in the equipment slots too when it isn't loose in the pack.
        int heartSlot = -1;
        if(heartIdx < 0) {
            for(int s = 0; s < EQUIP_SLOTS; s++)
                if(pc->equipment[s].type != NONE && cleanName(pc->equipment[s].name) == "The Heart of the Ocean") { heartSlot = s; break; }
        }
        if((heartIdx >= 0 || heartSlot >= 0) && !d->heartTradeDeclined) {
            if(heartOfTheOceanTrade(d, heartIdx, heartSlot, msg, sizeof(msg)))
                ; // the trade builds the success line into msg (no free potion anymore, b481)
            else
                d->heartTradeDeclined = true; // declined the trade -- never offer it again
        }
    }
    // b481 (owner round-36): if the player refused the Heart, Henrick stormed off up the stairs --
    // there is no shop to browse. Close out immediately (the caller packs the empty stall up).
    if(d->heartTradeState == 1) return;

    // b502 (owner round-38): the tale must be earned in ONE sitting -- BOTH counters reset at the
    // start of every Henrick interaction, so the loitering must happen in a SINGLE floor's visit
    // and never trickles across floors. b749 gives heartShopActions its job back (a depth-scaled
    // bar beside the clock), and this reset is exactly what makes it mean "at this counter, now".
    d->heartShopActions = 0;
    // b680 (owner round-56 #7): the tale wants the wall clock -- an action tally alone could be
    // paid in twenty seconds of key-mashing, which is browsing, not LOITERING. b701 made the clock
    // the only gate; b749 restores the tally beside it, because a clock alone is paid by walking
    // away from the keyboard. Per-visit (the b502 rule), started where the counter opens. A
    // visit-scoped stopwatch is transient by nature: a save/load mid-visit is not a thing that
    // happens (the TALLY, unlike the clock, is serialized anyway).
    long heartVisitStartMs = nowMs();
    g_heartVisitStartMs = heartVisitStartMs; // b737: the playtest readout reads the same clock

    while(true) {
        drawShop(d, msg);
        // b716: the tale is tested BEFORE every wait (so the key that crossed the ninety seconds
        // opens his mouth at once) and again on every poll tick inside it (so standing still
        // does too). Telling it repaints over the counter, so the counter is redrawn after.
        int key;
        for(;;) {
            if(maybeTellHeartTale(d, heartVisitStartMs)) { drawShop(d, msg); }
            key = shopWaitKey(d, heartVisitStartMs);
            if(key != ERR) { break; }
            drawHeartPlaytestLine(d); // b737 (TEMPORARY): the clock has to be seen RUNNING while
                                      // the player stands still -- one row, no full repaint
        }
        if(key == 'q' || key == '-') break;
        msg[0] = '\0';

        // b479 (owner round-36): linger in Henrick's shop while a Heart floor still lies ahead (b502: the
        // counter reset on entry) and the old man opens up about a lost jewel -- his tale is the
        // ONLY thing that spawns the Heart. b535 (owner round-42): the count is WEIGHTED now, not
        // one-per-keypress -- a completed buy/sell costs 2, a buy/sell abandoned at the confirm
        // costs 1, an equip or unequip costs 1 (and any other gold transaction -- an upgrade,
        // ammo, a knife-sale -- counts as a buy/sell: 2). loiterCost is tallied per action here
        // and applied at the bottom of the loop; goldPre catches what a branch doesn't price.
        int loiterCost = 0;
        int goldPre = pc->gold;

        if(key == 'H') {
            int cost = linearCost(SHOP_HP_COST, SHOP_HP_COST_STEP, pc->hpUpgradesBought);
            if(pc->gold < cost) { snprintf(msg, sizeof(msg), "Not enough gold (need %dg).", cost); }
            // CEILING ONLY (batch 65, owner reverting batch 59's fill: "I like the hp
            // scarcity difficulty"). The upgrade raises what food/soup/vigor can heal
            // TOWARD and what a spike can't one-shot -- the healing itself must still be
            // earned. Deliberate: this button does nothing for current HP.
            else { pc->gold -= cost; pc->maxHP += SHOP_HP_BONUS; pc->hpUpgradesBought++;
                   debugLogEvent("SHOP upgrade maxHP +%d for %dg (now %d/%d, gold %d)", SHOP_HP_BONUS, cost, pc->HP, pc->maxHP, pc->gold);
                   playSound(SFX_EQUIP); snprintf(msg, sizeof(msg), "Max HP is now %d.", pc->maxHP); }
        } else if(key == 'P') {
            // +1 pack slot (linear price ramp like the other repeatable upgrades).
            int cost = linearCost(SHOP_PACK_COST, SHOP_PACK_STEP, pc->packUpgradesBought);
            if(pc->maxInventory >= INVENTORY_CAP) { snprintf(msg, sizeof(msg), "\"No more room on that frame of yours, friend.\""); }
            else if(pc->gold < cost) { snprintf(msg, sizeof(msg), "Not enough gold (need %dg).", cost); }
            else { pc->gold -= cost; pc->maxInventory++; pc->packUpgradesBought++;
                   debugLogEvent("SHOP upgrade pack +1 for %dg (now %d slots, gold %d)", cost, pc->maxInventory, pc->gold);
                   playSound(SFX_EQUIP); snprintf(msg, sizeof(msg), "Your pack now holds %d items.", pc->maxInventory); }
        } else if(key == 'V') {
            int cost = upgradeCost(SHOP_VISION_COST, pc->visionUpgradesBought);
            if(pc->gold < cost) { snprintf(msg, sizeof(msg), "Not enough gold (need %dg).", cost); }
            else { pc->gold -= cost; pc->visionUpgradesBought++;
                   recomputeVision(pc); // upgrades are permanent; lights still take the max (b65)
                   debugLogEvent("SHOP upgrade vision for %dg (now %d, gold %d)", cost, pc->visionDist, pc->gold);
                   playSound(SFX_EQUIP); snprintf(msg, sizeof(msg), "Vision radius is now %d.", pc->visionDist); }
        // (b796, owner round-76: 'S' sharpen and 'T' temper retired -- the forge is cold.
        // Gear already honed in an old save keeps its edge; the counters stay serialized.)
        } else if(key == 'A' && ammoShelfOpen(d)) {
            // Flat-priced, rationed arrows (batch 60): SHOP_ARROW_MAX_BUYS bundles per restock.
            if(d->arrowBuysLeft <= 0) { snprintf(msg, sizeof(msg), pc->depth >= MAX_DEPTH ? "The arrow crate is empty -- and no more layers to clear. Good luck, brave one." : "The arrow crate is empty -- clear a layer and I'll restock."); } // b461: no restock on the final floor
            else if(pc->gold < SHOP_ARROW_COST) { snprintf(msg, sizeof(msg), "Not enough gold (need %dg).", SHOP_ARROW_COST); }
            else if(!confirmAmmoPurchase(pc, AMMO_ARROW, SHOP_ARROW_QTY, SHOP_ARROW_COST)) { snprintf(msg, sizeof(msg), "Maybe next time."); loiterCost = 1; } // b697
            else { d->arrowBuysLeft--;
                   debugLogEvent("SHOP arrows +%d for %dg (%d buys left, gold %d)", SHOP_ARROW_QTY, SHOP_ARROW_COST, d->arrowBuysLeft, pc->gold - SHOP_ARROW_COST);
                   pc->gold -= SHOP_ARROW_COST; pc->ammoByType[AMMO_ARROW] += SHOP_ARROW_QTY; pc->ammo += SHOP_ARROW_QTY;
                   pc->activeAmmo = AMMO_ARROW;
                   playSound(SFX_GOLD); snprintf(msg, sizeof(msg), "+%d arrows (%d total ammo, %d bundle%s left).", SHOP_ARROW_QTY, pc->ammo, d->arrowBuysLeft, d->arrowBuysLeft == 1 ? "" : "s"); }
        } else if(key == 'O' && ammoShelfOpen(d) && d->levelCleared[BOLT_UNLOCK_LAYER]) {
            // Flat price (batch 61, owner spec): 100 for 5. Batch 94 (owner): rationed 2/layer like arrows.
            if(d->boltBuysLeft <= 0) { snprintf(msg, sizeof(msg), pc->depth >= MAX_DEPTH ? "The bolt crate is empty -- and no more layers to clear. Good luck, brave one." : "The bolt crate is empty -- clear a layer and I'll restock."); } // b461
            else if(pc->gold < SHOP_BOLT_COST) { snprintf(msg, sizeof(msg), "Not enough gold (need %dg).", SHOP_BOLT_COST); }
            else if(!confirmAmmoPurchase(pc, AMMO_BOLT, SHOP_BOLT_QTY, SHOP_BOLT_COST)) { snprintf(msg, sizeof(msg), "Maybe next time."); loiterCost = 1; } // b697
            else { d->boltBuysLeft--;
                   debugLogEvent("SHOP bolts +%d for %dg (%d buys left, gold %d)", SHOP_BOLT_QTY, SHOP_BOLT_COST, d->boltBuysLeft, pc->gold - SHOP_BOLT_COST);
                   pc->gold -= SHOP_BOLT_COST; pc->ammoByType[AMMO_BOLT] += SHOP_BOLT_QTY; pc->ammo += SHOP_BOLT_QTY;
                   pc->activeAmmo = AMMO_BOLT;
                   playSound(SFX_GOLD); snprintf(msg, sizeof(msg), "+%d bolts (%d total ammo, %d crate%s left).", SHOP_BOLT_QTY, pc->ammo, d->boltBuysLeft, d->boltBuysLeft == 1 ? "" : "s"); }
        } else if(ammoShelfOpen(d) && (key == 'B' || key == 'F' || key == 'M' || key == 'W'
                                       || key == 'L' || key == 'R')) { // b181: 'R' = harpoons
            // The SPECIAL shelf: only the varieties SHOWN this cycle (b440 rotating pick) answer
            // their key, and each sells ONE batch per restock (batch 61 -- they sell out like wares).
            int si = -1;
            for(int i = 0; i < specialUnlocked(d); i++)
                if(specialShown(d, i) && SPECIAL_AMMO[i].key == key) si = i;
            if(si < 0) { snprintf(msg, sizeof(msg), "Henrick shakes his head. \"Not stocked yet -- clear more layers.\""); }
            else if(d->specialSold & (1 << si)) { snprintf(msg, sizeof(msg), pc->depth >= MAX_DEPTH ? "\"All out of those -- and no layers left to clear. Good luck, brave one.\"" : "\"All out of those -- clear a layer and I'll restock.\""); } // b461
            else if(pc->gold < SPECIAL_AMMO[si].cost) { snprintf(msg, sizeof(msg), "Not enough gold (need %dg).", SPECIAL_AMMO[si].cost); }
            else if(!confirmAmmoPurchase(pc, SPECIAL_AMMO[si].type, SPECIAL_AMMO[si].qty, SPECIAL_AMMO[si].cost)) { snprintf(msg, sizeof(msg), "Maybe next time."); loiterCost = 1; } // b697
            else { pc->gold -= SPECIAL_AMMO[si].cost;
                   d->specialSold |= 1 << si; // one batch per restock
                   pc->ammoByType[SPECIAL_AMMO[si].type] += SPECIAL_AMMO[si].qty; pc->ammo += SPECIAL_AMMO[si].qty;
                   pc->activeAmmo = SPECIAL_AMMO[si].type;
                   debugLogEvent("SHOP special ammo +%d %s for %dg (gold %d)", SPECIAL_AMMO[si].qty,
                                 ammoName(SPECIAL_AMMO[si].type).c_str(), SPECIAL_AMMO[si].cost, pc->gold);
                   playSound(SFX_GOLD);
                   snprintf(msg, sizeof(msg), "+%d %s (%d total ammo).", SPECIAL_AMMO[si].qty,
                            ammoName(SPECIAL_AMMO[si].type).c_str(), pc->ammo); }
        } else if(key >= '1' && key < '1' + d->shopStockCt) {
            int si = key - '1';
            Item it = d->errorCheck.at(d->shopStock[si]);
            int price = buyPrice(it, pc->freeShop);
            // Batch 145 (owner): a bought food goes STRAIGHT INTO THE HOTPOT when the player carries
            // the bowl -- routed through interceptPickup (the same path a floor pickup takes), so it
            // needs no pack slot. Batch 395 (owner: 'food bought from the shop should also go
            // straight to the tablecloth if it is equipped') widens that shortcut to Kirby's
            // Tablecloth -- interceptPickup already banks onto the cloth OR pours into the broth, so
            // the same one call covers both. (The Jug/Bowl and the utility 'foods' -- smoke bomb,
            // draught -- keep their own handling and buy into the pack the normal way.)
            std::string bnm = cleanName(it.name);
            bool route = it.type == Food
                      && (playerCarriesBowl(pc) || playerHasEquipped(*pc, "Kirby's Tablecloth"))
                      && bnm != "The XXL Hotpot Bowl" && bnm != "Smoke bomb"
                      && bnm != "Draught of swiftness" && bnm != "Chug Jug";
            const char* dest = playerCarriesBowl(pc) ? "hotpot" : "tablecloth"; // playerCarriesBowl covers the under-cloth bowl
            if(!route && pc->itemCt >= pc->maxInventory) { snprintf(msg, sizeof(msg), "Your inventory is full."); }
            else if(pc->gold < price) { snprintf(msg, sizeof(msg), "Not enough gold (need %dg).", price); }
            else if(!confirmPurchase(d, it, price)) { snprintf(msg, sizeof(msg), "Maybe next time."); loiterCost = 1; } // b535: buy abandoned at the confirm
            else {
                pc->gold -= price;
                bool bought = true;
                int potPre = pc->potServings; // b483: did this buy actually reach the broth?
                if(route && interceptPickup(d, it)) { // the broth drank it / the cloth banked it
                    // b483 (owner round-37): a food bought straight into the hotpot should still
                    // report the serving count and the special-meal tell (the +N% stays hidden).
                    if(pc->potServings > potPre && playerCarriesBowl(pc)) {
                        const char* awaits = pc->potStreak >= HOTPOT_RATA_STREAK   ? " -- RATATOUILLE awaits"
                                           : pc->potStreak >= HOTPOT_CRITIC_STREAK ? " -- the CRITIC'S DELIGHT awaits"
                                           : pc->potStreak >= HOTPOT_CHEF_STREAK   ? " -- the CHEF'S SPECIAL awaits" : "";
                        snprintf(msg, sizeof(msg), "Bought %s for %dg -- into the hotpot (%d simmering%s).",
                                 fit(it.name, 18).c_str(), price, pc->potServings, awaits);
                    } else {
                        snprintf(msg, sizeof(msg), "Bought %s for %dg -- handed straight to your %s.",
                                 fit(it.name, 20).c_str(), price, dest);
                    }
                } else if(pc->itemCt < pc->maxInventory) { // routing declined (or n/a): it joins the pack
                    // b626 (owner round-51 #2): the buy previews per-row now that the footer
                    // honours row breaks -- the same listing the pickup and the equip show.
                    std::string prev = acquireStatPreview(pc, it, true); // before it joins the pack
                    pc->inventory[pc->itemCt++] = it;
                    int spdPre = pc->speed;
                    recomputePlayerSpeed(pc); // a bought item joins the pack -> carried-weight speed hit
                    std::string shift = packWeightSlowText(pc, cleanName(it.name), spdPre, pc->speed);
                    if(!prev.empty()) prev = "\n" + prev;
                    snprintf(msg, sizeof(msg), "Bought %s for %dg.%s%s", fit(it.name, 26).c_str(), price,
                             prev.c_str(), shiftBelowPreview(prev, shift).c_str());
                } else {
                    // route was eligible (so the front inventory-full guard was skipped) but the
                    // cloth/pot refused it (bank full / broth brimmed) AND the pack has no room --
                    // nothing can hold it. Refund and report; no sale, stock untouched.
                    pc->gold += price;
                    snprintf(msg, sizeof(msg), "No room -- your %s is full and so is your pack.", dest);
                    bought = false;
                }
                if(bought) {
                    d->henrickTraded = true; // b534 (owner round-42): a completed buy = "traded with Henrick" (chime radar gate)
                    loiterCost = 2;          // b535: a completed buy
                    playSound(SFX_GOLD);
                    debugLogEvent("SHOP bought %s for %dg (gold %d)%s", cleanName(it.name).c_str(), price, pc->gold,
                                  route ? " [->cloth/pot]" : "");
                    for(int j = si; j < d->shopStockCt - 1; j++) d->shopStock[j] = d->shopStock[j + 1]; // sold out of stock
                    d->shopStockCt--;
                }
            }
        } else if(key == 'w') {
            // Henrick's fitting room: equip straight from the pack without leaving the
            // counter (shares the 'w' key's exact rulebook via equipFromPack).
            if(pc->itemCt == 0) { snprintf(msg, sizeof(msg), "\"Fit what, friend? Your pack is empty.\""); }
            else {
                snprintf(msg, sizeof(msg), "Fit which pack item? (a-%c, any other key cancels)", 'a' + pc->itemCt - 1);
                drawShop(d, msg);
                int k = gameGetch();
                if(k >= 'a' && k < 'a' + pc->itemCt) {
                    Item pick = pc->inventory[k - 'a'];
                    // b788 (owner round-75 #11): "allow players to eat and equip arrows in
                    // henrick's menu" -- the b190-era "eat and fletch on your own time" refusal
                    // is retired. Food eats and ammo loads through the SAME helpers the
                    // dungeon-side 'u' key uses, so the rules cannot drift apart.
                    if(pick.type == Food && cleanName(pick.name) == "Chug Jug") {
                        // b801 (owner round-77 #2): "chug jug should not be usable in henrick's
                        // UI." The jug is not a swig, it is a CHANNEL -- staged over several of
                        // the player's turns, and interrupted by a blow. Henrick's counter is a
                        // modal visit with no turn loop behind it and nothing that can land a
                        // blow, so a pull taken here would either resolve for free or stall the
                        // channel across the stairs. He simply won't have it at the counter.
                        snprintf(msg, sizeof(msg), "\"Not at my counter, friend -- that jug takes a long pull. Do your chugging out there.\"");
                    } else if(pick.type == Food) {
                        if(useFoodItem(d, k - 'a')) {
                            snprintf(msg, sizeof(msg), "%s", currentMessage());
                            loiterCost = 1; // eating at the counter is loitering too
                        } else snprintf(msg, sizeof(msg), "%s", currentMessage());
                    } else if(pick.type == Ammo) {
                        int at;
                        int qty = addAmmo(pc, pick, &at);
                        removeInventoryItem(pc, k - 'a');
                        playSound(SFX_PICKUP);
                        snprintf(msg, sizeof(msg), "Loaded %d %s (%d total).", qty,
                                 ammoName(at).c_str(), pc->ammo);
                        loiterCost = 1;
                    } else {
                        // Relay equipFromPack's own message -- success carries the stat-delta
                        // ("Dmg +2  Spd -1 ...") the dungeon-side 'w' key shows, failure the
                        // reason. The shop footer used to swallow both (a blind swap).
                        equipFromPack(d, k - 'a', false);
                        snprintf(msg, sizeof(msg), "%s", currentMessage());
                        loiterCost = 1; // b535: an equip
                    }
                } else snprintf(msg, sizeof(msg), "\"As you like.\"");
            }
        } else if(key == 't') {
            // ...and the reverse: unequip into the pack (letters shown by the EQUIPPED list).
            int wornSlot[EQUIP_SLOTS], wornCt = 0;
            for(int i = 0; i < EQUIP_SLOTS; i++)
                if(pc->equipment[i].type != NONE) wornSlot[wornCt++] = i;
            if(wornCt == 0) { snprintf(msg, sizeof(msg), "\"Remove what? You're in your skivvies as it is.\""); }
            else if(pc->itemCt >= pc->maxInventory) { snprintf(msg, sizeof(msg), "Your pack is full -- nowhere to put it."); }
            else {
                snprintf(msg, sizeof(msg), "Remove which piece? (a-%c by the EQUIPPED list, any other key cancels)", 'a' + wornCt - 1);
                drawShop(d, msg);
                int k = gameGetch();
                if(k >= 'a' && k < 'a' + wornCt) {
                    // Same relay as fitting: unequipSlot's message carries the stat delta
                    // on success and the refusal reason (One Ring, mid-flight cloak) on failure.
                    unequipSlot(d, wornSlot[k - 'a'], false);
                    snprintf(msg, sizeof(msg), "%s", currentMessage());
                    loiterCost = 1; // b535: an unequip
                } else snprintf(msg, sizeof(msg), "\"As you like.\"");
            }
        } else if(key >= 'a' && key < 'a' + pc->itemCt) {
            int k = key - 'a';
            int price = sellPrice(pc->inventory[k]);
            std::string nm = fit(pc->inventory[k].name, 30);
            snprintf(msg, sizeof(msg), "Sell %s for %dg? (y or Enter / any other key)", nm.c_str(), price);
            drawShop(d, msg);
            bool confirmed = isYesKey(gameGetch());
            // Batch 260 (owner): an ARTIFACT sale asks TWICE -- it is one of a kind and
            // Henrick does not do returns. Only a second deliberate yes parts with it.
            if(confirmed && pc->inventory[k].isArtifact) {
                snprintf(msg, sizeof(msg),
                         "%s is ONE OF A KIND -- there is no buying it back. Really sell it? (y or Enter / any other key)",
                         nm.c_str());
                drawShop(d, msg);
                confirmed = isYesKey(gameGetch());
            }
            if(confirmed) {
                pc->gold += price;
                debugLogEvent("SHOP sold %s for %dg (gold %d)", nm.c_str(), price, pc->gold);
                if(cleanName(pc->inventory[k].name) == "The Glaive Lord's Quartet")
                    pc->glaiveOut = 0; // the set is broken up -- its fallen sister goes inert
                removeInventoryItem(pc, k);
                d->henrickTraded = true; // b534: a completed sale = "traded with Henrick" (chime radar gate)
                loiterCost = 2;          // b535: a completed sale
                int spdPre = pc->speed;
                recomputePlayerSpeed(pc); // sold item leaves the pack -> carried-weight relief
                playSound(SFX_GOLD);
                snprintf(msg, sizeof(msg), "Sold %s for %dg.%s", nm.c_str(), price,
                         speedShiftText(pc, spdPre, pc->speed).c_str());
            } else {
                snprintf(msg, sizeof(msg), "Sale cancelled.");
                loiterCost = 1; // b535: sale abandoned at the confirm
            }
        } else {
            snprintf(msg, sizeof(msg), "Nothing bound to that key.");
        }

        // b535 (owner round-42) tallied a weighted "loiter" score here (buy/sell 2, a cancelled
        // one 1, an equip 1); b701 retired it when the trigger became the clock alone. b749 (owner
        // round-65) puts it back BESIDE the clock, and it goes into the serialized field that was
        // built for it rather than into a playtest static: heartShopActions has been zeroed at
        // every visit since b502 and read by nothing since b701. The WEIGHTING is b535's and is
        // worth keeping -- a completed purchase is more loitering than a cancelled menu.
        d->heartShopActions += loiterCost > 0 ? loiterCost : 1; // every key that got here did
                                                                // something; an unweighted one
                                                                // still counts for one
        (void) goldPre;
        // b552 (owner round-44): the tale can only be earned while a random Heart floor still lies
        // ahead; when it fires it COMMITS that floor (chosen now, at random). b701: the one test is
        // 90 seconds of a SINGLE visit (b502's per-interaction reset is what makes that mean
        // something). b716 moved that test to the TOP of this loop -- it is asked before every wait
        // for a key and on every poll tick inside one, so the clock striking is enough on its own.
        // ('q' still leaves from above, so a visit that ends before ninety seconds tells no tale.)
    }
    g_shopScreen = NULL; // b626: the terminal is the dungeon's again
    drawDungeon(*d, 1); // restore the hub view
    runPendingPikaReveal(d); // b653: a Pokeball bought/equipped at the counter tosses out HERE
}

// Henrick's soup pitch (batch 47): when the player has cleared a layer since his last sale
// (the stair-side trade was accepted while a restock is pending) he leads with a one-off
// chicken-noodle offer, OUTSIDE his numbered stock slots. Fully modal on the message rows --
// it runs between the greet and openShop, on the dungeon screen, and cleans up after itself.
void henrickSoupOffer(Dungeon* d) {
    PC* pc = d->player;
    // Only pitched when the player is genuinely on their last legs -- the soup is an emergency
    // heal, not a routine add-on. (Owner tune: HP <= 10, matching the "worse for wear" line.)
    if(pc->HP > 10) return;
    // Batch 65 (owner spec): a player already carrying a real heal doesn't need the pitch --
    // Henrick notices the provisions and moves on. (Healing = any Food that actually heals;
    // the ring of vigor's trickle deliberately doesn't count as "covered".)
    bool covered = false;
    for(int i = 0; i < pc->itemCt && !covered; i++)
        if(pc->inventory[i].type == Food && pc->inventory[i].special.avg() > 0)
            covered = true;
    if(covered) {
        move(MESSAGE_ROW, 0); clrtobot();
        attron(COLOR_PAIR(COLOR_CYAN));
        printw("\"Oh my, you're looking a bit worse for wear my friend... but seems you've got it covered. Good! Now, to business.\"");
        attroff(COLOR_PAIR(COLOR_CYAN));
        printw("  (press a key)");
        refresh();
        gameGetch();
        return;
    }
    const Item* soup = NULL;
    for(size_t i = 0; i < d->errorCheck.size() && !soup; i++)
        if(cleanName(d->errorCheck.at(i).name) == "Chicken noodle soup")
            soup = &d->errorCheck.at(i);
    if(!soup) return; // no soup template in the catalog (shouldn't happen)
    int price = buyPrice(*soup, false);
    move(MESSAGE_ROW, 0); clrtobot();
    attron(COLOR_PAIR(COLOR_CYAN));
    printw("\"Oh my, you're looking a bit worse for wear my friend. Let me offer you a little something for that.\"\n");
    attroff(COLOR_PAIR(COLOR_CYAN));
    printw("Chicken noodle soup -- %dg. (y or Enter to buy / any other key to pass)", price);
    refresh();
    int k = gameGetch();
    move(MESSAGE_ROW, 0); clrtobot();
    const char* line;
    char fedLine[160];
    if(!isYesKey(k)) {
        line = "Henrick tucks the thermos back under the cart. \"Suit yourself, friend.\"";
    } else if(pc->gold < price) {
        line = "\"Ah... it seems your purse took a beating too. Another time.\"";
    } else {
        // Batch 59 (owner): emergency soup goes straight down the throat -- no pack slot
        // needed, no pack-full refusal. Henrick ladles, you drink, the heal lands NOW
        // (same math as eating: ATTR roll, capped at maxHP, purges venom like any meal).
        pc->gold -= price;
        int amt = soup->special.roll();
        int restored = clamp(amt, 0, pc->maxHP - pc->HP);
        pc->HP += restored;
        playSound(SFX_HEAL);
        bool cured = pc->poisonTurns > 0;
        pc->poisonTurns = 0;
        debugLogEvent("SHOP soup fed on the spot for %dg: +%d HP -> %d/%d%s",
                      price, restored, pc->HP, pc->maxHP, cured ? " (venom purged)" : "");
        snprintf(fedLine, sizeof(fedLine),
                 "Henrick ladles it out and watches you drink it down. \"Mom's recipe.\" (+%d HP%s)",
                 restored, cured ? ", the venom purged" : "");
        line = fedLine;
    }
    printw("%s  ", line);
    attron(A_REVERSE); printw(" (press a key) "); attroff(A_REVERSE);
    refresh();
    gameGetch();
    move(MESSAGE_ROW, 0); clrtobot();
    refresh();
}

// b743 (owner round-63 #21): "if the player trades the heart of the ocean to henrick and has
// partner pikachu, henrick should full heal pikachu every time the player trades with him."
// The old man owes the player his family's heirloom, and this is how he pays it: a free, silent
// standing service from the moment the Heart changes hands. Spoken BEFORE the trade prompt (the
// owner's placement) so it reads as the reason he is being friendly, not as a shop transaction.
//
// Gated on the partner actually being HURT, which is what keeps the two call sites -- the
// stair-side greeting and openShop itself, so a plain bump gets it too -- from ever doubling up,
// and keeps him from announcing a favour he is not doing.
void henrickHealsPika(Dungeon* d) {
    if(d->heartTradeState != 2) { return; }  // the Heart is not his yet
    PC* pc = d->player;
    bool ownsBall = pikaBallEquipped(*pc);
    for(int i = 0; i < pc->itemCt && !ownsBall; i++) {
        if(isPikaBall(pc->inventory[i])) { ownsBall = true; }
    }
    if(!ownsBall) { return; }                    // no partner to fix up
    if(pc->pikaHP >= pikaMaxHP(*pc)) { return; }    // already fit -- say nothing
    bool wasFainted = pc->pikaHP <= 0;
    pc->pikaHP = pikaMaxHP(*pc);
    pikachuSync(d);                              // pops him back out if he had fainted
    Monster* pk = findPikachu(*d);
    if(pk && !pk->dead) {                        // ...and a partner already standing is topped up
        pk->HP = pikaMaxHP(*pc);
        pk->poisoned = 0;                        // b739: he can be poisoned now -- that is "fixed up" too
        pk->burnTurns = 0;
    }
    playSound(SFX_HEAL);
    move(MESSAGE_ROW, 0); clrtobot();
    setMessageColor(COLOR_CYAN,
        "\"Let me fix up your little friend -- it's the least I can do for the rescuer of my family's heirloom!\"");
    messageWaitMore(); // its own beat, read before the trade prompt paints over it
    setMessageColor(COLOR_GREEN, wasFainted
        ? "Henrick scoops Pikachu up, murmurs something, and sets him down on his feet -- good as new! (%d/%d HP)"
        : "Henrick fusses over Pikachu for a moment. He shakes himself and sparks, right as rain. (%d/%d HP)",
        pikaMaxHP(*pc), pikaMaxHP(*pc));
    debugLogEvent("SHOP Henrick free-healed Pikachu to %d/%d (heart traded)", pikaMaxHP(*pc), pikaMaxHP(*pc));
}

// Batch 295 (owner): if Partner Pikachu is out cold, Henrick keeps a bag of Pokemon food on
// the cart -- a half-heal that revives him on the spot for gold. Only pitched when the player
// actually owns the ball AND Pikachu has fainted; modal on the message rows, cleans up after
// itself, exactly like the soup pitch.
void henrickPikaOffer(Dungeon* d) {
    PC* pc = d->player;
    if(pc->pikaHP > 0) return; // not fainted (players who never found the ball sit at full HP)
    bool ownsBall = pikaBallEquipped(*pc);
    for(int i = 0; i < pc->itemCt && !ownsBall; i++)
        if(isPikaBall(pc->inventory[i])) ownsBall = true;
    if(!ownsBall) return; // no partner to feed
    int price = PIKA_FOOD_COST;
    move(MESSAGE_ROW, 0); clrtobot();
    attron(COLOR_PAIR(COLOR_CYAN));
    printw("\"That little fellow of yours is out cold! Here -- a bag of Pokemon food'll set him right.\"\n");
    attroff(COLOR_PAIR(COLOR_CYAN));
    printw("Pokemon food -- %dg, revives Pikachu to half. (y or Enter to buy / any other key to pass)", price);
    refresh();
    int k = gameGetch();
    move(MESSAGE_ROW, 0); clrtobot();
    const char* line;
    char fedLine[160];
    if(!isYesKey(k)) {
        line = "Henrick stows the bag. \"He'll come around... eventually.\"";
    } else if(pc->gold < price) {
        line = "\"Ah -- a bit short, are we? Come back when your purse recovers.\"";
    } else {
        pc->gold -= price;
        pc->pikaHP = pikaMaxHP(*pc) / 2; // half-heal off a faint
        pikachuSync(d);               // pop him back out if the ball rides the off hand
        playSound(SFX_HEAL);
        debugLogEvent("SHOP pika food for %dg -> Pikachu %d/%d", price, pc->pikaHP, pikaMaxHP(*pc));
        snprintf(fedLine, sizeof(fedLine),
                 "Pikachu wolfs it down and springs back up, cheeks sparking! (%d/%d HP)",
                 pc->pikaHP, pikaMaxHP(*pc));
        line = fedLine;
    }
    printw("%s  ", line);
    attron(A_REVERSE); printw(" (press a key) "); attroff(A_REVERSE);
    refresh();
    gameGetch();
    move(MESSAGE_ROW, 0); clrtobot();
    refresh();
}
