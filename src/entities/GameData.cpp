// GameData.cpp -- the compiled-in monster and item catalogs.
//
// Formerly parsed at startup from n8_monster_desc.txt / n8_object_desc.txt (the RLG327
// course format); migrated so the data is type-checked at compile time, greppable, and
// free of the runtime CRLF/parse fragility. HAND-TUNE STATS HERE, then rebuild.
//
// Conventions carried over from the parser era:
//   - names keep ONE trailing space: cleanName() strips one terminator byte everywhere
//   - StatRange are "base+NdS" strings (negative counts like "-35..10" subtract on roll),
//     parsed by makeDie (Dice.cpp)
//   - a monster template's SPEED/HP/DODGE/ACC StatRange are rolled ONCE per run when the
//     catalog is built (so every giant rat in a given run shares stats); DAM stays dice
#include <ncurses.h>
#include "GameData.hpp"
#include "GameConstants.hpp"
#include "GeneralUtil.hpp" // generateValue: per-run bake of the multi-pace speed trinkets (b78)

struct MonsterDef {
    const char* name;               // trailing space: see header comment
    char symbol;
    int color;
    int traits;                     // trait bit flags (Entities.hpp)
    const char* speed;              // StatRange
    const char* hp;                 // StatRange
    const char* dam;                // StatRange (kept as dice; rolled per blow)
    const char* dodge;              // dice: innate dodge percent
    const char* acc;                // dice: innate accuracy percent
    int rarity;
    const char* desc;               // the look command's text
    int vision;                     // perception: Chebyshev sight radius; 0 (omitted) means
                                    // MONSTER_VISION_RANGE. Meaningless for TELEPATHY species
                                    // (they always sense the player) -- tune non-telepaths only.
};

static const MonsterDef MONSTERS[] = {
    { "Junior Barbarian ", 'p', COLOR_YELLOW,
      INTELLIGENCE,
      "9..12", "16..22", "3..6", "0", "0", 100,
      "This is a junior barbarian.  He--or is it she?  You can't tell for sure--\n"
      "looks like... it should still be in barbarian school.  The barbarians are \n"
      "putting them in the dungeons young these days.  It's wearing dirty, tattered\n"
      "cloth armor and wielding a wooden sword.  You have a hard time feeling\n"
      "intimidated.", 8 },
    { "Amazon Lich Queen ", 'p', COLOR_WHITE,
      INTELLIGENCE | SPECTRAL,
      "11..14", "94..150", "10..20", "13..17", "12..16", 12, // b454 acc + b456 dodge ~15 -- an elite spectral battle-queen
      "She was a powerful Amazon warrior in life.  Death at the hands of the undead\n"
      "hordes was followed by her resurrection through dark, necromantic arts.  Her\n"
      "power in life didn't approach her undead glory.  Clad in night-black robes\n"
      "that don't move in the wind, her incorporeal form commands the power of death\n"
      "over life.  You may just be her next victim.  You fear for your soul as you\n"
      "quake before her malevolent majesty. No shield of steel will fully stop a\n"
      "hand that isn't wholly there." },
    { "Durin's Bane ", 'B', COLOR_RED,
      INTELLIGENCE | TELEPATHY | CRUSHER, // b178: the whip and flame respect no boards
      "14..17", "113..155", "12..22", "0", "0", 10,
      "Nameless Terror, Flame of Udun, Shadow and Flame\n"
      "This is a Balrog of Morgoth - Wielding a Fiery whip and flaming sword, a\n"
      "hellish beast with a mane and eyes of fire. This creature is responsible\n"
      "for the destruction of the great city of Moria. The defeat of this monster\n"
      "will avenge the death of countless dwarves, re-establish the wealth and power\n"
      "of the Misty Mountains and bring peace to the halls of Khazad-dum. The whip\n"
      "of flame goes around, over, and through any guard you raise." },
    { "Titan ", 'M', COLOR_GREEN,
      INTELLIGENCE | TUNNELING | CRUSHER, // b178: the namesake of titan-class
      "7..9", "113..155", "13..23", "0", "0", 18,
      "Looming over you at a massive 15 feet tall, weighing nearly a ton, the\n"
      "Titan is a force to be reckoned with. A mighty oak club is his weapon of\n"
      "choice, but you are all too aware it would take no more than a flick of\n"
      "the wrist for him to shatter every bone in your body. Whatever you plan to\n"
      "hide behind, the club has met bigger.", 7 },
    { "Slime ", 's', COLOR_GREEN,
      TUNNELING | ERRATIC | VOLATILE,
      "8..10", "18..28", "2..5", "0", "0", 55,
      "Eww...  It's slimy. It also looks worryingly taut, like a waterskin filled\n"
      "to bursting -- you would not want to be standing next to it when it pops.", 4 },
    { "Hardware Bug ", 'z', COLOR_BLUE,
      TELEPATHY | ERRATIC | CORROSIVE,
      "11..14", "53..95", "8..18", "0", "0", 8,
      "It doesn't actually exist. Nevertheless, every bite quietly corrupts a\n"
      "layer of whatever is protecting you." },
    // b287 (owner: the fast/bulky d4-6 tier wrecks light-defense builds -- this one
    // killed two of the round-14 runs at d4): speed 16+1d5 (~19) -> 12+1d4 (~14.5).
    // Still the fast one by flavor; no longer strictly faster than every build.
    { "C Program ", 'C', COLOR_GREEN,
      INTELLIGENCE,
      "13..16", "30..48", "5..10", "16..21", "0", 80,
      "It may require a few extra lines of code, but damn is it fast!", 12 },
    { "C++ Program ", 'C', COLOR_WHITE,
      INTELLIGENCE | TELEPATHY | TUNNELING,
      "8..10", "53..95", "11..21", "0", "11..15", 40, // b454: acc 0->~13 -- it never dereferences the wrong target
      "Does in one line what it take 200 lines to do in C, but what's taking so\n"
      "long?" },
    { "Rory Gilmore ", 'p', COLOR_MAGENTA,
      INTELLIGENCE | ERRATIC,
      "27..32", "15..24", "2..4", "19..24", "0", 35,
      "All decked out in a brand new Chilton uniform, she talks faster than anybody\n"
      "you've ever known.  She's dual-wielding Proust's \"Rememberance of Things\n"
      "Past\" and a half-empty coffee cup; you'd better watch out or she'll hit you\n"
      "with a litany of cultural references from which you'll never recover." },
    { "Tsukino Usagi ", 'p', COLOR_BLUE,
      ERRATIC | TELEPATHY,
      "13..15", "57..85", "6..12", "21..26", "0", 35, // b456: dodge 0->~23 -- an agile magical girl
      "In our world, she's the youma!  Tsukini kawatte oshioki yo, Sailor Moon!" },
    { "Casper the Friendly Ghost ", 'G', COLOR_CYAN,
      TELEPATHY,
      "9..13", "25..36", "3..6", "23..30", "0", 35,
      "Casper, the friendly ghost, \n"
      "The friendliest ghost you know. \n"
      "Though grown-ups might \n"
      "Look at him with fright, \n"
      "The children all love him so. \n"
      "\n"
      "He always says hello, \n"
      "and he's really glad to meetcha. \n"
      "Wherever he may go, \n"
      "He's kind to every living creature. \n"
      "\n"
      "Grown-ups don't understand \n"
      "Why children love him the most. \n"
      "But kids all know \n"
      "That he loves them so, \n"
      "Casper the friendly ghost." },
    { "Slimer ", 'G', COLOR_GREEN,
      TELEPATHY | ERRATIC,
      "9..13", "25..36", "3..6", "19..24", "0", 70, // b456: dodge 0->~21 -- an insubstantial ghost
      "Better call Venkman.  He's covered with ectoplasm, and he wants to eat all\n"
      "your food." },
    { "David Bowie ", 'p', COLOR_WHITE,
      INTELLIGENCE | ERRATIC,
      "11..15", "82..100", "10..20", "15..20", "11..15", 25, // b454 acc + b456 dodge ~17 -- the trickster Goblin King
      "He was the human equivalent of a Google search, a portal through which you\n"
      "could step into an amazing, very different wider world. He flooded plain\n"
      "everyday reality with extraordinary, unexpected information, processing the\n"
      "details through a buoyant, mobile mind and made intellectual discovery seem\n"
      "incredibly glamorous.\n"
      "                       - Joe Coscarelli in the New York Times" },
    { "SpongeBob SquarePants ", 'S', COLOR_YELLOW,
      ERRATIC | TUNNELING,
      "19..24", "104..160", "8..18", "0", "0", 12,
      "  \"Are you ready, kids?!?!\"\n"
      "  \"I can't hear you!\"\n"
      "\n"
      "He lives in a pineapple under the sea.  He's enormous and yellow and porous.\n"
      "And he's tired of flipping Krabby Patties and playing unofficial sidekick and\n"
      "the ocean's biggest fan to Mermaid Man.  Each of those billions of pores is\n"
      "saturated with soaked-up malevolence, and all of it is focused on you.\n"
      "\n"
      "SpongeBob rules the dungeons of 327.  He'll coat the dungeon floor with your\n"
      "blood and soak it right up to increase his power. ", 6 },
    { "Grass Mud Horse ", 'h', COLOR_YELLOW,
      TELEPATHY | ERRATIC,
      "9..14", "72..110", "12..22", "0", "9..12", 25, // b454: acc 0->~10 -- a charging bulk is hard to sidestep
      "This desert-dwelling alpaca relative somehow made it into the dungeon.  Be\n"
      "careful!  It packs a powerful punch!" },
    { "Overhead Projector ", 'P', COLOR_YELLOW,
      ERRATIC,
      "6", "9..14", "2..3", "0", "0", 100,
      "Some really old skool tech that might go over your head.  It's kind of like \n"
      "Powerpoint, but without computers.  You've probably never seen one before \n"
      "(unless you 1) are old; or 2) have taken a music class).  If you get attacked\n"
      "by one of these, make sure to block high.\n"
      "\n"
      "                                       >\n"
      "                                        \\\n"
      "                                         |\n"
      "                                     |---|\n"
      "                                     |___|\n"
      "", 5 },
    { "Donald Trump ", 'D', COLOR_RED,
      TELEPATHY,
      "10..13", "84..140", "8..18", "0", "0", 18,
      "Watch out!  He'll bludgeon your with a massive orange comb-over while\n"
      "spouting nonsense like: \"I will build a great wall--and nobody builds walls\n"
      "better than me, believe me--and I'll build them very inexpensively. I will\n"
      "build a great, great wall on our southern border, and I will make Mexico pay\n"
      "for that wall. Mark my words.\"" },
    // b287 (owner: "reasonably tanky, fast, hits decently hard... cannot be outrun"):
    // speed 12+1d4 (~14.5) -> 9+1d4 (~11.5). Still quick, but a committed speed build
    // can now actually open ground on him -- the bulk and the fists are untouched.
    { "Bruce Willis ", 'W', COLOR_GREEN,
      INTELLIGENCE,
      "10..13", "84..128", "10..20", "13..17", "13..18", 30, // b454 acc + b456 dodge ~15 -- an action hero hits AND dodges
      "He doesn't have any shoes, but he'll mess up your holiday plans.  Yippee\n"
      "ki-yay, mother trucker." },
    { "a giant rat ", 'r', COLOR_YELLOW,
      ERRATIC | PACK | SKITTISH,
      "10..13", "9..14", "2..4", "19..24", "0", 100,
      "A mangy, oversized rat with filthy yellow teeth. Common vermin of the\n"
      "upper halls, dangerous mostly in numbers -- and it is rarely alone. Hurt\n"
      "one badly and it squeals and bolts, at least until it finds its nerve.", 6 },
    { "a goblin skirmisher ", 'g', COLOR_GREEN,
      INTELLIGENCE | PACK | OPPORTUNIST, // b179: skirmisher by name -- waits for its opening
      "12..15", "15..16", "4..7", "21..26", "0", 85,
      "A wiry green goblin clutching a chipped spear. Cunning enough to hunt\n"
      "you down, weak enough to drop quickly -- but skirmishers fight in bands,\n"
      "and their spears find gaps when they flank." },
    { "a stone golem ", 'G', COLOR_WHITE,
      INTELLIGENCE | TUNNELING | CRUSHER, // b178: a fist of dungeon rock vs a wooden frame
      "6..7", "93..150", "12..22", "0", "0", 20,
      "A lumbering humanoid carved from dungeon rock. Slow and durable, it\n"
      "grinds straight through walls to reach you. Raised shields have been found\n"
      "in the rubble it leaves, folded neatly in half.", 6 },
    { "a wraith knight ", 'k', COLOR_CYAN,
      INTELLIGENCE | TELEPATHY | SPECTRAL | FLANKER, // b772: the long dead have all the patience
                                        // in the world; it takes the open bearing
      "11..14", "63..96", "11..19", "11..14", "11..15", 30, // b454 acc + b456 dodge ~12 -- a spectral knight
      "The hollow husk of a fallen champion, bound in rusted plate and wreathed in\n"
      "grave-cold mist. Its empty helm turns to follow you across the room, and it\n"
      "hunts with the patience of the long dead -- it will not crowd in beside its\n"
      "own kind, but walks the long way round to the side nobody is holding. Its\n"
      "blade drifts through mail and plate as if they were mist too." },
    { "a hunting horror ", 'H', COLOR_WHITE,
      TELEPATHY | TUNNELING,
      "12..15", "78..120", "13..23", "16..21", "13..18", 25, // b454: acc 0->~15 -- an unerring eldritch horror
      "A serpentine thing of leathery wings and too many eyes that boils up out of\n"
      "the solid rock. There is nowhere to hide -- it senses you through stone and\n"
      "burrows straight to your scent." },
    { "a basilisk ", 'R', COLOR_GREEN,
      INTELLIGENCE | VENOMOUS | CORROSIVE,
      "9..11", "78..120", "14..24", "0", "13..18", 35, // b454: acc 0->~15 -- its strike is death-precise
      "A great crested lizard whose gaze prickles the skin. It stalks the deep halls\n"
      "with slow, deliberate cunning, herding prey into a corner before it strikes.\n"
      "Its spittle blackens and pits steel -- armor rots under a running fight.", 8 },
    { "a cave troll ", 'T', COLOR_GREEN,
      TUNNELING | FRENZY | CRUSHER, // b178: too witless to fence, strong enough not to need to
      "7..9", "103..160", "15..25", "0", "0", 32,
      "A hulking grey brute that reeks of wet stone and rot. It is too witless to\n"
      "track you cleverly, but it simply smashes through any wall between you and\n"
      "its enormous fists -- and it only hits HARDER as it bleeds, past all reason.\n"
      "Bracing a shield at it only decides which arm the shield ends up on.", 6 },
    { "a dire shade ", 'd', COLOR_WHITE,
      INTELLIGENCE | ERRATIC | SPECTRAL,
      "14..17", "63..96", "12..20", "26..33", "11..15", 38, // b454: acc 0->~13 -- a deep undead that reads you
      "A flickering smear of darkness that is never quite where you last saw it. It\n"
      "lunges and recoils in jittering fits, yet always closes the distance in the\n"
      "end -- and its cold reach slips past armor that would turn any honest blade.", 12 },
    { "a will-o'-wisp ", 'w', COLOR_WHITE,
      TELEPATHY | ERRATIC | VOLATILE,
      "17..21", "36..54", "11..19", "31..40", "9..12", 45, // b454: acc 0->~10 -- the wisp homes on its mark
      "A bobbing mote of cold blue flame that drifts on no wind. It darts about\n"
      "erratically, but it knows exactly where you are -- and its touch crackles\n"
      "like a live wire. Snuff it out point-blank and it discharges all at once." },
    { "a shadow assassin ", 'a', COLOR_MAGENTA,
      INTELLIGENCE | REFLEX | ASSASSIN | FLANKER, // b772 (round-67 #13): it comes at you from the
                                        // side its partner is not holding // b180 (owner): the dash IS its moment -- lurking
                                        // undercut it (close in a blink, then back off?)
      // b287: speed 18+1d4 (~20.5) -> 15+1d3 (~17) -- the LUNGE does its gap-closing;
      // nothing needs to also out-sprint every build alive. Opener lands at 60% (b287).
      "16..18", "19..26", "14..20", "11..16", "21..30", 40,
      "A lithe killer wrapped in dusk. It crosses the room in a blink and buries a\n"
      "blade before you can turn -- and it knows exactly where to bury it: some of\n"
      "its cuts find things that should have been behind bone. It never takes the\n"
      "ground another has already taken; it drifts around the fight until a side of\n"
      "you is unattended. It is all edge and no armor, and folds fast if you land a\n"
      "blow of your own. Arrows seem to bend around its blur; corner it instead.", 13 },
    { "a razorfiend ", 'f', COLOR_RED,
      INTELLIGENCE | REFLEX,
      "23..28", "23..32", "20..28", "16..23", "29..38", 30,
      "A whirl of chitin and hooked limbs that moves faster than seems fair, cutting\n"
      "in a flurry of deep gashes. Deadly in the open -- it weaves through arrows and\n"
      "crosses a room in a blink -- but a solid hit or two puts the brittle thing down\n"
      "for good.", 12 },
    { "a skeletal archer ", 'x', COLOR_WHITE,
      ARCHER,
      "10..12", "19..26", "8..14", "9..12", "0", 45,
      "A rack of yellowed bones fused around a warped hunting bow. It neither\n"
      "blinks nor breathes -- it simply waits for a clear line, and looses.", 12 },
    { "a dark elf sharpshooter ", 'e', COLOR_MAGENTA,
      INTELLIGENCE | ARCHER | ASSASSIN,
      "13..16", "34..52", "13..21", "16..21", "16..25", 25,
      "A lithe silhouette in spider-silk greys. Her repeating crossbow tracks you\n"
      "between the pillars, and she never seems to be where the bolt came from --\n"
      "and every so often a bolt threads the one gap in your armor that matters.", 14 },
    { "a pit viper ", 'v', COLOR_GREEN,
      VENOMOUS | ERRATIC,
      "12..13", "9..12", "3..4", "13..16", "0", 40,
      "A rope of banded muscle with eyes like beads of tar. Its strike is a\n"
      "whisper; the burning in your blood afterward is the shout.", 5 },
    // --- Batch 384 (owner round-25: depths 3-5 "boring and flat... not much unique can
    // happen") -- three MID-BAND species, each a different question. The burrower makes
    // walls stop being cover (and the b383 miner's pick cuts the counter-tunnel); the
    // cutthroat is a patient knife-fighter that punishes a hasty commit; the bear is a
    // commitment check -- start it, and you had better finish it. minDepth gates 3/3/4
    // (monsterMinDepth). --- Batch 387 (owner round-26): the skirmisher's SELF-BOW is gone
    // ("take away goblin skirmisher ranged attack"). Rather than leave a second monster
    // sharing the b179 melee goblin's exact name, the slot is repurposed into a DISTINCT
    // melee ambusher: no PACK (it hunts alone), OPPORTUNIST like its cousin but tougher and
    // hitting harder, and NOT skittish (the round-25 flee-loop watch -- a de-ranged darter
    // would only chase-loop worse). ---
    { "a marl burrower ", 'w', COLOR_YELLOW,
      TUNNELING | TELEPATHY,
      "8..9", "28..36", "8..12", "0", "0", 40,
      "A blunt, blind thing of packed grit and muscle that swims through rock the\n"
      "way eels swim through weed. It does not use doors. The wall between you and\n"
      "it is not between you and it for long." },
    { "a goblin cutthroat ", 'g', COLOR_GREEN,
      INTELLIGENCE | OPPORTUNIST | FLANKER, // b772: the lurker now lurks AROUND you
      "11..13", "25..32", "11..15", "13..16", "9..13", 40,
      "A wiry goblin who long ago traded the war-band for a long knife and a grudge.\n"
      "It hangs back at the edge of your torchlight, unhurried, circling to whichever\n"
      "side of you nothing else is occupying, and waits for you to overreach -- then\n"
      "the blade is in and out before you've finished your swing.", 12 },
    // b413 (owner round-31: "remove barrow bear or significantly nerf" -- the nerf road,
    // keeping the FRENZY identity): a b384 mid-bander that carried DOUBLE its peers' HP
    // (~59 vs the cutthroat's ~28) on the same ~12 damage, then raged on top of it.
    // HP ~59 -> ~37, damage ~12.5 -> ~8.5; the rage threshold now arrives much sooner
    // and the enraged bear folds to two more swings instead of five.
    { "a barrow bear ", 'q', COLOR_YELLOW,
      FRENZY,
      "8..10", "32..42", "7..10", "0", "0", 35,
      "A hump-shouldered cave bear grown fat denning in burial mounds. Placid at a\n"
      "distance, thorough up close -- and half-killing it is the one thing worse\n"
      "than not killing it at all.", 9 },
    { "a bloatling ", 'b', COLOR_GREEN,
      PACK | VOLATILE,
      "10..12", "9..12", "4..6", "0", "0", 42,
      "A swollen, waddling pod of a creature that never travels alone. Each one\n"
      "is taut as a blister -- pop one in the middle of its brood and the spray\n"
      "sets its neighbors jostling closer. Cut the herd from the outside in.", 6 },
    { "a kobold slinger ", 'k', COLOR_YELLOW,
      ARCHER | PACK,
      "12..14", "13..18", "5..8", "11..15", "6..10", 40,
      "A scrawny thing in scavenged leathers, whirling a sling it barely controls.\n"
      "One is a nuisance. The gang of them plinking stones from three directions\n"
      "while you chase the first is how adventurers actually die.", 9 },
    { "a rust wight ", 'W', COLOR_RED,
      INTELLIGENCE | SPECTRAL | CORROSIVE,
      "11..14", "58..85", "11..19", "11..14", "11..15", 14, // b456: dodge 0->~12 -- a flickering spectral wight
      "A drowned knight's shape in water-stained mail, weeping red flakes with\n"
      "every step. Steel means nothing to it twice over: its grave-cold hands\n"
      "reach half through a shield, and what they touch comes away oxidized." },
    { "a grave dancer ", 'g', COLOR_CYAN,
      INTELLIGENCE | SPECTRAL | REFLEX | ASSASSIN | FLANKER, // b772: it dances AROUND the fight
                                                   // b180 (owner): same dash anti-synergy
                                                   // as the shadow assassin -- no lurking
      // b287: speed 17+1d5 (~20) -> 14+1d3 (~16) -- same rationale as the shadow
      // assassin; SPECTRAL blows through armor is already its edge.
      "15..17", "28..42", "15..23", "26..35", "11..20", 18,
      "A gaunt figure that moves like smoke given a fencing lesson. It flickers\n"
      "around arrows, glides through your guard as if armor were rumor, and will not\n"
      "share a bearing with anything else that is already on you -- it takes the open\n"
      "one, and it is already behind you before the first bow is drawn. A fencer\n"
      "knows precisely where the vitals are.", 12 },
    // b772 (owner round-67 #13): two species built to BE the round's two new verbs, so the deep
    // floors have a body the player learns to read rather than another stat block.
    //
    // THE BONE CHANTER is the alarm. Frail, slow, long-sighted, and telepathic so it always has
    // you -- what it does is CALL, once, and the floor around it wakes. It is priced as a near
    // non-combatant on purpose: the threat is never the chanter, it is the eight things that heard
    // it, so killing it fast is the whole interaction and its own numbers must not make that a
    // gamble. Deep only -- on a shallow floor a woken room is the b427 goblin-band death again.
    { "a bone chanter ", 'y', COLOR_YELLOW,
      TELEPATHY | HERALD | SKITTISH,
      "6..8", "26..38", "4..7", "8..12", "6..9", 26,
      "A skeleton strung with knuckle-bones and bird skulls, swaying where it stands\n"
      "as though listening to something under the floor. It does not come at you. It\n"
      "waits until it is sure of you, and then it opens a jaw that has no throat left\n"
      "behind it and lets out a note that every dead thing on this level can hear.", 14 },
    // THE CARRION LANCER is the encirclement. Fast, lightly built, and it will not take the tile
    // its partner is holding -- it circles at a distance and comes in from the bearing your guard
    // is turned away from. ASSASSIN because a blow that finally lands from an open side should hurt
    // like one; no SPECTRAL, no CRUSHER, nothing that argues with the player's armour -- the whole
    // threat is WHERE it is standing, which is a thing the player can answer with ground.
    { "a carrion lancer ", 'L', COLOR_RED,
      INTELLIGENCE | FLANKER | ASSASSIN,
      "16..19", "40..56", "14..21", "18..24", "14..19", 24,
      "A long-limbed thing in the ruin of a cavalryman's harness, carrying a lance far\n"
      "too heavy for its wasted arms and somehow not slowed by it. It never charges the\n"
      "shield. It walks a slow circle at the edge of the lantern-light, waiting for the\n"
      "moment your attention is somewhere else, and then it is on your flank.", 11 },
    { "a cave bat ", 'b', COLOR_MAGENTA,
      ERRATIC | SKITTISH,
      "17..20", "6..8", "2..3", "26..35", "0", 60,
      "A fist of leather and teeth that never flies the same line twice. More\n"
      "startling than dangerous -- one solid swat ends it, if you can land one,\n"
      "and a near miss sends it flapping off in a blind panic.", 5 },
    { "a burrowing grub ", 'q', COLOR_YELLOW,
      TUNNELING | SKITTISH,
      "7..8", "13..18", "3..5", "0", "0", 55,
      "A pale, segmented thing the size of a hound, mouthparts whirring like an\n"
      "auger. It is slow and soft -- but it comes THROUGH the wall you were\n"
      "standing behind, which is a lesson best learned from something this weak.\n"
      "Wound it and it recoils, tunnelling away from the pain.", 3 },
    { "an ogre bruiser ", 'O', COLOR_GREEN,
      INTELLIGENCE | FRENZY | CRUSHER, // b178: a doorpost does not fence with bucklers
      // b413 (owner): speed ~10 -> flat 7 -- nine feet of scar tissue should lumber;
      // the arithmetic problem stays, but now you can walk away from it.
      "7", "57..75", "14..22", "0", "6..10", 30,
      "Nine feet of scar tissue swinging a doorpost. Nothing clever, nothing\n"
      "hidden, nothing spectral -- just a arithmetic problem your armor has to\n"
      "answer every single round it stands in reach. Corner it and the arithmetic\n"
      "gets WORSE: a wounded ogre swings faster and meaner. The doorpost does not\n"
      "fence with bucklers; it comes straight through them.", 7 },
    { "a widow stalker ", 't', COLOR_MAGENTA,
      // b270 (owner): OPPORTUNIST dropped -- the lurk ring walked it back out of the very
      // gap its REFLEX dash had just closed (the b180 dash anti-synergy; this one was missed).
      INTELLIGENCE | VENOMOUS | REFLEX,
      "14..17", "30..44", "11..17", "16..23", "6..10", 22,
      "A long-legged hunting spider the size of a wolfhound. It slips around\n"
      "arrows, crosses the room in one horrible rush, and its bite keeps costing\n"
      "you long after you've shaken it off.", 12 },
    // Batch 180 (owner: "make NEW monsters with lurker"): species BUILT around the wait --
    // no dash to squander the approach, the whole identity is picking the moment.
    { "a gorecrow ", 'c', COLOR_RED,
      PACK | OPPORTUNIST,
      "14..17", "15..20", "9..13", "19..26", "0", 40,
      "A ragged carrion bird the size of a dog, riding lazy circles just past\n"
      "sword's reach. It isn't hunting you -- it's waiting for you: the first\n"
      "wound, the first stumble, the first moment something else has your hands\n"
      "full, and the whole wake drops at once." },
    { "a pale strangler ", 'S', COLOR_WHITE,
      INTELLIGENCE | OPPORTUNIST,
      "11..13", "50..64", "20..28", "9..13", "13..20", 22,
      "A hairless, waxy shape that stands a few strides off, long hands slowly\n"
      "working, patient as a debt. It will not trade blows while you watch it;\n"
      "it waits until your blade is busy in something else's ribs, and then those\n"
      "hands close all at once. Press it into a corner and the patience drops\n"
      "away like the act it always was.", 12 },
};

struct ItemDef {
    const char* name;               // trailing space: see header comment
    ItemType type;                  // the map symbol derives from this (symbolForType)
    int color;
    int rarity;
    bool artifact;
    const char* hit;                // dice: accuracy bonus
    const char* dam;                // dice: damage bonus
    const char* dodge;              // dice: evasion percent
    const char* def;                // dice: defense
    const char* weight;             // dice: encumbrance
    const char* speed;              // dice: speed bonus
    const char* attr;               // dice: item-specific special (food heal, halberd
                                    // pierce, boots-of-striding weight relief, ...)
    const char* val;                // dice: gold value
    const char* desc;
};

static const ItemDef ITEMS[] = {
    { "NERF(R) dagger ", Weapon, COLOR_MAGENTA, 55, false,
      "1..2", "2..4", "10", "0", "1", "0", "0", "9..14",
      "This is a totally wicked looking dagger.  It's got awesome barbs on the back\n"
      "of the blade, a compass on the hilt, and myriad other embellishments that\n"
      "serve no functional purpose.  You could totally be a deadly assassin with a\n"
      "sweet blade like this.  Since it's so light, it won't encumber you.  It's\n"
      "made out of polyurethane foam." },
    // b321 (owner): the Vorpal Blade reforged as THE SOULSWORD (Magik's blade). The
    // identity moved from the permanent internal injury to SOUL BLEED + the x1.25
    // magic-slot amplifier (see SOUL_* in GameConstants and soulAmp in Entities).
    // b348 (owner): damage 65+3d10 (~81.5) -> 50+2d10 (~61) -- the blade leans on its
    // soul-bleed sap and the trinket amp, not raw edge.
    // b431 (owner round-33): 50+2d10 (~61) -> 38+2d8 (~47) -- with the new per-tile range
    // falloff (SOUL_FALLOFF_PCT), the blade's output leans further onto the bleed/sap.
    { "The Soulsword ", Weapon, COLOR_YELLOW, 10, true,
      "8..14", "40..54", "0", "0", "2", "5", "60", "1003..1300",
      "The manifestation of Magik's powers, this warm yellow blade is as large as a\n"
      "greatsword yet light as a pure soul, enabling you to wield it with one hand.\n"
      "Its strike passes through matter to cut or caress what lies within, and\n"
      "annihilates all hostile magic with it. You feel your magic powers amplified\n"
      "by the thin ether of limbo exuding from the sword. 'a' hurls its cleaving\n"
      "wave at any tile you face ('s' too, if the off hand is free)." },
    // Batch 66 (survey): best gold-per-power in Armor by 2x, and worn in both of the
    // owner's dominant playtest builds -- the price now says so (126 -> 196).
    // Batch 112 (owner): DEF trimmed 8+2d3 (~12) -> 4+2d3 (~8) -- the coat is footwork
    // first; it was quietly matching the heavy torsos' protection with none of the weight.
    // b489 (owner round-37): the coat commits HARD to its stated identity -- pure footwork.
    // Evasion ~11 -> ~15 (the most a body can dodge), plate shed to ~3 def, and lighter still.
    // It is the dodge-build body armor now (b563: the old brigandine sibling is retired -- its
    // snag mechanic moved to the cloak of shadows).
    // b635 (owner round-52): dodge 13-17 -> 10-15, defense 3-4 -> 7..10 -- less pure footwork,
    // more a coat you can actually be caught in, and a little rarer.
    // b796 (owner round-76, the evasion-vs-defense audit): the dodge builds were collapsing
    // into min-speed tanking because five defense slots cut damage to ~0.16x while five
    // evasion slots only reached ~0.5x (accuracy subtracts, landed blows land WHOLE). The
    // evasion wardrobe gets a graded lift -- EVA dice up a notch across the line, rarity up
    // on the thin deep pieces -- so the light build's ceiling moves without touching the
    // mitigation math every build shares.
    { "Duelist's coat ", Armor, COLOR_MAGENTA, 15, false,
      "0", "0", "12..17", "7..10", "1", "0", "0", "187..215",
      "A close-cut coat of waxed canvas and thin steel ribs. Light enough to keep\n"
      "you on your toes -- it favors footwork and a turned shoulder over standing\n"
      "and trading blows. There is barely any plate to it: every point rides on\n"
      "the blows it helps you slip entirely." },
    // b370: VAL 85+2d10 (~96) -> 105+2d10 (~116) -- with the hand-shift table retired the
    // VAL die IS the intro dial, and 14% eva + speed on floor 1 was too much; ~116 opens d2.
    { "Pair of winged sandals ", Boots, COLOR_CYAN, 24, false, // b636: RRTY 30 -> 26 (owner: 67-72%)
      "0", "0", "10..14", "0", "1", "3", "0", "107..125",
      "Slim leather sandals with tiny feathered wings at the ankle. They barely\n"
      "weigh a thing and seem to coax your feet into quicker, surer steps -- made\n"
      "for slipping a blow rather than soaking one." },
    { "Chainmail coif ", Helmet, COLOR_WHITE, 55, false, // b638: RRTY 45 -> 38 (owner: -5%)
      "0", "0", "0", "6..9", "0", "0", "0", "27..45",
      "A heavy chainmail head covering." },
    // b322 (owner): the Aegis reworked as CAPTAIN AMERICA'S SHIELD. DR pinned at 80/90 by
    // owner spec (artifact-exempt from the b285/b319 ladder cuts); weight 3 = one-third of
    // the mirrored greatshield's silvered steel (9); 'a' hurls it free-aimed
    // (capShieldThrow, PlayerInput). b350 (owner): the inherited b105 gaze-freeze is GONE
    // ("it is a replacement for the aegis", not the aegis) -- the shield's tricks are the
    // throw and the brace; a throw from a raised guard returns to the raised guard.
    { "Captain America's Shield ", OffHand, COLOR_BLUE, 10, true,
      "0", "0", "10", "16..21", "3", "0", "0", "1003..1150",
      "A vibranium shield with red and white rings and a silver star outlined by\n"
      "blue in the middle - stronger than steel, and one-third the weight. Holding\n"
      "the worn leather grips gives you a sense of leadership and confidence and\n"
      "makes you feel like you are fighting for more than yourself. It bends the\n"
      "laws of physics when thrown -- never breaks them: 'a' free-aims the throw\n"
      "(each bearing flies TRUE or CURVES wide -- tap to flip; 't' locks any foe\n"
      "in sight), the arc you can see is traced before you loose it, it flies six\n"
      "tiles a leg off every ricochet, and it always finds your hand -- by\n"
      "whatever road it pleases. Thrown from a raised guard ('s'), it snaps back\n"
      "to the wrist still braced." },
    // Batch 78 (owner): a fighter's cloak now, not just a taxi. DEF 10-15 passive; its SPEED
    // base feeds the MELEE arm (+1-2) and its SPECIAL base the DRAW arm (+2-3) -- baked per run
    // with a "+0/+1 more" and applied by name in recomputePlayerSpeed (a single die can't split
    // two paces). Flight aims true now (LEVITATION_ACCURACY_DROP 0), so the aim caveat is gone.
    { "The Cloak of Levitation ", Cloak, COLOR_GREEN, 10, true,
      "0", "0", "13..25", "11..16", "1", "1", "2", "1000",
      "This Strange, sentient cloak has chosen to protect you, like a Doctor. Ask\n"
      "it ('a') and it will bear you aloft on fifteen breaths of wind -- drift over\n"
      "their heads, strike down from above (an unsuspecting foe takes a sneakstrike),\n"
      "and settle wherever you please. Grounded, it recovers a breath every few\n"
      "strides; run it utterly dry and it collapses for a hundred. The clever ones\n"
      "that watch you rise will flee; archers that know may still loose, unsteadily;\n"
      "whatever you strike learns fast. It steadies your\n"
      "hands, too: your blades and your bow move a little quicker for it. And once\n"
      "in your life, when a blow should kill you, it will refuse -- snatching you\n"
      "from death and hauling you straight into the air." },
    // b324 (owner rework): base evasion 50 -> 20; the missing 30 moved into the VEIL ('a',
    // ONE_RING_VEIL_EVA_PCT) -- half-gone costs the Ring's drink of ONE_RING_VEIL_DRAIN HP
    // per action now, instead of riding along free.
    // b341 (owner): the Ring's OWN StatRange carry no damage and no speed -- those buffs belong to
    // the phantom rings it conjures (bindOneRing). Dodge 20 -> 8 so the whole bound set lands
    // near +15% passive evasion: 8 dodge + the speed ring's +3-4 move (x2%/pt, b291) = ~14-16%.
    // b361 (owner): the DEFENSE die goes the same way -- protection is the phantom ring of
    // protection's job. The band itself now carries only the 8 dodge and the veil; the
    // "three rings at once" line below finally describes the phantoms, not the band.
    // b836 (owner round-81): putting it on SWALLOWS every other ring, worn or packed, and half
    // of what they carried feeds the phantoms -- a shadow buff (bindOneRing). The text says the
    // swallowing, never the payment.
    { "The One Ring ", Ring, COLOR_YELLOW, 10, true,
      "0", "0", "8", "0", "0", "0", "0", "2005..2500",
      "One Ring to rule them all, One Ring to find them, One Ring to bring them\n"
      "all and in the darkness bind them.\n"
      "\n"
      "To wear it is to wear three rings at once: protection, speed, and damage\n"
      "bound into a single weightless band. It suffers no other ring beside it --\n"
      "every band you wear or carry is drawn into its darkness the moment it is\n"
      "put on. And it has kept its oldest trick ('a'):\n"
      "slip half into the wraith-world, unseen -- though never unfelt -- while the\n"
      "world runs ash-gray and the Ring drinks a drop of you every turn. Strike,\n"
      "and whatever watched the blow land will hunt the empty air you stand in." },
    { "Torch ", Light, COLOR_WHITE, 60, false,
      "0", "0", "0", "0", "2", "0", "1", "6..11",
      "A short wooden stick topped with an oil-soaked cloth. It lights your way and\n"
      "asks nothing of you -- no cleverness, no cost, no bargain. It is also the one\n"
      "light you can still THROW ('s'): whatever it strikes is set ablaze, and the\n"
      "torch burns on where it falls, lighting the ground around it." },
    // Batch 108 (owner rework): the light and the NOVA are RAYCAST now -- infinite down
    // every open lane, biting WICKED_STONE_PIERCE cells into the rock that lines it
    // ("slightly pierces stone"), instead of the old through-everything radius.
    { "Wicked Lasers(R) Torch ", Light, COLOR_WHITE, 10, true,
      "0", "0", "0", "0", "1", "0", "100", "602..1000",
      "From the makers of the world's most refined lasers, comes the ultimate in\n"
      "handheld flashlights. The Flashtorch is a compact, portable searchlight that\n"
      "is capable of producing an incredible 4100 lumens of intense white light. Its\n"
      "beam runs down a corridor to the very end -- and a ray or two wide of it,\n"
      "straight into the stone. Open the FULL NOVA ('a'): everything its rays touch,\n"
      "however far, is blinded where it stands, and starts to cook." },
    { "Majora's Mask ", Helmet, COLOR_WHITE, 10, true,
      "10", "16..20", "0", "4..6", "4", "3", "25", "1004..1400",
      "This strange looking mask looks like a toddler's attempt at making a plushie\n"
      "of some goblin-like creature. There's no way it'll work as a disguise... right?\n"
      "But if it does, you'll no doubt do more damage on the first attack as a\n"
      "sneak-strike. Don't loiter in front of anything CLEVER, though -- give a\n"
      "thinking creature a long enough look and it starts counting your fingers." },
    // Batch 78 (owner): a proper haste band -- feet AND both arms quicken. Its SPEED base
    // feeds the feet (+3), its SPECIAL base feeds BOTH attack speeds (+2 each); builtinItems
    // bakes a per-run "+0/+1 more" onto each. See recomputePlayerSpeed's by-name block.
    { "Ring of speed ", Ring, COLOR_RED, 5, false,
      "0", "0", "0", "0", "1", "3", "2", "363..510",
      "Not only is it stylish, but it quickens everything -- your stride, your swing, and\n"
      "the hand that draws a bow." },
    // Batch 78 (owner: "increase ranged as well as melee, around +10 for each"): a ring is
    // itemBoostsRanged, so its DAM die already sharpens BOTH a swing and a shot -- the die is
    // retuned to a clear ~+10 with a little variance (was 8+2d8 ~17, melee-heavy).
    { "Ring of damage ", Ring, COLOR_CYAN, 7, false,
      "0", "7..14", "0", "0", "1", "0", "0", "333..480",
      "Not only does it look great, but it lets you hit harder with both melee AND ranged\n"
      "attacks -- blade and bow alike." },
    // (Mjolnir retired here in batch 106, owner: "remove mjolnir entirely". Its storm
    // giant guardian, wall-shatter, and half-armor blows all left with it.)
    { "Sting ", Weapon, COLOR_BLUE, 8, false,
      "5..8", "22..32", "0", "3", "4", "5", "0", "352..450",
      "A magical, elven blade, it glows blue when orcs are near." },
    { "Fingerless gloves ", Gloves, COLOR_GREEN, 40, false,
      "3..5", "0", "0", "2..4", "2", "0", "0", "9..12",
      "Put these on and you'll be bad like Michael Jackson." },
    // Batch 78 (owner): the well-rounded jewel -- 10-15 to Acc/Dmg/Def, and (an amulet is
    // itemBoostsRanged) that DMG die feeds both a swing AND a shot, so "10-15 attack" and
    // "10-15 ranged" are the one die. Its SPEED base feeds ALL THREE paces alike (+2..+4, a
    // whole-body blessing baked per run -- a deliberate by-name exception to one-die-one-pace).
    // b478 (owner round-36): the fused Heart's new equip line -- damage 20+1d10, defense 10+1d10,
    // evasion 20+1d10, and (baked per run in builtinItems) attack speed 3+1d3 + ranged speed 3+1d3
    // (NO move speed -- speedBoosts* exclude it; the recompute by-name branch splits speed->arm,
    // special->draw like the Cloak). Weight is deliberately HEAVY (a king's ransom of diamond drags
    // the pack). The speed/attr StatRange below are placeholders overwritten by the bake.
    // b723 (OWNER's own tuning, round 63): weight 120 -> 24. The "king's ransom drags the pack"
    // read was costing the wearer a whole build's worth of carry for one amulet -- 24 puts it in
    // line with the other neck pieces, and the Heart's cost to the player is now the TRADE, not
    // the load.
    { "The Heart of the Ocean ", Amulet, COLOR_BLUE, 10, true,
      "0", "21..30", "21..30", "11..20", "24", "4", "5..7", "2000",
      "A 56 carat diamond was originally owned by Louis XVI and cut into a heart\n"
      "shape after the French Revolution.  Last known whereabouts: Bottom of the\n"
      "Atlantic Ocean (thanks, Rose).  Little did she know, it's imbued with\n"
      "fantastic magical powers!" },
    { "Cheeseburger ", Food, ORANGE_PAIR, 60, false,
      "0", "0", "0", "0", "1", "0", "17..25", "13..18",
      "A real American cheeseburger with fresh lettuce, juicy tomato, tangy onions,\n"
      "and of course, 1 pound of delicious beef. Tony Stark would be enthralled." },
    { "Dubious food ", Food, COLOR_GREEN, 57, false,
      "0", "0", "0", "0", "4", "0", "-24..25", "7..10",
      "Ok, who threw the molduga entrails into the cooking pot?! This meal doesn't\n"
      "look appetizing but if you bite it the right way you may just get a lucky\n"
      "stomachfull that'll actually stay in your body." },
    { "Chicken noodle soup ", Food, ORANGE_PAIR, 37, false,
      "0", "0", "0", "0", "1", "0", "35..55", "54..79",
      "Mom's chicken noodle soup - sure to heal all your worries and pain away." },
    // b362 (owner): the jug's SPEED die is a permanent +2 to ALL THREE paces on completion
    // (permaSpeed; halved like everything else when the tablecloth drinks its share).
    // b744 (owner round-63 #22): OR give it to Partner Pikachu ('a' -> feed). He takes it at the
    // partner's usual DOUBLE value across every line -- ceiling +CHUG_PIKA_MAXHP, +CHUG_PIKA_DMG
    // on every bolt, CHUG_PIKA_DEF cut off every blow -- permanently, and sets off one massive
    // discharge on the spot. It is the one potion-class item on his menu.
    { "Chug Jug ", Food, COLOR_CYAN, 10, true,
      "0", "15", "0", "15", "24", "2", "302..500", "1004..1400",
      "Here's to Lazarbeam, he's true blue\n"
      "He's a pisspot through and through\n"
      "He's a bastard so they say\n"
      "Meant to go to heaven but he went the other way\n"
      "He went down, down, down, down\n"
      "Sip, SIP, SIPPPP!!!!!!" },
    // Batch 209 (owner spec): the Infinity-Enchanted Bow is reforged as the PIXILATED
    // CROSSBOW. Featherlight (weight 1), range 12, draw 7, damage 40+2d5; it SPENDS ammo
    // like any bow (b215 -- the infinite-ammo magic is gone). Its runes raise the
    // enchanting table ('&') in the ARRIVAL room of the floor it was found on (b213).
    // Placing it on the book offers PIERCING IV (lane-pierce, 5 bodies) or
    // MULTISHOT (a 3-bolt fan, one ammo); either enchant sets the draw to 16. All of its
    // dialogue reads BLUE (owner). The item's dice/description mutate at the table and
    // both are saved with the pack copy.
    // Batch 265 (owner: "I meant it should end up at 16, not give +16"): the draw die is a
    // clean +6 -> attack speed 16 (the enchant no longer bumps it past that). Its PRELOAD
    // racks a bolt, halving the NEXT shot's draw (crossbowPreloaded; colored readout).
    // b726 (owner round-63 #3): the preload moved off 'a' to 'l' in the 'r' ranged prompt.
    { "Pixilated Crossbow ", Ranged, COLOR_BLUE, 10, true,
      "0", "42..50", "0", "0", "1", "6", "0", "1003..1150",
      "A strange pixelated crossbow that shimmers purple, with a line of strange\n"
      "runes carved along the stock. 'l' at the 'r' prompt preloads a bolt -- the\n"
      "next shot looses at half the draw." },
    // (Batch 175, owner picked option C: "a sling" DELETED -- strictly dominated by the
    // shortbow on every axis (dmg 1-3 vs 3-6, acc ~5 vs ~13, draw +0 vs +4, both cheap and
    // common); its stone pouch went with it. AMMO_STONE machinery stays for save layout.)
    // Two-type speed: a bow's SPEED die is its DRAW speed (attack speed) -- quick bows nock
    // fast, the crossbow's windlass is a real negative you crank between every shot.
    // Batch 87 (owner): the entry bow's niche is now the FASTEST draw of any bow (+2 -> +4) --
    // cheap, quick, and weak. It out-looses everything but out-damages nothing.
    { "Shortbow ", Ranged, COLOR_YELLOW, 35, false,
      "3..6", "10..16", "0", "0", "2", "4", "0", "37..55",
      "A compact recurve bow of horn and sinew. The quickest thing here to nock and\n"
      "loose -- and the weakest. Easy to carry, easy to outgrow." },
    // Batch 87 (owner): the budget SNIPER. Longest wood-bow reach (RANGE_CAP_LONGBOW 8->9) and a
    // hard-hitting shaft (~22), PAID for at the draw -- a real -1 draw die (it had been a neutral 0)
    // makes it slow to loose. Range and power up front, tempo behind. The recurve is now its mirror
    // image: fast and close where this is slow and far.
    // b640 (owner round-52): the buffed bow of the pair -- accuracy 4-7 -> 5..8 and damage
    // 17-27 -> 20..32, a real war bow rather than a longer shortbow. RRTY 22 -> 14 (~47%), between
    // the recurve above it and the composite warbow below.
    { "Longbow ", Ranged, COLOR_GREEN, 14, false,
      "5..8", "20..32", "0", "0", "4", "-1", "0", "92..110",
      "A tall yew warbow. It takes a strong arm and a long, deliberate pull to draw --\n"
      "slow between shots -- but the arrows hit hard and fly true across the whole\n"
      "room, reaching farther than any other wood." },
    // Batch 78 (owner: "6 ranged attack speed... you only get to fire it once"): the windlass
    // draw penalty eases -4 -> -2 (rng speed ~6 -> ~8) so it fires more than once before a
    // charging foe closes -- still the slowest bow, still heavy.
    // History: the NAIL (b207 lane-pierce), then OVERWATCH (b382 set-a-watching-bolt). b568
    // (owner round-45 #38): its identity is the PRELOADED bolt now -- 'l' at the 'r' prompt racks
    // a bolt into the windlass so the next shot looses at half the draw (crossbowPreloaded, the
    // Pixilated Crossbow's trick, now shared; b726 moved the key off 'a'). Repriced OUT of the prize band (300 -> ~240): the TOP
    // non-prize bow -- the slowest, heaviest, hardest-hitting wood-or-steel a run can find.
    // b640 (owner round-52): "Heavy crossbow is also somehow gated to floor 6-9 despite not being
    // in the prize class, make it so that it can appear at floor 4 and above." Two things pushed
    // it deep: its POWER gate (answered for the whole class by RANGED_DAMAGE_POWER_PCT) and its
    // PRICE, which sat just under the prize line and still gated it to 5+ -- 227-255 -> 180..215.
    // RRTY 16 -> 12 (owner: 30-35%).
    { "Heavy crossbow ", Ranged, COLOR_CYAN, 7, false,
      "6..8", "31..46", "0", "0", "12", "-2", "0", "180..215",
      "A steel-limbed crossbow with a windlass. It hits harder than any bow a\n"
      "run can buy or find outside a prize hoard -- and it is murder to crank.\n"
      "'l' at the 'r' prompt racks a bolt into the windlass ahead of time: the\n"
      "next shot looses at HALF the draw. Slow to reload and heavy on the march, it rewards the\n"
      "archer who sets up before the fight comes to them." },
    // Batch 78 (owner: "too much ammunition"): stack counts trimmed ~30% (arrows ~21->~15,
    // bolts ~17->~11, stones ~29->~19), paired with the AMMO_FLOOR_PCT / AMMO_SECOND_PCT cuts.
    { "Bundle of arrows ", Ammo, COLOR_YELLOW, 27, false,
      "0", "0", "0", "0", "2", "0", "5..10", "62..80",
      // b501 (owner round-38): floor arrows come in a 5-10 range now (SPECIAL 10+1d10 -> 4+1d6,
      // rolled per pickup in addAmmo). ~halves the old ~15 stack; the shop's SHOP_ARROW_QTY is
      // unchanged, so the reliable top-up still stocks a fuller quiver.
      "A tied bundle of fletched arrows. Feeds any bow." },
    { "Quiver of bolts ", Ammo, COLOR_CYAN, 26, false,
      "0", "0", "0", "0", "3", "0", "9..14", "31..40",
      "A quiver packed with short, heavy crossbow bolts." },
    // b784 (owner round-75: "remove knives and the bandolier entirely"): the bandolier, the
    // brace, and the ground-marker knife are GONE from the catalog (b330's reforge and b445's
    // overhaul with them). AMMO_KNIFE itself stays a retired enum slot like AMMO_STONE.
    { "Buckler ", OffHand, COLOR_WHITE, 45, false,
      "0", "0", "0", "0", "3", "0", "0", "32..46",
      "A small round shield strapped to the forearm. Light and dependable: raise\n"
      "it ('s') and it takes the sting out of the next blow -- but it's small, so it\n"
      "guards only the one tile you brace it toward, straight ahead." },
    { "Iron sword ", Weapon, COLOR_WHITE, 40, false,
      "3..6", "11..14", "0", "0", "7", "0", "0", "62..100",
      "A plain but well-forged iron sword. A reliable step up from a dagger." },
    // Batch 85 (owner: "healing ration costs less than chicken noodle soup while doing more
    // healing"): it heals ~53 to the soup's ~45, so it must not undercut the soup's ~66 value --
    // value 24+1d10 (~29) -> 70+2d10 (~81). Rarer (RRTY 16 < 37), bigger heal, higher price.
    { "Porterhouse steak ", Food, ORANGE_PAIR, 16, false,
      "0", "0", "0", "0", "2", "0", "43..64", "72..90",
      "This delicious piece of prime meat somehow looks and smells fresh-cooked\n"
      "-- your stomach rumbles just being in its vicinity. It'll fill you up and\n"
      "give you lots of fresh energy." },
    // b370: VAL 45+2d10 (~56) -> 100+2d10 (~111) -- the hand-shift table that held it off
    // floor 1 is retired; the VAL die is the dial, and a doubled sight radius is worth it.
    { "Bright lantern ", Light, COLOR_YELLOW, 25, false,
      "0", "0", "0", "0", "3", "0", "3", "102..120",
      "A brass oil lantern with a clean glass chimney. It throws a steady, generous\n"
      "pool of light -- far better than a guttering torch, and it cuts both ways:\n"
      "carrying it, you are a lamp in a dark room. Anything with a clear line to you\n"
      "picks you out as far away as you could pick it out, however dim its own eyes." },
    { "Leather jerkin ", Armor, COLOR_YELLOW, 45, false,
      "0", "0", "2..3", "6..8", "4", "0", "0", "19..28",
      "A simple boiled-leather vest. Light protection, but better than nothing." },
    { "Worn cap ", Helmet, COLOR_GREEN, 45, false,
      "0", "0", "0", "2..3", "1", "0", "0", "11..16",
      "A battered padded cap. It has seen better days, but it'll turn a glancing blow." },
    { "Rusty shortsword ", Weapon, COLOR_WHITE, 50, false,
      "2..4", "4..5", "0", "0", "3", "0", "0", "23..32",
      "A pitted, rust-flecked shortsword. Inelegant, but it still has an edge." },
    { "Chipped hatchet ", Weapon, COLOR_WHITE, 50, false,
      "4..5", "3..4", "0", "0", "2", "0", "0", "21..28",
      "A woodsman's hand-axe with a bite taken out of the blade. It splits kindling,\n"
      "knuckles, and -- held steady -- most things between the two. Light and true\n"
      "where a rusty sword is neither." },
    // Batch 66 (owner: it dominated depth 3-4 once weight stopped dragging the sword arm):
    // the mace now PAYS for its skull-ringing in its own arm -- an explicit -2 swing-speed
    // die (weapon StatRange feed attack speed alone) and heft 8 -> 12 on the march.
    { "Steel mace ", Weapon, COLOR_WHITE, 30, false,
      "3..4", "13..21", "0", "0", "12", "-2", "0", "87..105",
      "A heavy flanged mace. Crude, and slow to bring around -- but every blow\n"
      "rings a skull like a bell: a STAGGERED foe reels through its next two\n"
      "actions at half pace, and you get the beats it loses." },
    // Batch 208 (owner: the round-10 ronin landed TWO hits all fight against it; "increase
    // its power tier" over nerfing): at 71g/RRTY 28 it was the second-cheapest shield in the
    // game carrying the buckler's block PLUS a ~27-point braced dodge die and the jar-on-read.
    // Same stats, real price: value 60->250 band, RRTY 28->14. Batch 232 (owner): 250 -> 225
    // with the dragonscale -- both braced-shield specialists sit JUST under the prize band
    // now that the artifact owns a floor's prize slot (b221/b204).
    // b283 (owner): price 225+2d20 -> ~200 -- comfortably below the prize band.
    { "Shield of the mind's eye ", OffHand, COLOR_CYAN, 17, false, // b639: RRTY 14 -> 24 (owner: 60-64%)
      "0", "0", "22..32", "0", "12", "0", "0", "192..210",
      "A tall teardrop shield with an unnerving inverted eye painted on it. Braced\n"
      "('s') it takes the sting out of what lands, and the eye reads blows before\n"
      "they fall -- many that had no business missing simply slide wide of you\n"
      "altogether." },
    // Batch 78 (owner: "give hunter's bow decent attack speed and accuracy"): acc 6->8 and
    // draw 1->3 (matches the recurve's snap) -- the reliable mid-tier bow it was meant to be.
    { "Hunter's bow ", Ranged, COLOR_GREEN, 30, false,
      "9..12", "13..18", "0", "0", "2", "3", "0", "67..85",
      "A well-kept hunting bow of layered ash, strung for the killing shot: it\n"
      "draws quick and true -- steadier and harder-hitting than the plain shortbow." },
    { "Filet mignon pho ", Food, COLOR_RED, 10, false,
      "0", "0", "0", "0", "1", "0", "74..110", "74..112",
      "Only the best from a doating asian mother. Beef-bone broth made over two\n"
      "days, fresh bean sprouts and herbs, perfectly prepared rice noodles, and\n"
      "the crowning jewel -- thin-sliced filet mignon, ready to be cooked in the\n"
      "simmering broth." },
    // Batch 211: the ring trio reads mono-stat now -- speed ring, damage ring, and this,
    // the DEFENSE ring (its dodge rider fed the "balanced by default" drift; the def die
    // grows to compensate).
    { "Ring of protection ", Ring, COLOR_WHITE, 8, false,
      "0", "0", "0", "18..27", "3", "0", "0", "333..480",
      "A heavy signet ring etched with a warding sigil. It turns aside blows that\n"
      "would otherwise find their mark." },
    { "Phosphorescent lantern ", Light, COLOR_CYAN, 10, false,
      "0", "0", "0", "0", "2", "0", "5", "122..160",
      "A sealed glass globe of softly glowing algae. It never burns out and throws a\n"
      "wide, cool light across the halls -- and the cold glow clings to whatever it\n"
      "touches. Everything alive inside your light shows through the rock around it,\n"
      "so nothing in the pool can put a wall between you and it." },
    // b638 (owner round-52): filling the gap under the circlet -- a little more of both its
    // stats (dodge 5-9 -> 6..10, def 4-6 -> 5..8) and a good deal rarer (RRTY 26 -> 17, ~55%).
    { "Winged helm ", Helmet, COLOR_CYAN, 13, false, // b796: EVA 6..10 -> 8..12 (the dodge lift)
      "0", "0", "8..12", "5..8", "3", "3", "0", "151..170",
      "A burnished steel helm with a pair of hawk's wings at the temples. Light\n"
      "enough to keep your head moving in a fight." },
    { "The Kappala ", Helmet, COLOR_RED, 10, true,
      "0", "11..20", "0", "17..25", "5", "0", "0", "1002..1200",
      // b778 (owner round-72 #6): the stain's usable window went from one action to three.
      "It thirsts for blood... but it must TASTE it. A foe felled at your side\n"
      "feeds the rage; one dropped at range only spills -- a red stain on the\n"
      "stones, cooling slowly. Cross it before it dries and nothing is wasted.\n"
      "In its wearer's hands every cruel stroke cuts crueler still." },
    { "Chainmail hauberk ", Armor, COLOR_WHITE, 32, false,
      "0", "0", "0", "11..17", "14", "0", "0", "122..160",
      "A knee-length shirt of riveted steel rings. Solid protection at the cost of\n"
      "a little speed." },
    // b286 (owner: "why is steel breastplate prize class?"): its 220+3d20 expected value
    // (~251) crossed HIGH_VALUE_RRTY 250, so plain steel drew the pink and ate prize
    // slots. Repriced to ~186 -- solidly mundane. b347 (owner: "scalemail and steel
    // breastplate are too similar"): the breastplate is now the PONDEROUS tank plate --
    // def up 17->19+2d5 (~24 vs the scale's ~21), but weight 14->16, SPEED -2 on the
    // march (Armor routes to the feet) and SPECIAL -1 on the sword arm (by-name split in
    // recomputePlayerSpeed). The scale keeps flex (its toll is -3 dodge, no speed drag).
    // b466 (owner round-35: "lowers evasion, attack speed AND movement speed for only
    // pretty-good defense -- not worth it"): the breastplate was triple-taxed. Drop the
    // sword-arm drag (SPECIAL -1 -> 0 -- a cuirass guards the torso, not the swing) and
    // bump def 19->21+2d5 (~26). It stays the PONDEROUS plate (weight 16, SPEED -2 on the
    // march, which still costs a little evasion via b291) -- but the toll is one axis now,
    // and the highest mundane def a run can wear short of the warden's bulwark (~31/wt 22).
    { "Steel breastplate ", Armor, COLOR_CYAN, 13, false, // b635: RRTY 22 -> 17 (owner: 55-60%)
      "0", "0", "0", "23..31", "16", "0", "0", "187..215",
      "A rigid cuirass of hammered steel plate. It shrugs off blows that would\n"
      "gut a lesser man, and you feel every pound of it -- your stride shortens\n"
      "under the steel, though your arms swing free of the weight." },
    // b643 (owner round-52) renamed this one "armor with Drake's likeness"; b766 (owner round-67
    // #6) puts the name back -- the drake was meant for the PLANTED plate below, not for the
    // heavy slab. The drake imagery goes with the name; what stays here is the wall.
    { "Warden's bulwark ", Armor, COLOR_CYAN, 6, false,
      "0", "0", "0", "26..36", "22", "0", "0", "303..390",
      "A great slab of layered plate and boiled hide, made for men whose whole trade was\n"
      "standing in a doorway until relieved. Built to hold a line, not to run from it:\n"
      "what it costs you in speed it repays in blows turned wholly aside." },
    // Batch 233 (owner: "tower shield seems too strong for early game" -- swap their
    // positions): the kite takes the budget slot the tower held (200 -> 90, stays common)
    // and its block eases a rung (70/85 -> 65/80, through-cap 3 -> 4, Items.cpp); the
    // tower moves up to 200g/RRTY 14 as the late fortress. The kite's -8 dodge is its
    // IDLE BULK -- a shoulder-to-shin board crowds the stance even lowered (the offhand
    // rule: bulk penalties always count) -- and at 90g that cost is the point.
    { "Kite shield ", OffHand, COLOR_WHITE, 18, false, // b639: RRTY 26 -> 22 (owner: 70-75%)
      "0", "0", "-4", "0", "7", "0", "0", "92..110",
      "A tall teardrop of banded oak and iron that covers you shoulder to shin.\n"
      "Braced ('s') behind it you are a wall -- but even idle it crowds your\n"
      "stance and smothers any hope of slipping aside." },
    // b365 (owner): the gold answers in FIRE too -- a landed melee blow has a 25% chance
    // to set the attacker itself alight -- and the armor earns an 'a', WUKONG'S BLESSING:
    // a spell of remembered furnace-heat during which every attacker ignites, guaranteed.
    { "Gold-Laced Chainmail ", Armor, COLOR_YELLOW, 10, true,
      "0", "0", "12..20", "53..80", "1", "0", "4", "1500",
      "Gifted to Sun Wukong by Ao Run, the Dragon King of the West Sea, this armor\n"
      "seems to be made of billions of infintesimal links of celestial gold so\n"
      "tightly woven as to be impenetrable yet more flexible and light than cotton.\n"
      "Its lustrous brilliance reflects the smallest light to bathe your surroundings\n"
      "in a kaleidascope of gold which is sure to blind your enemies -- and the links\n"
      "still hold the heat of Laozi's furnace: blows that land on you can set their\n"
      "owners alight, and its bearer may call on the Monkey King himself ('a') to\n"
      "make that fire a promise for a time -- one your own blows carry with them." },
    { "Amulet of vigor ", Amulet, COLOR_RED, 5, false,
      "8..10", "4", "0", "7..11", "4", "0", "0", "256..320",
      "A warm garnet pendant that steadies the hand and quickens the blood. You feel\n"
      "tougher and surer with it on." },
    // Batch 75 (owner: "have jade pendant increase ranged attack speed +3"): its SPEED die is
    // a clean +3 routed to the DRAW arm by name (speedBoostsRangedAtk), not the feet -- an
    // amulet a ranged build finally wants. Its dodge/def stay; the flavor now steadies the aim.
    { "Jade pendant ", Amulet, COLOR_GREEN, 6, false, // b746: RRTY 8 -> 6, same
      "0", "0", "8..15", "7..11", "1", "3", "0", "302..400",
      "A smooth disc of carved jade on a silk cord. It seems to nudge danger aside, and\n"
      "the hand that draws a bowstring under it moves with an unhurried, certain calm." },
    { "Leather gauntlets ", Gloves, COLOR_YELLOW, 40, false,
      "4..6", "1", "0", "4..6", "1", "0", "0", "31..40",
      "Sturdy boiled-leather gauntlets. They guard the wrists and firm up your g-rip\n"
      "on a weapon." },
    // Batch 66 (owner: too punishing on BOTH speeds): weight 16 -> 8 (the march feels iron,
    // not an anvil) and the arm drag is now EXPLICIT -- a -1 speed die on the hands that
    // wield. Movement is weight's job alone since b63; since batch 68 the -1 lands on the
    // sword arm ONLY (glove StatRange no longer bleed into the bow draw), the single price the
    // owner actually signed off on.
    // b286 (owner: atk+def double-dips made tanking free -- "a lot of defensive items
    // increase attack and defense"): the damage rider shaved 5+1d3 -> 2+1d3 and the def
    // die trimmed 4+3d4 -> 4+2d4. Still armor with knuckles, no longer a free sword.
    { "Iron gauntlets ", Gloves, COLOR_WHITE, 20, false,
      "0", "7..11", "0", "3..4", "8", "-1", "0", "92..110",
      "Articulated iron gauntlets. Heavy plates over the knuckles add bite to every\n"
      "punch and turn aside grasping claws -- and slow the fist that throws them." },
    { "Gauntlets of power ", Gloves, COLOR_RED, 7, false,
      "6..9", "15..24", "0", "-13..-7", "4", "0", "0", "262..340",
      "Rune-graven war gauntlets that hum with latent strength. Your strikes land\n"
      "harder than your arms have any right to manage, though at a cost - it saps\n"
      "your very essence, rendering you vulnerable." },
    { "Traveler's cloak ", Cloak, COLOR_GREEN, 34, false, // b746: RRTY 38 -> 34, same
      "0", "0", "8..12", "2..4", "1", "0", "0", "62..80",
      "A weatherworn wool cloak with a deep hood. It keeps the chill off and makes\n"
      "you a touch harder to pin down." },
    // Batch 211: the def rider trimmed 6+2d3 -> 2+1d2 -- this is the EVASION+SPEED cloak,
    // not a third of every stat (the "balanced default" audit; identity over spread).
    // b563 (owner round-45 #24): the "dodge into extra damage" identity moved here from the
    // (removed) brigandine of burrs. A blow lost in the shadows MARKS its owner. b612 (owner
    // round-49 #2): every answer of yours into a marked foe is now a GUARANTEED CRITICAL (not a
    // separate +% rider) until it lands a blow and shakes free (Monster::burrSnagged, reused).
    // The blows that DO land have their edge dulled -- the cloak's own heavy DEF die.
    { "Cloak of shadows ", Cloak, COLOR_WHITE, 11, false,
      "0", "0", "23..26", "11..20", "1", "4", "0", "352..450",
      "A mantle of woven darkness that drinks the torchlight. A blow lost in the\n"
      "shadows is answered with a sure killing strike, and those which are not\n"
      "have their edge dulled." },
    { "Leather boots ", Boots, COLOR_YELLOW, 40, false,
      "0", "0", "2..3", "2..3", "2", "1", "0", "26..35",
      "A broken-in pair of traveling boots. Comfortable, quiet, and a little quicker\n"
      "on your feet." },
    // Batch 66 (survey): +10 dam +12 def for 71g was half the class's going rate -- 131g now.
    // b286 (owner): same atk+def double-dip shave -- the kick is 3+1d3 now (was 6+2d3).
    { "Steel-toed boots ", Boots, COLOR_WHITE, 22, false, // b636: RRTY 30 -> 23 (owner: 67-72%)
      "0", "4..6", "0", "10..14", "9", "0", "0", "122..140",
      "Heavy boots with riveted steel caps. They guard the feet and put some heft\n"
      "behind a stomping kick." },
    { "Boots of striding ", Boots, COLOR_MAGENTA, 6, false,
      "0", "0", "0", "3..4", "1", "7", "14", "332..410",
      "Supple enchanted boots that lengthen every stride. The ground slides away\n"
      "beneath you, your pack rides feather-light, and the long rhythm carries up\n"
      "through the shoulders -- your sword arm works quicker for it too." },
    // b784 (owner round-75): RENAMED from "Barbed war pike" -- the owner read "barbed" beside
    // the chaining greatswords and expected a chain; the pike RUNS THROUGH along its own line,
    // so the name now says the skewer. Every literal compare moved with it (a name is the KEY).
    { "Skewering war pike ", Weapon, COLOR_WHITE, 18, false, // b642: level with the battleaxe (~62%)
      "7..9", "18..24", "4..5", "0", "8", "0", "1", "152..190",
      "A long infantry pike whose head is made for running bodies through, asking\n"
      "both hands for its length. Precise, measured thrusts land where you aim\n"
      "them, and its committed LUNGE ('s') drives straight down its own line --\n"
      "one skewer, everything on it. It does not leap to the side; it goes THROUGH." },
    // Batch 232 (owner): 250 -> 225 expected ~246, JUST under the prize band -- the artifact
    // owns a floor's prize slot now (b221/b204), so the clamp shield steps down beside it.
    // b639 (owner round-52): the jaw shuts on ONE braced block in TWO now (DRAGONSCALE_JAW_PCT
    // 25 -> 50) -- and it turns up in fewer runs for it (RRTY 24 -> 18). VAL off the 250 line.
    { "Dragonscale aegis ", OffHand, COLOR_GREEN, 12, false,
      "0", "0", "1..5", "0", "8", "0", "0", "227..248",
      "A broad shield faced with overlapping dragon scales that close like a jaw.\n"
      "One braced ('s') block in four, the scales CLAMP whatever struck -- the\n"
      "attacker hangs caught fast, unable to move or dodge, until your next blow\n"
      "on it breaks the grip. A held foe cannot slip that blow." },
    // b561 (owner round-45): the hidden dagger REBUILT as "Gatito blade" (prize class). A patient
    // dueling off-hand: trade GATITO_TURNS blows with one foe and it reads the NEXT, turning it cold
    // (0 damage) and answering with a single PERFECT, certain crit (TurnHandler's melee-to-player
    // path). Its evasion die keeps you light (it fills no hand); no 's' stab -- the counter IS the
    // trick. Value pushed into the prize band (~301).
    // b604 gave it the old dagger's offence as a rider on the PRIMARY weapon; b710 (owner round-60
    // #1) corrects that misreading -- the blade is the hidden dagger exactly, plus the counter. Its
    // 's' stab is its own quick attack (HIDDEN_DAGGER_TIME_PCT) and the first stab that lands on any
    // given body is a sneakstrike (per-foe hiddenDaggerOpened, armed in the off-hand stab path).
    // The main weapon gets nothing from it.
    { "Gatito blade ", OffHand, COLOR_CYAN, 7, false,
      "0", "0", "7..15", "2..11", "5", "0", "0", "282..320",
      "A whisper-light dueling blade named for a cat's patience. Its stab ('s') is\n"
      "quick as a paw, and the first one to find any given throat finds it unguarded.\n"
      "Trade blows with one foe long enough and it learns the rhythm -- then it turns\n"
      "the next strike cold and answers with a single, certain, perfect cut. It fills\n"
      "no hand; you stay light on your feet behind it." },
    { "Circlet of focus ", Helmet, COLOR_CYAN, 16, false, // b638: RRTY 26 -> 23 (owner: -5%)
      "14..20", "3..4", "0", "3..4", "2", "0", "0", "142..170",
      "A thin silver band set with a single clear stone at the brow. Wearing it,\n"
      "your aim sharpens and every opening shows itself -- your blows land truer\n"
      "and bite deeper." },
    // b562 (owner round-45 #22/#28): the fox-cloak reborn as an ELVEN cloak. Its swiftness is
    // an ARM quickness now, not footwork -- the SPEED die feeds BOTH the sword arm and the DRAW
    // (speedBoosts* by-name), so the grace speeds melee AND ranged strikes alike. Buffed a notch
    // to sit between the suspenders and the reaper's shroud, and made as rare as a ring/amulet
    // (RRTY 24 -> 18) -- cloaks should be uncommon finds.
    { "Elven cloak ", Cloak, COLOR_YELLOW, 10, false, // b796: EVA 6..12 -> 9..14, RRTY 8 -> 10 (the dodge lift)
      "0", "0", "9..14", "0", "1", "4", "0", "231..240",
      "A shimmering grey-green mantle woven in Lothlorien. Its wearer blurs into\n"
      "leaf and shadow, and its uncanny grace quickens every strike alike --\n"
      "sword and bow both answer a beat sooner." },
    // Batch 68 (owner: "a LOT of stat buffs" -- the speed split had silently doubled its +4
    // die across both arms): the routing fix returns the die to the sword arm alone, and the
    // accuracy comes down 9+1d4 -> 6+1d4 -- still the sharpest glove in the game, no longer
    // the best glove at everything for 130g.
    { "Gauntlets of the duelist ", Gloves, COLOR_CYAN, 18, false, // b637: RRTY 26 -> 21 (owner: 67-72%)
      "11..15", "2..3", "0", "3..4", "1", "3", "0", "132..140",
      "Supple fencing gauntlets with reinforced cuffs. They steady your strikes\n"
      "and free your wrists for the kind of quick work that wins a duel -- your\n"
      "blade moves between guards faster than the eye tracks it." },
    // b635 (owner round-52): "decrease scalemail weight to 5, increase defense to 16..20 and
    // decrease occurence to ~42%" -- the flexible middle ground is genuinely light now, and
    // guards as well as a breastplate's lower end. It stays the dragonscale SET's other half.
    { "Scalemail cuirass ", Armor, COLOR_WHITE, 9, false,
      "0", "0", "-5", "16..20", "5", "0", "0", "172..210",
      "A torso of fine interlocking scales over a padded backing. Real protection\n"
      "that still lets the body flex -- a fighter's middle ground between leather\n"
      "and a rigid breastplate." },
    // Batch 211: the top damage blade takes the mace's treatment -- an explicit -2 swing
    // die. It out-hits everything; now the plain greatsword is the TEMPO big blade and
    // this is the slow colossus (damage-focus with a cost, not a strict upgrade).
    // b283 (owner): damage 27 -> 37 -- the slow colossus should hit like one.
    { "Obsidian greatsword ", Weapon, COLOR_WHITE, 8, false,
      "3..5", "50..64", "0", "0", "13", "-2", "0", "402..500",
      "A two-handed slab of volcanic glass on a blackened steel core. It has no\n"
      "finesse and wants none -- one committed swing, brought around slowly\n"
      "enough to argue with, does the arguing for you." },
    // Batch 232 (owner): 125 -> 200 -- the round-11 comparison shopping (vs the quicksilver
    // saber's prize price) showed this axe was the best blade value in the catalog by far.
    // b457 (owner round-34: "supposed to be strong but fairly unreliable ... still really
    // reliable"): its accuracy was already ~2, but with 0-evasion monsters it never whiffed. Now
    // that mid/high foes dodge (b456) and its accuracy is ZEROED, the axe genuinely misses a
    // nimble, alert target -- it cuts nothing off their dodge -- while the damage die widens
    // (7+4d7 ~11-35 -> 5+4d9 ~9-41) so a landed blow can fell a tree. The gamble is real again.
    // b515 (owner round-41: "increase bearded battleaxe damage by 5 and give it negative 10
    // accuracy"): dam base 5->10 (5+4d9 ~9-41 -> 10+4d9 ~14-46, mean ~30) and accuracy 0 -> -10.
    // The gamble sharpens both ways -- it whiffs a nimble, alert foe harder than ever, but a
    // landed blow now genuinely fells trees. The wildest arc in the catalog.
    { "Bearded battleaxe ", Weapon, COLOR_YELLOW, 17, false,
      "-10", "14..46", "0", "0", "13", "0", "0", "202..240",
      "A broad-bladed axe whose trailing beard hooks shields aside. It offers no\n"
      "finesse -- a wild, heavy arc that a quick foe reads and slips. But when it\n"
      "lands: a glancing scrape or a tree-felling blow, nothing in between." },
    // Batch 85 (owner): the hooked cleaver is RETIRED -- its only trick was a torn guard, and
    // that guaranteed-accuracy niche now lives on the shield of the mind's eye's braced swings.
    // b560 (owner round-45): the gambler's silks REBUILT as "Roman breastplate". +15 flat melee
    // damage, and its DEFENSE is HALF the player's resulting melee value -- calculateDamageToPlayer,
    // the sidebar Def, and inspect all add expectedMeleeDamage/2 when it is worn; other items'
    // defense stacks on top. "The best defense is superb offense." The old DOUBLE-OR-NOTHING amp
    // (GAMBLER_*) is gone.
    // b604->b605 (owner round-48 #4): the flat melee bonus nerfed 15 -> 8 (its DEFENSE still IS
    // half the resulting melee, so a lower attack line also trims the derived guard a touch).
    // b635 (owner round-52): "increase roman breastplate weight to 10, increase damage to 10..14
    // and decrease occurence to ~35%". Its guard IS drawn from the melee it grants, so the heavier
    // plate and the bigger swing raise both halves at once -- and it now costs real stride.
    // b729 (owner round-63 #6): "nerf roman breastplate defense to 1/3 of attack" -- the divisor
    // moves 2 -> 3 (ROMAN_DEF_DIVISOR). Every buff the plate's own damage line ever took was
    // being paid back to it a second time as guard; a third breaks that compounding loop.
    { "Roman breastplate ", Armor, COLOR_YELLOW, 7, false,
      "0", "10..14", "0", "0", "10", "0", "0", "207..245",
      "Ancient battle armor from one of the most influential empires in history.\n"
      "They thought the best defense is superb offense -- so this cuirass turns\n"
      "a share of your own striking power into the guard that keeps you standing." },
    // Batch 112 (owner): priced up 150+2d20 (~171) -> 250+2d20 (~271) -- the damage line
    // was prize-grade at a mid-shelf price. Its batch-99 +2 gate shift drops to 0 below:
    // the higher VALUE now does the depth-pushing on its own (value gate ~6).
    // b638 (owner round-52): "make berserker's helm -15 accuracy and 18..22 damage" -- the haze
    // is a real trade now, the biggest mundane damage line in the slot for the worst aim in the
    // catalog. RRTY 24 -> 7 puts it just under the headhunter's helm, above the prize helms.
    { "Berserker's helm ", Helmet, COLOR_RED, 5, false,
      "-15", "18..22", "0", "4..6", "3", "0", "0", "207..245",
      "A snarling iron half-mask that stinks of old rage. The red haze it pours into\n"
      "your eyes puts murder behind every blow and takes the careful aim out of it." },
    // b576 (owner round-45 #33): the melee DAZZLE rider is retired (it overlapped the Gold-Laced
    // Chainmail's flash). Its identity is REFLECTING PROJECTILES now -- braced toward an archer,
    // a shot bounces off the mirror and flies back to strike the shooter whole (archerTryShoot).
    // The flat melee block and the all-sides cover stay.
    { "Mirrored greatshield ", OffHand, COLOR_CYAN, 5, false,
      "0", "0", "0", "0", "9", "0", "0", "292..370",
      "A convex round of silvered steel polished to a flawless sheen. Braced ('s')\n"
      "its curve guards every side at once -- and any arrow or bolt that meets the\n"
      "mirror is thrown straight back at the archer who loosed it, to strike them\n"
      "for exactly what they meant for you. Face the shooter, and their aim is\n"
      "their undoing." },
    // Batch 312 (owner: "I don't like there being three prize-class bows"): left the prize
    // band, value ~371 -> ~226 (max roll 240 < HIGH_VALUE_RRTY 250, the b301 rule). b346
    // (owner: "stronger but less ranged than longbow"): the b312 punch trim is repaid --
    // 17+2d8 back to 21+2d8 (~30) -- and the reach pays for it instead:
    // RANGE_CAP_COMPOSITE_WARBOW 9 -> 7 (longbow 9). The niche split: the longbow is the
    // far-reach sniper, the warbow the mid-range precision hammer (crit rider kept).
    // b419 (owner round-32: both winning runs carried a shop-bought warbow from d4 to the
    // boss, out-hitting AND out-drawing the prize stormcaller): dam ~30 -> ~27 and the +1
    // draw die goes -- an ordinary bow shouldn't out-race the prize shelf. Crit 12 stays.
    // b567 (owner round-45 #38): the heavy crossbow becomes the top NON-prize bow, so the warbow
    // steps down under it -- damage ~27 -> ~22 and value 210 -> ~185 (a solid mid bow, no longer
    // the near-prize benchmark). Its aim-crit identity stays.
    { "Composite warbow ", Ranged, COLOR_MAGENTA, 7, false, // b640: RRTY 12 -> 10 (owner: 35-40%)
      "6..9", "20..24", "0", "0", "3", "0", "0", "177..199",
      "Horn, sinew, and heartwood laminated under a master's press. It throws a\n"
      "heavy shaft FLAT and HARD -- harder than any wood bow -- but the flat cast\n"
      "dies sooner than a longbow's arc. Its perfect balance turns good aim into\n"
      "killing precision: shots from it find the gaps in a guard far more often\n"
      "than they should." },
    // Batch 105 (owner: "strictly worse than berserker's helm despite being rarer and
    // prize-class -- nerf helm or buff crown"): buffed the crown. It now matches the helm's
    // whole damage line WITHOUT the -5 aim tax, and out-armors it -- the clean upgrade a
    // 2x-price prize should be. (Playtest 4: helm 4308 worn turns, crown 476.)
    // Batch 211 (the balanced-default audit): the "clean upgrade at every stat" now pays
    // a -2 SWING die (helmet speed routes to the sword arm) -- command weighs something.
    { "Warlord's crown ", Helmet, COLOR_YELLOW, 8, false,
      "7..10", "10..16", "0", "12..18", "4", "-2", "0", "302..380",
      "A war-helm ringed with a band of battered gold, taken from a king who led\n"
      "from the front. It steadies the hand, hardens the skull, and lends your\n"
      "blows the weight of command -- all of that gold rides your temples, and\n"
      "the sword arm feels it." },
    { "Lantern of revealing ", Light, COLOR_CYAN, 12, false,
      "0", "0", "0", "0", "2", "0", "5", "312..390",
      "A cold white flame that casts no shadow. Nothing keeps a secret inside it: a\n"
      "disguise comes apart, a thing that had gone invisible is simply standing\n"
      "there, and a killer wrapped in stolen dark is only a killer. Step out of the\n"
      "pool and every trick works again." },
    { "Smoke bomb ", Food, COLOR_WHITE, 26, false,
      "0", "0", "0", "0", "1", "0", "0", "72..90",
      "A clay sphere packed with alchemical ash. Dash it at your feet and the world\n"
      "loses you completely for a few breaths -- long enough to slip away, reload,\n"
      "or choose a better place to die. Your own attack scatters the cover." },
    // b790 (owner round-75 #15, the informativeness pass): "a few breaths" undersold a real
    // stretch of fighting, and nothing said WHAT quickens. Still story-shaped, per the ask.
    { "Draught of swiftness ", Food, COLOR_CYAN, 20, false,
      "0", "0", "0", "0", "1", "0", "0", "102..130",
      "A stoppered vial of quicksilver fizz. It goes down like lightning, and for a\n"
      "good stretch of a fight your legs and both arms move a beat ahead of the\n"
      "world -- more steps, more swings, more shots, while the dungeon wades\n"
      "through honey." },
    // Batch 210 (owner: more tactical consumables in the swiftness/smoke family) -- both
    // ride the same 10-action window; useFoodItem branches by name, PC timers tick beside
    // hasteTurns, and the hotpot's bank refuses them like the other utility "foods".
    { "Stoneskin draught ", Food, COLOR_WHITE, 18, false,
      "0", "0", "0", "0", "1", "0", "0", "112..130",
      "A gritty gray sludge that tastes of quarry dust. For a few breaths after it\n"
      "goes down, blows land on you like chisels on bedrock -- chips, where there\n"
      "would have been wounds." },
    // b783 (owner round-75): the old line ("you are always slightly to the left of wherever
    // the blow was going") promised EVERY blow; the philter is a strong lean, not a ghost.
    { "Quicksilver philter ", Food, COLOR_CYAN, 18, false,
      "0", "0", "0", "0", "1", "0", "0", "112..130",
      "A bead of living silver rolling in a glass vial. Drink it, and for a short\n"
      "while many a blow meant for you finds only the place you just were. The\n"
      "silver leans you aside -- it does not promise, and the heaviest hands still\n"
      "find their mark." },
    // Batch 232 (owner: "needs a small-ish buff to be worthwhile in the midgame rather than
    // as a niche counter to packs"): 17 -> 24 base (avg ~26 -> ~33). The TEMPO big blade
    // (b211) now out-hits one-handers enough to pay for the empty off-hand even 1-on-1;
    // the sweep stays its pack party-piece, not its whole reason to exist.
    { "Greatsword ", Weapon, COLOR_WHITE, 15, false, // b642: level with the quicksilver saber (~46%)
      "4..6", "35..47", "0", "0", "15", "0", "0", "202..240",
      "Six feet of tempered steel that asks for both hands and repays them in\n"
      "kind. There is no room left for a shield, and no need for one. A swing\n"
      "this heavy CRUSHES THE GUARD aside -- half as easy to slip as any\n"
      "one-handed blow (every true two-hander shares this)." },
    // b727 (owner round-63 #4): both of its reaching attacks answer 's' now -- the lunging
    // THRUST (which had been on 'a' since batch 47) and the CRIPPLING BLOW. 'a' is artifacts.
    // b820 (owner round-80 #6: "decrease halberd range by 1"): the pierce ATTR was 2..3, and
    // it is the haft's LENGTH -- playerThrustRange is 1 + attr.hi(), so the 's' thrust reached
    // four tiles and the ordinary bump ran its lane attr cells deep. One notch off both ends
    // (1..2 -> a three-tile thrust) rather than a special case in the range function: the
    // number the player feels and the number the catalog states have to be the same number.
    { "Halberd ", Weapon, COLOR_WHITE, 8, false,
      "5..7", "20..30", "6..8", "0", "14", "0", "1..2", "287..345",
      "Axe, hook and spearpoint on one long haft. Held in both hands it is a\n"
      "moving wall -- the blade takes, and the shaft turns away what answers.\n"
      "'s' picks its reach: a driving THRUST at a foe you mark, spitting\n"
      "everything on the line out to its full length, or the hook's CRIPPLING\n"
      "BLOW on a foe one tile off, which hobbles what it bites." },
    // Batch 83 (owner): the katana blade is this DAMAGE die (75+3d5, ~84); the wakizashi rolls a
    // separate hardcoded 45+3d5 in daishoBladeDamage -- NOT the SPECIAL slot, which meleePierce
    // would read as a pike/halberd pierce, so SPECIAL stays 0. Its 's' is the CROSSING SLASH.
    { "Miyamoto's Daisho ", Weapon, COLOR_CYAN, 10, true,
      "9..12", "78..90", "5..8", "0", "4", "2", "0", "1103..1340",
      "The paired blades of a nameless master: Kanesada, the katana, and\n"
      "Kunihiro, the wakizashi. The niten ichi-ryu fights in TWO TEMPOS -- bump\n"
      "a foe and the blades take turns: a quick wakizashi JAB, then a slow, heavy\n"
      "katana CUT, over and over, so the pair strikes oftener than any one blade\n"
      "could. Arrows fall from the air, half-cut; no ambusher's opening blow finds\n"
      "you unguarded. BRANDISH ('s' + direction) the CROSSING SLASH: both blades\n"
      "cross one foe as a single, unblockable, certain cut." },
    // b575 (owner round-45 #42): the Double-Step Boots reborn as Sonic's Blue High-Tops.
    // b750 (owner round-65): the speed PIN is retired for a momentum RAMP -- two strides along one
    // line is +1 to all three paces (cap SONIC_STACK_MAX), and anything that is not a stride sheds
    // one. 'a' is still the HOMING DASH (SONIC_DASH_CRIT_PCT bonus crit) but overshoots
    // SONIC_DASH_WHIFF_PCT of the time and costs the wearer their next action.
    { "Sonic's Blue High-Tops ", Boots, COLOR_CYAN, 10, true,
      "0", "0", "9..12", "3..4", "2", "0", "0", "982..1100",
      "Bright blue high-tops with no opinion about how fast you ought to be. They\n"
      "only reward one thing: RUNNING. Every second stride along an unbroken line\n"
      "makes you quicker -- feet, sword arm and draw alike -- and a corner costs you\n"
      "nothing but the count. Stop, swing, rummage, and it bleeds back off a step at\n"
      "a time until you are merely mortal again. 'a' is the HOMING DASH: a blue blur\n"
      "straight across the room to the nearest foe in sight, striking the instant you\n"
      "arrive -- though at that speed you will sometimes go straight past. Gotta go fast." },
    // Batch 65: base damage 14+2d5 (~20) -> 10+2d4 (~15) -- the "against the ropes"
    // power-up (bonus damage on a wall-pinned foe) is paid for out of the base line.
    { "Mike Tyson's Gloves ", Gloves, COLOR_RED, 10, true,
      "6..8", "12..18", "0", "3..4", "2", "0", "0", "1053..1230",
      "Blood-red boxing gloves, still laced, still warm. Everybody has a plan\n"
      "until they get hit: whatever your punches land on is knocked clean off its\n"
      "feet - into the ropes if it is lucky, into the wall if it is not, and into\n"
      "whatever is standing behind it if the room is crowded, which puts them BOTH\n"
      "on the floor. And a boxer's feet: circle a foe, keeping your distance exactly,\n"
      "and you move like the fight is yours." },
    // Batch 87 (owner: give each bow a real reason to use/not use): the recurve is no longer the
    // do-everything bow. Its identity is the UNDODGEABLE SNAP up close (RANGE_CAP_RECURVE 6,
    // RECURVE_SNAPSHOT_MARGIN 1: no dodge within 5 of its 6 tiles), and it PAYS with reach and
    // power -- dam 17+2d6 (~24) -> 12+1d8 (~16.5), a hair over the shortbow, well under the longbow.
    // Fast to draw, short to reach, murder on a nimble foe you've let get close.
    { "Recurve bow ", Ranged, COLOR_YELLOW, 16, false, // b640: RRTY 30 -> 21, smoothing to ~60%
      "4..6", "13..20", "0", "0", "4", "3", "0", "132..160",
      "Laminated horn and sinew, curled back on itself like a question mark. It draws\n"
      "quick and looses quicker, but it is a CLOSE weapon -- little reach and no great\n"
      "punch. What it does have is a snap release nothing nearby can slip: inside its\n"
      "short range, the shot is already in you before you think to move." },
    // Batch 208 dropped it to the ~100g budget slot; batch 233 (owner: "tower shield seems
    // too strong for early game") sends it back UP -- 200g, RRTY 26 -> 14: the biggest block
    // percentages in the game are a mid-late find now, and the kite shield holds the budget
    // wall slot in its place.
    { "Tower shield ", OffHand, COLOR_WHITE, 9, false,
      "0", "0", "0", "0", "14", "0", "0", "202..240",
      "A door-sized slab of banded oak and iron. Plant it ('s', facing) and you\n"
      "are a fortress on seven sides -- steel and arrows alike break on the boards,\n"
      "though the hardest blows still shudder a little through. But a door has\n"
      "hinges: the one gap is DIRECTLY AT YOUR BACK, and the clever ones know it.\n"
      "Under it, of course, you are still a mule." },
    // Batch 189 (owner: "buff assassin's helm evasion" -- round-9 evasion-build runs read
    // underwhelming): dodge 6+1d4 -> 12+2d3 (avg 8.5 -> 16, the definitive evasion HELMET;
    // cloaks/silks still own the top slots), value up a notch to track the power.
    // Batch 288 (owner): +2 MOVEMENT speed -- an assassin's whole game is footwork. Unlike
    // every other helmet its SPEED die routes to the FEET, not the sword arm (by-name in
    // recomputePlayerSpeed's speedBoostsMove/Attack), and with b291 that stride now also
    // feeds evasion, doubling down on the slip-away identity.
    // b638 (owner round-52): the rung below the winged helm -- dodge 14-18 -> 15..20, RRTY 20 -> 14.
    { "Assassin's hood ", Helmet, COLOR_MAGENTA, 12, false, // b796: EVA 15..20 -> 17..22, RRTY 11 -> 12 (the dodge lift)
      "5..6", "2..3", "17..22", "2..3", "2", "2", "0", "197..225",
      "Soft black cloth that sits low over the eyes. It won't stop a blow --\n"
      "the idea is that the blow was aimed at where you were standing before,\n"
      "and yours wasn't." },
    // b559 (owner round-45): the porter's frame REBUILT as "Solid suspenders" -- a mid-tier utility
    // cloak. Flat -20 load relief (SPECIAL=20 via itemLightensLoad) PLUS it holds up half the carried
    // weight (recomputePlayerSpeed), and its SPEED die feeds the melee arm (+2-4 attack speed) rather
    // than the feet (routed by name in speedBoostsMove/Attack).
    { "Solid suspenders ", Cloak, COLOR_YELLOW, 17, false, // b746: RRTY 20 -> 17, holding the cloak slot flat
      "0", "0", "0", "2..3", "2", "1", "20", "182..210",
      "A solid, broken-in pair of suspenders. You sometimes get a strong urge to\n"
      "thread your thumbs under them and put a piece of straw in your mouth as you\n"
      "survey your surroundings -- they hold up half your pack's weight (and 20\n"
      "besides), and leave your arms loose and quick." },
    // Batch 220 (owner: "doesn't feel better enough than the bearded battleaxe to be
    // prize-class"): the axe out-DPS'd it at half the price -- the saber's +2 swing and
    // slim damage didn't buy back its prize tag. Leaned all the way into the fencer: the
    // FASTEST blade in the game (speed base 2->4, attack speed 14 -- swings ~40% over
    // bare-handed), sharper (acc ~8->~10, so it crits far more than the axe's ~1.5 acc),
    // and the most evasive weapon (dodge ~4.5->~6), with a modest per-hit bump. Its edge
    // is tempo + accuracy + evasion, not raw hit; the axe stays the heavy glass-cannon.
    // b348 raised it to ~321 (prize); b557 (owner round-45: "move quicksilver saber somewhat
    // out of prize class, 200-249g") brings it back below the HIGH_VALUE_RRTY 250 line to ~236
    // -- its whole-body tempo package is a strong non-prize mid-blade, not a pink find.
    { "Quicksilver saber ", Weapon, COLOR_CYAN, 13, false, // b642: level with the greatsword; b796: RRTY 11 -> 13 (the dodge lift)
      "9..12", "13..19", "5..7", "0", "3", "4", "0", "222..248",
      "A slim curved blade that seems to finish the cut before you decide on it.\n"
      "Light in the hand, quick between guards -- and it carries the whole body\n"
      "with it: your feet move quicker while it's drawn. Fencing steel for a\n"
      "fighter who'd rather not be hit at all." },
    // b746 (round 64) -- THE DEEP WEAPON BAND HELD ONE TEMPLATE. Measured against the shelf's
    // own gates, the in-band weapon pool from shelf-d6 on was the greatsword and nothing else:
    // every other mid weapon tops out near power 39 and the band opens at 40. These three fill
    // it by SHAPE rather than by power alone -- balanced, ruinous-but-blind, and precise -- so
    // "the deep weapon" is a choice about how you want to fight instead of one item's name.
    { "Bastard sword ", Weapon, COLOR_WHITE, 11, false,
      "5..8", "26..40", "0", "0", "8", "0", "0", "204..228",
      "A hand-and-a-half blade, honest and unremarkable and very well made. It asks\n"
      "nothing of you that you do not already know how to give: no trick, no temper,\n"
      "no wager. It cuts when you swing it, every time, and it has been cutting for\n"
      "longer than anyone who carried it stayed alive." },
    { "Executioner's cleaver ", Weapon, COLOR_RED, 7, false,
      "-9..-5", "44..70", "0", "0", "15", "-1", "0", "214..240",
      "Less a sword than a hinged wall of iron, ground on one side only. It was\n"
      "never made to fence with -- it was made for a kneeling man and a block, and\n"
      "it has no idea what to do about someone who moves. What it hits, it finishes.\n"
      "What it misses, it misses hugely, and slowly, and you are still holding it." },
    { "Moonsteel longsword ", Weapon, COLOR_CYAN, 9, false,
      "7..10", "24..38", "0", "0", "7", "0", "0", "210..236",
      // b778 (owner round-72 #4): unlit, the blade also cannot be dodged -- the accuracy bonus
      // was a thumb on the scale, and this makes going dark a decision instead. Nothing in the
      // text says how much of either; the promise is stated as the blade's, not as a figure.
      "Pale steel with a grain in it like still water. Smiths who worked it swore it\n"
      "was quenched by moonlight and would not be argued out of it. The odd thing is\n"
      "true whatever the reason: in the dark it is SURER than in the light. Carry no\n"
      "lamp and the blade knows where the body is without being shown -- and a thing\n"
      "that is not aimed cannot be read, so nothing you swing it at gets out of the way." },
    // Batch 66 (survey): strictly worse than the EQUAL-priced composite warbow on every
    // stat, with only its 12-tile reach to show for it. The ballista now hits like one
    // (dam 23 -> 29); the -2 draw and 8 heft stay as its price. b419 (owner round-32:
    // "composite warbow seems to be better -- needs stat/mechanic bump, a little more
    // focused on mechanic"): dam ~37 -> ~39, aim +2, and the BALLISTA SLAM -- a shot
    // landing inside DRAGONBONE_SLAM_RANGE throws the mark back a pace (applyAmmoRiders).
    // Close is where a 12-reach sniper is weakest; now the mass answers for it.
    { "Dragonbone greatbow ", Ranged, COLOR_RED, 8, false,
      "5..7", "34..44", "0", "0", "8", "-2", "0", "343..400",
      "A stave of pale rib-bone taller than its archer, strung with braided wire.\n"
      "It looses arrows the way a ballista looses doubt -- deliberately, and\n"
      "through things. Nothing else in the dungeon shoots as far -- and anything\n"
      "that closes with it learns what a ballista shaft does at arm's length: a\n"
      "near hit STUNS the mark, and its answer dies before it comes." },
    // Batch 211 (owner: "late-game high-defense/damage items should cost more speed" --
    // weight taxes only the march and striding/elven cancel it): the campaign plate now
    // carries an explicit -3 MARCH die on top of its heft. Def+damage stays a real
    // archetype; it just walks like one.
    { "Warlord's cuirass ", Armor, COLOR_RED, 6, false,
      "0", "4..5", "0", "22..30", "12", "-3", "0", "333..390",
      "Lacquered plate scarred by a dozen campaigns, built for wading INTO the\n"
      "line rather than standing behind it. The spiked bosses on its fists' path\n"
      "add weight to every blow you land -- and the line comes to YOU, because\n"
      "nobody wades quickly in this." },
    { "Spring roll ", Food, COLOR_WHITE, 70, false,
      "0", "0", "0", "0", "1", "0", "14..22", "10..13",
      "A healthy, portable snack packed with shrimp and pork. It'll take the\n"
      "edge off your hunger and give you your daily fiber too."},
    // b418: the walk between fights counts half again more -- regen 6 -> 9 (mechanic
    // buff on-identity; the band stays statless on purpose).
    // b557 (owner round-45: "push ring of vigor just out of prize class"): VAL 260+2d20 (~281,
    // prize) -> 230+2d15 (~246) -- just under the HIGH_VALUE_RRTY 250 line.
    // b641 (owner round-52): "buff healing to be twice as often" -- the tick's interval is its
    // ATTR (9 -> 4 player actions), and RRTY 18 -> 11 (~42%). VAL off the prize line.
    { "Ring of vigor ", Ring, COLOR_GREEN, 6, false, // b746: RRTY 7 -> 6, holding the ring slot flat
      "0", "0", "0", "0", "1", "0", "4", "232..248",
      "A plain band of warm red-gold. Wounds close a little faster while you wear\n"
      "it -- not fast enough to save you in a fight, but the walk between fights\n"
      "starts to count for something." },
    // Batch 336 (owner: the b259 trio never earned its keep, and Turtonator owns thorns
    // now): three fresh identities in the same slots. The serpent is a TEMPO ring -- an
    // action that neither moves nor swings COILS it (sidebar: COILED), the next blow from
    // that stillness bites +SERPENT_STRIKE_PCT% (blade and bow, spent on the strike), and
    // a step uncoils it. Tanks finally have an offense loop between shield-walls.
    // b641 (owner round-52): a coiled strike now also lands SERPENT_COIL_CRIT_PCT more often as a
    // CRIT, on top of its damage -- the still moment aims as well as it hits. RRTY 20 -> 12 (~52%).
    { "Ring of the coiled serpent ", Ring, COLOR_GREEN, 7, false, // b746: RRTY 9 -> 7, same
      "0", "0", "0", "0", "1", "0", "0", "222..248",
      "A band of jade scales wound twice around the finger. Be still, and it\n"
      "gathers; the blow that finally comes arrives all at once, the way a\n"
      "serpent's does. Take a step and the whole wound spring lets go unspent." },
    // The locket is a POSITIONING amulet: while EXACTLY one live foe stands in the 3x3 around
    // you (duelistDueling; the sidebar shows DUEL), you gain +DUELIST_EVA_PCT evasion vs melee
    // AND +DUELIST_DUEL_DMG melee damage (b576 #32). A second body breaks the reading -- worth
    // little in a horde, deadly one-on-one. b418: small flat def under the DUEL reading besides.
    { "Duelist's locket ", Amulet, COLOR_WHITE, 6, false, // b746: RRTY 7 -> 6, same
      "0", "0", "0", "5..6", "1", "0", "0", "242..249",
      "A slim silver case holding the portrait of someone long dead who was never\n"
      "once flanked. With a single blade before you the whole fight is legible --\n"
      "you read the wrist, not the steel, dodging surer and cutting deeper. Let a\n"
      "second in, and the spell of it shatters." },
    // The fletcher's ring is an AMMO-ECONOMY ring: FLETCHER_SAVE_PCT% of loosed shots are
    // simply not spent (knives excluded -- b330 made the bandolier's steel its own trade).
    // The save rolls at the quiver decrement in PlayerInput's 'r' path.
    { "Fletcher's ring ", Ring, COLOR_YELLOW, 8, false, // b641: RRTY 20 -> 15; b746: 10 -> 8, same
      "0", "0", "0", "0", "1", "0", "0", "232..248",
      "A worn brass band, its face cut like goose feathers. A fletcher's hands\n"
      "waste nothing: some of what you loose finds its way quietly back to the\n"
      "quiver, trimmed true and ready to fly again." },
    // b634 (owner round-52): a touch sharper (hit 9..12) and a touch rarer, and its VAL no
    // longer straddles the 250 prize line -- an item is prize class or it isn't.
    { "Hawkeye charm ", Amulet, COLOR_CYAN, 7, false, // b746: RRTY 8 -> 7, holding the amulet slot flat
      "9..12", "2..3", "0", "0", "1", "0", "0", "232..248",
      "A sliver of amber with a raptor's eye set in it. Distances feel shorter,\n"
      "gaps in a guard feel wider, and what you aim at gets hit." },
    { "Rearguard lantern ", Light, COLOR_YELLOW, 20, false,
      "0", "0", "0", "0", "4", "0", "3", "152..180",
      "A hooded lantern rigged to hang at the small of the back, the way a column's\n"
      "last man carries one. It throws all its light in one hard beam behind you, so\n"
      "every step drags a short bar of it down the lane you just left. What follows\n"
      "you goes the long way round it where the ground allows, and wades at half its\n"
      "pace where it does not. It does not stop a blow. It breaks a chase. Stand\n"
      "still and it fades." },
    { "Ghostflame candle ", Light, COLOR_CYAN, 18, false,
      "0", "0", "0", "0", "1", "0", "1", "182..210",
      "A stub of grave-wax burning with a cold, dim flame. It shows you almost\n"
      "nothing -- one pace further than your own dark-adjusted eyes. But whatever\n"
      "the little pool does not reach cannot find you either: step past its edge and\n"
      "you are not there. A mind that never needed eyes is another matter." },
    // --- branch offhand_mechanics: the off-hand slot is a verb now ('s') -----------------
    // Turtonator's Hide: block + spikes -- its ATTR die is the retaliation damage a blocked
    // melee attacker takes; the poison dagger trades damage for a lasting bleed.
    // b639 (owner round-52): the buffed board -- spines 8-14 -> 11..18 -- and it was also given a
    // brace-gated dodge die (5..8). b656 (owner round-53: "why does bracing turtonator's hide
    // increase evasion when it decreases speed?"). Because of a UNIVERSAL rule, not a hide rule:
    // itemEvasionGatedToBlock makes any blocking off-hand's evasion die count while braced and in
    // arc. That rule is right for the shield of the mind's eye, whose whole identity is READING
    // blows; it is nonsense on ten pounds of blast-scale that slows your arm. The die is REMOVED
    // (the rule stands, for the boards it was written for). Spines 11..18 -> 13..20 in its place --
    // the hide answers blows, it does not duck them.
    { "Turtonator's Hide ", OffHand, COLOR_RED, 5, false,
      "0", "0", "0", "0", "10", "0", "13..20", "182..220",
      "The shed carapace of a Turtonator, ridges of blast-scale still warm to the\n"
      "touch. Heavy, and no help at all in getting out of the way. Brace behind it\n"
      "('s') and whatever swings at you finds out why nothing bites a Turtonator\n"
      "twice -- the spines answer on their own." },
    // Batch 108 (owner: coat-then-swap "promotes offhand caching and switching too much"):
    // the coat dries the moment the dagger leaves the off-hand -- it must stay in the grip
    // for the coated main-hand blows to weep (applyPlayerAttackMods zeroes stale charges).
    // b284 (owner): the b105 blade-coat ('s' at empty air) is REMOVED -- it had become
    // the dagger's only use. The stab is the whole identity now.
    // b417 (round-31, owner: mechanics must be weighed against real stats): the venom
    // rode a 4-damage stab -- now a real blade carries it (~8).
    // b639 (owner round-52): buffed on BOTH halves -- damage 7-9 -> 8..12, and a coat now weeps
    // through VENOM_COAT_HITS = 5 landed sword-arm blows instead of 3, which is what makes coating
    // worth an action. RRTY 20 -> 21 holds it at ~58% once its (newly priced) mechanic thins it.
    { "Poison dagger ", OffHand, COLOR_GREEN, 15, false,
      "0", "8..12", "0", "0", "2", "0", "0", "162..190",
      "A thin green-stained blade that weeps where it was ground. The stab ('s')\n"
      "is shallow, almost polite -- it is the days afterward, compressed into the\n"
      "next few breaths, that kill. The venom drags at their legs while it works:\n"
      "stick them, step back, and let it do the dying for you." },
    // b417: iron braced across the off hand parries a little even between discharges.
    // b574 (owner round-45 #26): the thunderclap rod and the bronze warhorn are FOLDED into
    // one new mid-tier BOOTS. Every STOMP_STRIDE_INTERVAL strides the landing stomp cracks the
    // ground: adjacent rabble is STUNNED (the rod's freeze), STAGGERED after it, AND ROUTED (the
    // horn's terror) in a single beat -- a crowd-control staple that walks itself. The crowned,
    // the sworn, and the dead stand unmoved. Higher end of the mid band (val ~215).
    { "Stomping boots ", Boots, ORANGE_PAIR, 14, false, // b636: the class's common heavy boot (57-62%)
      "0", "0", "0", "6..8", "7", "1", "0", "207..235",
      "Great iron-plated marching boots, soled in studded plate. Walk in them and\n"
      "every few strides your heel comes down like a falling anvil -- the ground\n"
      "CRACKS, and everything crowded against you reels back stunned and routed at\n"
      "once. The dead, the huge, and the crowned tramp on unbothered; everything\n"
      "else learns to give you room." },
    // --- Batch 101 (owner: new items, one per group, no repeated archetypes) --------------
    // Economy headgear -- a new axis for the slot: kill bounties pay +HEADHUNTER_BOUNTY_PCT%
    // while it is worn (killEntity). Modest steel besides; you wear it for the purse.
    // b417: a helm first, a ledger second -- def ~5 -> ~9 so the slot pays stat rent.
    // b474 (owner round-36): rarity 22 -> 14 -- with prospector's gloves off the money axis,
    // the two survivors (this + the bounty-board signet) should be "decently rare, not prize
    // class". The helm was too common for a build-defining purse; value stays under 250 (non-prize).
    // b638: the spelunker's trio window (d3-d6, itemSpelunkerTrio) + RRTY 14 -> 10 (owner: 35-40%).
    { "Headhunter's helm ", Helmet, COLOR_YELLOW, 8, false,
      "0", "0", "0", "8..10", "3", "0", "0", "152..180",
      "A lacquered half-helm hung with a fringe of small iron tally-rings. Every\n"
      "guild pays better when the proof comes back wearing one of these -- each\n"
      "kill rings a little richer while it sits on your head." },
    // Batch 109 (owner: surgeon's shred read too close to the sensei's wraps' ramp --
    // "replace surgeon's gloves with something else"): the rider-synergy glove. A blow on
    // a foe already burning or envenomed lands +BUTCHER_RIDER_PCT% (same catalog slot).
    // b417: the carving bonus needed hands worth wearing -- damage ~2.5 -> ~5.5.
    // b433 (owner round-33): the trigger broadened from just fire/poison to ANY hampered foe
    // (see BUTCHER_RIDER_PCT / applyPlayerAttackMods) so most control builds wake the carver.
    { "Pair of butcher's gloves ", Gloves, COLOR_RED, 13, false,
      "4..6", "5..6", "0", "2..3", "2", "0", "0", "192..230",
      "Heavy, stained hide gloves that know their way around an opened carcass.\n"
      "A quarry that is already suffering -- burning, poisoned, bleeding, frozen,\n"
      "stunned, staggered, netted, pinned, blinded, routed, soul-cut or marked --\n"
      "is an INVITATION: your blows land harder on anything coming apart." },
    // b637 (owner round-52: "add another gloves in the remaining gap without a passive mechanic,
    // focused on an interesting stat combo"). The one combination the class never had: DODGE on
    // the hands, paired with a quicker sword arm and a little aim -- a duellist's off-glove
    // rather than a gauntlet. Feeds the evasion/tempo axes round 50 measured as thin deep down.
    // b717 (owner round-62 #2): "strictly worse than gauntlets of the duelist -- less attack
    // speed, no attack, no defense, only a bit of evasion for compensation". Dead right, and the
    // wrong way round twice over: the loser was the RARER glove (RRTY 7 vs 18) and the pricier one
    // (~198 vs ~136). It gave up the duelist's +13 accuracy, +2.5 damage and +3.5 defense and got
    // 9.5% dodge and a SLOWER arm back. Its two claims -- the only dodge in the slot, the only
    // weightless one -- are now worth the trade: dodge 9.5 -> 16 (best in the slot, and still under
    // the assassin's hood) and the sword arm 2 -> 4, which takes the tempo crown off the duelist,
    // who keeps the accuracy crown. Damage and defense stay at ZERO on purpose: this is the
    // evasion/tempo glove, and a glove that also hit and guarded would just be the duelist again.
    // b722: b717 also raised VAL 186..210 -> 206..238 to price the buff, and measured over 400 sim
    // runs that cost the glove its d4 window and ~15% of its copies -- the placement gate reads
    // value, so pricing a buff quietly makes the item scarcer. VAL is back where it was: the ask
    // was "stop being strictly worse", not "be harder to find", and the footprint is unchanged now.
    { "Pair of featherweight gloves ", Gloves, COLOR_MAGENTA, 9, false, // b796: EVA 14..18 -> 16..20, RRTY 7 -> 9 (the dodge lift)
      "3..5", "0", "16..20", "0", "0", "4", "0", "186..210",
      "Gloves of oiled silk over split cane, weighing nothing worth naming. They do\n"
      "not guard the hand so much as keep it out of the way -- the wrist stays loose,\n"
      "the blade stays quick, and the blow that was meant for you goes past it." },
    // b422 (owner round-32: the b106 kill-tempo was "not strong enough to be prize class
    // and too similar to the kappala" -- fundamentally changed): the SCYTHE FOLLOW-THROUGH.
    // A melee blow that kills with force to spare spills the whole surplus into one more
    // hostile beside the wearer (applyPlayerAttackMods seam). Big swings mow the row.
    // b564 (owner round-45 #27): the SCYTHE SWEEP is gone -- the shroud is a killer's vanishing
    // act now. A KILLING blow melts the wearer into it: invisible for REAPER_INVIS_TURNS
    // of your own actions (nothing can find you, the world washes white), and the next blow you
    // LAND breaks the veil as a certain sneakstrike. Restatted OUT of the prize band, barely
    // (val ~240) -- a rare-but-findable stealth cloak, not a prize slot.
    // b730 (owner round-63 #7): melee OR RANGED -- a shot always broke the veil, so gating the
    // grant to swings charged the archer the cloak's price and paid them nothing.
    { "Reaper's shroud ", Cloak, COLOR_MAGENTA, 8, false,
      "0", "0", "7..10", "4..6", "1", "0", "0", "227..248",
      "A gray hood that smells faintly of cut wheat. Reap a life -- by blade or by\n"
      "arrow -- and you melt into the shroud unseen: nothing can find you and\n"
      "the world pales to white. The next blow you land comes out of nowhere, a\n"
      "certain killing cut, and breaks the spell. Kill, vanish, kill again -- and\n"
      "each kill made from inside the shroud folds the darkness deeper still." },
    // b558 (owner round-45): the deadman's whistle REBUILT as "Jar of sand (with a cord)"
    // (Jack Sparrow's jar of dirt). It wards (+7-10 def), and its FROZEN HEART stops the whole floor
    // for FROZEN_HEART_TURNS of the player's actions. b615 (owner round-49 #5): the cumulative trip
    // fires when ONE foe's total damage over a fight EXCEEDS FROZEN_HEART_DMG_TRIP (any number of
    // blows) -- and at most ONCE per foe; OR automatically the first time HP falls to
    // FROZEN_HEART_HP_FLOOR on a floor (once per floor). Value dropped below the 250 prize line (~236).
    // b634 (owner round-52): the freeze runs FROZEN_HEART_TURNS = 4 actions now, and the jar
    // carries a little passive DODGE -- what hangs at your throat and stops time also seems to
    // sit you a half-step out of the way of things.
    // b713 (owner round-61 #1): a guardian's wade is measured against the PLAYER'S pace now
    // (JAR_WADE_PLAYER_ACTIONS), so "half speed" means half of yours no matter how fast it is.
    { "Jar of sand (with a cord) ", Amulet, COLOR_WHITE, 6, false, // b746: RRTY 7 -> 6, holding the slot flat
      "0", "0", "5..8", "7..10", "1", "0", "0", "222..248",
      "\"I got a jar of dirt, I got a jar of dirt, and guess what's inside it?\" When one\n"
      "foe has worn you down over a fight -- or when your life runs perilously low --\n"
      "something in the jar stiffens, and the whole floor stops dead for four heartbeats.\n"
      "Stopped things neither duck nor hit back. The great ones wade on regardless -- but\n"
      "only ever one step for every two of yours.\n"
      "Between those moments it keeps you oddly hard to lay a hand on." },
    // b634 (owner round-52: "add another amulet with some kind of passive mechanic that occupies
    // the ~30% rarity range"), REWORKED b648 (owner round-53: "change shrike charm to have a fear
    // effect"). It is worn terror now, not a kill trigger: anything that can SEE you rolls as its
    // turn comes up -- SHRIKE_FREEZE_PCT% to lock up for the beat, SHRIKE_FLEE_PCT% to break and
    // run for a turn or two. Rabble only; a guardian, a boss and the sworn dead have no nerves.
    { "Shrike's charm ", Amulet, COLOR_RED, 3, false, // b746: RRTY 4 -> 3, same
      "0", "2..3", "0", "3..4", "1", "0", "0", "228..246",
      "A blackthorn spine strung on gut, worn smooth by handling -- the butcher-bird's\n"
      "larder, and everything in the dark knows what it means. Things that look at you\n"
      "sometimes forget how to move, and sometimes remember somewhere else to be." },
    // b746 (round 64): the deep AMULET and RING bands each held one template, and the CLOAK band
    // one. Three fill them. OWNER RULE HELD: these slots stay rare IN AGGREGATE -- adding variety
    // must not add availability -- so the existing rings, amulets and cloaks were trimmed in the
    // same batch to keep each slot's expected copies per run where it was (see the RRTY notes
    // there). More to choose between, no more to find.
    { "Pendulum charm ", Amulet, COLOR_YELLOW, 4, false,
      "5..7", "6..9", "0", "3..5", "1", "0", "0", "226..248",
      "A brass weight on a short chain, swinging out of time with your walking. It\n"
      "settles into whatever rhythm you fight in and then leans on it: the same blow\n"
      "twice running is not the same blow twice." },
    { "Bloodletter's ring ", Ring, COLOR_RED, 6, false,
      "0", "0", "0", "0", "1", "0", "0", "228..248",
      "A thin iron band with the inside face filed to a ridge, so it bites the finger\n"
      "every time the hand closes. Whoever wore it first had worked out that pain is a\n"
      "kind of fuel and had stopped caring what that made him. Your blows land heavier\n"
      "for it, and you pay for each one out of your own arm." },
    { "Mistwalker's mantle ", Cloak, COLOR_CYAN, 9, false, // b796: EVA 13..18 -> 15..20, RRTY 6 -> 9 (the dodge lift)
      "0", "0", "15..20", "2..4", "1", "0", "0", "222..246",
      "Grey wool that never quite finishes at the hem -- the edge of it goes to haze\n"
      "and the haze goes to nothing. Break away from something that had you and the\n"
      "wool keeps your outline where it stood; the next blow meant for you lands on\n"
      "that, and finds nobody home." },
    // Boots pair 1 (batch 106 as cavalier's greaves; renamed batch 108, owner spec, desc
    // verbatim from Monty Python and the Holy Grail): the CHARGE -- three straight strides
    // put the run's momentum behind the next landed blow (TurnHandler counts strides at
    // the move-commit; applyPlayerAttackMods spends them on impact, SFX_CHARGE).
    // b381 (owner round-25: "mechanic is not good enough on its own to merit prize
    // class" -- owner picked the stat route): the kit (charge + joust) stays exactly
    // as-is; the boots themselves now earn the prize slot -- speed 2 -> 4 (a courser's
    // pace, fitting boots whose whole game is the gallop) and def 4.5 -> 7.5.
    // b414 (owner): def flat 6, damage +5 -- the cavalier hits harder in the saddle.
    // The same batch makes the crash FREE (the struck foe reels, Monster::chargeStunned)
    // and rewards a piercing/sweeping lance with +CHARGE_LANCE_PCT% more on the crash.
    // b573 (owner round-45 #20/#29): the coconuts are GLOVES now (you bang the halves together
    // in HAND for the gallop), pulled OUT of the prize band and nerfed -- dam 5->2, def 6->3,
    // weight 3->1, the gallop-speed die dropped, val 230->~180. The CHARGE and JOUST kit is
    // by-name, so it rides along unchanged into the glove slot.
    // b637 (owner round-52): the buffed glove of the pair -- damage 2 -> 3..5, def 3 -> 4..6, and
    // a quicker sword arm, on top of the real change: CHARGE_MIN_STEPS drops to 2, so the gallop
    // is something you can actually get up in a corridor rather than a three-stride straight line
    // the floor rarely offers. Rarer to pay for it (RRTY 16 -> 9).
    { "Coconut halves ", Gloves, COLOR_YELLOW, 6, false,
      "0", "3..5", "0", "4..6", "1", "1", "0", "172..190",
      "\"We have ridden the length and breadth of the land in search of knights who\n"
      "will join me in my court of Camelot. I must speak with your lord and master.\"\n"
      "\"What, ridden on a horse?\" \"Yes!\" \"You're using coconuts!\" \"What?\" \"You've\n"
      "got two empty halves of coconut and you're bangin' 'em together.\" \"So? We\n"
      "have ridden since the snows of winter covered this land, through the kingdom\n"
      "of Mercea, through--\" \"Where'd you get the coconut?\" \"We found them.\"" },
    // Boots pair 2 (b331 overhaul, owner: the old last-stand ramp REWARDED being nearly
    // dead -- "any consistent-value item is better"): the unshakeable archetype. A big
    // FLAT dodge die, and the wearer can never be knocked back or hurled -- the kangaroo's
    // launch (knockbackPlayer) checks the name. (b645: Meta Knight's tornado throw, the other
    // reader, is retired with the tornado itself.)
    // b433 (owner round-33: "too specific to get usage" -- the anti-knockback signature was
    // too niche): the wearer is now also immune to STUN (the boss's rattling blow, the shield
    // bubble's burst find no purchase; TurnHandler stun-consume site) -- nothing takes them
    // off their feet OR off their rhythm, a generally-useful defensive staple.
    // b636 (owner round-52): the buffed half of the pair -- dodge 9-12 -> 10-14, def 3-4 -> 4-6,
    // and the stance itself now GUARDS: stand your ground more than one action and the boots
    // add BOOTS_UNMOVED_BRACE defense alongside the aim they already sharpen.
    { "Boots of the unmoved ", Boots, COLOR_RED, 12, false,
      "0", "0", "10..14", "4..6", "3", "1", "0", "187..215",
      "Wide, iron-shod boots soled in temple stone. Whoever wears them stands\n"
      "where they choose to stand: no blow hurls them, no slam finds the give\n"
      "in their stance, and no rattling strike steals the turn from their\n"
      "hands. Soldiers who wore them called it the only promise armor ever\n"
      "kept -- the ground you hold is yours, at any blood, every hour, all\n"
      "the way down. Hold it a moment longer and the stance settles: the aim\n"
      "steadies, and what does land finds the whole planted weight of you\n"
      "behind the guard." },
    // b636 (owner round-52: "add another boots ... that slots into the odds between the most
    // common prize-class and the 50-55% odds one"). Quiet feet, and the class's answer to the
    // deep evasion/tempo thinness round 50 measured: a foe that has NOT noticed you yet has to
    // be within SOFTSOLE_NOTICE_RANGE to catch on, whatever it is looking at. Once it HAS you,
    // nothing changes -- this buys the opening, not the fight (updateMonsterAwareness).
    { "Pair of soft-soled boots ", Boots, COLOR_GREEN, 9, false, // b796: EVA 4..6 -> 6..9, RRTY 6 -> 9 (the dodge lift)
      "0", "0", "6..9", "1..2", "0", "1", "0", "176..196",
      "Thin boots soled in layered felt and gum. They make no sound at all on stone,\n"
      "and nothing across a dark room has any reason to look up until you are near\n"
      "enough that it hardly matters. What has already seen you is another question." },
    // --- Batch 107 (owner spec): three new artifacts, all carried by the relic keeper --
    { "Mysterious Pokeball ", OffHand, COLOR_YELLOW, 10, true,
      "0", "0", "0", "0", "1", "0", "0", "1803..2100",
      "A scuffed red-and-white ball, warm to the touch. Equip it at the off hand to toss\n"
      "it out for the first time -- and meet the PARTNER who rides out: a yellow spark of a\n"
      "creature that heels at your side. 's' commands a THUNDERBOLT at a foe near him -- it\n"
      "slows what it strikes, and now and then locks a body rigid. 'a' checks on him, and\n"
      "feeds him when the fainting or the fading calls for it. He cannot die. He would not\n"
      "leave." },
    // b783 (owner round-75): "nerf damage and bleed on glaive lord slightly" -- die 28..42 ->
    // 26..40 (mean 35 -> 33); the bleed's own cut lives at GLAIVE_BLEED_* in GameConstants.
    { "The Glaive Lord's Quartet ", Ranged, COLOR_GREEN, 10, true,
      "6..9", "26..40", "0", "0", "3", "0", "0", "1303..1600",
      "Four moon-curved glaives that answer one will. Three of them ORBIT you always,\n"
      "shaving whatever presses close. The fourth is yours to THROW ('r'): it flies\n"
      "as far as the hall runs, and having tasted one body it leaps to the next and\n"
      "the next, never once brushing stone -- then falls where the last one stood,\n"
      "and waits to be fetched. Your shield arm stays entirely your own." },
    { "The XXL Hotpot Bowl ", Food, ORANGE_PAIR, 10, true,
      "0", "0", "0", "0", "6", "0", "0", "1503..1800",
      "A crackling cauldron that is always, somehow, at a simmer. Every scrap of food\n"
      "you find goes straight into the broth -- two servings a scrap, and the longer\n"
      "the pot builds between sittings, the richer it serves. Drop in four finds in a\n"
      "row and the next bowl comes out the CHEF'S SPECIAL." },
    // Ground MARKER only (rarity 0 -- the spawn tables can never roll it): where the
    // Quartet's thrown glaive fell. Walking over it with the Quartet reclaims it.
    { "Fallen glaive ", Ranged, COLOR_GREEN, 0, false,
      "0", "0", "0", "0", "3", "0", "0", "0",
      "One of the Glaive Lord's four, resting where its flight ended. It stirs only\n"
      "for the hand that holds its three sisters." },
    // --- Batch 109 (owner spec): five new artifacts, all carried by the relic keeper ---
    // SSBU: a SHIELD_BUBBLE_MAX-point pool eats attack damage first WHILE RAISED ('a'
    // toggles it -- batch 111), regrows only while lowered, may lock into shieldstun
    // when struck, and POPS (stars, stunned, guard down, then a full reboot) if drained.
    { "Shield-bubble armor ", Armor, COLOR_CYAN, 10, true,
      "0", "0", "0", "14..20", "4", "0", "0", "1203..1500",
      "A translucent dome of pale light, raised and lowered with a breath ('a'). Up,\n"
      "blows land on IT first -- and you can fight straight through it, sword and bow\n"
      "alike, which is the whole point of the thing. Drop it on the very beat a blow\n"
      "arrives and you PERFECT-SHIELD: the attacker is thrown wide open and the film\n"
      "comes back whole. Get it wrong and you have merely dropped your guard. A caught\n"
      "hit sometimes locks you into SHIELDSTUN, and then nothing comes out at all --\n"
      "no drop, no swing, no shot. It knits back only while lowered, and draining it\n"
      "dry POPS it: stars circle your head, your guard clatters away, and then, all at\n"
      "once, it hums back whole." },
    // Kirby: 'a' beside a one-blow-from-dead monster swallows it whole and copies its
    // power (capeBuffFor's table; one power held at a time). No bounty, no kill credit.
    // b415 (owner round-31): an artifact cloak should carry artifact-grade numbers even
    // before the first meal -- def ~7.5 -> flat 15, damage +10, and +3 movement speed
    // (a Cloak's SPEED die routes to the march alone, so b291 feeds it into evasion too).
    { "Kirby's Tablecloth ", Cloak, COLOR_MAGENTA, 10, true,
      "0", "10", "7..10", "15", "1", "3", "0", "1503..1800",
      "A cheerful pink-checked cloth that is always freshly pressed and always,\n"
      "faintly, hungry. Wrap it around a foe too hurt to struggle ('a') and look\n"
      "away -- a rustle, and the table is cleared. Whatever the meal did best,\n"
      "you now do too, and it shares a polite mouthful of the meal back. It\n"
      "prefers not to discuss where the food goes -- but it has strong feelings\n"
      "about the OTHER famous appetites of this dungeon: hand it the Chug Jug or\n"
      "the great simmering bowl and it will hold them, weightless, under itself\n"
      "-- and everything it holds, it holds FOR you ('a')." },
    // Fruit Ninja: +1% damage per landed hit (cap COMBO_CAP_PCT), only a MISS resets;
    // any hit past the first in one action (sweep/pierce/cleave) lands +COMBO_MULTI_PCT%.
    // Batch 201 (owner): the combo also quickens the arm -- +1 attack speed per 5 combo
    // (priced live at the melee beat), and the boosted totals read BLUE in the sidebar.
    { "The Sensei's Wraps ", Gloves, COLOR_WHITE, 10, true,
      "6..9", "4..6", "0", "2..3", "1", "1", "0", "1103..1400",
      "Worn linen hand-wraps, ink-brushed with a single word: FLOW. Every blow that\n"
      "lands feeds the next -- the COMBO climbs until something makes you miss, and\n"
      "the deeper the flow, the surer the eye finds something vital -- and a stroke\n"
      "that passes through several bodies at once is exactly the sort of showing-off\n"
      "the old master rewarded." },
    // Civ II: kills while worn are catalogued by monster CLASS (stacking buffs vs that
    // class, cap LIB_STACK_CAP); LIB_SPEC_KILLS kills of a special-effect species void
    // its trick entirely. The classification tables live in Entities.cpp.
    { "The Ring of the Great Library ", Ring, COLOR_YELLOW, 10, true,
      "4..6", "0", "0", "2..3", "0", "0", "0", "1303..1600",
      "A heavy reader's band, its inner face ringed with script too small to read.\n"
      "Every kill is a page: the ring files each species by CLASS, and a species\n"
      "studied deeply enough gives up its tricks altogether. Fill a class's card and\n"
      "you do not merely hit its kind harder -- you learn to DO something to them.\n"
      "Rabble: the next one over drops with the first. Armored things: your opening\n"
      "blow finds the joint. Dashers: the lunge lands where you were waiting. Stalkers:\n"
      "you feel them through the stone. The dead: your blows drag them into the real.\n"
      "Archers: you catch the shot. Effect-riders: their own trick turns back on them.\n"
      "Knowledge is not a bonus. It is a thing you can do." },
    // Advance Wars: kills and blood taken charge a 10-point meter; at full, 'a' fires
    // the CO POWER (x1.5 every stat, CO_POWER_TURNS actions). Passive: Nell's super
    // luck -- crit chance is a FLAT CO_CRIT_FLAT% (CO_CRIT_FLAT_ACTIVE% mid-power).
    { "Nell's CO Charm ", Amulet, COLOR_RED, 10, true,
      "0", "0", "0", "3..4", "1", "0", "0", "1403..1700",
      "A small enameled star on a ribbon, warm as a parade ground in June. It keeps\n"
      "score of everything -- the blood you spill, the blood you lose -- and when\n"
      "the meter brims, one word unleashes the whole campaign at once. Its luck,\n"
      "meanwhile, never stops working: your blows simply FIND things." },
    // --- Batch 112 (owner spec): PvZ boots. The trail bites (spikeweed, red), the
    // wait hardens (spikerock, magenta), and once a floor the ground goes SPUDOW
    // ('a': potato mine). Dasher-class monsters land on the plants twice as hard.
    // Batch 193 (owner): the -2 SPEED tax is gone -- the garden was already the cost
    // of the slot (no dodge/def to speak of); walking farther just grows more of it.
    { "Spikeweed Shoes ", Boots, COLOR_GREEN, 10, true,
      "0", "0", "3..4", "4..6", "4", "0", "0", "1253..1550",
      "Knobbly green boots that shed burrs with every stride. Walk, and the ground\n"
      "behind you WAKES -- a trail of snapping spikeweed; stand your ground, and it\n"
      "hardens into spikerock. Once a floor ('a') they'll spare one seed potato,\n"
      "which is not, strictly speaking, a potato. Lighter than they look." },
    // --- Batch 373 (owner round-23 fill-out): 3-4 of each prize type, new MODES per
    // class, cloak variety. Every mechanic reuses an existing system at one site (the
    // hooks are tagged b373 in TurnSupport/TurnHandler/Entities/MonsterAI). Catalog
    // ADDS = the 'h'/v41 save break. ---
    // b419 (owner round-32: "significantly longer range than the longbow, and I never saw
    // its ability proc"): reach 6 -> RANGE_CAP_STORMCALLER 11 (longbow 9, dragonbone 12),
    // dam ~24 -> ~26, and the arc now leaps to a foe within TWO tiles of the mark for
    // half the shot's damage (was: exactly adjacent, flat 8 -- it almost never fired).
    { "Stormcaller longbow ", Ranged, COLOR_CYAN, 8, false,
      "5..7", "21..31", "0", "0", "4", "0", "0", "342..400",
      "A yew stave bound with copper wire that hums before storms. It carries its\n"
      "charge far past a wood bow's reach, and every shaft lands with a thunderclap\n"
      "CRACK -- the charge leaps off the mark from body to body to body, always\n"
      "hungry for the nearest flesh. Crowds are kindling to it." },
    // b419 gave it the "dance"; b570 the shot-then-run burst; b794 (owner round-76) inverts
    // that whole family into RUN-then-shoot: HARRIER_SPOOL_STEPS consecutive steps spool the
    // draw (+HARRIER_SPOOL_ATKSPD ranged attack speed, blue+'!' on the Rng readout), and any
    // action that is not a step -- the loosed shot included -- lets the spool out.
    { "Harrier's recurve ", Ranged, COLOR_GREEN, 7, false,
      "6..8", "16..23", "0", "0", "3", "2", "0", "272..320",
      "A short, sharp-curved bow built for shooting on the wing. Keep your feet\n"
      "moving and the draw spools with them -- a hunter in stride looses faster\n"
      "than one standing rooted. Stop, aim, dawdle, and the spool runs out: the\n"
      "harrier shoots without ever breaking its run." },
    // b418: prize plate should read as plate even mid-stride -- def ~17 -> ~21 (the
    // planted stance still multiplies on top). b631 (owner round-51 #1: "too similar to
    // 'massive defense' of warden's bulwark"): the plate stops competing on the number --
    // def ~21 -> ~12, weight 13 -> 10, brace +12 -> +6 -- and buys THE LINE instead: planted,
    // nothing in contact with you can break contact. A jailer, not a wall.
    { "Armor with Drake's likeness ", Armor, COLOR_WHITE, 9, false,
      "0", "0", "0", "10..14", "10", "0", "0", "270..305",
      "Slab-sided plate with flared feet, the breast worked with a coiling drake whose\n"
      "scales the smith copied plate for plate -- made to be PLANTED. Hold your ground\n"
      "-- swing, shoot, anything but a step -- and the flared feet claim the floor\n"
      "around you: whatever has closed to arm's reach STAYS there. It may hack at\n"
      "you, it may sidle around you, but it will not get past and it will not\n"
      "run. Walk, and it is merely heavy." },
    // b421 (owner round-32: "berserker's helm just gets so much more value over time than
    // a one-hit +25% -- buff the mechanic a lot, minimally add passive stats"): the opener
    // is now a GUARANTEED critical + FIRSTBLOOD_PCT 25 -> 40 (~2.1x the blow, once per
    // untouched foe, blade and bow alike); def +1 flat, nothing else.
    { "First-blood barbute ", Helmet, COLOR_RED, 5, false,
      "0", "4..6", "0", "7..11", "4", "0", "0", "332..390",
      "A slit-visored helm that hungers for the OPENING blow. Any foe still\n"
      "untouched takes your first cut as a wound already scouted -- the visor\n"
      "finds the vein, and the blow lands CRITICAL, and harder besides. After\n"
      "that the edge is yours to keep or lose. Openers, duelists, assassins:\n"
      "it loves you all." },
    // b421 (owner round-32: "nowhere close to good enough to be prize-class -- 10% crit is
    // nothing compared to the assassin's hood's stats. Needs serious buff"): FALCON_CRIT_PCT
    // 10 -> 25 -- a quarter of everything, both arms, is vital now.
    // b783 (owner round-75): "should also give +15 accuracy" -- ACC 7..10 -> 22..25. The
    // falcon's eyes now GUIDE the arm as well as find the gap.
    { "Falcon-eyed burgonet ", Helmet, COLOR_YELLOW, 7, false,
      "22..25", "0", "0", "6..7", "3", "0", "0", "262..300",
      "An open-faced helm with a falcon feather riveted at the temple. The world\n"
      "slows under it: your hand goes where the falcon looks, gaps in a guard\n"
      "stand out like lit doorways, and a full QUARTER of your blows -- blade and\n"
      "bow alike -- drop into them, vital and deep." },
    // b546 (owner round-43): REPLACES grips of the second hand. b777 (owner round-71 #3/#4) re-cut
    // the mechanic -- THE CHAIN, not a +1 along the line of attack (ruthlessChainFrom) -- and raised
    // the damage die from 4..6 to 8..10 on the owner's word. A piercing haft keeps its extra lane
    // cell; nothing else gets a straight-line extra any more.
    // MEASURED SIDE EFFECT of the die (b717's standing lesson -- a stat is a PLACEMENT INPUT):
    // itemPower 23 -> 27, which in the shelf's band units (pw x catalogTop / glovesTop) is 58 -> 68
    // against a layer ceiling frozen at 64. So Henrick's one prize slot now suppresses them the way
    // it already suppresses the other nine top prizes (the cloak of shadows, the ring of protection,
    // the Roman breastplate...): 400-run measurement, shelf appearances 13 -> 0, GROUND placement
    // unchanged. That is the ceiling doing its job on a template that just became a top prize, not
    // a bug -- but it means these are FOUND now and not bought. Revert the die, or lift
    // SHOP_POWER_CEIL_BASE, if the owner wants them back on the shelf.
    { "Ruthless gauntlets ", Gloves, COLOR_MAGENTA, 6, false,
      "6..8", "8..10", "0", "3..4", "7", "0", "0", "322..380",
      "Blackened war-gauntlets, the knuckles filed to cruel points and the wrists\n"
      "wound with barbed wire. Every blow carries a killer's follow-through: strike\n"
      "a body within arm's reach and the same swing goes on into whatever else is\n"
      "standing beside it, on any side. A pike or halberd's lane runs a cell deeper\n"
      "besides. The savagery of that overreach costs each extra strike half its bite." },
    // b474 (owner round-36): fundamentally changed OFF the crowded economy axis (three
    // money-boosters was one too many, and +gold was too weak for the slot). Now a TWO-HANDED
    // GRIP glove: work-hardened hands swing a two-hander +PROSPECTOR_2H_ATKSPD attack-speed
    // (recomputePlayerSpeed). Stat dowry in raw damage so it stands with the power gloves; value
    // held under the 250 prize line (the prize band is reserved for non-economy mains). Rarity
    // 14 kept: a decent, findable glove, not a prize.
    // b637 (owner round-52): the spelunker's trio window (d3-d6, itemSpelunkerTrio) + RRTY 14 -> 10.
    { "Prospector's gloves ", Gloves, COLOR_WHITE, 11, false,
      "0", "5..7", "0", "4..5", "2", "0", "0", "206..225",
      "Cracked old work gloves, palms worn to a second skin from a lifetime\n"
      "hauling ore and swinging a heavy pick. The grip they teach never leaves\n"
      "the hands -- a TWO-HANDED weapon comes up quick and light, its big swings\n"
      "landing a beat sooner than so heavy a tool has any right to." },
    // b577 (owner round-45 #7): the dodge-fleet-step is retired for MOMENTUM -- every step in a
    // fight (a foe aware within SKIRMISH_COMBAT_RANGE) stacks +1 melee & +1 ranged attack speed
    // and +SKIRMISH_DMG_PER melee damage (cap SKIRMISH_STACK_MAX), shed one per still turn. Stats
    // revamped: the flat dodge trims (dodge ~9.5 -> ~6, the base speed die drops) -- the payoff is
    // the momentum now, not standing numbers. Still prize-tier for the fighter in motion.
    { "Skirmisher's greaves ", Boots, COLOR_CYAN, 8, false, // b796: RRTY 6 -> 8 (the dodge lift)
      "0", "0", "5..7", "2..3", "2", "0", "0", "262..300",
      "Light greaves cut for the fighting retreat. Keep MOVING with a fight on you\n"
      "and the momentum builds -- every stride quickens your blade and your bow and\n"
      "puts more weight behind the swing, stacking higher the longer you keep your\n"
      "feet under you. Stand still and it bleeds away. Dodge, dart, strike, repeat." },
    { "Crimson war-cloak ", Cloak, COLOR_RED, 7, false,
      "0", "4..6", "0", "3..4", "2", "0", "0", "342..400",
      "A banner-red cloak that refuses to be overlooked: everything on the floor\n"
      "marks you tiles sooner. But a challenge answered is a challenge won --\n"
      "your blows land harder on any foe that already knows you. Wear it loud." },
    // b563 (owner round-45 #24): the brigandine of burrs is REMOVED -- its "dodge into extra
    // damage" identity moved to the cloak of shadows (which MARKS a whiffing foe; b612 makes the
    // answer a GUARANTEED crit). The Monster::burrSnagged flag lives on under that cloak.
    // --- Batch 374 (owner round-23 fill-out, part two): the off-hand class had ONE
    // prize and two verb modes -- two new 's' verbs join the rod and the horn. ---
    // b418: a weighted cord on the wrist makes you slippery between casts -- dodge ~3.5 -> ~8.5.
    // b566 (owner round-45 #34): the net is a THROWN, one-use tangle now. 's' takes a ranged
    // pick within NET_RANGE and roots the mark AND one foe pressed against it (two at most) for
    // NET_ROOT_MIN..MAX of your actions, both freed together. A rooted foe can't step but may
    // still swing; a netted ARCHER can't act at all. The net leaves your hand and lies on the
    // ground where it landed -- fetch it to cast again. The crowned, sworn and dead shrug it off.
    { "Retiarius's net ", OffHand, COLOR_CYAN, 6, false,
      "0", "0", "7..10", "0", "3", "0", "0", "257..295",
      "A weighted gladiator's cord net, coiled to the wrist. One cast ('s') is a\n"
      "THROW: it billows over a foe you pick within four tiles and one pressed\n"
      "against it -- rooted fast, unable to step and unable to DASH (a swordarm may\n"
      "still swing; an archer is bound cold), both torn loose when the cords slacken.\n"
      "The net leaves your hand and lands where it caught -- go and take it up\n"
      "again. The crowned, the sworn and the dead shrug it off." },
    // --- Batch 383 (owner round-25: "early mid-game (depths 3-5) are the most boring
    // and flat now... [the item rework's] items added were in the power class above
    // it") -- the MID BAND gets its own toys. Four verb/situation items whose VAL
    // gates land their intros on d3-4 (window closes intro+4), so the middle floors
    // hand out PLAY, not just numbers. ---
    // b417 (round-31 logs: the one-hand ladder stalled at ~21 from d3 clear to d6 while
    // monster HP doubled): the pick IS the missing mid rung -- damage ~19 -> ~23.
    // b446 (owner round-34: "it does same damage as bearded battleaxe with more accuracy for
    // much less price"): the b417 bump over-shot -- the pick matched the ~23-damage battleaxe
    // while staying cheaper, lighter, more reliable AND digging walls. Nerfed back toward its
    // original ~19 (dam 18+2d4 -> 14+2d4) and repriced 135 -> 160, so it reads as the cheap,
    // reliable, wall-digging MID rung and the battleaxe is the pricier higher-ceiling upgrade.
    // (A weapon strictly BETWEEN them -- the owner's other option -- is a catalog add / save
    // break, deferred to a break round.)
    // b642 (owner round-52: "the player is blind as to the room's contents that they are about to
    // tunnel into"), REWORKED b654 (owner round-53: "it doesn't make any sense for a pickaxe to be
    // able to 'see further'"). Both are right, and the answer is that the knowledge comes from the
    // DIGGING, not from the wielder's eyes: every swing that opens a tile reads the faces within
    // MINER_FACE_RADIUS of it onto the remembered map. Cut a yard and you learn whether the next
    // yard is stone or air -- hollow or solid, by hand and by ear -- but never what stands in it.
    { "Miner's pick ", Weapon, COLOR_YELLOW, 14, false,
      "4..5", "16..22", "0", "0", "6", "0", "0", "161..170",
      "A drop-forged pick that has met a great deal of stone and won every\n"
      "time. Walk into a rock face swinging and the wall simply loses --\n"
      "corridors become a suggestion. Each blow tells you something, too:\n"
      "the ring of the head in the seam says hollow or solid a few paces on,\n"
      "so a tunnel is dug knowing -- never what waits at the end of it.\n"
      "Bites flesh nearly as well as basalt." },
    // (b648, owner round-53: "ring of thorns should not have been added -- it was in a previous
    // iteration and rejected for being too similar to turtonator". The b641 ring is DELETED; the
    // gap it filled between the ring of vigor and the prize rings is closed by the resmooth
    // below instead of by a fourth retaliation item.)
    // b474 (owner round-36): rarity 8 -> 12 -- "decently rare" for one of the two surviving money
    // items. b641: the spelunker's trio window (d3-d6, itemSpelunkerTrio) + RRTY 12 -> 7 (35-40%).
    { "Signet of the bounty board ", Ring, COLOR_YELLOW, 6, false,
      "0", "0", "0", "0", "1", "0", "0", "150..168",
      "A brass seal ring stamped with the guild's open eye. Show the corpse,\n"
      "collect the premium: every kill pays a tenth again in gold. The guild\n"
      "asks no questions it already paid to have answered -- but it pays ONE\n"
      "premium per corpse, and a tally-helm's rings count as the same claim." },
    // b417: temple bronze wards as well as warns -- small flat def joins the mechanic.
    { "Chime of warning ", Amulet, COLOR_CYAN, 8, false,
      "0", "0", "0", "6..8", "1", "0", "0", "172..190",
      "A sliver of temple bronze on a silk cord. The moment something OUT OF\n"
      "SIGHT catches your scent, the chime shivers and names the bearing --\n"
      "an archer's first arrow stops being your first warning." },
};

// The map glyph an item type draws as (was keyed off the TYPE keyword in the old parser).
static char symbolForType(ItemType t) {
    switch(t) {
        case Weapon:    return '|';
        case OffHand:   return ')';
        case Ranged:    return '}';
        case Armor:     return '[';
        case Helmet:    return ']';
        case Cloak:     return '(';
        case Gloves:    return '{';
        case Boots:     return '\\';
        case Ring:      return '=';
        case Amulet:    return '"';
        case Light:     return '_';
        case Scroll:    return '~';
        case Book:      return '?';
        case Flask:     return '!';
        case Gold:      return '$';
        case Ammo:      return '/';
        case Food:      return ',';
        case Wand:      return '-';
        case Container: return '%';
        default:        return '*';
    }
}

// b269 (owner): every (glyph, color) pair the gold-warp may lie with -- see GameData.hpp.
// Reads the raw def tables directly so no template StatRange are rolled (the RNG stream that
// gameplay rides is never consumed by a render-side lookup).
const std::vector<WarpFace>& goldWarpFaces() {
    static std::vector<WarpFace> faces;
    if(faces.empty()) {
        for(size_t i = 0; i < sizeof(MONSTERS) / sizeof(MONSTERS[0]); i++) {
            faces.push_back(WarpFace{ MONSTERS[i].symbol, MONSTERS[i].color });
        }
        for(size_t i = 0; i < sizeof(ITEMS) / sizeof(ITEMS[0]); i++) {
            if(ITEMS[i].artifact) { continue; } // one-of-a-kinds are never counterfeited
            faces.push_back(WarpFace{ symbolForType(ITEMS[i].type), ITEMS[i].color });
        }
    }
    return faces;
}

std::vector<Monster> builtinMonsters() {
    std::vector<Monster> out;
    for(size_t i = 0; i < sizeof(MONSTERS) / sizeof(MONSTERS[0]); i++) {
        const MonsterDef& def = MONSTERS[i];
        Monster m = Monster();
        m.name = def.name;
        m.description = def.desc;
        m.color = def.color;
        m.speed = makeStat(def.speed).roll();  // rolled once per run, as the parser did
        m.traits = def.traits;
        m.HP = makeStat(def.hp).roll();
        m.damage = makeStat(def.dam);
        m.symbol = def.symbol;
        m.rarity = def.rarity;
        m.evasion = makeStat(def.dodge).roll();
        m.accuracy = makeStat(def.acc).roll();
        if(def.vision > 0) m.visionRange = def.vision; // 0 = keep MONSTER_VISION_RANGE
        out.push_back(m);
    }
    return out;
}

std::vector<Item> builtinItems() {
    std::vector<Item> out;
    for(size_t i = 0; i < sizeof(ITEMS) / sizeof(ITEMS[0]); i++) {
        const ItemDef& def = ITEMS[i];
        out.push_back(Item(def.type, def.name, def.desc, def.color, def.rarity, def.artifact,
                           makeStat(def.dam), makeStat(def.hit), makeStat(def.dodge), makeStat(def.def),
                           makeStat(def.weight), makeStat(def.speed), makeStat(def.attr), makeStat(def.val),
                           symbolForType(def.type)));
        // Batch 78: bake the per-run "+0/+1 more" onto the multi-pace speed trinkets. SPEED and
        // SPECIAL are FLAT stats (b622: they are marched with, not rolled at a moment), so the
        // per-run randomness lands in the value here, once, rather than flickering every recompute.
        Item& it = out.back();
        std::string nm = cleanName(it.name);
        if(nm == "Ring of speed") {
            it.speed   = StatRange(RING_SPEED_MOVE + generateValue(0, 1), 0); // feet
            it.special = StatRange(RING_SPEED_ARM  + generateValue(0, 1), 0); // both arms
        } else if(nm == "The Cloak of Levitation") {
            it.speed   = StatRange(CLOAK_LEV_ATK + generateValue(0, 1), 0);   // melee arm
            it.special = StatRange(CLOAK_LEV_RNG + generateValue(0, 1), 0);   // draw arm
        } else if(nm == "The Heart of the Ocean") {
            // b478 (owner round-36): attack speed and ranged speed both drawn once per run
            // (a flat stat thereafter). NO move speed anymore.
            it.speed   = StatRange(HEART_ARMSPD_MIN + generateValue(0, HEART_ARMSPD_SPAN), 0); // melee arm
            it.special = StatRange(HEART_ARMSPD_MIN + generateValue(0, HEART_ARMSPD_SPAN), 0); // draw arm
        } else if(nm == "Fallen glaive") {
            it.symbol = '*'; // b239 (owner): the grounded sister reads as the thrown spark it
                             // is -- and flashes like an artifact (Render::itemColor)
        }
    }
    return out;
}
