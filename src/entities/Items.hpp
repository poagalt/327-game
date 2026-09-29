#ifndef ITEMS_H
#define ITEMS_H

#include <string>
#include "StatRange.hpp"

class PC; // fwd decl: inspectItem takes an optional PC* so the hotpot can show live pot state (b146)

typedef enum ItemType {
    Weapon, TwoHanded, OffHand, Ranged, Armor, Helmet, Cloak, Gloves, Boots, Ring, Amulet, Light, Scroll, Book, Flask, Gold, Ammo,
    Food, Wand, Container, NONE
} ItemType;

class Item {
    public:
        // b813: this ctor set TWO of its members and left isArtifact / eligible / rarity /
        // color / symbol as whatever was on the stack or in the heap block. Every empty
        // equipment slot and every empty pack row is one of these, so "is the thing in this
        // slot an artifact" was a garbage read that only ever came out right because each of
        // the five call sites happens to test `type != NONE` first. That is the b226/b584 class
        // of bug -- a field a constructor never learned about -- which has now bitten this repo
        // three times, and it cost a measurement harness an afternoon before it cost a player
        // anything. Every member gets a value here; nothing downstream has to stay careful.
        Item() {
            type = NONE;
            genCount = 0;
            color = 0; rarity = 0; isArtifact = 0; eligible = 0; symbol = ' ';
        };
        ItemType type; std::string name, description; int color, rarity, isArtifact, eligible; StatRange damage, accuracy, evasion, defense, weight,
            speed, special, value; char symbol;
        int genCount; // how many copies of this template have been generated this run (rarity decay)
        Item(ItemType type, std::string name, std::string desc, int color, int rarity, int isArtifact, StatRange damage, StatRange accuracy,
            StatRange evasion, StatRange defense, StatRange weight, StatRange speed, StatRange special, StatRange value, char symbol)
                : type(type), name(name), description(desc), color(color), rarity(rarity), isArtifact(isArtifact), damage(damage),
                accuracy(accuracy), evasion(evasion), defense(defense), weight(weight), speed(speed), special(special), value(value), symbol(symbol)
        {
            eligible = 1;
            genCount = 0;
        }
};

std::string typeToString(ItemType type);
// b706: the four DISPLAY classes -- standard, mid-tier, prize, artifact. One function so the
// sidebar, the pack list and the generated item page cannot disagree about what class a thing
// is; the thresholds live in GameConstants (MID_TIER_VALUE / HIGH_VALUE_RRTY). Note this is the
// display rank alone: the PLACEMENT rule for the prize band is itemIsPrizeGear, which also
// excludes utility categories, because a 350g lantern is a rare lantern and not a floor's prize.
enum { ITEM_CLASS_STANDARD = 0, ITEM_CLASS_MID, ITEM_CLASS_PRIZE, ITEM_CLASS_ARTIFACT };
int itemClassRank(const Item& it);
// Rough combat-power score for an item: the top of its damage/defense/accuracy/evasion/speed
// ranges (accuracy at ACCURACY_POWER_PCT%), less half its weight, PLUS what its mechanic is
// worth (itemMechanicPower). Used for spawn balancing -- the depth window an item lives in,
// what it costs a floor's gear budget, and how common it is (b623).
int itemPower(const Item& it);
bool itemSpelunkerTrio(const Item& it); // b637: the three money mechanics share a fixed depth window
// b624: which build axis this item feeds (ARCH_* in GameConstants) -- how placeItems checks
// that a floor offers more than one viable strategy.
int itemArchetype(const Item& it);
// b623: the power an item's MECHANIC carries, which its stat ranges never showed. Class rules
// (blocking boards, two-handers, load-lighteners, melee pierce) plus a named table for the
// bespoke identities. 0 for gear that is only its numbers.
int itemMechanicPower(const Item& it);
// b736: true for the handful of items whose MECHANIC alone decides a build (MECH_DEFINING).
// The SHOP uses it to keep build-deciders behind the same gates prize loot sits behind --
// batch 221's "treasure is a thing you FIND, not buy" -- without letting a price tag 13 gold
// under the prize line buy an exemption. Floor placement does not use it.
bool itemIsBuildDefining(const Item& it);
// The middle of a stat's range (StatRange::avg). Shared by the inspect panel, the sidebar
// combat totals, the if-equipped previews and itemValue so they can't drift apart.
int statAvg(const StatRange& d);
// Expected gold value of an item, from the middle of its VAL range. Used for shop pricing
// (buy = itemValue, sell = itemValue / SELL_DIVISOR).
int itemValue(const Item& it);
// Names/descriptions are stored with a trailing terminator byte from the parser;
// cleanName drops it for display (safely no-ops on an empty string).
std::string cleanName(const std::string& name);
void printItem(Item item);
void inspectItem(Item item, const PC* pc = nullptr);
// b807 (owner round-78 #1): the same panel for a thing the player is only LOOKING at -- an
// unhandled template on a floor tile across the room. Class + one impression of its power
// (itemClassRank), no name and no numbers. See groundItemKnown for who gets which page.
void inspectItemDistant(Item item);
// b764 (owner round-67 #4): ONE description layout for every panel that shows one. Prose reflows
// to the caller's frame (a single authored '\n' is a soft break, so a catalog line longer than the
// frame no longer orphans its tail word); a blank line is a paragraph break; and a line that
// STARTS with whitespace is preformatted and never reflowed. Returns the row after the last one
// written. The frame width is the caller's -- the catalog does not have to know it.
int wrapDescription(const std::string& desc, int startRow, int col, int width);
int typeToEqSlot(ItemType type);
// Two-handed weapons occupy the weapon slot AND lock the off-hand slot (the equip flow
// stows the off-hand item when one is wielded). itemStaggers marks the steel mace, whose
// landed blows STAGGER the target -- b621: its next STAGGER_TURNS actions run at half pace
// (the miss-streak ledger it used to feed is gone).
bool itemTwoHanded(const Item& it);
bool itemStaggers(const Item& it);
// Worn gear whose damage die also boosts a ranged shot (rings/amulets only -- magical).
bool itemBoostsRanged(const Item& it);
// b793 (owner round-76): a bow's range as an ITEM property (the by-name table that was
// rangedMaxDist's body), so the sidebar, the if-equipped preview and the inspect panel can
// show the range the target picker enforces. NONE -> 1 (no bow), unknown bows -> the default.
int bowRangeOf(const Item& it);
// Two-handed weapon identities: the greatsword sweeps into the target's flankers, the
// obsidian greatsword halves the target's dodge.
bool itemSweeps(const Item& it);
bool itemGuardCrusher(const Item& it);
bool itemLightensLoad(const Item& it); // boots of striding / solid suspenders: ATTR shaves carried weight
bool itemRegenerates(const Item& it);  // ring of vigor: +1 HP per ATTR-base player actions (poison permitting)
// Off-hand blockers (branch offhand_mechanics): shields protect by ACTION now -- 's' braces
// until the player's next action, cutting each incoming hit by the shield's percentage
// (itemBlockPct; ranged shots are blocked harder than melee) and stripping its special
// effects. Shields carry no passive DEF in the catalog anymore.
bool itemBlocks(const Item& it);
bool itemEvasionGatedToBlock(const Item& it); // dodge that only counts while braced ('s')
int itemBlockPct(const Item& it, bool ranged);
// b529 (owner round-42): most boards now cut a FLAT number of points off a caught blow
// instead of a percentage -- percentage "does practically nothing" in the early game a small
// board is meant to own (a buckler vs a 5-damage hit cut 0 and silently let it through). The
// two WALL boards keep their percentage identity (the tower fortress, the vibranium Shield);
// itemBlockIsFlat is false for those two, true for every other blocker. itemBlockFlat is the
// flat cut (ranged blocked a touch harder, same as the percentage ladder's shape). itemBlockPct
// still returns each board's old percentage for the FRACTIONAL soaks (the overhead meteor
// brace), so the flat boards keep soaking their share of a blast.
bool itemBlockIsFlat(const Item& it);
int itemBlockFlat(const Item& it, bool ranged);
// b529: the ONE place a braced shield's cut is computed. Flat boards cut itemBlockFlat; the
// two percentage walls cut their % (with the through-cap unless bossExempt). Either way a
// caught blow is driven no lower than 1 through (a monster's blow always lands >= 1) and never
// negated past the incoming hit. Non-blockers / out-of-arc callers must not call this.
int shieldBlockCut(const Item& it, int damage, bool ranged, bool bossExempt);
// Batch 74: the most damage a blow CAUGHT on this braced shield can drive through it,
// whatever the percentage left over -- steel has a thickness. Non-blockers return a huge
// sentinel (no cut ever happens for them anyway). Boss blows are exempt at the call sites.
int itemBlockThroughCap(const Item& it);
// Batch 54: a braced shield covers only the THREE tiles the player faces (the brace takes a
// direction). The room-covering exception -- the mirrored greatshield -- blocks from every
// side and never asks for a facing. Batch 111 (owner): the tower shield left that club; it
// takes a facing now and covers SEVEN of the eight bearings (itemBlockBackGap) -- its one
// weak point is directly at the planted player's back. Both are still PLANTED (itemPlanted):
// any step drops the stance.
bool itemBlocksAllAround(const Item& it);
bool itemBlockBackGap(const Item& it); // tower shield: everything but exactly-behind
// b532 (owner round-42): Captain America's Shield covers its FLANKS too -- the front three
// tiles PLUS the two pure sides, leaving only the three back-facing tiles vulnerable.
bool itemBlockSideCover(const Item& it);
bool itemBlockFrontOnly(const Item& it); // buckler: only the one tile straight ahead (b608)
bool itemPlanted(const Item& it);      // tower + mirrored: the stance drops on any step
// Three-way speed (batch 57): which speed(s) an item's SPEED die feeds. Rings/amulets
// (magic) and the Sonic's Blue High-Tops feed ALL; boots/cloaks/armor/lights feed MOVEMENT;
// weapons/off-hands feed MELEE attack only; a bow's die is its DRAW speed and feeds
// RANGED only; gloves/helmets serve both kinds of arm-work. An item may pass several.
bool speedBoostsMove(const Item& it);
bool speedBoostsAttack(const Item& it);
bool speedBoostsRangedAtk(const Item& it);
// Ammo type helpers: damage multiplier (percent, 100 = x1.00), display name, and
// classification of an AMMUNITION Item into one of the AMMO_* type indices.
int ammoMultiplier(int ammoType);
std::string ammoName(int ammoType);
std::string ammoDescription(int ammoType); // b697: the flavor a shot has no catalog entry to carry
bool ammoFitsWeapon(const Item& ranged, int ammoType); // bandolier = knives only; bows = no knives
int ammoTypeOf(const Item& it);
// Human-readable body-part name for an equipment slot index (0..EQUIP_SLOTS-1),
// the inverse of typeToEqSlot. Used to label the equipment panel.
std::string eqSlotToString(int slot);

#endif