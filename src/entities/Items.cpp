#include <ncurses.h> // BEFORE Render.hpp: MapComponents' COLS macro must not rename ncurses' COLS
#include "Items.hpp"
#include "GameConstants.hpp"
#include "Render.hpp" // gameGetch: the inspect panel's keypress must mark messages seen
#include "Entities.hpp" // PC: the hotpot inspect reads live pot state (b146)

// NAMES ONLY. The compiled catalogs give every NAME one trailing terminator byte (a space) and
// this chops it -- unconditionally, without checking what it is chopping.
// b764 (owner round-67 #4): DESCRIPTIONS carry no terminator, so running one through here ate a
// real character. It had eaten the last one of all 140 item and 44 of 45 monster descriptions --
// usually the closing period, which is what "broken line ends" looks like from the chair. (The
// 45th was Pikachu's, whose author had quietly padded the string with a trailing space to feed
// this; that compensation is gone with the call.) Descriptions go to the panels raw.
std::string cleanName(const std::string& name) {
    if(name.empty()) return name;
    return name.substr(0, name.size() - 1);
}

// Top of a stat's range (b622: the old "base + number*sides" dice maximum).
static int statMax(const StatRange& d) {
    return d.hi();
}

// b623 (owner round-50 #1): "many items are mechanic-dependent rather than power -- may need
// to create power estimates for each mechanic". itemPower only ever saw stat ranges, so an
// item whose whole identity is a MECHANIC scored as junk: the Roman breastplate (its defense
// is DERIVED from your melee) read power 7, gated and budgeted like a starter cap, and turned up in
// 86% of runs (measured, 400-run generator sim). This is that missing half of the score --
// each mechanic priced in the same units the stat terms use (a point is a point of damage,
// defense, evasion or speed).
//
// Two sources feed it: CLASS rules for mechanics a predicate already identifies (every
// blocking board, the two-hander tricks, the load-lighteners, melee pierce), and a NAMED
// table for the bespoke ones. Tune a mechanic's pull on placement here, in one place.
#define MECH_MINOR 6     // a situational edge (a rider that needs a setup, an economy trickle)
#define MECH_REAL 12     // a mechanic you build small choices around
#define MECH_MAJOR 20    // a mechanic that defines how a fight goes
#define MECH_DEFINING 30 // a mechanic that defines the BUILD
#define MECH_PIERCE_CAP_TILES 4 // pierce is priced per tile, up to this many...
#define MECH_PIERCE_PER_TILE 4  // ...at this many power points each

static int namedMechanicPower(const std::string& n) {
    // -- defining: the item is the strategy --
    if(n == "Roman breastplate")        return MECH_DEFINING; // defense = a third of your melee damage (b729)
    if(n == "Shield-bubble armor")        return MECH_DEFINING; // a second HP pool that regenerates
    if(n == "Armor with Drake's likeness")            return MECH_DEFINING; // b631: the planted LINE -- nothing
                                                                 // in contact may break contact
    if(n == "Reaper's shroud")          return MECH_DEFINING; // a kill makes you invisible
    if(n == "Sonic's Blue High-Tops")     return MECH_MAJOR;    // the dash
    if(n == "Mike Tyson's Gloves")        return MECH_MAJOR;    // knockback + wall slam + slow
    if(n == "Gatito blade")             return MECH_MAJOR;    // 2-blow parry + the hidden-dagger opener
    if(n == "Spikeweed Shoes")            return MECH_MAJOR;
    if(n == "Skirmisher's greaves")       return MECH_MAJOR;    // momentum stacks
    if(n == "Stomping boots")             return MECH_MAJOR;    // stun + rout every few strides
    if(n == "Cloak of shadows")         return MECH_MAJOR;    // the mark is a guaranteed crit
    if(n == "Jar of sand (with a cord)")return MECH_MAJOR;    // the freeze
    // -- real: a mechanic you plan around --
    if(n == "Solid suspenders")           return MECH_REAL;     // holds up half the pack
    if(n == "Boots of striding")          return MECH_REAL;
    if(n == "Elven cloak")             return MECH_REAL;     // its speed feeds BOTH arms
    if(n == "The Cloak of Levitation")    return MECH_REAL;
    if(n == "Heavy crossbow")           return MECH_REAL;     // the preloaded bolt
    if(n == "Recurve bow")              return MECH_REAL;     // the undodgeable snap up close
    if(n == "Harrier's recurve")        return MECH_REAL;
    if(n == "Stormcaller longbow")      return MECH_REAL;
    if(n == "Dragonbone greatbow")      return MECH_REAL;     // the ballista stun
    if(n == "Falcon-eyed burgonet")     return MECH_REAL;     // crit damage + the diving stagger
    if(n == "First-blood barbute")      return MECH_REAL;
    if(n == "Ruthless gauntlets")         return MECH_REAL;     // +1 pierce per row
    if(n == "Pair of butcher's gloves") return MECH_REAL;
    if(n == "Poison dagger")            return MECH_REAL;     // b639: the stab's venom + the coat
    if(n == "Coconut halves")             return MECH_REAL;     // the charge + joust kit
    if(n == "Crimson war-cloak")        return MECH_REAL;
    if(n == "Scalemail cuirass")        return MECH_REAL;     // the dragonscale set
    if(n == "Ring of the coiled serpent")return MECH_REAL;
    if(n == "Fletcher's ring")          return MECH_REAL;     // shots that cost no arrow
    if(n == "Ring of vigor")            return MECH_REAL;     // regeneration between fights
    if(n == "Duelist's locket")         return MECH_REAL;
    if(n == "Shrike's charm")           return MECH_REAL;     // b648: a standing fear aura
    if(n == "Bloodletter's ring")       return MECH_REAL;     // b746: HP spent for damage. A pure-
                                                                 // mechanic ring has NO stat line, so
                                                                 // without an entry here its itemPower
                                                                 // is 1 and the shelf's slot floor
                                                                 // barred it outright (measured: 0% of
                                                                 // shops). Mechanic power IS its power.
    if(n == "Moonsteel longsword")      return MECH_REAL;     // b746: sure-handed carrying no light
    if(n == "Mistwalker's mantle")      return MECH_REAL;     // b746: stillness drops your outline
    if(n == "Pendulum charm")           return MECH_REAL;     // b746: alternating tempo and weight
    if(n == "Boots of the unmoved")       return MECH_REAL;
    if(n == "Pair of soft-soled boots") return MECH_REAL;     // b636: quiet feet buy the opening
    if(n == "Steel mace")               return MECH_REAL;     // the stagger
    if(n == "Miner's pick")             return MECH_REAL;     // b642: it digs, and it reads the rock
    if(n == "Greatsword")               return MECH_REAL;     // the sweep
    // -- minor: a rider, or money rather than combat --
    if(n == "Chime of warning")         return MECH_MINOR;
    if(n == "Headhunter's helm")        return MECH_MINOR;
    if(n == "Signet of the bounty board")return MECH_MINOR;
    if(n == "Prospector's gloves")      return MECH_MINOR;
    if(n == "Gold-Laced Chainmail")       return MECH_MINOR;    // the flash (its glow is utility)
    if(n == "Jade pendant")             return MECH_MINOR;
    // -- b748: the lights. Their old HIT/DODGE lines are gone (they only ever counted in an
    //    off-hand that no longer exists), so without an entry here every one of them scores
    //    itemPower 1 -- the b746 bloodletter trap, six times over. A light's identity IS its
    //    power. Deliberately capped at MECH_REAL: a light is never a build-decider (that
    //    would bar it from Henrick's shelf, and the utility quotas are how lights reach the
    //    floor at all), and the torch is the owner's exception -- it has no mechanic to score.
    if(n == "Ghostflame candle")        return MECH_REAL;     // outside the pool you are not there
    if(n == "Lantern of revealing")     return MECH_REAL;     // nothing hides inside it
    if(n == "Rearguard lantern")         return MECH_REAL;     // the hood's trailing bar breaks pursuit
    if(n == "Phosphorescent lantern")   return MECH_REAL;     // the pool shows through stone
    if(n == "Bright lantern")           return MECH_MINOR;    // a big pool, and it gives you away
    return 0;
}

// b736 (owner round-63 #16): an item whose MECHANIC alone decides a build -- the four the
// table above scores MECH_DEFINING. Batch 221's rule is that build-deciders are FOUND, not
// bought, and the shop enforces it by VALUE (the prize band). That leaves a loophole exactly
// the width of a price tag: a reaper's shroud was restatted to ~237g at b564 deliberately to
// keep it OUT of the prize band, 13 gold under the line, so the shelf treated the catalog's
// 4th-most-powerful non-prize template as ordinary stock. Asked by NAME here, not by price.
// Shop-only on purpose: floor placement keeps using itemIsPrizeGear, so the b623 windows,
// the forced prize slot and the prize pity are all untouched.
bool itemIsBuildDefining(const Item& it) {
    return !it.isArtifact && namedMechanicPower(cleanName(it.name)) >= MECH_DEFINING;
}

// b706 (owner round-59 #1/#3): which of the four display classes an item reads as. Drawn on
// VALUE -- the same scale the life window is cut from -- so "mid-tier" means exactly "worth
// enough that the opening floors have aged out of it".
int itemClassRank(const Item& it) {
    if(it.isArtifact) { return ITEM_CLASS_ARTIFACT; }
    if(itemValue(it) >= HIGH_VALUE_RRTY) { return ITEM_CLASS_PRIZE; }
    if(itemValue(it) >= MID_TIER_VALUE) { return ITEM_CLASS_MID; }
    return ITEM_CLASS_STANDARD;
}

int itemMechanicPower(const Item& it) {
    int p = namedMechanicPower(cleanName(it.name));
    // CLASS rules -- anything a predicate already recognizes is priced automatically, so a new
    // shield or two-hander is scored the day it enters the catalog, table or no table.
    if(itemBlocks(it)) {
        // A braced board's whole point is what it eats. Flat boards cut points off every caught
        // blow; the two percentage walls scale with the hit. Both convert to power at roughly
        // "the damage it denies per fight".
        p += itemBlockIsFlat(it) ? itemBlockFlat(it, false) * 2 : itemBlockPct(it, false) / 3;
        if(itemBlocksAllAround(it) || itemBlockBackGap(it) || itemBlockSideCover(it)) {
            p += MECH_MINOR; // covering more than the three tiles ahead is worth real tempo
        }
    }
    if(itemGuardCrusher(it)) { p += MECH_MINOR; }   // two-handers cut the target's dodge
    if(itemLightensLoad(it)) { p += it.special.get_base() / 3; } // load relief IS speed
    if(it.type == Weapon && it.special.avg() > 0) {
        // Melee pierce, priced per tile -- capped, because the Soulsword's ATTR is 60 ("passes
        // through matter"), which is a flavour number, not sixty tiles of value.
        int tiles = it.special.avg();
        p += (tiles > MECH_PIERCE_CAP_TILES ? MECH_PIERCE_CAP_TILES : tiles) * MECH_PIERCE_PER_TILE;
    }
    return p;
}

// b624 (owner round-50, mid-round: "there should be a variety of strategies available to the
// player at each stage of the game with a widening array of possibilities opening up as the
// game progresses -- the player should never feel like one strategy is the de facto for any
// given layer or stage because of item availability"). Which BUILD AXIS a piece of gear feeds,
// so a floor can be checked for offering more than one answer. A mechanic big enough to BE a
// strategy classes as TRICK whatever its numbers say; a bow is always RANGED; otherwise the
// stat the item leads with decides (speed counts triple -- a point of pace is worth far more
// than a point of damage).
int itemArchetype(const Item& it) {
    if(it.type == Ranged || it.type == Ammo) { return ARCH_RANGED; }
    if(itemMechanicPower(it) >= ARCH_TRICK_MECH_MIN) { return ARCH_TRICK; }
    int dmg = statMax(it.damage);
    int guard = statMax(it.defense) + (itemBlocks(it) ? itemMechanicPower(it) : 0);
    int eva = statMax(it.evasion);
    int tempo = statMax(it.speed) * 3;
    int best = dmg, arch = ARCH_STRIKER;
    if(guard > best) { best = guard; arch = ARCH_GUARD; }
    if(eva > best)   { best = eva;   arch = ARCH_EVASION; }
    if(tempo > best) { best = tempo; arch = ARCH_TEMPO; }
    return best > 0 ? arch : ARCH_NONE;
}

// b637 (owner round-52): the SPELUNKER'S TRIO -- the three pieces whose whole mechanic is money
// (the prospector's grip on a two-hander is the odd one out in flavor, but it is sold as the
// spelunker's kit and the owner names it with the others). They share a fixed depth window
// (SPELUNKER_MIN_DEPTH..SPELUNKER_MAX_DEPTH) instead of the value/power one: a gold mechanic
// priced on the combat scale lands wherever its stat line happens to fall, which is not where
// gold is actually useful. The one by-name window exception in the placement algorithm.
bool itemSpelunkerTrio(const Item& it) {
    std::string n = cleanName(it.name);
    return n == "Prospector's gloves" || n == "Headhunter's helm"
        || n == "Signet of the bounty board";
}

int itemPower(const Item& it) {
    // Weight is a real cost (it eats speed via recomputePlayerSpeed), so it debits the
    // power score: without this, heavy pieces (mace, tower shield, plate) were budgeted
    // and depth-gated as if their numbers came free -- one root of the recurring
    // "this item is never worth it" complaints. Floor at 1 so placement math never
    // sees a zero/negative-power item.
    // b623 (owner round-50 #1): ACCURACY counts at ACCURACY_POWER_PCT% -- "accuracy isn't as
    // strong as other stats, so it doesn't make sense for [the circlet of focus] to have
    // greater power than things like the berserker's helm". And the item's MECHANIC is finally
    // part of its power (itemMechanicPower).
    // b640 (owner round-52, on the heavy crossbow being "somehow gated to floor 6-9 despite not
    // being in the prize class"): a BOW's damage die is worth less per point than a blade's, for
    // the same reason accuracy is worth less than damage -- it only pays when you have the ammo,
    // the lane and the distance, and a bow spends a shot to do it. Counting it at face value is
    // what pushed the heavy crossbow's power gate two floors past its price. Priced like accuracy
    // is: a class rule, in one place (RANGED_DAMAGE_POWER_PCT).
    int dmgPower = statMax(it.damage);
    if(it.type == Ranged) { dmgPower = dmgPower * RANGED_DAMAGE_POWER_PCT / 100; }
    int p = dmgPower + statMax(it.defense)
          + statMax(it.accuracy) * ACCURACY_POWER_PCT / 100
          + statMax(it.evasion) + statMax(it.speed)
          - statMax(it.weight) / 2
          + itemMechanicPower(it);
    return p > 1 ? p : 1;
}

// (b622: statAvg is StatRange::avg -- the middle of the range. Kept as a free function
// because the readouts and the placement math read it that way everywhere.)
int statAvg(const StatRange& d) {
    return d.avg();
}

int itemValue(const Item& it) {
    return it.value.avg(); // the middle of the VAL range -- a price never shifts under the player
}

// b764 (owner round-67 #4): the one description layout, shared by the inspect panel and the
// shop's confirm window. Three kinds of line, decided by the text itself rather than by anyone
// counting columns:
//   * a line STARTING with whitespace is preformatted -- printed as authored, never reflowed
//     (the heavy crossbow's holographic enchantment box is a list, and a list is not a paragraph);
//   * a blank line is a paragraph break -- flush, then leave a gap;
//   * everything else is prose, and its single '\n' breaks are SOFT. Words flow to the caller's
//     frame, so a catalog line longer than the frame reads as one continued sentence instead of
//     orphaning its tail word, and no description has to know how wide any panel is.
// Word-wrapping at a word boundary is batch 64's rule, kept (a character flush split words
// mid-syllable). Returns the row after the last one written.
int wrapDescription(const std::string& desc, int startRow, int col, int width) {
    int row = startRow;
    std::string line;
    // Split into authored lines first: the preformatted/blank/prose decision is per LINE, and
    // reflow only ever merges prose lines with the prose line before them.
    std::vector<std::string> src;
    std::string cur;
    for(size_t i = 0; i <= desc.size(); i++) {
        if(i == desc.size() || desc[i] == '\n') { src.push_back(cur); cur.clear(); }
        else { cur += desc[i]; }
    }
    auto flush = [&]() { if(!line.empty()) { mvprintw(row++, col, "%s", line.c_str()); line.clear(); } };
    for(size_t i = 0; i < src.size(); i++) {
        const std::string& s = src[i];
        bool blank = s.find_first_not_of(" \t") == std::string::npos;
        if(blank) {
            // A trailing blank at the very end is the string's own terminator, not a paragraph.
            flush();
            if(i + 1 < src.size()) { row++; }
            continue;
        }
        if(s[0] == ' ' || s[0] == '\t') { // preformatted: as authored, exactly
            flush();
            mvprintw(row++, col, "%s", s.c_str());
            continue;
        }
        std::string word; // prose: flow into whatever line is open
        for(size_t j = 0; j <= s.size(); j++) {
            char ch = j < s.size() ? s[j] : ' ';
            if(ch != ' ' && ch != '\t') { word += ch; continue; }
            if(word.empty()) { continue; }
            if(!line.empty() && (int)(line.size() + 1 + word.size()) > width) { flush(); }
            if(!line.empty()) { line += ' '; }
            line += word;
            word.clear();
        }
    }
    flush();
    return row;
}

// Full-screen item inspector. Food shows only value + healing property; everything
// else shows its combat stats, each on its own clearly-labeled line.
void inspectItem(Item item, const PC* pc) {
    clear();
    int r = 1;
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(r++, 2, "\"%s\"  (%s)", cleanName(item.name).c_str(), typeToString(item.type).c_str());
    attroff(COLOR_PAIR(COLOR_YELLOW));
    r++;
    if(item.type == Food && pc && cleanName(item.name) == "The XXL Hotpot Bowl") {
        // The bowl heals from banked servings, not its own die -- show the live pot (b146).
        // Batch 257: the pot pools -- every ladle draws the AVERAGE of the banked broth.
        int serv = pc->potServings;
        int per  = serv > 0 ? (pc->potServingVal[0] + serv / 2) / serv : 0;
        int bonus = HOTPOT_BASE_BONUS_PCT + HOTPOT_BONUS_STEP_PCT * pc->potStreak;
        int amt  = per * (100 + bonus) / 100;
        const char* nextTier = pc->potStreak >= HOTPOT_RATA_STREAK   ? "RATATOUILLE (4 boosts, x2.5/40t)"
                             : pc->potStreak >= HOTPOT_CRITIC_STREAK ? "Critic's Delight (2 boosts, x2/20t)"
                             : pc->potStreak >= HOTPOT_CHEF_STREAK   ? "Chef's Special (1 boost, x1.5/10t)"
                             : "no special yet";
        mvprintw(r++, 2, "Value:        %dg", itemValue(item));
        // b751: the brim covers BOTH layers now, so a panel that counts only the good broth
        // understates how full the bowl is -- name the sludge when there is any.
        if(pc->potEvilServings > 0) {
            mvprintw(r++, 2, "Servings:     %d simmering + %d super-evil (of %d the pot holds)",
                     serv, pc->potEvilServings, POT_SERVINGS_CAP);
        } else {
            mvprintw(r++, 2, "Servings:     %d simmering (of %d the pot holds)", serv, POT_SERVINGS_CAP);
        }
        mvprintw(r++, 2, "Next serving: %d HP  (bonus +%d%% at streak %d)", amt, bonus, pc->potStreak);
        mvprintw(r++, 2, "Next sitting: %s", nextTier);
        mvprintw(r++, 2, "'a' ability:  dump a serving on an adjacent foe -- %d fire ticks of ~%d (~%d total)",
                 HOTPOT_DUMP_TICKS, amt / HOTPOT_DUMP_TICKS < 1 ? 1 : amt / HOTPOT_DUMP_TICKS, amt);
    } else if(item.type == Food) {
        // b698 (owner round-58 #4): the average here too -- but a food whose range dips BELOW
        // zero keeps its warning, because "it might hurt" is not a number the average carries.
        int lo = item.special.lo();
        mvprintw(r++, 2, "Value:   %dg", itemValue(item));
        if(lo >= 0) mvprintw(r++, 2, "Healing: restores about %d HP when eaten", item.special.avg());
        else        mvprintw(r++, 2, "Healing: unpredictable -- about %d HP on average (it might hurt!)", item.special.avg());
    } else {
        // b549 (owner round-44): "the ring of damage should TELL the player it boosts both melee
        // AND ranged -- it isn't apparent. Same for other items unclear on which stat they buff."
        // A ring/amulet/helm sharpens the bow as well as the blade (itemBoostsRanged); a bow's own
        // die is ranged-only; every other slot is melee-only. Naming that scope right on the Damage
        // line answers it for EVERY such item at once, no flavor-text guessing.
        // b622: damage/accuracy/evasion/defense are DRAWN FRESH every interaction, so each
        // line shows the AVERAGE -- what the sidebar and the if-equipped preview promise.
        // b698 (owner round-58 #4: "do not display exact range of values for stats in the
        // inspect item page, just the average"). b622 hung a "[lo to hi]" span off every line
        // that had a spread; four of those on one panel is a wall of numbers to compare gear
        // through, and the average is the only one of them a decision is ever made on. The
        // spans go; the ranges still roll exactly as they did.
        int dmgBoost = item.damage.avg();
        if(dmgBoost != 0) {
            const char* scope = item.type == Ranged ? "ranged only"
                              : itemBoostsRanged(item) ? "melee & ranged"
                                                       : "melee only";
            mvprintw(r++, 2, "Damage boost:   %+d  (%s)", dmgBoost, scope);
        } else {
            mvprintw(r++, 2, "Damage boost:   +%d", dmgBoost);
        }
        mvprintw(r++, 2, "Accuracy boost: +%d", item.accuracy.avg());
        if(cleanName(item.name) == "Roman breastplate" && pc) {
            mvprintw(r++, 2, "Defense boost:  +%d  (based on melee damage!)", expectedMeleeDamage(pc) / ROMAN_DEF_DIVISOR);
        } else {
            mvprintw(r++, 2, "Defense boost:  +%d", item.defense.avg());
        }
        mvprintw(r++, 2, "Evasion (%% miss):+%d%%", item.evasion.avg());
        mvprintw(r++, 2, "Speed boost:    +%d", item.speed.avg());
        if(item.type == Ranged) { // b793 (owner round-76): the reach the target picker enforces
            int br = bowRangeOf(item);
            if(br >= 1000) mvprintw(r++, 2, "Range:          the whole floor");
            else           mvprintw(r++, 2, "Range:          %d tiles", br);
        }
        // Weight is deliberately NOT shown: it's a secret stat, felt only through the
        // net Spd change reported when equipping (and the heft of a slowing pack).
        mvprintw(r++, 2, "Value:          %dg", itemValue(item));
    }
    r++;
    // b764 (owner round-67 #4): the flavor text goes through the shared layout. This panel used
    // to honor every authored '\n' as a HARD break, which is right only while every catalog line
    // fits the frame -- 27 of them had grown past it (the shrike's charm twice over), and each
    // spilled its last word onto a line of its own. Word-wrapping was never the bug; trusting the
    // catalog's line lengths to match a frame the catalog cannot see was.
    r = wrapDescription(item.description, r, 2, 78);
    r++;
    attron(COLOR_PAIR(COLOR_GREEN));
    mvprintw(r++, 2, "(press any key to continue)");
    attroff(COLOR_PAIR(COLOR_GREEN));
    refresh();
    gameGetch();
}

// b807 (owner round-78 #1): the page for a thing seen only from ACROSS THE ROOM -- an item the
// player has never handled, lying too far off to pick apart. It reads as its CLASS and one
// impression of how good it looks (the b706 display rank, so this page and the sidebar's colours
// can never disagree about what tier a thing is), and nothing else: no name, no stats, no value,
// no flavour. An ARTIFACT never comes through here -- the game shouts one by name when it drops,
// so its page is always the full one -- and neither does anything already in the SEEN ledger.
void inspectItemDistant(Item item) {
    clear();
    int r = 1;
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(r++, 2, "Something on the floor  (%s)", typeToString(item.type).c_str());
    attroff(COLOR_PAIR(COLOR_YELLOW));
    r++;
    mvprintw(r++, 2, "You have never handled one of these, and at this range you can make out");
    mvprintw(r++, 2, "its shape and little else. Step up to it for a proper look.");
    r++;
    int rank = itemClassRank(item);
    mvprintw(r++, 2, "%s", rank >= ITEM_CLASS_PRIZE ? "It looks quite powerful."
                         : rank == ITEM_CLASS_MID   ? "It looks solid."
                                                    : "It's not in great shape.");
    r++;
    attron(COLOR_PAIR(COLOR_GREEN));
    mvprintw(r++, 2, "(press any key to continue)");
    attroff(COLOR_PAIR(COLOR_GREEN));
    refresh();
    gameGetch();
}

void printItem(Item item) {
    printw("%s", cleanName(item.name).c_str());
    refresh();
}

// Two-handed weapons fill BOTH hands: equipping one stows the off-hand item, and the
// off-hand slot is locked while one is wielded. The lost shield/parry-dagger slot is the
// price of their bigger numbers. (Miyamoto's Daisho is a pair of blades, but the pair
// wants both hands all the same.)
bool itemTwoHanded(const Item& it) {
    if(it.type != Weapon) return false;
    std::string n = cleanName(it.name);
    // The Skewering war pike joined the two-handers in batch 54: with the 'a' reach thrust it
    // out-performed every one-handed weapon while still leaving a hand free for a shield --
    // a real pike wants both hands, and the lost off-hand verb is now its price.
    return n == "Greatsword" || n == "Halberd"
        || n == "Obsidian greatsword" || n == "Skewering war pike" || n == "Miyamoto's Daisho";
}

// True for worn gear whose damage die ALSO sharpens a ranged shot. Rings, amulets --
// and since batch 107 (owner: "attack-boosting helms should also increase ranged attack")
// HELMS: the head aims the shot, so the berserker's rage and the crown's command feed the
// bow too. Boots/gloves/cloaks stay melee-only: stacking every DAM stat onto every arrow
// made ranged strictly better than melee once the wardrobe filled out. The single source
// of truth for the combat calc, the sidebar Ranged total, and the debug-log readout.
bool itemBoostsRanged(const Item& it) {
    // b556 (owner round-45): the gauntlets of power are the lone Gloves that sharpen the bow as
    // well as the blade -- raw strength drives the draw as much as the swing (inspect names the
    // "(melee & ranged)" scope off this predicate automatically).
    if(it.type == Gloves && cleanName(it.name) == "Gauntlets of power") { return true; }
    return it.type == Ring || it.type == Amulet || it.type == Helmet;
}

// b793 (owner round-76): a bow's range, as an item property. This IS rangedMaxDist's old
// by-name body -- moved here whole so the displays (sidebar, preview, inspect) and the
// enforcement (the target picker's cap) can never quote two different numbers.
int bowRangeOf(const Item& it) {
    if(it.type == NONE) { return 1; } // no bow: 'r' refuses anyway (b784)
    std::string n = cleanName(it.name);
    if(n == "Pixilated Crossbow")       { return RANGE_CAP_PIXILATED; }
    if(n == "The Glaive Lord's Quartet"){ return 1000000; } // "infinite range" (batch 107)
    if(n == "Dragonbone greatbow")      { return RANGE_CAP_DRAGONBONE; }
    if(n == "Heavy crossbow")           { return RANGE_CAP_HEAVY_CROSSBOW; }
    if(n == "Composite warbow")         { return RANGE_CAP_COMPOSITE_WARBOW; }
    if(n == "Longbow")                  { return RANGE_CAP_LONGBOW; }
    if(n == "Recurve bow")              { return RANGE_CAP_RECURVE; }
    if(n == "Shortbow")                 { return RANGE_CAP_SHORTBOW; }
    if(n == "Hunter's bow")             { return RANGE_CAP_HUNTERS_BOW; }
    if(n == "Stormcaller longbow")      { return RANGE_CAP_STORMCALLER; } // b419: outreaches the longbow
    return RANGE_CAP_DEFAULT;
}

// The steel mace staggers: a landed blow rings the target's skull -- b621, that means the
// target's next STAGGER_TURNS actions run at HALF PACE (staggerMonster / Monster::slowTurns).
bool itemStaggers(const Item& it) {
    if(it.type != Weapon) return false;
    std::string n = cleanName(it.name);
    return n == "Steel mace";
}

// Two-handed identities (each two-hander gets one small trick; see the melee resolution):
// a greatsword's follow-through SWEEPS into the target's flankers...
bool itemSweeps(const Item& it) {
    return it.type == Weapon && cleanName(it.name) == "Greatsword";
}

// ...and ALL of them share the GUARD-CRUSHER identity (b371, owner: the two-handers were
// being outclassed by 1H + offhand): a full-weight two-handed swing is too heavy to slip
// aside -- the target's dodge is cut to TWOHAND_DODGE_CUT_PCT% at the dodge roll. Monsters
// carry no DEF stat; their dodge IS their guard, so this is the "punches through the
// guard" rule made real. It generalizes what was the obsidian greatsword's personal true
// edge to the class. The Daisho is exempt: artifacts keep their own identities.
bool itemGuardCrusher(const Item& it) {
    return itemTwoHanded(it) && !it.isArtifact;
}


// Boots of striding and the solid suspenders carry the load for you: their ATTR die (base) is
// subtracted from the player's total carried weight before it converts to a speed penalty
// (recomputePlayerSpeed). The suspenders pay for their relief with the cloak slot, and additionally
// hold up HALF the pack's weight (also in recomputePlayerSpeed).
bool itemLightensLoad(const Item& it) {
    std::string n = cleanName(it.name);
    return (it.type == Boots && n == "Boots of striding")
        || (it.type == Cloak && n == "Solid suspenders");
}

// The ring of vigor knits flesh between fights: while worn, the player regains 1 HP every
// (ATTR base) of their own actions, poison permitting (TurnHandler's upkeep applies it).
bool itemRegenerates(const Item& it) {
    return it.type == Ring && cleanName(it.name) == "Ring of vigor";
}

// Off-hand blockers (branch offhand_mechanics): the shields, by name. Their protection is
// an ACTION now ('s' braces until the player's next action) -- none of them carries passive
// DEF in the catalog anymore, and their block percentages below are their identities.
bool itemBlocks(const Item& it) {
    if(it.type != OffHand) return false;
    std::string n = cleanName(it.name);
    return n == "Buckler" || n == "Shield of the mind's eye" || n == "Kite shield"
        || n == "Tower shield" || n == "Dragonscale aegis" || n == "Mirrored greatshield"
        || n == "Turtonator's Hide" || n == "Captain America's Shield"; // b322: nee the Aegis
}

// True if this item's DODGE only applies while braced ('s'), not passively -- a blocking
// shield that carries positive evasion (the mind's eye's big die, the dragonscale's small
// one). Batch 54 straightened the mind's eye out (the wager read wrong three tunings
// running): braced, such a shield takes its NORMAL itemBlockPct cut on whatever lands, AND
// its dodge die joins the player's evasion roll on top -- if that roll triggers, the blow
// simply misses, no damage at all. Gated evasion never reads as a standing stat on
// equip/acquire deltas or worn totals; the brace message announces it. The Aegis is
// exempt: its dodge is Athena's passive enchantment.
bool itemEvasionGatedToBlock(const Item& it) {
    return itemBlocks(it) && it.evasion.avg() > 0
        && cleanName(it.name) != "Captain America's Shield"; // its dodge stays passive (b322)
}

// Batch 54: bracing takes a FACING, and the shield only answers what comes at the three
// tiles it is turned toward (attackerInBlockArc). The one true room-coverer left is the
// mirrored greatshield (a convex mirror shows your snarl to the whole hall). Batch 111
// (owner: "give tower shield one weak point directly at the player's back"): the tower
// takes a facing now and covers every bearing EXCEPT exactly behind it -- a door has hinges.
bool itemBlocksAllAround(const Item& it) {
    return cleanName(it.name) == "Mirrored greatshield";
}
bool itemBlockBackGap(const Item& it) {
    return cleanName(it.name) == "Tower shield";
}
// b532 (owner round-42): "make Captain America's shield block radius include the sides of the
// player (so only the back-facing three tiles are vulnerable)." attackerInBlockArc widens the
// covered arc from the front three (dot >= 1) to the front five (dot >= 0) for this shield.
bool itemBlockSideCover(const Item& it) {
    return cleanName(it.name) == "Captain America's Shield";
}
// b608 (owner round-48 #7): the buckler is a small shield -- it guards only the ONE tile directly
// in front (the braced bearing), not the front-three arc every larger board covers.
bool itemBlockFrontOnly(const Item& it) {
    return cleanName(it.name) == "Buckler";
}
// Planted shields (the big slabs): raising one roots you -- ANY step drops the stance.
// This used to ride itemBlocksAllAround; the tower keeps the trait despite its new facing.
bool itemPlanted(const Item& it) {
    std::string n = cleanName(it.name);
    return n == "Tower shield" || n == "Mirrored greatshield";
}

// Percent of an incoming hit a braced shield swallows. Ranged shots are blocked HARDER
// than melee everywhere -- a shield is at its best against what you can see coming from
// across the room. The ladder is the shields' whole identity now (riders in TurnHandler:
// dragonscale jaw-clamp, mirrored dazzle, Turtonator spikes, tower totality; b350 removed
// the Cap's-Shield/Aegis gaze-freeze -- its trick is the free-aimed throw now). The mind's eye sits at the buckler's rung: same modest cut, but braced it
// ALSO wagers its dodge die on top (itemEvasionGatedToBlock) -- read blows miss outright.
//   buckler = mind's eye 20/40 < Turtonator 35/55 < dragonscale = mirrored 40/60
//   < kite 45/60 (b233: the budget wall) < the Aegis 50/70 < tower 60/70 (the fortress,
//   no longer total -- and a 200g/rare find since b233, not an early-game pickup).
// Batch 79 (owner: "tower shield is an instant win button -- 360 total damage negation is
// way too strong"): the tower drops from 100/100 to 80/90 and gains a through-cap (below).
// b285 (owner: "shields all have quite high damage reduction... reduce that across the
// board" -- the round-14 tank runs cruised behind boards while every speed/evasion run
// died at d4-5): every tier drops ~10 points in BOTH columns. b319 (owner, after
// playtesting the b285 ladder: "decrease damage reduction of shields by around 10%
// across the board"): a SECOND flat -10 to both columns, same shape -- a braced board
// is a real cut, no longer a stance you live in.
int itemBlockPct(const Item& it, bool ranged) {
    std::string n = cleanName(it.name);
    if(n == "Buckler")                return ranged ? 40 : 20;
    if(n == "Shield of the mind's eye") return ranged ? 40 : 20;
    if(n == "Turtonator's Hide")        return ranged ? 55 : 35;
    if(n == "Dragonscale aegis")      return ranged ? 60 : 40;
    if(n == "Mirrored greatshield")   return ranged ? 60 : 40;
    if(n == "Kite shield")            return ranged ? 60 : 45; // b233: the budget wall now -- one rung down
    if(n == "Captain America's Shield") return ranged ? 90 : 80; // b322 (owner): vibranium is
                                                                 // PINNED at 80/90 -- the one
                                                                 // board exempt from the
                                                                 // b285/b319 ladder cuts
    // b770 (owner round-67 #16: "increase tower shield reduction to 70-80%"). Was 60/70. The
    // tower is one of only two boards still on PERCENTAGE (b529 kept the fortress and the
    // vibranium there because a wall that scales up to stop big hits IS the identity), so this
    // is the whole of its late-game claim -- and it pays for it with the planted stance, which
    // drops on any step (itemPlanted), and with the back gap.
    if(n == "Tower shield")           return ranged ? 80 : 70;
    return 0;
}

// b529 (owner round-42): "have the buckler be a flat -2 to -3 damage reduction rather than
// percent -- it gets no value in the early game that it's meant to be best in because
// percentage based damage reduction does practically nothing," extended to shields at large:
// "would it make shields more balanced to have their damage reduction be purely value based?"
// -- yes, with two exceptions kept on percentage where a WALL that scales up to stop big
// hits IS the identity: the tower fortress and Captain America's vibranium Shield. Every
// other board reduces a FLAT number of points per caught blow (great early when a monster's
// swing is 4-6, taper to a chip late) -- the small-board fantasy, and it always registers a
// cut where the old rounding-to-zero silently let small hits through.
bool itemBlockIsFlat(const Item& it) {
    if(!itemBlocks(it)) return false;
    std::string n = cleanName(it.name);
    return n != "Tower shield" && n != "Captain America's Shield";
}
// The flat cut, ranged blocked a touch harder than melee (a shield is at its best against
// what it can see coming across the room -- the percentage ladder's shape, in points now).
// Ladder: buckler = mind's eye 3/5 < Turtonator = kite 4/6 < dragonscale = mirrored 5/7.
// These are a starting tune -- the owner tests by log and turns the dials from here.
// b728 (owner round-63 #5): "decrease kite shield blocked damage to be only 1 above buckler on
// min and max -- its buff is mostly covering all tiles around the player's front rather than
// just one." MEASURED AND ALREADY TRUE: the buckler cuts 3 melee / 5 ranged, the kite 4 / 6 --
// exactly one point above on both, and the sidebar prints them as "-3/-5" and "-4/-6". The rung
// gap is deliberate and it is the whole gap: the kite's real advantage is COVERAGE (front ARC
// vs the buckler's single braced tile, b608) plus the -4 idle dodge it pays for the bulk. Left
// as-is, and stated here so a later tune to either rung cannot silently break the relationship.
int itemBlockFlat(const Item& it, bool ranged) {
    std::string n = cleanName(it.name);
    if(n == "Buckler")                return ranged ? 5 : 3;
    if(n == "Shield of the mind's eye") return ranged ? 5 : 3;
    if(n == "Turtonator's Hide")        return ranged ? 6 : 4;
    if(n == "Kite shield")            return ranged ? 6 : 4; // b728: buckler + 1 on BOTH, by rule
    if(n == "Dragonscale aegis")      return ranged ? 7 : 5;
    if(n == "Mirrored greatshield")   return ranged ? 7 : 5;
    return 0; // the two percentage walls (tower / Captain America's) cut no flat points
}

// b529: the single chokepoint every per-hit block site now routes through, so the flat-vs-
// percentage split and the min-1-through floor live in exactly one place. b74's through-cap
// still caps how much a PERCENTAGE wall lets past (bossExempt skips it -- a titan/boss blow
// overwhelms any frame). A caught blow is never negated to 0: a monster's hit always lands at
// least 1 (owner b529: "monster damage should be driven down to 1 by defense/shields").
int shieldBlockCut(const Item& it, int damage, bool ranged, bool bossExempt) {
    if(damage <= 0 || !itemBlocks(it)) return 0;
    int cut;
    if(itemBlockIsFlat(it)) {
        cut = itemBlockFlat(it, ranged);
    } else {
        cut = damage * itemBlockPct(it, ranged) / 100;
        if(!bossExempt && cut > 0 && damage - cut > itemBlockThroughCap(it)) {
            cut = damage - itemBlockThroughCap(it);
        }
    }
    if(cut > damage - 1) cut = damage - 1; // leave at least 1 through -- never a clean 0
    if(cut < 0) cut = 0;
    return cut;
}

// Batch 74 (owner: "shield damage mitigation appears to be capped where enemies do at
// least ~6 damage -- remove this floor"): the percentage cut alone scales the THROUGH
// damage with the hit, so against the monsters that matter a caught blow still landed
// 5-8 every time (72 logged blocks: buckler-class cuts left a near-constant 5-8 vs every
// heavy hitter). Now a shield is also a slab of material: a blow it CATCHES cannot drive
// more than this many points through it, however hard it was swung. Small hits still
// resolve by the percentage; big hits meet the boards. Ladder mirrors itemBlockPct --
// the tower's 100% cut makes its 0 academic. The boss is exempt at the call sites (its
// blows overwhelm any frame), so the archetype problem from known-issue #1 doesn't tilt.
int itemBlockThroughCap(const Item& it) {
    std::string n = cleanName(it.name);
    if(n == "Buckler")                return 5;
    if(n == "Shield of the mind's eye") return 5;
    if(n == "Turtonator's Hide")        return 4;
    if(n == "Dragonscale aegis")      return 4;
    if(n == "Mirrored greatshield")   return 4;
    if(n == "Kite shield")            return 4; // b233: budget tier lets a touch more through
    if(n == "Captain America's Shield") return 2; // b322: nee the Aegis
    if(n == "Tower shield")           return 4; // batch 79: was 0 (total). A big blow now
                                                  // drives ~4 through the planted door.
    return 1000000; // not a blocker: no cap (itemBlockPct 0 means no cut happens anyway)
}

// Three-way speed routing, batch 68: ONE die, ONE pace. The old multi-category routes
// (rings/amulets fed all three, gloves/helmets fed both arms) silently multiplied every
// die authored under single-speed math -- a ring of speed's +6 became +18 of effective
// stats, the duelist's gauntlets doubled to +8, and the iron gauntlets' -1 punished both
// arms (owner playtest, all three called out). Now every slot feeds exactly one speed:
// trinkets and everything WORN on the body move the FEET (the ring of speed's own tag
// line is "move faster"); what the HANDS and HEAD carry paces the sword arm's exchanges;
// and the DRAW is the bow's own die alone (mirroring the batch-61 accuracy split -- the
// bow's stats feed shots, full stop). The by-name exceptions: Sonic's Blue High-Tops (their pin
// sets all three anyway); the JADE PENDANT (b75 -- its swiftness steadies the DRAW, not the
// feet); and (batch 78, owner) the multi-pace trinkets that carry a SECOND per-pace bonus in
// their SPECIAL die and split it in recomputePlayerSpeed -- the RING OF SPEED (feet + both
// arms), the CLOAK OF LEVITATION (both arms, no feet), and the HEART OF THE OCEAN (all three
// alike). The Aegis USED to route to the feet; b78 stripped its speed die outright.
bool speedBoostsMove(const Item& it) {
    if(cleanName(it.name) == "Sonic's Blue High-Tops") return true; // pins all three anyway
    if(cleanName(it.name) == "Jade pendant") return false; // batch 75: the jade routes to the DRAW
    // Batch 78: the Cloak of Levitation's speed no longer touches the feet -- its SPEED die
    // feeds the MELEE arm and its SPECIAL the DRAW arm (recomputePlayerSpeed's by-name block).
    if(cleanName(it.name) == "The Cloak of Levitation") return false;
    // b478 (owner round-36): the Heart no longer touches the feet -- its SPEED feeds the melee arm
    // and its SPECIAL the draw arm (recomputePlayerSpeed's by-name block), like the Cloak.
    if(cleanName(it.name) == "The Heart of the Ocean") return false;
    // Batch 288 (owner): the assassin's hood is the one HELMET whose speed rides the feet --
    // an assassin's edge is footwork, not a faster swing (speedBoostsAttack excludes it below).
    if(cleanName(it.name) == "Assassin's hood") return true;
    if(cleanName(it.name) == "Solid suspenders") { return false; } // b559: its SPEED feeds the melee arm (below)
    if(cleanName(it.name) == "Elven cloak") { return false; } // b562 (#22): elven grace feeds the ARMS, not the feet
    return it.type == Ring || it.type == Amulet
        || it.type == Boots || it.type == Cloak || it.type == Armor || it.type == Light;
}
// The Aegis carried a +4 die authored pre-split as whole-body divine swiftness; routed
// through the generic OffHand->attack rule it read as a shield quickening the sword arm
// (owner: "why does the aegis boost attack speed?"). No reason -- so it doesn't: the
// blessing now speeds the bearer's feet, where a dinner-plate-light shield's grace belongs.
bool speedBoostsAttack(const Item& it) {
    if(cleanName(it.name) == "Sonic's Blue High-Tops") return true;
    // b478 (owner round-36): the Heart's arm speeds are applied by-name in recomputePlayerSpeed
    // (SPEED -> melee arm, SPECIAL -> draw arm), so the generic routing must NOT also add them.
    if(cleanName(it.name) == "The Heart of the Ocean") return false;
    // Batch 288 (owner): the assassin's hood's speed feeds the FEET, not the arm (above).
    if(cleanName(it.name) == "Assassin's hood") return false;
    if(cleanName(it.name) == "Solid suspenders") { return true; } // b559: the suspenders leave the arms quick (+2-4)
    if(cleanName(it.name) == "Elven cloak") { return true; } // b562 (#22): elven grace quickens the MELEE arm
    return it.type == Weapon || it.type == OffHand
        || it.type == Gloves || it.type == Helmet;
}
bool speedBoostsRangedAtk(const Item& it) {
    if(cleanName(it.name) == "Sonic's Blue High-Tops") return true;
    if(cleanName(it.name) == "Jade pendant") return true; // batch 75: the jade steadies the DRAW
    if(cleanName(it.name) == "The Heart of the Ocean") return false; // b478: applied by-name (draw arm = SPECIAL)
    if(cleanName(it.name) == "Elven cloak") return true; // b562 (#22): elven grace steadies the DRAW too
    return it.type == Ranged;
}

// Damage multiplier per ammo type, as a percent (100 = x1.00). Heavy bolts hit
// hardest, sling stones least; standard arrows are the baseline. The specials (batch 60)
// pay for their effect in raw hit: the hammerhead barely bruises, the lantern arrow is
// mostly glass and oil; barbed/fire shafts hit true and let the tick do the extra work.
int ammoMultiplier(int ammoType) {
    switch(ammoType) {
        case AMMO_BOLT:    return 150;
        case AMMO_STONE:   return 70;  // RETIRED slot (b245) -- kept for save layout, unreachable in play
        case AMMO_KNIFE:   return 150; // RETIRED slot (b784) -- kept for save layout, unreachable in play
        case AMMO_BARBED:  return 100;
        case AMMO_FIRE:    return 100;
        case AMMO_HAMMER:  return 35;  // batch 88 (owner): blunt control shot -- big knockback, weak hit
        case AMMO_LANTERN: return 80;
        case AMMO_LEECH:   return 90;  // batch 101: the drink is paid for in a softer hit
        case AMMO_HARPOON: return 70;  // batch 138: the winch shaft hits soft -- the haul is the point
        case AMMO_ARROW:
        default:           return 100;
    }
}

std::string ammoName(int ammoType) {
    switch(ammoType) {
        case AMMO_BOLT:    return "bolts";
        case AMMO_STONE:   return "sling stones"; // RETIRED slot (b245) -- kept for save layout
        case AMMO_KNIFE:   return "throwing knives"; // RETIRED slot (b784) -- kept for save layout
        case AMMO_BARBED:  return "barbed arrows";
        case AMMO_FIRE:    return "fire arrows";
        case AMMO_HAMMER:  return "hammerhead arrows"; // b784 (owner round-75): stones -> arrows;
                                                      // it always fed any bow, the old name lied
        case AMMO_LANTERN: return "lantern arrows";
        case AMMO_LEECH:   return "leechwood arrows";
        case AMMO_HARPOON: return "harpoon arrows";
        case AMMO_ARROW:
        default:           return "arrows";
    }
}

// b697 (owner round-58 #1): what a shot DOES, in the shop's own voice -- the confirmation page
// an ammo purchase now gets needs the same flavor a piece of gear gets from its catalog entry,
// and ammunition has no catalog entry to read one out of. One paragraph per type, authored to
// the ~70-column wrap the shop page uses. Kept beside ammoName/ammoMultiplier so a new shot
// type has to walk past its own description on the way in.
std::string ammoDescription(int ammoType) {
    switch(ammoType) {
        case AMMO_BOLT:
            return "Short, heavy, and driven by a crossbow's stored force rather than an arm. "
                   "The head hits half again as hard as an arrow and cares nothing for what it "
                   "punches through.";
        case AMMO_BARBED:
            return "Every head is a nest of rearward hooks. It goes in cleanly and does not come "
                   "out, and what drags a shaft through the dirt behind it does not move like it "
                   "used to. The hobble stacks with every shaft you land.";
        case AMMO_FIRE:
            return "Pitch-soaked tow wound behind the head, lit as it leaves the string. The hit "
                   "itself is ordinary; what matters is that the mark is on fire afterward, and "
                   "fire does not care how thick the armor is.";
        case AMMO_HAMMER:
            return "A blunt river stone lashed to the shaft in place of a point. It barely breaks "
                   "the skin -- it is not meant to. It is meant to pick something up and put it "
                   "down several paces away, badly rattled.";
        case AMMO_LANTERN:
            return "A thin glass bulb of oil around a smouldering wick. It bursts where it lands "
                   "and leaves a pool of burning light on the floor, which keeps shining long "
                   "after whatever you aimed at has moved.";
        case AMMO_LEECH:
            return "Cut from living leechwood, still faintly warm. The shaft drinks what it opens "
                   "and sends a share of it back down the string to you. A softer hit, paid for "
                   "in the one currency this place never restocks.";
        case AMMO_HARPOON:
            return "A barbed hook on a wound cable, with the winch built into the nock. It hits "
                   "soft, and then it HAULS -- whatever it catches comes to you off balance "
                   "instead of choosing its own ground.";
        case AMMO_ARROW:
        default:
            return "Straight shafts, true heads, sound fletching. Nothing clever: they go where "
                   "the bow points and they are always in stock.";
    }
}

// Classifies an AMMUNITION item into an AMMO_* index by its name (arrows are the
// default, so anything unrecognized still works as basic ammo). The special checks
// run before the generic substrings ("hammerhead arrows" must classify by its head,
// not fall through to the plain-arrow default).
int ammoTypeOf(const Item& it) {
    std::string n = cleanName(it.name);
    if(n.find("barbed") != std::string::npos) return AMMO_BARBED;
    if(n.find("harpoon") != std::string::npos) return AMMO_HARPOON;
    if(n.find("leechwood") != std::string::npos) return AMMO_LEECH;
    if(n.find("fire") != std::string::npos) return AMMO_FIRE;
    if(n.find("hammerhead") != std::string::npos) return AMMO_HAMMER;
    if(n.find("lantern") != std::string::npos) return AMMO_LANTERN;
    if(n.find("bolt") != std::string::npos) return AMMO_BOLT;
    if(n.find("stone") != std::string::npos) return AMMO_STONE;
    return AMMO_ARROW;
}

// Which ammunition a ranged weapon can loose (batch 60). b784: with the bandolier and its
// knives removed entirely (owner round-75), every launcher takes everything except the two
// retired slots (stones b245, knives b784). The Infinity bow conjures its own shots and
// never consults this.
bool ammoFitsWeapon(const Item& ranged, int ammoType) {
    (void) ranged;
    return ammoType != AMMO_KNIFE;
}

int typeToEqSlot(ItemType type) {
    switch(type) {
        case Weapon:
            return 0;
        case OffHand:
            return 1;
        case Ranged:
            return 2;
        case Armor:
            return 3;
        case Helmet:
            return 4;
        case Cloak:
            return 5;
        case Gloves:
            return 6;
        case Boots:
            return 7;
        case Amulet:
            return 8;
        case Light:
            // Batch 55 (reworking 54's off-hand fold): a light hangs from the BELT, at FULL
            // radius -- carrying light never costs the off-hand. b748 (owner round-65) made
            // that the ONLY place a light goes: the off-hand alternative, its dormant
            // HIT/DODGE lines and its 's' trick are all retired, and each light carries a
            // standing identity instead. The stat aggregators still skip BELT_SLOT, which is
            // now merely true rather than a rule with an exception.
            return BELT_SLOT;
        case Ring:
            return 10; // and 11
    }
    return -1;
}

// Inverse of typeToEqSlot: maps a slot index to its body-part label. Slots 10
// and 11 are the two ring slots.
std::string eqSlotToString(int slot) {
    switch(slot) {
        case 0:  return "Weapon";
        case 1:  return "Off-hand";
        case 2:  return "Ranged";
        case 3:  return "Armor";
        case 4:  return "Helmet";
        case 5:  return "Cloak";
        case 6:  return "Gloves";
        case 7:  return "Boots";
        case 8:  return "Amulet";
        case 9:  return "Belt";    // a belt-hung light (batch 55): full radius, stats dormant
        case 10: return "Ring";
        case 11: return "Ring";
        case 12: return "Ring";
        case 13: return "Ring";
    }
    return "?";
}

std::string typeToString(ItemType type) {
    switch(type) {
        case Weapon:
            return "weapon";
        case TwoHanded:
            return "two-handed weapon";
        case OffHand:
            return "off hand weapon";
        case Ranged:
            return "ranged";
        case Armor:
            return "armor";
        case Helmet:
            return "helmet";
        case Cloak:
            return "cloak";
        case Gloves:
            return "gloves";
        case Boots:
            return "boots";
        case Ring:
            return "ring";
        case Amulet:
            return "amulet";
        case Light:
            return "light source";
        case Scroll:
            return "scroll";
        //Book, Flask, Gold, Ammo,  Food, Wand, Container
        case Book:
            return "book";
        case Flask:
            return "flask";
        case Gold:
            return "gold";
        case Ammo:
            return "ammunition";
        case Food:
            return "food";
        case Wand:
            return "Wand";
        case Container:
            return "Container";
    }
    return "ERROR: SOMETHING REALLY WEIRD HAPPENED IF THIS PRINT RUNS";
}