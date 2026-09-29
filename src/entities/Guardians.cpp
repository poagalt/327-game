#include <stdlib.h>
#include <ncurses.h>
#include <cctype>         // tolower: the --guardian dev-test name matcher
#include <limits.h>       // INT_MAX: the ringwraith's path-distance room pick (batch 86)
#include <vector>         // the wraith's ranked room list (batch 105: 2nd/3rd-closest spawn)
#include <algorithm>
#include <utility>

#include "Guardians.hpp"
#include "Entities.hpp"
#include "TurnInternal.hpp" // batch 115: bloonSplit enqueues its children (g_events/g_nowTurn)
#include "MapComponents.hpp" // roomIndexOf: the Jabberwock reads a corridor camp (batch 52)
#include "DungeonGenerator.hpp" // batch 182: waveCarve owns the four-way pass (fourWayConnectRooms)
#include "Items.hpp"
#include "GeneralUtil.hpp"
#include "DungeonGenerator.hpp"
#include "PathFinding.hpp" // nonTunnelingDistanceMap: real travel distance for the wraith spawn
#include "GameConstants.hpp"
#include "DebugLog.hpp"
#include "Render.hpp" // b470: restampAllBloons refreshes vision when the body carves a wall

// One row per guardian kind. Stats are hand-tuned mini-boss values for the shallowest
// artifact floor (ARTIFACT_MIN_DEPTH); per floor below it they gain hpStep HP plus
// GUARD_DEPTH_HP_PCT% compounding, +GUARD_DEPTH_DMG_STEP damage base, +GUARD_DEPTH_EVA_STEP
// evasion, and +1 speed per 2 floors (they are spawned AFTER scaleMonsters, so the standard
// depth scaling never touches them). Names/descriptions carry a trailing space because
// cleanName() strips one terminator byte (parser-loaded strings carry a '\r').
typedef struct GuardianDef {
    int kind; const char* name; const char* desc; char symbol; int color; int traits;
    int speed; int hpBase; int hpStep; int dmgLo, dmgSpread; int evasion; // b622: damage is a RANGE (lo..lo+spread)
    const char* hint;
} GuardianDef;

static const GuardianDef GUARDIANS[] = {
    { AK_VORPAL, "the Jabberwock ",
      "Whiffling through the tulgey wood it came. Every wound it takes calls more eyes out of the dark. ",
      'J', COLOR_RED, INTELLIGENCE, 11, 140, 25, 24, 14, 15,
      "It is alone, and yet you feel like many eyes are upon you." },
    // b364 (owner): Medusa retires -- Captain America's Shield gets its rightful keeper.
    // No petrify; his fight is the metal arm (catch/return, the half-HP falter-then-rage)
    // plus a marksman's rifle at range. Slightly quicker and harder to pin than she was --
    // he trades her lost gaze for training.
    { AK_AEGIS, "the Winter Soldier ",
      "A ghost story with a metal arm. The red star on the shoulder has been painted over; the eyes above it haven't changed since the war. He has already counted your arrows. ",
      'W', COLOR_CYAN, INTELLIGENCE | ARCHER, 11, 130, 20, 26, 14, 15,
      "his metal arm looks quicker than your bowstring -- whatever you loose at him, he means to catch. And something in him strains against its leash." },
    { AK_CLOAK, "a marble gargoyle ",
      "Stone made flesh, or flesh made stone. Its stubby wings heave it aloft in short, laboring bursts. ",
      'G', COLOR_WHITE, INTELLIGENCE, 16, 150, 25, 28, 10, 15, // spd 12->16 (batch 86: a faster archetype)
      "It has wings, but they don't look like they can hold its weight for long" },
    { AK_ONE_RING, "the Witch-King of Angmar ", // b320 (owner): the ringwraith earns his name
      "Struck down by the blades of Merry and Eowyn, arisen as a spirit of malevolence - it says nothing, but its hatred is palpable and its desire for power insatiable. ",
      'W', COLOR_MAGENTA, INTELLIGENCE, 13, 135, 20, 27, 14, 20,
      // b340 (owner): the hint used to BE the bend-event line, so the sighting banner replayed
      // it and his first appearance never said who he was. Now the banner NAMES him; the wet
      // snapping noises sound only when the bend actually fires (TurnHandler).
      "it is the Witch-King of Angmar -- the gray husks shambling around you all move at his will, and he cowers behind them, never facing you while a thrall still stands in the way." },
    { AK_TORCH, "a lidless eye ",
      "A vast unblinking eye on a stalk of scarred muscle. Its gaze is a furnace; there is nowhere it does not look. ",
      'O', COLOR_RED, INTELLIGENCE, 8, 120, 20, 22, 18, 5,
      "" }, // dynamic -- see guardianHint()
    { AK_MAJORA, "Master Kohga ", // b320 (owner): the mimic was the Yiga clan all along
      "Top banana of the Yiga clan. He'll slip you up real good. ",
      'm', COLOR_YELLOW, INTELLIGENCE, 15, 160, 20, 30, 14, 20, // b123 ERRATIC dropped (smart hunter/fleer); b152 HP 110->160 (owner)
      "Better Inspect your surroundings carefully..." },
    { AK_BOOTS, "a quicksilver wraith ",
      "A smear of silver where a creature should be. Between your heartbeats it has already moved twice. ",
      'Q', COLOR_CYAN, INTELLIGENCE, 14, 100, 15, 18, 10, 25,
      "it looks impossibly quick" },
    { AK_GLOVES, "a boxing kangaroo ",
      "It bounces on its tail, gloves up, weaving. The far wall has a dent in it shaped like the last challenger. ",
      'K', COLOR_RED, INTELLIGENCE, 12, 145, 25, 28, 14, 15,
      "those gloves look like they could hit you across the room. You wouldn't want to get slammed into the ropes - or a wall - by those." },
    { AK_CHUG, "a bloated hoarder ",
      "Swollen, wheezing, and never far from the dripping bag it guards jealously. Things inside it are still moving. ",
      'H', COLOR_GREEN, INTELLIGENCE, 9, 160, 25, 26, 14, 5,
      "This bloated monster has a bag of its own. What could it be carrying inside?" },
    { AK_INFINITY, "an elven deadeye ",
      "It has already ranged you, read the wind, and nocked. It sees exactly as far as you do -- and shoots farther than it should. ",
      'E', COLOR_GREEN, INTELLIGENCE | ARCHER, 12, 100, 15, 24, 10, 20,
      "it wields a bow, and looks cunning - it will not approach you, and stays far away as to make you less confident in your own aim" },
    { AK_KAPPALA, "a blood fiend ",
      "Gaunt until it feeds. Every drop it takes from you goes somewhere you will regret. ",
      'F', COLOR_RED, INTELLIGENCE, 11, 130, 20, 22, 10, 15,
      "its eyes turn red with bloodlust - it looks like it will go into a killing frenzy if it draws blood" },
    { AK_CHAINMAIL, "a gilded doppelganger ",
      "Its skin is beaten gold, polished to a scream. Strike it and count again how many of it there are. ",
      'D', COLOR_YELLOW, INTELLIGENCE, 11, 140, 20, 26, 14, 10,
      "its skin looks blindingly bright" },
    { AK_KEEPER, "a relic keeper ",
      "A hulking warden sealed into tarnished vault-plate. Whatever it was before, only the oath is left. ",
      'V', COLOR_YELLOW, INTELLIGENCE, 11, 150, 22, 28, 14, 12,
      "it grips its charge close -- it will not part with the treasure while it stands" },
    { AK_DAISHO, "a ronin shade ",
      "A masterless swordsman's ghost, paired blades still sharp. It reads your stance and answers with its own. ",
      'R', COLOR_CYAN, INTELLIGENCE, 16, 135, 20, 26, 10, 20,
      "The monster brandishes its two swords and takes a Defensive stance..." },
    // --- Batch 113 (owner spec): the artifact guardians become NAMED fights -------------
    { AK_GUTSU, "Gutsu ",
      "A scarred swordsman built like a siege engine, blade already mid-figure. He doesn't swing once at anything. ",
      'G', COLOR_WHITE, INTELLIGENCE, 12, 150, 22, 15, 6, 15,
      "It looks like it knows how to combo." },
    { AK_METAKNIGHT, "Meta Knight ",
      "A small round knight wrapped in a night-blue cape, golden eyes unblinking above the mask. The cape is the trick. ",
      'M', COLOR_BLUE, INTELLIGENCE, 15, 185, 20, 30, 10, 25, // batch 132 (owner): was a pushover -- HP 120->185, dmg 20->28
      "You sense that guarding is useless." },
    { AK_ARCHIVES, "the Keeper of the Archives ",
      "A tall figure of ink and vellum, a longbow of rolled ledgers in hand. Every kill you make here turns one of its pages -- and every page is about YOU. ",
      'A', COLOR_YELLOW, INTELLIGENCE | ARCHER, 11, 140, 20, 24, 10, 10,
      // b759: the hint has to say what the fight IS, because the fight is a conversation about your
      // loadout. Not what it will do -- which card it files is for the player to watch it decide.
      "it is not watching you. It is FILING you -- your guard, your reach, your habits. Whatever you have brought, it is reading the part of it you rely on most." },
    { AK_STURM, "Sturm ",
      "A towering figure in a high-collared crimson coat, face hidden behind a mirrored visor. The air above him whistles. ",
      'S', COLOR_RED, INTELLIGENCE | TELEPATHY, 6, 220, 24, 32, 12, 33, // b122 slow tanky COMMANDER; b156 TELEPATHY -- a layer-wide caller senses the player anywhere; b228 dmg 24->30 (owner: when he turns to fight he is "no pushover")
      "The Black Hole CO leader... its tactical knowledge gives all evil around it strength and intelligence." },
    // Batch 114: Gary himself is a PUSHOVER by the numbers -- untouchable while his
    // Pokemon stand (TurnHandler), then exactly these stats once beaten ("GET HIM!").
    { AK_GARY, "Gary ",
      "A smug trainer in a spiked collar, arms crossed, already celebrating. Something enormous shifts in the shadow behind him. ",
      'g', COLOR_YELLOW, INTELLIGENCE, 12, 50, 0, 5, 0, 0,
      "You will have to beat its Pokemon before taking it on." },
    // Batch 115: fixed owner-spec stats (the spawn override pins them -- never depth-
    // scaled). Its shove, pin-kill and the BFB/MOAB split live in TurnHandler/bloonSplit.
    { AK_ZOMG, "ZOMG ",
      "A zeppelin of malevolent green rubber, wider than the corridor and utterly unbothered by that. It is coming this way. ",
      // b783 (owner round-75): TUNNELING -- "wider than the corridor and utterly unbothered"
      // was always the spec; now it really does bash through rock (its wall-breaks carry
      // twice as far as any other tunneler's, with a red first-hear line -- TurnHandler).
      'Z', COLOR_GREEN, TELEPATHY | TUNNELING, ZOMG_SPEED, ZOMG_HP, 0, ZOMG_SHOVE_DMG, 0, 0,
      "Don't let it leak out of the dungeon wall!" },
    // Batch 116: a walking cauldron. Melee near it burns both ways; at half HP it dumps
    // the pot (fire + two armor pieces scald-locked off) -- TurnHandler carries all of it.
    { AK_BULDAK, "Samyang Buldak 2x ",
      "A shambling iron pot of neon-red broth, twice as spicy as anything has a right to be. The steam alone waters your eyes. ",
      'X', COLOR_RED, INTELLIGENCE, 10, 155, 22, 24, 10, 10,
      "You sense: OHHHHH MY GOD IT'S SO HOT!!!" },
    // Batch 117: the parries, the patience, the combo tree and the room-bound AI all
    // live in TurnSupport/TurnHandler -- these numbers are just his poke.
    { AK_LEO, "MkLeo's joker ", // b320 (owner): the GOAT arrives in his best character
      "The spirit of the GOAT in his best character. His legendary neutral and silky smooth combos will be hard to beat. ",
      'j', COLOR_RED, INTELLIGENCE, 13, 140, 20, 16, 6, 20,
      "This fight will no doubt draw a crowd - don't let him find his flow! Step onto his "
      "stage and there is no leaving until one of you falls." },
    // Batch 118: one row stands for every zombie in the horde (fixed stats, never depth-
    // scaled). The carve, the swarm fill and the flanker release live below/in TurnHandler.
    { AK_WAVE, "a Final Wave zombie ",
      "Hello, we are about to launch an all-out attack on your houze. Sincerely, the Zombies. ",
      'z', GRAY_PAIR, INTELLIGENCE | PACK | TELEPATHY, WAVE_SPEED, WAVE_HP, 0, WAVE_DMG, 0, 0, // b155: TELEPATHY (owner) -- once loosed the whole horde paths true (fixes flanker clumping); b191: INTELLIGENCE too (owner) -- zombies take the smart path, not the straight line
      "You sense: uh... that's a lot of zombies." },
};
static const int GUARDIAN_COUNT = (int) (sizeof(GUARDIANS) / sizeof(GUARDIANS[0]));

static const GuardianDef* guardianDef(int kind) {
    for(int i = 0; i < GUARDIAN_COUNT; i++)
        if(GUARDIANS[i].kind == kind) return &GUARDIANS[i];
    return NULL;
}

bool artifactIsHeart(const std::string& artifactName) {
    return artifactName == "The Heart of the Ocean";
}

int guardianKindForArtifact(const std::string& n) {
    if(n == "The Soulsword")                return AK_VORPAL; // b321: the reforged vorpal blade
    if(n == "Captain America's Shield")     return AK_AEGIS; // b322: nee the Aegis
    if(n == "The Cloak of Levitation")      return AK_CLOAK;
    if(n == "The One Ring")                 return AK_ONE_RING;
    if(n.find("Wicked Lasers") != std::string::npos) return AK_TORCH;
    if(n == "Majora's Mask")                return AK_MAJORA;
    if(n == "Sonic's Blue High-Tops")            return AK_BOOTS;
    if(n == "Mike Tyson's Gloves")          return AK_GLOVES;
    if(n == "Chug Jug")                     return AK_CHUG;
    if(n == "Pixilated Crossbow")           return AK_INFINITY; // b209: renamed (was Infinity-Enchanted Bow)
    if(n == "The Kappala")                  return AK_KAPPALA;
    if(n == "Gold-Laced Chainmail")         return AK_CHAINMAIL;
    if(n == "Miyamoto's Daisho")            return AK_DAISHO;
    if(n == "Mysterious Pokeball")        return AK_GARY;   // batch 114/125: Champion Gary carries it
    if(n == "The Glaive Lord's Quartet")    return AK_ZOMG;   // batch 115: pop it 21 times
    if(n == "The XXL Hotpot Bowl")          return AK_BULDAK; // batch 116: 2x spicy
    if(n == "Shield-bubble armor")          return AK_LEO;    // batch 117: the GOAT
    if(n == "Kirby's Tablecloth")           return AK_METAKNIGHT;   // batch 113: named fights
    if(n == "The Sensei's Wraps")           return AK_GUTSU;
    if(n == "The Ring of the Great Library") return AK_ARCHIVES;
    if(n == "Nell's CO Charm")              return AK_STURM;
    if(n == "Spikeweed Shoes")              return AK_WAVE;   // batch 118: the all-out attack
    return AK_NONE; // incl. the Heart of the Ocean, whose floor IS the guardian
}

// Dev artifact-test (--guardian): case-insensitive substring test.
static bool ciSub(const std::string& hay, const std::string& needle) {
    if(needle.empty()) return false;
    std::string h, n;
    for(size_t i = 0; i < hay.size(); i++)    h += (char) tolower((unsigned char) hay[i]);
    for(size_t i = 0; i < needle.size(); i++) n += (char) tolower((unsigned char) needle[i]);
    return h.find(n) != std::string::npos;
}
bool artifactMatchesGuardianQuery(const std::string& artifactCleanName, const std::string& query) {
    if(ciSub(artifactCleanName, query)) return true;                 // by artifact name
    const GuardianDef* def = guardianDef(guardianKindForArtifact(artifactCleanName));
    if(def && ciSub(std::string(def->name), query)) return true;    // by guardian name
    return false;
}

std::string guardianHint(const Monster& m) {
    if(m.artifactKind == AK_TORCH) // dynamic: has its heat already reached the player?
        return m.guardState2 > 0 ? "It's clearly the source of that burning sensation."
                                 : "it emits a burning aura";
    const GuardianDef* def = guardianDef(m.artifactKind);
    return def ? def->hint : "";
}

bool guardianAirborne(const Monster& m) {
    // Asymmetric cycle (batch 86): grounded for GUARD_CLOAK_GROUND actions, then aloft for the
    // longer GUARD_CLOAK_AIR -- so the no-melee window is bigger than the exposed one.
    return m.artifactKind == AK_CLOAK && !m.dead
        && (m.guardState % (GUARD_CLOAK_GROUND + GUARD_CLOAK_AIR)) >= GUARD_CLOAK_GROUND;
}

// True if (r,c) is open floor with no occupant/item/stair -- a cell something can spawn on.
static bool openSpawnCell(const Dungeon* d, int r, int c, bool needNoItem) {
    if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) return false;
    const Cell& cl = d->map[r][c];
    if(cl.hardness != 0 || cl.entity) return false;
    if(cl.type == '<' || cl.type == '>' || cl.type == GOLD_PILE_TYPE) return false;
    if(needNoItem && cl.item) return false;
    if(r == d->player->row && c == d->player->col) return false;
    return true;
}

// Ring-searches outward from (nearR,nearC) for an open spawn cell; falls back to random
// floor anywhere. Returns false only on a degenerate (fully packed) floor.
static bool findSpawnCellNear(const Dungeon* d, int nearR, int nearC, int maxRadius,
                              bool needNoItem, int* outR, int* outC) {
    for(int rad = 1; rad <= maxRadius; rad++)
        for(int tries = 0; tries < 40; tries++) {
            int r = nearR + generateValue(-rad, rad), c = nearC + generateValue(-rad, rad);
            if(openSpawnCell(d, r, c, needNoItem)) { *outR = r; *outC = c; return true; }
        }
    for(int tries = 0; tries < 2000; tries++) {
        int r = generateValue(1, MAX_USE_ROW), c = generateValue(1, MAX_USE_COL);
        if(openSpawnCell(d, r, c, needNoItem)) { *outR = r; *outC = c; return true; }
    }
    return false;
}

// Batch 192 (owner: "make sure that no artifact guardian is visible when the player goes
// down to its layer"): true if the ARRIVING player would already see cell (r,c) from the
// stair they land on. Mirrors the player's own sight -- Chebyshev visionDist + a wall-blocked
// ray -- except the Wicked Torch, whose rays run sight-unlimited down open ground. Ground
// lights can't pre-light a guardian: placeUtilityItems runs after the guardian spawns.
static bool arrivalCanSee(const Dungeon* d, int r, int c) {
    int dist = max(abs(r - d->player->row), abs(c - d->player->col));
    if(dist > d->player->visionDist && !playerHasWickedTorch(d->player)) { return false; }
    return clearLineOfSight(*d, d->player->row, d->player->col, r, c);
}

// Batch 227 (owner): sight alone wasn't enough -- a guardian a single wall edge out of the
// stair's view popped into sight on the player's first step (logged: Sturm at Chebyshev 8
// under a vision-10 lantern). Keep every guardian a GUARD_SPAWN_BUFFER walk beyond the
// arriving player's own sight radius so the set-piece is DISCOVERED, never handed over.
static bool arrivalTooClose(const Dungeon* d, int r, int c) {
    int dist = max(abs(r - d->player->row), abs(c - d->player->col));
    return dist < d->player->visionDist + GUARD_SPAWN_BUFFER;
}

// Index of the room containing (r,c), or -1 in a corridor. (DungeonGenerator has its own
// static copy; this one is local so the module stays self-contained.)
static int roomAt(const Dungeon* d, int r, int c) {
    for(int i = 0; i < d->numRooms; i++) {
        const Room& rm = d->rooms[i];
        if(r >= rm.startPos.row && r <= rm.endPos.row && c >= rm.startPos.col && c <= rm.endPos.col)
            return i;
    }
    return -1;
}

// b767 (owner round-67 #9): ONE test for "is this room an arena Meta Knight can fight a bullet
// hell in". It used to be an inline area comparison written out at FOUR sites -- the pool filter,
// two sight-duck relocation filters and the post-spawn carve decision -- and area alone let a
// 3x16 corridor through, which is the room the owner's duel was fought in. Both dimensions must
// clear MK_MIN_ROOM_DIM as well, so a 3-lane fan can never cover every row at once. One
// predicate, so a future rule cannot be enforced on three of the four paths.
static bool mkArenaRoomFits(const Room& rm) {
    int h = rm.endPos.row - rm.startPos.row + 1;
    int w = rm.endPos.col - rm.startPos.col + 1;
    return h >= MK_MIN_ROOM_DIM && w >= MK_MIN_ROOM_DIM && h * w >= MK_MIN_ROOM_AREA;
}

// The mimic's costume: a random PRIZE-tier item (the power band right below artifacts),
// so the bait is always worth walking to. Falls back to any non-artifact gear template.
static Item* pickDecoyItem(Dungeon* d) {
    int idxs[512], n = 0;
    for(size_t i = 0; i < d->errorCheck.size() && n < 512; i++) {
        Item& it = d->errorCheck.at(i);
        if(!it.isArtifact && it.type != Food && it.type != Ammo && itemValue(it) >= HIGH_VALUE_RRTY)
            idxs[n++] = (int) i;
    }
    if(n == 0)
        for(size_t i = 0; i < d->errorCheck.size() && n < 512; i++)
            if(!d->errorCheck.at(i).isArtifact && d->errorCheck.at(i).type == Weapon)
                idxs[n++] = (int) i;
    if(n == 0) return NULL;
    return &d->errorCheck.at(idxs[generateValue(0, n - 1)]);
}

static void depthScaleMinion(Monster& m, int depth); // defined below; the hoarder's escorts use it
static void waveCarve(Dungeon* d, int* outR, int* outC); // defined below; the Final Wave's remodel (b118)
static void leoCarveGallery(Dungeon* d, int roomIdx);    // defined below; MkLeo's audience ring (b334)

void spawnFloorGuardian(Dungeon* d, int depth, int kind, int artIdx) {
    const GuardianDef* def = guardianDef(kind);
    if(!def || d->numMons >= maxMonsterSlots(d)) return;
    // b796: anchored on GUARD_SCALE_BASE_DEPTH (5), NOT the spawn gate -- when the artifact
    // window moved to 6..9 this line would otherwise have quietly weakened every guardian by
    // one floor (t rebases with the gate; the ladder's floor-5 baseline must not).
    int t = depth - GUARD_SCALE_BASE_DEPTH;
    if(t < 0) t = 0;
    // Descent scaling: the linear hpStep alone fell far behind the rabble's compounding
    // +25%-HP-per-depth ramp (a depth-8 Jabberwock had 215 HP on a floor of 300-HP trash --
    // playtests called deep guardians pushovers). HP now also grows GUARD_DEPTH_HP_PCT% per
    // floor, and the damage/evasion steps are steeper. Floor-5 stats are unchanged (t = 0).
    int hp = (def->hpBase + def->hpStep * t) * (100 + GUARD_DEPTH_HP_PCT * t) / 100;
    Monster g(def->traits, 0, 0, def->speed + t / 2, def->name, def->desc, def->color,
              hp, 0, def->symbol,
              StatRange(def->dmgLo + GUARD_DEPTH_DMG_STEP * t, def->dmgSpread));
    g.dead = 0;
    g.artifactKind = kind;
    g.evasion = min(def->evasion + GUARD_DEPTH_EVA_STEP * t, GUARD_EVA_CAP);
    g.accuracy = 0; // b400 (owner): depth-derived accuracy buff removed -- guardians never had
                    // an innate ACC, so their whole accuracy WAS the depth buff (now none)
    // b469 (owner round-35): scale the guardian's MENACE by how many artifacts the player
    // ALREADY carries (worn + pack) -- a powered-up build faces a fiercer warden, sharp enough
    // to land on a dodge-stacker (b400 had left every guardian at 0 acc). Applied BEFORE the
    // CHUG/BULDAK half-HP snapshots below; skipped for the pinned ZOMG/WAVE (their fixed numbers
    // ARE the fight). The first guardian a run meets holds nothing, so it is unchanged; the
    // bounty is capped (GOLD_KILL_EFFORT_CAP) so a tougher guardian pays no more gold.
    if(kind != AK_ZOMG && kind != AK_WAVE) {
        int held = 0;
        for(int i = 0; i < EQUIP_SLOTS; i++)
            if(d->player->equipment[i].type != NONE && d->player->equipment[i].isArtifact) held++;
        for(int i = 0; i < d->player->itemCt; i++)
            if(d->player->inventory[i].isArtifact) held++;
        if(held > 0) {
            g.HP = g.HP * (100 + GUARD_ARTIFACT_HP_PCT * held) / 100;
            g.spawnHP = g.HP; // keep the shade/wounded baseline in step with the scaled pool
            int dmgBump = g.damage.avg() * GUARD_ARTIFACT_DMG_PCT * held / 100;
            g.damage = StatRange(g.damage.get_base() + dmgBump, g.damage.get_spread());
            g.accuracy = min(GUARD_ARTIFACT_ACC * held, GUARD_ARTIFACT_ACC_CAP);
            debugLogEvent("GUARD %s menace-scaled for %d held artifact(s): HP %d dmgBase %d acc %d",
                          cleanName(g.name).c_str(), held, g.HP, g.damage.avg(), g.accuracy);
        }
    }
    if(kind == AK_TORCH)  g.visionRange = TORCH_GUARD_VISION;
    if(kind == AK_CHUG)   { g.guardState = GUARD_CHUG_HEALS; g.guardState2 = g.HP; }
    if(kind == AK_DAISHO) g.guardState = generateValue(0, 2); // opening stance
    if(kind == AK_ARCHIVES) { d->archivesAnnounce = true; g.visionRange = 12; } // b113:
                          // announced on ARRIVAL (the flee-ban reads the kind directly);
                          // a sentry needs long eyes to work its ledger-bow
    if(kind == AK_ZOMG) { // batch 115: the owner's numbers ARE the fight -- undo the
                          // guardian depth ramp, and it MARCHES from the moment it exists
        g.HP = ZOMG_HP; g.speed = ZOMG_SPEED; g.damage = StatRange(ZOMG_SHOVE_DMG, 0);
        g.evasion = 0; g.accuracy = 0; g.aware = true;
        g.noBounty = true; // batch 120: the 21-body family pays ONE guardian bounty on the last kill
    }
    if(kind == AK_BULDAK) g.guardState2 = g.HP; // batch 116: spawn HP (b645: the dump reads the
                                                // first-hit latch instead; this is the log's basis)
    if(kind == AK_WAVE) { // batch 118: every zombie is exactly this -- no depth ramp
        g.HP = WAVE_HP; g.speed = WAVE_SPEED; g.damage = StatRange(WAVE_DMG, 0);
        g.evasion = 0; g.accuracy = 0; g.hordeHeld = true;
    }
    // The quicksilver wraith is pinned to the PLAYER'S pace: twice their speed at spawn.
    if(kind == AK_BOOTS)  g.speed = max(2 * d->player->speed, g.speed);

    int r = -1, c = -1;
    if(kind == AK_WAVE) {
        // Batch 118: the horde's arrival remodels the floor (2-wide corridors + a fresh
        // room) and it musters there -- the rest of the swarm fills in below.
        int wr = -1, wc = -1;
        waveCarve(d, &wr, &wc);
        if(wr < 0 || !findSpawnCellNear(d, wr, wc, 5, false, &r, &c)) return;
    }
    else if(kind == AK_MAJORA) {
        // The mimic doesn't guard the artifact -- it lies in ambush elsewhere, as bait.
        int room = -1, tries = 0;
        while(tries++ < 200) {
            int i = generateValue(0, d->numRooms - 1);
            if(i != d->player->currentRoom) { room = i; break; }
        }
        const Room& rm = d->rooms[room < 0 ? 0 : room];
        for(int k = 0; k < 400 && r < 0; k++) {
            int rr = generateValue(rm.startPos.row, rm.endPos.row);
            int cc = generateValue(rm.startPos.col, rm.endPos.col);
            if(openSpawnCell(d, rr, cc, true)) { r = rr; c = cc; }
        }
        if(r < 0 && !findSpawnCellNear(d, rm.centerPos.row, rm.centerPos.col, 10, true, &r, &c)) return;
    } else {
        // The ringwraith (batch 65, owner) and Sturm (batch 122) NEAR-spawn: their whole
        // identity is commanding/bending the floor's LIVING monsters, so they must arrive while
        // those still breathe. Ranked by true NON-TUNNELING PATH distance from the player (a BFS
        // flood, the pathing the player walks), each takes the SECOND or THIRD closest room at
        // random -- early, but never on the arrival doorstep (batch 86/105 tuning).
        // Batch 141 (owner): every OTHER guardian used to take the room FARTHEST from the player,
        // which buried it behind the whole floor -- many were never met on an early descent. That
        // rule is GONE: pick a RANDOM eligible non-player room instead. EXCEPT the elven deadeye
        // (AK_INFINITY): a kiting sniper wants space, so it still takes the LARGEST room. MkLeo
        // still needs an arena-sized room (his combo drags bodies to corners).
        bool nearSpawn = (kind == AK_ONE_RING || kind == AK_STURM);
        // b272 (owner: "keeper of the archives should spawn far away from the player"): the
        // sentry that studies you FROM AFAR takes one of the two farthest rooms by walked
        // path distance -- the whole floor becomes the ledger it fills while you close in.
        bool farSpawn = (kind == AK_ARCHIVES);
        int** wraithDist = (nearSpawn || farSpawn) ? nonTunnelingDistanceMap(*d) : NULL;
        int best = -1, bestDist = -1;
        if(nearSpawn || farSpawn) {
            std::vector<std::pair<int,int>> ranked; // (path distance, room index), nearest first
            for(int i = 0; i < d->numRooms; i++) {
                if(i == d->player->currentRoom) continue;
                int cr = d->rooms[i].centerPos.row, cc = d->rooms[i].centerPos.col;
                int pd = wraithDist[cr][cc];
                if(pd == INT_MAX) // unreachable center: fall back to Manhattan, heavily deprioritized
                    pd = abs(cr - d->player->row) + abs(cc - d->player->col) + 100000;
                ranked.push_back(std::make_pair(pd, i));
            }
            std::sort(ranked.begin(), ranked.end());
            if(!ranked.empty() && nearSpawn) {
                int lo = ranked.size() >= 2 ? 1 : 0; // skip the closest whenever there's a choice
                int hi = (int)ranked.size() - 1;
                if(hi > 2) hi = 2;                   // ...but stay among the CLOSER rooms (2nd-3rd)
                best = ranked[generateValue(lo, hi)].second;
            } else if(!ranked.empty()) {             // farSpawn: the two FARTHEST rooms
                int hi = (int)ranked.size() - 1;
                int lo = hi >= 1 ? hi - 1 : hi;
                best = ranked[generateValue(lo, hi)].second;
            }
        } else if(kind == AK_INFINITY || kind == AK_ZOMG) {
            // b476 (owner round-36): the ZOMG joins the deadeye in taking the LARGEST room --
            // the 2x3 body (and the space it needs to pivot into its diagonal footprint) wants
            // room. A clearing is carved below to guarantee the fit regardless of what's largest.
            for(int i = 0; i < d->numRooms; i++) {
                if(i == d->player->currentRoom) continue;
                int area = (d->rooms[i].endPos.row - d->rooms[i].startPos.row + 1)
                         * (d->rooms[i].endPos.col - d->rooms[i].startPos.col + 1);
                if(area > bestDist) { bestDist = area; best = i; }
            }
        } else {
            std::vector<int> pool, poolRing; // random among eligible non-player rooms (batch 141)
            for(int i = 0; i < d->numRooms; i++) {
                if(i == d->player->currentRoom) continue;
                if(kind == AK_LEO
                   && (d->rooms[i].endPos.row - d->rooms[i].startPos.row + 1)
                      * (d->rooms[i].endPos.col - d->rooms[i].startPos.col + 1) < LEO_MIN_ROOM_AREA)
                    continue; // MkLeo's arena filter (best<0 fallback saves an all-closet floor)
                // b645 (owner round-53): Meta Knight's bullet hell needs floor to fill -- his
                // room must be at least MK_MIN_ROOM_AREA square tiles (carved below if the
                // floor simply has none that big).
                if(kind == AK_METAKNIGHT && !mkArenaRoomFits(d->rooms[i]))
                    continue; // b767: shape as well as area -- see mkArenaRoomFits
                pool.push_back(i);
                // b334: prefer an arena with border clearance -- room for the gallery (a third
                // of arenas were hugging the border and skipping it); b337: the flush frame
                // only needs 1 tile
                if(kind == AK_LEO
                   && d->rooms[i].startPos.row - 1 >= 1 && d->rooms[i].endPos.row + 1 <= MAX_USE_ROW
                   && d->rooms[i].startPos.col - 1 >= 1 && d->rooms[i].endPos.col + 1 <= MAX_USE_COL) {
                    poolRing.push_back(i);
                }
            }
            if(kind == AK_LEO && !poolRing.empty()) {
                pool = poolRing;
            }
            if(!pool.empty()) best = pool[generateValue(0, (int)pool.size() - 1)];
        }
        if(wraithDist) freeDistMap(wraithDist);
        // b797 (owner round-76, the live report "I spawned in the same room as meta knight
        // on an ascent run"): the old fallback was `best = 0` -- and room 0 IS the player's
        // spawn room on every ascent layer (and on any floor whose arrival lands in room 0).
        // Meta Knight's pool comes back EMPTY on roughly a third of ascent layers (compact
        // bones cap every room at 5x7 = 35 tiles < MK_MIN_ROOM_AREA 48), so his fallback
        // was greeting the player at arm's length on turn one, entrance cutscene at spawn,
        // arena sealed around them. Any OTHER room serves -- he carves his 7x7 pocket
        // wherever he stands; only a genuinely one-room floor still shares.
        if(best < 0) {
            std::vector<int> anyOther;
            for(int i = 0; i < d->numRooms; i++)
                if(i != d->player->currentRoom) anyOther.push_back(i);
            best = anyOther.empty() ? 0 : anyOther[generateValue(0, (int)anyOther.size() - 1)];
        }
        if(!findSpawnCellNear(d, d->rooms[best].centerPos.row, d->rooms[best].centerPos.col,
                              8, false, &r, &c)) return;
    }
    // Batch 192 (owner): the guardian must never stand IN VIEW of the arrival stair -- being
    // greeted by the floor's set-piece from the doorstep skips the whole discovery beat (and
    // round-8 logged the b105 wraith case recurring for other kinds). If the picked cell is
    // visible, duck deeper into the SAME room first, keeping each guardian's spawn identity
    // (the wraith/Sturm near-rooms, the deadeye's big room, Leo's arena, the wave's carved
    // muster); only failing that, take any out-of-sight room cell elsewhere. The Final Wave
    // never leaves its carved room -- the horde raises around this cell. A degenerate
    // fully-in-sight floor keeps the original spot rather than not spawning at all.
    if(arrivalCanSee(d, r, c) || arrivalTooClose(d, r, c)) { // b227: distance gap joins the sight test
        int nr = -1, nc = -1;
        int room = roomAt(d, r, c);
        if(room >= 0) {
            const Room& rm = d->rooms[room];
            for(int k = 0; k < 400 && nr < 0; k++) {
                int rr = generateValue(rm.startPos.row, rm.endPos.row);
                int cc = generateValue(rm.startPos.col, rm.endPos.col);
                if(openSpawnCell(d, rr, cc, kind == AK_MAJORA) && !arrivalCanSee(d, rr, cc)
                   && !arrivalTooClose(d, rr, cc)) {
                    nr = rr; nc = cc;
                }
            }
        }
        for(int k = 0; k < 3000 && nr < 0 && kind != AK_WAVE; k++) {
            int rr = generateValue(1, MAX_USE_ROW), cc = generateValue(1, MAX_USE_COL);
            int rm2 = roomAt(d, rr, cc);
            if(rm2 < 0 || rm2 == d->player->currentRoom) { continue; }
            if(kind == AK_LEO
               && (d->rooms[rm2].endPos.row - d->rooms[rm2].startPos.row + 1)
                  * (d->rooms[rm2].endPos.col - d->rooms[rm2].startPos.col + 1) < LEO_MIN_ROOM_AREA) {
                continue; // his arena rule survives the relocation
            }
            if(kind == AK_ZOMG
               && (d->rooms[rm2].endPos.row - d->rooms[rm2].startPos.row + 1)
                  * (d->rooms[rm2].endPos.col - d->rooms[rm2].startPos.col + 1) < ZOMG_MIN_ROOM_AREA) {
                continue; // b476: the ZOMG's big-room rule survives the sight-duck too
            }
            if(kind == AK_METAKNIGHT && !mkArenaRoomFits(d->rooms[rm2])) {
                continue; // b645: so does Meta Knight's arena rule (b767: shape included)
            }
            if(!openSpawnCell(d, rr, cc, kind == AK_MAJORA)) { continue; }
            if(arrivalCanSee(d, rr, cc)) { continue; }
            if(arrivalTooClose(d, rr, cc)) { continue; } // b227: hold the discovery gap too
            nr = rr; nc = cc;
        }
        if(nr >= 0) {
            debugLogEvent("GUARD kind %d ducked out of the arrival stair's sight: (%d,%d) -> (%d,%d)",
                          kind, r, c, nr, nc);
            r = nr; c = nc;
        } else {
            debugLogEvent("GUARD kind %d in sight of arrival and no hidden cell exists -- keeping (%d,%d)",
                          kind, r, c);
        }
    }
    g.row = r; g.col = c;
    if(monsterIsBloon(g)) { // b470/b477: face the multi-cell body toward the player (8-way) so it trails AWAY at birth
        int f = bloonFacingFromDelta(d->player->row - r, d->player->col - c);
        g.bodyFacing = f >= 0 ? f : 0;
    }
    if(kind == AK_METAKNIGHT) {
        // b645 (owner round-53): "force meta knight's room to be at least 36 square tiles"
        // -- b663 (owner round-54) raises the floor to MK_MIN_ROOM_AREA = 48. The pool filter
        // above prefers a room that already is; on a floor of closets there may be none, so
        // carve an MK_CHAMBER_H x MK_CHAMBER_W (= 49) pocket around his spawn. Breakable rock
        // only -- never a stair, never the unbreakable border.
        // Either way the bounds are recorded on the Dungeon: from here the arena is a place
        // with edges, which is what lighting it and sealing it both need (b663).
        int rm = roomAt(d, r, c);
        if(rm < 0 || !mkArenaRoomFits(d->rooms[rm])) { // b767: the carve decision reads the SAME test
            bool carved = false;
            for(int i = r - MK_CHAMBER_H / 2; i <= r + MK_CHAMBER_H / 2; i++)
                for(int j = c - MK_CHAMBER_W / 2; j <= c + MK_CHAMBER_W / 2; j++) {
                    if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                    if(d->map[i][j].hardness >= BORDER_HARDNESS) continue;
                    if(d->map[i][j].type == '<' || d->map[i][j].type == '>') continue;
                    if(d->map[i][j].hardness != 0) { d->map[i][j].hardness = 0; d->map[i][j].type = '#'; carved = true; }
                }
            if(carved) debugLogEvent("GUARD Meta Knight carved a %dx%d arena at (%d,%d) -- cramped floor",
                                     MK_CHAMBER_H, MK_CHAMBER_W, r, c);
            d->mkArenaR0 = max(1, r - MK_CHAMBER_H / 2);
            d->mkArenaR1 = min(MAX_USE_ROW, r + MK_CHAMBER_H / 2);
            d->mkArenaC0 = max(1, c - MK_CHAMBER_W / 2);
            d->mkArenaC1 = min(MAX_USE_COL, c + MK_CHAMBER_W / 2);
        } else {
            d->mkArenaR0 = d->rooms[rm].startPos.row;
            d->mkArenaR1 = d->rooms[rm].endPos.row;
            d->mkArenaC0 = d->rooms[rm].startPos.col;
            d->mkArenaC1 = d->rooms[rm].endPos.col;
        }
        // b767 (owner round-67 #8: "he did not correctly spawn in the center -- he was
        // attackable, just invisible"). Every step above places him and THEN derives the arena
        // from wherever he landed: findSpawnCellNear may sit him anywhere within 8 tiles of the
        // room's centre, and the arrival-sight duck re-rolls him to a uniformly random room cell.
        // Either can leave him on the boundary row, where a corridor tile OUTSIDE the arena is
        // adjacent to him -- the owner's log shows six melee blows for 328 damage landing before
        // "arena ENTERED" was ever written. Now that the bounds exist, he moves to the centre of
        // them, and the search only ever considers cells MK_SPAWN_EDGE_MARGIN inside every edge,
        // so no tile outside the arena can reach him. The arena is unlit and he is off-stage
        // until entered, so this cannot re-expose him to the arrival stair.
        int mkCr = (d->mkArenaR0 + d->mkArenaR1) / 2, mkCc = (d->mkArenaC0 + d->mkArenaC1) / 2;
        int bestR = -1, bestC = -1, bestD = INT_MAX;
        for(int i = d->mkArenaR0 + MK_SPAWN_EDGE_MARGIN; i <= d->mkArenaR1 - MK_SPAWN_EDGE_MARGIN; i++) {
            for(int j = d->mkArenaC0 + MK_SPAWN_EDGE_MARGIN; j <= d->mkArenaC1 - MK_SPAWN_EDGE_MARGIN; j++) {
                if(!openSpawnCell(d, i, j, false) && !(i == r && j == c)) { continue; }
                int dist = abs(i - mkCr) + abs(j - mkCc);
                if(dist < bestD) { bestD = dist; bestR = i; bestC = j; }
            }
        }
        if(bestR >= 0 && (bestR != r || bestC != c)) {
            debugLogEvent("GUARD Meta Knight centred in his arena: (%d,%d) -> (%d,%d)", r, c, bestR, bestC);
            r = bestR; c = bestC;
            g.row = r; g.col = c;
        }
        d->mkArenaEntered = false; // it lights and seals only once the player is inside it
        debugLogEvent("GUARD Meta Knight arena rows %d..%d cols %d..%d (%d tiles)",
                      d->mkArenaR0, d->mkArenaR1, d->mkArenaC0, d->mkArenaC1,
                      (d->mkArenaR1 - d->mkArenaR0 + 1) * (d->mkArenaC1 - d->mkArenaC0 + 1));
    }
    if(kind == AK_ZOMG) {
        // b476 (owner round-36): guarantee a room "large enough to hold it". The ZOMG already
        // took the largest room, but a cramped floor's largest may still be small -- so if the
        // final spawn room is below ZOMG_MIN_ROOM_AREA (or the cell sits outside any room), carve
        // a ZOMG_CHAMBER_H x ZOMG_CHAMBER_W clearing around it. Breakable rock only; never a stair
        // or the unbreakable border. On a normal floor this no-ops (the big room already fits).
        int rm = roomAt(d, r, c);
        int area = rm >= 0 ? (d->rooms[rm].endPos.row - d->rooms[rm].startPos.row + 1)
                             * (d->rooms[rm].endPos.col - d->rooms[rm].startPos.col + 1) : 0;
        if(rm < 0 || area < ZOMG_MIN_ROOM_AREA) {
            bool carved = false;
            for(int i = r - ZOMG_CHAMBER_H / 2; i <= r + ZOMG_CHAMBER_H / 2; i++)
                for(int j = c - ZOMG_CHAMBER_W / 2; j <= c + ZOMG_CHAMBER_W / 2; j++) {
                    if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                    if(d->map[i][j].hardness >= BORDER_HARDNESS) continue;
                    if(d->map[i][j].type == '<' || d->map[i][j].type == '>') continue;
                    if(d->map[i][j].hardness != 0) { d->map[i][j].hardness = 0; d->map[i][j].type = '#'; carved = true; }
                }
            if(carved) debugLogEvent("GUARD ZOMG carved a %dx%d chamber at (%d,%d) -- cramped floor",
                                     ZOMG_CHAMBER_H, ZOMG_CHAMBER_W, r, c);
        }
    }
    g.worth = monsterEffort(g); // bounty basis (pegs the cap; decoys/minions set their own)
    g.guardItemIdx = artIdx; // it CARRIES the artifact; killEntity drops it where it falls
                             // (crown_ascent_v2: the ascent passes -1 -- its wardens hold nothing)
    // crown_ascent_v2: the run's guardian ledger -- stamped at the ONE place every guardian
    // enters play, descent and ascent alike, so the climb can draw each layer's warden
    // from the kinds the player has not yet stood a floor with (ascentPickGuardian).
    d->guardiansMet |= 1u << kind;
    d->monsters[d->numMons] = g;
    Monster& gm = d->monsters[d->numMons];
    d->numMons++;
    if(kind == AK_MAJORA) {
        gm.disguised = true; // off the entity grid: the map cell shows only the bait
        Item* decoy = pickDecoyItem(d);
        if(decoy) d->map[r][c].item = decoy;
        debugLogEvent("GUARD depth %d: mimic lying at (%d,%d) as %s | HP %d spd %d | carries %s",
            depth, r, c, decoy ? cleanName(decoy->name).c_str() : "(no bait)", gm.HP, gm.speed,
            artIdx >= 0 ? cleanName(d->errorCheck.at(artIdx).name).c_str() : "(nothing)");
    } else {
        d->map[r][c].entity = &gm;
        // b492 (owner round-37): a multi-cell bloon lays claim to its whole footprint at BIRTH and
        // evicts any rabble the gen dropped inside it -- otherwise that body cell is a gap the
        // trapped monster walks out of (owner: "spawned inside the zomg and could move through it").
        if(monsterIsBloon(gm))
            bloonClearBirthFootprint(d, &gm);
        debugLogEvent("GUARD depth %d: %s (kind %d) at (%d,%d) | HP %d spd %d dmg %s eva %d acc %d | carries %s",
            depth, cleanName(gm.name).c_str(), kind, r, c, gm.HP, gm.speed,
            gm.damage.text().c_str(), gm.evasion, gm.accuracy,
            artIdx >= 0 ? cleanName(d->errorCheck.at(artIdx).name).c_str() : "(nothing)");
    }
    // Batch 158 (owner): MkLeo fights ALONE on his stage. Anyone who spawned into his arena is
    // relocated out to open ground elsewhere on the floor, so the room holds only Leo -- the
    // spectator rule (TurnHandler) then keeps every later arrival at the doorway.
    if(kind == AK_LEO) {
        int arena = roomIndexOf(*d, gm.row, gm.col);
        leoCarveGallery(d, arena); // b334: the stage grows its gallery before the crowd is seated
        int evicted = 0;
        for(int i = 0; i < d->numMons; i++) {
            Monster& om = d->monsters[i];
            if(&om == &gm || om.dead || om.friendly) continue;
            if(roomIndexOf(*d, om.row, om.col) != arena) continue;
            int nr = -1, nc = -1;
            for(int tries = 0; tries < 3000 && nr < 0; tries++) {
                int rr = generateValue(1, MAX_USE_ROW), cc = generateValue(1, MAX_USE_COL);
                if(d->map[rr][cc].hardness != 0 || d->map[rr][cc].entity) continue;
                if(roomIndexOf(*d, rr, cc) == arena) continue; // never back into the arena
                nr = rr; nc = cc;
            }
            if(nr >= 0) {
                d->map[om.row][om.col].entity = NULL;
                om.row = nr; om.col = nc;
                d->map[nr][nc].entity = &om;
                evicted++;
            }
        }
        debugLogEvent("GUARD MkLeo takes the stage alone -- evicted %d from arena room %d", evicted, arena);
    }
    // Batch 81 (owner): the bloated hoarder never travels alone. Spill GUARD_HOARDER_ESCORTS
    // weak monsters into its room. They spawn AFTER the danger budget is already spent, so
    // they cost nothing against the cap or minimum count. They pay ordinary bounty (real
    // fights that don't respawn), and one may end up eaten by the hoarder itself (GUARD_CHUG_EAT).
    // The Final Wave (batch 118): the carrier above is one zombie of WAVE_MIN..WAVE_MAX --
    // the rest of the horde fills the carved room around it. Only the carrier holds the
    // shoes (killEntity passes them down as carriers fall); the first body the player
    // SEES fires the one banner and latches guardHintShown horde-wide (b271), and every
    // body holds its room (hordeHeld) until that sighting releases them.
    if(kind == AK_WAVE) {
        int want = generateValue(WAVE_MIN, WAVE_MAX) - 1, raised = 1;
        for(int e = 0; e < want && d->numMons < maxMonsterSlots(d); e++) {
            // Batch 192: the muster spreads radius-6 around the (hidden) carrier, so a body
            // could still poke into the arrival stair's sight. Batch 227 (owner: a muster 5
            // tiles off the stair raised 4-of-24 -- the 12-try loop BROKE on the first body
            // that couldn't hide): the spread now GROWS (6 -> 9 -> 12) before giving up, and
            // only a floor with genuinely no room left stops the raising early.
            int er = -1, ec = -1;
            for(int spread = 6; spread <= 12 && er < 0; spread += 3) {
                for(int tries = 0; tries < 12 && er < 0; tries++) {
                    int tr, tc;
                    if(!findSpawnCellNear(d, r, c, spread, false, &tr, &tc)) { break; }
                    if(arrivalCanSee(d, tr, tc)) { continue; }
                    er = tr; ec = tc;
                }
            }
            if(er < 0) break;
            d->monsters[d->numMons] = gm;
            Monster& zm = d->monsters[d->numMons];
            d->numMons++;
            zm.guardItemIdx = -1;
            // b271 (owner: "peels off" fired sight-unseen, right after Henrick): bodies used
            // to pre-latch guardHintShown at spawn to stay banner-silent (b118), but b165 made
            // that SAME flag the horde's release cue -- so the horde released on its first
            // action, every floor. Bodies now spawn unlatched; the sighting loop fires ONE
            // banner for whichever zombie is seen first and latches the whole horde there.
            zm.guardHintShown = false;
            zm.row = er; zm.col = ec;
            zm.worth = monsterEffort(zm);
            d->map[er][ec].entity = &zm;
            raised++;
        }
        debugLogEvent("GUARD Final Wave: %d of %d zombies raised around (%d,%d)", raised, want + 1, r, c);
    }
    // Sturm (batch 113, owner: "two of the layer's highest-danger monsters spawn in the
    // same room as him"): the floor's roster is already placed -- RELOCATE the two biggest
    // threats to his side, so the crater fight is never a duel.
    if(kind == AK_STURM) {
        for(int e = 0; e < STURM_ESCORTS; e++) {
            Monster* pick = NULL; int pickDz = -1;
            for(int i = 0; i < d->numMons; i++) {
                Monster& m = d->monsters[i];
                if(m.dead || m.friendly || m.disguised || m.artifactKind != AK_NONE || m.isShade)
                    continue;
                if(max(abs(m.row - r), abs(m.col - c)) <= 8)
                    continue; // already at his side (or moved there last pass)
                int dz = monsterDanger(m);
                if(dz > pickDz) { pickDz = dz; pick = &m; }
            }
            if(!pick) break;
            int er, ec;
            if(!findSpawnCellNear(d, r, c, 4, false, &er, &ec)) break;
            d->map[pick->row][pick->col].entity = NULL;
            pick->row = er; pick->col = ec;
            d->map[er][ec].entity = pick;
            // Batch 122 (owner): they are BODYGUARDS -- hold Sturm's room (hordeHeld, the
            // room-hold is generalized off PACK in TurnHandler) and lurk unalerted until the
            // player shows up (any wake clears the hold; the meteor rouses them too).
            pick->hordeHeld = true;
            pick->aware = false;
            debugLogEvent("GUARD Sturm draws %s to his side as a bodyguard (danger %d) at (%d,%d)",
                          cleanName(pick->name).c_str(), pickDz, er, ec);
        }
    }
    if(kind == AK_CHUG) {
        for(int e = 0; e < GUARD_HOARDER_ESCORTS && d->numMons < maxMonsterSlots(d); e++) {
            const Monster* cand = NULL;
            for(int tries = 0; tries < 300 && !cand; tries++) {
                const Monster& b = d->baddies.at(generateValue(0, (int) d->baddies.size() - 1));
                if(monsterDanger(b) <= GUARD_HOARDER_ESCORT_DANGER_MAX) cand = &b;
            }
            if(!cand) break;
            int er, ec;
            if(!findSpawnCellNear(d, r, c, 4, false, &er, &ec)) break;
            d->monsters[d->numMons] = *cand;
            Monster& em = d->monsters[d->numMons];
            d->numMons++;
            em.worth = monsterEffort(em);          // ordinary bounty basis (pre depth-scaling)
            depthScaleMinion(em, depth);
            em.row = er; em.col = ec; em.dead = 0; em.aware = false; // lurking, not yet alerted
            d->map[er][ec].entity = &em;
            debugLogEvent("GUARD hoarder escort %s at (%d,%d)", cleanName(em.name).c_str(), er, ec);
        }
    }
}

// Depth-scales a freshly spawned minion exactly the way scaleMonsters does at generation
// (HP%, damage bonus capped at natural mean, speed step). b400 (owner): no depth accuracy --
// a minion keeps only its own catalog ACC, like every other monster now.
static void depthScaleMinion(Monster& m, int depth) {
    if(depth <= 1) return;
    m.HP += m.HP * (depth - 1) * DEPTH_HP_BONUS_PCT / 100;
    m.spawnHP = m.HP; // keep the shade-rise HP in step with the scaled spawn
    StatRange dm = m.damage;
    int bonus = min((depth - 1) * DEPTH_DMG_BONUS, dm.avg());
    dm.set_base(dm.get_base() + bonus);
    m.damage = dm;
    m.depthDmgApplied = bonus;
    m.speed += (depth - 1) / DEPTH_SPEED_PER;
}

// Batch 114: Gary sends out a Pokemon beside himself -- Blastoise first, Mewtwo when it
// faints. Fixed owner-spec stats (never depth-scaled: the numbers ARE the fight). The
// caller enqueues the returned monster's turn event. NULL = no room (packed floor).
Monster* garySendOut(Dungeon* d, Monster* gary, bool mewtwo) {
    if(d->numMons >= maxMonsterSlots(d)) return NULL;
    // Batch 125 (owner): send it out BETWEEN Gary and the player, not onto a random side.
    // Scan Gary's neighbourhood ring by ring; at the smallest radius that has any open cell,
    // take the one NEAREST the player -- the pokemon plants itself facing the threat.
    int r = -1, c = -1, bestD = 1 << 20;
    for(int rad = 1; rad <= 3 && r < 0; rad++) {
        for(int dr = -rad; dr <= rad; dr++) {
            for(int dc = -rad; dc <= rad; dc++) {
                if(max(abs(dr), abs(dc)) != rad) continue;
                int nr = gary->row + dr, nc = gary->col + dc;
                if(!openSpawnCell(d, nr, nc, false)) continue;
                int dd = max(abs(nr - d->player->row), abs(nc - d->player->col));
                if(dd < bestD) { bestD = dd; r = nr; c = nc; }
            }
        }
    }
    if(r < 0 && !findSpawnCellNear(d, gary->row, gary->col, 3, false, &r, &c)) return NULL;
    Monster p(mewtwo ? (INTELLIGENCE | TELEPATHY) : INTELLIGENCE, 0, 0,
              mewtwo ? MEWTWO_SPEED : BLASTOISE_SPEED,
              mewtwo ? "Mewtwo " : "Blastoise ",
              mewtwo ? "A genetically engineered psychic terror. It regards you the way you regard an insect. "
                     : "A cannon-shelled water fortress. The twin barrels over its shoulders are already tracking you. ",
              mewtwo ? COLOR_MAGENTA : COLOR_BLUE,
              mewtwo ? MEWTWO_HP : BLASTOISE_HP, 0, mewtwo ? 'M' : 'B',
              StatRange((mewtwo ? MEWTWO_DMG_BASE : BLASTOISE_DMG_BASE) + 2, 6));
    p.dead = 0;
    p.aware = true; // it was sent out AT you
    p.artifactKind = mewtwo ? AK_MEWTWO : AK_BLASTOISE;
    p.evasion = mewtwo ? 20 : 5;
    p.row = r; p.col = c;
    p.worth = monsterEffort(p);
    d->monsters[d->numMons] = p;
    Monster& pm = d->monsters[d->numMons];
    d->numMons++;
    d->map[r][c].entity = &pm;
    debugLogEvent("GUARD Gary sent out %s at (%d,%d) | HP %d spd %d",
                  mewtwo ? "Mewtwo" : "Blastoise", r, c, pm.HP, pm.speed);
    return &pm;
}

// Batch 118: the Final Wave's arrival REMODELS the floor -- every corridor grows a
// shoulder (2-wide halls, so a 25-body horde can actually move), and a fresh
// WAVE_ROOM_H x WAVE_ROOM_W room is carved out of virgin rock (registered in d->rooms
// so the horde-hold and pack logic see it) and joined to the nearest room by an
// L-corridor. Falls back to the largest existing room on a packed floor. Reports the
// horde's muster point via (outR,outC).
// L-corridor from (cr,cc) to (tr,tc), carving only virgin rock. Used for the wave room's halls.
static void waveHall(Dungeon* d, int cr, int cc, int tr, int tc) {
    while(cr != tr) {
        cr += cr < tr ? 1 : -1;
        if(d->map[cr][cc].hardness >= 1 && d->map[cr][cc].hardness != BORDER_HARDNESS) {
            d->map[cr][cc].hardness = 0; d->map[cr][cc].type = '#';
        }
    }
    while(cc != tc) {
        cc += cc < tc ? 1 : -1;
        if(d->map[cr][cc].hardness >= 1 && d->map[cr][cc].hardness != BORDER_HARDNESS) {
            d->map[cr][cc].hardness = 0; d->map[cr][cc].type = '#';
        }
    }
}

// Widen every 1-wide corridor to 2-wide by opening one shoulder (S, else E) of each corridor
// cell. Snapshots first so a freshly-opened shoulder isn't itself widened.
static int waveWiden(Dungeon* d) {
    static bool corr[ROWS][COLS];
    int widened = 0;
    for(int i = 1; i <= MAX_USE_ROW; i++)
        for(int j = 1; j <= MAX_USE_COL; j++)
            corr[i][j] = d->map[i][j].hardness == 0 && d->map[i][j].type == '#';
    for(int i = 1; i <= MAX_USE_ROW; i++)
        for(int j = 1; j <= MAX_USE_COL; j++) {
            if(!corr[i][j]) continue;
            int sr[2] = { i + 1, i }, sc[2] = { j, j + 1 }; // try S, then E
            for(int k = 0; k < 2; k++) {
                int rr = sr[k], cc = sc[k];
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if(d->map[rr][cc].hardness < 1 || d->map[rr][cc].hardness == BORDER_HARDNESS) continue;
                d->map[rr][cc].hardness = 0; d->map[rr][cc].type = '#';
                widened++;
                break;
            }
        }
    return widened;
}

static void waveCarve(Dungeon* d, int* outR, int* outC) {
    // 1) a new room in virgin rock (1-cell margin), placed as NEAR the player as we can find
    //    (batch 142, owner: the horde used to muster at a random far corner and was easily
    //    skipped; now it forms next door so the player actually meets it).
    int bestR = -1, bestC = -1, bestDist = 1 << 20;
    // Batch 227 (owner: hordes mustered 4-5 tiles off the arrival stair, in plain sight):
    // the b142 "as near as possible" hunt now has a FLOOR -- the muster center must sit the
    // arriving player's sight radius + the discovery buffer + the radius-6 body spread out.
    // Candidates inside that pocket are kept only as a farthest-found fallback for the rare
    // floor whose rock has nowhere compliant.
    int fbR = -1, fbC = -1, fbDist = -1;
    int pr = d->player->row, pc = d->player->col;
    int minCheb = d->player->visionDist + GUARD_SPAWN_BUFFER + 6;
    for(int tries = 0; tries < 6000; tries++) {
        int r0 = generateValue(2, MAX_USE_ROW - WAVE_ROOM_H - 1);
        int c0 = generateValue(2, MAX_USE_COL - WAVE_ROOM_W - 1);
        bool ok = true;
        // Reject only footprint+margin cells that belong to ANOTHER room ('.') or the border --
        // the wave room may absorb rock AND corridors ('#'), so on a corridor-dense floor it can
        // still form near the player instead of being banished to the last far rock pocket (b142).
        for(int i = r0 - 1; i <= r0 + WAVE_ROOM_H && ok; i++)
            for(int j = c0 - 1; j <= c0 + WAVE_ROOM_W && ok; j++)
                if(d->map[i][j].type == '.' || d->map[i][j].hardness == BORDER_HARDNESS)
                    ok = false;
        if(!ok) continue;
        int cr = r0 + WAVE_ROOM_H / 2, cc = c0 + WAVE_ROOM_W / 2;
        int cheb = max(abs(cr - pr), abs(cc - pc));
        int dist = abs(cr - pr) + abs(cc - pc);
        if(cheb < minCheb) {
            if(cheb > fbDist) { fbDist = cheb; fbR = r0; fbC = c0; } // farthest in-pocket fallback
            continue;
        }
        if(dist < bestDist) { bestDist = dist; bestR = r0; bestC = c0; }
    }
    if(bestR < 0 && fbR >= 0) {
        bestR = fbR; bestC = fbC; bestDist = abs(fbR + WAVE_ROOM_H / 2 - pr) + abs(fbC + WAVE_ROOM_W / 2 - pc);
        debugLogEvent("GUARD wave: no carve site clears the arrival gap -- farthest in-pocket site taken");
    }
    if(bestR < 0 || d->numRooms >= 99) {
        int big = 0, bigArea = 0; // packed floor: the largest existing room hosts the horde
        for(int i = 0; i < d->numRooms; i++) {
            int area = (d->rooms[i].endPos.row - d->rooms[i].startPos.row + 1)
                     * (d->rooms[i].endPos.col - d->rooms[i].startPos.col + 1);
            if(area > bigArea) { bigArea = area; big = i; }
        }
        *outR = d->rooms[big].centerPos.row;
        *outC = d->rooms[big].centerPos.col;
        int w = waveWiden(d);
        debugLogEvent("GUARD wave: no rock for a new room -- mustering in room %d (%d widened)", big, w);
        return;
    }
    for(int i = bestR; i < bestR + WAVE_ROOM_H; i++)
        for(int j = bestC; j < bestC + WAVE_ROOM_W; j++) {
            d->map[i][j].hardness = 0;
            d->map[i][j].type = '.';
        }
    Room rm = init_room(init_cell(bestR, bestC, '.', 0, NULL), WAVE_ROOM_H, WAVE_ROOM_W);
    rm.isConnected = 1;
    d->rooms[d->numRooms] = rm;
    d->numRooms++;
    // 2) hall it to the TWO nearest OTHER rooms -- a 20-30 body horde needs more than one
    //    throat to pour through.
    int used = -1;
    for(int pass = 0; pass < 2; pass++) {
        int nr = -1, nd = 1 << 20;
        for(int i = 0; i < d->numRooms - 1; i++) {
            if(i == used) continue;
            int dist = abs(d->rooms[i].centerPos.row - rm.centerPos.row)
                     + abs(d->rooms[i].centerPos.col - rm.centerPos.col);
            if(dist < nd) { nd = dist; nr = i; }
        }
        if(nr < 0) break;
        waveHall(d, rm.centerPos.row, rm.centerPos.col,
                 d->rooms[nr].centerPos.row, d->rooms[nr].centerPos.col);
        used = nr;
    }
    // 2.5) Batch 182 (owner): the FOUR-WAY pass lives HERE now -- every room gets an exit out
    //    of each wall, so the released horde pours in from all sides instead of queueing down
    //    one throat. (b141 had misapplied this to every floor; ordinary layouts keep their
    //    spanning tree.) Must run BEFORE waveWiden: the bundled prune would shave a widened
    //    corridor's second lane right back off.
    fourWayConnectRooms(d);
    // 3) widen EVERY corridor to 2-wide -- LAST, so the new halls above are widened too (batch 142
    //    FIX: the old order widened before carving the wave room, leaving it a 1-tile throat).
    int widened = waveWiden(d);
    *outR = rm.centerPos.row;
    *outC = rm.centerPos.col;
    debugLogEvent("GUARD wave: carved a %dx%d room at (%d,%d) %d tiles off the player, %d corridor cells widened",
                  WAVE_ROOM_H, WAVE_ROOM_W, bestR, bestC, bestDist, widened);
}

// Batch 120: in a TIGHT CORRIDOR a popped blimp has nowhere to spill its children --
// findSpawnCellNear fails and the split stalls (the fight breaks). The rubber simply
// bursts THROUGH the dungeon wall: carve one nearby rock cell to open floor and use it.
// Never breaches the outer border, a stair, an occupied cell, or an item.
// b334 (owner: "like wave logic but only that room -- audience space"): MkLeo's stage gets a
// GALLERY. b337 (owner): the first cut ran the walkway two tiles out behind a one-rock shell,
// and the crowd stared at masonry -- the walkway is now a FRAME flushed against the room
// itself, so every spectator held at the stage's edge actually SEES the match. Only rock
// opens to corridor (existing floor -- old throats, a touching room -- joins as-is), so no
// stair, body, or loot is ever touched, every old way in still connects, and the sealed
// stage + spectator hold read the geometry unchanged (the frame is corridor -- off-stage).
// Skipped whole when the frame would clip the map border (Leo keeps a plain room there).
static void leoCarveGallery(Dungeon* d, int roomIdx) {
    if(roomIdx < 0) { return; }
    const Room& rm = d->rooms[roomIdx];
    int sr = rm.startPos.row, er = rm.endPos.row;
    int sc = rm.startPos.col, ec = rm.endPos.col;
    if(sr - 1 < 1 || er + 1 > MAX_USE_ROW || sc - 1 < 1 || ec + 1 > MAX_USE_COL) {
        debugLogEvent("GUARD leo gallery skipped: arena room %d sits against the border", roomIdx);
        return;
    }
    int opened = 0;
    for(int r = sr - 1; r <= er + 1; r++) {
        for(int c = sc - 1; c <= ec + 1; c++) {
            if(r != sr - 1 && r != er + 1 && c != sc - 1 && c != ec + 1) { continue; }
            if(d->map[r][c].hardness >= 1 && d->map[r][c].hardness != BORDER_HARDNESS) {
                d->map[r][c].hardness = 0;
                d->map[r][c].type = '#';
                opened++;
            }
        }
    }
    debugLogEvent("GUARD leo gallery framed room %d flush (%d rock cells opened)", roomIdx, opened);
}

static bool carveBloonSpace(Dungeon* d, int nearR, int nearC, int* outR, int* outC) {
    for(int rad = 1; rad <= 3; rad++) {
        for(int dr = -rad; dr <= rad; dr++) {
            for(int dc = -rad; dc <= rad; dc++) {
                if(dr == 0 && dc == 0) {
                    continue;
                }
                int r = nearR + dr, c = nearC + dc;
                if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) {
                    continue;
                }
                if(d->map[r][c].hardness == 0 || d->map[r][c].hardness >= BORDER_HARDNESS) {
                    continue; // already open, or the unbreakable outer wall
                }
                if(d->map[r][c].entity || d->map[r][c].item) {
                    continue;
                }
                if(d->map[r][c].type == '<' || d->map[r][c].type == '>') {
                    continue;
                }
                d->map[r][c].hardness = 0;
                d->map[r][c].type = '#';
                *outR = r; *outC = c;
                debugLogEvent("GUARD a bloon burst through the wall at (%d,%d)", r, c);
                return true;
            }
        }
    }
    return false;
}

// b470 (owner round-35): MULTI-CELL bloon bodies. A ZOMG fills a 2x3 block, a BFB a 1x2, so the
// player can't slip past one in a corridor -- it corks the hall and WIDENS it to fit as it
// marches. m.row/m.col is the FRONT anchor (the single cell the event queue moves); the rest of
// the footprint is re-stamped around it (restampAllBloons + the b477 move intercept). MOABs stay
// 1x1. All body state is transient (both ctors, unsaved) and re-derived, so no save break.
//
// b477 (owner round-36): EIGHT-DIRECTION sprites + pivot-turning. Facing is now 0=N 1=NE 2=E 3=SE
// 4=S 5=SW 6=W 7=NW. Each facing has an explicit (dr,dc,glyph) footprint anchored at the FRONT
// cell (index 0). The old axis-aligned '=' blimp is GONE: the horizontal ZOMG is <~\ / <~/ and the
// diagonals are the owner's staggered staircases; the BFB uses a slash along its line of travel
// ('|' only when it moves straight up/down). Turning is constrained (see bloonDirAllowed): a bloon
// only steps toward its facing +/- 45 degrees, and PIVOTS in place (a fraction of a turn) otherwise.

// Unit travel vector per facing (clockwise from N).
static const int BLOON_DIR[8][2] = {
    {-1,0},{-1,1},{0,1},{1,1},{1,0},{1,-1},{0,-1},{-1,-1}
};

// ZOMG footprint: 6 cells per facing, cell[0] = anchor (front). {dr, dc, glyph}.
static const int ZOMG_BODY[8][6][3] = {
  /* N  */ {{0,0,'/'},{0,1,'\\'},{1,0,'('},{1,1,')'},{2,0,'v'},{2,1,'v'}},
  /* NE */ {{0,0,'/'},{0,1,'\\'},{1,-1,'('},{1,0,')'},{2,-2,'v'},{2,-1,'v'}},
  /* E  */ {{0,0,'\\'},{1,0,'/'},{0,-1,'~'},{1,-1,'~'},{0,-2,'<'},{1,-2,'<'}},
  /* SE */ {{0,0,'\\'},{0,1,'/'},{-1,-1,'('},{-1,0,')'},{-2,-2,'^'},{-2,-1,'^'}},
  /* S  */ {{0,0,'\\'},{0,1,'/'},{-1,0,'('},{-1,1,')'},{-2,0,'^'},{-2,1,'^'}},
  /* SW */ {{0,0,'\\'},{0,1,'/'},{-1,1,'('},{-1,2,')'},{-2,2,'^'},{-2,3,'^'}},
  /* W  */ {{0,0,'/'},{1,0,'\\'},{0,1,'~'},{1,1,'~'},{0,2,'>'},{1,2,'>'}},
  /* NW */ {{0,0,'/'},{0,1,'\\'},{1,1,'('},{1,2,')'},{2,2,'v'},{2,3,'v'}},
};

// BFB footprint: 2 cells per facing, cell[0] = anchor (front '0'/'O'), cell[1] = tail.
static const int BFB_BODY[8][2][3] = {
  /* N  */ {{0,0,'0'},{1,0,'|'}},
  /* NE */ {{0,0,'0'},{1,-1,'/'}},
  /* E  */ {{0,0,'O'},{0,-1,'-'}},
  /* SE */ {{0,0,'0'},{-1,-1,'\\'}},
  /* S  */ {{0,0,'0'},{-1,0,'|'}},
  /* SW */ {{0,0,'0'},{-1,1,'/'}},
  /* W  */ {{0,0,'O'},{0,1,'-'}},
  /* NW */ {{0,0,'0'},{1,1,'\\'}},
};

// 6 for a ZOMG, 2 for a BFB, 0 for a MOAB/other (the "is a MULTI-cell bloon" test).
static int bloonBodyCells(int kind) {
    if(kind == AK_ZOMG) return 6;
    if(kind == AK_BFB)  return 2;
    return 0;
}

// The facing whose travel vector is the unit step (dr,dc); -1 if (dr,dc) isn't one of the 8.
int bloonFacingFromDelta(int dr, int dc) {
    int sr = (dr>0)-(dr<0), sc = (dc>0)-(dc<0);
    for(int f = 0; f < 8; f++) if(BLOON_DIR[f][0]==sr && BLOON_DIR[f][1]==sc) return f;
    return -1;
}

// The travel vector of a facing (for the move intercept in TurnHandler).
void bloonDirVec(int facing, int* dr, int* dc) { *dr = BLOON_DIR[facing&7][0]; *dc = BLOON_DIR[facing&7][1]; }

// A bloon may move straight ahead or 45 degrees to either side WITHOUT turning; anything else
// needs a pivot first (owner round-36: it "can only immediately move in three of the eight
// directions: the direction it's facing, diagonal to the left of where it's facing, and diagonal
// to the right").
bool bloonDirAllowed(int facing, int desired) {
    int d = (desired - (facing&7) + 8) & 7;
    return d == 0 || d == 1 || d == 7;
}

// One 45-degree pivot from `facing` toward `desired`, taking the shorter arc.
int bloonPivotStep(int facing, int desired) {
    facing &= 7; desired &= 7;
    if(facing == desired) return facing;
    int cw = (desired - facing + 8) & 7; // clockwise steps to desired
    return (facing + (cw <= 4 ? 1 : -1) + 8) & 7;
}

// Fill cells[][2] and glyph[] with the footprint for m's kind + facing; returns the count (<=6).
static int bloonFootprint(const Monster& m, int cells[6][2], char glyph[6]) {
    int n = bloonBodyCells(m.artifactKind);
    if(n == 0) return 0;
    int f = m.bodyFacing & 7;
    for(int i = 0; i < n; i++) {
        const int* cell = (m.artifactKind == AK_ZOMG) ? ZOMG_BODY[f][i] : BFB_BODY[f][i];
        cells[i][0] = m.row + cell[0];
        cells[i][1] = m.col + cell[1];
        glyph[i] = (char)cell[2];
    }
    return n;
}

// Drop the currently-stamped body cells (only those still pointing at this bloon, so a body that
// moved off never clobbers whoever took the tile).
void clearBloonBody(Dungeon* d, Monster* m) {
    for(int i = 0; i < m->bodyCt; i++) {
        int r = m->bodyR[i], c = m->bodyC[i];
        if(r >= 0 && r < ROWS && c >= 0 && c < COLS && d->map[r][c].entity == (Entity*)m)
            d->map[r][c].entity = NULL;
    }
    m->bodyCt = 0;
}

// b477 (owner round-36): an entity caught in a moving/turning bloon's footprint is SHOVED out and
// takes the bloon's shove damage ("pushed out of the way and normal damage is dealt"). It is
// pushed off the anchor -- the blimp breaks a wall to make room if it must -- and if truly boxed
// in it is crushed in place for the damage anyway. Returns true if (r,c) came free for the bloon.
static bool bloonShoveMonster(Dungeon* d, Monster* bloon, Monster* victim, int r, int c) {
    if(victim->dead) return true;
    if(victim->friendly) return false; // never crush the partner -- leave that cell a gap
    int dmg = bloon->artifactKind == AK_ZOMG ? ZOMG_SHOVE_DMG : BFB_SHOVE_DMG;
    int pr = (r - bloon->row)>0?1:(r-bloon->row)<0?-1:0; // push away from the anchor
    int pc = (c - bloon->col)>0?1:(c-bloon->col)<0?-1:0;
    if(pr == 0 && pc == 0) bloonDirVec(bloon->bodyFacing, &pr, &pc); // colinear: shove forward
    bool cleared = false;
    for(int dist = 1; dist <= 2 && !cleared; dist++) {
        int nr = r + pr*dist, nc = c + pc*dist;
        if(nr < 1 || nr > MAX_USE_ROW || nc < 1 || nc > MAX_USE_COL) break;
        if(d->map[nr][nc].hardness >= BORDER_HARDNESS) break;
        if(d->map[nr][nc].entity && d->map[nr][nc].entity != (Entity*)victim) continue;
        if(d->map[nr][nc].hardness != 0 && d->map[nr][nc].type != '<' && d->map[nr][nc].type != '>') {
            d->map[nr][nc].hardness = 0; d->map[nr][nc].type = '#'; // break stone to make room
        }
        if(d->map[nr][nc].hardness != 0) continue; // a stair we won't carve
        d->map[victim->row][victim->col].entity = NULL;
        victim->row = nr; victim->col = nc;
        d->map[nr][nc].entity = (Entity*)victim;
        cleared = true;
    }
    victim->HP -= dmg;
    flagDamageFlash(victim);
    victim->aware = true;
    debugLogEvent("BLOON shoved %s for %d%s", cleanName(victim->name).c_str(), dmg,
                  cleared ? "" : " (crushed, boxed in)");
    if(victim->HP <= 0) { monsterKillsMonster(d, victim); return true; } // no player credit/bounty
    return cleared;
}

// Re-lay one bloon's footprint around its anchor: update facing from the anchor's last move, drop
// the old cells, then carve+stamp the new ones. `active` = the bloon just moved/turned THIS event,
// so any entity in the new footprint is shoved out (a static loop-top re-lay never intrudes).
// Returns true if it carved rock; *outShoved reports whether an entity was shoved (BFB cost).
static bool stampBloonBody(Dungeon* d, Monster* m, bool active, bool* outShoved, bool* outHitPlayer = NULL) {
    if(bloonBodyCells(m->artifactKind) == 0) return false; // MOAB / not multi-cell: nothing to stamp
    // The front points the way the anchor last moved (8-way). A pivot sets facing directly.
    if(m->bodyCt > 0 && (m->bodyR[0] != m->row || m->bodyC[0] != m->col)) {
        int f = bloonFacingFromDelta(m->row - m->bodyR[0], m->col - m->bodyC[0]);
        if(f >= 0) m->bodyFacing = f;
    }
    clearBloonBody(d, m);
    int cells[6][2]; char glyph[6];
    int ct = bloonFootprint(*m, cells, glyph);
    // b506 (owner round-39): once the blimp is right on the player it STOPS widening the walls
    // around them. The b477 march-carve was chewing open the very cage a cornered player is backed
    // into, so the crushing shove found daylight instead of stone and the player slid free. The
    // front anchor still carves the cell it is moving onto; the trailer leaves the nearby rock
    // standing so a shove into it pins (and insta-kills against a ZOMG).
    bool nearPlayer = false;
    if(active && d->player) {
        if(max(abs(d->player->row - m->row), abs(d->player->col - m->col)) <= 1) { nearPlayer = true; }
        for(int i = 0; i < ct && !nearPlayer; i++) {
            if(max(abs(d->player->row - cells[i][0]), abs(d->player->col - cells[i][1])) <= 1) { nearPlayer = true; }
        }
    }
    bool carved = false;
    for(int i = 0; i < ct; i++) {
        int r = cells[i][0], c = cells[i][1];
        if(r < 1 || r > MAX_USE_ROW || c < 1 || c > MAX_USE_COL) continue; // off-map: skip
        if(d->map[r][c].hardness >= BORDER_HARDNESS) continue;             // unbreakable outer wall
        Entity* e = d->map[r][c].entity;
        if(e == (Entity*)d->player) {
            // The player is never stamped over -- the cell is left a gap. b522 (owner round-41): a
            // MOVE/PIVOT whose footprint sweeps over the player must report it, so the caller can
            // shove the player clear (else they end up embedded inside a turning blimp, "the first
            // row with the slashes"). Passive re-lays (active=false) don't shove -- nothing moved.
            if(active && outHitPlayer) { *outHitPlayer = true; }
            continue;
        }
        if(e && e != (Entity*)m) { // another entity in the way
            if(active) { if(bloonShoveMonster(d, m, (Monster*)e, r, c) && outShoved) *outShoved = true; }
            if(d->map[r][c].entity && d->map[r][c].entity != (Entity*)m) continue; // still there: leave a gap
        }
        if(d->map[r][c].hardness != 0 && d->map[r][c].type != '<' && d->map[r][c].type != '>') {
            if(nearPlayer && i != 0) { continue; } // b506: don't chew the cage open beside the player
            d->map[r][c].hardness = 0; d->map[r][c].type = '#'; carved = true; // widen: rock -> floor
        }
        if(d->map[r][c].hardness != 0) continue; // a stair we refused to carve: skip it
        d->map[r][c].entity = (Entity*)m;
        m->bodyR[m->bodyCt] = r; m->bodyC[m->bodyCt] = c; m->bodyGlyph[m->bodyCt] = glyph[i];
        m->bodyCt++;
    }
    return carved;
}

// b477: re-lay ONE bloon's body ACTIVELY (it just moved/pivoted) -- shove intruders, break walls.
// Reports whether it broke a wall and/or shoved an entity (the BFB pays half a turn for each; the
// ZOMG pays nothing). Relights vision on a carve. Called from the TurnHandler move intercept.
void bloonStampActive(Dungeon* d, Monster* m, bool* brokeWall, bool* shoved, bool* hitPlayer) {
    bool sh = false, hp = false;
    bool carved = stampBloonBody(d, m, true, &sh, &hp);
    if(brokeWall) *brokeWall = carved;
    if(shoved) *shoved = sh;
    if(hitPlayer) *hitPlayer = hp;
    if(carved) updateVisible(d);
}

// b492 (owner round-37: "a cave bat spawned inside the zomg ... this is not collision"): lay a
// newly-born bloon's footprint and evict any rabble the floor gen dropped there BEFORE the blimp
// existed. Relocation is gentle -- a nearby open cell, no shove damage at birth (the ZOMG only
// crushes what it rolls INTO once it is up and moving). Two passes: claim the free cells first (so
// the relocation search steers clear of the rest of the body), evict occupants, then fill the gaps.
void bloonClearBirthFootprint(Dungeon* d, Monster* m) {
    if(bloonBodyCells(m->artifactKind) == 0) return; // MOAB / 1x1: nothing to clear
    stampBloonBody(d, m, false, NULL); // pass 1: claim every FREE footprint cell
    int cells[6][2]; char gl[6];
    int ct = bloonFootprint(*m, cells, gl);
    for(int i = 0; i < ct; i++) {
        int br = cells[i][0], bc = cells[i][1];
        if(br < 1 || br > MAX_USE_ROW || bc < 1 || bc > MAX_USE_COL) continue;
        Entity* e = d->map[br][bc].entity;
        if(!e || e == (Entity*)m || e == (Entity*)d->player) continue; // ours, the player, or empty
        Monster* occ = (Monster*)e;
        int mr, mc;
        if(findSpawnCellNear(d, br, bc, 8, false, &mr, &mc)) { // pass-1 claims steer this off the body
            d->map[br][bc].entity = NULL;
            occ->row = mr; occ->col = mc;
            d->map[mr][mc].entity = occ;
            debugLogEvent("BLOON birth evicted %s from its footprint (%d,%d)->(%d,%d)",
                          cleanName(occ->name).c_str(), br, bc, mr, mc);
        }
    }
    stampBloonBody(d, m, false, NULL); // pass 2: fill the freed cells
}

// Re-stamp every living multi-cell bloon. Called at the top of each event (before any entity acts
// or the grid is drawn), so the body always trails the anchor the queue moved and corks the hall.
// Passive (active=false): never shoves -- a claimed body cell can't be walked into, so nothing
// intrudes on a bloon that didn't move.
void restampAllBloons(Dungeon* d) {
    bool carved = false;
    for(int i = 0; i < d->numMons; i++) {
        Monster& m = d->monsters[i];
        if(m.dead || !monsterIsBloon(m)) continue;
        if(stampBloonBody(d, &m, false, NULL)) carved = true;
    }
    if(carved) updateVisible(d);
}

// The glyph a bloon body cell draws (falls back to the monster's own symbol -- e.g. a MOAB, or a
// cell not found in the stamped footprint).
char bloonBodyGlyphAt(const Monster& m, int r, int c) {
    for(int i = 0; i < m.bodyCt; i++)
        if(m.bodyR[i] == r && m.bodyC[i] == c) return m.bodyGlyph[i];
    return m.symbol;
}

// Batch 115: a popped ZOMG spills 4 BFBs; a popped BFB spills 4 MOABs. Called from
// killEntity (which stays curses-silent: the "popped!" line rides d->bloonPop for the
// main loop to voice). The Quartet goes into escrow (d->bloonPrizeIdx) the moment the
// ZOMG pops; the LAST family member's killEntity drops it (see the hook there).
void bloonSplit(Dungeon* d, Monster* popped) {
    bool zomg = popped->artifactKind == AK_ZOMG;
    if(zomg && popped->guardItemIdx >= 0) {
        d->bloonPrizeIdx = popped->guardItemIdx; // escrow -- killEntity must not drop it here
        popped->guardItemIdx = -1;
    }
    int made = 0;
    for(int k = 0; k < BLOON_SPLIT_COUNT && d->numMons < maxMonsterSlots(d); k++) {
        int r = -1, c = -1;
        // Prefer an open cell NEAR the pop, but NEVER the popped tile itself: killEntity's
        // callers null the dead monster's cell right after killEntity returns, which would
        // orphan (hide) a child placed there -- the "4th blimp doesn't render" bug (b120).
        for(int t = 0; t < 30; t++) {
            int rr, cc;
            if(!findSpawnCellNear(d, popped->row, popped->col, 3, false, &rr, &cc)) {
                break;
            }
            if(rr == popped->row && cc == popped->col) {
                continue;
            }
            r = rr; c = cc; break;
        }
        // Tight corridor: no open cell to be had -- burst through the wall to make one.
        if(r < 0 && !carveBloonSpace(d, popped->row, popped->col, &r, &c)) {
            break;
        }
        Monster b(TELEPATHY, 0, 0, zomg ? BFB_SPEED : MOAB_SPEED,
                  zomg ? "a BFB " : "a MOAB ",
                  zomg ? "A Big Fat Bloon of dark rubber, all mass and menace. It shoves before it thinks, because it cannot think. "
                       : "A Massive Ornary Air Blimp, small only next to what it came out of. ",
                  zomg ? COLOR_RED : COLOR_CYAN,
                  zomg ? BFB_HP : MOAB_HP, 0, zomg ? 'F' : 'o',
                  zomg ? StatRange(BFB_SHOVE_DMG, 0) : StatRange(MOAB_DMG, 0)); // b231: MOABs dart (spd 10) but chip flat 3 (was 10-15)
        b.dead = 0;
        b.aware = true; // it popped out ANGRY
        b.guardHintShown = true; // the ZOMG already announced the family -- children stay silent (b120)
        b.noBounty = true; // the family pays ONE guardian bounty on the last kill, not per-body (b120)
        b.artifactKind = zomg ? AK_BFB : AK_MOAB;
        b.row = r; b.col = c;
        if(b.artifactKind == AK_BFB) { // b470/b477: face the 1x2 BFB body toward the player (8-way; MOABs stay 1x1)
            int f = bloonFacingFromDelta(d->player->row - r, d->player->col - c);
            b.bodyFacing = f >= 0 ? f : 0;
        }
        b.worth = monsterEffort(b);
        d->monsters[d->numMons] = b;
        Monster& bm = d->monsters[d->numMons];
        d->numMons++;
        d->map[r][c].entity = &bm;
        // b491/b492 (owner round-37): lay the child's multi-cell footprint NOW, not at the next
        // loop top -- otherwise a fresh BFB draws as a single glyph through the pop's keypress gate.
        // The birth-clear also evicts anything caught under its tail so nothing spawns inside it.
        bloonClearBirthFootprint(d, &bm);
        if(g_events) {
            Event e;
            e.entity = &bm;
            // b779 (owner): the split IS the child's first action -- its first real move comes
            // a full period late (2x, not 1x). At 1x, the killing blow on the ZOMG was answered
            // by four BFB shoves (period 125) before any player whose attack pace sits under 8
            // could act again: the reward for winning the fight was an unanswerable ~20 HP.
            // Usable window: every child acts strictly AFTER one free player action so long as
            // the player's period is under 2x the child's (250 for BFBs, 200 for MOABs).
            e.turn = g_nowTurn + 2 * (TURN_BASE / bm.speed);
            e.nextLoc = d->map[r][c];
            enqueue(g_events, e);
        }
        made++;
    }
    d->bloonPop = zomg ? 1 : 2;
    d->bloonPopCount = made;
    debugLogEvent("GUARD %s popped -> %d %s spilled", zomg ? "ZOMG" : "BFB", made,
                  zomg ? "BFBs" : "MOABs");
}

// Batch 120: a BFB that grinds the player into a wall has LEAKED -- it bursts out of the
// dungeon and is simply GONE (no pop into MOABs). If it was the last of the family still
// standing, the escrowed Quartet drops where it leaked so the prize is never stranded.
void bloonLeaked(Dungeon* d, Monster* bfb) {
    int lr = bfb->row, lc = bfb->col;
    clearBloonBody(d, bfb); // b470: drop its multi-cell trailer before it vanishes
    d->map[lr][lc].entity = NULL;
    bfb->dead = 1;
    d->deadMons++;
    debugLogEvent("GUARD a BFB LEAKED out of the dungeon at (%d,%d)", lr, lc);
    if(d->bloonPrizeIdx < 0) {
        return;
    }
    for(int i = 0; i < d->numMons; i++) {
        Monster& bm = d->monsters[i];
        if(!bm.dead && (bm.artifactKind == AK_ZOMG || bm.artifactKind == AK_BFB
                        || bm.artifactKind == AK_MOAB)) {
            return; // family still stands -- the escrow rides on
        }
    }
    Item& prize = d->errorCheck.at(d->bloonPrizeIdx); // last one out: drop the Quartet here
    bool placed = false;
    for(int rad = 0; rad <= 4 && !placed; rad++) {
        for(int rr = lr - rad; rr <= lr + rad && !placed; rr++) {
            for(int cc = lc - rad; cc <= lc + rad && !placed; cc++) {
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) {
                    continue;
                }
                if(d->map[rr][cc].hardness != 0 || d->map[rr][cc].item) {
                    continue;
                }
                if(d->map[rr][cc].type == '<' || d->map[rr][cc].type == '>') {
                    continue;
                }
                d->map[rr][cc].item = &prize;
                placed = true;
            }
        }
    }
    if(placed) {
        d->guardDropIdx = d->bloonPrizeIdx;
    }
    d->bloonPrizeIdx = -1;
    debugLogEvent("GUARD bloon family extinct (last BFB leaked) -- the Quartet drops");
}

int spawnVorpalMinions(Dungeon* d, Monster* guard, Monster** out, int maxOut) {
    int spawned = 0, depth = d->player->depth;
    // Corridor camping (batch 52): the classic answer to the shriek is to back into a
    // hallway and bottleneck the swarm single-file. The Jabberwock answers back -- if the
    // player is standing in a corridor (no room contains them), the FIRST shape called is
    // GUARANTEED to be a TUNNELING species, so something always comes through the wall
    // behind the chokepoint. Band-preferred, but any tunneler at or under the band's
    // ceiling qualifies (the burrowing-grub tier sits below the normal minion floor).
    bool corridorCamp = roomIndexOf(*d, d->player->row, d->player->col) < 0;
    // b428 (owner round-33): the other classic answer is to stand off and shoot it -- the
    // wound arrived from beyond arm's reach, so the call is answered in kind. Whenever the
    // player is NOT adjacent when the blow lands (bow, thrown knife, pike thrust, wave edge),
    // one called shape is GUARANTEED to be an ARCHER species: something that can shoot back.
    bool struckFromAfar = max(abs(d->player->row - guard->row),
                              abs(d->player->col - guard->col)) > 1;
    int archerSlot = corridorCamp ? 1 : 0; // the corridor camp keeps its promised tunneler first
    for(int k = 0; k < GUARD_VORPAL_MINIONS && spawned < maxOut; k++) {
        if(d->numMons >= maxMonsterSlots(d)) break;
        const Monster* cand = NULL;
        if(struckFromAfar && k == archerSlot) {
            for(int tries = 0; tries < 300 && !cand; tries++) {
                const Monster& c = d->baddies.at(generateValue(0, (int) d->baddies.size() - 1));
                int dz = monsterDanger(c);
                if((c.traits & ARCHER) && dz >= GUARD_VORPAL_MINION_DANGER_MIN
                   && dz <= GUARD_VORPAL_MINION_DANGER_MAX)
                    cand = &c;
            }
            for(int tries = 0; tries < 300 && !cand; tries++) {
                const Monster& c = d->baddies.at(generateValue(0, (int) d->baddies.size() - 1));
                if((c.traits & ARCHER) && monsterDanger(c) <= GUARD_VORPAL_MINION_DANGER_MAX)
                    cand = &c;
            }
            if(cand)
                debugLogEvent("GUARD Jabberwock answers a standoff sniper with an archer (%s)",
                              cleanName(cand->name).c_str());
        }
        if(corridorCamp && k == 0) {
            for(int tries = 0; tries < 300 && !cand; tries++) {
                const Monster& c = d->baddies.at(generateValue(0, (int) d->baddies.size() - 1));
                int dz = monsterDanger(c);
                if((c.traits & TUNNELING) && dz >= GUARD_VORPAL_MINION_DANGER_MIN
                   && dz <= GUARD_VORPAL_MINION_DANGER_MAX)
                    cand = &c;
            }
            for(int tries = 0; tries < 300 && !cand; tries++) {
                const Monster& c = d->baddies.at(generateValue(0, (int) d->baddies.size() - 1));
                if((c.traits & TUNNELING) && monsterDanger(c) <= GUARD_VORPAL_MINION_DANGER_MAX)
                    cand = &c;
            }
            if(cand)
                debugLogEvent("GUARD Jabberwock answers a corridor camp with a tunneler (%s)",
                              cleanName(cand->name).c_str());
        }
        for(int tries = 0; tries < 300 && !cand; tries++) {
            const Monster& c = d->baddies.at(generateValue(0, (int) d->baddies.size() - 1));
            int dz = monsterDanger(c);
            if(dz >= GUARD_VORPAL_MINION_DANGER_MIN && dz <= GUARD_VORPAL_MINION_DANGER_MAX)
                cand = &c;
        }
        if(!cand) break;
        int r, c;
        if(!findSpawnCellNear(d, guard->row, guard->col, 4, false, &r, &c)) break;
        d->monsters[d->numMons] = *cand;
        Monster& m = d->monsters[d->numMons];
        d->numMons++;
        m.worth = monsterEffort(m); // bounty basis from the natural template, pre-depth-scaling
        m.noBounty = true; // batch 81 (owner): the shriek is an endless fountain -- its called
                           // minions pay no gold, so the fight can't be farmed by re-triggering it
        depthScaleMinion(m, depth);
        m.row = r; m.col = c; m.dead = 0;
        m.aware = true; // it answered a battle-cry; it knows exactly where you are
        d->map[r][c].entity = &m;
        out[spawned++] = &m;
        debugLogEvent("GUARD Jabberwock calls %s at (%d,%d)", cleanName(m.name).c_str(), r, c);
    }
    return spawned;
}

int spawnChainmailCopies(Dungeon* d, Monster* guard) {
    int standing = 0;
    for(int i = 0; i < d->numMons; i++)
        if(!d->monsters[i].dead && d->monsters[i].artifactKind == AK_DUMMY) standing++;
    int want = generateValue(1, GUARD_CHAINMAIL_COPIES_MAX);
    if(want > GUARD_CHAINMAIL_DUMMY_CAP - standing) want = GUARD_CHAINMAIL_DUMMY_CAP - standing;
    Monster* made[GUARD_CHAINMAIL_COPIES_MAX];
    int n = 0;
    for(int k = 0; k < want; k++) {
        if(d->numMons >= maxMonsterSlots(d)) break;
        int r, c;
        if(!findSpawnCellNear(d, guard->row, guard->col, 2, false, &r, &c)) break;
        d->monsters[d->numMons] = *guard; // same name/symbol/color/evasion: indistinguishable
        Monster& dm = d->monsters[d->numMons];
        d->numMons++;
        dm.artifactKind = AK_DUMMY; // 1 HP, inert; never enqueued, never acts
        dm.guardItemIdx = -1;       // only the REAL doppelganger carries the artifact
        dm.HP = 1;
        dm.damage = StatRange(0, 0);
        dm.worth = 1; // a burst decoy is not a kill worth paying for
        dm.traits = 0;
        dm.guardState = dm.guardState2 = 0;
        dm.row = r; dm.col = c; dm.dead = 0; dm.aware = true;
        d->map[r][c].entity = &dm;
        made[n++] = &dm;
    }
    if(n > 0) {
        // Shuffle which body is the real one: maybe swap the guardian with one of the copies.
        int pick = generateValue(0, n); // n means "stay put"
        if(pick < n) {
            Monster* dm = made[pick];
            int gr = guard->row, gc = guard->col;
            d->map[gr][gc].entity = dm;
            d->map[dm->row][dm->col].entity = guard;
            guard->row = dm->row; guard->col = dm->col;
            dm->row = gr; dm->col = gc;
        }
        debugLogEvent("GUARD doppelganger split %d cop%s (real at (%d,%d))",
            n, n == 1 ? "y" : "ies", guard->row, guard->col);
    }
    return n;
}

Monster* findDisguisedMimic(const Dungeon& d) {
    for(int i = 0; i < d.numMons; i++) {
        Monster& m = d.monsters[i];
        if(!m.dead && m.artifactKind == AK_MAJORA && m.disguised) return &m;
    }
    return NULL;
}

void mimicRedisguise(Dungeon* d, Monster* m) {
    int cur   = roomAt(d, m->row, m->col);                     // the mimic's current room (-1 in a hall)
    int pRoom = roomAt(d, d->player->row, d->player->col);     // the player's current room (-1 in a hall)
    // b543 (owner round-43): the redisguise picks its room in two preference passes and a
    // distance-WEIGHTED random draw, replacing the old "nearest room to the mimic."
    //   - The player's current room is NEVER a candidate (owner: "should never re-appear as an
    //     item in the room the player is currently in") -- excluded on both passes.
    //   - Pass 0 also skips the mimic's own room (the original "go somewhere else" rule); if that
    //     leaves nothing (tiny floor), pass 1 relaxes it -- but still never the player's room.
    //   - Each candidate is weighted by its Manhattan distance from the PLAYER, so the draw biases
    //     toward FAR rooms (owner: "to see if they forget") while keeping the spot unpredictable.
    int r = -1, c = -1;
    for(int pass = 0; pass < 2 && r < 0; pass++) {
        long total = 0; // sum of candidate weights for this pass
        for(int i = 0; i < d->numRooms; i++) {
            if(i == pRoom) continue;
            if(pass == 0 && i == cur) continue;
            int dist = abs(d->rooms[i].centerPos.row - d->player->row)
                     + abs(d->rooms[i].centerPos.col - d->player->col);
            total += (dist > 0 ? dist : 1);
        }
        if(total <= 0) continue; // no candidate room in this pass
        // Up to a dozen weighted draws; each tries to find a hidden cell in the chosen room, and
        // a room that yields none is simply re-drawn away from.
        for(int tries = 0; tries < 12 && r < 0; tries++) {
            int pick = generateValue(0, (int)total - 1);
            int chosen = -1;
            for(int i = 0; i < d->numRooms; i++) {
                if(i == pRoom) continue;
                if(pass == 0 && i == cur) continue;
                int dist = abs(d->rooms[i].centerPos.row - d->player->row)
                         + abs(d->rooms[i].centerPos.col - d->player->col);
                int w = dist > 0 ? dist : 1;
                if(pick < w) { chosen = i; break; }
                pick -= w;
            }
            if(chosen < 0) break;
            const Room& rm = d->rooms[chosen];
            for(int k = 0; k < 400 && r < 0; k++) {
                int rr = generateValue(rm.startPos.row, rm.endPos.row);
                int cc = generateValue(rm.startPos.col, rm.endPos.col);
                if(!openSpawnCell(d, rr, cc, true)) continue;
                // never lie down where the player can currently see -- bait must not
                // visibly pop into existence
                if(d->player->visible[rr][cc].hardness == LIT_HARDNESS) continue;
                r = rr; c = cc;
            }
        }
    }
    if(r < 0) return; // nowhere valid to hide: stay revealed
    Item* decoy = pickDecoyItem(d);
    if(!decoy) return;
    d->map[m->row][m->col].entity = NULL;
    m->row = r; m->col = c;
    m->disguised = true;
    m->aware = false;
    m->pinned = false;
    d->map[r][c].item = decoy;
    debugLogEvent("GUARD mimic re-hid at (%d,%d) as %s (biased far from player)",
                  r, c, cleanName(decoy->name).c_str());
}

void monsterKillsMonster(Dungeon* d, Monster* victim) {
    d->map[victim->row][victim->col].entity = NULL;
    victim->dead = 1;
    d->deadMons++; // counts toward the floor's clear, but pays no bounty / kill credit / shard
}
