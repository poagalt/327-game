#ifndef GAMECONSTANTS_H
#define GAMECONSTANTS_H

// ncurses message area (the rows below the map).
// b775 (owner, screenshot: "'item obtained' butts up into the playing screen"): these used to
// be ROWS and ROWS+1 -- i.e. the status line sat on the very next row after the map's bottom
// border, with nothing between them, so a pickup line read as part of the frame rather than as
// the game talking to you. One blank row now separates the board from the text. Everything
// that paints down here goes through these two names (and MESSAGE_ROW + 1 / + 2 for the
// multi-line prompts), so the gap costs one constant, not a sweep.
#define MESSAGE_ROW 31
#define STATUS_ROW 32

// PC carry/equipment capacity. The pack IS each cleared floor's total yield, so its size is a
// real strategic constraint. It now STARTS small (INVENTORY_START) and grows via a shop upgrade
// up to INVENTORY_CAP; the raw arrays are sized to the cap, live capacity is PC::maxInventory.
#define INVENTORY_CAP 10   // physical array size + hard upper bound on pack slots
#define INVENTORY_START 5  // starting pack slots (buy '+1 pack slot' in the shop to grow these)
// b784: the SEEN ledger's physical size (PC::tplSeen -- one byte per catalog template, keyed by
// errorCheck position). The catalog holds 137 templates today; the headroom means adding items
// never forces a save break on its own. Sized in the save format ('J'/v68) -- changing it IS one.
#define TPL_SEEN_MAX 200
#define CLOTH_FOOD_MAX 10  // batch 131: Kirby's Tablecloth food bank -- edibles it holds "for safekeeping" ('a'; 0-9 picker)
// Equipment has FOUR ring slots, not two: the normal game uses the first two (RING_SLOT_A/B),
// and equipping the One Ring fills all four with a locked Nazgul loadout (see TurnHandler).
#define EQUIP_SLOTS 14
#define WEAPON_SLOT 0  // equipment slot holding the melee weapon
#define OFFHAND_SLOT 1 // equipment slot holding the off-hand weapon
#define RANGED_SLOT 2  // equipment slot holding the ranged weapon
#define RING_SLOT_A 10 // rings occupy adjacent equipment slots (10..13)
#define RING_SLOT_B 11
#define RING_SLOT_C 12 // unlocked/used by the One Ring's four-ring curse
#define RING_SLOT_FIRST 10
#define RING_SLOT_LAST 13

// ammunition: shots the player starts with; artifact bows never consume ammo.
// Ammo comes in distinct types, each with its own damage multiplier (see
// ammoMultiplier in Items.cpp). The player loads one active type at a time.
#define STARTING_AMMO 0
// Ammo types. 0-1 are the mundane pair (dungeon-floor loot). 4-7 are Henrick's SPECIAL arrows
// (batch 60): they never spawn on the floor -- the AMMO shelf sells them, one variety
// unlocking per layer cleared past depth 3, mild to wild: barbed, fire, hammerhead,
// lantern. Ammo carries the EFFECT; the bow carries range and draw.
#define AMMO_TYPE_COUNT 10
#define AMMO_ARROW 0
#define AMMO_BOLT 1
#define AMMO_STONE 2    // RETIRED slot (b245): the sling and its stone pouch left the catalog
                        // long ago -- nothing spawns, sells, or fires stones. The slot number
                        // is kept ONLY so PC::ammoByType[]'s save layout doesn't shift (vZ).
#define AMMO_KNIFE 3    // RETIRED slot (b784, owner round-75: "remove knives and the bandolier
                        // entirely") -- the bandolier, the brace, the ground knife, the bare-hand
                        // throw, and Henrick's loose-knife buyback are all gone. The slot number
                        // is kept for the same layout reason as AMMO_STONE.
#define AMMO_BARBED 4   // hobbles the mark BARBED_SLOW_FLAT/hit (batch 61; flat since b420)
#define AMMO_FIRE 5     // sets the mark alight (the batch-55 burn tick)
#define AMMO_HAMMER 6   // blunt head: weak hit, knocks the mark back HAMMER_KNOCKBACK tiles
#define AMMO_LANTERN 7  // bursts into a small GROUND LIGHT where the mark stands
#define AMMO_LEECH 8    // batch 101: leechwood -- the living shaft drinks; the shooter heals
                        // LEECH_ARROW_HEAL_PCT% of the damage dealt (the sustain special)
#define AMMO_HARPOON 9  // batch 138: the winch shaft -- soft hit (0.7x), hauls the struck mark
                        // toward the shooter (the retired harpoon gun's effect, now on a shaft)

// Batch 225 (owner: "animate arrows path for all range weapons, like the glaive lord
// animation"): per-cell dwell of the flying shaft as it traces its lane to the mark.
#define RANGED_SHOT_ANIM_MS 28 // b237 (owner): 22 -> 34, the flight reads better a touch
                               // slower; b359 (owner): "slightly faster" -> 28, splitting it

// economy / shopkeeper
#define STARTING_GOLD 0
// Kill bounty prices the EFFORT a kill takes: effort = sqrt(natural HP x natural mean
// damage), computed at spawn (Monster::worth) before the depth ramp inflates either input.
// Damage alone printed money for the one-shot glass cannons (shadow assassin, razorfiend:
// all edge, no armor, max pay for one ranged shot); the HP blend pays sponges for the time
// they cost and pays fragile skirmishers less. bounty = BASE + min(worth, EFFORT_CAP) + rand.
#define GOLD_KILL_BASE 4        // flat gold floor for any kill (6->4: two winning runs banked ~3.6k gold; kills were ~60% of it)
#define GOLD_KILL_EFFORT_CAP 22 // cap on the effort counted (guardians/boss/sponges all peg it)
                                // (batch 67, owner: 30 -> 22. Log runs banked 3.2-5.1k/run and
                                // deep kills ALL pegged the cap -- avg bounty 20.6-22; this
                                // trims the deep-floor half of the surplus by ~500g/run)
#define GOLD_KILL_SPREAD 4    // random 0..this added on top for variety (6->4, same income trim)
#define PACK_GOLD_DIVISOR 4   // swarm (PACK) kills pay 1/this of the normal bounty -- a swarm's
                              // worth of tiny bodies shouldn't out-earn one real monster
#define GOLD_PILE_COUNT 4 // '$' piles scattered per dungeon level (trimmed 6->4)
#define GOLD_PILE_TYPE '$'
#define SHOPKEEPER_SYMBOL 'S'
#define SELL_DIVISOR 5         // sell price = itemValue / SELL_DIVISOR (raised to 5: selling surplus loot is now minor income, not a fountain)
#define SHOP_SELL_PCT 35       // ...but never below this % of the item's BUY price (floor on sale
                               // value). Batch 67 (owner): 50 -> 35. The 50% floor on the deep
                               // floors' fewer-better gear had quietly out-earned the divisor
                               // (sold loot hit 30-45% of run income, ~equal to bounties in one
                               // log) -- vendoring is minor income again, still no scam at 1/3.
#define SHOP_ITEM_SLOTS 5      // max items the shop can stock (batch 190, owner: was 9 -- the
                               // shop stays; a SHORT shelf keeps it a nudge on loadout RNG, not
                               // the loadout's source. Buy keys '1'..'9' still cover it.)
#define SHOP_ITEM_SLOTS_BASE 3 // stock with no layers cleared (grows toward SHOP_ITEM_SLOTS deeper)
#define SHOP_DEEP_MIN_SLOTS 5  // batch 176: past DEEP_ITEM_LEVEL the gear shelf thins one slot
                               // per layer down to this floor -- nobody restocks down here
                               // (b190's flat 5-slot cap makes this taper a no-op; kept in case
                               // the cap ever rises again)
// Batch 190 (owner, with the henrick_upgrade_only verdict -- Henrick KEEPS selling gear): on
// the layers where the mid-game wall bit (chip-out deaths d4-d7 in rounds 7-8), half of all
// restocks carry a healing draught. It takes a gear slot, so consumable survivability -- not
// more shelf power -- is what deep shops add; the big finds stay the dungeon's.
// b779 (owner: "too hard -- see logs"): 6 -> 5. The 7/30 runs put the chip-out deaths at
// d4-d5 (one fresh run entered d5 at 35/100 and died at 3 HP two turns after the prize),
// so a guarantee that starts at the d6 shop opens BEHIND the wall it exists for. The d5
// shop is the one a wounded mid-game player limps into; it now rolls the heal too.
#define SHOP_HEAL_MIN_LAYER 5   // first stocked-for layer with the guarantee roll...
#define SHOP_HEAL_MAX_LAYER 8   // ...and the last (d9 is the boss's floor)
#define SHOP_HEAL_STOCK_PCT 50  // chance per restock that the healing slot appears
#define SHOP_POWER_PER_LAYER 8 // shop item-power floor/ceiling rise this much per layer (raised 6->8: exotic gear deep)
#define SHOP_POWER_FLOOR_MAX 40
// b745 (round 64) -- THE POWER FLOOR WAS A *WEAPON* FLOOR APPLIED TO EVERY SLOT.
// itemPower weights damage heavily, so the reachable power ceiling differs by slot: measured over
// the non-artifact, non-prize catalog it is 64 for weapons and 12 for rings. SHOP_POWER_FLOOR_MAX
// is 40, so from the layer the floor maxes out (shelf d6 on) SIX WHOLE SLOTS -- armor, amulet,
// helmet, boots, ring, gloves -- held ZERO templates that could clear it, and reached the shelf
// only by leaking through the under-tier ramp above, itself capped at SHOP_UNDERTIER_MAX_SLOTS 1.
// Probing the real gates showed the in-band pool was ONE template at shelf d6 (a heavy crossbow)
// and EIGHT at d7-9, four of them weapons -- which is exactly the list of items measured on
// 72-99% of shelves across 400 runs. The shelf was not repeating itself because its draw had no
// memory; it was repeating itself because there was almost nothing it was allowed to sell.
//
// The floor is now scaled into the item's OWN slot: floor * slotTop(type) / catalogTop, where both
// tops are measured from errorCheck at run start over the stockable set (non-artifact, non-prize --
// counting a prize ring's power would lift the ring floor above every ordinary ring and re-close
// the slot). Measuring rather than tabulating is deliberate: b721's lesson is that a written-out
// list goes stale, and this one would go stale the first time anyone adds an item.
#define SHOP_SLOT_FLOOR_MIN_TOP 8 // slots whose stockable top is under this take floor 0 (light/food/ammo:
                                  // utility, priced by quota elsewhere -- a fraction of 1 is noise)
// ...and a floor is only as good as the pool it leaves. If the band holds fewer than this many
// templates the floor STEPS DOWN until it does: the guarantee b736 discovered the need for
// ("a deep shelf's power floor leaves 3 eligible templates, so RRTY cannot matter there") as an
// enforced invariant instead of a footnote. 12 is ~2x the deepest target so no slot is forced.
#define SHOP_MIN_BAND_POOL 12
#define SHOP_BAND_RELAX_STEP 4 // power the floor drops per relax pass while the pool is too thin
// b745 -- THE WEIGHT TERMS. pickStock is an explicit weighted draw now, not rejection sampling,
// so these are true multipliers rather than per-roll skip chances (the old SHOP_UNDERTIER_* ramp
// and the flat 85% over-ceiling skip are RETIRED by the rewrite: a skip chance cannot bound
// anything once the sampler is allowed to retry, which is why RRTY never behaved).
#define SHOP_FIT_IN 100        // tierFit for an item sitting inside the layer's band (the unit)
#define SHOP_FIT_OVER 12       // ...too strong for the tier (replaces the old 85% skip)
#define SHOP_FIT_UNDER_MIN 2   // ...floor under the squared under-band taper, so depth-1 trash on a
                               // deep shelf is a rarity, never an impossibility
#define SHOP_FIT_TOP 400       // b760: tierFit AT the layer's ceiling. In band is a ramp from
                               // SHOP_FIT_IN (at the floor) to this (at the ceiling), so the shelf
                               // prefers the best thing a layer may sell IN EACH SLOT. Under b745
                               // the whole band scored SHOP_FIT_IN flat and the pick fell through
                               // to rarity, which is highest on the weakest template in the slot.
#define SHOP_FIT_UTILITY 250   // b760: where food/ammo/light/flasks sit on that ramp. They have no
                               // meaningful itemPower, so they are scored at the band's MIDPOINT --
                               // without this the gear ramp alone would have quietly re-created the
                               // pre-b745 shelf that carried food on 0.32 shelves per run.
#define SHOP_HEADLINE_BAR_PCT 60 // b760: a ware this far up the layer's band already counts as the
                                 // shelf's headline, so the sticky pass carrying one over does not
                                 // earn the shelf a second.
// The per-run stock DISPOSITION -- this run's Henrick. A share of the catalog he simply has none
// of, which is what makes two runs' shelves different SETS instead of different orderings of one
// set. Percentages must sum to <= 100; the remainder is PLENTY.
#define SHOP_DISPO_NONE_PCT 34   // ...unstocked for the whole run
#define SHOP_DISPO_SCARCE_PCT 26
#define SHOP_DISPO_NORMAL_PCT 26
#define SHOP_DISPO_SCARCE 40   // weight multipliers, against SHOP_DISPO_NORMAL as the unit
#define SHOP_DISPO_NORMAL 100
#define SHOP_DISPO_PLENTY 220
#define SHOP_DISPO_RELAX_MARGIN 6 // if the dispositions leave fewer than (needed + this) candidates,
                                  // drop the term for that shelf rather than under-stock it
// b746 (round 64) -- the four new mechanic items. Each fills a measured hole in a slot's deep
// power band (the weapon band held ONE template at shelf-d6, the amulet, ring and cloak bands one
// each) and each is built on state the save already carries, so none of them costs a save break.
#define MOONSTEEL_DARK_ACC 14   // the moonsteel longsword aims this much better carrying NO light
                                // (off hand and belt both empty of a Light). Melee only -- the one
                                // item that pays the player for going unlit.
#define BLOODLETTER_HP_COST 3   // HP the bloodletter's ring takes per melee blow (never below 1 HP)
#define BLOODLETTER_DMG_PCT 30  // ...and what it pays back on that blow
#define PENDULUM_WEIGHT_PCT 22  // the pendulum charm's EVEN beat: the blow lands this much heavier
#define PENDULUM_TEMPO_PCT 25   // ...and its ODD beat costs this much less time
#define SHOP_WINDOW_GRACE 1  // b745: layers past an item's itemMaxDepth that Henrick may still be
                             // holding it. His stock is what he found on the way down, so one layer
                             // of slack is in character; the shelf used to have INFINITE slack
                             // because it never checked the window's upper end at all.
#define SHOP_UTILITY_MAX_SLOTS 1 // food/ammo/light/flask wares one shelf may hold. They are exempt
                                 // from the power band (all sit at power ~1), so a COUNT is what
                                 // bounds them -- a steak on the counter, never a pantry.
#define SHOP_SLOT_SPREAD_PCT 22 // after a slot is stocked, every other candidate in that SAME equip
                                // slot keeps only this % of its weight -- stops a four-weapon shelf
#define SHOP_REPEAT_DECAY_PER 3 // every this many copies of a template already generated this run
                                // divides its shelf weight once more (mild; genCount is serialized)
#define SHOP_ROTATE_PER_LAYER 2 // wares deliberately retired per layer clear, so the shelf keeps
                                // moving even when the player buys nothing (the rest CARRIES OVER --
                                // declining an offer now costs something, where the old full re-roll
                                // made it free)
// Under-tier skip RAMP (batch 135, owner: depth-1 trash -- fingerless gloves, leather gauntlets
// -- was taking shop slots at floor 5). The old flat 70% skip let ~30% of any under-tier basic
// through EVERY layer, so 7 slots stocked ~2 junk items deep. The skip now scales with how far
// below the layer's power floor an item sits: a marginally-under basic still shows sometimes,
// but true depth-1 junk (a big power gap) is suppressed to a sliver -- an occasional cheap basic
// at depths 4-6 is fine, a shop half-full of them is not.
#define SHOP_UNDERTIER_SKIP_BASE 70 // skip chance at the power floor (unchanged from the old flat gate)
#define SHOP_UNDERTIER_SKIP_PER 2   // +this% skip per point of power BELOW the floor
#define SHOP_UNDERTIER_SKIP_MAX 94  // ...ramped skip alone hits diminishing returns (harder per-roll skip
                                    // just makes the fill loop roll MORE times), so it's paired with a CAP:
#define SHOP_UNDERTIER_HARD_GAP 16  // an item this far below the floor is "stale" (depth-1 trash, deep down)
#define SHOP_UNDERTIER_MAX_SLOTS 1  // ...and at most THIS many stale items may share one shop (1 occasional,
                                    // never a clog -- matches the owner's "1 at depths 4-6 is fine" spec)
// Shop stock is tuned to the NEXT dungeon layer's tier (see pickStock): items must clear that
// layer's rarity gate and fall under a power CEILING that rises with depth, so the wares stay
// tier-appropriate and affordable rather than dangling unbuyable endgame gear early on.
#define SHOP_POWER_CEIL_BASE 24 // item-power ceiling at layer 0 (raised 18->24; rises SHOP_POWER_PER_LAYER per next-layer)
// Affordability gate: the power ceiling bounds how STRONG the wares are, but not their PRICE,
// so build-defining bargains (a ring of damage val676, a jade pendant val351) were dangling in
// front of a player who'd just cleared level 2 with no hope of buying them. The shop now also
// skips any item whose price exceeds a budget that grows with layers cleared, so the stock
// stays within reach of what the player has plausibly banked. (Rings/amulets stay primarily
// dungeon loot; artifacts are never sold at all -- their guardians are the only source.)
#define SHOP_PRICE_CEIL_BASE 80      // gold price ceiling on shop wares at layer 0
#define SHOP_PRICE_CEIL_PER_LAYER 130 // ceiling rises this much per dungeon layer cleared (raised 90->130: pricier exotic stock deep)
#define SHOP_MIN_PRICE 10            // floor price so 0-value items (food) still cost something
// Batch 235 (owner): from this layer on, a stock may carry ONE prize-band offering -- a
// single late-game splurge for a full purse (b221 keeps every earlier shop prize-free,
// and the offering bypasses the frozen deep power ceiling but not the price ceiling).
#define SHOP_PRIZE_MIN_LAYER 7
// b513 (owner round-40: "prize items in the shop are basically guaranteed from floor 6 on"):
// the fill loop tries up to 6000 candidate draws per stock refresh, so even a single-digit
// per-draw rarity chance was landing a prize almost every time. Roll ONCE per refresh whether
// the prize slot is even open this cycle -- a genuine splurge, not a standing shelf feature.
#define SHOP_PRIZE_APPEAR_PCT 30
// First-shop affordability: with 0-2 layers cleared the player has banked ~100g, but the stock
// roll could land entirely in the 150-180g band (seen in the 2026-07 playtests). Guarantee a
// couple of wares a fresh delver can actually buy.
#define SHOP_CHEAP_SLOTS 2      // this many stock slots are forced to cheap items early on
#define SHOP_CHEAP_PRICE 80     // "cheap" = costs at most this
#define SHOP_CHEAP_MAX_LAYERS 2 // the guarantee applies through this many layers cleared
// The HP/ammo/smith upgrades scale LINEARLY (base + step*timesBought) rather than doubling, so
// they stay worth buying into the mid-late game instead of being a one-off early buff (the
// doubling curve priced the 3rd+ purchase out of reach fast). The PACK-slot upgrade is the lone
// exception -- it doubles (upgradeCost) so extra carry space stays a costly luxury.
#define SHOP_HP_COST 35              // base cost of the first +SHOP_HP_BONUS max-HP upgrade (batch
                                     // 77: 50 -> 35 -- the maxHP ladder stalled at 0.86 buys/run
                                     // in the b72-76 logs, deaths clustering at d3 with 100-150 HP)
#define SHOP_HP_COST_STEP 40         // linear price step per HP upgrade bought (batch 77: 50 -> 40,
                                     // so the ladder is 35/75/115/155/195 -- two rungs to 200 HP
                                     // for 110g, affordable off early-floor gold)
#define SHOP_HP_BONUS 50             // 20 -> 50: at 20 the doubling cost outran the benefit fast
#define SHOP_VISION_COST 60       // base upgrade cost: +1 vision radius (doubles per purchase)
#define SHOP_UPGRADE_MAX_SHIFT 16 // clamp the doubling exponent so prices can't overflow
#define SHOP_PACK_COST 100        // base cost of the first +1 pack-slot upgrade
#define SHOP_PACK_STEP 50         // linear price step per pack slot bought (100,150,200,...)
// Ammunition is rationed to keep ranged play in check. Early on the shop only sells
// arrows; bolts (the heavy-hitting ammo) unlock once the player has cleared the
// BOLT_UNLOCK_LAYER-th dungeon level. Both are FLAT-priced (batch 61, owner spec).
#define SHOP_ARROW_QTY 10
#define SHOP_ARROW_COST 75  // batch 60 (owner): FLAT price, no ramp...
#define SHOP_ARROW_MAX_BUYS 2 // ...but at most this many bundles per layer clear
                              // (Dungeon::arrowBuysLeft, reset when the stock restocks)
#define SHOP_BOLT_QTY 5
#define SHOP_BOLT_COST 100 // batch 61 (owner): flat 100 for 5, unchanging
#define SHOP_BOLT_MAX_BUYS 2 // batch 94 (owner): bolts now RATION like arrows -- at most this many
                             // per layer clear (Dungeon::boltBuysLeft, reset when the stock restocks)
#define BOLT_UNLOCK_LAYER 6 // clear this dungeon level to unlock buying bolts
// The AMMO shelf (batch 60): appears once the player has cleared AMMO_SHELF_MIN_CLEARED
// layers (i.e. shopping at depth 4). Specials never spawn on the dungeon floor; quantity and
// price scale to the effect's power. WHICH varieties are on the shelf is a random draw from the
// whole pool, reshuffled per stock cycle (b569/b735 -- the rarity-order unlock ladder this
// comment used to describe is long gone); HOW MANY rows is the depth ramp below. Each stocked
// variety sells ONE batch per restock (Dungeon::specialSold bitmask, cleared with the stock).
#define AMMO_SHELF_MIN_CLEARED 3
#define SHOP_SPECIAL_SLOTS 2  // b440 (owner round-34): 3 -> 2 -- at most two special-arrow types on
                              // the shelf at once, and they ROTATE randomly per stock cycle
// b807 (owner round-78 #2: "shop should have no special arrows on depth 4, one special arrow type
// on depth 5, and then 2 on depth 6 and beyond"). The COUNT is a depth ramp now (specialSlots,
// Shop.cpp): none below the first depth, one from there, SHOP_SPECIAL_SLOTS from the second. The
// shelf's own gate (a cleared layer, AMMO_SHELF_MIN_CLEARED) is untouched -- the d4 counter still
// sells arrows, it just carries no specials.
#define SHOP_SPECIAL_FIRST_DEPTH 5
#define SHOP_SPECIAL_SECOND_DEPTH 6
#define SHOP_BARBED_QTY 3    // b569 (owner round-45 #9): "barbed 3 for 100" -- 4 -> 3 (fire is
                             // already 3/100). Each shaft hobbles hard (the flat -2, BARBED_SLOW_FLAT)
#define SHOP_BARBED_COST 100 // 60 -> 100 in batch 71 (owner: "quite strong") -- the hobble
                             // stacks multiplicatively per hit, yet barbed sat CHEAPEST of
                             // the specials (10g/shot vs fire 17 / hammer 17.5 / lantern 20)
#define SHOP_FIRE_QTY 3    // b420 (owner): 5 -> 3 -- burn + panic priced like the control it is
#define SHOP_FIRE_COST 100 // 85 -> 100 in batch 107 (owner): burn + panic is worth barbed money
#define SHOP_HAMMER_QTY 4
#define SHOP_HAMMER_COST 70
#define SHOP_LANTERN_QTY 3
#define SHOP_LANTERN_COST 60
#define SHOP_LEECH_QTY 3    // b440 (owner round-34): "leechwood arrows 3 for 100" (was 5/110)
#define SHOP_LEECH_COST 100 // priced above barbed: HP is the scarcest currency in the game
#define SHOP_HARPOON_QTY 3   // batch 170 (owner: "harpoon arrows should be 3 for 100"): the haul
#define SHOP_HARPOON_COST 100 // is strong control -- fewer shafts per purse, priced up (was 6/90)
#define HAMMER_KNOCKBACK 5       // hammerhead arrow: tiles the struck mark is thrown back (batch 88,
                                 // owner: "knock back significantly more and decrease damage" -- 2->5,
                                 // paired with the AMMO_HAMMER damage cut to 35% in ammoMultiplier)
#define HAMMER_STUN_TURNS 1      // b569 (owner round-45 #9): the concussion also makes the mark LOSE
                                 // ITS NEXT TURN entirely (frozen), on top of the knockback
#define LANTERN_ARROW_RADIUS 3   // lantern arrow: radius of the ground light it embeds (2->3,
                                 // batch 78 owner "light up 3x3 radius" -- a real scouting pool)
// (b784: the KNIFE_* family -- stick odds, range cap, flick tempo, buyback price, the bare-hand
// throw trio -- left with the knives themselves. b445 said "if the numbers still don't earn the
// slot, removal is next"; owner round-75 called it.)

// depth / difficulty (the hub is depth 0; dungeon levels are 1..MAX_DEPTH)
#define MAX_DEPTH 9            // deepest level; the boss lives here
#define DEFAULT_DUNGEON_MONS 6 // monsters on the first dungeon floor when --nummon is omitted
#define DEPTH_HP_BONUS_PCT 25  // monster HP +this% per depth beyond 1
// Monster damage: +DEPTH_DMG_BONUS base per depth beyond 1, CAPPED at the monster's own natural
// mean damage. Uncapped, the flat bonus turned a depth-9 giant rat (base 1) into a base-25
// hitter -- the 2026-07 playtests showed deep trash converging on ~5 mitigated damage while
// real threats dealt 10-15, erasing the tier gap. With the cap a rat tops out around double
// its natural bite; big bruisers (whose natural mean exceeds the flat ramp) are unaffected.
#define DEPTH_DMG_BONUS 3
#define DEPTH_SPEED_PER 3      // monsters gain +1 speed per this many levels of depth
// b747 (round 64) -- MAKING THE LATE FLOORS MATCH THE ARTIFACT/PRIZE POWER JUMP. Measured, the
// late game was not too hard or too easy so much as SAFE AND SLOW: monster damage saturates (78%
// of the catalog by depth 6) while HP compounds to 3x, and the player's power step-jumps at the
// same depth the artifact and prize bands open. Four coordinated knobs, all back-loaded so that
// depths 1-5 -- where 60% of the owner's logged deaths already fall -- are untouched.
#define DEEP_DMG_UNCAP_DEPTH 6 // through this depth the damage cap is the old flat natural mean...
#define DEEP_DMG_UNCAP_PCT 14  // ...and past it the CAP itself grows this % of natural mean per
                               // floor, so deep monsters keep gaining instead of flattening
#define DEEP_ACC_MIN_DEPTH 6   // past this depth monsters start contesting the player's evasion
#define DEEP_ACC_PER_DEPTH 2   // ...by this much per floor...
#define DEEP_ACC_MAX 8         // ...to at most this. Small on purpose: it should read as deep
                               // monsters being harder to slip, not as a tax on the dodge build.
                               // (b400 removed the GUARDIAN version of this; that ruling stands --
                               // guardians spawn after scaleMonsters and take none of it.)
// A species retires from a floor once its danger falls under this % of the floor's own per-monster
// ceiling: the upper end of a life window that monsters never had (monsterMinDepth is the lower
// end). Derived from the ceiling rather than a name table so it re-tunes itself and covers any
// monster added later. MONSTER_RETIRE_GIVE_UP is the escape valve -- past that many draws the
// floor's guaranteed minimum wins over the retirement rather than under-populate the level.
#define MONSTER_RETIRE_MIN_DEPTH 6
#define MONSTER_RETIRE_PCT 13
#define MONSTER_RETIRE_GIVE_UP 20000
#define DEEP_DANGER_CAP_MIN_DEPTH 7 // first depth taking the budget uplift below
#define DEEP_DANGER_CAP_PCT 130 // b747: per-monster danger budget uplift from MONSTER_RETIRE_MIN_DEPTH
// b790 (crown_ascent_v2, owner: "depth 9 seems way too easy now"): the final floor's OWN budget
// uplift, on top of the deep one -- the Dungeon Lord's deletion (b780) left d9 a bigger depth 8,
// and this is the one dial that makes the rabble the climax. Applied last in dangerCapForDepth.
#define FINAL_FLOOR_DANGER_PCT 130
// b763: the danger cap is minMonstersForDepth(d) * (a linear per-monster budget) -- a product of two
// step functions, so the SHAPE of the ramp was never anyone's decision. It steps 1.94x from floor 1
// to 2 and 2.03x from 3 to 4, against a player whose maxHP only moves when they buy it. Bound the
// step instead of re-authoring the table.
#define EARLY_CAP_SMOOTH_MAX_DEPTH 5 // the bound applies through this depth (d6-9 = b747's tuning)
#define EARLY_CAP_RAMP_PCT 170       // ...and no such floor may carry more than this % of the one
                                     // above it. 170 clips exactly the two outliers (d2, d4) and
                                     // leaves d1/d3/d5 untouched.
                                // down, so the cap covers what the floor's guaranteed minimum now
                                // genuinely costs once retired trash can no longer fill it

// Personality traits (batch 77, owner: "more monster personality like assassin dash and slime
// death explosion"). SKITTISH creatures break and run when badly hurt; FRENZY brutes rage as
// they die. Both fire ONCE per life (a guardState latch) and are announced.
#define SKITTISH_HP_PCT 35     // a SKITTISH monster panics and flees below this % of its spawn HP
#define SKITTISH_FLEE_TURNS 6  // ...and spends this many of its actions running (warhorn pathing)
#define FRENZY_HP_PCT 40       // a FRENZY monster enrages below this % of its spawn HP
#define FRENZY_SPEED_BONUS 4   // ...gaining this much speed while enraged (urgency, not a one-shot)
#define FRENZY_DMG_PCT 25      // ...and hitting this % harder -- a cornered brute is dangerous
#define BOSS_SYMBOL 'B'
// The depth-9 boss is tuned to the player's own build at first arrival (scaleBossToPlayer),
// so an over-geared player still gets a real fight instead of a pushover. These are the BASE
// values, raised by the player-relative scaling below (and then by any stat-altering props).
#define BOSS_HP 200       // boss base HP, before player-attack scaling
#define BOSS_DMG_BASE 40  // boss MINIMUM melee damage base (floor of the post-mitigation tuning)
#define BOSS_DMG_SPREAD 10 // b622: its blow draws over base..base+this (was 2d6 -- same mean, 7 over base)
#define BOSS_SPEED 15     // boss base speed, scales toward BOSS_MAX_SPEED with the player's speed
#define BOSS_MAX_SPEED 20     // boss speed ceiling (scales up from BOSS_SPEED with player speed)
// Boss damage is tuned to what LANDS after the player's armor mitigation, not to raw defense:
// the old "+1 base per player DEF point (cap +30)" left endgame tanks taking 6-12 per hit (the
// logged boss fights were over in 2-6 player swings with near-zero damage taken back). The base
// is now solved so an average connecting hit costs ~BOSS_TARGET_HIT_PCT% of the player's max HP
// after roll*K/(K+DEF), clamped to [BOSS_DMG_BASE, BOSS_DMG_BASE_MAX]. Evasion still dodges
// whole hits, so a dodge build's real intake stays lower (BOSS_BYPASS_EVASION exists for that).
#define BOSS_TARGET_HIT_PCT 16 // a landed boss hit aims to cost this % of the player's max HP
#define BOSS_DMG_BASE_MAX 150  // ceiling on the solved base (shedding armor mid-fight = death wish)
#define BOSS_HP_ATK_CAP 100   // player melee attack counted toward boss HP is capped here...
#define BOSS_HP_ATK_MULT 4    // ...and each counted point adds this much boss HP (100*4 = +400 max;
                              // doubled from 50: endgame builds blew past the old cap and burst
                              // the boss down in 2-6 swings in every logged win)
#define BOSS_BASE_EVASION 25  // boss innate dodge %, which ignores the player's accuracy entirely
#define BOSS_COUNTERSTRIKE_PCT 20 // counterstrike reflects this % of the player's just-dealt damage
// ...but capped: a Majora's-Mask sneak crit reflected 32 into a 100-HP pool and three procs
// ended a whole depth-9 run mid-offense. Big hits still sting; one proc can't take >15% maxHP.
#define BOSS_COUNTERSTRIKE_CAP_PCT 15 // reflected damage never exceeds this % of the player's maxHP

// combat damage mitigation: defense gives diminishing returns instead of a flat
// subtraction. Incoming damage = roll * DEF_MITIGATION_K / (DEF_MITIGATION_K + totalDefense),
// never below 1. Note the direction: SMALLER K = STRONGER defense (each point shaves a bigger
// fraction). Tuning note: evasion (a flat % to take ZERO damage) was out-competing defense,
// which was double-nerfed -- a diminishing curve AND a 10% damage FLOOR that capped how much
// armor could ever matter. The floor is now removed entirely, and K is LOWERED from the old 20
// so each defense point mitigates further, making a heavy-armor tank a real alternative to the
// dodge build. (An earlier pass mistakenly RAISED K to 35, which weakened defense and got the
// player shredded on the opening floors before they had evasion or HP to fall back on.)
#define DEF_MITIGATION_K 15
// b382 (owner: "heavy crossbow identity needs a fundamental rework, I don't like how its
// capability is based on negating its weakness"): the b207 NAIL and its b377 refractory
// are retired whole. The identity is the OVERWATCH now -- 'o' sets the loaded bolt
// watching a straight compass lane; the FIRST foe to step into that lane takes the shot
// ON ITS OWN TURN (overwatchTryFire, fired from the move-commit seam). The crank happens
// on your time, the payoff on theirs: slowness stays a real cost, corridors matter, and
// nothing is forbidden from closing -- it just pays a bolt at the door. A held rest (and
// the arming beat itself) keeps the set; any step or weapon-work drops it.

// dungeon generation scaling: levels grow in room count and size with depth, so
// floor 1 is a tight warren and the deep floors sprawl.
#define BASE_ROOM_COUNT 4 // rooms on floor 1
#define ROOMS_PER_DEPTH 2 // additional rooms per level of depth (deep floors are dense)
#define MAX_ROOM_COUNT 20 // cap; deep floors pack many small rooms (24->20: deep floors were
                          // 350-550 turns each, ~85% of it walking -- less area to sweep)
#define ROOM_MIN_H 3
#define ROOM_MIN_W 4
#define ROOM_BASE_MAX_H 5 // floor-1 max room height (grows with depth/2)
#define ROOM_BASE_MAX_W 8 // floor-1 max room width  (grows with depth)
#define BASE_ITEM_COUNT 1 // minimum items on floor 1 (b831: 2->1, sparse early game)
// FEWER, BETTER (batch 35): two full winning runs logged ~120 pickups and 50 shop sells each --
// gear was a vacuum chore, not a choice. The minimum count now grows every OTHER floor
// (2,2,3,3,...,6 at depth 9 instead of 2..10), the hard caps drop 12->7 (deep 8), and the
// per-item power budget rises in step -- a floor holds roughly the SAME total power in about
// half as many, individually stronger, items.
#define ITEM_MIN_DEPTH_DIV 4 // minItems = BASE_ITEM_COUNT + (depth-1)/this (b831: every 2nd
                             // floor -> every 4th, so the floor of the range falls with the ceiling)
// item quotas (parallel to the monster danger budget): each level places at least
// minItems and then keeps adding COMBAT-GEAR items while their combined itemPower fits an
// item-power budget, so floors stay tier-appropriate.
// NOTE: utility items (Food / Light / Ammo) carry NO itemPower, so the budget loop never
// charges for them and they used to flood floors "for free" while real gear was squeezed.
// They are now placed by placeUtilityItems (count quotas, below) and SKIPPED by this loop.
#define ITEM_BUDGET_BASE 16          // per-item power budget at depth 0 (12->16: fewer items, each stronger)
#define ITEM_BUDGET_PER_DEPTH 5      // added to the per-item power budget per level of depth (3->5, same rework)
#define ITEM_HARD_CAP 3              // absolute ceiling on gear items placed per level (12->7 fewer-better; 7->3 at b831)
// b649 (owner round-53: "there should be less items overall on depth 1-3 -- around 4-5
// non-utility items on depth 1 as a baseline"). The SHALLOW tier, the exact mirror of the deep
// one below: floors 1..SHALLOW_ITEM_LEVEL keep a tighter ceiling and spend a smaller share of
// the power budget, so the opening floors are a scavenge rather than a shop. Same one formula --
// one more tier on it, not a special case per floor. (Measured before: 6.1/6.3/8.3 pieces of
// gear on d1/d2/d3.)
#define SHALLOW_ITEM_LEVEL 3         // last "shallow" depth
#define SHALLOW_ITEM_HARD_CAP 1      // ...its gear ceiling (4->1 at b831; d1 also lays 3 starter arms)
#define SHALLOW_BUDGET_CUT_PCT 40    // ...and the % shaved off its item-power budget
// (b370: the junk-value floor, the high-power allowance and the b99 hand-shift table are
// retired -- an item's LIFE WINDOW closes ITEM_WINDOW_SPAN floors past its intro instead,
// so junk ages out and the value/power StatRange are the only dials. See ITEM_WINDOW_SPAN.)
// (Batch 119 removed FLOOR1_WEAPON_PCT: the iron sword / steel mace no longer get a special
// floor-1 chance -- the guaranteed start-room starter + floor-2 weapon pity cover early arming,
// and both weapons are simply barred from floor 1 and appear normally from floor 2 on.)
// Weapon/armor PITY (batch 103, from the b101 log analysis: per-floor TOTAL gear power is
// budget-controlled within ~10%, but WHICH slots it lands in is pure luck -- a run can open
// on three shields and gloves and meet depth 3 swordless). Floor WEAPON_PITY_DEPTH always
// holds at least one true weapon (the starter trio excluded) and floor ARMOR_PITY_DEPTH at
// least one torso piece: when the budget loop doesn't provide one, a rarity-weighted pick
// from the floor's eligible pool is force-placed (logged "GEN ... PITY"). Floor-local and
// state-free: a regenerating floor keeps the guarantee, and no save-format change rides it.
#define WEAPON_PITY_DEPTH 2
#define ARMOR_PITY_DEPTH  3
// --- utility-item quotas (placeUtilityItems): Food / Light / Ammo are placed by a dedicated
// per-category COUNT quota with rarity-weighted selection, NOT the itemPower budget above --
#define LIGHT_FLOOR_PCT 55 // % of floors that carry one (and only one) light source (b556: 45->55, lights felt too rare)
// b779 (owner: "too hard -- see logs"): the opening floors are exempt from the miss roll. At
// 55% a run starts with THREE dark floors 9% of the time -- a 7/30 live run rolled lights 0 on
// d1, d2 AND d3, fought at vision 3 for ~400 turns, and died. b748 made the belt the whole
// vision system, so floors 1..LIGHT_GUARANTEE_DEPTH always seed it; deeper floors keep the roll.
#define LIGHT_GUARANTEE_DEPTH 2
// Ammo was far too sparse (a depth-7 run once found NONE), so batch 61 raised it -- but
// batch 78 (owner: "too much ammunition generally available") pulls it back: fewer floors
// carry a stack, the second stack is rarer, and the stacks themselves are smaller (the
// ammo-item ATTR counts in GameData.cpp, ~40% trimmed). A ranged build still finds enough.
#define AMMO_FLOOR_PCT 55   // % of floors that carry at least one ammo stack (70 -> 55)
#define AMMO_SECOND_PCT 25  // % chance of a SECOND ammo stack, on depth >= AMMO_SECOND_DEPTH only (40 -> 25)
#define AMMO_SECOND_DEPTH 4 // first depth eligible for the bonus second ammo stack
// b623 (owner round-50 #1): an ammo stack intros with the ARM that fires it, not from floor 1
// -- bolts belong to the crossbows (a deep find) -- and past its intro its draw weight ramps
// this much per floor, so the big late stacks pile up where a ranged build is actually burning
// shots. Arrows are unchanged: they open the game with the shortbow. (b784: the knife intro
// left with the knives.)
#define AMMO_BOLT_INTRO_DEPTH 4
#define AMMO_LATE_RAMP_PCT 25
// Food: the shop's food guarantee was removed long ago, so FLOOR FOOD IS THE RUN'S ONLY RECOVERY
// CHANNEL -- there is no passive regeneration and the shop's maxHP upgrade is a ceiling that heals
// nothing (b65, owner: "I like the hp scarcity difficulty").
// b761 (round 66): target = FOOD_BASE_COUNT + depth * FOOD_PER_DEPTH_PCT / 100, the remainder paid
// as a per-floor CHANCE. The old form was FOOD_BASE_COUNT + depth/FOOD_DEPTH_DIV + a deep bonus +
// a flat jitter -- an integer step, so floors 1 and 2 carried identical healing (23.4 vs 20.3 HP,
// measured over 200 runs) against 3.7x the monster pressure, and every three-floor block repeated
// the flat spot. FOOD_DEPTH_DIV / FOOD_DEEP_DEPTH / FOOD_DEEP_BONUS / FOOD_JITTER_PCT are RETIRED
// by this: the ramp covers the deep game and the remainder is the jitter.
// b796 (owner round-76): "decrease food occurence on earlier floors a fair amount." Base
// 1 -> 0 and slope 40 -> 50: expected rations go d1 1.4->0.5, d2 1.8->1.0, d3 2.2->1.5,
// crossing back to par by d7 and leaving d9 where it was (4.6 -> 4.5). The b761 early
// nutritious TOP-UP is retired with it (a floor of one whole food under the target); the
// early draw instead never deals Dubious at all, so what little lands is always real.
#define FOOD_BASE_COUNT 0     // food items on floor 0 -- the ramp below adds the rest
#define FOOD_PER_DEPTH_PCT 50 // ...+0.50 food items per level of depth (d1 0.5 -> d9 4.5).
// b771 (owner round-67 #14: "too much food is available now"). b761 set this to 0.60 and the
// owner has now played it -- their own floors measure d1 1.81 / d5 4.00 / d9 6.50, within noise of
// the 200-run probe, so this is feedback on exactly these numbers. The SLOPE is the right dial
// rather than the base, because a slope cut takes the surplus off the deep floors where the ramp
// compounds and barely touches the shallow ones b761 was built to fix. Run total 644 -> ~470
// healing HP, which is where the game sat BEFORE round 66 (481) -- but distributed the way round
// 66 showed it should be: floors 1-3 keep every bit of what b761 gave them (and their guaranteed
// non-Dubious ration below), and the deep end comes back down to roughly its old volume.
#define EARLY_NUTRITIOUS_DEPTH 3 // b796: through this depth the food draw never deals Dubious
                                 // at all (the b761 top-up this replaced FORCED a ration onto
                                 // every early floor -- a hidden floor of 1 under the target).
                                 // Dubious swings -24..25; the scant early ration is always real.
#define EARLY_NUTRITIOUS_MIN 1   // b796: no longer a placement floor (the top-up is gone) --
                                 // kept because the item page's data contract exports it.
#define DUBIOUS_FOOD_CAP 3 // at most this many "Dubious food" items per level (it was flooding floors)
// Deep levels: a wider power budget and item ceiling from DEEP_ITEM_LEVEL down.
#define DEEP_ITEM_LEVEL 5    // first "deep" depth (wider budget; the prize slot opens here)
#define DEEP_RARITY_BONUS 25 // added to each item's effective RRTY on deep SHOP shelves
                             // (b370: the GROUND no longer uses it -- windows decide)
#define HIGH_VALUE_RRTY 250  // expected VAL at/above which an item counts as "prize" loot
// b704 (owner round-59 #1: "color code item names by class: standard in white, mid-tier in
// blue, prize in pink, and artifact in red"). Artifact and prize are already tests the
// generator makes (isArtifact / itemIsPrizeGear); the standard-to-mid line was the one class
// boundary the game had no name for. Drawn on VALUE, the same scale the life window is cut
// from, so "mid-tier" means exactly "worth enough that the opening floors have aged out of it".
#define MID_TIER_VALUE 90    // expected VAL at/above which gear reads as mid-tier, not starter
// ---- batch 370: THE SINGLE GEAR ALGORITHM (owner: "make item generation as simple as
// possible, ideally a single algorithm rather than many exceptions and individual rules";
// "ensure that across runs, the player will encounter a variety of prize-tier items").
// Measured before the rework (300-run sim, b369): the b221 artifact-floor prize ban +
// the b173 pity's depth-gate monopoly meant coconut halves landed on 69% of d5 floors
// while Sting/halberd/obsidian appeared in ~10-14% of entire runs. Replaced whole:
//  * every non-artifact item lives in a LIFE WINDOW computed from its own dice --
//    intro = value/power/heal gates (below), close = intro + ITEM_WINDOW_SPAN;
//  * ordinary gear = weighted draws (weight = catalog RRTY, cooled by repeat decay)
//    against the power budget -- no deep bonus, no mid-tier patch, no junk floor;
//  * PRIZE gear (VAL >= HIGH_VALUE_RRTY, non-utility): every floor from DEEP_ITEM_LEVEL owes
//    at least ONE prize find (artifact floors included), and b632 lets more compete in the
//    budget loop beside it. b633: that slot draws by RRTY and worth like every other draw,
//    over one shared d5-d9 window.
#define ITEM_WINDOW_SPAN 3       // ordinary gear ages out this many floors past its intro...
#define ITEM_WINDOW_VALUE_PER 60 // ...plus one floor per this much VAL (b623: a starter piece is
#define ITEM_WINDOW_SPAN_MAX 7   // done quickly, a mid find keeps competing deep, up to this)
// b579 (owner round-45 #1: "after 3 duplicate placements of an item, the odds of it getting
// placed decrease 15% per placement thereafter"): the FIRST REPEAT_DECAY_FREE copies draw at
// full weight; every copy past that multiplies the weight by (100 - ITEM_REPEAT_DECAY_PCT)% --
// a true -15% per extra placement (0.85^k), so a template thins out only once it's genuinely
// over-represented, not on its second copy.
// b831 (owner round-80 #5): "much more aggressively hedge against duplicate items appearing...
// after an item generates it gets 50% less likely to be placed any other time." Both dials, to
// the letter: the free window closes (the decay starts on the FIRST copy, not the fourth) and
// each copy halves the weight, compounding -- 1/2, 1/4, 1/8. MEASURED over 80 whole runs of the
// real generator: 29.3% of gear placements used to be a template the run had already dealt, and
// 13.2 templates per run arrived two or more times. See the CHANGELOG for the after.
#define ITEM_REPEAT_DECAY_PCT 50
#define REPEAT_DECAY_FREE 0
// b633 (owner round-52: "the artifact shows that the duelist's locket, amulet of vigor, warden's
// bulwark, bastion plate, and MANY other prize-class items have a much better chance of appearing
// on depth 5 than any other depth -- why is this? Fix it so that it at least roughly increases in
// odds as depth increases"). THE CAUSE: prize intros used to ride a value ladder (250-349g opened
// d5, 350-449g d6, 450g+ d7) while the floor still owed exactly ONE prize. So the d5 band drew
// against a pool of eight and the d9 band against a pool of twenty-five: a cheap prize's best floor
// was always the floor it opened on, and every floor after that diluted it. No per-item weight can
// undo that -- one prize per floor means the probabilities SUM TO ONE on every floor, so a pool
// that grows with depth forces the average per item DOWN. The fix is to stop the pool from growing:
// every prize shares ONE window (d5 to the bottom), and the growth comes from the floor dealing
// more prizes as it goes deeper (the b632 ordinary-draw extras, which scale with the deep budget).
#define PRIZE_INTRO_DEPTH 5      // ALL prize gear opens here -- one band, one window
// b632 (owner round-51 #11): prize gear also competes in the ORDINARY draw now, so a floor can
// deal more than the one guaranteed prize -- paid for out of the same power budget, which is
// what makes an extra prize cost the floor an ordinary item or two. This is its weight there,
// on top of the b623 worth curve that already thins it.
#define PRIZE_ORDINARY_WEIGHT_PCT 12
// b796 (owner round-76): the d4 jackpot moved to d5 -- prize gear is strictly depth 5-9 now,
// and the old slim odds became a SECOND prize dealt beside d5's forced one, this often.
#define PRIZE_JACKPOT_DEPTH 5
#define PRIZE_JACKPOT_PCT 7
#define SHOP_TREASURE_RARITY_BONUS (-4) // prize loot in the shop: rare (vs the +DEEP_RARITY_BONUS others)
                                         // -- wired into pickStock's rarity gate at b513
#define DEEP_BUDGET_BONUS_PCT 25  // % increase to the item-power budget on deep levels (trimmed 40->25: fewer deep sellables)
#define DEEP_ITEM_HARD_CAP 3      // per-level gear ceiling on deep levels (7->3 at b831; the PRIZE
                                  // slot is dealt past it, so a deep floor still shows 3-4 pieces)
// b644 (owner round-52): the deep ceiling drops 8 -> 7, and this is the one change in the round
// nobody asked for by name -- it is arithmetic. The owner's per-item targets ("decrease elven
// cloak occurence to 40-45%", "decrease odds of duelist and iron to 67-72%", ...) sum to about
// 10% LESS total gear exposure than the floors were dealing, and a floor's item count is what it
// is: lowering every RRTY together changes nothing, because the draw renormalizes and the floor
// still deals the same number of items to whoever is left. Measured (300-run sim): deep floors
// were dealing 8-9 gear pieces, and the targets need ~7.5. The prize slot and the weapon/armor
// pity sit OUTSIDE this cap (b711 retired the archetype top-up), so what it removes is one find on
// floors 5-9 -- which also runs with the standing "money is ridiculous" concern, not against it.
// Revert this line alone to put the volume back (every RRTY in the round scales with it).
                                  // (12->8 in the fewer-better rework; before that 16->12:
                                  //  the real driver of the sell->gold->shop god-build snowball;
                                  //  trimming the count starves that loop without gutting power)

// minimum-depth gate: an item only spawns once the floor is deep enough for it, so strong
// gear can't carpet the first floors. An item's gate is the MAX of three sub-gates -- by
// gold VALUE, by combat POWER, and (consumables only) by HEAL magnitude -- each growing
// linearly above a free band and capped at GATE_CAP. The value gate alone let low-priced
// but high-impact items (a hunter's bow val66/pw26, shield of the mind's eye val71/pw30, a
// full-heal potion val93) slip onto floor 1; the power and heal gates close that hole.
// minDepth = clamp(max(valueGate, powerGate, healGate), 1, GATE_CAP). Artifacts are exempt
// (they have their own ARTIFACT_MIN_DEPTH path).
// b623 (owner round-50 #1): accuracy is worth less than the other stats in a real fight (it
// only shifts the dodge contest; damage/defense/evasion/speed pay every single action), so it
// counts this % toward itemPower. Before this the circlet of focus (acc 12..20) out-powered
// the berserker's helm and was gated deeper than a helm that hits harder in every way.
#define ACCURACY_POWER_PCT 50
// b640: and a BOW's damage counts at this much -- a shot needs ammo, a lane and distance, and
// spends a shaft to land, so a point of bow damage is not a point of sword damage.
#define RANGED_DAMAGE_POWER_PCT 70
// b623: the two corrections that make an item's catalog RRTY mean "how often a run meets it".
// GEAR_WEIGHT_NORM is the dealing a nine-floor window sees -- each template's weight is scaled
// by (this / the dealing its own window sees), so a deep-window item is no longer favoured by
// the deep floors' bigger gear budget. POWER_SCARCITY_REF sets how hard power thins a draw:
// weight x REF/(REF+power), so a power-30 item draws at half weight and a starter piece at ~85%.
#define GEAR_WEIGHT_NORM 60
#define POWER_SCARCITY_REF 30
// b624 (owner round-50, mid-round): the BUILD AXES a floor's gear can feed, and the promise
// that every stage of the descent offers several of them -- "the player should never feel like
// one strategy is the de facto for any given layer or stage because of item availability".
// itemArchetype (Items.cpp) sorts each piece into one of them. b711 (owner round-60 #2) removed
// the GUARANTEE that used to sit on top of this -- placeItems no longer tops a floor up to a
// target number of axes ("I don't like how it forces the game to give variety rather than it
// happening naturally"); the axes are counted into the debug log and nothing else. The enum
// stays because it is also how the generated item page sorts the catalog.
#define ARCH_NONE   (-1)
#define ARCH_STRIKER 0 // melee damage
#define ARCH_GUARD   1 // defense and blocking
#define ARCH_EVASION 2 // dodge
#define ARCH_TEMPO   3 // speed
#define ARCH_RANGED  4 // bows and their shots
#define ARCH_TRICK   5 // a mechanic that IS the strategy
#define ARCH_COUNT   6
#define ARCH_TRICK_MECH_MIN 20 // mechanic power at/above which an item classes as TRICK (= MECH_MAJOR)
// (b711 RETIRED ARCH_BASE_TARGET / ARCH_DEPTH_DIV / ARCH_MAX_TARGET / ARCH_TOPUP_MAX with the
// top-up itself. What the measurement behind them said is still worth keeping in view: a 200-run
// sim had floors offering 3.3 axes up top and 4.9 deep on their own, so the widening across a run
// was always the pool's doing, and the guarantee only ever caught the tail -- ~8% of floor 1s and
// a couple % of floors 2-3 offered fewer than three ways to play. Those floors are back, on
// purpose. The standing content note also survives: deep TEMPO and EVASION gear is genuinely thin
// in the catalog, and that is a content gap no placement rule should be papering over.)
#define VALUE_TO_POWER_DIV 12 // gold VALUE converted onto the power scale for the scarcity curve
                              // (250g ~ 21 points, 400g ~ 33): price thins a draw the same way
                              // power does, which is how the owner reads an item's tier
#define ITEM_DEPTH_FREE_VALUE 60 // items worth <= this are available from floor 1 (value gate)
#define ITEM_DEPTH_VALUE_PER 40  // each extra unlock floor costs this much VAL
#define ITEM_DEPTH_FREE_POWER 16 // itemPower <= this is available from floor 1 (power gate)
#define ITEM_DEPTH_POWER_PER 7   // each extra unlock floor costs this much itemPower
#define ITEM_DEPTH_FREE_HEAL 45  // consumable heal <= this is available from floor 1 (heal gate)
#define ITEM_DEPTH_HEAL_PER 18   // each extra unlock floor costs this much heal (special)
#define ITEM_DEPTH_GATE_CAP 7    // deepest floor any gate will push an item to (top-tier loot -> floors 7-9)
// b637 (owner round-52, on the prospector's gloves / headhunter's helm / signet of the bounty
// board): "the spelunker's trio items may have their own exception if necessary -- they occupy a
// truly special niche in the game's balancing". All three sell GOLD rather than combat power, and
// gold is worth most in the shop-heavy middle of a run -- so they live in a fixed window instead
// of the value/power one, which would otherwise price a money mechanic like a weapon.
#define SPELUNKER_MIN_DEPTH 3
#define SPELUNKER_MAX_DEPTH 6

// (b370: the mid-tier RRTY nudge is retired -- the mid band's life windows put it on
// floors 3-5 by construction, no patch needed.)

// artifacts: only the strongest items, gated hard. At most ONE artifact spawns on a floor and
// never before ARTIFACT_MIN_DEPTH. The spawn chance uses a PITY counter so a run can't go
// artifact-less for long: it starts at ARTIFACT_BASE_PCT on the first qualifying floor and
// climbs ARTIFACT_PITY_STEP per floor that yields no artifact, resetting to the base the floor
// one drops. (chance = ARTIFACT_BASE_PCT + drought*ARTIFACT_PITY_STEP, capped at 100; drought is
// Dungeon::artifactDrought.) Artifacts are placed by a dedicated path in placeItems (skipped by
// the normal rarity/budget loop) and flash green/gold on the map.
// Retuned 15+15 -> 30+30 (batch 183, owner), then 25+25.
// b805 (owner round-77 #6: "decrease artifact odds to 10, 30, 60, 100; resetting to the first
// percent after an artifact is generated"). The pity is a LADDER now rather than a base plus a
// constant step -- the rungs climb steeper than linear, so the first qualifying floor is
// genuinely unlikely to hand one over while a dry run still converges hard. The rung index IS
// Dungeon::artifactDrought (qualifying floors since the last artifact), clamped to the last
// rung; a placement zeroes that counter, which is exactly what "resetting to the first percent"
// means. With ARTIFACT_MIN_DEPTH at 6 there are four rollable floors and four rungs, so the
// certain one lands on depth 9: every full descent still meets at least one guardian, but a run
// that meets its first at d6 is now the exception rather than the coin flip it was.
#define ARTIFACT_PITY_LADDER 10, 30, 60, 100
#define ARTIFACT_BASE_PCT 10 // the ladder's FIRST rung (the reference page reads it by this name)
// b796 (owner round-76): 5 -> 6, and depth 9 now ROLLS (the b280 boss-floor bar left with the
// boss) -- the window is exactly 6..9, same odds per floor, pity forced on the fourth dry.
// GUARDIAN STRENGTH DID NOT MOVE: spawnFloorGuardian anchors its depth scaling on
// GUARD_SCALE_BASE_DEPTH below, not on this gate, so a d6 guardian still fights like a d6.
#define ARTIFACT_MIN_DEPTH 6  // no artifact spawns above this depth
// The depth a guardian's stat ladder counts from (was ARTIFACT_MIN_DEPTH while that meant 5;
// pinned when b796 moved the spawn gate so the whole bestiary didn't silently weaken a floor).
#define GUARD_SCALE_BASE_DEPTH 5
// b329 (owner): a second artifact that COLLIDES with one the player already owns (two
// primary blades, two bows, a two-hander against a held board, the Quartet's halo against
// any off-hand board, the One Ring against the Great Library's) draws at this weight
// instead of the normal 100 -- a sliver, never zero, so the pity's forced roll can't starve.
#define ARTIFACT_COLLISION_WEIGHT 5
// The pulse's half-period: everything that flashes on the map (artifacts, the boss, guardians,
// the CO bar, the low-HP readout, the Quartet's orbit) alternates once per this many ms of REAL
// time -- b778 keyed them all on nowMs()/ARTIFACT_FLASH_MS rather than on a repaint counter.
#define ARTIFACT_FLASH_MS 280
// ...and while waiting for the player's key the screen is repainted every this-many ms, so the
// pulse is actually SAMPLED while the player stands still. Deliberately shorter than the half-
// period rather than equal to it (b778): a wake interval equal to the thing it samples drifts,
// and a slice that drifts past a repaint is a beat the player watches the flash hold double
// length. Half the period means every slice gets at least one frame.
#define IDLE_REPAINT_MS 130
#define MESSAGE_LINGER_MS 2000 // batch 62 (owner): a status message survives player actions
                               // for this long; the first action past it blanks the row
                               // (new text always replaces immediately regardless)
#define MONSTER_ACTION_DELAY_MS 45 // batch 64 (owner): the beat held after each VISIBLE
                                   // monster's action so the world's turn reads in order
                                   // (30 -> 45 in batch 71, owner: "slow down each monster
                                   // move tick slightly")
#define MONSTER_DASH_DELAY_MS 30   // ...but a REFLEX lunge keeps the old snap (batch 71,
                                   // owner: the assassin's dash should FEEL like a blur)
#define MONSTER_PULSE_CAP 8        // ...at most this many paced beats per player turn, so a
                                   // crowded floor never stalls (and buffered input skips all)
#define ANIM_SKIP_POLL_MS 12       // b675: how finely animPause slices a beat while listening for
                                   // the skip key -- short enough that a press lands on the frame
                                   // it was meant for, long enough not to spin the CPU
// (MONSTER_FOCUS_PAUSE_MS retired b700, owner round-58 #6: "take away seen-monster delay".)
// Batch 75 held a quarter-second beat the first time a monster came into view, so that rounding
// a corner onto something REGISTERED. It stops being a beat once the floor is busy: on a deep
// level with a dozen bodies wandering in and out of sight, that edge re-fires several times an
// action and the walk itself turns into a stutter. Sighting is loud in every other way it needs
// to be -- the '!' notice flash, SFX_NOTICE, the fearsome banner for anything that warrants one.
// The rising edge (Monster::spottedByPlayer) is KEPT: the pause was the only thing it drove, but
// keeping it costs nothing and the next thing that wants "is this new" will want it too.

// The Cloak of Levitation (artifact): the wearer may take FLIGHT at will ('a'). Airborne, the
// player has LEVITATION_RANGE flight points; every airborne action (a one-tile move, a hover,
// a strike, a shot) spends one. While aloft every monster loses sight of the player entirely
// (no hunting, no attacks); the player may drift straight over monsters (never over solid
// rock) and strike whatever is directly beneath them ('5'/space or a drift-bump) or fire
// ranged shots. 'a' again lands early on any monster-free tile; running dry forces a landing
// (shoved to the nearest open tile if something stands below). Batch 185 (owner): the old
// once-per-layer-clear charge is now a plain ACTION COOLDOWN (PC::cloakCooldown, wound on
// liftoff, burned down one per player action like the rod/horn; clearing the layer still
// refreshes it outright). Batch 78 (owner: "take away inaccuracy while flying"): the airborne
// aim penalty is gone -- the sentient cloak steadies its bearer, so shots and strikes aim true.
// b323 (owner rework): flight is a METER now. LEVITATION_RANGE (15) breaths of wind; on the
// ground the cloak recovers ONE breath per CLOAK_METER_REGEN_ACTIONS player actions -- UNLESS
// the player ran it utterly dry mid-flight, in which case it collapses for
// CLOAK_DEPLETED_LOCKOUT_ACTIONS (100) actions and only then returns AT FULL. Landing early
// keeps the remainder. cloakCooldown now stores only that depletion lockout. Also b323:
// a monster only tracks the flier if it SAW the liftoff (INTELLIGENCE + line of sight; it
// then flees) or got HIT from the air; archers that know may still shoot, at
// LEVITATION_ARCHER_ACC_DROP less accuracy; a strike on a foe that never knew = sneakstrike;
// the bloons (ZOMG/BFB/MOAB) track and HIT the flier regardless -- they are weather, not eyes.
#define LEVITATION_RANGE 15         // airborne actions per full meter (moves / hovers / strikes / shots)
#define CLOAK_METER_REGEN_ACTIONS 5 // grounded player actions per breath recovered
#define CLOAK_DEPLETED_LOCKOUT_ACTIONS 100 // full-depletion collapse: actions before it flies again (at full)
#define LEVITATION_ARCHER_ACC_DROP 30 // archer accuracy shaved when shooting the airborne player
#define LEVITATION_ACCURACY_DROP 0  // % added to a target's dodge when attacked from the air (was 25)

// Batch 78 (owner) -- multi-pace speed trinkets. The "one die, one pace" rule (b68) routes a
// single SPEED die to a single pace, so an item that wants DIFFERENT bonuses on move vs. the
// arms needs a second field. These read their SPECIAL (attr) die base for the extra pace, and
// builtinItems bakes a per-run "+0/+1 more" into the bases so the numbers never flicker (the
// recompute reads get_base(), which ignores a die's NdS part). recomputePlayerSpeed applies
// them by name; equipSpeedDelta's preview inherits it for free (it recomputes on a scratch PC).
#define RING_SPEED_MOVE 3   // ring of speed: SPEED base -> feet (+0/+1 more per run)
#define RING_SPEED_ARM  2   // ring of speed: SPECIAL base -> BOTH attack speeds (+0/+1 more each)
#define CLOAK_LEV_ATK 1     // Cloak of Levitation: SPEED base -> melee arm (+0/+1 more)
#define CLOAK_LEV_RNG 2     // Cloak of Levitation: SPECIAL base -> draw arm (+0/+1 more)
// b478 (owner round-36): the Heart quickens the two ARMS only (no move speed). Attack speed and
// ranged speed each = HEART_ARMSPD_MIN + rand[0,SPAN] = 4..6 (~ "3+1d3"), rolled once per run.
#define HEART_ARMSPD_MIN 4
#define HEART_ARMSPD_SPAN 2

// The Kappala (artifact helmet): slaying a monster while wearing it drinks the foe's blood --
// it heals the player for a flat KAPPALA_HEAL_FLAT HP and grants a short blood-rage. Each kill
// adds a STACK that boosts MELEE damage, RANGED damage, and SPEED by their respective PER-stack
// percentages, all computed off the player's BASE (pre-rage) stats so stacks add linearly
// (2 kills = +2*PCT%, not compounding). The rage lasts KAPPALA_BUFF_TURNS player turns and any
// kill refreshes it to full. NOTE: at KAPPALA_BUFF_MAX_STACKS the speed multiplier is very large
// (8 * 50% = +400% off base) -- an intentional, decaying snowball for a top-tier artifact.
#define KAPPALA_HEAL_FLAT 10      // flat HP healed on a kill (batch 111, owner: 15 -> 10)
#define KAPPALA_BUFF_TURNS 5      // player turns the blood-rage lasts after a kill
#define KAPPALA_MELEE_PCT 50      // percent boost to MELEE damage PER stacked kill (off base melee)
#define KAPPALA_RANGED_PCT 50     // b328 (owner): raised to MELEE's figure -- the bow feeds the rage equally
#define KAPPALA_SPEED_PCT 50      // percent boost to SPEED PER stacked kill (off base speed)
#define KAPPALA_BUFF_MAX_STACKS 8 // cap on stacked kills so the rage can't run away
// b328 (owner): the blood must be TASTED, not observed. Only a kill ADJACENT to the player
// feeds the Kappala directly; a far kill spills a red BLOODSTAIN on the corpse's tile for
// KAPPALA_STAIN_TURNS player actions -- tread it in time and the drink is granted in full.
// And the skull-cup sharpens the wearer's cruelty: crits deal +KAPPALA_CRIT_BONUS_PCT%
// (2.5x total) instead of the normal +CRIT_BONUS_PCT% (1.5x).
#define KAPPALA_STAIN_MAX 8        // simultaneous stains tracked (a pierce volley's worth)
// b778 (owner round-72 #6: "kappala blood only lasts 1 turn right now, it should last 3"). It did
// -- and the constant said 2, which is why this needed measuring rather than doubling. The spill
// happens INSIDE the player's own kill action, and that same action's postlude runs the dry-out
// tick, so a stain set to N is already at N-1 by the time the player may next step. 2 bought ONE
// usable move; 4 buys three. Anything counted in "player actions" that is also SET during a player
// action loses its first tick to the setting action -- state the usable window, not the counter.
#define KAPPALA_STAIN_TURNS 4      // 3 usable player actions (the spilling action eats the first tick)
#define KAPPALA_CRIT_BONUS_PCT 150 // crit bonus with the Kappala worn (2.5x total damage)

// b364 (owner): Medusa retires -- the WINTER SOLDIER guards Captain America's Shield (of
// course he does). The petrify (b108 AEGIS_FREEZE_PCT) is gone with her; his fight is the
// metal arm. (1) CATCH: a player projectile aimed at him is snatched out of the air
// WINTER_CATCH_PCT% of the time and hurled straight back -- his own blow at
// WINTER_RETURN_PCT%, too fast for shield or bubble; only evasion answers it. (2) At half
// HP the conditioning slips ONCE: he stands down one beat ("...who the hell is Bucky?"),
// then the handler's words take him -- +WINTER_RAGE_SPEED speed and +WINTER_RAGE_DMG
// damage base for the rest of the fight (guardState 0/1/2 is the latch; saved). He also
// fights at range: an INTELLIGENT ARCHER whose shots read as rifle rounds, not arrows.
#define WINTER_CATCH_PCT 35
#define WINTER_RETURN_PCT 70
#define WINTER_RAGE_SPEED 3
#define WINTER_RAGE_DMG 6

// The Chug Jug (Food): no longer an instant gulp -- drinking it is a CHUG_JUG_TURNS-turn channel
// (staged "CHUG!" text), and taking damage mid-chug interrupts it (the jug is kept, no effect).
#define CHUG_JUG_TURNS 3
// b329: with the XXL bowl along, the drained jug's last blue swirl tips into the broth --
// one bonus serving banked at this value instead of shaken out onto the floor.
#define CHUG_DREGS_VALUE 30
// Overheal is a LOAN now, not a permanent second HP bar (batch 47): while HP > maxHP the
// excess burns off, settling back at exactly maxHP. b362 (owner): the burn slows to 1 HP
// every 2 player actions (was 2 every action) -- a full jug's ~+300 now shelters a long
// stretch of the descent, and b360 keeps every other heal from touching it meanwhile.
#define CHUG_OVERHEAL_DECAY 1
#define CHUG_OVERHEAL_DECAY_EVERY 2
// b751 (owner round-65): "make it also increase the player's max health by 100". The jug's own
// heal has always been a LOAN -- overheal burns back down to maxHP (b47) -- so drinking it gave
// the player nothing that lasted except three small stat bumps. This is the part that lasts, and
// it is the same grant b744 gave the partner (CHUG_PIKA_MAXHP), which is the right symmetry: the
// jug raises whoever drinks it by the same ceiling. A shared jug (b327: the tablecloth drank half)
// grants half of it, like every other line of the drink.
#define CHUG_PLAYER_MAXHP 100

// --- sprint: REMOVED WHOLE in batch 390 (owner round-26: "remove sprint functionality
// entirely"). The 'S' speed-burst/winded loop (b47-49), its PC fields (sprintTurns,
// staminaUpgradesBought), its SPRINT_*/SHOP_STAMINA_* constants, the SPRINT sidebar tag, the
// controls-list line and Henrick's Stamina ('E') shelf are all gone. slowedTurns survives --
// it is still driven by other effects (e.g. the boxing kangaroo's haymaker, GLOVE_SLOW).

// --- reach thrust (batch 47): a PIERCING weapon (nonzero ATTR) strikes a foe up to this
// many tiles away in a straight line, the blade driving on through for its normal pierce
// beyond the first mark. Rock blocks it. Batch 102 (owner): the war pike's lunge moved to
// 's' -- the two-hander verb key -- leaving 'a' to the halberd (same shared reachThrust()).
#define REACH_ATTACK_DIST 2
// Batch 80 (owner): the barbed war pike's reach thrust is 25% weaker than a point-blank
// stab -- a spear at arm's length has less behind it than one you lean into. The halberd's
// thrust is unaffected (it has the crippling 's' as its long-range trick instead).
#define PIKE_REACH_DMG_PCT 75

// --- two-handed weapon 's' abilities (batch 80, owner) ---------------------------------
// A two-hander has no off-hand to use, so its 's' is a signature move of its own.
#define GREATSWORD_SWEEP_TIME_PCT 140  // greatsword sweep: hits ALL adjacent foes; 40% slower
#define OBSIDIAN_SMASH_MULT 3          // obsidian heavy smash: this x a normal blow, one target...
#define OBSIDIAN_SMASH_BONUS_BASE 6    // ...plus a StatRange roll on top:
#define OBSIDIAN_SMASH_BONUS_RAND 8    //    OBSIDIAN_SMASH_BONUS_BASE + rand[0,RAND-1] (+6..13)
#define OBSIDIAN_SMASH_TIME_PCT 170    // the wind-up is huge: 70% slower than a normal swing
#define OBSIDIAN_SMASH_SHATTER_PCT 50  // ...and a coin-flip the brittle volcanic glass SHATTERS after
#define HALBERD_CRIPPLE_DIST 2         // crippling blow: the foe must be exactly this far (a gap of 1)
#define HALBERD_CRIPPLE_ACC_PCT 70     // the axe-hook is an awkward chop: only this % lands
#define HALBERD_CRIPPLE_DMG_PCT 50     // it trades power for the hobble: half a normal blow
#define HALBERD_CRIPPLE_SPD_NUM 1      // ...and cuts the struck foe's speed to NUM/DEN (2/3 = -1/3)
#define HALBERD_CRIPPLE_SPD_DEN 4
#define HALBERD_CRIPPLE_SPD_MIN 3      // never chop a foe's speed below this
// Butcher's gloves (batch 109, replacing surgeon's gloves -- owner: too close to the
// sensei's wraps concept): the rider-synergy glove. A melee blow on a foe that is already
// BURNING or ENVENOMED lands +BUTCHER_RIDER_PCT% -- wounds you set working part wider.
#define BUTCHER_RIDER_PCT 66 // b433 (owner round-33): 20 -> 25, and the trigger broadened to
                              // ANY hampered foe -- the gloves earn a slot across control builds.
// b558 (owner round-45): a jar of sand (with a cord) -- the deadman's whistle rebuilt. It freezes
// the whole floor for FROZEN_HEART_TURNS of the player's actions (enforced by the monster loop,
// ticked in the turn postlude). b595 (owner round-46 #11): REWORKED trigger -- no single-blow trip.
// b615 (owner round-49 #5): the cumulative trip is now a FLAT threshold and fires at most ONCE per
// foe. It trips: (1) when ONE monster's cumulative damage to the player EXCEEDS FROZEN_HEART_DMG_TRIP
// over the course of a fight (any number of blows) -- then that foe can NEVER trip it again; or
// (2) AUTOMATICALLY the first time the player's HP falls to FROZEN_HEART_HP_FLOOR or below on a
// given floor (once per floor).
// b646 (owner round-53): the stop is not total any more. An ORDINARY foe is stopped dead --
// it forfeits every action, it cannot read a blow (monsterCannotEvade) and it cannot answer
// one (no boss counterstrike). A GUARDIAN is only dragged to HALF PACE: it forfeits every
// other action (Monster::jarHalfStep) and fights on through the rest, Meta Knight included --
// whose knives merely halve their step rate (see MK_KNIFE_STEP_MS).
// b713 (owner round-61 #1): half of WHAT. b646 halved a guardian's own beats, which against a
// speed-15 Mewtwo and a speed-6 player still left it acting faster than the player it was
// supposedly wading past. The wade is measured against the PLAYER now -- one guardian action per
// JAR_WADE_PLAYER_ACTIONS of the player's, whatever its speed (a guardian already slower than
// that is left alone; the sand may never hurry anything). The freeze also RESETS every
// jarHalfStep as it lands, so the first beat of a stop is always the forfeited one.
#define FROZEN_HEART_TURNS 4   // player actions the floor stays stopped (b634: was 3)
#define JAR_WADE_PLAYER_ACTIONS 2 // ...and a great one gets ONE action per this many of them
// b634 (owner round-52), REWORKED b648 (owner round-53): the shrike's charm is a FEAR AURA, not
// a kill trigger. Every rabble monster that can SEE the wearer rolls as its action comes up:
// SHRIKE_FREEZE_PCT% it locks where it stands for a beat (the old Aegis/Medusa terror -- it is
// the never-set Monster::fearFrozen that drives the announcement), and a further SHRIKE_FLEE_PCT%
// it breaks and runs for SHRIKE_FLEE_MIN..MAX actions. One roll, so the two never stack on the
// same beat. Guardians, the boss, shades and friendlies have no such nerves (the stomping boots'
// exclusion list).
#define SHRIKE_FREEZE_PCT 10
#define SHRIKE_FLEE_PCT 10
#define SHRIKE_FLEE_MIN 1
#define SHRIKE_FLEE_MAX 2
// b654 (owner round-53: "I like the concept, but it doesn't make any sense for a pickaxe to be
// able to see further"). The b642 clairvoyant radius is GONE. The pick learns the stone the only
// way a pick can: by hitting it. Every swing that opens a tile also reads the faces AROUND that
// tile out to MINER_FACE_RADIUS -- what the miner feels through the haft and hears in the ring of
// the blow. Layout only, remembered-map only, so a tunnel tells you where it is going one swing
// at a time and never what is standing there. Digging is a decision you make WHILE digging.
#define MINER_FACE_RADIUS 2
// ...and the ring of the coiled serpent's coiled strike now finds the vital this much more often,
// on top of the damage it already adds.
#define SERPENT_COIL_CRIT_PCT 33
#define FROZEN_HEART_DMG_TRIP 20 // one foe's cumulative damage must EXCEED this to trip -- once per foe
#define FROZEN_HEART_HP_FLOOR 10 // auto-activates once per floor when HP falls to <= this
// Batch 336 (owner: replace the b259 trio -- the bloodstone, the bulwark and the thorns
// never earned their keep, and Turtonator owns thorns now). The coiled serpent: an action
// that neither moves nor swings COILS the ring, the next blow bites +SERPENT_STRIKE_PCT%
// (blade and bow, spent on the strike), and a step uncoils it. The duelist's locket:
// +DUELIST_EVA_PCT evasion against melee while EXACTLY one live foe is within reach. The
// fletcher's ring: FLETCHER_SAVE_PCT% of loosed shots are not spent (knives excluded).
#define SERPENT_STRIKE_PCT 40
// b573 (owner round-45 #25): the boots of the unmoved sharpen the aim of one who HOLDS ground --
// stood still more than one action (PC::stillTurns > 1) they add this flat accuracy (the coiled
// serpent's stand-your-ground idea as an accuracy staple, deliberately less punchy than a strike).
#define BOOTS_UNMOVED_ACC 25
// b636 (owner round-52): the boots of the unmoved are the buffed half of the boots pair -- the
// same planted stance (stillTurns > 1) that steadies the aim now also braces the guard.
#define BOOTS_UNMOVED_BRACE 5
// b777 (owner round-71 #5): THE MISTWALK. b746 built the Mistwalker's mantle on stillTurns -- stand
// for two actions, the next blow finds nobody -- which the owner has since called what it is: a
// simple wait-in-place, and a third item reading the same counter as the boots of the unmoved and
// the bastion plate. The mantle walks now, as its name always said it did. It arms by BREAKING
// CONTACT: an action that MOVES you out of the reach of a foe that had you leaves your outline
// standing in the haze, and it holds for this many of your actions or until a blow eats it. That
// makes disengaging -- normally the most punished thing you can do in a melee -- the exact thing
// this cloak is for, and it cannot be farmed by standing anywhere.
#define MIST_HAZE_TURNS 2
// b794 (owner round-76): the KITING hole -- "every step backwards refreshes a free dodge", so a
// player any faster than their foe could back away forever and eat nothing. A haze a blow has
// actually SPENT now costs this many player actions before contact-breaking arms a fresh one
// (maintaining an unspent haze stays free -- the mantle still loves a clean disengage). At the
// mantle's pace band this makes the kiter eat roughly every second exchange instead of none.
#define MIST_REARM_ACTIONS 5
// ...and the soft-soled boots are the new rung: a foe that has NOT noticed the player yet only
// catches on within this many tiles, whatever its vision range or the room it shares. An aware
// foe tracks normally -- the boots buy the opening, not the fight.
#define SOFTSOLE_NOTICE_RANGE 4
// b577 (owner round-45 #7): the skirmisher's greaves build MOMENTUM -- every step taken while a
// monster is aware AND within SKIRMISH_COMBAT_RANGE adds a stack (cap SKIRMISH_STACK_MAX); a turn
// the player does NOT move sheds one. Each stack = +1 melee & +1 ranged attack SPEED and
// +SKIRMISH_DMG_PER melee damage. A fighting-in-motion buff, shown blue+'!' (the #8 convention).
#define SKIRMISH_STACK_MAX 6
#define SKIRMISH_DMG_PER 2
#define SKIRMISH_COMBAT_RANGE 10
#define DUELIST_EVA_PCT 20
#define DUELIST_DUEL_DMG 10  // b576 (#32): ...and this much flat MELEE damage while the duel holds
#define FLETCHER_SAVE_PCT 30
// Cavalier's greaves (batch 106, replacing Hermes' Debt -- owner: "I don't like their
// concepts... best to fully replace"): the tourney CHARGE. CHARGE_MIN_STEPS consecutive
// grounded strides down ONE straight line put the body's momentum behind the next landed
// sword-arm blow (+CHARGE_BONUS_PCT%, and b258: +CHARGE_RAMP_PCT% more per stride PAST the
// minimum -- the longer the gallop, the harder the crash). Batch 258 (owner) also retired
// b241's off-line-swings-keep-it rule: ANY action that isn't the next straight stride --
// a turn, a wait, a verb, an off-line swing -- drops the charge on the spot (postlude
// check via g_chargeStride; TurnHandler counts, attack-mods spends).
#define CHARGE_MIN_STEPS 2 // b637 (owner round-52): was 3 -- the coconut halves' buff. Three
                           // straight grounded strides is a line most floors never offer; two
                           // makes the gallop a thing you can actually reach in a corridor.
#define CHARGE_BONUS_PCT 50
#define CHARGE_RAMP_PCT 1
// Batch 315 (owner): the JOUST. A foe that walks its blow into the teeth of a full
// gallop -- attacking from dead ahead on the charge bearing -- meets the lowered
// shoulder FIRST: the player's charged blow resolves before the foe's swing, the swing
// is cancelled outright, and a survivor STAGGERS (half pace, STAGGER_TURNS). The counter IS the
// charge crashing home (applyPlayerAttackMods spends it), so it can't repeat without
// three fresh strides. The boss and the bloons (mass, not technique) ride through it.
#define CHARGE_JOUST_STAGGER STAGGER_TURNS
// b414 (owner: "the charge hit costs the player nothing"): the crash STUNS the foe
// it lands on -- its next answer (blow, shot, or psychic act) dies unstruck. b621 names it
// what it is: a STUN, Monster::chargeStunned (a stagger halves pace, a stun eats the action);
// boss and bloons exempt, matching the joust. And a couched
// point rewards the true lancer: a piercing or sweeping weapon adds CHARGE_LANCE_PCT%
// more on top of the crash bonus.
#define CHARGE_LANCE_PCT 50
// b733 (owner round-63 #10): THE COUCHED LANCE. A charge carried in on one of the two real
// polearms -- the barbed war pike or the halberd, the only weapons long enough to tuck under an
// arm and run behind -- adds this again on top of CHARGE_LANCE_PCT, and drives the thrust
// CHARGE_COUCH_TILES deep however short the weapon's own pierce rolled (never shorter: a longer
// natural lane keeps its length). A SHADOW BUFF by the owner's spec: nothing announces it, no
// figure is printed, no sidebar line appears. Its ONLY tells are the two asked for -- the lane
// is three tiles, and it lights RED instead of the thrust's usual white (flashPierceLane).
#define CHARGE_COUCH_PCT 50
#define CHARGE_COUCH_TILES 3
// (REAPER_WIND_ACTIONS/REAPER_MOVE_BONUS/REAPER_ATK_BONUS retired b422; the SCYTHE SWEEP /
//  REAPER_CLEAVE_PCT retired b564.) b564 (owner round-45 #27): the reaper's shroud is a
//  KILLER'S VANISHING ACT now. A killing blow melts the wearer out of sight for
//  REAPER_INVIS_TURNS of the player's own actions (updateMonsterAwareness blinds every foe;
//  drawDungeon washes the world white). The next LANDED blow breaks the veil and is a certain
//  sneakstrike (applyMaskSneak). PC::reaperTurns holds the counter (already serialized).
//  b730 (owner round-63 #7): a RANGED kill grants it too -- b564's melee-only gate meant an
//  archer paid the cloak's whole cost (a shot breaks the veil, exactly like a swing) and could
//  never once collect it.
//  b731 (owner round-63 #8): a kill made from INSIDE a running window STACKS -- the remainder the
//  killing blow broke off is added back on top of the fresh grant, so a chain of kills lengthens
//  the veil instead of resetting it to three. There is no cap: the brake is that any blow which
//  lands and does NOT kill ends the window outright.
#define REAPER_INVIS_TURNS 3
// --- batch 107: three owner artifacts -----------------------------------------------
// Partner Pikachu (off-hand pokeball): a FRIENDLY 'p' that heels beside the player.
// 's' commands a thunderbolt at a target within PIKA_ZAP_RANGE of PIKACHU; each hit
// slows the mark 1 speed (boss exempt) and may paralyze it for an action. Monsters he
// zaps hunt HIM for PIKA_AGGRO_ACTIONS; anything he blocks attacks him. He FAINTS at 0
// HP (never dies) and is revived/fed via the artifact key 'a' (a meal heals 2x what the
// same food would restore to the player; he refuses dubious food).
#define PIKA_HP_MAX 100
#define PIKA_SPEED 14         // owner: an NPC -- movement and attack share this one pace
                              // (batch 134 nerfed 15->12; b653 the owner puts it back to 14, since he
                              // now stands his ground instead of kiting everything that breathes)
#define PIKA_ZAP_MIN 12       // owner: retuned 20->12 (a zap hits for PIKA_ZAP_MIN..PIKA_ZAP_MAX)
#define PIKA_ZAP_MAX 20       // owner: retuned 40->20
#define PIKA_ZAP_RANGE 2      // Chebyshev tiles from PIKACHU: adjacent, or one beyond
#define PIKA_PARALYZE_PCT 25
// b580 (owner round-45 #30): feeding Pikachu a hotpot serving while the pot is at a special-meal
// streak passes the CHEF'S SPECIAL to HIM -- for PIKA_HOTPOT_TURNS his thunderbolt hits
// +PIKA_HOTPOT_DMG_PCT% and ALWAYS paralyzes (read live in pikachuZap; PC::pikaBuffTurns).
#define PIKA_HOTPOT_TURNS 10
#define PIKA_HOTPOT_DMG_PCT 50
// b742 (owner round-63 #20): "butcher's gloves should also work with pikachu slow/paralysis."
// The PARALYSIS always has -- it sets Monster::frozen, which monsterHindered reads. The SLOW did
// not, and could not: it is a permanent -1 to the mark's speed with no duration attached, so
// there was no condition to be in. The bolt now also STAGGERS for this many of the mark's actions
// -- the game's own half-pace status, which the 'L' panel already puts into words and the gloves
// already recognise -- so "Pikachu slowed it" is a state the rest of the game can see. The
// permanent speed sap is unchanged and stacks on top.
// b744 (owner round-63 #22): THE CHUG JUG, fed to Partner Pikachu. The jug is the player's own
// +15 attack / +15 defense / 302-500 heal artifact; a partner has always eaten at DOUBLE value,
// so his version is doubled across the board -- and where the player's overheal is thrown away
// against a hard maximum, the partner's RAISES that maximum permanently. Everything below is
// once per run and never expires.
#define CHUG_PIKA_MAXHP 100    // his ceiling doubles, 100 -> 200 (the doubled "overheal")
#define CHUG_PIKA_DMG 30       // 2 x the jug's +15 attack, on every bolt he throws thereafter
#define CHUG_PIKA_DEF 30       // 2 x the jug's +15 defense: a flat cut off every blow aimed at him
#define CHUG_DISCHARGE_RADIUS 10 // the one-off blast the drink sets off, in tiles (the owner's 10x10)
#define CHUG_DISCHARGE_DMG 30    // ...damage to everything inside it, which it also PARALYZES
#define CHUG_DISCHARGE_PARALYZE 2 // ...for this many of each victim's actions
#define CHUG_FLASH_MS 260        // how long the yellow wash of the discharge holds
#define PIKA_ZAP_STAGGER 2
#define PIKA_EVASION_PCT 40   // batch 293 (owner): this % of blows aimed at Partner Pikachu whiff
#define PIKA_FOOD_COST 90     // batch 295 (owner): Henrick's revive-a-fainted-Pikachu bag of food
#define PIKA_AGGRO_ACTIONS 6
#define PIKA_PLACE_RADIUS 8   // 'a'/floor-arrival: how far out to search for open floor to seat the ally
#define PIKA_RETURN_RANGE 2   // batch 126: 'a' recalls a Pikachu standing within this many tiles
// The Glaive Lord's Quartet (ranged): three glaives ORBIT the player -- once per player
// action every adjacent grounded foe is shaved for a flat GLAIVE_HALO_DMG (batch 121:
// owner set it flat 10; the orbit VISUAL skips the four corners but the shave still lands
// there) -- and the fourth THROWS ('r'): lane-traced to the first body, then bouncing
// victim-to-victim by the GLAIVE'S OWN sight (Bresenham, walls only -- independent of the
// player's vision) within BOUNCE_RADIUS until none are fresh, animating past every body
// the player can see and falling where the last one stood as "Fallen glaive".
#define GLAIVE_HALO_DMG 20 // batch 163 (owner): 10 -> 20 -- the orbit hits harder now that the
                           // Quartet locks you out of a shield (no turtling behind the glaives)
#define GLAIVE_BOUNCE_RADIUS 5
#define GLAIVE_RECALL_RANGE 3 // batch 129: within this many tiles the fallen glaive answers 'a' (a turn)
#define GLAIVE_BODY_BEAT_MS 60 // b251: the spark's dwell ON each body it strikes (the b121 beat).
// b277 (owner): every body the THROWN glaive cuts (and survives) keeps bleeding --
// maxHP/GLAIVE_BLEED_DIVISOR per action (min 1, cap GLAIVE_BLEED_CAP: 300+ HP bleeds
// 10/turn, 150 HP bleeds 5, linear) for GLAIVE_BLEED_TURNS actions. Transient like the
// poison dagger's venom; the recall carve stays clean.
// b719 (owner round-62 #5): the gash NEVER STACKS. A second glaive into an already-bleeding body
// restarts these GLAIVE_BLEED_TURNS at the same per-action toll -- it does not add turns, and it
// does not add toll (both fields are assigned, and the toll comes off spawnHP, which never moves).
// b783 (owner round-75): "nerf damage and bleed on glaive lord slightly" -- divisor 30 -> 36,
// cap 10 -> 8 (a 300-HP body now bleeds 8/turn, was 10; a 150-HP body 4, was 5). The throw's
// own die came down in GameData at the same time.
#define GLAIVE_BLEED_TURNS 4
#define GLAIVE_BLEED_DIVISOR 36
#define GLAIVE_BLEED_CAP 8
// b560 (owner round-45): a Roman breastplate's DEFENSE is derived from the player's own melee
// damage -- "the best defense is superb offense". b729 (owner round-63 #6, "nerf roman
// breastplate defense to 1/3 of attack"): the divisor was 2 and is now 3. It had been climbing
// with every damage buff the plate itself received (b635 raised its own melee die, which raised
// the guard drawn off it), so the offence-into-defence loop was compounding.
#define ROMAN_DEF_DIVISOR 3
                               // In a packed horde the bodies are ADJACENT -- the legs between them
                               // have no cells to draw -- so this beat alone paces the ricochet;
                               // at the leg dwell (34ms) a 16-body chain blurred past in half a second.
// The XXL Hotpot Bowl (food artifact, carried): every edible picked up goes into the pot
// (2 servings each; smoke bombs, draughts and the Chug Jug are not food). Batch 257 (owner):
// the pot is ONE BROTH -- potServingVal[0] holds the pooled bank and every ladle draws the
// AVERAGE (no lurching from a 33 HP cheeseburger serving to a 130 HP potion serving). The
// b172 dilution complaint stays answered by CONSERVATION: each food adds exactly its own
// rolled worth, the pot's total never changes shape, only its spread. Picking the BOWL
// itself up sweeps the pack's meals straight into the broth (potSweepPack). It holds at
// most POT_SERVINGS_CAP servings (further food just stays in the pack), and it refuses food
// that rolls a negative heal (Dubious finds no longer sour the broth -- they never enter it).
// Serving heal = that serving's own value x (100 + bonus)%; the bonus starts at BASE and
// grows STEP per food added since the last sitting (eating resets it). The STREAK at a sitting also
// decides a special-meal TIER (batch 146): CHEF (2 in a row) = one random stat x1.5 for 10
// turns; CRITIC (4) = two stats x2 for 20; RATATOUILLE (6) = all four x2.5 for 40. potBuffKind
// is a BITMASK of the surged stats and potBuffPct the size. 'a' also dumps one serving on an
// adjacent foe: HOTPOT_DUMP_TICKS fire ticks, each dealing what that serving would have healed.
#define HOTPOT_BASE_BONUS_PCT 50
#define HOTPOT_BONUS_STEP_PCT 25
#define HOTPOT_CHEF_STREAK 2
#define HOTPOT_CRITIC_STREAK 4
#define HOTPOT_RATA_STREAK 6
#define HOTPOT_CHEF_PCT 50
#define HOTPOT_CRITIC_PCT 100
#define HOTPOT_RATA_PCT 150
#define HOTPOT_CHEF_TURNS 10
#define HOTPOT_CRITIC_TURNS 20
#define HOTPOT_RATA_TURNS 40
#define HOTPOT_DUMP_TICKS 4
#define POT_SERVINGS_CAP 12 // batch 172; b484 (owner round-37) 20->12: the pot's brim -- 6 foods' worth of servings
// The serialized per-serving-value array keeps its ORIGINAL length so the save layout is stable
// even as the gameplay brim (POT_SERVINGS_CAP) changes -- since b257 only slot [0] is used (the
// pooled bank), the extra slots are vestigial but must stay in the byte stream (b496: b484's cap
// cut would otherwise have shortened the save record and broken every vl/v45 file).
#define POT_SERVING_VAL_SLOTS 20
// b500 (owner round-38: "hotpot servings should weigh the player down some"): each simmering
// serving (good broth OR super-evil soup) rides as this much CARRIED weight -- a brimful 12-serving
// pot is 48 carried, ~-2 march speed after the CARRY_WEIGHT_PCT halving and the /12 divisor, and it
// eases a point at a time as you ladle it back down. A full bowl of soup is real freight to lug.
#define POT_SERVING_WEIGHT 4
// b496 (owner round-37): dumping Dubious food into the hotpot. 75% it RUINS servings; else it
// curdles the top layer into SUPER-EVIL SOUP -- inedible (eat it and it bites back), but ladled
// onto a foe it scalds for DOUBLE, or sloshed on the floor it lays a corrosive 2x2 hazard field.
#define EVIL_SOUP_MAKE_MIN 1
#define EVIL_SOUP_MAKE_MAX 2
#define EVIL_SOUP_EAT_DMG 20    // eating a serving of super-evil soup on purpose
#define EVIL_FIELD_DMG 10       // the sloshed field's per-turn damage
#define EVIL_FIELD_TURNS 5      // how long a sloshed field lingers
#define EVIL_FIELD_MAX 32       // max hazard tiles tracked at once

// --- Batch 109 (owner spec): five artifacts ---------------------------------------------
// Shield-bubble armor (SSBU): a SHIELD_BUBBLE_MAX-point pool eats ALL incoming attack
// damage first -- but only while RAISED (batch 111, owner rework: 'a' toggles the bubble
// up/down like a real Smash shield). It regrows SHIELD_BUBBLE_REGEN per action ONLY while
// lowered (after SHIELD_BUBBLE_CALM actions without taking a hit). A hit caught on the
// raised bubble locks it up BUBBLE_STUNLOCK_PCT% of the time -- shieldstun: the next
// toggle-off is refused. Draining it to 0 POPS it: "you see stars" -- stunned
// SHIELD_BUBBLE_STUN actions, any braced off-hand shield clatters down with it, and the
// bubble reboots at FULL (lowered) when the stun lifts. Owner (SSBU): a RAISED bubble also
// bleeds SHIELD_BUBBLE_HELD_DECAY per action on any turn it ISN'T struck -- holding it up
// forever shrinks it, and running it dry that way breaks it exactly like a fatal blow.
// b752 (owner round-65): "The player can attack from behind the shield-bubble - that's what makes
// it special. Decrease shield capacity to 40 damage and implement the parry. Decrease shieldstun
// odds to 1/3 and make it so that the player cannot attack while in shieldstun."
// The owner rejected this concept in round 1 for the right reason -- "defense you can't attack
// through wastes turns" -- and it shipped anyway as a passive pool with a toggle. Four changes make
// it a timing verb instead:
//   FIGHT FROM INSIDE IT. Melee already worked; b281's "the film that stops their arrows stops
//     yours too" is retired, so 'r' fires from inside as well. THAT is the identity.
//   THE POOL IS SMALLER (75 -> 40). It was sized as an HP bar; it is a shield now.
//   THE PARRY. Lowering the bubble on the beat a blow lands is a PERFECT SHIELD: the attacker
//     staggers and the bubble refunds exactly what it just spent. Both pieces of state it needs
//     already existed (bubbleStruck marks "caught a blow since your last action", and the drop is
//     already free). Mistime it and you have simply dropped your guard.
//   SHIELDSTUN IS THE COST, and a real one (75% -> 33%): while locked, the drop is refused AND no
//     attack of any kind comes out. So the bubble buys a turn of safety you can fight through, and
//     one caught blow in three takes that turn away entirely.
#define SHIELD_BUBBLE_MAX 40  // b232 (owner): 50 -> 75; b752 (owner): 75 -> 40
#define SHIELD_BUBBLE_REGEN 2
#define SHIELD_BUBBLE_CALM 3
#define SHIELD_BUBBLE_STUN 4
#define SHIELD_BUBBLE_HELD_DECAY 2
#define BUBBLE_STUNLOCK_PCT 33 // b752 (owner): 75 -> 33 -- "1/3"
// Kirby's Tablecloth: 'a' beside a monster weak enough to die to one melee blow SWALLOWS
// it (no kill credit, no bounty -- it is simply gone) and copies its power if it has one.
// One copied power at a time; a new swallow with a power replaces the old.
#define CAPE_RUST_STEP 5      // rust-wight power: target EVASION shredded per landed blow
#define CAPE_BRUTE_PCT 50     // ogre/troll power: +power AND -accuracy, both this %
#define CAPE_CRIT_PCT 15      // dark elf / dire shade power: flat crit chance on top
#define CAPE_EVA_PCT 15       // wisp / wraith knight power
#define CAPE_DEF_BONUS 15     // stone golem / titan power
#define CAPE_MOVSPD_BONUS 4   // hunting horror power
#define CAPE_ATKSPD_BONUS 4   // Bruce Willis power
#define CAPE_RNGSPD_BONUS 4   // SpongeBob power
#define CAPE_DMG_BONUS 15     // grass mud horse power (melee)
#define CAPE_RNGDMG_BONUS 15  // C++ program power (ranged)
#define CAPE_ALLSPD_BONUS 2   // amazon lich queen power (all three paces)
#define CAPE_ARROWS_GRANT 5   // skeletal archer: instant special arrows (random types)
#define CAPE_GOLD_GRANT 250   // Donald Trump: instant gold
#define CAPE_DASH_DIST 3      // assassin power: 'a' with no adjacent foe = a straight dash
// b352 (owner: "add appropriate cape effects for the newer strong monsters"): the b180+
// species get powers of their own -- the razorfiend's arrow-weave, the gorecrow's eye for
// the wounded, the strangler's slowing grip (the pit viper simply joins the venom line).
#define CAPE_REFLEX_PCT 25    // razorfiend power: chance to slip incoming arrows/bolts
#define CAPE_EXEC_PCT 25      // gorecrow power: bonus damage % vs foes below half HP
#define CAPE_GRIP_STEP 2      // pale strangler power: target SPEED sapped per landed blow
#define CAPE_GRIP_SPEED_FLOOR 5 // ...but a grip can only slow a thing so far
// b327 (owner): the tablecloth's table manners. The b278 share (half the swallowed
// monster's remaining HP, uncapped) let big swallows read as full heals -- now it feeds
// CLOTH_FEED_PCT% capped at CLOTH_FEED_CAP. Handing it the Chug Jug's juice (poured at
// consume time; the jug then chugs one turn shorter for HALF its healing/effects) turns
// the cloth SHINY forever: the feed climbs to CLOTH_SHINY_FEED_PCT% with the cap GONE,
// and every copied power (capeAmp) runs DOUBLE -- except the ogre-power's accuracy
// malus, which stays single (doubling a self-penalty is no gift). With the XXL Hotpot
// in the pack the cloth "holds" it: everything the pot gives runs +CLOTH_HOTPOT_BONUS_PCT%.
#define CLOTH_FEED_PCT 25
#define CLOTH_FEED_CAP 20
#define CLOTH_SHINY_FEED_PCT 75
#define CLOTH_HOTPOT_BONUS_PCT 10
// The Sensei's Wraps: +1% damage per landed hit, cap COMBO_CAP_PCT, reset ONLY by a miss;
// any hit past the first in the same action (sweep/pierce/cleave) lands +COMBO_MULTI_PCT%.
// b279 (owner): FLOW sharpens the EYE now, not the arm -- +1% crit per 2 combo
// (playerCritPct), replacing the b201 +1-attack-speed-per-5 rider.
#define COMBO_CAP_PCT 50
#define COMBO_MULTI_PCT 25
// The Ring of the Great Library: kills WHILE WORN are catalogued by monster CLASS (stacks cap
// LIB_STACK_CAP). LIB_SPEC_KILLS kills of one special-effect species (venom/corrosion/death-burst)
// catalogs its trick -- the player then avoids it entirely.
// b755 (owner round-65): "implement this as you said; be creative with the counter-verbs - not just
// an 'anti' button that directly opposes it."
// WHAT IT WAS: five stat sticks in a trench coat. Each stack gave +5 damage, +5 accuracy, +5
// defense, +5 evasion and +1 to both arm speeds against the class -- so a full card was +25 to five
// separate numbers, applied at eleven scattered call sites. Two problems beyond the dullness. It was
// the LARGEST HIDDEN TERM in the player's real defense: LIB_DEF_STEP is invisible to
// scaleBossToPlayer, which solves the depth-9 boss's damage against worn defense alone. And it made
// the ring's fantasy -- a ring that has READ ABOUT the thing in front of you -- express itself as
// arithmetic the player never sees.
// WHAT IT IS: A LEDGER YOU SPEND. The collection loop is untouched (kills, per class, capped, the
// same identify line). A FULLY CATALOGUED class grants one VERB against that class instead of
// numbers -- a new capability, deliberately NOT the negation of what the class does:
//   VERMIN       a killing blow carries into another adjacent one. You know where the next is.
//   TANK         your FIRST blow of a fight finds the joint -- it staggers (once per body).
//   ASSASSIN     you read the lunge: a dash lands where you expected it, and it arrives ROOTED.
//   STALKER      you feel it back -- a catalogued stalker shows through stone, wherever it is.
//   SPECTER      your blow makes the dead SOLID for a few actions: while bared, ITS blows stop
//                passing through your armor. (Its own offense, not your damage.)
//   SHARPSHOOTER you CATCH the shot -- and the arrow goes in your quiver.
//   HAZARD       once per body, the rider it lands rebounds onto the hazard instead.
// LIB_DMG_STEP and friends are retired outright; nothing hidden is left in the defense curve.
#define LIB_STACK_CAP 5
#define LIB_SPEC_KILLS 3
#define LIB_VERB_BARE_TURNS 3   // SPECTER: actions a struck specter stays solid
#define LIB_VERB_ROOT_TURNS 1   // ASSASSIN: actions a read lunge arrives rooted for
// (LIB_DMG_STEP / LIB_ACC_STEP / LIB_DEF_STEP / LIB_EVA_STEP / LIB_SPD_STEP retired b755 --
//  a full card is a verb now, not five numbers. b583's "a mastered class cannot dodge you"
//  is retired with them: that was an anti-button, exactly what the owner asked to avoid.)
// Nell's CO Charm (Advance Wars): a CO_POINTS_MAX-point meter -- every CO_KILLS_PER_POINT
// kills is a point, every CO_HP_PER_POINT damage taken is a point. At full, 'a' fires the
// CO POWER: x1.5 EVERY stat for CO_POWER_TURNS actions. Nell's super luck rides passively:
// crit chance is a FLAT CO_CRIT_FLAT% worn (CO_CRIT_FLAT_ACTIVE% mid-power).
// Batch 243 (owner): the rally cry is FREE (no turn) and mends CO_POWER_HEAL on the spot;
// the meter charges faster (1 kill per point, damage chunks a flat 10 -- no longer scaling
// with max HP, so a big health pool doesn't slow the meter); flat crit 40 -> 33.
#define CO_POINTS_MAX 10
#define CO_KILLS_PER_POINT 1
#define CO_HP_PER_POINT 10
#define CO_POWER_TURNS 10
#define CO_POWER_PCT 50
#define CO_POWER_HEAL 25
#define CO_CRIT_FLAT 33
#define CO_CRIT_FLAT_ACTIVE 50
// --- Batch 112 (owner spec): Spikeweed Shoes (PvZ) --------------------------------------
// Every tile the wearer WALKS OFF sprouts a SPIKEWEED (red floor): the first non-player
// body to walk over it takes SPIKE_WEED_DMG. WAITING SPIKE_ROCK_WAIT consecutive actions
// on one tile hardens it into a SPIKEROCK (yellow floor, SPIKE_ROCK_DMG). Both wither
// after SPIKE_TTL player actions. TELEPATHS sense the hungry ground and path around it;
// ASSASSIN-class monsters (the dashers) land on it hard -- SPIKE_ASSASSIN_MULT x damage.
// 'a' plants a POTATO MINE (once per floor) under the wearer: arms in MINE_ARM_TURNS,
// undetectable even to telepaths, and the first monster to step on it sets off a
// MINE_RADIUS-tile blast for MINE_DMG -- the wearer included if they stand in it.
// The shoes drag the march (catalog SPEED -2). All spike state is TRANSIENT: stair
// travel or a load clears the field (the plants only live 10 actions anyway).
#define SPIKE_NONE 0
#define SPIKE_WEED 1
#define SPIKE_ROCK 2
#define SPIKE_WEED_DMG 15      // b244 (owner): 10 -> 15
#define SPIKE_ROCK_DMG 35
#define SPIKE_TTL 10           // player actions a plant lives
#define SPIKE_ROCK_WAIT 2      // consecutive same-tile waits that harden a spikerock
#define SPIKE_ASSASSIN_MULT 2  // dasher-class monsters take double spike damage
#define MINE_ARM_TURNS 2
#define MINE_DMG 50
#define MINE_RADIUS 3
// --- Batch 113 (owner spec): four named artifact guardians ------------------------------
// Gutsu (the Sensei's Wraps): attacks in GUTSU_BURST_MIN..MAX-hit bursts; every landed
// hit +1 to his running combo modifier, every miss -1 (clamped [0, GUTSU_COMBO_CAP]).
// He starts at about half an attack-guardian's power -- the combo is the fight.
#define GUTSU_BURST_MIN 2
#define GUTSU_BURST_MAX 4
#define GUTSU_COMBO_CAP 20
// b758 (owner round-65, "implement this" on Gutsu): the burst is INTERRUPTIBLE. His artifact IS a
// combo meter -- so his fight has to teach "break the chain / protect your chain", and an
// uninterruptible flurry taught neither. A STAGGER landed mid-burst ends it on the spot and dumps
// his accumulated combo to zero. He also winds up: the beat before a burst says so, so there is
// something to answer rather than something to survive.
#define GUTSU_WINDUP_TELL 1        // his guardState2 marker: a burst is coming next action
// b758 (the ronin shade): the owner likes the stance-reading version and asked for a RANGED mode --
// "after one ranged attack it will cut the next one out of the air and advance 2 tiles towards you".
#define RONIN_CUT_ADVANCE 2        // tiles it closes as it slices the second shaft out of the air
// b758 (Gary): ONE Full Restore, spent on Blastoise at a readable threshold -- and only one, so
// bursting Blastoise past the line in a single blow DENIES it. A burst loadout gets a real,
// discoverable reward; a chip loadout pays for the privilege.
#define GARY_RESTORE_HP_PCT 33     // he reaches for it when Blastoise falls under this % of spawn HP
#define HYDRO_PUMP_RANGE_BONUS 1   // owner: "give blastoise +1 range on hydro pump"
// Meta Knight (Kirby's Tablecloth). Batch 645 rework (owner round-53): the MACH TORNADO is
// RETIRED -- the whirlwind is gone entirely. What is left is the Dimensional Cape, a BULLET
// HELL phase, and a duel you cannot walk out of.
//   DIMENSIONAL CAPE -- he wraps his cape and reappears next to the player. Fires when a shield
//   is RAISED within MK_TELEPORT_DIST ("guarding is useless", reappears behind the brace); when
//   the player runs for the EDGE of his sight (dist >= visionRange - MK_EDGE_CAPE_MARGIN) it is
//   GUARANTEED and lands directly behind them; otherwise, while the player is not adjacent, at
//   MK_CAPE_PCT_PER_TILE% per tile of distance per turn. His blows crit MK_CRIT_PCT%.
//   BULLET HELL -- after the player lands MK_HITS_TO_BULLET blows on him he capes out to
//   MK_BULLET_DIST tiles (never into a corridor: he wants the room) and opens the barrage.
//   b662 (owner round-54): EVERY MK_HITS_TO_BULLET blows, for the whole duel -- the tally resets
//   with each close, so the fight cycles blade -> knives -> blade. One blow that takes HALF his
//   spawn HP fills the tally by itself and opens it early (applyPlayerAttackMods).
//   b647 (owner round-53): the barrage is a REAL-TIME PHASE, not a turn stance. It runs on the
//   wall clock from the moment it opens -- a VOLLEY every MK_VOLLEY_GAP_MS whether the player
//   has moved or not -- and it closes on its own after MK_HELL_MS of real time or once
//   MK_HELL_KNIVES have been thrown, whichever comes first. His own queue turns during it are
//   spent holding the ground; landing MK_HITS_TO_BULLET more blows opens it again. The knives
//   are NOT turn-order entities: each advances one tile every mkKnifeStepMs() of WALL CLOCK
//   (tickMetaKnives, driven by the input-idle tick), for up to MK_KNIFE_RANGE tiles, and one that
//   reaches the player takes MK_KNIFE_DMG_PCT% of his raw damage die straight off their HP --
//   b662 (owner round-54): TRUE damage. No evasion read, no armor mitigation; the only way to
//   answer a knife is to not be standing where it is going. Two knife patterns: an aimed FAN and
//   a DRILL RUSH stream down one lane (b671: the 8-ray sword-beam ring is DELETED -- it was
//   scenery). b669 (owner round-55): MK_SCATTER_PCT of every volley's knives are aimed at the
//   GROUND around the player rather than at them. Closing to arm's reach is the answer --
//   adjacent, he duels normally.
//   THE THREE BEATS (b671, owner round-55) -- guardState2 counts the barrages he has OPENED, and
//   the count picks the shape: 1 = knives, 2 = GROUND ERUPTIONS, 3 = both alternating, then round
//   again. An eruption is an arena tile that flashes red twice (MK_ERUPT_FLASH_ON/OFF_MS) and
//   goes up; a wave lights MK_ERUPT_PER_WAVE tiles within MK_ERUPT_RADIUS of the player, the one
//   underfoot MK_ERUPT_ON_PLAYER_PCT of the time, and never all of them -- an out is guaranteed.
//   Same wall clock as the knives (tickMetaErupts), same TRUE damage (MK_ERUPT_DMG_PCT).
//   Nothing INSIDE the phase asks for a keypress (msgSetNoGate): the world is moving, and a
//   "(press a key)" hold while knives fly is a hold on the player's own hands. The two EDGE beats
//   are the exception (b666) -- a keypress starts the phase, and a beat of held input ends it.
//   b670 (owner round-55): that end beat waits for the last knife to LAND (mkHellFreezePending);
//   through the tail the player plays on and Meta Knight stands still. b690 (owner round-57): and
//   the beat is no longer a TIMED freeze but a 'y'/Enter ACKNOWLEDGEMENT -- a second of dead keys
//   reads as a hang, where a prompt reads as a prompt (MK_HELL_COOLDOWN_MS retired).
//   THE JAR OF SAND is the one brake: while its freeze burns, the knives fly at half speed
//   (mkKnifeStepMs) and he himself wades at half pace -- slowed, never stopped (b646).
//   THE ARENA (b663, owner round-54) -- his room is at least MK_MIN_ROOM_AREA square tiles (a
//   MK_CHAMBER_H x MK_CHAMBER_W pocket is carved on a floor of closets) and its bounds are held
//   on the Dungeon (mkArena*). The moment the player steps inside it, the whole arena lights
//   PERMANENTLY -- no dark corner to read a lane from, and it stays lit after he falls -- and
//   it seals: a step out into the corridor is answered by the cape, which puts the player back
//   on a random open arena tile. The SEAL ends with him (a corpse throws no cape, and the floor
//   has to stay finishable); the light does not. b668 (owner round-55): the walls hold HIM too --
//   no cape and no ordinary step (calculateNextCell) may put him outside the bounds. b672: and
//   while the duel runs, every monster OUTSIDE the arena silently forfeits its turns.
//   NO ESCAPE -- a smoke bomb blinds him for exactly one action, then his cape's great gust tears
//   it away; and no tempo effect (stagger, slow, root, stun -- see mkShrugsOffTempo) touches him.
#define MK_TELEPORT_DIST 2
#define MK_ENGAGE_DIST 2             // b692 (owner round-57): after his entrance he STANDS -- no
                                     // cape, no step, no barrage -- until the player closes to
                                     // this. The approach is the player's to make; his entrance
                                     // says as much, and the AI used to break the promise on its
                                     // very first turn. Latches on Monster::mkEngaged.
#define MK_CRIT_PCT 10
#define MK_CAPE_PCT_PER_TILE 10      // cape-behind chance per tile the player is away, per turn
#define MK_EDGE_CAPE_MARGIN 1        // within this of his vision edge, the cape-behind is CERTAIN
#define MK_HITS_TO_BULLET 2          // player blows landed on him before the barrage opens
#define MK_BULLET_DIST 5             // tiles away he reappears to open it (room tiles only)
#define MK_MIN_ROOM_AREA 48          // b663 (owner round-54): his arena, 48 square tiles, carved if none
// b767 (owner round-67 #9): AREA was the only gate, and area has no SHAPE. The owner's duel was
// fought in rows 19..21 x cols 25..40 -- 48 tiles, and three rows tall. A FAN is the centre lane
// plus one either side, so fired along the long axis of a 3-row room it covers every row the
// player can stand in: the knives were not merely hard to dodge, there was no tile to dodge to.
// An arena must now be at least this many tiles in BOTH dimensions, so a 3-lane fan always leaves
// a row outside it. The 7x7 carve fallback already satisfies this.
#define MK_MIN_ROOM_DIM 5
// ...and he takes the CENTRE of it, never closer than this to any edge -- a spawn on the boundary
// row let the owner stand in the corridor outside and melee him for 328 damage before the arena
// had ever been entered (b767, owner round-67 #8).
#define MK_SPAWN_EDGE_MARGIN 2
#define MK_CHAMBER_H 7               // ...the carved fallback pocket (7x7 = 49)
#define MK_CHAMBER_W 7
#define MK_KNIFE_MAX 64              // knives tracked in flight at once (transient, unsaved)
#define MK_KNIFE_RANGE 14            // tiles a knife flies before it spends itself
#define MK_KNIFE_STEP_MS 147         // WALL-CLOCK ms per tile of flight (b647: 110, -25% speed)
#define MK_JAR_SLOW_PCT 50           // ...halved again while the jar of sand's freeze burns
#define MK_HELL_MS 7000              // b647: real time the barrage runs before it closes itself
#define MK_HELL_KNIVES 30            // ...or the knives it spends, whichever comes first
#define MK_HELL_MIN_DIST 3           // b665: a cape thrown DURING the barrage lands no closer than
                                     // this -- point-blank knives cannot be dodged, and a landing
                                     // inside arm's reach turns the phase back into a melee trade
#define MK_VOLLEY_GAP_MS 750         // wall-clock gap between volleys (no relation to player turns)
#define MK_HELL_LEADIN_MS 350        // the beat between the cape landing and the first volley
// (MK_HELL_COOLDOWN_MS retired b690: the closing beat is a 'y'/Enter prompt, not a timed freeze.)
                                     // keys mashed to dodge knives must not spend as real turns
#define MK_KNIFE_DMG_PCT 28          // a knife bites this % of a normal Meta Knight blow
// b767 (owner round-67 #9: "meta knight's knives do too much damage"). Was 40. Measured off the
// owner's own repeated save-state duels: 44 knives landed for 21..25 each against a 200 maxHP
// player -- 11.5% of the pool per knife, ~2.9 landed per barrage, and 15 of the 44 were the blow
// that killed them. A knife is TRUE damage by design (b662: no dodge, no armour -- the answer is
// not to be standing there), which is exactly why its SIZE is the only dial it has. At 28 a knife
// costs ~8% of that pool. Note this lands on top of MK_MIN_ROOM_DIM: in the 3-row arena those
// duels were fought in, the fan covered every row the player could stand in, so a large share of
// those 44 were knives no amount of footwork could have avoided.
#define MK_FAN_KNIVES 3              // the aimed fan: centre lane + one either side
// (MK_RING_KNIVES retired b671: the 8-ray sword-beam ring is deleted -- see mkVolley.)
#define MK_DRILL_KNIVES 4            // the drill rush: this many down ONE lane, staggered
#define MK_DRILL_GAP_MS 420          // ...the launch gap between them. b669 (owner round-55): was
                                     // 130, which is under one MK_KNIFE_STEP_MS -- the stream
                                     // arrived nose-to-tail and a first hit meant all four. This
                                     // is ~3 tiles of daylight: a window a hand can actually use.
#define MK_SCATTER_PCT 40            // b669: knives aimed at the GROUND around the player, not at
#define MK_SCATTER_TILES 2           // ...them -- this % of them, up to this many tiles off
// b671 (owner round-55): the GROUND ERUPTION, and the three-beat duel it belongs to. Barrage 1
// is knives, barrage 2 is eruptions, barrage 3 is both, and the cycle repeats (the count lives
// in guardState2). An eruption is a tile of the arena floor that flashes red TWICE and then goes
// up; the warning is a full second of real time, which is a beat a hand can use.
#define MK_ERUPT_MAX 96              // tiles fusing at once (transient, unsaved). b703: 32 was
                                     // sized for a 5x5 ring; a wave now takes a share of a whole
                                     // arena and two waves overlap, so the ceiling has to clear
                                     // half a large room or the second wave silently lights nothing
#define MK_ERUPT_PER_WAVE 6          // ...the floor of a wave, and the whole of one with no arena
// b703 (owner round-58 #8: "if the player moves in a circle around meta knight fast enough during
// bullet hell, it's a free dodge on everything"). The cause is that the barrage is paced by the
// WALL CLOCK while the player's footwork is not -- a movement key resolves the instant it is
// pressed, so a mashing player takes many steps inside one ~700ms fuse. Every threat in the phase
// was aimed at where they WERE, and a stale aim is free to outrun. Two answers, one per weapon.
// The eruption stops being a ring around the player and takes the ARENA: a wave lights this share
// of the room's open floor, so there is no "away" to run to and the pattern has to be READ.
#define MK_ERUPT_ARENA_PCT 25
#define MK_ERUPT_RADIUS 2            // the fallback ring, used only when the floor has no arena rect
#define MK_ERUPT_ON_PLAYER_PCT 70    // ...with the tile underfoot lit this often: standing still
                                     // is the one answer the eruption always refuses
// ...and the knives LEAD. A knife thrown at a moving player's own tile is dodged by continuing to
// move; this share of them is aimed MK_LEAD_TILES ahead down the player's last step instead, so a
// steady circle throws you into the lane rather than out of it. Deliberately not all of them: a
// barrage that only ever leads is dodged by standing still, which is the bug the other way round.
#define MK_LEAD_PCT 45
#define MK_LEAD_TILES 2
#define MK_ERUPT_FLASH_ON_MS 200     // the warning: lit, dark, lit, dark, THEN it goes up
#define MK_ERUPT_FLASH_OFF_MS 150    // b691 (owner round-57): was 300/220 -- a 1040ms fuse gave
                                     // the player a full second to stroll off the tile, so the
                                     // eruption asked nothing. 700ms base, and the ramp below
                                     // pulls it to ~420ms by the end of a barrage.
#define MK_ERUPT_BOOM_MS 220         // how long the blast itself stays on the frame
#define MK_ERUPT_DMG_PCT 70          // a blast takes this % of a Meta Knight blow -- TRUE damage,
                                     // like his knives: the floor is not parried
#define MK_ERUPT_WAVE_GAP_MS 1250    // a wave's own cadence (its fuse outlasts MK_VOLLEY_GAP_MS)
#define MK_PACE_RAMP_PCT 40          // b691 (owner round-57): by the END of a barrage every
                                     // interval on his wall clock -- knife flight, eruption fuse,
                                     // volley and wave cadence, the drill's launch stagger -- is
                                     // this much shorter. Dungeon::mkRampPct carries how far in
                                     // the phase is; mkPaceScaleMs applies it. A barrage opens at
                                     // a pace the player can read and closes at one they cannot.
#define MK_ERUPT_AMMO_COST 4         // charged against the phase's knife budget so it still ends
#define MK_REALTIME_TICK_MS 50       // b671: how often the idle loop wakes while ANY of his real
                                     // time is running. It used to be a knife's step (147ms),
                                     // which is fine for knives (they walk their debt whenever
                                     // they are ticked) and coarse for a fuse whose stages are
                                     // 220-300ms -- a flash could land half a stage late.
// The Keeper of the Archives (the Ring of the Great Library): announced on floor ARRIVAL
// (counting as a SEEN guardian -- fleeing bans the floor's artifact, like the Heart).
// Every monster the PLAYER kills on the floor is a page in its ledger: +ARCHIVE_KILL_DMG
// damage base, +ARCHIVE_KILL_EVA dodge, +ARCHIVE_KILL_CRIT% crit, +ARCHIVE_KILL_DEF flat
// incoming-damage cut, +1 speed per ARCHIVE_SPD_PER_KILLS kills. It shoots (at
// ARCHIVE_BOW_PCT% of its melee) and holds ground until the player is within
// ARCHIVE_MELEE_DIST, then closes; a braced shield is read and slipped ARCHIVE_SLIP_PCT%.
#define ARCHIVE_KILL_DMG 3
#define ARCHIVE_KILL_EVA 2
#define ARCHIVE_KILL_CRIT 1
#define ARCHIVE_KILL_DEF 1
#define ARCHIVE_SPD_PER_KILLS 4
#define ARCHIVE_MELEE_DIST 2
#define ARCHIVE_SLIP_PCT 25
#define ARCHIVE_BOW_PCT 60
// b759 (owner round-65): "don't COPY the player's item -- give it a unique verb that counters it
// (not just a negation, like the artifact itself). This should be targeted mostly at items with
// mechanics, unless the player has few to none equipped. When the player crosses thresholds for
// monsters defeated, it should either gain more verbs for more of the player's items or gain a
// broader understanding of the player's strategy."
// This is the most direct possible statement of the game's stated goal -- that no ONE item may
// define a run. IT FILES A CARD ON YOU: it reads the loadout you actually brought and answers the
// STRATEGY of it, one card at a time, re-filed on every kill you make on its floor (the ledger it
// has counted since batch 113). If your build is one item, the keeper IS your build and you lose.
// If your build is a LOADOUT -- things that cover each other -- you win, because it can only hold
// one page open at a time until the ledger gets long.
// The cards are chosen from a DERIVED read of the worn gear (itemBlocks, the ranged slot, the dodge
// total, the defense total, mechanic power) rather than from a written-out list of item names --
// b721's lesson is that such a list goes stale, and this one would go stale on the next catalog
// addition. Every verb is LATERAL, never the negation of what the item does:
//   THE FEINT       vs a braced shield: it steps around the arc first and strikes off-facing
//   THE CLOSE       vs a bow build: it will not trade at range -- it comes, and hits harder for it
//   THE SECOND READ vs an evasion build: one blow per card that simply cannot be evaded
//   THE MARGINALIA  vs heavy armor: for a few actions its blows are written AROUND the plate
//                   (they read as SPECTRAL) instead of through it
#define ARCHIVE_CARD_NONE 0
#define ARCHIVE_CARD_FEINT 1
#define ARCHIVE_CARD_CLOSE 2
#define ARCHIVE_CARD_READ 3
#define ARCHIVE_CARD_MARGIN 4
#define ARCHIVE_CARD_COUNT 5
#define ARCHIVE_TWO_CARD_KILLS 8   // pages in the ledger before it can hold TWO cards open at once
#define ARCHIVE_DODGE_BUILD_PCT 20 // worn dodge total at or above this reads as an evasion build
#define ARCHIVE_ARMOR_BUILD_DEF 25 // worn defense total at or above this reads as an armor build
#define ARCHIVE_MARGIN_TURNS 4     // actions the marginalia holds
// Sturm the METEOR CALLER (Nell's CO Charm, batch 139 rework): on first sight he unfurls the
// black-hole banner (opening METEOR STRIKE right on the player -- STURM_METEOR_DMG flat in
// STURM_METEOR_RADIUS, all rock shattered, the floor roused + granted INTELLIGENCE) and then
// runs a RECURRING, TELEGRAPHED barrage: every STURM_METEOR_COOLDOWN of his actions he MARKS
// a tile (a red warning footprint paints there while the fuse burns) and on his next action a
// meteor LANDS in STURM_METEOR_TELE_RADIUS -- so the player always has a beat to step clear.
// b778: every blast now leaves a CRATER -- each tile it touched is rewritten to bare corridor
// ('#'), rock and room floor alike, so the strike's reach is legible on the map afterwards. While
// he stands every other monster fights with INTELLIGENCE and +STURM_BUFF_PCT% attack and
// sheds -STURM_BUFF_PCT-scaled player damage; his death ends all of it. He keeps his distance
// ON PURPOSE (STURM_KEEP_DIST) now that the bombardment is the threat -- close the gap through
// his meteor field to reach him. Two of the layer's highest-danger monsters guard his room.
#define STURM_METEOR_DMG 20          // the recurring telegraphed strikes
#define STURM_METEOR_FIRST_DMG 15    // batch 166 (owner): the opening GUARANTEED hit -- softer (20 -> 15)
#define STURM_METEOR_RADIUS 4        // the opening cutscene blast (unavoidable, on the player)
#define STURM_METEOR_TELE_RADIUS 2   // the recurring telegraphed strikes (small -- stepping off matters)
// b778 (owner round-72 #3): "give the player 2 less turns to dodge sturm's meteors and increase
// their incidence by 25%". The cadence the player actually feels is COOLDOWN + FUSE -- one meteor
// per that many of Sturm's actions -- so both dials move together and the arithmetic is stated
// here rather than left to be rediscovered: 7+4 = 11 became 5+2 = 7. The fuse loses its 2 flat;
// the cooldown then carries the +25% against the POST-fuse-cut cadence (9 / 1.25 = 7.2, so 7).
#define STURM_METEOR_COOLDOWN 5      // b778: 7 -> 5 -- his actions between one meteor and the next mark
#define STURM_METEOR_FUSE 2          // b778: 4 -> 2 -- his actions the mark burns before it lands. Sturm is
                                     // speed 6 and the player is never slower, so this is ~3 of the player's
                                     // own turns to clear a radius-2 blast, which needs 3 tiles of movement:
                                     // deliberately tight now, where batch 166 made it comfortable.
// b778 (owner round-72 #2): "give the first one a flashing red indicator on the tiles it will hit
// before it lands". The OPENING barrage is the unavoidable cutscene blast, so this is warning, not
// a dodge window -- the footprint blinks this many times where the strike will fall, then it falls.
#define STURM_FIRST_TELE_BLINKS 3
#define STURM_FIRST_TELE_ON_MS 150
#define STURM_FIRST_TELE_OFF_MS 90
// A shielded player may 'b'-brace their shield OVERHEAD against the meteors -- it soaks its normal
// itemBlockPct off the blast, but (unlike the directional brace) turns AWAY every adjacent attacker.
#define STURM_BUFF_PCT 20
#define STURM_ESCORTS 2
#define STURM_KEEP_DIST 6  // Sturm keeps at least this far from the player -- he bombards, he doesn't brawl
// Batch 228 (owner: "he kept running away even when there were no monsters around"): Sturm
// stops kiting and FIGHTS when the player stands adjacent (engaged personally) or when no
// living hostile remains within this radius of him -- a commander with no one left to
// command nearby draws his own blade. (b156's test scanned the whole floor.)
#define STURM_GUARD_RADIUS 8
// --- Batch 114 (owner spec): Gary's Pokemon battle (Partner Pikachu's guardian) --------
// Gary is UNTOUCHABLE and keeps GARY_KEEP_DIST while his Pokemon fight; both fainted, he
// is a GARY_BEATEN_* pushover who flees ("GET HIM!"). Blastoise: 100/10, four moves --
// hydro pump (x2 damage, HYDRO_PUMP_MISS_PCT% wild), ice beam (ICE_BEAM_FREEZE_PCT%
// freeze 2-4), shell smash (max 2: +50% speed AND power, +50% player damage taken each),
// liquidation (LIQUIDATION_PCT%: player defense to 2/3 until it faints). Out of reach it
// smashes instead of moving BLASTOISE_SMASH_ROAM_PCT% of the time. Mewtwo: 70/15, range
// MEWTWO_RANGE -- psychic (x2), future sight (undodgeable, lands FUTURE_SIGHT_DELAY
// player actions later), a BLINK when cornered/meleed (batch 154, replacing shadow ball), nasty
// plot (max 2, x1.75 its damage; NASTY_PLOT_ROAM_PCT% instead of moving out of range).
#define GARY_KEEP_DIST 5
#define GARY_BEATEN_HP 50
#define GARY_BEATEN_SPEED 12
#define GARY_BEATEN_DMG 5
#define BLASTOISE_HP 175           // batch 132 (owner): pushover -> a real fortress (was 100)
#define BLASTOISE_SPEED 10
#define BLASTOISE_DMG_BASE 22      // + 2d4 (batch 132: was 16; its tricks/hydro pump amplify this)
#define BLASTOISE_SMASH_MAX 2
#define BLASTOISE_SMASH_ROAM_PCT 10
#define BLASTOISE_SMASH_PICK_PCT 15
#define HYDRO_PUMP_MULT_PCT 200
#define HYDRO_PUMP_MISS_PCT 35
#define ICE_BEAM_FREEZE_PCT 20
#define ICE_FREEZE_MIN 2
#define ICE_FREEZE_MAX 4
#define LIQUIDATION_PCT 20
#define LIQUIDATION_DEF_NUM 2      // player defense x2/3 while the soaked flag holds
#define LIQUIDATION_DEF_DEN 3
#define MEWTWO_HP 110              // batch 132 (owner): frail glass cannon -- up from 70 but still < Blastoise
#define MEWTWO_SPEED 15
#define MEWTWO_DMG_BASE 26         // + 2d4 (batch 132: was 14; "extremely powerful, but frail" -- psychic doubles it)
#define MEWTWO_RANGE 3
// Batch 154 (owner): shadow ball retired for a BLINK. Mewtwo is ranged artillery -- cornered
// against a wall, or with the player stuck adjacent MEWTWO_TELE_ADJ actions, it teleports to open
// ground with line of sight at range [MEWTWO_TELE_MIN..MEWTWO_RANGE] so it can resume psychic fire.
// A good landing cell has at least MEWTWO_TELE_OPEN open (floor, empty) neighbours.
#define MEWTWO_TELE_ADJ 2
#define MEWTWO_TELE_MIN 2
#define MEWTWO_TELE_OPEN 5
#define PSYCHIC_MULT_PCT 200
#define FUTURE_SIGHT_DELAY 2
#define NASTY_PLOT_MAX 2
#define NASTY_PLOT_MULT_PCT 175
#define NASTY_PLOT_ROAM_PCT 10
// --- Batch 115 (owner spec): the ZOMG (the Glaive Lord's Quartet's guardian) -----------
// A balloon that MARCHES (always knows where you are, never dodges) and ROLLS forward as
// it shoves. Its touch shoves the player ZOMG_SHOVE_DMG deep and TWO tiles back (b231) --
// shoved with a wall DIRECTLY at your back, the run simply ends (a wall two tiles back
// only shortens the throw). Popped, it splits into BLOON_SPLIT_COUNT BFBs (shove for
// BFB_SHOVE_DMG; grind the player into a wall = a LEAK: the BFB bursts out of the dungeon
// and vanishes after BFB_PIN_DMG), each of which splits into MOABs. In a tight corridor a
// pop carves through the rock to make room (bloonSplit/carveBloonSpace). The artifact
// rides escrow (Dungeon::bloonPrizeIdx) and drops off the LAST of the family.
// Batches 119-120 (owner): HP nerfed (500/200/100 -> 200/100/50); BFB pin/leak = 75.
// Batch 231 (owner): the family's tempo inverts down the splits -- the ZOMG lumbers
// (6 -> 5, its 2-tile throw opens real escape ground), BFBs hurry (7 -> 8), MOABs dart
// (8 -> 10) but their blows are chip (10-15 -> flat MOAB_DMG): a swarm of fast weak
// poppers instead of a second wave of bruisers.
#define BLOON_SPLIT_COUNT 4
#define ZOMG_HP 200
#define ZOMG_SPEED 5
// b553 (owner round-44): the ZOMG's bash "laughs at your puny shield" -- a flat ZOMG_SHOVE_DMG
// that ignores ALL of the player's stats (already unblockable: no defense/dodge/shield ever cut
// it), THREE tiles of knockback, and if an obstacle (wall or monster) stops the throw short it
// STAGGERS the player (ZOMG_STAGGER_TURNS of half pace, like the kangaroo's daze).
#define ZOMG_SHOVE_DMG 8
#define ZOMG_SHOVE_TILES 3
#define ZOMG_STAGGER_TURNS 2 // one slowed inter-action gap (mirrors GLOVE_SLOW_TURNS = "-50% next turn")
#define BFB_HP 100
#define BFB_SPEED 8
#define BFB_SHOVE_DMG 5
#define BFB_PIN_DMG 75
#define MOAB_HP 50
#define MOAB_SPEED 10
#define MOAB_DMG 3
// b476 (owner round-36: "zomg should force spawn a room large enough to hold it"): the ZOMG
// takes the LARGEST non-player room, and a room below this area (or reached by the arrival
// sight-duck) has a clearing carved around its spawn cell so the 2x3 body -- and the room it
// needs to pivot the diagonal footprint -- always fits. ZOMG_CHAMBER_* is that guaranteed pocket.
#define ZOMG_MIN_ROOM_AREA 24
#define ZOMG_CHAMBER_H 5
#define ZOMG_CHAMBER_W 5
// --- Batch 116 (owner spec): Samyang Buldak 2x (the XXL Hotpot Bowl's guardian) --------
// Its OWN landed blows burn: each has BULDAK_FIRE_PCT% chance to splash the PLAYER with
// 2-4 turns of BULDAK_FIRE_TICK-per-action fire. b645 (owner round-53): YOUR blows no
// longer burn you back -- each landed hit instead has BULDAK_SPILL_PCT% chance to SLOP the
// pot over, laying a 2x2 ramen field at its feet (see RAMEN_FIELD_*, the super-evil soup's
// hazard geometry). The pot DUMP -- fire, plus BULDAK_STRIP_COUNT of the player's worn
// armor/helmet/gloves/boots torn off and SCALD-LOCKED (those four slots refuse to equip)
// until the bowl itself is picked up, its water dousing everything -- no longer waits for
// half HP: it goes over the moment the player lands their FIRST blow on it. Leaving the
// floor also dries the spice (a fled fight must not brick the loadout forever).
#define BULDAK_FIRE_PCT 25
#define BULDAK_FIRE_TURNS_MIN 2
#define BULDAK_FIRE_TURNS_MAX 4
#define BULDAK_FIRE_TICK 4
#define BULDAK_STRIP_COUNT 2
#define BULDAK_SPILL_PCT 25     // b645: chance YOUR landed blow slops ramen onto the floor
// b645: the spilled ramen -- a 2x2 patch that lasts RAMEN_FIELD_TURNS player actions. It
// COOKS the player who stands in it and FEEDS the Buldak that stands in it (never above its
// spawn HP). Unlike the super-evil soup it eats no rock -- broth only pools where there is floor.
#define RAMEN_FIELD_TURNS 5
#define RAMEN_FIELD_PLAYER_DMG 5
#define RAMEN_FIELD_BULDAK_HEAL 10
#define RAMEN_FIELD_MAX 32
// Batch 256 (owner): while the PLAYER burns, the Buldak turns SPECTATOR -- each action it
// has BULDAK_WATCH_PCT% chance to back off (out to BULDAK_WATCH_DIST, MkLeo-style patience)
// and just watch the flames do the cooking. b645 (owner round-53): the old heat-shimmer cut
// (projectiles halved only while the player burned) is now THE CURTAIN -- from
// BULDAK_CURTAIN_MIN_DIST tiles out it pours a wall of noodles between itself and the shot,
// every time, so it can never simply be plinked down from across the room.
#define BULDAK_WATCH_PCT 50
#define BULDAK_WATCH_DIST 4
#define BULDAK_CURTAIN_DR_PCT 50
#define BULDAK_CURTAIN_MIN_DIST 2
// --- Batch 117 (owner spec): MkLeo (shield-bubble armor's guardian) --------------------
// The GOAT: LEO_PARRY_PCT% of player melee blows meet "a gorgeous parry" (his next
// LEO_PARRY_SPEED_ACTS actions +50% speed); projectiles are read flat
// LEO_ARROW_DODGE_PCT%. He is ROOM-BOUND (fights only in rooms; spawns in one of at
// least LEO_MIN_ROOM_AREA tiles; a corridor-camping player is left staring at nothing),
// waits LEO_WAIT_PCT% of non-adjacent actions and PUNISHES the approach with a free
// strike. LEO_COMBO_PCT% of his landed hits open the COMBO TREE: fair 1, the shield
// (brace and bubble both) slapped down, then the owner's full route table -- flat true
// damage, each hit dragging the player (Leo following) toward a corner picked at combo
// start. b273 (owner): player evasion contests EVERY link of the string (ledge excepted);
// one slipped hit drops the whole routine. Under LEO_GGS_HP HP after fair 1, the
// kill-confirm simply ends the run. At the LEDGE (3+ solid neighbors) he gains
// LEO_LEDGE_SPEED and cannot be dodged.
#define LEO_PARRY_PCT 10  // b273 (owner): 25 -> 10 -- the parry is a highlight, not a wall
#define LEO_PARRY_SPEED_ACTS 2
#define LEO_ARROW_DODGE_PCT 75  // b471 (owner round-36): 60 -> 75 -- the GOAT reads shafts
#define LEO_WAIT_PCT 20
#define LEO_COMBO_PCT 20  // b273 (owner): 15 -> 20 -- the combo is the show
#define LEO_GGS_HP 15
#define LEO_LEDGE_SPEED 3
#define LEO_MIN_ROOM_AREA 25 // batch 194 (owner): 15 -> 25 -- a real arena; the combo's
                             // corner-carry and his footsies need room to read
// Batch 158 (owner): each hostile that shows up to SPECTATE the match (held at the arena
// doorway, cheering) feeds Leo's showmanship -- +this evasion and +this base damage per head.
// Effective dodge still caps at MONSTER_EVASION_CAP_PCT, so he never becomes unhittable.
#define LEO_SPECTATOR_EVA 5
#define LEO_SPECTATOR_DMG 4
// Batch 222 (owner: "if the player enters the room with mkleo, they are not allowed to step
// foot in a corridor again until he is defeated" + "leo still backed off after cornering them"):
// a guardState bit latched the moment the player takes his stage. His AI reads it to stop the
// b157 slip-deeper retreat (which read as backing off), and the player is corridor-locked while
// he lives (PlayerInput::leoStageLocks). b273: the parry's speed bank used to ASSIGN/decrement
// this same field raw (each surge tick erased the latch); the bank now lives at bits 4+ --
// bit 0 stays the engagement latch alone.
#define LEO_ENGAGED 1
// b274 (owner: "make all monsters temporarily telepathic+intelligent when the player is
// fighting leo"): bit 1 latches the one-time loan sweep -- the moment the player takes the
// stage, every plain hostile gets INTELLIGENCE+TELEPATHY on loan (LOANED_* trait markers)
// and wakes, so the whole floor shows up to spectate. Leo's death strips the loans and
// scatters the crowd (killEntity).
#define LEO_CROWD_WISE 2
// b451 (owner round-34): guardState2 bit -- the threshold-of-no-return warning has been shown for
// THIS approach. Set when it fires; cleared when the player backs away from the arena edge, so
// coming back shows it again. (guardState2 bits 1/2 are the wait-flag and the PS2 line.)
#define LEO_THRESHOLD_WARNED 4
// --- Batch 118 (owner spec): the Final Wave (Spikeweed Shoes' guardian) ----------------
// "Hello, we are about to launch an all-out attack on your houze." A swarm of
// WAVE_MIN..WAVE_MAX gray zombies (WAVE_HP/WAVE_SPEED/WAVE_DMG each, PACK) raised in a
// freshly-carved WAVE_ROOM_H x WAVE_ROOM_W room, with EVERY corridor on the floor
// widened to two. They hold their room until one SEES the player -- then the whole
// horde releases and WAVE_FLANKERS random zombies gain a special strain of intelligence
// (smart, unerring flanking paths). The shoes pass from fallen carrier to a living
// packmate; the last zombie down drops them.
#define WAVE_MIN 20
#define WAVE_MAX 24    // b499 (owner: "the horde needs a nerf"): 30 -> 24 shaves the worst-case
                       // surround ~20% while the swarm still reads as "a lot of zombies" (min 20)
#define WAVE_HP 75     // batch 165 (owner): 100 -> 75 (a lighter, faster-clearing swarm);
                       // b499 (owner nerf): 75 -> 50 -- a depth-5+ blade (melee ~50+, monsters
                       // carry no defense stat) now ONE-shots most zombies instead of two, ~halving
                       // the grind and the total chip damage of the attrition fight.
                       // b723 (OWNER's own tuning, round 63): 50 -> 75 -- b499 went too far; a
                       // one-shot horde is a chore, not a fight. Paired with the speed drop below,
                       // so each zombie takes two blows again but the swarm arrives slower.
#define WAVE_SPEED 7   // batch 165 (owner): 10 -> 9. b723 (OWNER, round 63): 9 -> 7 -- the horde
                       // is tougher per body now, so it closes slower to keep the surround fair.
#define WAVE_DMG 20    // batch 142 (owner): was 10
#define WAVE_FLANKERS 8
#define WAVE_ROOM_H 5
#define WAVE_ROOM_W 9
// b437 (owner round-33): the Final Wave floor GUARANTEES this many NON-Dubious rations --
// 20-30 zombies plus the spikeweed remodel make it the run's hungriest fight, and food
// doubles as the antidote/heal. A Dubious gamble is no heal, so the guarantee skips it.
#define FINAL_WAVE_FOOD_MIN 2
#define WAVE_FLANK_JOIN_DIST 4 // b254 (owner): this close (path distance) a flanker stops
                               // flanking and takes the straight descent -- the spread scan's
                               // second-best steps kept them orbiting without ever arriving
#define WAVE_FLANK_SPREAD_MAX 6 // b342 (owner: one wave zombie "never left its room"): a
                               // flanker whose nearest packmate is already this far away IS
                               // the flank -- it closes like a smart zombie. Without this,
                               // a flanker whose every forward route trailed the horde kept
                               // maximizing separation and danced in the wave room forever.
// Batch 227 (owner: "zombie horde is still sometimes spawning in player vision when they
// go down a layer... I just don't like the premise of the player seeing a guardian first
// thing"): b192's arrivalCanSee only protected the stair cell itself -- a guardian one wall
// edge out of sight popped into view on the player's FIRST STEP (logged: Sturm at Chebyshev
// 8 with a vision-10 lantern). Guardians now also keep a real GAP beyond the arriving
// player's sight radius, so the discovery beat takes a walk, not a glance. The wave's
// carved muster room enforces the gap on its CENTER plus the muster spread.
#define GUARD_SPAWN_BUFFER 4
// Leechwood arrows (the shop's 5th special): heal the shooter this % of the damage dealt.
#define LEECH_ARROW_HEAL_PCT 33
// A headhunter's helm: kill bounties pay this % extra while it is worn (economy headgear).
#define HEADHUNTER_BOUNTY_PCT 25

// --- off-hand mechanics (branch offhand_mechanics): the off-hand slot is a VERB now ------
// 's' uses whatever the off hand holds. Shields BLOCK: bracing is the action, and until the
// player's next action every incoming hit is cut by the shield's per-item percentage (see
// itemBlockPct -- ranged blocks harder than melee) and carries NO special effects (venom,
// corrosion, boss stun, knockback). Shields grant NO passive defense anymore, and a shield's
// evasion BONUS only counts while braced (the Aegis alone keeps its dodge passively; bulk
// penalties like the kite shield's always count). Striking off-hand tools instead make a
// quick attack. Two-handed weapons occupy both hands (no off-hand tool), but since batch 80
// their 's' triggers the weapon's own signature move (greatsword sweep / obsidian smash /
// halberd crippling blow); a two-hander with no such move still refuses.
// (b350, owner: "captain america's shield shouldn't have a freeze effect -- it is a
// replacement for the aegis": the b105 Medusa-visage gaze the shield inherited at the b322
// rename -- AEGIS_GAZE_PCT / AEGIS_GAZE_BRANDISH_PCT / AEGIS_FREEZE_MIN..MAX and their
// b218/b230 hold retunes -- is deleted whole. Medusa's own AEGIS_FREEZE_PCT petrify
// outlived it only until b364, when she retired for the Winter Soldier.)
// b322/b338/b357 (owner): Captain America's Shield's 'a' -- the RICOCHET THROW, FREE-AIMED.
// The player walks 16 pre-traced trick shots (per compass bearing, a TRUE arc and a CURVE
// arc -- the curve banks 90 toward its hand at every head-on instead of ringing straight
// back, so the two genuinely differ) or LOCKS any visible foe within CAP_THROW_RANGE ('t'):
// the disc flies the sight-line to it, and if that line is no compass lane the return is no
// straight line either -- it comes off the body on the reversed last bearing and bounces its
// way home. Each LEG is at most CAP_THROW_RANGE tiles; every bounce refreshes the budget
// (b357, owner: "max range 6, refreshed after each bounce"). A foe that dodges is re-rolled
// on every later pass of the flight (b357) -- only a STRUCK body stays solid, damage spent.
// When the budget runs out aloft it boomerangs home along its own arc (vibranium disobeys
// physics, not loyalty).
#define CAP_THROW_DMG_LO 20      // b622: the throw draws 20..30 (was 18+2d6 -- same mean, 25)
#define CAP_THROW_DMG_SPREAD 10
#define CAP_THROW_MAX_BOUNCES 6
#define CAP_THROW_MAX_STEPS 44
#define CAP_THROW_RANGE 6
// The dragonscale jaw (batch 105, owner: 100% clamp on every braced block was "way too
// strong"): the scales only catch one blow in four now, and the pin-breaking blow lands
// CLEAN -- guaranteed (pinned can't dodge) but with NO savage +GUARD_AMBUSH_BONUS_PCT rider
// (Monster::pinnedByJaw marks the difference; the mimic's caught-mid-pounce pin keeps it).
#define DRAGONSCALE_JAW_PCT 50 // b639 (owner round-52): one braced block in TWO, was four
// b565 (owner round-45 #4/#12): the scale-armors. A scalemail cuirass blunts incoming
// projectiles by a flat SCALEMAIL_ARROW_CUT ("The scalemail blunts the arrow tip!"), raised
// to SCALEMAIL_DRAGON_ARROW_CUT while the dragonscale aegis is braced with it (the SET). The
// set also gives the aegis its old bite back: a blow on a jaw-CLAMPED foe tears +AEGIS_JAW_DMG_PCT%.
#define SCALEMAIL_ARROW_CUT 3
#define SCALEMAIL_DRAGON_ARROW_CUT 5
#define AEGIS_JAW_DMG_PCT 50
// Off-hand strikes draw NOTHING from the main weapon (batch 53): the stab's damage is the
// off-hand blade's own die plus every worn boost that isn't a hand weapon -- see
// calculateOffhandDamage. Each striker's identity lives in its rider, not a damage split.
#define HIDDEN_DAGGER_TIME_PCT 67    // hidden dagger 's' stab: 2/3 the action time (a 1.5x-speed attack).
                                     // b710: the Gatito blade, its heir, prices its own stab the same.
// (b370: the by-name depth forces -- hidden dagger d4+ (b75), battleaxe d4+ with its d4
// rarity clamp (b111) -- are retired with the hand-shift table. The hidden dagger's VAL
// die was repriced instead so its own window opens at d4: value IS the dial now.)
// (b344: the b85/90 cleaver inheritance -- HIDDEN_DAGGER_CRIT_PCT + the torn-guard
// stagger -- is retired. The dagger's trick is now the mask's own: its FIRST
// stab on any given foe is a full SNEAKSTRIKE, MASK_SNEAK_BONUS/CRIT_PCT and the callout,
// forced through applyMaskSneak by g_forceSneakBlow.)
#define MONSTER_POISON_TURNS 5       // poison dagger 's' stab envenoms: bleeds for this many actions
#define MONSTER_POISON_DMG 4         // HP the venom takes at the start of each poisoned action
                                     // (batch 65, owner: 3 -> 4; the dagger's worth moves INTO the venom)
#define VENOM_SAP_SPEED_PCT 50       // batch 174 (owner picked rework A): venom is CONTROL -- an
                                     // envenomed monster moves/acts at this % pace while the clock
                                     // runs, so the stab buys the disengage chip damage always needed
                                     // (batch 196, owner: 75 -> 50 -- the slow IS the item; make it read)
#define POISON_DAGGER_HIT_PCT 50     // batch 65 (owner: the stab out-hit its flavor): the poison
                                     // dagger's strike lands at this % of a normal off-hand stab --
                                     // "shallow, almost polite; it is the days afterward that kill"
// Batch 105 (owner: "poison dagger needs to be buffed somehow"): 's' at EMPTY AIR now wipes
// the weeping blade across your main weapon -- the next VENOM_COAT_HITS landed sword-arm
// blows each envenom their mark. Fresh venom also EXTENDS a running clock instead of
// restarting it (capped so a stab-lock can't bank a minute of bleeding).
#define VENOM_COAT_HITS 5            // landed melee blows one coat poisons (b639: was 3)
#define MONSTER_POISON_CAP 12        // ceiling on a monster's banked poisoned actions
#define BLOCK_BRACE_TIME_PCT 60      // raising the shield ('s') costs this % of an action's time --
                                     // paid ONCE now: the stance PERSISTS from batch 72 (owner picked
                                     // rework Plan A -- defense was strictly worse than offense when
                                     // every block cost 60% of a turn for one conditional hit)
// Batch 177 (owner picked W1/L1): the stance tempo toll scales with the braced shield's
// weight -- base + weight x 3/2, capped. Buckler(3) ~14%, Aegis(4) ~16%, kite(7) ~20%
// (the old flat STANCE_ATKSPD_PCT 20), mirrored(9) ~23%, dragonscale/Turtonator(10) ~25%,
// tower/mind's eye(14) ~31%. Weight only ever taxed the march (b63), which a stationary
// turtle never pays -- now heavy boards pay for their block % where the turtle lives.
#define STANCE_ATKSPD_BASE_PCT 10    // while the stance holds, the sword arm swings at least this %
                                     // slower -- persistent mitigation is paid in tempo, not actions.
#define STANCE_ATKSPD_MAX_PCT 35     // ceiling on the weight-scaled stance toll
                                     // A ranged shot DROPS the stance outright (both hands on the
                                     // bow); the planted all-around shields drop it on any STEP
#define STANCE_MOVESPD_PCT 10        // batch 74 (owner spec, paired with the through-cap buff): the
                                     // MARCH also slows this % while the guard is up -- a raised
                                     // shield is walked behind, not sprinted with
// (b621, owner round-50 #2: "remove shield-stagger on block entirely". A blow defeated by a
// braced off-hand -- caught on the boards or read wide by the mind's eye -- no longer jars the
// attacker at all. The block's payoff is the damage it eats plus the RIPOSTE above; the
// attacker keeps its own tempo. SHIELD_JAR_STAGGER is deleted.)
// Batch 108 (owner rework, after a viper's venom rode through the Aegis' guard): a blocked
// hit no longer strips the attacker's TRICK automatically. The boards catch the blow, but
// fangs and rust find flesh around them -- only EFFECT_BLOCK_PCT% of blocked hits also stop
// the special effect (viper venom, rust-wight corrosion). In exchange, a shield the blast
// meets in its arc negates a VOLATILE death-burst ENTIRELY (was: cut + through-cap).
#define EFFECT_BLOCK_PCT 33          // chance a BLOCKED hit also blocks its venom/corrosion rider
// Batch 102 (owner, after two rounds of the same complaint: "you want to attack after
// blocking, and because it knocks back you can't -- total rework"): the shove and its
// bash are GONE. The scales now close like a dragon's JAW: a blow caught on the braced
// aegis leaves the attacker CLAMPED -- Monster::pinned, the same caught-dead-to-rights
// state as an inspected mimic (it cannot act or dodge, and the player's next blow on it
// breaks the grip with the +GUARD_AMBUSH_BONUS_PCT% savage-hit bonus). Instead of
// stranding the foe out of reach, the block HANDS IT TO YOU. The boss tears free.
#define GRAPNEL_JAR_STAGGER STAGGER_TURNS // grapnel chain: a hauled monster lands off balance -- STAGGERED
#define HARPOON_STUN_ACTIONS 1       // b318 (owner: "harpoon arrows make opponent lose their turn
                                     // and stagger"): a landed shaft costs its mark its next action
                                     // -- it spends the beat tearing the barbed head loose -- on
                                     // top of the haul and the off-balance stagger. Boss/airborne
                                     // exempt like the haul itself.
#define HORN_FEAR_TURNS 4            // bronze warhorn: routed monsters flee for this many of their actions
#define HORN_COOLDOWN_ACTIONS 40     // player actions before the horn has the breath to sound again
// Thunderclap rod (batch 138): a discharge STUNS every rabble monster within ROD_STUN_RADIUS
// (freezes it for a few of its actions) and STAGGERS it (half pace after), opening free swings. The
// crowned/dead/guardians resist. Recharges over a cooldown, like the warhorn. Batch 186
// (owner: "you use your turn to stun them for one turn, just wasting a turn"): reach 1 -> 2
// and stun 2 -> 3 -- point-blank-only made it a break-even trade with one foe; now one crack
// clears the whole scrum around you and buys the turns to use the space.
#define ROD_STUN_RADIUS 2            // Chebyshev reach of the crack (the 5x5 around the player)
#define ROD_STUN_ACTIONS 3           // actions a stunned monster loses (frozen counter)
#define ROD_STAGGER STAGGER_TURNS    // b621: the crack also STAGGERS (half pace) on top of the stun
// b574 (owner round-45 #26): the stomping boots fold the rod's stun and the horn's rout into a
// passive -- every STOMP_STRIDE_INTERVAL strides, the landing STOMP freezes (STOMP_STUN_ACTIONS)
// + routs (STOMP_FEAR_TURNS) every rabble monster within STOMP_RADIUS, and STAGGERS it (ROD_STAGGER).
#define STOMP_STRIDE_INTERVAL 3
#define STOMP_STUN_ACTIONS 1
#define STOMP_FEAR_TURNS 2
#define STOMP_RADIUS 1
#define ROD_COOLDOWN_HITS 15         // b467 (owner round-35): LANDED player hits (not idle actions) before the rod recharges -- you rebuild the charge by FIGHTING, so an empty room never rewinds it
// Batch 111 (owner): cornered prey fights. A FLEEING monster (rout, panic, the mimic's
// run) that cannot put any more ground between itself and a player within this many
// Chebyshev tiles drops the flight instinct on the spot and turns to fight -- no more
// whacking a wall-hugger in the back while it noses the stone.
#define CORNERED_FIGHT_DIST 2

// --- lights: the belt carries, and the flame SPEAKS (b748, owner round-65) ----------------
// Batch 55 let a light be HELD in the off-hand instead, which woke a HIT/DODGE stat line and
// unlocked a per-light 's' trick. Measured before this rework, that left the slot with seven
// templates and two answers: the lantern of revealing and the ghostflame candle each strictly
// DOMINATED three or four of the others on every stat at no weight cost, and the six tricks
// were six cooldown buttons with nothing to do with carrying a light -- a flare that is the
// nova's little brother, a pulse that reads the map for you.
// Owner round-65: "take away their active abilities and the ability to be held in the offhand
// (permanently in belt) and give each one a passive identity." So a light hangs from the BELT,
// always, at full radius; the catalog's light stat lines are GONE (they only ever counted in a
// hand that no longer exists); and what a light IS is now a standing rule about being seen,
// seeing, or being followed -- one sentence each, no key to press:
//   torch                  -- nothing (the owner's allowed exception: the cheap one, and the
//                             only light you can still throw)
//   bright lantern         -- you are a lamp in a dark room: anything with a line to you sees
//                             you as far as YOU can see, however dim its own eyes
//   phosphorescent lantern -- cold algae-glow: every living thing inside your light shows
//                             through the rock around it
//   lantern of revealing   -- nothing hides inside it: disguise, invisibility and the shroud
//                             all fail within the pool
//   rearguard lantern      -- the hood throws the beam BACK down the lane you just walked, and
//                             pursuit that crosses a lit tile wades at half pace, going the long
//                             way round wherever the map offers one (the b702 ward, re-laid by
//                             walking instead of by a keypress; b777 turned the flat refusal into
//                             the detour + the drag). Named "bullseye lantern" until
//                             b769: a bullseye lantern throws its beam FORWARD, so the name
//                             described the opposite of the item (owner round-67 #18). The
//                             ability is the good half and was kept; the name gave way. The
//                             BULLSEYE_* constants below keep their spelling -- renaming live
//                             constants buys nothing and loses the trail back through history.
//   ghostflame candle      -- base vision +1 and no more: nothing outside the little pool can
//                             see you at all (owner's own example)
#define BELT_SLOT 9             // equipment slot for the light (its radius AND its identity)
#define TORCH_THROW_RANGE 5     // 's' (belt torch): hurled up to this many tiles down a ray
#define TORCH_HIT_DMG 3         // ...a struck monster is scorched for this immediately...
#define TORCH_BURN_TURNS 2      // batch 65 (owner: a free range-5 throw killed vipers outright
#define TORCH_BURN_DMG 2        // in the early game): the thrown torch's tick is 2x2, softer
                                // than a PAID fire arrow's full BURN_TURNS x BURN_DMG
#define BURN_TURNS 4            // fire arrow / Wicked beam: this many of its actions...
#define BURN_DMG 5              // ...each burning this HP (batch 88, owner: fire "doesn't do enough
                                // tick damage" -- 3->5, ~20 over the burn vs the old 12; still under
                                // a real shaft's direct hit, and the torch tick stays softer at 2)
#define FIRE_PANIC_TURNS 3      // batch 88 (owner: fire is "one-dimensional"): a fresh ignition also
                                // PANICS the mark (< BURN_TURNS so one arrow doesn't perma-rout it) --
                                // it bolts from the flames, so a burning archer can't stop to shoot
#define BEAM_FLASH_MS 150       // b627: a beam's lane lights up this long as it fires
#define BEAM_RANGE 8            // the longest bar of light any source lays (sizes the ward arrays)
// b702 (owner round-58 #2: "give bullseye lantern a different ability -- its current one is
// boring"). The beam used to DAZZLE what it crossed, which is the bright lantern's flare with a
// shape on it -- two lights, one verb. It lays a BAR OF LIGHT on the floor instead: for
// BEAM_WARD_TURNS of the player's own actions nothing hostile will step onto a lit tile, so a
// corridor can be shut, a doorway held, or a pack cut in half. Nothing about it is damage; it is
// the only ZONING tool in the game, and the one thing a hooded beam should obviously be good for.
// The line does not stop a blow -- adjacency is adjacency -- so standing behind it is cover, not
// invulnerability. Bosses, artifact guardians and friendlies ignore it (a set-piece must not be
// penned by a lamp, and an ally must not be fenced away from the fight).
#define BEAM_WARD_TURNS 8
// b748: the ward is no longer something you FIRE. The bullseye lantern rides the belt with its
// hood turned backwards, so every step re-lays a short bar down the lane you just left -- the
// zoning tool became a way of BREAKING PURSUIT rather than a button that fences a room. Short
// and briefly held on purpose: stop walking and it fades, so it buys a retreat, not a moat.
// b777 (owner round-71 #7): and the ward is no longer a WALL. Two complaints, one cause -- a flat
// refusal of the tile made hunters stand rooted in a corridor doing nothing ("they just get stuck"),
// which is neither good behaviour nor good light. Pursuit now ROUTES around the bar wherever the
// map offers a way (wardDetour, MonsterAI) and WADES through it at half pace where it does not
// (staggerMonster at the monster action seam, TurnHandler). The lantern still breaks a chase; it
// breaks it by bending the line and costing tempo instead of by pinning bodies to the floor.
#define BULLSEYE_TRAIL_LEN 3    // tiles of hood-light dragged behind each step...
#define BULLSEYE_TRAIL_TURNS 2  // ...alight for this many of the player's actions
// (FLARE_COOLDOWN / BEAM_COOLDOWN / GLOW_* / REVEAL_* / DARK_PINCH_* retired with the six 's'
//  tricks in b748. GLOW_TURNS lives on below -- the phosphorescent lantern's identity refreshes
//  the same Monster::glowTurns the old splash set, so the through-stone render needed no rework.)
#define GLOW_TURNS 40           // a monster lit through stone stays drawn for this many of its actions
// Wicked Lasers(R) Torch (batch 108, owner rework: "instead of disrespecting stone entirely,
// it slightly pierces stone"): the light -- and the NOVA's reach -- is RAYCAST now. A ray
// runs INFINITELY far down open ground (a corridor shines to its very end), and bites at
// most WICKED_STONE_PIERCE solid cells deep: the beam is a ray or two too wide for every
// corridor it shines down, bleeding into the walls that line it, but the deep rock keeps
// its dark. The NOVA blinds (dazzled) and cooks (burn ticks) everything its rays reach,
// painting all of it white on screen (the chainmail's dazzle flash, recolored).
#define WICKED_NOVA_COOLDOWN 30     // player actions between novas (shares PC::lightCooldown)
#define WICKED_STONE_PIERCE 2       // solid cells a torch ray may cross before it is spent
#define WICKED_NOVA_BLIND_TURNS 4   // actions each caught monster spends blind
#define WICKED_NOVA_BURN_TURNS 4    // actions each caught monster burns...
#define WICKED_NOVA_BURN_DMG 5      // ...for this HP per tick

// --- three-way speed (branch speed_offhand, batch 57) -------------------------------------
// The player's pace splits in three: MOVEMENT (Entity::speed -- crossing ground), MELEE
// attack (PC::attackSpeed -- the sword arm: swings, thrusts, every 's' verb) and RANGED
// (PC::rangedSpeed -- the draw arm: shots alone). Item SPEED StatRange route by slot
// (speedBoosts* in Items.cpp): rings/amulets/Double-Step feed all three; boots/cloaks/
// armor/lights movement; weapons/off-hands the sword arm; a BOW's die is its draw speed
// (the crossbow's windlass is NEGATIVE) and feeds ONLY shots -- owner playtest caught the
// crank slowing sword swings, batch 57 walled it off. Gloves/helmets serve both arms.
// Worn+carried weight drags movement fully and both attack speeds HALF as hard.
// Queue pricing: a fight action costs FIGHT_TIME_PCT% of a beat off attackSpeed; a shot
// BOW_DRAW_TIME_PCT% of a swing off rangedSpeed; whole-body states (winded, haste, the
// Kappala's rage, Double-Step) hit all three. History: FIGHT_TIME_PCT 50 -> 100 (b54, the
// half-cost DPS double); the attack-prohibition gate tried twice and DELETED (b54.2) --
// attacks are priced in time, never refused. MONSTERS keep ONE speed by design (b57):
// their attack pacing is already priced by the danger budget, a second column would be
// illegible in 'L' inspect and double the catalog's tuning surface -- a species that
// should lumber-but-strike-fast gets a trait or guardian special instead (the quicksilver
// wraith's double strike is the pattern).
#define FIGHT_TIME_PCT 100    // an attack takes as long as a step (off attack speed)
#define BOW_DRAW_TIME_PCT 150 // a shot takes 1.5x as long as a melee swing (off ranged speed)
#define STRIDING_ATKSPD_BONUS 3 // batch 102 (owner: "movement speed is not as strong as it
                                // used to be for a prize-class item"): boots of striding also
                                // quicken the SWORD ARM -- a flat by-name bonus like the
                                // multi-pace trinkets (their SPEED die still feeds the march)
#define QUICKSILVER_MOVE_BONUS 3 // batch 316 (owner: "quicksilver saber mv speed +3"): the
                                 // striding bonus's mirror image -- the fencer's blade also
                                 // quickens the FEET (its SPEED die still paces the swing),
                                 // and via b291 that stride feeds evasion too (+~1.5%)
// (WEIGHT_ATKSPD_DIVISOR deleted in batch 63, owner spec: weight drags MOVEMENT alone.
//  How fast an arm swings or draws is the tool's own SPEED die -- the heavy crossbow's
//  20 weight slows the march, its -4 draw die slows the shot, and the sword arm feels
//  neither. The old half-weight arm drag was why melee weapons slowed the draw.)

// Ranged fire is normally bounded by the player's small vision radius, but the Wicked Lasers(R)
// Torch lights (and lets you target) monsters clear across the floor, even through rock. While
// it is worn, ranged attacks instead obey real line-of-sight (rock blocks the shot) and a
// per-weapon maximum range (Chebyshev tiles). (b209: the old uncapped Infinity-Enchanted
// Bow is now the Pixilated Crossbow at a hard 12.)
// Batch 87 (owner: "bows need to hold their niche more ... each have a good reason to use and
// not use"): the ladder was a pure damage ramp with the recurve strictly best. The reaches now
// SPLIT the roster -- the longbow is the budget SNIPER (9, up from 8), the recurve is pulled
// back to a CLOSE skirmisher (6, down from 8) that trades reach for its undodgeable snap.
#define RANGE_CAP_HEAVY_CROSSBOW 10
#define RANGE_CAP_COMPOSITE_WARBOW 7 // b346 (owner): stronger but LESS ranged than the
                                     // longbow (9) -- laminate whips the shaft out flat
                                     // and hard, but the yew's long arc outreaches it
#define RANGE_CAP_LONGBOW 9  // the long-range wood bow: slow to draw, but it reaches
#define RANGE_CAP_RECURVE 6  // a close, fast, undodgeable skirmisher now -- not a do-everything bow
#define RANGE_CAP_SHORTBOW 6
#define RANGE_CAP_HUNTERS_BOW 6
// (RANGE_CAP_SLING retired batch 175 -- the sling was deleted, owner pick C)
#define RANGE_CAP_DRAGONBONE 12 // the dragonbone greatbow: nothing else shoots as far
#define RANGE_CAP_PIXILATED 12  // b209 (owner spec): the Pixilated Crossbow's reach
#define RANGE_CAP_STORMCALLER 11 // b419 (owner: "significantly longer range than the
                                 // longbow"): the copper-wired yew outreaches the longbow
                                 // (9), under only the dragonbone/Pixilated 12s
#define RANGE_CAP_DEFAULT 6 // any other (non-artifact) ranged weapon
// b419 (owner: dragonbone "needs stat/mechanic bump ... a little more focused on
// mechanic"): the BALLISTA SLAM -- a shot landing within this many tiles throws the
// mark back a pace (applyAmmoRiders; boss/airborne exempt like the hammerhead's throw).
// Close range only, so the 12-reach sniper cannot knockback-kite across open ground.
#define DRAGONBONE_SLAM_RANGE 4

// --- the Pixilated Crossbow's enchanting table (batch 209, owner spec) ------------------
// Picking the artifact up wakes the runes; a blue '&' table rises in the run's floor-1
// spawn room. Placing the crossbow on it (bump the table with it IN THE PACK) offers the
// choice; the enchant no longer changes the draw (b265: the crossbow's draw die is a flat +6
// = attack speed 16 whether enchanted or not; the owner's "+16" was overshooting to 26).
#define PIXI_ENCH_ATKSPD 6     // draw speed the enchant leaves in place (== the catalog die)
#define PIXI_PIERCE_BODIES 5   // PIERCING IV: total bodies one bolt can take down the lane
#define PIXI_MULTI_ANGLE_DEG 30 // MULTISHOT: the fan's side rays sit this far off the aim ray
#define PIXI_MULTI_FREEAIM_ANGLE_DEG 15 // b498 (owner round-37): free-aim fans the NARROWER ray -- a
                                        // tight, predictable spread for a hand-picked landing cell
#define PIXI_PRELOAD_TIME_PCT 50 // b265 (owner): a PRELOADED bolt looses at half the draw time

// --- bow identities (batch 47): the mid-tier bows stop being interchangeable stat sticks --
// each carries one mechanic on top of its dice, so choosing a bow is choosing HOW you shoot.
// (The dragonbone's identity is its 12-tile reach; the shortbow/hunter's stay plain
// entry-tier gear; the Infinity bow's identity is infinite ammo + unlimited range.)
                                 // flies the rest of its range -- one more monster on that ray
                                 // takes this % of the damage dealt (its own dodge roll applies)
// (LONGBOW_SLOW_PCT retired in batch 75: the longbow's per-hit hobble was removed so
//  slowing the mark is now BARBED ammo's sole identity, per owner spec.)
// (BARBED_SLOW_PCT retired b420: the 15% hobble shaved ~1 off slow marks and only bit the
//  fast ones -- owner: "2 speed per arrow", so the lodged head now costs a FLAT bite.)
#define BARBED_SLOW_FLAT 2       // barbed arrows (b61 identity, b420 flat): each lodged head
                                 // cuts the mark's speed by this much, floored at 1 -- and
                                 // since batch 75 this is the ONLY source of the slow (PAID ammo)
#define WARBOW_CRIT_BONUS_PCT 12 // composite warbow: flat crit chance added to its shots, on
                                 // top of (and past) the accuracy-derived cap -- the marksman's bow
#define RECURVE_SNAPSHOT_MARGIN 1 // recurve bow: a target within (its max range MINUS this)
                                  // cannot dodge the snap release -- 5 of its now-6 tiles (batch 87:
                                  // the recurve's reach shrank to 6, so the margin tightens 3->1 to
                                  // keep its snap covering almost the whole short range). REFLEX/
                                  // deadeye projectile-reads still apply; only the ordinary dodge is bypassed.

// evasion: each equipped item's evasion stat (its DODGE die, read as a percentage) adds to
// the player's chance to completely avoid an incoming hit, LESS the attacking monster's
// accuracy. The total is capped at EVASION_CAP_PCT (set 75: the 241-run log analysis showed
// evasion builds pinned at the old 90% cap for whole patches, out-classing armor entirely;
// 75 plus the deep monster-accuracy ramp keeps dodge strong but never a full wall).
#define EVASION_CAP_PCT 90 // b211 (owner: "evasion builds seem far less viable than
                           // balanced/offensive -- try raising evasion cap back to 90").
                           // The cap binds AFTER attacker accuracy subtracts, so reaching
                           // it late needs a true all-in stack (silks/shadows/hood tier),
                           // not a balanced kit's incidental ~35-40%.
// Batch 291 (owner: "movement speed doesn't mean very much anymore -- make it give/take
// evasion"): every point of gear-and-weight MARCH speed above BASE_PLAYER_SPEED (10) adds
// this much evasion %, and every point below SUBTRACTS it. Read off moveSpeedBase (the
// persistent build speed captured before stance/sprint/haste/etc.), so a light-footed kit
// is genuinely harder to hit and a heavy loadout pays for its plod in dodge. Folds into the
// same pool, under the same 90 cap. Tunable; 2/pt gives a fast build (~14 move) ~+8, a
// laden one (~7 move) ~-6.
#define MOVE_SPEED_EVA_PER 2
// Batch 187 (owner): the EVADE-COUNTER -- a dodged blow leaves ITS attacker open, and the
// player's NEXT action (only the next; the postlude closes the window) punishes that
// particular monster, spent on the first landed hit like the riposte. This is the dodge
// archetype's attrition tool: shields got block+jar+riposte, evasion procs feed the sword
// arm too instead of merely not-dying. b376 (owner: "perfect accuracy rather than a damage
// boost"): the counter no longer adds damage -- the answer simply CANNOT MISS
// (evadeCounterAimed defeats every dodge and flat projectile-read against the primed foe;
// the old +35% EVADE_COUNTER_DMG_PCT retired). Damage riders live on gear now: the
// brigandine of burrs SNAGS the whiffer (b380) and adds BURR_SNAG_DMG_PCT to every
// answer until the foe lands a blow and rips free.

// monster accuracy: the mirror of the player's own accuracy-vs-monster-dodge. A monster's
// accuracy is SUBTRACTED from the player's evasion% before the dodge roll, so an accurate foe
// can punch through a dodge build. b400 (owner) RETIRED the depth-derived accuracy buff (the
// old MONSTER_ACC_FREE_DEPTH/PER_DEPTH/DEPTH_MAX ramp): it was contrived, a relic of the era of
// stacked all-high late-game builds. A monster's accuracy now comes ONLY from its optional ACC
// die in the catalog (GameData.cpp) -- deep floors add nothing.

// the mirror of player evasion, for the monster's side: a monster's innate DODGE stat is a
// percent chance to duck the player's melee/ranged hit, reduced by the player's accuracy and
// capped here so even the nimblest monster can always still be struck.
#define MONSTER_EVASION_CAP_PCT 75
// b772 (owner round-67 #13): the two deep-floor verbs. Both are about WHERE bodies stand and WHO
// knows about you -- deliberately neither resembles nor negates a player item, which was the
// owner's standing caution on this ask.
// HERALD -- it CALLS. The first time it sees the player it wakes every hostile within this many
// tiles and hands them the player's position. The deep floors' complaint was that foes "fall one
// by one in duels"; a herald is the reason a duel becomes a fight. Once per LIFE (Monster::
// heraldCalled, serialized), never by a friendly, a guardian or the boss.
#define HERALD_CALL_RADIUS 12
// FLANKER -- it WILL NOT QUEUE. While another hostile is already in contact with the player, a
// flanker declines to close and instead circles at this distance, working around to a bearing the
// engaged ally does not hold. Two deliberate consequences: in the open you get surrounded instead
// of served one at a time, and in a CORRIDOR there is nowhere to circle, so holding a doorway is
// exactly as good a tactic as it always was -- the answer the player already has stays an answer.
#define FLANK_HOLD_DIST 2
// ...and it stops circling once it has come round: a bearing this far (in 8-way steps around the
// player) from every engaged ally is open ground, and it closes.
#define FLANK_BEARING_GAP 2
// A flanker that has circled this many actions without finding an opening gives up and closes
// anyway -- a monster that never commits is a monster the player can ignore, which is the exact
// failure b716's Meta Knight stall taught (Monster::guardAdjTurns is a guardian field, so this
// rides the same slowTurns-free path: the counter is local to the AI, recomputed, never stored).
#define FLANK_PATIENCE 6
// b456 (owner round-34): a landed blow on a foe whose dodge chance was at least this % reads as
// caught MID-DODGE (flavour that makes the accuracy-vs-evasion contest legible against nimble foes).
#define EVASION_NOTABLE_PCT 30
// b456: a SPECTRAL foe (a ghost, half-real) dodges BOWS this much better than melee -- a physical
// shaft passes through where a blade still bites. Splits a ghost's melee vs ranged dodge. Not the
// dashing spectrals (shadow assassin): their REFLEX bow read already owns that split.
#define SPECTRAL_BOW_DODGE 15

// precision crits: accuracy's second job. Against the many zero-dodge monsters (and the boss,
// whose innate dodge ignores accuracy entirely) stacked HIT gear used to be pure waste -- the
// systemic reason accuracy items (the circlet-of-focus tier) kept falling out of every loadout.
// Now every point of worn accuracy also feeds a critical-hit chance on every player attack
// (melee, ranged, airborne): crit% = playerAccuracy / CRIT_ACC_DIV, capped, for
// +CRIT_BONUS_PCT% damage on the blow.
#define CRIT_ACC_DIV 3
#define CRIT_BONUS_PCT 50
// b561 (owner round-45): a Gatito blade -- after this many blows traded with a single foe, the
// blade parries its NEXT blow (0 damage) and ripostes with a guaranteed perfect crit, then re-arms.
// b594 (owner round-46 #14): 3 -> 2, so TWO traded blows charge it and the THIRD is parried. The
// charge is tallied BEFORE the dodge roll (TurnHandler), so a blow you WHIFF/evade counts too.
#define GATITO_TURNS 2
// (b710, owner round-60 #1: GATITO_OPENER_CD is RETIRED. b604 hung the hidden dagger's opener on
// the player's primary weapon, which is not what the dagger ever did; b696's 12-action settle was
// a brake invented for that misreading -- 41 of 91 primary swings were openers. With the opener
// back on the blade's OWN 's' stab, the spent action IS the patience, so both are gone.)
#define CRIT_CAP_PCT 30
// Monster crits (batch 52): only ASSASSIN-trait species (the precision killers -- shadow
// assassin, grave dancer, dark elf sharpshooter) can crit; everything else never does.
// A landed blow or arrow rolls MONSTER_CRIT_PCT to strike somewhere vital.
#define MONSTER_CRIT_PCT 15
#define MONSTER_CRIT_BONUS_PCT 50 // mirrors the player's own crit bonus

// Gold-Laced Chainmail dazzle: a blow landing on the wearer answers with a blinding flash --
// every monster in the player's sight goes blind for 1..DAZZLE_TURNS_MAX of its own actions
// (rolled per monster), stumbling erratically and drawn ORANGE while it lasts. The player's
// whole lit area flashes orange for DAZZLE_FLASH_MS as the indicator.
#define DAZZLE_TURNS_MAX 2
#define DAZZLE_FLASH_MS 120
// b651 (owner round-53): a piercing weapon's lane flashes its angle for this long
#define PIERCE_FLASH_MS 110
// b365 (owner): the celestial gold answers in FIRE too -- the monster whose MELEE blow
// landed on the wearer rolls CHAINMAIL_BURN_PCT% to catch alight (BURN_TURNS ticks at
// CHAINMAIL_BURN_DMG; arrows still only meet the dazzle). And the armor earns an 'a':
// WUKONG'S BLESSING -- for WUKONG_FURNACE_TURNS player actions the links remember
// Laozi's furnace and every melee attacker ignites GUARANTEED, the roll waived. The
// gold then cools for WUKONG_FURNACE_CD actions. Both counters saved (vf).
#define CHAINMAIL_BURN_PCT 25
#define CHAINMAIL_BURN_DMG 5
#define WUKONG_FURNACE_TURNS 10
#define WUKONG_FURNACE_CD 60
// b367 (owner): the blessing burns OUTWARD too -- while the window holds, every melee
// blow the wearer lands leaves a FIERCER furnace-fire working in the wound.
#define WUKONG_MELEE_BURN_TURNS 4
#define WUKONG_MELEE_BURN_DMG 5

// floor shape: early floors are compact (rooms clustered in a small region so no
// corridor sprawls); the region grows with depth until deep floors fill the map and
// gain extra corridor loops for complexity.
#define COMPACT_REGION_BASE_W 24 // depth-1 placement-region width  (grows per depth)
#define COMPACT_REGION_STEP_W 6
#define COMPACT_REGION_BASE_H 12 // depth-1 placement-region height (grows per depth)
#define COMPACT_REGION_STEP_H 1
#define COMPACT_DEPTH 3      // depths <= this are kept compact (clustered in a small region)
#define COMPACT_ROOM_MAX_H 5 // early floors use small rooms
#define COMPACT_ROOM_MAX_W 7
// No floor -- early OR deep -- may contain a corridor (4-connected '#' run) longer than
// this; generation retries the layout until it fits. Deep floors stay complex by packing
// MANY small rooms joined by short corridors and a few short loops, not by long hallways.
#define CORRIDOR_MAX_GLOBAL 12
#define CORRIDOR_RETRIES 250 // layout attempts before accepting the best-effort floor
#define EXTRA_LOOP_DEPTH 5   // depths >= this gain extra corridor loops
#define MAX_EXTRA_LOOPS 6
#define EXTRA_LOOP_MAX_SPAN 8 // loops only join rooms this close (keeps added corridors short)

// per-room staircase chances (rolled for every room except the arrival room, which
// always gets an up-stair and never a down-stair); the deepest level has no down-stairs.
#define STAIR_DOWN_PCT 50

// monster line-of-sight: DEFAULT Chebyshev distance a non-telepathic monster can see.
// Species may override via the catalog's trailing `vision` field (GameData.cpp): dim
// vermin and brutes see 3-7 (you can slip past or outrun their sight), hunters and
// archer sentries see 12-14 (they spot you across rooms and bring the pressure).
#define MONSTER_VISION_RANGE 10

// ground ammo is capped at this many shots; average/median ~5 via die clamp at pickup
#define FLOOR_AMMO_MAX 10

// deep-floor monster density: depths >= DEEP_FLOOR_DEPTH bias toward rarer/stronger monsters
#define DEEP_FLOOR_DEPTH 7

// monster danger budgeting (replaces the old fixed per-depth monster count): each level has
// a MINIMUM monster count -- minMonstersForDepth, the table {4,6,9,12,16,20,20,20,30} -- so a
// floor is never just a couple of big threats, and a DANGER CAP = minCount * per-monster
// budget that bounds total THREAT. Monsters are added past the minimum only while they fit
// under the cap, so weak draws yield more monsters and strong draws fewer -- total danger
// stays controlled either way. The boss's danger is exempt on the deepest level.
// Log analysis (241 runs) showed the difficulty curve INVERTED: deaths clustered on depths
// 1-4 (attrition vs trash) while the deep floors were nearly safe. The budget is therefore
// tilted -- a lower base (gentler floors 1-2) with a steeper per-depth rise (meaner 6-8).
#define DANGER_BUDGET_BASE 12     // per-monster danger budget at depth 0 (rises with depth)
#define DANGER_BUDGET_PER_DEPTH 5 // added to the per-monster budget per level of depth
// b386 (owner round-25): the mid band's danger cap runs MIDBAND_DANGER_PCT% on depths
// [MIN,MAX] -- the measured d5->d6 threat cliff gets a staircase. Cap only; the minimum
// body counts (incl. b77's d3 trim) are untouched. REVERT HERE FIRST if the next logs
// show mid deaths climbing (the b77 lesson: one lever at a time, re-read logs between).
// b416 (round-31 logs): REVERTED 115 -> 100, exactly as flagged. Mid deaths climbed from
// ONE (r25) to ELEVEN of seventeen (d4-6: wisp x2, sharpshooter, assassin, razorfiend,
// bear, Usagi, Casper, Rory, BFB/MOAB) with per-floor damage intake 300-430 against
// ~100-250 of healing. The staircase overshot; the cap goes back to flat.
#define MIDBAND_DANGER_MIN_DEPTH 3
#define MIDBAND_DANGER_MAX_DEPTH 5
#define MIDBAND_DANGER_PCT 100
#define MONSTER_HARD_CAP 60       // absolute ceiling on monsters per level (array/queue sizing)
// While still placing the guaranteed-minimum monsters, an over-budget candidate is rerolled
// up to this many times to find one that fits the danger cap before being accepted anyway.
// Keeps the minimum count from blowing far past the cap when early draws roll big.
#define MIN_COUNT_FIT_TRIES 50
// Per-monster danger CEILING: no single monster whose intrinsic danger exceeds this may
// spawn on the given floor -- applied even to the guaranteed-minimum monsters, so a very
// strong creature (e.g. the C++ Program, the Amazon Lich Queen, Durin's Bane) is kept off
// the shallow floors entirely until the player is deep enough to face it.
#define MONSTER_DANGER_CEIL_BASE 18      // depth-1 single-monster danger ceiling (22->18:
                                         // an unlucky strong draw on floor 1-2 was the top
                                         // killer of fresh characters in the playtest logs)
#define MONSTER_DANGER_CEIL_PER_DEPTH 16 // ceiling rises this much per level of depth
// Durability weighting in monsterDanger. HP used to contribute only HP/8, so a 130-HP
// damage-sponge (SpongeBob, the Hardware Bug) scored low enough to slip onto a shallow floor
// despite being un-out-tradeable. HP now divides by a smaller number (weighs more), and HP
// past a soft cap adds an extra, steeper penalty so the real walls of HP are forced onto the
// deep floors where the danger ceiling is high enough to admit them.
#define HP_DANGER_DIVISOR 6      // base HP -> danger (was an inline /8; lower = HP matters more)
#define HP_DANGER_SOFTCAP 80     // HP beyond this is "too bulky for a shallow floor"
#define HP_DANGER_OVER_DIVISOR 3 // each point of HP above the soft cap adds 1/this to danger

// --- tactical-combat batch (log-driven) --------------------------------------------
// (b621, owner round-50 #2: the MISS STREAK is GONE -- "a relic of an earlier development
// stage... contrived/artificial". Consecutive dodges no longer buy accuracy on the next
// swing; Monster::missStreak and MISS_STREAK_ACC_STEP are deleted whole. What used to feed
// that ledger now applies the REAL stagger below.)
// THE STAGGER (b621): a staggered foe's next STAGGER_TURNS actions run at HALF PACE -- the
// one meaning the word carries now, shared by every source of it (a landed mace blow, the
// joust, the grapnel haul, the thunderclap/stomp, the daisho cross, the falcon's dive).
// It rides Monster::slowTurns, the same counter Mike Tyson's Gloves already used, so tempo
// loss is one system. Effects that cost a whole ACTION are STUNS (frozen / chargeStunned)
// and are named that way -- see the maul quake and the coconut charge.
#define STAGGER_TURNS 2
// ARCHER monsters shoot from range: with line of sight and the player inside [MIN..RANGE]
// Chebyshev tiles, an aware archer fires instead of moving (adjacent it just melees).
// Positioning finally matters: break the sightline, close the gap, or out-range it.
#define ARCHER_RANGE 6
#define ARCHER_MIN_RANGE 2
// Unintelligent archers (skeletal archer, kobold slinger -- no INTELLIGENCE trait) have
// naturally imperfect aim: each shot only has this % chance to be on target at all, rolled
// BEFORE the player's evasion. Smart archers (dark elf sharpshooter, the deadeye) aim true.
#define ARCHER_LOWTIER_HIT_PCT 75
// VENOM monsters: a landed hit has VENOM_PROC_PCT% chance to poison -- VENOM_DMG HP lost per
// player turn for VENOM_TURNS turns. EATING ANY FOOD CURES IT, turning rations from pure
// heals into an antidote resource. (Turns 8->6: a single depth-2 viper fight was logging
// 32 poison HP across two procs -- a near-run-ender before the player owns spare rations.)
#define VENOM_PROC_PCT 40
#define VENOM_TURNS 6
#define VENOM_DMG 2
// Tactical consumables: the smoke bomb blinds every monster to the player for SMOKE_TURNS
// player turns (the escape button attrition deaths were missing); the player's own attack
// disperses it. The draught of swiftness adds HASTE_SPEED_BONUS speed for HASTE_TURNS turns.
#define SMOKE_TURNS 6
// The cloud is a real cloud now: everything within this Chebyshev radius of the detonation
// point is obscured from the PLAYER too (tiles blue, contents hidden, untargetable) -- it
// buys escape time but costs the fleeing player their own eyes on the room.
#define SMOKE_CLOUD_RADIUS 4
#define HASTE_TURNS 10        // b210 (owner: "nerf potion of swiftness turns to 10 max")
#define HASTE_SPEED_BONUS 5
// Batch 210 (owner: "maybe adding more consumables, similar to potion of swiftness and
// smoke bomb would be good"): two more tactical bottles on the same 10-action window.
#define STONESKIN_TURNS 10
#define STONESKIN_DEF 25        // flat defense while the draught holds (mitigation curve)
#define QUICKSILVER_TURNS 10
#define QUICKSILVER_EVA_PCT 25  // flat evasion while the philter holds (normal cap applies)
// Shop gold sinks: permanently hone the EQUIPPED weapon / armor piece. Prices now scale
// LINEARLY (base + step*timesBought) so repeat honing stays affordable deep, and the bonus
// lives on that item instance -- swapping gear abandons it.
// b796 (owner round-76): the smith services are RETIRED -- 'S' sharpen and 'T' temper left the
// counter (the constants stay for the tombstone; sharpenBought/temperBought stay serialized).
#define SHOP_SHARPEN_COST 100 // base cost: +SHOP_SHARPEN_AMT base damage to the equipped melee weapon
#define SHOP_SHARPEN_STEP 50  // linear price step per sharpen already bought (100,150,200,...)
#define SHOP_SHARPEN_AMT 2
#define SHOP_TEMPER_COST 90   // base cost: +SHOP_TEMPER_AMT base defense to the equipped body armor
#define SHOP_TEMPER_STEP 50   // linear price step per temper already bought (90,140,190,...)
#define SHOP_TEMPER_AMT 2
// Straggler sense: hunting the last wanderers was most of the deep-floor slog (85% of deep
// turns were walking). The sidebar always shows how many foes remain; once this few are
// left it also points toward the nearest one.
#define FOES_SENSE_COUNT 3

// --- two-handed weapons & Miyamoto's Daisho ---------------------------------------
// A two-handed weapon (itemTwoHanded) fills BOTH hands: equipping one stows the off-hand
// item, and nothing can be equipped to the off-hand slot while it's wielded. The lost
// shield/parrying-dagger slot is the price of their bigger numbers.
// Miyamoto's Daisho is the two-handed ARTIFACT: paired blades the player DIRECTS each turn.
// Bumping a foe opens the two-blade exchange: each blade in turn (Kanesada the katana, then
// Kunihiro the wakizashi) chooses attack or guard, and its own adjacent target. Attacks
// strike immediately (the wakizashi at DAISHO_WAKI_PCT%); a guarding blade parries every
// melee blow its chosen foe lands until the player's next action (katana cutting
// DAISHO_PARRY_KATANA_PCT% of the damage, wakizashi DAISHO_PARRY_WAKI_PCT%). ESC anywhere
// in the exchange abandons it with no time spent.
#define DAISHO_WAKI_PCT 70          // the RONIN SHADE's wakizashi lead deals this % of its katana
                                    // (guardian only; the PLAYER's blades now roll their own dice)
// Batch 83 (owner): the player's two blades roll DIFFERENT dice, not a shared multiplier. The
// katana is the weapon's DAMAGE die in GameData (75+3d5); the wakizashi is this hardcoded die
// (45+3d5) -- it can't live in the daisho's SPECIAL slot because meleePierce reads any weapon's
// nonzero SPECIAL as a pike/halberd pierce. daishoBladeDamage() sums either blade with the same
// fists/perma/worn-gear a normal swing gets.
#define DAISHO_WAKI_DAM_LO 48    // b622: the wakizashi draws 48..60 (was 45+3d5 -- same mean, 54)
#define DAISHO_WAKI_DAM_SPREAD 12
// The Daisho's 's' artifact move -- CROSSING SLASH (十字斬り): both blades cross one adjacent
// foe as a single motion, UNDODGEABLE, then leave it staggered. b229 (owner: "still dealing
// ridiculous damage", logged 193-244): the payload is the KATANA's normal package alone --
// the wakizashi contributes the LOCK, not a second payload. Certainty is the button.
#define DAISHO_CROSS_CRIT_PCT 0     // b206 (owner: "way too powerful"): no more forced crit --
                                    // the slash crits at the player's normal precision rate
#define DAISHO_CROSS_STAGGER STAGGER_TURNS // ...and STAGGERS the survivor (half pace, b621)
#define DAISHO_CROSS_TIME_PCT 140   // ...but it is a committed motion: 40% slower than a normal swing
// b572 (owner round-45, daisho DUAL TEMPO): the bump attack alternates two blades on two tempos --
// a fast WAKIZASHI jab (light hit, DAISHO_WAKI_TIME_PCT of a normal action) and a slow KATANA cut
// (full hit, DAISHO_KATANA_TIME_PCT). Jab-then-cut reads as two actions across a round; the pair's
// total time undercuts two normal swings, so the paired blades act oftener (the artifact's edge).
#define DAISHO_WAKI_TIME_PCT 55
#define DAISHO_KATANA_TIME_PCT 120
#define DAISHO_PARRY_KATANA_PCT 55  // katana guard: the guarded foe's melee damage reduced by
                                    // this % (50 -> 55, batch 58: the owner asked for a touch more)
#define DAISHO_PARRY_WAKI_PCT 40    // wakizashi guard: weaker than the katana's (35 -> 40, b58)
// Batch 58 (owner spec) -- the paired blades also answer what ISN'T a duel:
#define DAISHO_ARROW_SLICE_PCT 50   // flat chance to cut an incoming arrow from the air, rolled
                                    // before evasion and immune to its cap ("no matter what");
                                    // the REFLEX-ambush opener is ALWAYS parried (TurnHandler)
// The ronin shade (the Daisho's guardian) answers a parried blow in the same breath: its
// free blade ripostes for DAISHO_RIPOSTE_PCT% of a normal hit (the player's evasion applies,
// and the riposte never outright kills -- it leaves the player at 1 HP at worst).
#define DAISHO_RIPOSTE_PCT 50

// The steel mace STAGGERS: each landed mace blow rings the target's skull and its next
// STAGGER_TURNS actions come at half pace (b621 -- it fed the retired miss-streak ledger
// before). Its identity vs the swingy battleaxe (variance) and the precise war pike (accuracy);
// the mace's old weight-15 speed tax made it vendor trash in every logged run (weight now 8).
#define MACE_STAGGER_STACKS STAGGER_TURNS

// When an artifact spawns on a floor, the rest of that floor's gear budget is squeezed:
// the power cap is divided by this and the extra high-power allowance drops to zero. The
// artifact IS the floor's prize; it shouldn't arrive with an entourage of near-prizes.
#define ARTIFACT_POWER_SQUEEZE_DIV 2

// wandering AI: a smart monster that has lost sight of the player keeps a short trail of
// the cells it most recently walked and, WANDER_AVOID_PCT% of the time, steps onto ground
// it has NOT recently covered -- so it sweeps new territory instead of pacing in place.
#define WANDER_TRAIL_LEN 12
#define WANDER_AVOID_PCT 80

// (b345, owner: the DEEP_ROOM_SHRINK_* deep-floor small-room bias -- shrunken maxima,
// min-of-two-rolls size skew, DEEP_EXTRA_ROOMS coverage top-up -- is removed outright.)

// extra color: an orange pair (index past the base colors) used to tint the player's
// vision radius in the 'l' full-map view. ORANGE_COLOR_IDX is a redefinable color slot;
// terminals that can't change colors fall back to yellow for ORANGE_PAIR (see Main.cpp).
//
// b774: the three redefinable slots moved from 8/9/10 to 16/17/18. Indices 8-15 are not spare
// -- they are the BRIGHT half of the 16-colour palette, the shades a bold attribute selects.
// ncurses hides that (it brightens with a terminal attribute, not a palette index), but
// PDCurses on Windows rewrites the real console palette entry, so redefining 9 and 10 recoloured
// bright blue and bright green for everything else on screen. 16+ is the start of the 6x6x6
// cube on both -- genuinely spare, and on Windows it takes the true-colour path rather than a
// console palette write that a conpty host may refuse outright.
// (The *_PAIR numbers are unrelated to the colour indices and did not move.)
#define ORANGE_COLOR_IDX 16
#define ORANGE_PAIR 8
// Gray, for the restless shades (batch 42); falls back to white if colors can't change.
#define GRAY_COLOR_IDX 17
#define GRAY_PAIR 9
// Pink, for prize-band gear on the floor (batch 205, owner: "make all prize-class gear a
// unique color") -- value >= HIGH_VALUE_RRTY, non-artifact. Falls back to magenta.
#define PINK_COLOR_IDX 18
#define PINK_PAIR 10

// b774 -- the narrowest screen the UI is actually DRAWN for, which is not the map's width.
// The map ends at MAX_USE_COL, the divider sits at SIDEBAR_DIV_COL and the sidebar's text
// starts at SIDEBAR_COL(117): the longest lines it paints are an equipment row (a label field
// plus a 29-character item name) and the "Depth d Speed Mv/Atk/Rng" row once its figures carry
// buff bangs -- both past column 150. Curses WRAPS what does not fit, so an overrun of even
// one character lands on column 0 of the next row, which is the map's left border. b773 asked
// the Windows console for exactly COLS(150) and pinned the screen one column too narrow: the
// last digit of the speed row appeared as a stray glyph in the border.
#define SCREEN_MIN_COLS (SIDEBAR_COL + 55)
// b775: MESSAGE_ROW + 2 was never enough even before the gap -- the deepest thing painted down
// here is a three-line prompt at MESSAGE_ROW + 2, which a screen of exactly MESSAGE_ROW + 2 rows
// cannot hold (rows are 0-based), and the passive feed wants a few more under that again. Ask
// for real headroom; Main.cpp steps down if the console refuses.
#define SCREEN_MIN_ROWS (MESSAGE_ROW + 6)
// b807 (owner round-78 #1): how many floor items the ';' picker will hold at once. A floor never
// carries anything like this many (DEEP_ITEM_HARD_CAP plus the utility quotas), so the cap is a
// bound on the array and not a rule about the game.
#define FLOOR_PICK_MAX 256

// keyboard input
#define ESC_KEY 27         // raw ncurses escape keycode
#define ESC_SENTINEL (-69) // charToInt's "escape pressed" return value

// player tuning
#define MAX_HP 100
#define BASE_VISION 3
#define TURN_BASE 1000 // ticks until next action = TURN_BASE / speed
// Movement speed is recomputed from equipment: base + sum(item SPEED) - totalWeight/divisor.
// Heavier loadouts march less often, so armor/weapon weight is a real trade-off; clamped so a
// fully-burdened player still gets turns. (A 12-weight gap = exactly 1 speed.)
// Softened 6->8 + carry 50->25 + floor 5->6 after the 2026-07 playtests; softened again 8->12
// in batch 68: the same pin came back ("very often pinned at 6") because an ORDINARY mid-game
// loadout (eq ~30 + half of ~15 carried = weight ~36) ate the full 4 points between base 10
// and the floor -- the penalty saturated, so more weight cost nothing and lighter gear bought
// nothing. At /12 that loadout pays -2..-3 and only committed heavy builds (bulwark + plate +
// crossbow, weight 55+) reach the floor -- which is what striding boots / the solid suspenders
// are for. Weight should shape builds, not delete the player's turns.
#define BASE_PLAYER_SPEED 10
// Off-hand 's' verbs (shield brace, dagger flick, light trick, warhorn) are priced off THIS
// flat speed (batch 95, owner: "using an off-hand item should have its own speed stat, default
// 10 unless otherwise specified"), NOT the main weapon's attack speed -- so a heavy main hand no
// longer drags a shield up slower. Per-item feel still rides g_playerActionTimePct (the hidden
// dagger's 67% flick, the quick brace). Two-hander WEAPON 's' moves keep ACT_MELEE.
#define OFFHAND_ACTION_SPEED 10
#define WEIGHT_SPEED_DIVISOR 12
#define SONIC_DASH_CRIT_PCT 50    // b575 (#42): Sonic's Blue High-Tops HOMING DASH -- bonus crit on the arrival strike
// b750 (owner round-65): "every two steps taken along the same line increase all three speed stats
// by 1, when the player chooses any other turn-consuming action it drops it by 1 (until they are
// back at their normal speed). Keep the homing attack, but give it a 10% chance to miss and stun
// the player for a turn."
// This RETIRES the batch-63 pin (DOUBLE_STEP_IDLE_SPEED and applyDoubleStepPace with it). The pin
// set all three paces to 1.5x the fastest thing in sight, which made the boots' whole promise a
// number the player never chose and never saw -- and made SPEED THE WRONG THING TO BUILD while
// wearing them, since gear, haste and weight were all overwritten. The ramp puts the promise back
// in the player's hands: run in a straight line and you become a blur; stop, turn to fight, or do
// anything that is not a stride and it bleeds away one point at a time.
// THE CAP IS MEASURED, not guessed. Over 360 generated floors the longest straight open lane
// averages 39.8 tiles (max 112), so an uncapped ramp would reach +20 speed on a typical floor and
// +56 on the worst -- against a base player speed of 10. The old pin's own ceiling was ~1.5x the
// fastest catalog monster (~18), i.e. about +17 over base, handed over for free. 12 sits just
// under that: the same order of speed as before, but earned by a 24-tile run instead of granted
// for standing in a room with something quick.
#define SONIC_STEPS_PER_STACK 2   // strides along one line per +1 to all three paces
#define SONIC_STACK_MAX 12        // ...and the ceiling on that ramp (see the measurement above)
#define SONIC_DASH_WHIFF_PCT 10   // ...the homing dash overshoots this often: no hit, and the
                                  // wearer loses the next action picking themselves up
// Carried (un-equipped) inventory items drag on speed at this % of their full weight.
// 25 -> 100 in the scarcity rework proved too harsh (playtest: it pushed players to leave
// loot on the ground until the layer was cleared and haul it in one slow trip -- pure
// backtracking). Halved to 50: hauling still costs real speed, carrying-as-you-go doesn't
// feel punished. The solid suspenders / boots of striding still buy capacity back.
#define CARRY_WEIGHT_PCT 50
#define MIN_PLAYER_SPEED 6

// spawn balancing: items whose combat power (itemPower) exceeds this, and all
// artifacts, are barred from spawning in the player's start room.
#define START_ROOM_POWER_CAP 100
// b796 (owner round-76): at most this many items may GENERATE in the arrival room, whatever
// path deals them (budget loop, pity, utility, re-scatter; the prize slot bars the room
// outright). The depth-1 starter-arm trio overfills it on purpose and then IS the room.
#define SPAWN_ROOM_ITEM_CAP 2

// Item-power concentration check (replaces the old start-centered power gradient): after a
// level's gear is placed, the map is split into a POWER_GRID_ROWS x POWER_GRID_COLS coarse grid
// and the itemPower in each block is summed. If a single block hoards more than
// POWER_CONCENTRATION_PCT% of the level's total item power (all the good loot piled in one
// corner), the gear items are pulled up and re-scattered round-robin across the grid blocks so
// the power is spread out. High-power items are still kept out of the player's start room.
#define POWER_GRID_ROWS 3
#define POWER_GRID_COLS 4
#define POWER_CONCENTRATION_PCT 50 // one block holding more than this % of total power triggers a re-scatter

// cell hardness sentinels (overloaded onto Cell.hardness)
#define BORDER_HARDNESS 255
#define DIG_RATE 85         // hardness chipped away per tunneling action
#define DIG_SFX_RADIUS 3    // a tunneler BREAKING THROUGH a rock tile within this Chebyshev
                            // radius of the player is audible (batch 71: the scratch in the
                            // wall you can hear but not yet see)
#define UNSEEN_HARDNESS 999 // also used as the "no cell selected" coordinate
#define INVALID_COORD 999
#define REMEMBERED_HARDNESS (-999)
#define LIT_HARDNESS (-2910) // cell currently inside the player's light radius

// --- on-screen flash windows (real wall-clock ms; see nowMs) ------------------------
// An entity that just took damage briefly flashes red (white if it's normally red), and a
// monster that just NOTICED the player shows a red '!' over its sprite. Both expire on the
// real clock so they show for "a moment" regardless of turn pacing / idle repaints.
#define DAMAGE_FLASH_MS 260
// b777 (owner round-71 #1): the notice alert is HALF as long as it was (500 -> 250), and it is
// no longer only a clock -- clearNoticeFlash cancels it the moment the flashed body ACTS and the
// moment the PLAYER does, so a '!' can never sit over a sprite the player is trying to identify.
#define NOTICE_FLASH_MS 250
// b505 (owner round-39): the chime of warning is a RADAR now -- it paints the nearest foe's tile
// red on the map, resampled every CHIME_UPDATE_TURNS player actions (a periodic ping, not a
// perfect live track -- it warns of the bearing, it doesn't tail the target frame-by-frame).
#define CHIME_UPDATE_TURNS 3
// b521 (owner round-41): the radar only reaches so far -- a foe farther than this (Chebyshev
// tiles) is beyond the chime's warning and paints no blip. And the blip shows a plain '?', hidden
// only while NO foe stands in the player's own sight (Render's anyFoeVisible gate).
#define CHIME_MARKER_MAX_RANGE 15
// b320 (owner): Master Kohga's disguise tell -- his bait item blinks red this long, once,
// the first time it enters the player's sight (non-blocking; the idle repaint clock,
// ARTIFACT_FLASH_MS, reverts it on the next frame).
#define BAIT_FLASH_MS 260
#define SHARD_FLASH_MS 150 // b480 (owner round-36; 200->150 b482): a hidden jewel shard's quick blue floor-flash (25% faster)
// b582 (owner round-45 #19): the FIRST jewel shard collected reveals itself with a blocking
// flourish -- its tile blinks bold blue, and the player can take no action until it
// settles. These are the blink's beats (the lit half a touch longer than the dark).
// b783 (owner round-75): "make first shard flash 4 times during cutscene" -- 2 -> 4.
#define SHARD_REVEAL_BLINKS 4
#define SHARD_REVEAL_ON_MS 200
#define SHARD_REVEAL_OFF_MS 140

// --- monster awareness / Majora's Mask invisibility ---------------------------------
// While the player wears Majora's Mask they are invisible: sight ALONE never reveals them, so an
// unaware monster just wanders (no hunting, no "wander attack") no matter how long it "sees" the
// player. The only thing that can give the player away is ATTACKING: each strike from invisibility
// has a MASK_NOTICE_PERMILLE-out-of-10000 chance to make the struck monster notice and turn
// hostile; otherwise the player stays hidden and can keep landing sneak strikes. A monster that
// loses sight of the player forgets again (regaining the player's stealth + sneak bonus).
// When a masked player first walks into a monster's vision the monster does a confused
// double-take -- a blue '?' flashes over it and a questioning chirp plays (SFX_QUESTION) --
// but it stays unaware. Striking an unaware monster deals +MASK_SNEAK_BONUS_PCT% damage, shown
// with a "sneakstrike" callout and a distinct hit sound (SFX_SNEAK). b343 (owner): the same
// blow also finds vitals far more often -- +MASK_SNEAK_CRIT_PCT crit chance, riding past
// CRIT_CAP_PCT the way the warbow's extraCritPct does (an unguarded back has no cap).
#define MASK_NOTICE_PERMILLE 6666 // out of 10000 -> 66.66% chance, per attack, the struck monster notices
// A TELEPATH with no direct line of sight only faintly registers a masked player's attack:
// this out-of-10000 chance (1/10) to lock on, vs the full MASK_NOTICE_PERMILLE with a sightline.
#define TELEPATH_NO_LOS_NOTICE_PERMILLE 1000
#define MASK_SNEAK_BONUS_PCT 50  // bonus damage when hitting an unaware (unsuspecting) monster
#define MASK_SNEAK_CRIT_PCT 50   // b343 (owner): bonus crit chance on that same sneakstrike blow
// Batch 105 (owner): the mask no longer fools a thinking creature FOREVER. An INTELLIGENCE
// monster that keeps the masked player in unbroken view for this many of its own actions
// puts it together and turns aware (Monster::maskStare counts; any break in sight resets it).
#define MASK_STARE_ACTIONS 10  // batch 170 (owner): 5 -> 10 -- the disguise holds twice as long
// b607 (owner round-48 #5): a DULL (non-INTELLIGENCE) watcher isn't fooled forever either -- keep
// the masked player in unbroken view for this many of its own actions and it too turns aware. Set
// longer than the thinking stare above (a dim mind takes more looking to put it together).
#define MASK_STARE_DUMB_ACTIONS 15
// b607 (owner round-48 #6): an ERRATIC mind can't hold a masked quarry. While the player wears the
// mask, an already-aware erratic foe has this % chance EACH of its turns to lose the thread and
// wander off again (it must then re-notice like anything else). A mask-piercer is immune.
#define MASK_ERRATIC_FORGET_PCT 25
// b402 (owner: "same idea that applies to cloak of levitation should apply to majora's mask"):
// an INTELLIGENCE monster the masked player has HIT no longer forgets the instant it loses
// sight. Like the Cloak's knowsFlier, it keeps the scent (Monster::maskMemory) for this many of
// its OWN actions before the trail goes cold -- killing the bow-and-duck sneakstrike farm (hit,
// step behind a wall, lean out for a free sneakstrike, repeat). Refreshed by each fresh hit.
#define MASK_MEMORY_TURNS 10

// --- the One Ring's veil (b324, owner rework) ----------------------------------------
// 'a' with the One Ring bound slips the player half into the wraith-world: invisible, the
// whole map drained to gray (bright gray = lit, dim = remembered), and the Ring drinking
// ONE_RING_VEIL_DRAIN HP per player action. Unlike Majora's Mask nothing goes UNAWARE --
// every monster within ONE_RING_PRESENCE_RADIUS feels the Ring and turns restless (so no
// sneakstrike bonus; the owner's line: "no bonus damage like majora's mask"). They just
// cannot PLACE the player: far out, the pull gives a heading (they drift down the ordinary
// hunt path); inside ONE_RING_SENSE_RADIUS the wrongness is everywhere and the trail
// dissolves into milling. The player's own attack pins them (Monster::knowsVeiled): the
// struck foe and every onlooker with a sightline hunts for real until the veil drops.
#define ONE_RING_VEIL_EVA_PCT 30     // flat evasion while veiled, atop the ring's own 20 dodge (50 total, owner)
#define ONE_RING_VEIL_DRAIN 1        // HP the Ring drinks per player action while the veil is up
#define ONE_RING_SENSE_RADIUS 6      // closer than this, an unpinned monster loses the trail and mills
#define ONE_RING_PRESENCE_RADIUS 18  // how far the Ring's presence is FELT (restless-aware, no location)

// Batch 179 (owner spec): OPPORTUNIST monsters hang this many tiles out of reach, watching,
// and only commit when the player is engaged with another monster, bloodied below half, or
// has wounded them. Cornered (no step opens the gap), they turn and fight.
// b837: the DULL lurker's ring only -- an INTELLIGENT one hangs at playerMeleeReach + 1.
#define OPP_LURK_DIST 3

// --- item-spawn rarity decay --------------------------------------------------------
// Once an item has been generated ITEM_DECAY_THRESHOLD times across the run, each further
// generation cuts its spawn odds by ITEM_DECAY_PCT% (cumulative), capped at ITEM_DECAY_MAX_STACKS
// stacks (so at most a 90% reduction). Frees up the rarity rolls for the higher-tier gear the
// player actually wants on the mid-depth floors.
#define ITEM_DECAY_THRESHOLD 4
#define ITEM_DECAY_PCT 10
#define ITEM_DECAY_MAX_STACKS 9

// --- depth-9 boss special properties (bitmask stored in Monster.bossProps) -----------
// On first arrival at depth 9 the boss is granted ONE property whose criterion the player's
// build meets (random among those that qualify), plus one extra random property per artifact
// the player owns. See spawnBoss (selection/setup) and TurnHandler (combat effects).
#define BOSS_BYPASS_EVASION 0x01 // ignores the player's evasion (always lands its blow)
#define BOSS_ENRAGE 0x02         // enrages on projectile hits: each shot adds speed+damage (see below)
#define BOSS_ACCURACY_HP 0x04    // spawns with bonus HP = playerAccuracy * BOSS_ACC_HP_MULT
#define BOSS_COPY_BOOSTS 0x08    // adds the player's non-weapon damage boosts to its own damage
#define BOSS_COUNTERSTRIKE 0x10  // strikes back instantly every time the player attacks it
#define BOSS_INVIS 0x20          // periodically turns invisible (can't be seen or targeted)
#define BOSS_STUN 0x40           // its hits have BOSS_STUN_PCT% chance to stun (skip player's turn)
#define BOSS_PROP_COUNT 7
// criteria thresholds for granting each property (read off the player's build at depth-9 entry)
#define BOSS_EVASION_THRESH 40   // "high evasion": player evasion% >= this
#define BOSS_RANGED_THRESH 90    // "90+ ranged damage"
#define BOSS_ACCURACY_THRESH 50  // "very high accuracy"
#define BOSS_COMBINED_THRESH 150 // "150 combined melee + ranged attack"
#define BOSS_SPEED_THRESH 20     // "20+ speed"
#define BOSS_VISION_THRESH 10    // "10+ vision"
#define BOSS_DEFENSE_THRESH 60   // "60+ defense"
#define BOSS_ACC_HP_MULT 15      // BOSS_ACCURACY_HP: bonus HP = accuracy * this
#define BOSS_ENRAGE_HP 200       // BOSS_ENRAGE: one-time shadow-HP buffer granted at spawn
#define BOSS_ENRAGE_SPEED 1      // BOSS_ENRAGE: speed gained per projectile hit
#define BOSS_ENRAGE_DMG 10       // BOSS_ENRAGE: base damage gained per projectile hit
#define BOSS_STUN_PCT 50         // BOSS_STUN: % chance a boss hit stuns the player
#define BOSS_STUN_MAX_CHAIN 2    // b399 (owner: "boss should not be able to stunlock player
                                 // for more than 2 turns in a row -- I got stunned ~5 times"):
                                 // most consecutive player actions a boss stun may cost. Once
                                 // the chain hits this, the next boss stun is refused until the
                                 // player lands a free action (PC::bossStunChain resets it).
#define BOSS_INVIS_PERIOD 6      // BOSS_INVIS: cycle length, in player turns
#define BOSS_INVIS_ON 2          // BOSS_INVIS: invisible for this many turns of each cycle
#define BOSS_INVIS_DASH_STEPS 3  // BOSS_INVIS: erratic double-speed lunges made as it phases out

// --- artifact guardians (Batch 28) ---------------------------------------------------
// Every artifact that spawns on a floor now arrives with a themed guardian monster (see
// Guardians.cpp for the bestiary; Monster::artifactKind holds its AK_* kind). Guardians
// flash like the boss and announce themselves ("This is a fearsome enemy...") on first
// sight. The floor's monster danger budget is CUT by GUARD_DANGER_CUT_PCT to pay for the
// guardian; a Heart-of-the-Ocean floor instead RAISES it (every monster carries a shard).
#define GUARD_DANGER_CUT_PCT 10    // % removed from the danger cap when a guardian spawns (owner: was 33 -- a guardian floor was too sparse)
// Guardian descent scaling (per floor below ARTIFACT_MIN_DEPTH). The old linear-only steps
// (+hpStep HP, +3 dmg, +1 spd/2 floors) fell far behind the rabble's compounding
// +25%-HP-per-depth ramp -- floor-8 guardians were pushovers next to their own floor's mobs.
// HP now also compounds and the damage/evasion steps are steeper; floor-5 stats unchanged.
#define GUARD_DEPTH_HP_PCT 20   // guardian HP +this% per floor below the min depth (on top of hpStep)
#define GUARD_DEPTH_DMG_STEP 6  // guardian damage base +this per floor below the min depth (was +3)
#define GUARD_DEPTH_EVA_STEP 2  // guardian evasion +this per floor below the min depth
#define GUARD_EVA_CAP 45        // ceiling on scaled guardian evasion
// b469 (owner round-35: "many guardians feel like pushovers, especially on later floors"): a
// STACKED build steamrolls a guardian tuned near its base, and b400 left guardians at 0 accuracy
// so a dodge build is untouchable. Scale the guardian's MENACE by the artifacts the player
// ALREADY holds (worn + pack) -- the more you've conquered, the fiercer the next warden, and it
// finally has the accuracy to land on a dodge-stacker. The first guardian a run meets holds
// nothing yet, so it is unchanged; a tougher guardian pays no more gold (worth pegs the cap).
#define GUARD_ARTIFACT_HP_PCT 20   // +% guardian HP per held artifact
#define GUARD_ARTIFACT_DMG_PCT 12  // +% guardian damage (added to the die's flat base) per held artifact
#define GUARD_ARTIFACT_ACC 9       // guardian accuracy per held artifact (cuts the player's evasion directly)
#define GUARD_ARTIFACT_ACC_CAP 30  // ...capped so a dodge build still slips some blows
#define HEART_DANGER_BOOST_PCT 50  // % ADDED to the danger cap on a Heart-of-the-Ocean floor
// b479/b480 (owner round-36): the Heart is story-gated. LOITER in Henrick's shop (b701: for
// HEART_STORY_SHOP_MS of one visit) before HEART_STORY_FLOOR and he tells his tale, forcing the
// Heart onto that floor (the ONLY way it now spawns). Its HEART_SHARD_TOTAL shards: 1 rides the
// strongest monster, the rest are hidden in the floor (<= HEART_SHARD_PER_ROOM per room), each
// flashing blue with a 1-in-HEART_SHARD_FLASH_DENOM chance per player action.
// b535 (owner round-42): the count is WEIGHTED (openShop: buy/sell 2, buy/sell-cancel 1,
// equip/unequip 1) rather than one-per-keypress; the test is now >= this. b552 (owner round-44):
// raised back 15 -> 20 (a little more lingering earns the tale). b586 (owner round-46): +10 -> 30
// (the cutscene should take a touch more dawdling to trigger).
// b680 (owner round-56 #7): "spend 15 turns AND 3 minutes of real time". 30 -> 15 on the actions,
// and a WALL-CLOCK gate beside it -- the action tally alone could be paid in twenty seconds of
// key-mashing, which is browsing, not loitering. BOTH must be met, and both are per-visit (b502):
// the tale is earned by standing at the counter, not by passing through it often.
// b701 (owner round-58 #7): "change heart of the ocean trigger to be 1.5 minutes but it resets
// every henrick interaction". THE CLOCK IS THE TRIGGER now, on its own -- three minutes of one
// unbroken visit was a bar nobody was going to clear by accident (known issue 5 called it: the
// Heart may simply be unreachable), and the action tally was a second lock on a door that already
// had one. HEART_STORY_SHOP_ACTIONS is retired with it. The reset stays exactly where b502 put it:
// the stopwatch starts at the top of every Henrick interaction, so 90 seconds must be spent in a
// SINGLE visit and time at his counter never banks across floors.
// (HEART_STORY_SHOP_ACTIONS retired b701.)
// b716 (owner round-62 #1): "make sure the trigger fires as soon as both conditions are met -- I
// did a bunch of actions, waited a while, then when I did one MORE action it triggered". Since
// b701 the trigger is a CLOCK, and a clock comes true while the player is standing still -- but
// the test only ever ran at the bottom of a key that did something at the counter, so the tale
// waited, silently due, for one more keystroke. It is polled now: the counter's wait for input
// wakes every HEART_TALE_POLL_MS and re-tests, so the tale lands the moment it is owed.
// b749 (owner round-65): "henrick firing the heart of the ocean story should be conditional on
// 90s AND a depth-scaled number of actions that would be slightly unusual (on the high side) for
// the player to spend in the shop, with prior testing indicating that ~20 is correct for the
// deepest layers". So the action tally comes BACK beside the clock -- but depth-scaled, which is
// the piece every earlier version was missing. A flat bar (b535's 20, b586's 30, b680's 15) is
// unclearable on floor 2, where the player has 200 gold and four wares to look at, and trivial on
// floor 8, where a full loadout takes a dozen keys just to re-fit. Both b680's reasons still hold:
// the clock alone can be waited out by walking away from the keyboard, and the tally alone can be
// paid in twenty seconds of mashing. Together they mean STANDING AT THE COUNTER, DOING THINGS.
// The ramp is measured against HEART_STORY_FLOOR, not MAX_DEPTH: the tale needs a floor still
// AHEAD to put the Heart on, so the deepest visit that can ever tell it is the one at
// HEART_STORY_FLOOR, and that is the visit the owner's ~20 was measured at.
// b789 (owner round-75 #23): the trade menu's sprite shimmer -- ms per aura frame while the
// pages poll for a key (gameGetchTimed; the wait IS the animation clock, like shopWaitKey).
#define HEART_SPRITE_FRAME_MS 150
// b783 (owner round-75): "increase heart of the ocean trigger time to 4 minutes" -- 90000 -> 240000.
#define HEART_STORY_SHOP_MS 240000  // 4 real minutes inside a single Henrick visit...
// b810 (owner round-79 #2): "heart of the ocean trigger turns should be slightly more on the
// first few depths and slightly less on the later depths." The ramp is stated as its TWO ENDS
// now -- the requirement at the first counter the player ever stands at, and the requirement at
// the last one that can still tell the tale -- and heartStoryActionsNeeded interpolates between
// them. Stating both ends is also the b745/b747/b799 lesson applied to this curve: the old form
// (a slope off the deep figure, clamped by a separate floor, plus a flat term added after the
// clamps) had FOUR constants deciding a seven-row table, and no one of them said what the
// shallow end actually was.
//
//   layer:   2   3   4   5   6   7   8      (the depths a Henrick visit happens on)
//   b776:    8   9  12  14  17  19  22
//   b810:   10  11  13  15  16  18  20      (+2/+2/+1/+1 shallow, -1/-1/-2 deep)
//
// The deep end lands back on the owner's own tested figure from b749 ("~20 is correct for the
// deepest layers"), which b776's flat +2 had quietly pushed to 22.
#define HEART_STORY_ACTIONS_SHALLOW 10 // weighted counter actions owed at the FIRST visit (d2)...
#define HEART_STORY_ACTIONS_DEEP 20    // ...and at the deepest floor the tale can still fire on
#define HEART_STORY_SHALLOW_FLOOR 2    // the shallowest floor Henrick greets on (DungeonGenerator)
// b776 (owner round-70 #3): "actions for heart of the ocean trigger ramp too fast now -- what I
// meant with my previous 'add two' request was to NET ADD TWO TURNS to every layer's turn
// requirement, a flat additive, not an increase to scaling too."
//
// b770 read round-67's "increase the trigger by two turns per floor" as a per-depth TERM and
// multiplied it by the depth, which raised the SLOPE from 2.5 actions per floor to 4.5 and put the
// deepest visit at 36. The owner meant the constant term: +2 on every layer's requirement, slope
// unchanged. So it is added ONCE now, after b749's ramp and after both its clamps -- the clamp
// order matters, because clamping last would have swallowed the flat term on the shallow floors
// where the minimum binds and made "every layer" untrue exactly where the bar was already lowest.
//
//   layer:     2   3   4   5   6   7   8      (the depths a Henrick visit happens on)
//   b749:      6   7  10  12  15  17  20      (2.5/floor, floored at a separate minimum)
//   b770:      9  11  18  22  27  31  36      (4.5/floor -- the ramp the owner is calling too fast)
//   b776:      8   9  12  14  17  19  22      (b749 + 2 on every row, slope back to 2.5)
// (b810 retired HEART_STORY_ACTIONS_FLAT and _MIN with the shape above -- see the two ends.)
#define HEART_TALE_POLL_MS 200      // ...re-tested this often while that clock is still running
// b507 (owner round-39): a player who dawdled 20+ actions in the shop is mashing keys fast --
// hold the FIRST beat of Henrick's tale this long (real ms) before the keypress to continue is
// accepted, and drain any queued mashing, so the opening line can't be blown past unread.
#define HEART_TALE_FIRST_DELAY_MS 2000
// b629 (owner round-51 #8): the Heart's floor is a FLAT draw among the artifact-viable floors
// still ahead (>= ARTIFACT_MIN_DEPTH, < MAX_DEPTH, ungenerated) -- see pickHeartFloor, which
// commits the winner into Dungeon::heartFloor (serialized) when the tale lands; planFloorArtifact
// reads heartFloor. b586's fixed depth 8 is retired; HEART_STORY_FLOOR is kept only as the LATEST
// floor the tale still has somewhere to put the Heart, for the loiter gate's wording.
#define HEART_STORY_FLOOR 8
#define HEART_SHARD_TOTAL 10
#define HEART_SHARD_PER_ROOM 2
#define HEART_SHARD_FLASH_DENOM 5
#define HEART_SHARD_FLASH_MAX 4 // b482 (owner round-37): a given shard glints at most twice, ever;
                                 // b504 (owner round-38): raised 2 -> 4 (a few more chances to catch a glint)
// The Wicked Lasers(R) Torch is no longer a stat stick: anything in DIRECT line of sight
// burns every player turn, in three range tiers (Chebyshev tiles / damage per turn).
// b769 (owner round-67 #11: "decrease wicked lasers torch max passive damage to 5 and decrease
// each step accordingly"). The tiers were 8/5/2; the top one is the owner's number and the other
// two are scaled by the same 5/8, keeping the shape of the falloff rather than flattening it.
#define TORCH_BURN_FAR_DIST 10
#define TORCH_BURN_FAR_DMG 1
#define TORCH_BURN_MID_DIST 7
#define TORCH_BURN_MID_DMG 3
#define TORCH_BURN_NEAR_DIST 3
#define TORCH_BURN_NEAR_DMG 5
#define TORCH_GUARD_VISION 60      // the lidless eye sees clear across the floor (LoS-limited)
#define TORCH_GUARD_BURN_DMG 2     // heat its gaze does to whatever is standing in the lane
// b756 (owner round-65, "implement this" on the lidless eye): its stare was AMBIENT -- a flat
// TORCH_GUARD_BURN_DMG a turn to the player from anywhere on the floor with a sightline. There was
// no fight in it, only a tax you carried while you walked, and no way to play against it but to
// break line of sight. The gaze is a BEAM WITH A LANE now: it sweeps, the tiles it crosses stay
// SCORCHED for a few of the player's actions, and anything standing in them cooks -- the player and
// the eye's own rabble alike. That makes it the second thing in the game that AUTHORS THE FLOOR
// (the spikeweed being the first), gives the player a reason to bait the sweep across a pack, and
// finally gives the Wicked Lasers Torch a fight that teaches burning as ZONING instead of as chip.
#define EYE_LANE_MAX 64            // the longest lane the sweep can lay (sizes the Dungeon arrays)
#define EYE_LANE_LEN 12            // how far down its heading the gaze reaches
#define EYE_LANE_TURNS 3           // player actions the scorch keeps burning
#define EYE_SWEEP_STEP 1           // compass steps (of 8) the beam rotates per eye action
// b756 (the marble gargoyle): aloft it used to be a PAUSE -- melee-proof for three actions, so the
// optimal play was to walk away and wait, which is the worst thing a fight can teach. It CHOOSES A
// LANDING TILE now, marked a beat early (the mark is drawn, and Monster::guardAimR/C carries it).
// Landing on the player is a slam with knockback; landing beside them is free positioning for it.
// Still melee-proof up there, but never projectile-proof -- so the answer is "I packed something
// that reaches" plus footwork, rather than "I waited".
#define GARGOYLE_SLAM_DMG 14       // the slam's own damage, on top of the knockback
// b756 (the quicksilver wraith): "2x THE PLAYER'S SPEED, strikes twice per turn" was stat inflation
// that scaled off the player's own speed -- so BUILDING speed made the fight strictly worse, which
// is an anti-loadout. Its speed is fixed now and its threat is GEOMETRY: it commits to a lane, runs
// the whole length of it, and OVERSHOOTS past the player. It may only change heading once per dash,
// so corners, doorways and standing where its lane cannot bend are the counter.
#define WRAITH_DASH_LEN 5          // tiles it covers down its committed lane in one action
#define GUARD_VORPAL_MINIONS 2           // monsters the Jabberwock calls per blow it takes
// The eyes it calls out of the dark are REAL threats now (batch 47): the old 6..30 band
// filled artifact floors (5-9, where single-monster ceilings run 98-146) with tissue-paper
// escorts the player shredded incidentally. Mid-tier, not elite -- the Jabberwock itself
// stays the fight; its call just stops being free bounty.
#define GUARD_VORPAL_MINION_DANGER_MIN 18
#define GUARD_VORPAL_MINION_DANGER_MAX 60
// Batch 81 (owner): the bloated hoarder "never far from the dripping bag... things inside it
// are still moving" -- it spawns with a couple of weak escorts in its room. They arrive AFTER
// the floor's danger budget is spent, so they cost nothing against the cap or the minimum
// count (exactly as asked); they pay normal bounty (real fights, and they don't respawn).
#define GUARD_HOARDER_ESCORTS 2            // weak monsters that spill from the hoarder's bag
#define GUARD_HOARDER_ESCORT_DANGER_MAX 20 // ...picked from baddies at or below this danger (trash tier)
#define GUARD_CHUG_HEALS 2         // times the bloated hoarder can drink from its bag
#define GUARD_CHUG_HEAL_AMT 80     // HP each drink restores
#define GUARD_CHUG_HEAL_PCT 50     // it drinks once below this % of its spawn HP
#define GUARD_CHUG_EAT_PCT 25      // below this % it will eat an adjacent monster (heals its HP)
// Batch 111 (owner): every heal it takes -- a drink OR a meal -- feeds the thing. Letting
// the hoarder tend its bag now has a price beyond the restored HP bar.
#define GUARD_CHUG_HEAL_SPD 2      // speed gained per heal
#define GUARD_CHUG_HEAL_DMG 5      // damage base gained per heal
#define GUARD_KAPPALA_LIFESTEAL_PCT 10 // % of dealt damage the blood fiend drinks back
#define GUARD_KAPPALA_DMG_STEP 2   // damage base gained per blow it lands
#define GUARD_KAPPALA_SPD_STEP 1   // speed gained per blow it lands
// b757 (owner round-65, "implement this" on the elven deadeye): the flat 60% projectile dodge is
// RETIRED. b628 already established that flat projectile reads are the wrong tool (monsterCannotEvade
// was invented to close seven of them) and this was the last big one left -- a hard counter to the
// entire ranged loadout, on the guardian of a BOW. It does not dodge now, it PRE-AIMS: it marks a
// tile it has ranged (drawn, Monster::guardAimR/C), and a shot the player takes FROM that tile is
// answered instantly and accurately. Shoot from anywhere else and it lands normally. The counter is
// to MOVE between shots, which is a skill; the ranged build stays viable and simply has to work.
#define GUARD_INFINITY_ANSWER_PCT 150 // power of the answering shot from a pre-aimed tile
// b757 (the bloated hoarder): THE BAG IS A TARGET. It sits on its own tile beside the hoarder and
// can be struck; breaking it ends the drinking for good. And it keeps the bag on the FAR side of
// itself from the player, so reaching it means going around -- the owner's "something even more
// creative with him periodically hiding the bag behind him".
#define HOARDER_BAG_HP 40          // the bag's own hit points
// b757 (the blood fiend): what it steals POOLS ON THE FLOOR behind it. Standing in its own pool it
// re-drinks and KEEPS its stacks; dragged off the pool, the stacks decay. Its snowball becomes
// spatial and deniable, and it teaches where lifesteal comes from -- which is the Kappala's whole
// identity. Reuses the Kappala stain arrays: the fiend GUARDS the Kappala, so the player cannot own
// the artifact while the fiend still stands, and the two can never be laying stains at once.
#define FIEND_POOL_TURNS 12       // player actions a pool of stolen blood lingers
#define FIEND_DECAY_STEP 1        // damage/speed stacks shed per action spent off its own pool
#define GUARD_INFINITY_ARROW_DODGE_PCT 60 // (retired b757 -- kept only so the constant's history reads)
#define GUARD_INFINITY_RETREAT_PCT 50     // chance it backs away instead of holding, per action in sight
#define INFINITY_RETREAT_SHOT_PCT 50      // b238 (owner): the RETREATING SHOT -- a back-step still
                                          // looses, at this % of full force (min-range waived)
#define GUARD_CHAINMAIL_COPIES_MAX 2      // 1-2 flash copies per blow...
#define GUARD_CHAINMAIL_DUMMY_CAP 4       // ...but never more than this many standing at once
// Batch 261 (owner): every hit on the doppelganger -- or a popped copy, so the warp never
// tells you which body was real -- stacks GOLD_WARP_MIN..MAX of gold-warp (cap
// GOLD_WARP_CAP; PC::goldWarp, saved); one point bleeds off per player action spent not
// hitting it. While it holds, warp x GOLD_WARP_PCT_PER percent of drawn TERRAIN cells
// (cap GOLD_WARP_PCT_CAP) render as gilded LIES -- stable within a player turn, re-rolled
// as the clock moves, render-side only (the real map never changes). b267 (owner): the
// corruption is BIASED to the player's sight bubble -- odds x GOLD_WARP_NEAR_X inside
// visionDist (cap GOLD_WARP_NEAR_CAP), inverse-distance falloff beyond -- and each lie
// wears a real non-special catalog face (b269: goldWarpFaces in GameData, goldWarpLies
// in Render -- artifacts/boss/guardians are never counterfeited).
// b366 (owner): the corruption grew teeth -- while goldWarp holds, the ranged target
// picker refuses outright ("a shot in the dark": every shot free-aims), the shield's
// 't' lock-on refuses the same way, 'L' GLITCHES (latches onto a random lit object and
// reads gibberish), and the lies may cover the doppelganger and its copies themselves.
// b368 (owner): the sight bubble the bias reads EXCLUDES the chainmail's own gilded
// glow (goldWarpVision) -- wearing the prize must not deepen its guardian's curse.
#define GOLD_WARP_MIN 2
#define GOLD_WARP_MAX 3
#define GOLD_WARP_CAP 12
#define GOLD_WARP_PCT_PER 3
#define GOLD_WARP_PCT_CAP 30
#define GOLD_WARP_NEAR_X 2         // b267: lie-odds multiplier inside the vision radius
#define GOLD_WARP_NEAR_CAP 60      // b267: in-bubble odds ceiling (the bubble swims hardest)
// b683 (owner round-56 #10): the corruption eats the FLASH itself -- the one tell that has always
// been honest. Every guardian pulses red/white, so the lineup could be found by its pulse no
// matter how thoroughly the map lied. Per corruption stack the whole lineup (the real body and
// its copies together, or the tell would just invert) has GOLD_WARP_FLASH_OFF_PCT to go dark and
// draw as ordinary bodies: 1 - 0.7^stacks, so a fresh 2-stack warp is ~51% and a maxed 12-stack
// one is all but certain. Rolled ONCE per player turn (the same clock the lies swim on), never
// per frame -- a suppression that re-rolled every repaint would strobe and tell you even more.
// And the lies learn to pulse: GOLD_WARP_LIE_FLASH_PCT of them flash exactly like a guardian, so
// a pulse in the corner of the eye no longer means a body is standing there at all.
#define GOLD_WARP_FLASH_OFF_PCT 30
#define GOLD_WARP_LIE_FLASH_PCT 8
// b754 (owner round-65, the chainmail's "slight"): "give the lies a TELL that costs attention
// rather than information -- they flicker on a fixed cadence, so a player who stops and watches a
// suspicious cell can resolve it. A tax you can pay with care beats a tax you can only eat, and
// the careless player's experience does not change at all."
// So every lying cell drops its mask for exactly ONE repaint in GOLD_WARP_TELL_EVERY. The phase is
// PER CELL, hashed off (row, col) alone -- stable for the whole run and different for every tile --
// which is the entire design: a global honest beat would let a player read the WHOLE floor by
// blinking at the right moment, whereas a staggered one means resolving a cell costs you standing
// there watching that cell. Truth is available, one tile at a time, for the price of attention.
#define GOLD_WARP_TELL_EVERY 8
// Batch 86 (owner: "gargoyle is a pushover -- increase air time and projectile evasion while in
// the air, make it a faster archetype"). The flight cycle is now ASYMMETRIC: it grounds for
// GUARD_CLOAK_GROUND actions (the melee window) then labors aloft for the longer GUARD_CLOAK_AIR,
// out of melee's reach the whole time. Aloft it is also a hard mark for arrows.
#define GUARD_CLOAK_GROUND 3       // gargoyle: actions on the ground before it heaves aloft
#define GUARD_CLOAK_AIR 5          // gargoyle: actions spent aloft (3 -> 5: a longer no-melee window)
#define GARGOYLE_AIR_ARROW_DODGE_PCT 60 // flat dodge vs PROJECTILES while airborne (replaces the roll)
#define GUARD_AMBUSH_BONUS_PCT 100 // mimic sneakstrike bonus -- and the player's readied counter
#define MASK_FLEE_TURNS 4          // batch 152 (owner: flee four turns; was 5): bloodied past half,
                                   // the mimic RUNS for this many of its actions, trying to break
                                   // line of sight and lie back down as bait; still seen after that,
                                   // it turns and fights to the end (once per life)
#define MASK_FLEE_SPEED_PCT 150    // ...and the run is desperate: its actions come this % as fast
// b404 (owner: "while fleeing, master kohga has +50% projectile evasion"): a bolting mimic
// ducks and weaves, so it can't just be plinked down with a bow as it breaks for cover. Flat
// bonus added to its dodge vs PROJECTILES ONLY while fearTurns > 0 (still under the global
// MONSTER_EVASION_CAP_PCT ceiling, so it never becomes untouchable; melee is unchanged).
#define MIMIC_FLEE_RANGED_DODGE 50
// Mike Tyson's Gloves (GLOVES artifact) + their guardian: a landed blow has
// GLOVE_KNOCKBACK_PCT% chance to knock the victim back GLOVE_KNOCKBACK_MIN..MAX tiles;
// slamming into a wall stuns, open-floor hits slow. Batch 100 (owner): the b94 anti-kite
// "must be hit back first" gate is REVERTED -- the coin-flip is the new anti-juggle (an
// unlucky streak can still punch-juggle, but never reliably), and the flight is longer.
// (The kangaroo guardian's mirror still throws its old 1..GLOVE_KNOCKBACK_MIN+... range
// via its own call; only the player's launch rolls the chance.)
// Batch 290 (owner): chance up 50 -> 75, throw shortened 2..5 -> 2..4, and the WALL-SLAM
// stun is now 2 + the number of knockback tiles the wall ATE (want - tiles actually
// traveled). A foe launched with real distance into a wall stays down longest; one caught
// mid-room slams lighter. b349 (owner): a foe already FLUSH against the wall along the
// punch line is AGAINST THE ROPES -- every landed punch on it adds GLOVE_ROPES_BONUS_PCT%
// of the blow as bonus damage (announced in red; b303's no-corner-stunlock rule holds, the
// wall pays in blood now, not stun) -- and the launch itself is ANIMATED tile by tile.
// b363 (owner): launches land a little less often (75 -> 66) -- and the gloves learn
// SHADOW FOOTWORK: with a foe in sight, a step that neither gains nor gives ground
// against the nearest one (circling, the way boxers orbit each other) moves at 1.5x
// pace. Deliberately SECRET, the Double-Step's plumbing rule: no message, no sidebar
// line, no number anywhere -- it lives entirely in the player re-enqueue's pricing.
#define GLOVE_KNOCKBACK_PCT 66
#define GLOVE_KNOCKBACK_MIN 2
#define GLOVE_KNOCKBACK_MAX 4
#define GLOVE_ROPES_BONUS_PCT 50 // b349: bonus % of the landed blow vs a wall-braced foe
#define GLOVE_KNOCK_ANIM_MS 40   // b349: per-tile dwell as the launched body skids
// b753 (owner round-65): the owner's own spec for the gloves, verbatim -- "knocked into a WALL =
// winded (lose an action); knocked into a MONSTER = you are BOTH tangled, both lose 1-2." The wall
// half already shipped (b290's slam stun, gated by b303 on at least one tile of real flight so a
// wall-flush foe can never be corner-stunlocked). The BODY half did not: a launch that hit another
// monster simply stopped, and a room full of bodies quietly disarmed the artifact's whole verb.
// Now both go down in the heap. Applied symmetrically to the boxing kangaroo's mirror -- the fight
// should teach the item, and the guardian's launch stopping dead on a body taught nothing.
#define GLOVE_TANGLE_MIN 1       // ...actions BOTH bodies lose in the pile-up
#define GLOVE_TANGLE_MAX 2
#define KANGAROO_KNOCKBACK_MAX 2 // the guardian's mirror keeps the old 1-2 tile hurl
#define KNOCKBACK_SLIGHT_MAX 2   // b573 (#25): a bruiser's slight shove nudges the player at most this far (no daze)
#define GLOVE_STUN_TURNS 2       // the KANGAROO guardian's slam on the PLAYER (knockbackPlayer)
#define GLOVE_WALL_STUN_BASE 2   // b290: the gloves' wall-slam stun = this + tiles the wall ate
#define GLOVE_SLOW_TURNS 2
#define GLOVE_ROPES_BONUS_PCT 50 // batch 65 (owner: wall-corner stunlock was unbeatable): a
                                 // foe punched while ALREADY against the wall takes this % of
                                 // the blow as bonus damage instead of any stun ("against the
                                 // ropes"); the stun now needs >=1 tile of real flight

// Two-handed weapon identities (each two-hander carries one small special effect, so
// giving up the off-hand slot buys more than raw dice -- see itemSweeps/itemGuardCrusher/
// itemStaggers in Items.cpp -- b621: it means the half-pace STAGGER now; the halberd carries
// the pierce ATTR in the data file):
#define SWEEP_DMG_PCT 70     // b598 (owner round-47 #6): the greatsword's swing hits every NON-PRIMARY target at this % damage (the bump follow-through's flankers AND the explicit 's' sweep's side tiles)
// b371 (owner picked "guard-crusher identity + damage" for the struggling two-handers):
// the CLASS rule -- a full-weight two-handed melee swing cuts the target's dodge to this
// % at the dodge roll (monsters carry no DEF; dodge IS their guard). Generalizes the
// obsidian greatsword's old personal true edge; artifacts (the Daisho) are exempt.
#define TWOHAND_DODGE_CUT_PCT 50
// ---- batch 373: the catalog fill-out (owner: 3-4 of each prize type, new MODES per
// class, cloak variety). Every mechanic below reuses an existing system at one site. ----
#define STORMBOW_ARC_DMG 8       // stormcaller longbow: a landed shot ARCS to one foe near the
                                 // mark. b419: the arc reaches STORMBOW_ARC_REACH tiles out and
                                 // carries max(this, half the shot) -- the flat 8 next to a
                                 // radius-1 search never visibly fired (owner round-32).
#define STORMBOW_ARC_REACH 2     // how far each hop of the charge leaps (chebyshev)
// b794 (owner round-76): a real CHAIN -- the charge takes up to this many hops, each leaping
// off the LAST body struck (nearest eligible in reach; no body twice; a corpse still earths
// the jump onward). Every hop carries the same max(STORMBOW_ARC_DMG, half the shot).
#define STORMBOW_CHAIN_MAX 3
// b631 (owner round-51 #1: the bastion plate "needs a fundamental rework -- too similar to
// 'massive defense' of warden's bulwark" -- b643 renamed that one "armor with Drake's
// likeness"). It was 21 base DEF + 12 while braced = 33, which
// out-tanked the warden's 31 and said the same thing the warden says. The stacked number is
// gone: the plate is a modest cuirass whose PLANTED stance HOLDS A LINE instead. A foe already
// in contact with a planted wearer cannot step out of contact -- it may swing, it may slide to
// another tile beside you, but it cannot break away, walk past you down a corridor, or run.
// (The brace keeps a small DEF settle so planting still reads as plate; the LINE is the item.)
#define BASTION_BRACE_DEF 6      // bastion plate: extra DEF while the last action wasn't a step
#define FIRSTBLOOD_PCT 40        // first-blood barbute: bonus dmg % on a foe still at full spawn
                                 // HP. b421 (owner: "buff the mechanic a lot"): 25 -> 40, and the
                                 // opener is a GUARANTEED crit (~2.1x total) -- one such blow per
                                 // untouched foe, every foe on the floor.
#define FALCON_CRIT_DAM_PCT 25   // b538 (owner round-42): the burgonet also adds +10% crit DAMAGE
                                 // (on top of the base 1.5x / Kappala 2.5x) and STAGGERS on crit (half pace, STAGGER_TURNS).
#define FALCON_CRIT_PCT 25       // falcon-eyed burgonet: flat crit chance, melee and ranged alike.
                                 // b421 (owner: "10% is nothing next to the assassin's hood --
                                 // needs serious buff"): 10 -> 25 (~+12.5% damage on both arms).
// b546 (owner round-43): ruthless gauntlets REPLACE grips of the second hand.
// b777 (owner round-71 #4) RE-CUT THEM. The old rule was a +1 along the LINE OF ATTACK, for every
// weapon -- geometry the player had to arrange bodies into, and (the owner's word) "simple". The
// gauntlets follow BODIES now: a blow that lands on a foe in arm's reach carries on into whatever
// else is standing next to THAT foe, whichever side it is on (ruthlessChainFrom). The line-of-
// attack extra survives in exactly one place, because the owner asked for it to: a weapon that
// ALREADY pierces (the halberd, the barbed war pike) still runs its lane one cell deeper. Both
// kinds of follow-through land at this % power.
#define RUTHLESS_PIERCE_PCT 50   // ruthless gauntlets: a follow-through lands at half a blow's power
// b777: how many chained cells one action can light. Eight neighbours per origin and a sweep can
// have five origins, but the ledger dedups every body, so the real ceiling is bodies-on-the-floor;
// this only bounds the FLASH's cell list.
#define RUTHLESS_CHAIN_MAX 24
#define RUTHLESS_CHAIN_FLASH_MS 110 // the chain's own beat, shorter than a sweep's 120
// b474 (owner round-36): prospector's gloves are no longer an economy item -- three
// money-boosters (this, the headhunter's helm, the bounty-board signet) was one too many,
// and the +gold mechanic was "too weak for just their mechanic". Fundamentally changed off
// the economy axis into a TWO-HANDED GRIP glove: work-hardened hands that "know where the
// seam runs" wield the big tools with ease, so a two-handed weapon (itemTwoHanded) swings
// +this attack-speed while they're worn. Nothing else eased the 2H tempo toll -- it enables
// the heavy-weapon archetype (greatsword/battleaxe/maul + the b371 guard-crusher) as a
// fast-swinging option, not just a slow one. Conditional, so it earns a bigger number than
// the striding boots' flat +3. Only applies to a real two-hander (artifact 2H included).
#define PROSPECTOR_2H_ATKSPD 4
#define CRIMSON_NOTICE_BONUS 3   // crimson war-cloak: monsters notice you this many tiles farther out
#define CRIMSON_AWARE_DMG_PCT 10 // ...and your blows land this % harder PER aggro'd foe past the first
#define CRIMSON_MIN_FOES 2       // b562 (#23): the war-cry's damage bonus starts at this many aggro'd foes
#define CRIMSON_AWARE_CAP_PCT 50 // b562 (#23): ...and grows CRIMSON_AWARE_DMG_PCT/extra foe up to this cap
#define OILSKIN_VENOM_DIV 2      // oilskin mantle: venom soaks in at 1/this the usual turns
#define DRAPE_SLIP_PCT 25        // arrow-catcher's drape: % of incoming projectiles that slip past
#define BURR_SNAG_DMG_PCT 50     // brigandine of burrs (b380: the b376 one-counter rider grew
                                 // into a STATE): a foe that whiffs on the wearer hangs SNAGGED
                                 // on the weave -- every player attack tears this % harder until
                                 // it lands a blow and rips free (Monster::burrSnagged)
// (skirmisher's greaves: the promised step runs at the strafe's own x1.5 pace -- cost * 2 / 3
// in the pricing block, no separate constant.)
// b794 (owner round-76): reworked AGAIN -- b570's shot-then-run burst inverted into RUN-then-
// shoot. HARRIER_SPOOL_STEPS consecutive steps with the bow in hand spool the draw for
// +HARRIER_SPOOL_ATKSPD ranged attack speed; ANY non-step action (the loosed shot included)
// lets the spool out. The harrier hunts on the wing: momentum buys the quick shot, standing
// still buys nothing. (b570's history below, kept for the trail:)
#define HARRIER_SPOOL_STEPS 2
#define HARRIER_SPOOL_ATKSPD 4
// (b570's HARRIER_MOVE_TURNS -- the shot-then-run MOVE burst -- retired by b794 above.)
// ---- batch 374: the two verb off-hands (the class had one prize and two modes) ----
// The retiarius's net ('s') -- history: a range-cast single tangle (b374), then a Chebyshev-1
// SPREAD over a whole knot (b517). b566 (owner round-45 #34) reforges it into a THROWN, one-use
// tangle: a ranged pick roots the mark and ONE adjacent foe (two at most), it leaves the hand
// and lands on the ground to be retrieved, and a rooted foe can still swing (an archer can't).
#define NET_RANGE 4            // b566 (#34): the ranged cast reaches this far (Chebyshev)
// b566 (owner round-45 #34): the net is a THROWN, one-use tangle now -- it roots the mark (and
// ONE foe pressed against it) for NET_ROOT_MIN..NET_ROOT_MAX of the PLAYER's actions (both freed
// together), then leaves the hand and lies on the ground where it landed. A rooted foe can't
// step but may still swing if adjacent -- an ARCHER can't act at all. (The old cord-cooldown is gone.)
#define NET_ROOT_MIN 4
#define NET_ROOT_MAX 6
// b383 (owner round-25: "depths 3-5 are the most boring and flat... almost all items
// added were in the power class above it"): the MID BAND's own toys. The signet pays a
// premium on every kill bounty (the mid economy ring); the chime and the pick carry
// their rules at their own seams (MonsterAI notice / the movement dig).
// b389 (owner round-26: "signet gives too much gold... ring slots are not usually taken
// by stat items until late game so right now it's a free, large gold boost"). The per-kill
// bounty is already hard-capped (GOLD_KILL_EFFORT_CAP -> <=~30), so the premium was never
// large PER KILL -- the "too much" is the always-on cut at zero ring-cost, all run long. The
// two effective levers are RATE and RARITY: the premium is halved here (a fifth -> a tenth
// again), and the ring is made a good deal rarer in the catalog (RRTY 16 -> 8), so it is a
// lucky find rather than a default freebie. (A per-kill "cap to the layer" would be a no-op
// under the existing bounty ceiling; a per-FLOOR budget was judged not worth a new PC field.)
#define BOUNTY_SIGNET_PCT 10   // signet of the bounty board: kill gold premium
// b565 (owner round-45 #11): the SPELUNKER'S TRIO -- prospector's gloves + signet of the
// bounty board + headhunter's helm worn together -- pays this % more on ALL gold income.
#define SPELUNKER_INCOME_PCT 50
// Batch 321 (owner): the Vorpal Blade is reforged as THE SOULSWORD (Magik's blade). Its cut
// no longer leaves b83's permanent internal injury; instead every hit SOUL-BLEEDS the victim:
// a DoT of DOT_PER_STACK x stacks (stacks grow with consecutive hits, max MAX_STACKS, so the
// tick caps at 30) at the start of each of its actions for TURNS actions (refreshed by every
// hit), while its HIGHEST stat (speed vs mean damage, judged pre-bleed) is sapped by
// WEAKEN_BASE + WEAKEN_STACK x (stacks-1) percent (25/35/45). When the bleed clots the sapped
// stat is restored from the stored pre-bleed values.
#define SOUL_BLEED_DOT_PER_STACK 10
#define SOUL_BLEED_DOT_CAP 30
#define SOUL_BLEED_MAX_STACKS 3
#define SOUL_BLEED_TURNS 4
#define SOUL_BLEED_WEAKEN_BASE_PCT 25
#define SOUL_BLEED_WEAKEN_STACK_PCT 10
// b431 (owner round-33): the cleaving wave hits hardest in the wielder's hand -- its raw edge
// falls off SOUL_FALLOFF_PCT% per tile past the adjacent ring (the 3x3 reaches two tiles, so a
// far-ring foe takes 75% of the blow). The SOUL BLEED and stat sap DO NOT fall off (they gate on
// dmg>0, not magnitude), so a foe cut at range still bleeds and saps full -- the owner's goal of
// a strong blade "focused on its secondary bleed and soul-sap." The base edge is trimmed to match
// (GameData: 50+2d10 ~61 -> 38+2d8 ~47), leaning the weapon's output onto the DoT.
#define SOUL_FALLOFF_PCT 25
// b432 (owner round-33): which stat a soul cut sapped, so the per-foe rend line names it.
#define SOUL_SAP_QUICKNESS 1
#define SOUL_SAP_STRENGTH  2
// The Soulsword's limbo ether amplifies the player's MAGICAL gear: everything worn in the
// amulet slot or any ring slot counts this % extra (x1.25) while the blade is in hand. The
// sidebar shows "SOULSWORD'S MAGIC" and paints the amplified stats orange -- never the number.
#define SOUL_MAGIC_AMP_PCT 25
#define AMULET_SLOT 8 // the amulet/pendant equipment slot (named for the magic-slot rule)
// Low-health alarm: crossing below this % of max HP flashes the sidebar HP readout red
// for LOW_HP_FLASH_MS and plays the low-HP tone (once per crossing, re-armed on recovery).
#define LOW_HP_WARN_HP 15   // absolute HP threshold: warn when HP drops below this
#define LOW_HP_REARM_HP 20  // recovery to this or above re-arms the one-shot warning
#define LOW_HP_FLASH_MS 1600

// REFLEX monsters (shadow assassin, razorfiend -- the glass-cannon ambushers) read
// projectiles in flight: a flat REFLEX_ARROW_DODGE_PCT% roll replaces their normal dodge
// against the player's shots, so sniping them from safety is no longer free money (melee
// against them stays ordinary -- they fold fast up close, as designed). They also open
// with a lunge: the first time one has the player dead to rights (aware, in sight, within
// REFLEX_LUNGE_RANGE tiles), it crosses the gap in one blur and lands beside them.
#define REFLEX_ARROW_DODGE_PCT 45
#define REFLEX_LUNGE_RANGE 5
// b287 (owner: assassins "jump on the player and deal ~15-18 immediately -- not
// sustainable" under healing scarcity): the blur costs the blow its full weight.
// The owed dash OPENER (guardState bit 1's window) lands at this % of the rolled
// damage; every planted blow after it hits full. The daisho's auto-parry still
// turns the opener aside entirely.
#define REFLEX_OPENER_DMG_PCT 60

// Deep-bestiary mechanics (batch 33) -- traits that give trash a rule instead of a statline:
// SPECTRAL blows are half-real: only SPECTRAL_DEF_PCT% of the player's defense counts against
// them (armor can't fully stop what isn't fully physical). This is the depth answer to DEF
// stacking flattening every hit to ~3-5 -- the spectral undead punch through.
#define SPECTRAL_DEF_PCT 60
// CORROSIVE hits eat armor: each landed blow adds CORRODE_SHRED_PER_HIT to PC::armorShred
// (capped), a flat defense loss that recovers 1 point per player action. Quiet by design --
// the sidebar ARMOR RENT line carries the signal (one message on the first bite).
#define CORRODE_SHRED_PER_HIT 3
#define CORRODE_SHRED_CAP 15
// VOLATILE monsters burst on death: VOLATILE_BURST_PCT% of a natural damage roll sprayed at
// an adjacent player (normal mitigation; never the killing blow -- 1 HP floor, like the
// ronin's riposte). Kill them at range or step back before the last blow.
#define VOLATILE_BURST_PCT 60
// PACK monsters fight in numbers: +PACK_TACTICS_PCT% damage while another aware packmate of
// the same species is also adjacent to the player, and floor generation repeats a pack
// template with PACK_SPAWN_REPEAT_PCT% odds so the numbers actually spawn together.
#define PACK_TACTICS_PCT 40
#define PACK_SPAWN_REPEAT_PCT 45
// PACK WARINESS: packs refuse to feed a door camp. The logged winning runs' single most
// common action was "wait" -- stand in a doorway, let the rats file in one at a time, collect
// bounty. A PACK monster with living packmates will NOT take the step that puts it alone in
// melee with a player whose position is cramped (fewer than PACK_WARY_OPEN_MIN open tiles
// around the player); it circles at range until the player comes out where the pack can
// flank. First blood on a packmate ends the standoff: the whole pack charges as one.
#define PACK_WARY_OPEN_MIN 5 // player-adjacent open tiles below this = a camp, not a fight

// --- floor themes: ~THEME_FLOOR_PCT% of freshly generated floors roll a modifier that
// re-skews generation (announced on arrival; a re-rolled floor re-rolls its theme too):
//   INFESTED  pack-heavy: more bodies, pack templates strongly favored        (depth 2+)
//   GOLDVEIN  the rock glitters: triple gold piles                            (depth 2+)
//   ARMORY    an old armory: fewer, prouder keepers -- richer, more gear      (depth 3+)
//   HAUNTED   the cold goes through armor: spectral templates favored         (depth 6+)
#define THEME_FLOOR_PCT 35
#define THEME_NONE     0
#define THEME_INFESTED 1
#define THEME_GOLDVEIN 2
#define THEME_ARMORY   3
#define THEME_HAUNTED  4
#define THEME_INFESTED_MIN_DEPTH 2
#define THEME_GOLDVEIN_MIN_DEPTH 2
#define THEME_ARMORY_MIN_DEPTH   3
#define THEME_HAUNTED_MIN_DEPTH  6 // needs the spectral bench (wraiths/shades unlock at 5-7)
#define THEME_INFESTED_REPEAT_PCT 75 // pack template repeat odds on an infested floor (vs 45)
#define THEME_INFESTED_BIAS_PCT   45 // % of non-PACK candidates rerolled on an infested floor
// PACK monsters (swarms) may consume at most this % of a floor's danger budget: past it, pack
// candidates AND their spawn-repeat pull are skipped so the remaining budget fills with solitary
// variety. Playtest logs showed INFESTED floors landing 100%+ of danger on 2-3 pack species
// (e.g. 15 monsters / 2 species) -- this reserves ~half the floor for everything else.
#define PACK_DANGER_BUDGET_PCT   50
// b795 (owner round-76): a pack REPRESENTS this many of its own bodies on the floor's MAIN
// danger budget -- members past this ride free (a pack fights as one thing; billing a dozen
// rats at full freight made the gimmick most of the level). packDanger still bills every
// body, so PACK_DANGER_BUDGET_PCT bounds the swarm's SIZE exactly as before -- this only
// hands the budget the extra members used to eat back to solitary variety.
#define PACK_BUDGET_BODIES 3
// b795 (owner round-76): % of an erratic tunneler's random steps that aim at the map's center
// instead -- keeps the drunk digger crossing ground the run uses rather than gnawing border
// rock forever. Slight on purpose (most steps stay drunk).
#define ERRATIC_CENTER_PULL_PCT 30
#define THEME_HAUNTED_BIAS_PCT    55 // % of non-SPECTRAL candidates rerolled on a haunted floor
#define THEME_ARMORY_DANGER_PCT   75 // monster budget multiplier on an armory floor
#define THEME_ARMORY_POWER_PCT   135 // gear power budget multiplier on an armory floor
#define THEME_GOLDVEIN_PILES_MULT  3 // gold pile count multiplier on a gold-vein floor

// (b778, owner round-72 #1: the HUNTED head is REMOVED -- b385's d3-5 wanted-bill event, its
// crowned rabble body, its carried bounty and every constant that fed them. The whole event is
// gone rather than disabled: nothing reads HUNTED_* any more, and Dungeon::huntedMsg /
// guardDropHunted went with it. Neither field was ever serialized, so no save format moved --
// but the d3-5 gear count DOES fall, because 35% of those floors used to place one extra
// in-window find on the bounty's corpse. See the batch-778 CHANGELOG entry for the measured drop.)

// --- restless spirits (batch 42, re-anchored batch 45) -----------------------------
// Linger on a CLEARED floor long enough and the monsters you killed there rise again as
// SHADES: gray, telepathic, intelligent, half damage, worth NO gold.
// The clock is anchored to the CLEAR event, not floor entry -- shades never rise while
// real monsters still live (so a dark early floor no longer stirs shades mid-fight), and
// the grace is measured in actions SINCE clearing (so it no longer inflates on deep floors
// where a strong light clears fast -- the bug the player hit: too-early early, too-late
// late, driven by how many actions clearing took, which scales with vision). The grace is
// the room-center tour length (a greedy NN walk over room centers, in actions) x
// SHADE_TRAVEL_MULT, clamped to [MIN, MAX] so a huge floor can't become a safe HP farm
// (ring of vigor) and a tiny one still gives room to loot. Past it, one shade rises every
// RESTLESS_SHADE_EVERY actions, out of sight, indefinitely. Guardians/boss never rise.
#define SHADE_TRAVEL_MULT 1     // post-clear grace = (room-center tour length in actions) * this
#define RESTLESS_ACTION_MIN 40  // ...never fewer actions than this (tiny/one-room floors)
#define RESTLESS_ACTION_MAX 60  // ...and never more (batch 65, owner: 150 let deep cleared
                                // floors sit shade-free through 100+ held wait inputs --
                                // the dead should stir while the looting is still nervous)
#define RESTLESS_SHADE_EVERY 5  // past the threshold, one shade rises per this many actions
#define SHADE_DMG_DIV 2         // shade damage = its living self's / this
// b803 (owner round-77 #4: "shades should come immediately after a clear of an ascent level,
// and twice as fast"). The descent's grace is a LOOTING window -- a tour of the room centres,
// because there is gear, gold and an enchanting table to gather before the dead stir. A climb
// layer holds none of that (b780: no loot, no gold, no Henrick), so the grace has nothing to
// buy: the way up opens the instant the layer clears and the dead come with it. Derived from
// the descent's cadence rather than typed, so the two never drift.
#define ASC_SHADE_GRACE 1                                 // post-clear actions before the climb stirs
#define ASC_SHADE_EVERY (RESTLESS_SHADE_EVERY / 2 > 0 ? RESTLESS_SHADE_EVERY / 2 : 1)

// b815 (owner round-79 #5, the owner's own prescription: "solve the ring of vigor problem by
// spawning shades when the player loiters in one area for too long"). b812 answered the same
// report with a per-floor cap on the ring itself and is REVERTED -- capping the item treats one
// symptom of a general disease, which is that STANDING STILL IS FREE. The restless shades
// already exist to make lingering expensive; they were simply keyed to the wrong thing (the
// floor's CLEAR), so a player camping mid-floor -- behind Majora's Mask, in a corridor, anywhere
// the waiting is safe -- was never touched by them. Key them to the LOITERING instead and every
// wait-spam heal in the game is answered at once, the vigor ring included.
// The watch is an ANCHOR and a COUNT: stay within LOITER_RADIUS of where you settled for
// LOITER_ACTIONS actions and the dead start rising on the usual cadence; walk out of that circle
// and they quiet. A few steps is all it costs -- which is the point. Moving on is the answer.
#define LOITER_RADIUS 5      // Chebyshev tiles from the anchor that still count as "here"
#define LOITER_ACTIONS 40    // actions inside that circle before the dead stir (RESTLESS_ACTION_MIN)

// --- floor re-roll (branch floor_reroll) ------------------------------------------
// b620 (owner round-50 #4): EVERY stair now opens onto a newly generated floor -- the away
// gate no longer decides WHETHER a floor re-rolls (it always does; content stays bounded by
// the per-floor worth/loot ledgers, see MapComponents.hpp). What it still decides: a re-entry
// inside this many player actions counts as a BOUNCE, and a bounced floor rolls no ARTIFACT
// (the paired up/down stair pair is a two-action loop -- otherwise it is an artifact fishing rod).
#define FLOOR_REROLL_MIN_AWAY 20

// --- THE ASCENT (branch crown_ascent_v2) ------------------------------------------
// There is no Dungeon Lord on this branch. Clearing depth 9 opens a way DOWN into the
// THRESHOLD -- a single hand-carved antechamber holding a trapped climber's last message --
// and behind its wall the ASCENT begins: the same nine layers climbed back out, regenerated
// as the labyrinth's own fury. Ascent layers place no items, no gold, and pay no bounty;
// each holds one guardian the player has not yet faced (it carries NOTHING) and monsters
// from an ascent-only catalog (entities/AscentData.cpp). A layer has no stairs at all until
// every real monster on it is dead; then one '<' opens in a wall the player can see.
// Difficulty keys off the ARTIFACTS the player holds, not the layer number -- the climb
// changes composition, not math. Clearing layer 1 collapses the dungeon (world/Ascent.hpp).
#define ASCENT_NONE 0             // Dungeon::ascentPhase: the ordinary descent
#define ASCENT_THRESHOLD 1        // ...inside the threshold antechamber below depth 9
#define ASCENT_CLIMB 2            // ...climbing; player->depth counts 9 down to 1
#define THRESH_ROOM_H 5           // the antechamber's floor: 5 rows...
#define THRESH_ROOM_W 20          // ...by 20 columns (the message spans the east wall)
#define ASCENT_MSG_TILE '"'       // Cell::type of an inscribed wall tile (not walkable)
#define ASCENT_HEAL_PCT 50        // per layer: chance one healing dish lies on the floor...
#define ASCENT_HEAL_SOUP_PCT 75   // ...75% chicken noodle soup
#define ASCENT_HEAL_STEAK_PCT 20  // ...20% porterhouse steak (remainder: filet mignon pho)
#define ASCENT_GUARD_EFF_DEPTH 7  // every ascent guardian spawns tuned as a depth-7 fight;
                                  // the b469 artifact-menace scaling does the per-player work
// b797 (owner round-76: "ascent is too easy with no artifacts"): the FLOOR of the climb
// rises -- two more bodies and a fifth more danger before any artifact scaling. The
// per-artifact slopes are untouched: a loaded build still faces proportionally more.
#define ASCENT_BODIES_BASE 11     // rabble minimum per layer before artifact scaling...
// b813 (owner round-79 #6): 2 -> 0. The artifact ramp used to buy HEADCOUNT as well as budget,
// so a loaded run met a BIGGER SWARM -- more of the same cheap bodies, which is barely harder
// (you still fight them one at a time in a doorway) and is exactly why the owner read artifact
// count as not affecting difficulty. The minimum is flat now; every extra point of budget an
// artifact buys is spent on WHAT comes, not HOW MANY.
#define ASCENT_BODIES_PER_ART 0   // ...+this many per artifact held (the ramp is composition now)
// b813: 205 -> 240 and 12% -> 28%. With the headcount ramp gone (above), the whole artifact
// ramp is this line, and it has to carry what two lines used to. Held against the measured
// 0-artifact climb the base is deliberately a wash -- b797 already raised that floor at the
// owner's request and they signed off on it -- while a 1-artifact climb, which is the common
// case (b805 measures 1.22 artifacts a run), gains about a sixth, and a 4-artifact climb now
// carries better than twice a bare one. THIS IS THE DIAL for "the ascent is too easy": the
// per-artifact percentage first, the base only if a no-artifact climb is the thing that reads
// soft. Neither is the body count -- adding bodies is what made it a swarm.
#define ASCENT_DANGER_BASE 240    // danger cap = minimum bodies * this (per-body budget)...
#define ASCENT_DANGER_PER_ART_PCT 28 // ...cap grows this % per artifact held
#define ASCENT_HP_PCT_PER_ART 12  // rabble HP grows this % per artifact held (flat across layers)
#define ASCENT_DMG_PCT_PER_ART 7  // ...and damage this % (base bump = natural mean * pct)
// b813 (owner round-79 #6) -- THE CEILING WAS BARRING EIGHT OF THE TWENTY-ONE SPECIES.
// ASCENT_MONSTER_CEIL was a FLAT 260, and measured against the shipped bestiary that excluded
// the Wallwright (274), the Grudgestone Maw (899), the Anathema (597, reaching layer 1 only
// through its forced spawn) and every one of the five descent elites b797 was written to add:
// Amazon Lich Queen 389, Durin's Bane 442, Titan 527, C++ Program 420, Bruce Willis 332. Zero
// copies of any of them in 108 measured layers. The climb could draw only from the thirteen
// cheap species, which is precisely the owner's report: "9 layers of swarm backwards".
// Third time this exact shape has bitten (b745's shop window, b747's retirement gate, b799's
// danger ceiling): A BOUND STATED AS AN ABSOLUTE, AGAINST A TABLE THAT MOVED UNDER IT.
// b818 (owner round-80 #1): "the ascent should have NO single-body danger limit -- it's meant
// to have all the hardest monsters." b813 rewrote the ceiling as a SHARE of the layer's cap
// (35%) rather than deleting it, which is a smaller version of the same mistake: a per-body
// bound with no job left to do. Nothing needed it -- the capstone is held off the early layers
// by its INTRO BAND, and the layer's TOTAL budget (totalDanger + dz > cap) already decides what
// fits. All the share did was quietly re-bar the top of the bestiary at low artifact counts:
// at 0 artifacts the share ceiling stood at ~1008, so the Grudgestone Maw (899) squeaked
// through while a 2-artifact layer's ~1600 let everything in -- i.e. the exclusion list came
// BACK at exactly the counts the owner plays most. The ceiling is gone whole. A single body may
// now hold the entire layer's budget if the draw hands one over; that is the climb the ask
// describes.
// The matching LOWER end stays, and is now the only end (b745's lesson: a window needs both --
// but this window's upper end is the layer budget itself).
// Artifacts must change WHO CLIMBS AFTER YOU, not merely how much HP the same swarm carries --
// the owner's read was "it seems easy no matter how many artifacts you have", and a +12%/+7%
// stat ramp on an unchanged roster is exactly what that feels like. A body scoring under the
// per-body budget is now REROLLED with a chance that rises per artifact held: the cheap species
// keep their place in the roster (they carry mechanics the climb needs -- the leech's dark, the
// howler's cry), they simply stop being most of it. Nothing is excluded; the mix moves.
// "Below budget" is measured against the layer's OWN per-body share (cap / minimum bodies), not
// a written-down number -- so as the artifact ramp grows the budget, the size of body the layer
// is shopping for grows with it, and the same two constants keep meaning the same thing.
#define ASC_ELITE_PULL_PER_ART_PCT 20 // per artifact: chance a below-budget body is rerolled...
#define ASC_ELITE_PULL_MAX_PCT 70     // ...capped here, so the rabble never vanishes entirely
// Past the body minimum the layer buys SIZE with what is left, but the bar cannot be the whole
// share or the draw STARVES: at four artifacts the share is ~500 and only two or three species
// in the whole bestiary clear it on a given layer, so the loop ran out of legal picks and left
// a sixth of the budget unspent -- a four-artifact climb measured EASIER than a three-artifact
// one. A fraction of the share keeps five or six species legal at every budget.
#define ASC_LATE_FILL_PCT 60          // past the minimum, a body must score this % of the share
// The bestiary's six bespoke verbs (turn/AscentTurn.cpp). All per-monster state rides the
// long-serialized guardState/guardState2/guardAim scratch -- no new Monster fields at all.
#define ASC_WALL_MAX 12           // Wallwright masonry standing at once (Dungeon::ascWall*; saved)
#define ASC_WALL_TTL 18           // player actions before raised stone sighs back down
#define ASC_MARK_MAX 24           // telegraph cells (render-only; rebuilt every tick from live state)
#define ASC_WRIGHT_EVERY 4        // the mason marks on every this-many-th of its actions
#define ASC_BULL_LANE 6           // the drover charge's painted lane, in tiles
#define ASC_BULL_CHARGE_PCT 250   // the connect pays this % of its standing die
#define ASC_ANATHEMA_SLAM_EVERY 6 // lockstep actions between counted slams
#define ASC_ANATHEMA_SLAM_LO 130  // the slam's raw roll window (mitigation applies)...
#define ASC_ANATHEMA_SLAM_HI 180  // ...~11% of a reference build's pool if you stand in it
// b797 (owner round-76): the leech hunts by EYE now -- very long sight, latched the moment
// it NOTICES the lamp (any range), released only by its death. 3 -> 4: a 75% cut.
#define ASC_LEECH_LIGHT_DIV 4     // a latched Wick Leech cuts vision to 1/this (min 1)
#define ASC_WIDOW_DMG_PCT 25      // the widowed Lament hits this % harder...
#define ASC_WIDOW_SPEED_BONUS 3   // ...and this much faster, forever
// b797 (owner round-76): the three new verbs + the second-warden roll + the exit's drama gap.
// b816 (owner round-79 #6: "more strong monsters ... and they need stronger, more special
// mechanics"). The five descent elites b797 brought up the stairs arrived with ascent-tier stats
// and no verb at all -- they hit hard and did nothing, which is the definition of a stat stick,
// and this game retired five of those in b765. One move each, all riding the guardState scratch.
#define ASC_LICH_COURT_EVERY 7    // the Queen calls one of the layer's dead to her side this often
#define ASC_BANE_WHIP_RANGE 3     // the whip of fire reaches this far down a straight line...
#define ASC_BANE_WHIP_EVERY 4     // ...this often, and DRAGS the player one tile in
#define ASC_BANE_WHIP_PCT 130     // the lash pays this % of its standing die (no guard, no dodge)
#define ASC_TITAN_SLAM_EVERY 5    // the club is raised this often, landing on the NEXT action...
#define ASC_TITAN_SLAM_PCT 220    // ...for this % of its die, on the marked tile and its neighbours
#define ASC_CPP_OPT_SPEED 2       // every wound compiles a faster pass: +this speed per hit...
#define ASC_CPP_OPT_MAX 5         // ...up to this many stacks (guardState), then it is optimal
#define ASC_WILLIS_REVIVE_PCT 45  // he gets up ONCE, at this % of the HP he rose with
#define ASC_SECOND_GUARD_PCT 10   // last-four layers: chance a SECOND unmet warden walks too
#define ASC_SECOND_GUARD_MAX_LAYER 4 // ...on layers 4..1 (the climb counts down)
#define ASC_EXIT_MIN_DIST 4       // the opened stair prefers to stand at least this far away
// b804 (owner round-77 #5: "the animation of the player traveling to the exit stair at the end
// of the game is currently instant, animate each step with some time in between each one").
// b797 gave the sprint a distance; it never gave it a PACE. At the old dwell the whole run was
// over inside half a second -- the same length as a single one of the collapse's own shudders --
// so the eye read a teleport. This is the last thing the game ever shows: it gets a stride.
#define ASC_COLLAPSE_STEP_MS 200  // dwell on each pace of the escape sprint
#define ASC_COLLAPSE_OPEN_MS 500  // ...and a beat on the stair itself before the first pace
// b826 (owner round-80 #12): "hidden wall monsters are visible before they jump the player --
// don't place them on map generation, have them pop out of a wall when the player happens to be
// adjacent to one (one at a time or multiple)." The visibility half was a render bug (see
// entityHidden); this is the other half of the ask. ASC_HAUNT_TRIGGER is retired: the haunt no
// longer waits for the player to walk past the ONE seam generation happened to pick -- it counts
// down its own patience, and when the clock runs out it comes out of whatever wall the player is
// standing next to at that moment. A range rather than a number so a layer's haunts spring at
// staggered, unguessable times (and two that come due together still burst together, which is
// the "or multiple"). Measured in the haunt's OWN actions, so a slow layer does not stretch it.
// It stays buried past zero while the player stands in open ground with no wall to give it.
#define ASC_HAUNT_WAIT_MIN 12     // a buried haunt waits at least this many of its own actions...
#define ASC_HAUNT_WAIT_MAX 40     // ...and at most this many, before it takes the first wall going
#define ASC_FETTER_SLOW_TURNS 3   // the Fetterling's landed blow drags the stride (slowedTurns)
#define ASC_SAPPER_PATIENCE 30    // digging actions before the Grudge Sapper abandons the
                                  // flank-route and just hunts (the b254/b342 lesson: a
                                  // flanker that never commits is one that never arrives)
// b798 (owner round-76): the layer's SHAPE themes (buildAscentRoomsAndPaths) + the lean
// each puts on the body draw. The shape is generation-local -- the saved map carries it.
#define ASC_SHAPE_CLASSIC 0       // the b780 organic bones
#define ASC_SHAPE_RING 1          // every room on one closed loop (flanker country)
#define ASC_SHAPE_HUB 2           // one crossroads room takes every road (lane country)
#define ASC_SHAPE_WARREN 3        // corridors run two wide (the packs come abreast)
// b814 (owner round-79 #6: "make generation much more varied -- the ascent should have many
// interesting, unique layers"). Four more themes, each a different QUESTION to answer rather
// than a different picture: where can it come from, where can I put my back, what can I outrun.
#define ASC_SHAPE_HALLS 4         // few enormous rooms: open ground, nowhere to funnel (crushers)
#define ASC_SHAPE_CELLS 5         // many tiny rooms, braided: every door is a corner (ambushers)
#define ASC_SHAPE_SPINE 6         // one long thoroughfare, rooms hung off it (a forced march)
#define ASC_SHAPE_WARDS 7         // two halves, ONE bridge between them (a chokepoint layer)
#define ASC_SHAPE_COUNT 8
#define ASC_SHAPE_BIAS_PCT 35     // themed shapes: % of off-theme candidates rerolled
// b814: the layers were HALF the size of the descent floors they follow. Measured over 40 runs,
// depth 8 carries ~1210 open tiles across 17.8 rooms and depth 9 ~1371 across 19.4 -- while a
// climb layer averaged 500 tiles across 9.5 rooms. The climb is what comes AFTER depth 9; it
// cannot be the smallest thing in the game. Rooms and region both grow, and the size still
// VARIES per layer (the point is variety, not a new fixed size) -- just around a bigger centre.
#define ASC_ROOMS_MIN 12          // rooms attempted per layer (was 5..14)...
#define ASC_ROOMS_MAX 20
#define ASC_REGION_MIN_W 92       // ...inside a region this wide at least (was 52)
#define ASC_REGION_MIN_H 24       // ...and this tall (was 16)
#define ASC_ROOM_FEEL_MIN 4       // room-size "depth" fed to makeRoom: never the COMPACT band
#define ASC_ROOM_FEEL_MAX 9
#define ASC_HALLS_ROOMS 6         // the great halls: this many rooms, at the largest size feel
#define ASC_CELLS_ROOMS 20        // the cell block: this many, at the smallest non-compact feel
#define ASC_WARREN_REPEAT_PCT 70  // warren: the pack repeat-pull (up from PACK_SPAWN_REPEAT_PCT)

#endif
