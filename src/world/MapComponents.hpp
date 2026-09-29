#ifndef MAPCOMPONENTS_H
#define MAPCOMPONENTS_H
#include "Items.hpp"
#include "Entities.hpp"
#include "GameConstants.hpp"
#include <stdlib.h>
#include <vector>

#define ROWS 30
#define COLS 150
#define MAX_USE_ROW 28
#define MAX_USE_COL 114   // last playable map column; cols 115..148 are the right sidebar

// right sidebar: an always-on panel (player state / equipment / inventory) carved out
// of the 150-column frame, just right of the map.
#define SIDEBAR_DIV_COL (MAX_USE_COL + 1)  // vertical divider between map and sidebar
#define SIDEBAR_COL     (MAX_USE_COL + 3)  // column where sidebar text begins

// even more circular dependency hedging
// class Monster;
// class PC;
// class Entity;

typedef struct Cell {
    int row; int col; char type; int hardness; Entity* entity; Item* item;
} Cell;

typedef struct Room  {
    Cell startPos; Cell centerPos; Cell endPos; // bottom right corner
    int numRows; int numCols; int isConnected;
    Cell **grid;
} Room;

// Saved state of one dungeon level so levels persist across stair travel
// (killed monsters stay dead, looted cells stay empty). Indexed by depth.
typedef struct LevelState {
    bool generated;
    Cell map[ROWS][COLS];
    Cell visible[ROWS][COLS]; // the player's fog/memory of this level, so it persists across visits
    Room* rooms; int numRooms;
    Monster* monsters; int numMons; int deadMons;
} LevelState;

class Dungeon {
    public:
        Room* rooms; int numRooms; Cell map[ROWS][COLS]; Monster* monsters; int numMons, deadMons; PC *player;
        int** tunnelDists, **nonTunnelDists;
        std::vector<Monster> baddies; std::vector<Item> errorCheck;
        int dungeonMons;        // base monster count (scaled up by depth)
        Monster shopkeeperObj;  // the hub's shopkeeper; lives here so its address is stable
        Monster* shopkeeper;    // -> shopkeeperObj while in the hub, else NULL
        LevelState levels[MAX_DEPTH + 1]; // persistent per-depth state (0 = hub)
        bool bossDefeated;      // set when the depth-9 boss dies -> win
        int shopStock[SHOP_ITEM_SLOTS]; // errorCheck indices the shop currently offers
        int shopStockCt;        // how many of those slots are filled
        bool shopNeedsRestock;  // true until openShop picks fresh stock (set when a level is cleared)
        unsigned shopSalt;      // b745: THIS RUN's shopkeeper identity. Hashed with a template's
                                // catalog index it yields that template's stock DISPOSITION for the
                                // whole run (unstocked / scarce / normal / plentiful), so Henrick
                                // carries a different trade in every run instead of the same one.
                                // Serialized into the save's long-standing RESERVED long, so it
                                // costs no new field and no save break; a 0 read means "written
                                // before b745" and a fresh salt is drawn.
        int arrowBuysLeft;      // AMMO shelf (batch 60): flat-priced arrow bundles remaining this
                                // stock cycle (SHOP_ARROW_MAX_BUYS; reset when the stock restocks)
        int boltBuysLeft;       // batch 94: bolts ration the same way (SHOP_BOLT_MAX_BUYS per cycle)
        int specialSold;        // AMMO shelf (batch 61): bitmask by SPECIAL_AMMO index of the
                                // varieties already bought this stock cycle (one batch each;
                                // cleared when the stock restocks)
        bool heartTradeDeclined;// player turned down Old Henrick's Heart-of-the-Ocean offer once: never re-offer
        bool bossAnnounced;     // true once the depth-9 boss's stat banner has been shown
        int layersCleared;      // count of dungeon levels fully cleared (scales shop stock size/power)
        int artifactDrought;    // qualifying floors since the last artifact (pity counter; see placeItems)
        bool levelCleared[MAX_DEPTH + 1]; // per-depth: every monster slain (gates fast travel + permanent light)
        bool fullMapLit;        // 'l' debug toggle: light/reveal the entire map
        // Which stair (its ordinal in a row-major scan among same-type stairs) the player
        // last used, so 1:1 stair travel can land them on the correspondingly-numbered stair
        // in the destination -- each down-stair leads to its own distinct up-stair.
        int arrivalStairOrdinal;
        // --- the Heart of the Ocean's shard floor (Batch 28): the Heart never lies on the
        // ground -- its floor gets +50% monster danger and every kill yields a jewel shard;
        // clearing the layer fuses the shards into the artifact.
        int heartDepth;      // depth whose monsters carry the shards (-1 = no heart floor yet)
        int heartMonsTotal;  // shards in the whole set (that floor's monsters + the arrival shard)
        int heartWeightBase; // the Heart's WEIGHT base, split evenly across the shards
        int heartItemIdx;    // errorCheck index of the Heart, for the fusion payout
        bool heartAnnounce;  // show the ominous arrival text on the next player action
        bool heartFused;     // the set is complete: shards no longer drop
        int heartShardProc;  // shards gained this action (main loop surfaces the message once)
        // b479/b480 (owner round-36): the Heart is now story-gated. Spend HEART_STORY_SHOP_MS of
        // real time in ONE Henrick visit (b701) and he tells his tale (heartStoryTold), which is
        // the ONLY thing that spawns the Heart -- forced onto floor HEART_STORY_FLOOR. The shards
        // there are no longer one-per-kill: ONE rides the strongest monster, the rest are HIDDEN in
        // the floor (<= 2 per room, HEART_SHARD_TOTAL all told), each flashing blue 1/5 per action
        // and collected by waiting on / inspecting its tile. All transient (unsaved) -> no save break.
        int heartShopActions;   // b701: RETIRED as a gate (the clock is the trigger). Still zeroed
                                // per visit and still serialized -- the save slot cannot move
        bool heartStoryTold;    // the tale was told -> force the Heart onto floor heartFloor
        int heartFloor;         // b552 (owner round-44): the RANDOM floor the tale chose for the
                                // Heart (0 until told). Saved -- the choice must survive a save/load
                                // between telling and arriving (the save break vr/v51 persists it).
        bool heartShardsPlaced; // the hidden shards were laid on this Heart floor
        bool heartIntroShown;   // the introductory shard text has been read (first shard collected)
        int heartShardR[16], heartShardC[16], heartShardCt; // uncollected hidden-shard tiles
        int heartShardFlashed[16]; // b482: times each shard has flashed (capped at HEART_SHARD_FLASH_MAX)
        // b496 (owner round-37): sloshed SUPER-EVIL SOUP hazard tiles -- each ticks EVIL_FIELD_DMG a
        // turn for EVIL_FIELD_TURNS, drawn green, and eats through rock on the slosh. All transient.
        int evilFieldR[32], evilFieldC[32], evilFieldTurns[32], evilFieldCt;
        // b645 (owner round-53): the Samyang Buldak's SPILLED RAMEN -- 2x2 patches slopped out
        // when the player lands a blow on it. Cooks the player who stands in one, feeds the
        // Buldak that does. Drawn red; transient like the soup fields (no save break).
        int ramenFieldR[RAMEN_FIELD_MAX], ramenFieldC[RAMEN_FIELD_MAX];
        int ramenFieldTurns[RAMEN_FIELD_MAX], ramenFieldCt;
        // b645: Meta Knight's BULLET HELL. Knives in flight are NOT entities and take no turn:
        // each holds a precomputed Bresenham lane and steps one tile per MK_KNIFE_STEP_MS of
        // wall clock (tickMetaKnives). All transient -- a save/load simply clears the air.
        int mkKnifePathR[MK_KNIFE_MAX][MK_KNIFE_RANGE], mkKnifePathC[MK_KNIFE_MAX][MK_KNIFE_RANGE];
        int mkKnifeLen[MK_KNIFE_MAX];   // tiles in this knife's lane
        int mkKnifeStep[MK_KNIFE_MAX];  // index of the tile it currently occupies (-1 = not launched yet)
        long mkKnifeNextMs[MK_KNIFE_MAX]; // wall clock at which it takes its next tile
        int mkKnifeCt;
        // b647 (owner round-53): the barrage itself runs on the wall clock too -- it opens, it
        // throws on its own cadence while the player thinks, and it closes on time or on ammo.
        long mkHellUntilMs;      // wall clock the phase ends at (0 = shut)
        long mkHellNextVolleyMs; // ...and when the next volley leaves his hand
        int mkHellKnivesLeft;    // knives the phase may still spend
        bool mkHellFreezePending; // b670: the phase is over but the AIR IS NOT CLEAR -- the
                                  // hands-off beat is owed and waits for the last knife to land
        // b671 (owner round-55): GROUND ERUPTIONS -- arena tiles that flash red twice and go up.
        // Like the knives they are not entities and take no turn: each holds a stage and the wall
        // clock it advances at (tickMetaErupts). Transient; a load clears the floor.
        int mkEruptR[MK_ERUPT_MAX], mkEruptC[MK_ERUPT_MAX];
        int mkEruptStage[MK_ERUPT_MAX];  // 0/2 = flash lit, 1/3 = flash dark, 4 = detonating
        long mkEruptNextMs[MK_ERUPT_MAX];
        int mkEruptCt;
        // b702 (owner round-58 #2): the bullseye lantern's BAR OF LIGHT -- the traced lane of its
        // beam, laid on the floor for beamWardTurns of the player's own actions. Nothing hostile
        // will step onto a lit tile (calculateNextCell refuses it). Transient like the knives and
        // the eruptions: a lamp trick lasting eight actions has no business in a save file, and
        // the harmless direction on a load is "the light has gone out".
        int beamWardR[BEAM_RANGE + 1], beamWardC[BEAM_RANGE + 1];
        int beamWardCt;
        int beamWardTurns;
        // b756: THE LIDLESS EYE'S SWEEP. Its gaze is a BEAM WITH A LANE now, not an ambient
        // floor-wide burn -- the tiles it crossed stay scorched for eyeLaneTurns of the player's
        // actions and cook whatever stands in them, its own rabble included. Deliberately shaped
        // like beamWard above (a small cell list + a countdown) rather than a new ground-terrain
        // kind: the geometry is the same geometry, and the spikeweed system's semantics are not
        // these. Transient -- the eye re-lays its lane every time it acts.
        int eyeLaneR[EYE_LANE_MAX], eyeLaneC[EYE_LANE_MAX];
        int eyeLaneCt;
        int eyeLaneTurns;
        int mkHellBeat;          // b671: volleys thrown this barrage -- alternates the third beat
        int mkRampPct;           // b691 (owner round-57): how far into the barrage the PACE has
                                 // ramped, 0..100. Everything on Meta Knight's wall clock reads
                                 // it (mkPaceScaleMs), so the whole phase accelerates together.
                                 // Held, not cleared, when the phase closes -- the steel already
                                 // in the air keeps the speed it was thrown at. Transient.
        // b663 (owner round-54): THE ARENA -- the bounds of the room Meta Knight holds (his
        // spawn room, or the pocket carved for him on a cramped floor). Inclusive rect; a
        // mkArenaR0 of -1 means this floor has no Meta Knight. Once the player has stepped
        // inside, the arena is permanently lit and there is no walking back out -- his cape
        // answers a step into the corridor. SAVED (vw/v57): both facts must survive a reload
        // mid-duel or the room goes dark and the door opens again.
        int mkArenaR0, mkArenaC0, mkArenaR1, mkArenaC1;
        bool mkArenaEntered;
        int heartTradeState;    // 0 = none, 1 = declined (Henrick vanished forever),
                                // 2 = the Heart was traded (b551: his greeting warms thereafter)
        bool henrickTraded;     // b534 (owner round-42): the player has completed a buy/sell with
                                // Henrick at least once -- gates the chime-of-warning radar (dark
                                // on every floor until then). Persisted (saved).
        // --- floor re-roll (branch floor_reroll): an UNCLEARED floor regenerates when the
        // player returns after >= FLOOR_REROLL_MIN_AWAY actions away. Each floor's total
        // extractable content is fixed at first generation by two ledgers -- kills and
        // pickups SPEND them, and a re-roll only refills contents up to what's left (so
        // neither bounty gold nor loot can be farmed by stair-cycling). Player drops never
        // add to a ledger: stashing loot on an uncleared floor and leaving forfeits it.
        int floorWorthLeft[MAX_DEPTH + 1];  // monster-worth ledger remaining (rabble only)
        int floorLootLeft[MAX_DEPTH + 1];   // item+gold value ledger remaining
        bool floorKilledOn[MAX_DEPTH + 1];  // a monster has died here (gates artifact re-rolls)
        bool floorArtifactBanned[MAX_DEPTH + 1]; // fled a SEEN guardian: no artifact here, ever
        int floorLeftAtTurn[MAX_DEPTH + 1]; // totalPlayerTurns when the player last left
        // --- restless spirits (batch 42): linger past a floor's action threshold and its
        // dead rise as shades (see RESTLESS_* in GameConstants + raiseShade in TurnSupport).
        int floorActions[MAX_DEPTH + 1];      // player actions taken on this floor (resets on re-roll)
        int restlessThreshold[MAX_DEPTH + 1]; // POST-CLEAR actions before the spirits stir (set at
                                              // generation from a room-tour estimate; 0 = not yet set)
        int clearedAtAction[MAX_DEPTH + 1];   // floorActions value when the last real monster fell
                                              // (-1 = not yet cleared); the shade clock counts from it
        int lastKillArtifactKind;             // b495: the artifactKind of the most recent kill (transient,
                                              // unsaved) -- an elven deadeye killed LAST buys extra grace
        bool greetDone[MAX_DEPTH + 1];        // Henrick's one stair-side offer for this depth is
                                              // spent (traded OR declined) -- he never returns to it
        int totalPlayerTurns;   // monotonic player-action count (the away-time guard's clock)
        // --- THE ASCENT (branch crown_ascent_v2; see GameConstants' ASCENT block + world/Ascent.hpp).
        // ascentPhase and the threshold latches are SAVED (save 'H'): a reload inside the
        // antechamber must keep the inscription read and the hidden stair standing, or saving
        // becomes a way to re-run the theater. The walk index is transient -- the rite simply
        // restarts. guardiansMet is the run's guardian ledger: bit (1<<AK_kind) set the moment
        // spawnFloorGuardian stands that guardian on a floor, descent and ascent alike; the
        // ascent draws each layer's warden from the kinds still unmet.
        int ascentPhase;        // ASCENT_NONE / ASCENT_THRESHOLD / ASCENT_CLIMB
        unsigned guardiansMet;  // bitmask by AK_* kind: stood on a floor this run (saved)
        bool thresholdRead;     // the inscription has been read (saved)
        bool thresholdStair;    // the wall has swung away; the stair stands (saved)
        bool thresholdSecretDone; // the counterclockwise rite has paid out -- once ever (saved)
        int thresholdWalkIdx;   // transient: next ring tile the rite expects (0 = not started)
        // The Wallwright's raised masonry: real terrain edits (the MAP carries them), this
        // array only remembers WHOSE and for HOW LONG, so a dead mason's walls crumble and
        // old stone sighs back down (ttl in player actions). SAVED -- orphaned permanent
        // rock after a reload could wall a room shut for good. Its OWN array, not the
        // guardians' shared cell-list lane (that lane's b756 invariant is one owner/floor;
        // two Wallwrights can stand on one layer).
        int ascWallR[ASC_WALL_MAX], ascWallC[ASC_WALL_MAX];
        int ascWallTtl[ASC_WALL_MAX], ascWallOwner[ASC_WALL_MAX];
        char ascWallWas[ASC_WALL_MAX]; // the floor glyph the stone rose out of ('.' or '#')
        int ascWallCt;
        // Telegraph cells for every pending ascent verb (the mason's marks, the bull's
        // lane, the anathema's cross): RENDER-ONLY, rebuilt each tick from live monster
        // state, so a save/load never strands a stale warning. Painted like an eruption
        // warning (reverse-red pulse on g_flashPhase).
        int ascMarkR[ASC_MARK_MAX], ascMarkC[ASC_MARK_MAX], ascMarkCt;
        std::string ascNote;    // transient: a death rider's line (killEntity is curses-
                                // silent; the postlude's ascentTurnTick voices this once)
        // b505 (owner round-39): the chime of warning's radar blip -- the nearest living foe's
        // tile (and its glyph), resampled every CHIME_UPDATE_TURNS actions, held between samples,
        // painted red on the map even through fog. chimeBlipR < 0 = no foe / needs resample.
        // All transient (Dungeon ctor only, NOT serialized -> no save break).
        // b792 (owner round-76): chimeBlipMonIdx = WHICH monster the held sample came from. The
        // old coordinate-matched clear in killEntity missed any foe that walked (or was knocked)
        // off its sampled tile before dying, and the 3-turn hold then painted a ghost '?' on the
        // empty tile. Identity survives movement; the hold now also verifies the body is alive.
        int chimeBlipR, chimeBlipC; char chimeBlipGlyph; int chimeBlipMonIdx;
        int maxClearedDepth;    // deepest floor EVER cleared (sets the shop's stock tier)
        bool suppressArtifact;  // transient: the imminent regeneration must not plan an artifact
        bool shardVanishMsg;    // surface once: the jewel shards vanished on the stairs
        int themeMsg;           // THEME_* of the floor just generated; the turn loop announces
                                // it once on arrival, then clears it (generation-time only,
                                // never saved -- the theme's effects are baked into the spawns)
        // (b385's huntedMsg stood here; the HUNTED head is gone whole at b778. It was transient
        // and never saved, so its removal moves no save format.)
        // --- the dungeon seals behind you (batch 35): leaving a CLEARED floor forfeits
        // whatever still lies on it -- you extract one pack-load per clear. Old Henrick
        // makes a MODAL stair-side visit on arriving at each uncleared floor of depth 2+
        // (batch 36): one y/n offer, trading costs no turn, and he vanishes right after --
        // selling happens BEFORE the floor's loot is in hand, and there is never a stall
        // to camp beside. Both fields are transient arrival state and are never saved.
        bool greetMsg; // arm Henrick's modal stair-side offer on this arrival
        int guardDropIdx;    // errorCheck index of the artifact a slain guardian just dropped
                             // (-1 = none; the main loop surfaces the message once and resets it)
        // (b394's guardDropHunted stood here -- the flag that told a bounty head's drop from a
        // guardian's. It went with the HUNTED head at b778: every other guardItemIdx carrier in
        // the game is an artifactKind != AK_NONE guardian, so the flag had no remaining meaning.)
        int burstDmg;        // VOLATILE death-spray damage just dealt (0 = none; -1 = a braced
                             // shield swallowed the whole blast; -2 = the Great Library saw
                             // it coming and the player simply stepped clear); main loop
                             // surfaces it
        std::string burstName; // ...and the burster's clean name, for the message
        bool burstBlocked;   // batch 74: that spray was cut by a braced shield (message rider)
        // Batch 109 kill-hook plumbing (killEntity is message-free; the main loop voices):
        std::string libCatalogNote; // species whose trick the Great Library just finished
                                    // cataloging (empty = none)
        std::string libMasterNote;  // b583 (#42b): CLASS whose card just filled (mastered); the
                                    // turn loop voices the milestone then clears it (empty = none)
        bool coReady;        // Nell's CO meter just hit full -- announce + blink
        int leoCrowdGone;    // b274: spectators just dispersed by Leo's death (killEntity
                             // scatters them; the main loop voices their parting line once)
        bool archivesAnnounce; // batch 113: the Keeper of the Archives is on this floor --
                               // voice its studied-from-afar line on the next player action
                               // (transient; the flee-ban is inherent to the kind)
        Monster* inspectFoe;   // batch 124: while the player is inspecting a monster ('L'), the
                               // sidebar shows the true studied stats vs THIS foe (Great
                               // Library class card, changed stats in yellow); NULL otherwise
                               // (transient -- set/cleared entirely within the 'L' handler)
        int bloonPrizeIdx;     // batch 115: the Quartet in ESCROW while the bloon family
                               // splits -- the LAST family member to die drops it (saved)
        int bloonPop;          // ...a split just happened: 1 = the ZOMG, 2 = a BFB
                               // (transient; the main loop voices "popped!" once)
        int bloonPopCount;     // ...how many children actually fit (transient)
        // A detonated smoke bomb's cloud center: while the player's smokeTurns run, every
        // tile within SMOKE_CLOUD_RADIUS (Chebyshev) of here is obscured BOTH ways -- the
        // player can't see what's inside either (tiles render blue; see inSmokeCloud).
        int smokeRow, smokeCol;
        // --- batch 112: Spikeweed Shoes ground cover. TRANSIENT and CURRENT-FLOOR only:
        // changeDepth and a state load clear the whole field (the plants live SPIKE_TTL
        // player actions anyway, and the once-per-floor mine flag lives on the PC).
        unsigned char spikeKind[ROWS][COLS]; // SPIKE_NONE / SPIKE_WEED / SPIKE_ROCK
        int spikeTTL[ROWS][COLS];            // player actions before the plant withers
        int spikeStillR, spikeStillC, spikeStillN; // consecutive same-tile waits (spikerock brewing)
        int mineRow, mineCol;                // the buried potato mine (-1 = none out)
        int mineArm;                         // player actions until it arms (0 = armed)
        // b328 (owner): the Kappala's spilled prize -- a kill NOT adjacent to the player
        // leaves a red bloodstain on the corpse's tile for KAPPALA_STAIN_TURNS player
        // actions; treading one grants the full blood-drink. TRANSIENT and current-floor
        // only, same rules as the spike field above (spikeClearAll wipes these too).
        int stainRow[KAPPALA_STAIN_MAX], stainCol[KAPPALA_STAIN_MAX], stainTurns[KAPPALA_STAIN_MAX];
        Dungeon();
};

// True while a live smoke cloud (player->smokeTurns > 0) covers (row, col): tiles inside
// are hidden from the PLAYER too -- drawn blue, contents suppressed, monsters untargetable.
bool inSmokeCloud(const Dungeon& d, int row, int col);

// Batch 112 (Spikeweed Shoes): wipe the whole transient ground-cover field -- every
// spikeweed/spikerock, the stillness counter, and the buried mine. Called on stair
// travel (changeDepth) and on a state load; the once-per-floor flag lives on the PC.
void spikeClearAll(Dungeon* d);

Cell init_cell(int, int, char, int, Entity*);
Room init_room(Cell, int, int);
void resetMapAndRooms(Cell map[][COLS], Room* rooms);
// Dungeon init_dungeon();
void updateRoomPos(Room*, int, int);
int getRoomDistance(const Room&, const Room&);
Entity* EntityHere(const Dungeon& d, int row, int col);
// Index of the room containing (row,col), or -1 if it lies in a corridor / no room.
int roomIndexOf(const Dungeon& d, int row, int col);

// b664 (owner round-54): Meta Knight is not ON the floor until the player walks into his arena.
// While he is held OFF-STAGE he is not drawn, he takes no turns, nothing sees him and he
// announces nothing -- so the fight begins with his entrance instead of with a shape already
// standing in a dark room, and he cannot cape himself out of the arena before it is sealed.
// The rule lives here, not in the turn engine's private seam, because Render needs the same
// one test the AI uses.
inline bool mkHeldOffstage(const Dungeon& d, const Monster* m)
{
    return m && m->artifactKind == AK_METAKNIGHT && !m->dead
           && d.mkArenaR0 >= 0 && !d.mkArenaEntered;
}

// b671 (owner round-55): what the eruption at (r,c) is doing this frame, for the renderer --
// 0 = nothing fusing here, 1 = the warning flash is LIT, 2 = it is going up right now.
inline int mkEruptStageAt(const Dungeon& d, int r, int c)
{
    for(int i = 0; i < d.mkEruptCt; i++) {
        if(d.mkEruptR[i] != r || d.mkEruptC[i] != c) { continue; }
        int st = d.mkEruptStage[i];
        return st >= 4 ? 2 : (st == 0 || st == 2) ? 1 : 0;
    }
    return 0;
}

// b702 (owner round-58 #2): is (r,c) under the bullseye lantern's standing bar of light? Lives
// here, beside the arena test, for the same reason: the AI's movement filter has to ask it
// without reaching into the turn seam, and so does the renderer.
inline bool beamWardHoldsAt(const Dungeon& d, int r, int c)
{
    if(d.beamWardTurns <= 0) { return false; }
    for(int i = 0; i < d.beamWardCt; i++) {
        if(d.beamWardR[i] == r && d.beamWardC[i] == c) { return true; }
    }
    return false;
}

// b668 (owner round-55): the arena's bounds, readable from anywhere. TurnSupport's
// mkArenaHolds is this test; it lives here as well so the AI's own movement filter
// (calculateNextCell) can refuse a step out of the room without reaching into the turn seam.
inline bool mkArenaHoldsAt(const Dungeon& d, int r, int c)
{
    return d.mkArenaR0 >= 0 && r >= d.mkArenaR0 && r <= d.mkArenaR1
           && c >= d.mkArenaC0 && c <= d.mkArenaC1;
}

#endif