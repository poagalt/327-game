// THE ASCENT BESTIARY (branch crown_ascent_v2). Twenty-one species: sixteen of the
// labyrinth's own fury plus (b797) FIVE returning descent elites whose rows here carry
// ascent-tier stats under their exact descent names. Nothing else of the descent's catalog
// walks these layers (ascentEnterClimb swaps d->baddies wholesale, so even a guardian's
// minion call draws from THIS table).
// Same construction contract as GameData's builtinMonsters: names carry ONE trailing
// terminator space (cleanName strips it), SPEED/HP/DODGE/ACC roll once per run, DAMAGE
// stays dice. Six species carry a bespoke verb (turn/AscentTurn.cpp); the rest are trait
// composition. INTRO BANDS: a species walks every layer <= its intro layer -- the climb
// counts DOWN from 9, so the roster thickens as the player rises. Stats are FLAT across
// the climb (artifact-count scaling in populateAscentMonsters is the only ramp).
// Glyph note: six rows reuse a DESCENT letter at a different color -- the two catalogs
// never share a floor, so the silhouettes cannot collide in play.
#include <ncurses.h> // the COLOR_* palette names
#include "Entities.hpp"
#include "GameConstants.hpp"
#include "StatRange.hpp"
#include "Items.hpp" // cleanName
#include "Ascent.hpp"

struct AscentDef {
    const char* name;   // trailing space: cleanName() strips one terminator byte
    char symbol;
    int color;
    int traits;
    const char* speed;
    const char* hp;
    const char* dam;    // dice, rolled per blow
    const char* dodge;  // innate dodge percent
    const char* acc;    // innate accuracy percent (catalog scale: deep elites sit ~13..18)
    int rarity;         // draw weight, 0-100 (high = common)
    int introLayer;     // highest climb layer it walks (the climb counts down from 9)
    int kind;           // AscentKind -- the mechanics key
    const char* desc;
    int vision;         // 0 = MONSTER_VISION_RANGE
};

static const AscentDef ASCENT_MONSTERS[] = {
    { "Grudge Hound ", 'd', ORANGE_PAIR,
      INTELLIGENCE | PACK | FLANKER,
      "15..16", "55..75", "26..40", "20", "11..13", 85, 9, ASC_HOUND,
      "A lean thing of sinew and spite that runs in threes. It does not want the\n"
      "door you are holding -- it wants the side of you the door isn't guarding,\n"
      "and its packmates are already loping wide to take it.", 10 },
    { "Mortar Husk ", 'U', GRAY_PAIR,
      INTELLIGENCE | PACK | CRUSHER,
      "7..8", "110..140", "32..48", "0", "13..15", 75, 9, ASC_HUSK,
      "Bricks that remember being a wall, leaning into you two abreast. Slow as\n"
      "settling stone and about as easy to argue with; a braced shield only gives\n"
      "its fists something to tear away. Split the pair -- shoulder to shoulder\n"
      "is where the masonry hits hardest.", 8 },
    { "Cornice Howler ", 'Y', COLOR_YELLOW,
      INTELLIGENCE | HERALD | SKITTISH,
      "13..14", "45..60", "10..18", "25", "8..10", 30, 9, ASC_HOWLER,
      "Something thin perched at the junction, watching. It barely fights and it\n"
      "does not need to: if it sings, everything on the layer hears where you\n"
      "are. Hurt it and it flees to watch from somewhere worse.", 14 },
    // b797 (owner round-76): reworked -- it hunts by EYE from very far, and the latch is the
    // NOTICE, not the touch: the moment it sees your lamp the circle pulls in to a quarter,
    // and only its death lets the light back out. One firm blow still ends it; first you
    // must find it in the dark it made.
    { "Wick Leech ", 'i', COLOR_BLUE,
      INTELLIGENCE | TELEPATHY,
      "16..18", "20..30", "4..8", "30", "10..12", 65, 9, ASC_LEECH,
      "A pale flutter that loves nothing in the world but your lamp, and eyes\n"
      "that find it from the far end of the layer. The moment it sees the flame\n"
      "it begins to drink, wherever it hangs -- and the dark walks in close and\n"
      "STAYS until the thing is dead. One firm blow ends it. First, find it.", 20 },
    { "Grief Echo ", 'I', COLOR_CYAN,
      INTELLIGENCE | SPECTRAL,
      "11..12", "60..80", "10..18", "20", "15..17", 35, 9, ASC_ECHO,
      "It is shaped like the moment after you swing. Strike anything while it\n"
      "stands near and it drinks the sound of the blow -- then your own violence\n"
      "comes back down the corridor, and no armor argues with it. Starve it of\n"
      "sounds and it claws at thin air.", 10 },
    { "Wallwright ", 'N', COLOR_WHITE,
      INTELLIGENCE,
      "8..9", "200..250", "30..45", "0", "12..14", 25, 9, ASC_WRIGHT,
      "A mason of the labyrinth's own hate. It drags its trowel through the air\n"
      "and dust begins to settle by the door; a breath later, stone stands where\n"
      "your way out was. Stand on the settling dust to spoil the pour -- or kill\n"
      "the wright, and its masonry sighs back into rubble.", 12 },
    { "Grudgestone Maw ", 'u', COLOR_RED,
      INTELLIGENCE | TELEPATHY | TUNNELING | CRUSHER,
      "6..7", "240..300", "70..100", "0", "12..14", 20, 9, ASC_MAW,
      "Stone grinding against stone, closer than it was. It knows where you are\n"
      "through every wall ever built, it digs, and it has never once hurried --\n"
      "you can outpace it forever and outwait it nowhere. Its bite folds raised\n"
      "shields in half.", 10 },
    { "Whistling Spite ", 'v', COLOR_GREEN,
      INTELLIGENCE | ARCHER | SPECTRAL | REFLEX | FLANKER,
      "15..17", "25..40", "14..22", "35", "10..12", 60, 8, ASC_SPITE,
      "A thin whistling, then a cold line through your shoulder -- the mail never\n"
      "mattered. Your own arrows seem to bend around it; the only argument it\n"
      "respects is a blade arriving. It folds to a single stiff blow.", 14 },
    { "Cloister Bull ", 'q', GRAY_PAIR,
      INTELLIGENCE | CRUSHER,
      "7..8", "190..240", "20..30", "0", "15..17", 25, 6, ASC_BULL,
      "A hulk of fitted flagstones that lowers its head, and suddenly the\n"
      "corridor is a chute. When the hooves come, the wall receives whatever\n"
      "they connect with -- sidestep the painted lane and it ruins itself\n"
      "against the doorframe instead.", 12 },
    { "Patient Rancor ", 'r', COLOR_MAGENTA,
      INTELLIGENCE | OPPORTUNIST | ASSASSIN | SPECTRAL,
      "12..14", "90..120", "24..36", "25", "13..15", 25, 6, ASC_RANCOR,
      "At the edge of the lamplight, something is content to wait. It commits\n"
      "the moment your hands are full -- and its cuts arrive somewhere behind\n"
      "your armor, in places that should have been behind bone.", 10 },
    { "Twinned Lament ", 'x', COLOR_BLUE,
      INTELLIGENCE | PACK,
      "11..12", "100..130", "36..52", "15", "13..15", 30, 5, ASC_LAMENT,
      "Two figures that move as one thought in two bodies. Kill one carelessly\n"
      "and a keening rises -- the survivor comes on faster than grief should\n"
      "allow, and its blows stop respecting armor. Drop both together, or\n"
      "meet the widow.", 12 },
    { "Starveling Court ", 'y', COLOR_MAGENTA,
      INTELLIGENCE | PACK | FLANKER | OPPORTUNIST | TELEPATHY | ASSASSIN,
      "14..16", "60..80", "20..30", "30", "13..15", 65, 5, ASC_COURT,
      "Thin figures take the corners of the room like a verdict. The noose\n"
      "holds at arm's length and tightens only when you commit to something\n"
      "else. A wall at your back halves the ring; a doorway breaks it.", 12 },
    { "Anathema of Egress ", '&', COLOR_RED,
      INTELLIGENCE | CRUSHER | REFLEX,
      "10", "420..500", "55..80", "0..10", "15..17", 10, 1, ASC_ANATHEMA,
      "Something vast unfolds across the last doorway, and it moves when you\n"
      "move -- exactly when you move, never more and never less. When it raises\n"
      "both fists the stones beneath you flare; that beat belongs to your feet,\n"
      "not your blade.", 14 },
    // ---- b797 (owner round-76): three new verbs ----------------------------------------
    { "Seam Haunt ", 'w', ORANGE_PAIR,
      INTELLIGENCE,
      "12..14", "70..95", "28..40", "15", "13..15", 40, 9, ASC_HAUNT,
      "Every corridor here was cut through something, and not all of it moved\n"
      "out of the way. It folds itself into the seam beside the walked path and\n"
      "waits for footsteps -- then the wall is not a wall anymore. There is no\n"
      "tell. There is only walking corridors like everything in them hates you,\n"
      "which, here, it does.", 0 },
    { "Fetterling ", 'c', COLOR_WHITE,
      INTELLIGENCE,
      "13..15", "55..75", "18..26", "20", "13..15", 45, 8, ASC_FETTER,
      "A small stooped thing dragging a length of chain that was forged for a\n"
      "bigger prisoner. Its blows are nothing much -- but the chain loves an\n"
      "ankle, and for a few strides after it touches you the climb is something\n"
      "you are hauling uphill. In a crowd, that is the whole difference.", 10 },
    { "Grudge Sapper ", 'm', ORANGE_PAIR,
      INTELLIGENCE | TELEPATHY | TUNNELING,
      "10..12", "90..120", "26..38", "10", "12..14", 35, 9, ASC_SAPPER,
      "You hear it working somewhere under the ground you have already crossed.\n"
      "It does not dig toward you -- it digs toward where you WERE, and it comes\n"
      "up in the lit, empty ground behind you with the patience of a held\n"
      "grudge. Whatever door you are watching, it is not the one it uses.", 10 },
    // ---- b797 (owner round-76): "the strongest and rarest monsters from the descent" ----
    // The five elites who noticed something climbing past them. Names match their descent
    // rows EXACTLY (a name is the key, b766) so a player who met one below knows it at
    // sight -- but these rows carry ascent-tier stats, not the catalog's depth-scaled ones.
    { "Amazon Lich Queen ", 'p', COLOR_WHITE,
      INTELLIGENCE | SPECTRAL | TELEPATHY,
      "13..15", "150..190", "34..48", "25", "14..16", 20, 7, ASC_LICH,
      "You met her majesty below, or something that wore her robes. She has\n"
      "climbed after you the whole way, unhurried, and the ascent parts around\n"
      "her like a court. No shield of steel will fully stop a hand that isn't\n"
      "wholly there.", 12 },
    { "Durin's Bane ", 'B', COLOR_RED,
      INTELLIGENCE | TELEPATHY | CRUSHER,
      "14..16", "200..260", "40..56", "0", "13..15", 12, 5, ASC_BANE,
      "Shadow and flame do not stay buried. It has abandoned the deep roads to\n"
      "stand in yours, and the whip of fire goes around, over, and through any\n"
      "guard you raise. The mountain's own anger, climbing.", 12 },
    { "Titan ", 'M', COLOR_GREEN,
      INTELLIGENCE | TUNNELING | CRUSHER,
      "8..9", "260..320", "44..60", "0", "13..15", 15, 6, ASC_TITAN,
      "The namesake of titan-class, fifteen feet of it, and the labyrinth's low\n"
      "ceilings mean nothing to something that renovates as it walks. The club\n"
      "comes down like a verdict; braced steel is a suggestion it declines.", 10 },
    { "C++ Program ", 'C', COLOR_WHITE,
      INTELLIGENCE | TELEPATHY | TUNNELING,
      "9..11", "160..220", "36..50", "0", "13..15", 20, 7, ASC_CPP,
      "It finished compiling. Everything the descent's build was missing has\n"
      "been linked in, and it resolves the shortest path to you through solid\n"
      "rock, one translation unit at a time.", 10 },
    { "Bruce Willis ", 'W', COLOR_WHITE,
      INTELLIGENCE,
      "14..15", "300..345", "30..42", "10", "13..15", 15, 4, ASC_WILLIS,
      "He was on the ninth floor. He is on this one now. He does not explain\n"
      "himself, he does not slow down, and the climb has only made him harder\n"
      "to put down -- yippee ki-yay.", 12 },
};

std::vector<Monster> ascentMonsters() {
    std::vector<Monster> out;
    for(size_t i = 0; i < sizeof(ASCENT_MONSTERS) / sizeof(ASCENT_MONSTERS[0]); i++) {
        const AscentDef& def = ASCENT_MONSTERS[i];
        Monster m = Monster();
        m.name = def.name;
        m.description = def.desc;
        m.color = def.color;
        m.speed = makeStat(def.speed).roll(); // rolled once per run, like builtinMonsters
        m.traits = def.traits;
        m.HP = makeStat(def.hp).roll();
        m.damage = makeStat(def.dam);
        m.symbol = def.symbol;
        m.rarity = def.rarity;
        m.evasion = makeStat(def.dodge).roll();
        m.accuracy = makeStat(def.acc).roll();
        if(def.vision > 0) m.visionRange = def.vision;
        out.push_back(m);
    }
    return out;
}

// Both lookups key on the ONE table above, matched by cleanName -- a renamed row updates
// every mechanic at once (the b766 lesson), and an unknown name is simply trait-only.
static const AscentDef* ascentDefOf(const Monster& m) {
    std::string n = cleanName(m.name);
    for(size_t i = 0; i < sizeof(ASCENT_MONSTERS) / sizeof(ASCENT_MONSTERS[0]); i++)
        if(n == cleanName(ASCENT_MONSTERS[i].name)) return &ASCENT_MONSTERS[i];
    return NULL;
}

int ascentIntroLayer(const Monster& m) {
    const AscentDef* def = ascentDefOf(m);
    return def ? def->introLayer : 9;
}

int ascentKindOf(const Monster& m) {
    const AscentDef* def = ascentDefOf(m);
    return def ? def->kind : ASC_NONE;
}
