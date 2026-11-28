#ifndef RENDER_H
#define RENDER_H
#include "MapComponents.hpp"

// Draws the dungeon. fog != 0 honors the player's remembered/lit cells (normal
// play); fog == 0 reveals the whole map (the 'f' cheat and teleport targeting).
void drawDungeon(const Dungeon& dungeon, int fog);
// b826/b840: is this body hidden from the player's EYES whatever the light says -- invisible (the
// phased-out boss, a mid-dash hop, the buried Seam Haunt) or a Meta Knight held off-stage? The map
// draw's own test, shared with the target picker ('l' inspect, 'r' aim) and the chime blip's
// "a foe is in sight" scan, so a body the map does not draw cannot be found any other way.
// (The debug whole-map light reveals everything, as on the map.)
bool entityHidden(const Dungeon& d, const Monster* ent);

// Persistent status line. setMessage stores a message AND prints it at MESSAGE_ROW;
// drawDungeon re-renders the stored message after its erase() so it stays on screen
// until another setMessage replaces it (no more "press any key to continue" pauses).
// setMessageColor wraps the text in a color pair; clearMessage blanks the line.
void setMessage(const char* fmt, ...);
void setMessageColor(int colorPair, const char* fmt, ...);
// b712: the ncurses colour pair an item's CLASS is painted in on the two TEXT surfaces -- the
// sidebar (b706) and the message feed -- so an item reads the same wherever it is named.
// b714 (owner): the three value tiers are gone from both; artifacts are GOLD, everything else
// is -1, "leave it alone". itemClassRank (Items.hpp) is still the rule; the FLOOR is itemColor.
int itemClassPair(const Item& it);
// b242: PASSIVE tail text -- appended (green) after whatever normal text holds the message
// row. Never marked unread, never gates a keypress; accumulates within a turn and clears on
// the player's next key (expireMessageOnAction). The poison tick readout uses this.
void setMessagePassive(const char* fmt, ...);
void clearMessagePassive();
// b224: a guardian/event line that bypasses the monster-phase coalescer (shown solo, gated).
void setMessageDramatic(int colorPair, const char* fmt, ...);
// b320: Master Kohga's bait item blinks red once (quick, non-blocking) at (row,col).
void flagBaitFlash(int row, int col);
void flagShardFlash(int row, int col); // b480: a hidden jewel shard's blue floor-flash
void blinkShardReveal(const Dungeon& dungeon, int row, int col); // b582 (#19): the first shard's blocking twice-blink reveal
void clearMessage();
const char* currentMessage(); // read-only peek (the shop relays equip stat-deltas with it)

// getch() that also marks the current message as SEEN (any real keypress while it is on
// screen counts as reading it). ALL player-facing input must come through here: setMessage
// holds a still-unseen message behind a "(press a key)" gate before replacing it, and this
// is what clears that flag. A raw getch() would leave phantom gates behind.
int gameGetch();

// b716: gameGetch with a deadline -- ERR when `ms` passes with no key. For a wait that has to
// notice a WALL-CLOCK condition coming true while the player is doing nothing (Henrick's tale).
int gameGetchTimed(int ms);

// Holds the current message on screen with a "(press a key)" hint and blocks until a key is
// pressed. Used to gate two-or-more combat dialogues that resolve within one player turn so
// each is readable instead of being clobbered by the next.
void messageWaitMore();
// b786: flag the last-drawn board STALE (a body just left the model); the next message hold
// repaints before it blocks, so a slain monster's glyph never stands under "(press a key)".
void boardMarkStale();

// b647 (owner round-53): suppress every keypress hold while the floor is running on the WALL
// CLOCK (Meta Knight's bullet hell). The text still paints -- the same-turn gate, the coalesced
// box and the passive-feed paging simply stop asking the player to acknowledge it, because
// the knives do not wait and neither should the player's hands.
void msgSetNoGate(bool on);

// b675 (owner round-56 #2): the animation beat. Every visible animation frame waits here instead
// of on napms -- a key pressed during one is EATEN (it buys no move and no attack) and latches the
// skip, so the rest of the phase's animation runs instantly. animSkipReset clears the latch when
// the player next gets control; animSkipping reports it for callers that can drop whole frames.
void animPause(int ms);
void animSkipReset();
bool animSkipping();

// Batch 203 (owner): the monster-phase message coalescer. Between Begin and End,
// setMessage/setMessageColor QUEUE instead of gating each other keypress-by-keypress; the
// flush (End, a death, or an explicit messageWaitMore) shows everything queued as one
// stacked box over MESSAGE_ROW for a single keypress. Pause/Resume exempt deliberate
// hit-by-hit theater (MkLeo's combo); Pause flushes first so order is preserved.
void msgCoalesceBegin();
void msgCoalesceEnd();
void msgCoalesceFlush();
void msgCoalescePause();
void msgCoalesceResume();

// Batch 62 (owner spec): message lifetime rules.
// messageUnread(): true while the current message has had no key pressed over it -- prompts
// that paint their own text at MESSAGE_ROW must hold it (messageWaitMore) before covering it.
// expireMessageOnAction(): called once per real key in the main input loop; clears a message
// that has sat at least MESSAGE_LINGER_MS (a younger one is left alone -- and new text set by
// the action itself simply replaces whatever is on the row, overriding the linger window).
bool messageUnread();
void expireMessageOnAction();

// Recomputes the player's lit/remembered cells via raycasting from the player.
void updateVisible(Dungeon* d);

// The Wicked Lasers(R) Torch's ray rule (batch 108): true if a Bresenham ray from
// (r0,c0) reaches (r1,c1) crossing at most WICKED_STONE_PIERCE solid cells -- infinite
// down open corridors, a tile or two into the rock that lines them. Shared by the
// torch's passive light here and its NOVA (PlayerInput).
bool wickedRayReaches(const Dungeon* d, int r0, int c0, int r1, int c1);

// Game-over screen: reveals the whole map and prints `outcome` plus the run's
// final stats (depth, kills, HP, items). Blocks on a keypress before returning.
void showEndScreen(const Dungeon& d, const char* outcome);

// Title screen: explains the goal and lists the controls, then waits for a
// keypress (which it returns, so the caller can treat 'q' as quit). Skipped
// entirely when the game is launched with --skip-intro.
int showStartScreen();

// In-game controls reference (opened with '?'; 'c' became the up-stairs alias in b246);
// blocks on a keypress.
void showControlsScreen();

#endif
