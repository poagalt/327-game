#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ncurses.h>

#include "Render.hpp"
#include "Entities.hpp"
#include "Guardians.hpp" // b470: bloonBodyGlyphAt -- the per-cell glyph of a multi-cell bloon body
#include "Items.hpp"
#include "GeneralUtil.hpp"
#include "MapComponents.hpp"
#include "GameConstants.hpp"
#include "GameData.hpp" // b269: the gold-warp lies wear real catalog faces (goldWarpFaces)
#include "DebugLog.hpp" // b217: log the enchanting table's discovery moment
#include "TurnHandler.hpp" // b516: playerHasFleetStep() for the skirmisher's greaves sidebar readout

// --- persistent status line ---------------------------------------------------------
// The message line (MESSAGE_ROW) used to be wiped by drawDungeon's erase(), so every
// notification had to pause on getch() to be readable. Instead we remember the current
// message here; drawDungeon re-paints it after erase(), so it stays put until something
// else replaces it. g_messageColor 0 means "no color pair".
static char g_message[512] = "";
static int  g_messageColor = 0;

// True while the CURRENT message has been painted but the player hasn't pressed a key since.
// This is the whole anti-trump guarantee (batch 46): setMessage holds an unseen message with
// the "(press a key)" gate BEFORE replacing it, and gameGetch() marks a message seen the
// moment the player answers any real prompt while it is on screen. The old scheme relied on
// every call site remembering to call sameTurnGate() first -- the ones that forgot (the Chug
// Jug completion line, ...) got silently overwritten by the next gated message.
static bool g_msgUnseen = false;

// When the current message was set (wall clock). Batch 62 (owner spec): a message is
// protected for MESSAGE_LINGER_MS -- an action inside that window never blanks it (new text
// may still REPLACE it; fresh text always wins). Once it has sat MESSAGE_LINGER_MS, the
// player's next action clears the row so stale lines don't linger under new turns.
static long g_msgSetAtMs = 0;

// getch() with the "seen" bookkeeping: any real key the player presses while a message is on
// the row means they've read it. ERR (a timeout()-driven idle repaint tick) is not a keypress.
// b774: a console the player RESIZES mid-run. curses hands the app a KEY_RESIZE and keeps
// drawing at the old size until the app adopts the new one -- and the game never did, so
// stretching the window left the screen pinned at whatever it was at launch (a real problem on
// Windows, where b773 sets that size itself and the natural next move is to maximise). The key
// is swallowed here rather than passed on: every caller treats an unknown key as a wasted turn,
// and a window drag is not a move. The next paint is a full one, so no caller needs to know.
static int adoptResize(int c) {
    while(c == KEY_RESIZE) {
#ifdef PDCURSES
        resize_term(0, 0); // PDCurses: "take the console's current size"
#endif
        clearok(stdscr, TRUE); // the old contents are meaningless at the new size
        c = getch();
    }
    return c;
}

int gameGetch() {
    int c = adoptResize(getch());
    if(c != ERR) g_msgUnseen = false;
    return c;
}

// b716 (owner round-62 #1): gameGetch with a deadline. Returns ERR if `ms` elapses with no key,
// so a caller that is ALSO waiting on the wall clock (Henrick's tale) can re-test its own
// condition and act on it while the player stands still, instead of only on their next key.
// Blocking mode is restored before returning -- every other input site expects it.
int gameGetchTimed(int ms) {
    if(ms <= 0) { return ERR; }
    timeout(ms);
    int c = adoptResize(getch()); // b774: a window drag is not the key this wait is looking for
    timeout(-1);
    if(c != ERR) g_msgUnseen = false;
    return c;
}

// True while the current message has never had a key pressed over it. Prompts that paint
// their own text at MESSAGE_ROW (Henrick's stair-side greeting) check this and hold the
// pending message with messageWaitMore() first -- otherwise an arrival line ("the boss
// lurks here!") was covered by the prompt and then trumped by the farewell (batch 62).
// b674: a STANDING coalescer box (see g_boxCt) is the current message just as much as g_message is.
static int g_boxCtFwd(); // defined with the box below -- messageUnread is declared this early
bool messageUnread() { return (g_message[0] != '\0' || g_boxCtFwd() > 0) && g_msgUnseen; }

// The action-side half of the linger rule (batch 62): called once per real key read in the
// main input loop. A message that has been on screen at least MESSAGE_LINGER_MS is cleared
// by the action (the next repaint blanks the row); a younger one stays put. Text the action
// itself sets afterwards simply replaces whatever is here -- the override half of the rule.
static void flushPassiveFeed(); // b527: defined after feedPrintWrapped/paintMessage
void expireMessageOnAction() {
    if(g_message[0] && !g_msgUnseen && nowMs() - g_msgSetAtMs >= MESSAGE_LINGER_MS)
        clearMessage();
    flushPassiveFeed();    // b527: page any passive lines that didn't fit this turn before wiping them
    clearMessagePassive(); // b242: the passive feed lives one player action, then re-accumulates
}

// Paints g_message at MESSAGE_ROW (clearing the old line). Does not refresh -- callers
// either refresh directly (setMessage) or let drawDungeon's refresh flush it.
// Batch 242 (owner: "display passive (no keypress confirmation) text ... that shows the
// player the damage their poison does to an envenomed enemy every turn"): a PASSIVE
// channel -- venom/bleed/soul-bleed ticks, the orbiting glaives' shave, the torch's beam
// sear, and the like. Painted green, never marked unread, never gating with a "(press a
// key)". Accumulates within a turn, cleared on the player's next key.
// b527 (owner round-41: "each separate item on its own row ... if rows run out then do a
// keypress confirmation ... then wipe that and display what's left"): the old single
// space-joined tail became an ARRAY -- one line PER source, each painted on its own row
// below the message (bottom priority). If they overflow the terminal, flushPassiveFeed
// pages through them with a keypress before they're cleared (expireMessageOnAction).
#define PASSIVE_MAX 48
static char g_passive[PASSIVE_MAX][192];
static int  g_passiveCt = 0;
static int  g_passiveDropped = 0; // beyond PASSIVE_MAX: oldest fold into a "(+N earlier)" tally

// b647 (owner round-53): while the world is running on the WALL CLOCK -- Meta Knight's bullet
// hell is the only such phase -- nothing may stop for a keypress. Every "(press a key)" hold
// (the same-turn gate, the coalesced box, the overflowing passive feed) paints its text and
// returns immediately instead. The text is still shown; only the hold is dropped.
static bool g_msgNoGate = false;
void msgSetNoGate(bool on) { g_msgNoGate = on; }
// b525 (owner round-41: "wrap all text in bottom feed to the length of the dungeon ... without
// regards to keeping words together"): print `text` from (row, startCol), breaking on WORD
// boundaries so no line runs past the dungeon's own width (cols 0..MAX_USE_COL). The raw printw
// ran clear across the terminal -- under the sidebar -- and split words wherever the edge fell.
// A word longer than a whole line is hard-broken as a last resort. Returns the LAST row written;
// *endCol (if given) receives the column just past the final character, so a caller can ride a
// suffix or a "(press a key)" hint on the same line. colorPair 0 = no color. The terminal is
// always >= COLS(150) > MAX_USE_COL wide, so addch never triggers ncurses' own edge auto-wrap.
// b624 (owner round-51 #5: a quicksilver saber's pickup "glitched out the bottom feed text"):
// `dry` measures instead of painting -- same row/column arithmetic, no cursor moves and no
// addch. paintMessage uses it to learn how tall a message really is BEFORE it paints, so a
// tall stacked preview (the saber's five stat rows) can start high enough to fit on screen
// instead of running off the bottom, where every move() past the last row failed and the
// remaining characters piled onto one row.
static int feedPrintWrapped(int row, int startCol, int colorPair, const char* text, int* endCol,
                            bool dry) {
    const int wrapCol = MAX_USE_COL; // the last column a feed line may occupy
    if(colorPair && !dry) { attron(COLOR_PAIR(colorPair)); }
    int col = startCol;
    if(!dry) { move(row, col); }
    for(const char* p = text; *p; ) {
        if(*p == '\n') { // b606 (owner round-48 #3): a hard row break -- the "if worn" preview stacks
            row++; col = 0; if(!dry) { move(row, col); } // one stat per row, like the drop/equip menu
            p++;
            continue;
        }
        if(*p == ' ') { // a separator: keep it, but never dangle one at the start of a wrapped line
            if(col > 0 && col <= wrapCol) { if(!dry) { addch(' '); } col++; }
            p++;
            continue;
        }
        int wl = 0;
        // b624: a word ENDS at a hard break too. Without the '\n' test the scanner swallowed the
        // break into the middle of a word, so the row-break branch above never fired for it: the
        // newline was handed to addch (whose own line wrap did the visible break, but only while
        // rows remained) and this function's returned row count stayed one short per break. On a
        // terminal with no room left, addch's break went nowhere and every remaining stat piled
        // onto the last row -- the quicksilver saber's pickup, exactly as reported.
        while(p[wl] && p[wl] != ' ' && p[wl] != '\n') { wl++; }
        if(col > 0 && col + wl > wrapCol + 1) { row++; col = 0; if(!dry) { move(row, col); } } // wrap
        for(int i = 0; i < wl; i++) {
            if(col > wrapCol) { row++; col = 0; if(!dry) { move(row, col); } } // longer than a line
            if(!dry) { addch((unsigned char) p[i]); }
            col++;
        }
        p += wl;
    }
    if(colorPair && !dry) { attroff(COLOR_PAIR(colorPair)); }
    if(endCol) { *endCol = col; }
    return row;
}

// Convenience wrapper: the painting form (the overwhelming majority of calls).
static int feedPrintWrapped(int row, int startCol, int colorPair, const char* text, int* endCol) {
    return feedPrintWrapped(row, startCol, colorPair, text, endCol, false);
}

// b624: how many ROWS `text` occupies when wrapped from column 0. One-based (a plain line = 1).
static int feedRowsNeeded(const char* text) {
    return feedPrintWrapped(0, 0, 0, text, NULL, true) + 1;
}

// b674 (owner round-56 #1): the STANDING BOX. A coalesced flush no longer collapses to its last
// line and charges a keypress -- it leaves every line it painted standing here, in their own
// colours, and paintMessage re-renders the whole stack on each redraw. g_message and g_boxCt are
// mutually exclusive: whichever is non-empty IS the current message, and both answer the same
// g_msgUnseen anti-trump latch, so text that would REPLACE an unread box still gates first.
#define BOX_MAX_LINES 12 // CO_MAX_LINES (10) + the carried-forward line + the overflow note
static char g_boxText[BOX_MAX_LINES][512];
static int  g_boxColor[BOX_MAX_LINES];
static int  g_boxCt = 0;
static int g_boxCtFwd() { return g_boxCt; }

// b545 (owner round-43): *msgEndRow / *msgEndCol (when given) receive where the MAIN message's
// wrapped text actually ended -- the last row it occupied and the column just past its final
// character. messageWaitMore rides its "(press a key)" hint there; before this it used
// (MESSAGE_ROW, strlen(g_message)), which for a long wrapped line (the Master Kohga reveals)
// pointed at a column far off the right edge and the wrong row, so the hint printed adrift.
static void paintMessage(int* msgEndRow = NULL, int* msgEndCol = NULL) {
    // b624 (owner round-51 #5): a message may be several rows tall now (the stacked "if worn"
    // preview, the per-row equip delta). Measure it first and, when it can't fit below
    // MESSAGE_ROW, start it high enough that its LAST row lands on the final terminal row --
    // the same grow-up fallback msgCoalesceFlush has used since b224. Without this the tail
    // rows were written off-screen: move() failed, the cursor stayed put, and the rest of the
    // text piled onto one row (the quicksilver saber's five-stat preview, the report).
    int maxy, maxx; getmaxyx(stdscr, maxy, maxx); (void) maxx;
    int startRow = MESSAGE_ROW, need = 0;
    if(g_boxCt > 0) { for(int i = 0; i < g_boxCt; i++) { need += feedRowsNeeded(g_boxText[i]); } }
    else if(g_message[0]) { need = feedRowsNeeded(g_message); }
    if(need > 0 && MESSAGE_ROW + need > maxy) { startRow = max(0, maxy - need); }
    move(min(startRow, (int) MESSAGE_ROW), 0); clrtobot();
    int row = startRow, col = 0;
    if(g_boxCt > 0) { // b674: the standing stack, one line per row, each in its own colour
        for(int i = 0; i < g_boxCt; i++) {
            row = feedPrintWrapped(i == 0 ? startRow : row + 1, 0, g_boxColor[i], g_boxText[i], &col);
        }
    } else if(g_message[0]) {
        row = feedPrintWrapped(startRow, 0, g_messageColor, g_message, &col);
    }
    if(msgEndRow) { *msgEndRow = row; }
    if(msgEndCol) { *msgEndCol = col; }
    // b527: each passive line on its OWN row below the message (green, wrapped), bottom priority.
    // Non-blocking here -- if they run off the terminal we clip and note "(+N more)"; the keypress
    // paging happens once per action in flushPassiveFeed (called before the feed is wiped).
    if(g_passiveCt > 0 || g_passiveDropped > 0) {
        int next = (g_message[0] || g_boxCt > 0) ? row + 1 : MESSAGE_ROW;
        int i = 0;
        for(; i < g_passiveCt; i++) {
            if(next > maxy - 1) { break; } // rows run out: fall through to the "(+N more)" note
            next = feedPrintWrapped(next, 0, COLOR_GREEN, g_passive[i], NULL) + 1;
        }
        int leftover = (g_passiveCt - i) + g_passiveDropped;
        if(leftover > 0) {
            int noteRow = min(next, maxy - 1);
            attron(COLOR_PAIR(COLOR_GREEN));
            // b647: under a real-time phase there IS no paging keypress -- don't promise one
            mvprintw(noteRow, 0, g_msgNoGate ? "(+%d more)" : "(+%d more -- press a key)", leftover);
            attroff(COLOR_PAIR(COLOR_GREEN));
        }
    }
}

void setMessagePassive(const char* fmt, ...) {
    char part[192];
    va_list ap; va_start(ap, fmt);
    vsnprintf(part, sizeof(part), fmt, ap);
    va_end(ap);
    // b527: one row PER passive source, not a space-joined tail. Beyond the cap the oldest fold
    // into a "(+N earlier)" tally (mirrors the coalescer) so a torch searing a whole room can't
    // scribble past the array.
    if(g_passiveCt >= PASSIVE_MAX) { g_passiveDropped++; }
    else { snprintf(g_passive[g_passiveCt++], sizeof(g_passive[0]), "%s", part); }
    paintMessage();
    refresh();
}

void clearMessagePassive() { g_passiveCt = 0; g_passiveDropped = 0; }

// b527: at the end of a turn, if the passive lines overflowed the terminal the player only saw the
// first screenful -- page through ALL of them, a screenful at a time with a keypress each, before
// they're wiped (called from expireMessageOnAction, with getch already blocking). A no-op when they
// fit: the player already read them live off the message feed, no keypress owed.
static void flushPassiveFeed() {
    if(g_passiveCt == 0) { return; }
    if(g_msgNoGate) { return; } // b647: no paging holds while the wall clock is driving the floor
    int maxy, maxx; getmaxyx(stdscr, maxy, maxx); (void) maxx;
    if(MESSAGE_ROW + 1 + g_passiveCt < maxy) { return; } // all fit below the message row -- already seen
    int start = 0;
    while(start < g_passiveCt) {
        move(MESSAGE_ROW, 0); clrtobot();
        int next = MESSAGE_ROW, drawn = 0;
        for(int i = start; i < g_passiveCt && next <= maxy - 2; i++) {
            next = feedPrintWrapped(next, 0, COLOR_GREEN, g_passive[i], NULL) + 1;
            drawn++;
        }
        if(drawn == 0) { drawn = 1; } // safety on a tiny terminal -- never spin
        start += drawn;
        attron(A_REVERSE);
        mvprintw(maxy - 1, 0, start < g_passiveCt ? " passive damage -- press a key (more) "
                                                  : " passive damage -- press a key ");
        attroff(A_REVERSE);
        refresh();
        getch();
    }
}

void clearMessage() { g_message[0] = '\0'; g_messageColor = 0; g_boxCt = 0; g_msgUnseen = false; clearMessagePassive(); }

// Read-only peek at the stored message. The shop's fitting room relays the equip/unequip
// stat-delta line (set deep inside equipFromPack/unequipSlot) into its own footer with this,
// instead of duplicating the delta-formatting logic.
const char* currentMessage() { return g_message; }

// ---- Batch 203 (owner): the monster-phase message COALESCER ---------------------------
// "When multiple monsters damage the player in one turn, collapse their reports into a
// single box." While a window is OPEN (runGame's monster phase), setMessage/setMessageColor
// QUEUE their lines instead of gating each other with a "(press a key)" apiece; the flush
// (before the player's next input, at a death, or at an explicit mid-phase messageWaitMore)
// paints everything queued as ONE stack of lines growing UP from MESSAGE_ROW, costing ONE
// keypress. A window can be PAUSED (MkLeo's hit-by-hit combo is deliberate theater, batch
// 143) -- pausing flushes what's queued first so on-screen order stays event order.
#define CO_MAX_LINES 10
static bool g_msgCoalesce = false;
static int  g_msgCoPause  = 0;
static char g_coText[CO_MAX_LINES][512];
static int  g_coColor[CO_MAX_LINES];
static int  g_coCt = 0;
static int  g_coDropped = 0; // overflow beyond CO_MAX_LINES: oldest collapse into a count

static bool msgCoalescing() { return g_msgCoalesce && g_msgCoPause == 0; }


static void msgCoalesceQueue(int colorPair, const char* fmt, va_list ap) {
    if(g_coCt >= CO_MAX_LINES) { // keep the newest lines; the oldest fold into "(+N earlier)"
        g_coDropped++;
        for(int i = 1; i < CO_MAX_LINES; i++) {
            snprintf(g_coText[i - 1], sizeof(g_coText[0]), "%s", g_coText[i]);
            g_coColor[i - 1] = g_coColor[i];
        }
        g_coCt = CO_MAX_LINES - 1;
    }
    vsnprintf(g_coText[g_coCt], sizeof(g_coText[0]), fmt, ap);
    g_coColor[g_coCt] = colorPair;
    g_coCt++;
}

// b674: append one line to the box being assembled, dropping the OLDEST when it is full (the
// same "keep the newest" rule the queue itself uses).
static void boxAppend(char text[BOX_MAX_LINES][512], int color[BOX_MAX_LINES], int* n,
                      int colorPair, const char* line) {
    if(*n >= BOX_MAX_LINES) {
        for(int i = 1; i < BOX_MAX_LINES; i++) {
            snprintf(text[i - 1], 512, "%s", text[i]);
            color[i - 1] = color[i];
        }
        *n = BOX_MAX_LINES - 1;
    }
    snprintf(text[*n], 512, "%s", line);
    color[*n] = colorPair;
    (*n)++;
}

// b674 (owner round-56 #1: "remove keypress confirmation firing for multiple text lines
// displaying as long as they are all displayed at the same time"). The flush no longer holds
// for a key at all: every line it has is painted AT ONCE and left STANDING (g_box*), unread.
// Nothing is lost, because nothing has been replaced -- the player reads the whole stack while
// deciding their next move, and that move (gameGetch) marks it seen. The gate has not gone
// away, it has MOVED to the only place it was ever needed: any later text that would REPLACE
// this box carries it forward into the next box (below) or, outside a window, trips the
// g_msgUnseen anti-trump hold in setMessage/setMessageColor. "Separate ones" -- a line that
// cannot share the screen with what came before -- are still gated, one keypress each.
void msgCoalesceFlush() {
    if(g_coCt == 0) { return; }
    char text[BOX_MAX_LINES][512]; int color[BOX_MAX_LINES]; int n = 0;
    // An unread predecessor -- a standing box, or a plain line set before the window opened --
    // joins this box rather than being overwritten unread (the b203 anti-trump rule, unchanged).
    if(messageUnread()) {
        if(g_boxCt > 0) { for(int i = 0; i < g_boxCt; i++) { boxAppend(text, color, &n, g_boxColor[i], g_boxText[i]); } }
        else            { boxAppend(text, color, &n, g_messageColor, g_message); }
    }
    if(g_coDropped > 0) {
        char note[48];
        snprintf(note, sizeof(note), "(+%d earlier reports)", g_coDropped);
        boxAppend(text, color, &n, 0, note);
    }
    for(int i = 0; i < g_coCt; i++) { boxAppend(text, color, &n, g_coColor[i], g_coText[i]); }
    g_coCt = 0; g_coDropped = 0;
    if(n == 1) { // a single report trumping nothing: exactly a plain setMessage
        g_boxCt = 0;
        snprintf(g_message, sizeof(g_message), "%s", text[0]);
        g_messageColor = color[0];
    } else {
        // b224 (owner: "stacked text pushes up into the dungeon instead of down below"): the box
        // grows DOWNWARD from the message row into the empty terminal space below the map, and
        // only sits against the screen bottom when the terminal is too short -- paintMessage owns
        // that arithmetic now (b624 taught it the same fallback), so the box is just state here.
        g_message[0] = '\0'; g_messageColor = 0;
        g_boxCt = n;
        for(int i = 0; i < n; i++) { snprintf(g_boxText[i], sizeof(g_boxText[0]), "%s", text[i]); g_boxColor[i] = color[i]; }
    }
    paintMessage();
    refresh();
    g_msgUnseen = true;
    g_msgSetAtMs = nowMs();
}

void msgCoalesceBegin()  { g_msgCoalesce = true; }
void msgCoalesceEnd()    { g_msgCoalesce = false; g_msgCoPause = 0; msgCoalesceFlush(); }
void msgCoalescePause()  { if(g_msgCoPause++ == 0) { msgCoalesceFlush(); } }
void msgCoalesceResume() { if(g_msgCoPause > 0) { g_msgCoPause--; } }

void setMessage(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    if(msgCoalescing()) { msgCoalesceQueue(0, fmt, ap); va_end(ap); return; } // b203
    if(g_msgUnseen) messageWaitMore(); // never trump an unread message -- hold it first
    vsnprintf(g_message, sizeof(g_message), fmt, ap);
    va_end(ap);
    g_boxCt = 0; // b674: a plain line replaces a standing box (which the hold above just cleared)
    g_messageColor = 0;
    paintMessage();
    refresh();
    g_msgUnseen = true;
    g_msgSetAtMs = nowMs();
}

void setMessageColor(int colorPair, const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    if(msgCoalescing()) { msgCoalesceQueue(colorPair, fmt, ap); va_end(ap); return; } // b203
    if(g_msgUnseen) messageWaitMore(); // never trump an unread message -- hold it first
    vsnprintf(g_message, sizeof(g_message), fmt, ap);
    va_end(ap);
    g_boxCt = 0; // b674: a plain line replaces a standing box (which the hold above just cleared)
    g_messageColor = colorPair;
    paintMessage();
    refresh();
    g_msgUnseen = true;
    g_msgSetAtMs = nowMs();
}

// Batch 224 (owner: "guardian/event text for a layer should ignore the stacked-text protocol
// for dramatic effect"): a message that must NOT be folded into the monster-phase coalescer
// box -- a guardian's special-ability beat, a boss line, a layer event. During a coalescing
// window it flushes whatever is already queued (so on-screen order stays event order), then
// shows this line on its own with its own keypress before the window resumes stacking. Outside
// a window it is just setMessageColor. Mirrors the Pause/Resume that already exempts Leo's
// theater (b143) -- the same proven path, wrapped for one-off dramatic lines.
void setMessageDramatic(int colorPair, const char* fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    bool wasCoalescing = g_msgCoalesce && g_msgCoPause == 0;
    if(wasCoalescing) { msgCoalescePause(); } // flush the queue, suspend stacking
    setMessageColor(colorPair, "%s", buf);    // now paints immediately (window paused)
    if(wasCoalescing) { messageWaitMore(); msgCoalesceResume(); } // its own keypress, then resume
}

// Holds the current persistent message on screen until the player presses a key, marking it
// with a reverse-video "(press a key)" hint just past the text. Used to gate back-to-back
// combat dialogues that resolve within a single player turn (TurnHandler's sameTurnGate), so
// a strike and the monster's same-turn counter-strike are each read before the next replaces
// it -- only kicks in when more than one dialogue lands in the same turn.
// b786 (owner round-75 #29: "make monster sprite disappear immediately after player deals
// killing blow"). killEntity clears the MODEL at once, but the canonical kill idiom
// (killEntity -> setMessage) holds "(press a key)" over the LAST DRAWN frame -- which still
// shows the dead monster's glyph. Rather than chase a repaint into every kill site (the b768
// some-paths-not-siblings trap), drawDungeon remembers which board it painted, killEntity
// flags that frame STALE, and messageWaitMore repaints before it holds. Only when flagged:
// scripted beats that direct-paint over the map (the inscription scrawl, lane flashes) must
// keep their frame.
static const Dungeon* g_boardShown = NULL;
static bool g_boardStale = false;
void boardMarkStale() { g_boardStale = true; }

void messageWaitMore() {
    if(g_boardStale && g_boardShown) {
        drawDungeon(*g_boardShown, 1); // clears g_boardStale itself
    }
    // Batch 203: a mid-window explicit hold (Gary's "fainted!", the wave banner) flushes
    // whatever the coalescer has queued -- the site wanted its line READ here, and the box
    // shows it (plus anything queued before it) with the same single keypress.
    if(msgCoalescing() && g_coCt > 0) { msgCoalesceFlush(); return; }
    // Repaint the held message FIRST, then place the hint just past it. The hint's column is
    // derived from strlen(g_message), so it MUST sit over the real text -- otherwise a code path
    // that cleared MESSAGE_ROW since the last setMessage (a mid-turn move()/clrtobot, a partial
    // redraw) left the row blank and this printed "(press a key)" adrift in a field of spaces
    // (the quicksilver-wraith double-attack reliably queued 3-4 gated dialogues and hit this).
    // Painting here makes the gate self-contained: whatever g_message currently holds is shown.
    // b545 (owner round-43): ride the hint on the message's ACTUAL wrapped end (row + column just
    // past the text), not (MESSAGE_ROW, strlen) -- a long line (a Master Kohga reveal) wraps down
    // several rows, so the old strlen column ran off the right edge and the hint printed adrift.
    int endRow = MESSAGE_ROW, endCol = 0;
    paintMessage(&endRow, &endCol);
    if(g_msgNoGate) { // b647: a real-time phase never holds -- the line is painted and stands
        refresh();
        g_msgUnseen = false;
        return;
    }
    attron(A_REVERSE);
    mvprintw(endRow, endCol + 1, " (press a key) ");
    attroff(A_REVERSE);
    refresh();
    getch();
    g_msgUnseen = false; // the keypress acknowledged whatever was on the row
}

// b675 (owner round-56 #2: "if the player moves while monster animations are taking place, the
// input is used (no actual movement/combat) to skip all animation"). Every animation beat waits
// through animPause instead of napms: it polls for a key in short slices and, the moment one
// arrives, EATS it (no move, no attack) and latches the skip -- from there every remaining beat
// of the phase returns instantly, so one impatient keypress fast-forwards the whole monster
// phase rather than queueing a step into it. The latch is cleared when the player next gets
// control (animSkipReset, atop takePlayerInput), so the next turn animates normally.
static bool g_animSkip = false;
void animSkipReset() { g_animSkip = false; }
bool animSkipping() { return g_animSkip; }
void animPause(int ms) {
    if(g_animSkip || ms <= 0) { return; }
    long until = nowMs() + ms;
    for(;;) {
        long left = until - nowMs();
        if(left <= 0) { break; }
        timeout((int) (left > ANIM_SKIP_POLL_MS ? ANIM_SKIP_POLL_MS : left));
        int c = getch();
        timeout(-1);
        if(c != ERR) { // the key is SPENT here: it buys the skip and nothing else
            g_animSkip = true;
            flushinp(); // and so is anything else already mashed into the buffer
            // ...with one exception: ESC is not a move, it is "let me out". Skip the animation
            // AND let it through, so a player hammering escape through a long phase reaches the
            // quit prompt on the first press instead of being told nothing happened.
            if(c == ESC_KEY) { ungetch(c); }
            return;
        }
    }
}

// Frame counter bumped once per drawDungeon (kept local to Render -- drawDungeon takes the dungeon
// by const&). Its ONE remaining job is per-frame memoization: "have I already answered this for
// this repaint?". It is NOT an animation clock -- see g_flashPhase.
static int g_frameTick = 0;

// b778 (owner round-72 #5): "all animations (so mostly color flickers) appear to reset whenever the
// player takes a step, this should not be the case -- they should be completely independent of
// player movement." Every flicker in this file used to be (g_frameTick & 1), i.e. keyed on how many
// times the screen had been REPAINTED. While the player stands still that is a real-time clock --
// the idle-input loop repaints once per ARTIFACT_FLASH_MS and the parity alternates evenly. But a
// single step fires a burst of repaints (one per visible monster action, plus every animation beat),
// so the phase jumps an unpredictable distance the instant the player moves: to the eye the flash
// RESETS on every step. Repaint count was never the quantity these effects meant.
//
// So the phase comes off the WALL CLOCK now, and the two clocks are separated rather than one being
// bent to do both jobs: g_frameTick still counts repaints for the memo (which genuinely means "this
// frame"), and this counts ARTIFACT_FLASH_MS slices of real time for anything that pulses. A flash
// keyed here is unaffected by how many frames were drawn, which is the whole ask -- and it also
// fixes the reverse case nobody had reported, where a long monster phase strobed the artifacts.
// Refreshed once per drawDungeon rather than read per cell: goldWarpLies calls it for every drawn
// tile, and a per-tile clock read would also let one frame paint two different phases.
static int g_flashPhase = 0;

// b340 (owner): while the Witch-King stands, every mind he has bent draws GRAY -- a floor of
// husks, legible at a glance. Refreshed once per drawDungeon; entityColor reads it per monster
// (preBentSpeed>0 marks a bent mind, the same bookkeeping the Soulsword's severing and his
// death-restore already zero, so a freed mind takes its own color back the moment the thread
// is cut). Sturm shares the preBent fields but is no Nazgul: no live wraith, no gray.
static bool g_wraithAlive = false;

// b683: does the gilded doppelganger's lineup go dark this turn? Refreshed once per drawDungeon
// (like g_wraithAlive) so entityColor, which sees only a Monster, can read it. Keyed on the
// player-turn clock, NOT the frame: a per-frame roll would strobe. The real body and its copies
// share the one answer -- suppressing only some would hand the player a cleaner tell than the flash.
static bool g_chainmailFlashOff = false;

// b748: is a lantern of revealing on the belt? Set once per drawDungeon (like g_wraithAlive) so
// entityColor, which sees only a Monster, can read it. Nothing keeps a secret inside that light,
// and the gilded doppelganger's whole trick is that its 1-HP flash copies pulse exactly like the
// real body -- so in the pool the COPIES stop pulsing and stand there as ordinary gold, which
// picks the real one out of the lineup without saying a word about it.
static bool g_revealingLantern = false;

// Boss tiles flash red<->white off g_flashPhase -- the same real-time clock the artifacts
// use -- so the flash advances on its own, independent of player movement, and keeps
// pulsing even while the player waits in place. (It used to count boss *actions*, which only
// happen during turn resolution, so the boss froze a solid color whenever the player idled;
// b778 took it off the repaint counter too, which JUMPED on every step. See g_flashPhase.)
static int entityColor(const Monster* ent) {
    long t = nowMs();
    if(t < ent->noticeFlashUntil) return COLOR_RED;                                  // "!" notice alert
    if(t < ent->questionFlashUntil) return COLOR_BLUE;                               // "?" masked double-take
    if(t < ent->damageFlashUntil) return ent->color == COLOR_RED ? COLOR_WHITE : COLOR_RED; // hurt flash
    // Frozen solid (a freeze rod's ice, a Tyson wall-slam): drawn the same CYAN as the
    // freeze text (batch 69, owner request), so the player can read at a glance which foes
    // are skipping their turns. Overrides even a guardian's flash -- a frozen guardian is
    // a safe guardian.
    if(ent->frozen > 0) return COLOR_CYAN;
    // Blinded by the Gold-Laced Chainmail's flash: drawn ORANGE for as long as the dazzle
    // lasts, so the player can read at a glance which foes are still stumbling blind
    // (overrides even a guardian's flash -- a dazzled guardian is a safe guardian).
    if(ent->dazzled > 0) return ORANGE_PAIR;
    // b566 gave a netted foe a GREEN recolour; b628 (owner round-51 #4: "netted enemies should
    // have some kind of visual showing they're restrained -- that's not just a recolor, because
    // that doesn't work for monsters of the same recolor") takes it back. A tangled foe keeps
    // its SPECIES colour (so you can still tell what you caught) and is drawn REVERSED instead
    // -- see entityAttrs, an attribute no other status uses.
    // Artifact guardians flash exactly like the boss -- and so do the doppelganger's flash
    // copies, or the real one would be trivially picked out of the lineup.
    // b683 (owner round-56 #10): while the gilding holds, the lineup may go DARK instead -- the
    // corruption eats the one tell that was still honest, and the whole lineup draws as ordinary
    // bodies. See refreshChainmailFlash for the per-turn roll; the boss and every other guardian
    // keep their pulse, this is the doppelganger's own curse.
    if(ent->isBoss || ent->artifactKind != AK_NONE) {
        // b748: a lantern of revealing takes the lineup apart -- the flash COPIES draw as plain
        // gold, so the one body still pulsing is the doppelganger itself. Ahead of the b683 dark
        // roll: the corruption hides the tell, and this light is the answer to the corruption.
        if(g_revealingLantern && ent->artifactKind == AK_DUMMY) {
            return ent->color;
        }
        if(g_chainmailFlashOff
           && (ent->artifactKind == AK_CHAINMAIL || ent->artifactKind == AK_DUMMY)) {
            return ent->color;
        }
        return (g_flashPhase & 1) ? COLOR_RED : COLOR_WHITE;
    }
    // b340 (owner): a mind the Witch-King has bent is a gray husk until the thread is cut
    // (the Soulsword's severing, his half-HP stagger, or his death all zero preBentSpeed).
    if(ent->preBentSpeed > 0 && g_wraithAlive && !ent->friendly) return GRAY_PAIR;
    return ent->color;
}

// b744: entityAttrs takes no Dungeon, and the chug glow is PC state -- so drawDungeon sets this
// once per frame, right where it already reads the player, rather than threading a parameter
// through every glyph helper. False whenever there is no player (the recap map replays).
static bool g_chugGlow = false;

// b628 (owner round-51 #4): extra ncurses ATTRIBUTES for a monster's glyph, on top of its
// colour pair. A foe rooted in a retiarius's net draws in inverse video -- a solid block with
// its own symbol punched out of it, which reads as "wrapped and held" at a glance and, unlike a
// recolour, stays legible on a foe that already wears the colour a status would have used.
// b744 (owner round-63 #22): and a chug-juiced Partner Pikachu draws BOLD from the moment he
// drinks -- the owner's "his sprite should be bold from then on". He is the only friendly on the
// map, so no other body can wear it by accident; a net over him still wins the cell (a rooted
// partner needs to read as rooted first), and the two combine happily otherwise.
static int entityAttrs(const Monster* ent) {
    int a = ent->nettedTurns > 0 ? A_REVERSE : 0;
    if(ent->friendly && g_chugGlow) { a |= A_BOLD; }
    return a;
}

// The glyph to draw for a monster: a red '!' while its "notice" alert flashes (it just spotted
// the player), a blue '?' while its "question" alert flashes (it half-spotted a masked player),
// otherwise its normal symbol.
static char entityGlyph(const Monster* ent, int r, int c) {
    // b470: a multi-cell bloon draws a different glyph per body cell (/\ () vv for a ZOMG, '0'/'^'
    // for a BFB). It is always aware, so it never notice/question-flashes -- the body glyph wins.
    if(monsterIsBloon(*ent))
        return bloonBodyGlyphAt(*ent, r, c);
    long t = nowMs();
    if(t < ent->noticeFlashUntil)   return '!';
    if(t < ent->questionFlashUntil) return '?';
    return ent->symbol;
}

// An invisible boss (BOSS_INVIS, currently phased out) is not drawn at all -- the cell renders
// as the floor/item beneath it, so the player can't see or target it until it reappears.
// b664: a Meta Knight still held off-stage (the player has not walked into his arena) is hidden
// the same way -- his entrance is the fight's opening beat, not a shape waiting in the dark.
// b687 (owner round-57): ...except under the debug whole-map light, whose whole job is to answer
// "what is actually ON this floor". A reveal that hides the one monster you are testing for is
// a reveal that lies -- and the off-stage hold is a presentation rule, not a secret.
// b826 (owner round-80 #12): the boss test dropped the "isBoss". Monster::invisible has three
// writers and every one of them means "this body is not to be seen": the phased-out boss, the
// dash that sets it before a run of hops so each hop happens unseen (TurnSupport), and -- the
// one the owner met -- the buried Seam Haunt, which generates INSIDE a rock seam and waits
// there. rayCasting marks the rock cell a ray stops on as LIT, which is exactly the wall face
// beside a corridor you are walking down, and the lit branch draws whatever entity a cell
// holds without asking about its hardness. So the wall-burster was drawn as a plain 'w' sitting
// in the stone, several paces before it burst. `invisible` is the field that says do not draw
// this; one test, every body, and the sight predicates (playerSeesMonster) already agreed.
bool entityHidden(const Dungeon& d, const Monster* ent) { // b840: shared (Render.hpp)
    if(d.fullMapLit) { return false; }
    return ent->invisible || mkHeldOffstage(d, ent);
}

// Color a floor item: ordinary items use their own color, artifacts flash green<->gold
// on the real-time pulse so a legendary find on the floor is unmistakable, and prize-band gear
// (value >= HIGH_VALUE_RRTY -- the warlord's-crown tier) draws PINK (batch 205, owner)
// so a build-defining find reads at a glance without out-shouting an artifact.
static int itemColor(const Item* it) {
    if(it->isArtifact) return (g_flashPhase & 1) ? COLOR_GREEN : COLOR_YELLOW;
    // b239 (owner): the fallen glaive is a piece OF an artifact -- it flashes like one (and
    // draws as '*', set in builtinItems) so the quartet's grounded sister is never missed.
    if(cleanName(it->name) == "Fallen glaive") return (g_flashPhase & 1) ? COLOR_GREEN : COLOR_YELLOW;
    if(itemValue(*it) >= HIGH_VALUE_RRTY) return PINK_PAIR;
    return it->color;
}

// b320 (owner): Master Kohga's costume slips for a blink -- the bait item he lies under
// flashes red ONCE, quickly, the first time it enters the player's sight. Non-blocking:
// a timed color override that rides the normal repaint clock and expires on its own.
static long g_baitFlashUntil = 0;
static int g_baitFlashRow = -1, g_baitFlashCol = -1;
void flagBaitFlash(int row, int col) {
    g_baitFlashUntil = nowMs() + BAIT_FLASH_MS;
    g_baitFlashRow = row;
    g_baitFlashCol = col;
}

// b480 (owner round-36): the hidden jewel shards flash blue on the floor, "like the mimic flashing
// red" -- a brief per-cell color override. A small ring buffer, since several shards can flash on
// one player action (each rolls 1/HEART_SHARD_FLASH_DENOM). flagShardFlash arms a cell;
// shardCellFlashing is true while any armed entry at (r,c) is still lit.
#define SHARD_FLASH_SLOTS 24
static long g_shardFlashUntil[SHARD_FLASH_SLOTS] = {0};
static int g_shardFlashRow[SHARD_FLASH_SLOTS], g_shardFlashCol[SHARD_FLASH_SLOTS];
static int g_shardFlashNext = 0;
void flagShardFlash(int row, int col) {
    g_shardFlashUntil[g_shardFlashNext] = nowMs() + SHARD_FLASH_MS;
    g_shardFlashRow[g_shardFlashNext] = row;
    g_shardFlashCol[g_shardFlashNext] = col;
    g_shardFlashNext = (g_shardFlashNext + 1) % SHARD_FLASH_SLOTS;
}
// b685 (owner round-56 #12): what the two invisibilities do to the shard glint. The reaper's
// shroud SILENCES it -- a player melted out of the world does not get handed the hunt's one free
// tell while they are unfindable -- and the One Ring turns it GRAY: the wraith-world has no blue
// in it, so the shard still glints, one shade DEEPER than the gray everything else washes to.
// 0 = the ordinary bold blue, 1 = silenced, 2 = deep gray. Refreshed once per drawDungeon, before
// anything paints, because shardCellFlashing is read by the wash and the orbit as well as by the
// glint itself -- one answer for the whole frame or those three disagree.
#define SHARD_FLASH_NORMAL 0
#define SHARD_FLASH_SILENT 1
#define SHARD_FLASH_GRAY   2
static int g_shardFlashMode = SHARD_FLASH_NORMAL;
static void refreshShardFlashMode(const Dungeon& d) {
    g_shardFlashMode = SHARD_FLASH_NORMAL;
    if(!d.player) { return; }
    if(d.player->reaperTurns > 0)  { g_shardFlashMode = SHARD_FLASH_SILENT; return; }
    if(d.player->ringVeil)         { g_shardFlashMode = SHARD_FLASH_GRAY; }
}
static bool shardCellFlashing(int r, int c) {
    if(g_shardFlashMode == SHARD_FLASH_SILENT) { return false; } // b685: the shroud silences it
    long t = nowMs();
    for(int i = 0; i < SHARD_FLASH_SLOTS; i++)
        if(t < g_shardFlashUntil[i] && g_shardFlashRow[i] == r && g_shardFlashCol[i] == c)
            return true;
    return false;
}
// b597 (owner round-47 #5/#7): a full-screen colour wash -- the Ring's gray veil, and the WHITE
// wash shared by the reaper's shroud and the jar of sand's freeze -- recolours every visible cell
// via mvchgat AFTER the main draw pass. A jewel shard mid-flash (drawn bold-blue in that pass) is
// SKIPPED, so it keeps its blue and the hunt stays readable through any discolouration.
// b681 (owner round-56 #8: "raised shield is currently not visible when in reaper's shroud
// invisibility"). The b74 stance paints its guarded tiles CYAN -- and then the full-screen wash
// ran over the top of them and flattened the whole arc into the shroud's white. The one piece
// of combat information the player needs while standing their ground was the one the wash ate.
// Same exemption the jewel shards have had since b597: these cells keep their own colour through
// any wash -- the shroud's white, the Ring's gray, the jar's freeze.
static bool stanceGuardedCell(const Dungeon& d, int r, int c) {
    if(!d.player || !d.player->blocking) { return false; }
    if(!itemBlocks(d.player->equipment[OFFHAND_SLOT])) { return false; }
    if(d.map[r][c].hardness != 0) { return false; }
    if(max(abs(r - d.player->row), abs(c - d.player->col)) != 1) { return false; }
    return attackerInBlockArc(*d.player, r, c);
}
static void washScreen(const Dungeon& dungeon, bool fog, int colorPair) {
    for(int i = 0; i < ROWS; i++) {
        for(int j = 0; j <= MAX_USE_COL; j++) {
            if(shardCellFlashing(i, j)) { continue; }
            if(stanceGuardedCell(dungeon, i, j)) { continue; } // b681: the raised guard shows through
            bool lit = !fog || dungeon.player->visible[i][j].hardness == LIT_HARDNESS;
            mvchgat(i, j, 1, lit ? A_BOLD : A_DIM, colorPair, NULL);
        }
    }
}
static int itemColorAt(const Item* it, int r, int c) {
    if(nowMs() < g_baitFlashUntil && r == g_baitFlashRow && c == g_baitFlashCol) {
        return COLOR_RED;
    }
    return itemColor(it);
}

// b582 (owner round-45 #19): the first jewel shard the player pries loose reveals itself with a
// flourish. Its tile -- the player's own, where the shard lay hidden in the dust -- blinks bold
// blue exactly twice while "What's that?" hangs bold blue over the message line. This is a BLOCKING
// beat (napms, no getch), so the player can take no action -- cannot move -- until it settles.
void blinkShardReveal(const Dungeon& dungeon, int row, int col) {
    char glyph = (row == dungeon.player->row && col == dungeon.player->col)
                     ? '@' : dungeon.map[row][col].type;
    for(int b = 0; b < SHARD_REVEAL_BLINKS; b++) {
        for(int lit = 1; lit >= 0; lit--) {          // ON half, then OFF half
            drawDungeon(dungeon, 1);
            // b789 (owner round-75 #19: the line "collides with text before/after"): the paint
            // below is 12 characters over a row that still holds the ~70-character stench line
            // -- everything past column 12 showed through ("What's that?s; it bears a deeper
            // stench..."). Clear the feed rows first; the reveal owns the screen for its beat.
            move(MESSAGE_ROW, 0);
            clrtobot();
            attron(COLOR_PAIR(COLOR_BLUE) | A_BOLD);
            if(lit) { mvaddch(row, col, glyph); }    // the tile lights up on the ON beat
            mvprintw(MESSAGE_ROW, 0, "What's that?"); // bold blue throughout the reveal
            attroff(COLOR_PAIR(COLOR_BLUE) | A_BOLD);
            move(dungeon.player->row, dungeon.player->col); // park the cursor on the player
            refresh();
            napms(lit ? SHARD_REVEAL_ON_MS : SHARD_REVEAL_OFF_MS);
        }
    }
}

// True if the player has the Wicked Lasers(R) Torch artifact equipped: its light is so
// bright it burns through rock, revealing the actual terrain (and any creatures) within
// its huge radius -- unlike the goggles, which only show heat. See updateVisible().
static bool hasWickedTorch(const PC* pc) {
    for(int i = 0; i < EQUIP_SLOTS; i++)
        if(pc->equipment[i].type != NONE
           && cleanName(pc->equipment[i].name).find("Wicked Lasers") != std::string::npos)
            return true;
    return false;
}

// The always-on right sidebar: player state, combat totals, equipment, and inventory,
// so the player never needs the old c/e/i screens. Kept compact (2 stats per line,
// equipped-only slots) to fit the map's height. Drawn into cols SIDEBAR_COL..COLS-2.
// b706 (owner round-59 #3, the QoL pass -- "color scheming", "right sidebar clarity"). An
// item's CLASS is colour-coded the moment it lies on the floor (itemColor above: prize gear
// renders pink, an artifact flashes green/yellow) -- and then the sidebar painted every worn
// and carried name the same white. The one panel the player reads on every single turn was
// the one that said nothing about what they were holding, and the same steel mace changed
// colour when it went into the pack. (b714 pulled the three VALUE tiers back out of the
// sidebar and the feed -- see below. The floor's artifact FLASH has no sane sidebar form
// either: a list that strobes every frame is worse than a colour.)
// Returns -1 for "paint it normally".
// b712 (owner round-60 #3, "colors generally"): no longer static -- the MESSAGE FEED paints
// item events in the same colour, so an artifact you pick up reads the same in the line that
// says so, on the floor, and in the pack. One function, one meaning, three surfaces.
// b714 (owner round-61 #2: "remove rarity/item-tier colors from right sidebar and bottom feed,
// except for artifacts - make them gold"). The three-tier scheme is WITHDRAWN from the two
// text surfaces: a sidebar where nearly every row is coloured has no emphasis left to spend,
// and value is not the thing the player is scanning those rows for. The floor keeps its own
// colouring (itemColor, untouched -- that is where an unknown item is being appraised at a
// glance). What survives here is the ONE distinction worth a colour anywhere it is named:
// artifact or not, and it reads GOLD.
int itemClassPair(const Item& it) {
    return itemClassRank(it) == ITEM_CLASS_ARTIFACT ? COLOR_YELLOW : -1;
}

// One equipment row: the slot label stays neutral (it is furniture, and colouring it would
// make the class colour harder to spot, not easier), the item name carries the class colour.
static void sidebarSlotLine(int row, int x, const char* label, const char* name, int cpair) {
    mvprintw(row, x, "%-8s ", label);
    if(cpair >= 0) { attron(COLOR_PAIR(cpair) | A_BOLD); }
    printw("%s", name);
    if(cpair >= 0) { attroff(COLOR_PAIR(cpair) | A_BOLD); }
}

static void drawSidebar(const Dungeon& d) {
    const PC* pc = d.player;
    int x = SIDEBAR_COL, r = 1;
    // divider down the whole map height
    attron(COLOR_PAIR(COLOR_BLUE));
    for(int i = 1; i < ROWS - 1; i++) mvprintw(i, SIDEBAR_DIV_COL, "|");
    attroff(COLOR_PAIR(COLOR_BLUE));

    // combat totals (expected values so they don't flicker each frame). Melee and ranged
    // draw on DIFFERENT weapons (see calculateDamageToMonster): the melee total excludes
    // the bow, and the ranged base excludes the melee weapon/off-hand. Generic gear adds
    // to both; the player's fists base counts for melee only.
    // b321: The Soulsword's magic amplifier -- the same soulAmp the combat math applies, so
    // the readouts match what actually lands. Track WHICH stats a magic slot feeds (nonzero)
    // so those figures can be painted orange ("SOULSWORD'S MAGIC", value kept secret).
    bool soulOn = soulswordMagicActive(*pc);
    // b550 (owner round-44): Nell's CO POWER surge -- while it burns EVERY sidebar stat rides
    // x1.5, painted MAGENTA (pink) with a '!', and the CO meter gives way to a countdown banner.
    bool coOn = pc->coActive > 0;
    bool soulMel = false, soulRng = false, soulDef = false, soulAcc = false,
         soulEva = false, soulSpd = false, soulAny = false;
    int melee = pc->damage.avg(), rangedBase = 0, def = 0, acc = 0;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        if(pc->equipment[i].type == NONE) continue;
        if(i == BELT_SLOT) continue; // a belt-hung light contributes light alone (batch 55)
        bool magic = soulOn && soulMagicSlot(i);
        if(magic) soulAny = true;
        int dmg = soulAmp(*pc, i, pc->equipment[i].damage.avg());
        if(i != RANGED_SLOT && i != OFFHAND_SLOT) melee += dmg;  // melee ignores the bow, and the
                                                                 // off-hand's die is the stab's (b53)
        // a shot draws on the bow plus MAGICAL gear only (rings/amulets -- itemBoostsRanged),
        // the same rule calculateDamageToMonster applies, so the Ranged readout matches
        // what a shot actually deals.
        if(i == RANGED_SLOT || itemBoostsRanged(pc->equipment[i]))
            rangedBase += dmg;
        def   += soulAmp(*pc, i, pc->equipment[i].defense.avg());
        acc   += soulAmp(*pc, i, pc->equipment[i].accuracy.avg());
        if(magic) {
            if(dmg > 0) { soulMel = true; soulRng = true; }
            if(pc->equipment[i].defense.avg()  > 0) soulDef = true;
            if(pc->equipment[i].accuracy.avg() > 0) soulAcc = true;
            if(pc->equipment[i].evasion.avg()  > 0) soulEva = true;
            if(pc->equipment[i].speed.get_base() != 0
               || cleanName(pc->equipment[i].name) == "Ring of speed") soulSpd = true;
        }
    }
    int rangedMult = 100; // the loaded ammo's multiplier (b215: the artifact bow spends
    bool haveBow = pc->equipment[RANGED_SLOT].type != NONE; // ammo like any other now)
    if(haveBow) rangedMult = ammoMultiplier(pc->activeAmmo);

    // The Kappala's blood-rage boosts MELEE, RANGED, and SPEED per stacked kill; while it's active
    // the affected stats are shown BOOSTED and in red (Speed is boosted inside pc->speed itself, so
    // it displays red without recomputing here). The buff magnitudes are kept secret -- no explicit
    // "blood-rage" readout. Def / Acc / Eva are unaffected.
    bool kactive     = (pc->kappalaTurns > 0);
    int kstacks      = kactive ? pc->kappalaStacks : 0;
    int kmelee       = KAPPALA_MELEE_PCT * kstacks;
    int krng         = KAPPALA_RANGED_PCT * kstacks;
    // b578 (owner round-45 #8): a temp buff shows its number colored WITH a '!'. The Kappala's
    // blood-rage stacks its bang -- one '!' per stack (72!! after two, 110!!! after three); every
    // other temp buff (CO, momentum, harrier, Great Library) shows a single '!'. bangFor() picks
    // the run of '!' for whichever buff owns a given number (kappala when active, else a single '!').
    std::string kBang = std::string(kstacks > 0 ? kstacks : 1, '!');
    auto bangFor = [&](bool otherBuff) -> const char* {
        return kactive ? kBang.c_str() : (otherBuff ? "!" : "");
    };
    bool skirmishUp  = pc->skirmishStacks > 0 && playerHasEquipped(*pc, "Skirmisher's greaves");
    // Kirby's Tablecloth (batch 109): its static damage powers show in the readouts,
    // exactly as calculateDamageToMonster applies them (b327: capeAmp doubles while shiny).
    if(playerHasEquipped(*pc, "Kirby's Tablecloth")) {
        if(pc->capeBuff == CAPE_DMG)    melee += capeAmp(*pc, CAPE_DMG_BONUS);
        if(pc->capeBuff == CAPE_BRUTE)  melee += melee * capeAmp(*pc, CAPE_BRUTE_PCT) / 100;
        if(pc->capeBuff == CAPE_RNGDMG) rangedBase += capeAmp(*pc, CAPE_RNGDMG_BONUS);
    }
    int rangedShown  = (rangedBase * rangedMult / 100);
    rangedShown     += rangedShown * krng / 100;
    int meleeShown   = melee + melee * kmelee / 100;
    // The Sensei's Wraps (batch 201, owner: "active combo does not appear to update the
    // attack stat"): the LIVE combo shows in the melee total -- +cb% exactly as
    // applyPlayerAttackMods spends it -- painted BLUE. Batch 317 (owner: "attack speed
    // still increases with sensei's gloves stacks"): b279 deleted the atk-speed rider
    // but this sidebar kept SHOWING one (+1 Atk per 5 combo) -- the phantom is gone.
    int comboPct = (pc->comboHits > 0 && playerHasEquipped(*pc, "The Sensei's Wraps"))
                       ? min(pc->comboHits, COMBO_CAP_PCT) : 0;
    meleeShown  += meleeShown * comboPct / 100;
    // b423 (owner: "update stats for ring of coiled snake buff in color, like with other
    // temporary/special stat changes"): while the serpent is COILED the next strike's
    // +SERPENT_STRIKE_PCT% shows in the totals, painted GREEN -- blade and bow, exactly
    // as applyPlayerAttackMods will spend it.
    bool coiled = pc->serpentCoil && playerHasEquipped(*pc, "Ring of the coiled serpent");
    if(coiled) {
        meleeShown  += meleeShown  * SERPENT_STRIKE_PCT / 100;
        rangedShown += rangedShown * SERPENT_STRIKE_PCT / 100;
    }
    // b652 (owner round-53): the crimson war-cloak's WARLUST is a temporary stat buff like any
    // other now -- the count gets its own compact line ("Warlust x4") and the damage it is
    // paying is folded into the Dmg readout in RED with a '!', instead of a separate percentage
    // banner the player had to do arithmetic against.
    int warlust    = crimsonWarlustStacks(d);
    int warlustPct = crimsonWarlustPct(warlust);
    if(warlustPct > 0) {
        meleeShown  += meleeShown  * warlustPct / 100;
        rangedShown += rangedShown * warlustPct / 100;
    }
    // b764 (owner round-67 #2): the duelist's locket's badge is a bare "DUEL" now -- the two
    // figures it used to spell out ride the stats they actually move, in the locket's own cyan
    // with a '!', exactly as applyPlayerAttackMods and the evasion binder spend them.
    bool dueling = duelistDueling(d);
    if(dueling) { meleeShown += DUELIST_DUEL_DMG; }
    // b764 (owner round-67 #3): the bloodletter's ring pays +BLOODLETTER_DMG_PCT% on every melee
    // blow it can afford the toll for, and the Melee readout never knew (the same complaint b201
    // answered for the Sensei's combo). Shown RED -- the blood-price colour -- while the ring can
    // still charge for it; at 1 HP the toll cannot be paid, so the bonus honestly disappears.
    bool bloodOn = playerHasEquipped(*pc, "Bloodletter's ring") && pc->HP > 1;
    if(bloodOn) { meleeShown += max(1, meleeShown * BLOODLETTER_DMG_PCT / 100); }
    // Nell's CO POWER x1.5 (b550): damage is lifted in applyPlayerAttackMods; playerAccuracy and
    // the incoming-mitigation defense each apply it after summing gear. Mirror it here so the pink
    // Dmg/Def/Acc figures match combat (speed/evasion/crit already carry the surge via their funcs).
    if(coOn) {
        meleeShown  += meleeShown  * CO_POWER_PCT / 100;
        rangedShown += rangedShown * CO_POWER_PCT / 100;
        def += def * CO_POWER_PCT / 100;
        acc += acc * CO_POWER_PCT / 100;
    }
    // The Ring of the Great Library (batch 124): while the player INSPECTS a foe ('L'), the
    // sidebar shows the true STUDIED stats against that foe's class -- the class-card gains
    // added in, each changed stat drawn yellow. Zero (and no yellow) if the ring is off, no
    // foe is being inspected, or its class is uncatalogued.
    bool libWorn   = playerHasEquipped(*pc, "The Ring of the Great Library");
    int libStk     = (libWorn && d.inspectFoe) ? libStacksVs(*pc, *d.inspectFoe) : 0;
    // b755: the class card grants no stats at all any more, so there is nothing to add into the
    // readouts. The five libDmg/libAcc/libDef/libEva/libSpd terms are gone; `studying` survives
    // only to paint the header, and the card's real payoff is named there as a VERB.
    const int libDmg = 0, libAcc = 0, libDef = 0, libEva = 0, libSpd = 0;
    bool studying  = libStk > 0; // a card exists for this foe's class (the header names it)
    // b560 (owner round-45): the Roman breastplate's defense is DERIVED from your melee damage (b729: a third) -- mirror it
    // into the sidebar Def readout so the number matches what calculateDamageToPlayer mitigates.
    int romanDef   = playerHasEquipped(*pc, "Roman breastplate") ? expectedMeleeDamage(pc) / ROMAN_DEF_DIVISOR : 0;

    attron(COLOR_PAIR(COLOR_YELLOW)); mvprintw(r++, x, "== STATUS =="); attroff(COLOR_PAIR(COLOR_YELLOW));
    // Low-health alarm: for a moment after HP dips below the warning line, the HP readout
    // blinks red on the real-time pulse (the idle-input loop keeps frames coming while the
    // player stands still, so the blink completes even with no keys pressed).
    bool hpBlink = nowMs() < pc->lowHpFlashUntil && (g_flashPhase & 1);
    if(hpBlink) attron(COLOR_PAIR(COLOR_RED));
    mvprintw(r, x, "HP %d/%d", pc->HP, pc->maxHP);
    if(hpBlink) attroff(COLOR_PAIR(COLOR_RED));
    // b712 (owner round-60 #3, "colors generally"): gold reads in gold. It sits on the same
    // row as HP, which blinks red at the low line -- two numbers, two meanings, one row, and
    // until now the same white for both.
    printw("   ");
    attron(COLOR_PAIR(COLOR_YELLOW));
    printw("Gold %d", pc->gold);
    attroff(COLOR_PAIR(COLOR_YELLOW));
    r++;
    // Three-way speed (batch 57): Mv drives steps, Atk swings and 's' verbs, Rng shots.
    // Sonic's Blue High-Tops (batch 63, owner spec): the numbers are the artifact's secret --
    // one gold line, no figures, and no speed row to watch twitch as the pin follows view.
    if(playerHasEquipped(*pc, "Sonic's Blue High-Tops")) {
        mvprintw(r, x, "Depth %d  ", pc->depth);
        attron(COLOR_PAIR(COLOR_YELLOW));
        printw("Speed: SONIC");
        attroff(COLOR_PAIR(COLOR_YELLOW));
        // b750: the momentum ramp needs to be VISIBLE while it builds, or a mechanic the player is
        // meant to steer is invisible -- but b63's rule that the boots' numbers are the artifact's
        // secret still holds, and b734 forbids printing the figure anyway. So the run shows as a
        // run of '!' in the temp-buff blue: more bangs, more speed, no number to compute against.
        if(pc->sonicStacks > 0) {
            std::string bangs(pc->sonicStacks > 10 ? 10 : pc->sonicStacks, '!');
            attron(COLOR_PAIR(COLOR_BLUE));
            printw(" RUNNING%s", bangs.c_str());
            attroff(COLOR_PAIR(COLOR_BLUE));
        }
        r++;
    } else {
        // b548 (owner round-44): "make it clear Mv/Atk/Rng is SPEED." A "Speed" umbrella labels
        // the three paces (Move / Attack-swing / Ranged-shot); the owner granted ~12 extra sidebar
        // columns to the right for the fuller labels.
        // b794 (owner round-76): the harrier's SPOOL -- two consecutive steps quicken the DRAW,
        // so the flex moved off the Move readout onto the Rng one (blue+'!', the temp-buff
        // convention). recomputePlayerSpeed already folds the bonus into rangedSpeed itself.
        bool harrierUp = pc->harrierTurns >= HARRIER_SPOOL_STEPS
                         && cleanName(pc->equipment[RANGED_SLOT].name) == "Harrier's recurve";
        // b753 (owner round-65): "make the circling speed buff appear in the right sidebar with the
        // text STRAFE and the appropriate increase in movement speed shown with color and a '!'".
        // b363 made the gloves' shadow footwork deliberately secret -- the owner has now asked for
        // it out loud, so the Move number shows the CIRCLING pace (x1.5, the same 2/3 step cost the
        // re-enqueue actually charges) rather than the standing one. Showing the figure is asked-for
        // here, so it is one of b734's named exceptions.
        bool strafeUp = pc->strafing > 0 && playerHasEquipped(*pc, "Mike Tyson's Gloves");
        int mvShown = strafeUp ? pc->speed * 3 / 2 : pc->speed;
        mvprintw(r, x, "Depth %d  Speed Mv ", pc->depth);
        if(coOn) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(kactive) attron(COLOR_PAIR(COLOR_RED)); else if(strafeUp) attron(COLOR_PAIR(COLOR_BLUE)); else if(soulSpd) attron(COLOR_PAIR(ORANGE_PAIR));
        printw("%d%s", mvShown, coOn ? "!" : bangFor(strafeUp)); // b578 (#8): '!' per buff, Kappala stacks it
        if(coOn) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(kactive) attroff(COLOR_PAIR(COLOR_RED)); else if(strafeUp) attroff(COLOR_PAIR(COLOR_BLUE)); else if(soulSpd) attroff(COLOR_PAIR(ORANGE_PAIR));
        if(strafeUp) { // ...and NAME it, so the number's jump is legible as footwork
            attron(COLOR_PAIR(COLOR_BLUE));
            printw(" STRAFE!");
            attroff(COLOR_PAIR(COLOR_BLUE));
        }
        printw(" Atk ");
        if(coOn) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attron(COLOR_PAIR(COLOR_YELLOW)); else if(kactive) attron(COLOR_PAIR(COLOR_RED));
        else if(skirmishUp) attron(COLOR_PAIR(COLOR_BLUE)); else if(soulSpd) attron(COLOR_PAIR(ORANGE_PAIR));
        printw("%d%s", pc->attackSpeed + libSpd, coOn ? "!" : bangFor(studying || skirmishUp));
        if(coOn) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attroff(COLOR_PAIR(COLOR_YELLOW)); else if(kactive) attroff(COLOR_PAIR(COLOR_RED));
        else if(skirmishUp) attroff(COLOR_PAIR(COLOR_BLUE)); else if(soulSpd) attroff(COLOR_PAIR(ORANGE_PAIR));
        printw(" Rng ");
        // b265: a preloaded crossbow bolt looses at half the draw -- show the effective
        // (doubled) ranged speed in CYAN so the racked shot is visible before it's spent.
        // b568 (#38): the racked-bolt readout covers BOTH preload bows (pixilated + heavy crossbow).
        bool preloaded = pc->crossbowPreloaded
                         && (cleanName(pc->equipment[RANGED_SLOT].name) == "Pixilated Crossbow"
                             || cleanName(pc->equipment[RANGED_SLOT].name) == "Heavy crossbow");
        // b794: the harrier's SPOOL flexes the Rng number (blue+'!') -- rangedSpeed already
        // carries the bonus, so the figure needs no math here, just the buff paint.
        int rngBase = pc->rangedSpeed + libSpd;
        int rngShown = preloaded ? rngBase * 100 / PIXI_PRELOAD_TIME_PCT : rngBase;
        bool rngBoosted = preloaded;
        if(coOn) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(rngBoosted) attron(COLOR_PAIR(COLOR_CYAN));
        else if(studying) attron(COLOR_PAIR(COLOR_YELLOW)); else if(kactive) attron(COLOR_PAIR(COLOR_RED)); else if(harrierUp || skirmishUp) attron(COLOR_PAIR(COLOR_BLUE));
        printw("%d%s", rngShown, coOn ? "!" : bangFor(rngBoosted || studying || harrierUp || skirmishUp));
        if(coOn) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(rngBoosted) attroff(COLOR_PAIR(COLOR_CYAN));
        else if(studying) attroff(COLOR_PAIR(COLOR_YELLOW)); else if(kactive) attroff(COLOR_PAIR(COLOR_RED)); else if(harrierUp || skirmishUp) attroff(COLOR_PAIR(COLOR_BLUE));
        r++;
    }
    if(pc->flying > 0) { // Cloak of Levitation flight: show the remaining airborne actions
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "AIRBORNE  %d flight left", pc->flying);
        attroff(COLOR_PAIR(COLOR_CYAN));
        // b724 (owner round-63 #1): and NAME what is under you. The reversed '@' says
        // "something is down there"; this says what, so the player can decide whether '5' is
        // worth a flight point without landing to find out.
        const Monster* under = bodyBeneathFlier(d);
        if(under) {
            attron(COLOR_PAIR(COLOR_RED) | A_BOLD);
            mvprintw(r++, x, "  BELOW: %.23s", cleanName(under->name).c_str()); // 23 = the panel's name width
            attroff(COLOR_PAIR(COLOR_RED) | A_BOLD);
        }
    } else if(playerHasEquipped(*pc, "The Cloak of Levitation")) {
        // b323: the grounded cloak's state -- the collapse lockout in red, a refilling
        // wind in cyan; a full meter needs no line (the cloak simply stands ready).
        if(pc->cloakCooldown > 0) {
            attron(COLOR_PAIR(COLOR_RED));
            mvprintw(r++, x, "CLOAK SPENT %d", pc->cloakCooldown);
            attroff(COLOR_PAIR(COLOR_RED));
        } else if(pc->flightMeter < LEVITATION_RANGE) {
            attron(COLOR_PAIR(COLOR_CYAN));
            mvprintw(r++, x, "FLIGHT %d/%d", pc->flightMeter, LEVITATION_RANGE);
            attroff(COLOR_PAIR(COLOR_CYAN));
        }
    }
    if(pc->ringVeil) { // b324: the wraith-veil is up -- gray line for a gray world
        attron(COLOR_PAIR(GRAY_PAIR) | A_BOLD);
        mvprintw(r++, x, "VEILED -- the Ring drinks %d/turn", ONE_RING_VEIL_DRAIN);
        attroff(COLOR_PAIR(GRAY_PAIR) | A_BOLD);
    }
    if(pc->poisonTurns > 0) { // venom: quiet per-turn drain, loud sidebar signal (a NERF: green + '!')
        attron(COLOR_PAIR(COLOR_GREEN));
        mvprintw(r++, x, "POISONED %d! -- eat to cure", pc->poisonTurns);
        attroff(COLOR_PAIR(COLOR_GREEN));
    }
    // b578 (owner round-45 #8): the rust wight's / corrosive bite is a DEF nerf -- GREEN with '!'
    // (the nerf convention), and no longer wrongly nested inside the POISONED block (it used to
    // only show while ALSO poisoned).
    if (pc->armorShred > 0)
    {
        attron(COLOR_PAIR(COLOR_GREEN));
        mvprintw(r++, x, "ARMOR RENT -%d!", pc->armorShred);
        attroff(COLOR_PAIR(COLOR_GREEN));
    }
    if(pc->smokeTurns > 0) {
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "CONCEALED %d (smoke)", pc->smokeTurns);
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    if(pc->reaperTurns > 0) { // b564 (#27): the reaper's shroud's invisibility window
        attron(COLOR_PAIR(COLOR_MAGENTA) | A_BOLD);
        mvprintw(r++, x, "UNSEEN %d (shroud)", pc->reaperTurns);
        attroff(COLOR_PAIR(COLOR_MAGENTA) | A_BOLD);
    }
    if(pc->hasteTurns > 0) {
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "HASTE %d", pc->hasteTurns);
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    if(pc->stoneTurns > 0) { // b210: the stoneskin draught's window
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "STONESKIN %d", pc->stoneTurns);
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    if(pc->quickTurns > 0) { // b210: the quicksilver philter's window
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "QUICKSILVER %d", pc->quickTurns);
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    // (b422: the REAPING tag is retired with the kill-wind -- the shroud's scythe
    //  follow-through announces itself per proc instead; owner round-32 asked what
    //  a bare "REAPING n" even meant.)
    if(pc->potBuffTurns > 0) { // the hotpot's special meal (batch 107/146: tiered, multi-stat)
        static const char* potKinds[4] = { "STR", "TGH", "SWF", "FCS" };
        char stats[24]; stats[0] = '\0';
        for(int b = 0; b < 4; b++)
            if(pc->potBuffKind & (1 << b))
                snprintf(stats + strlen(stats), sizeof(stats) - strlen(stats), "%s%s",
                         stats[0] ? "+" : "", potKinds[b]);
        const char* tag = pc->potBuffPct >= HOTPOT_RATA_PCT ? "RATATOUILLE"
                        : pc->potBuffPct >= HOTPOT_CRITIC_PCT ? "CRITIC'S" : "CHEF'S";
        attron(COLOR_PAIR(ORANGE_PAIR));
        mvprintw(r++, x, "%s %s %d", tag, stats, pc->potBuffTurns);
        attroff(COLOR_PAIR(ORANGE_PAIR));
    }
    if(pc->glaiveOut) { // the quartet's fourth lies afield (batch 107)
        attron(COLOR_PAIR(COLOR_RED));
        mvprintw(r++, x, "GLAIVE AFIELD");
        attroff(COLOR_PAIR(COLOR_RED));
    }
    if(pikaBallEquipped(*pc)) { // the partner's health (batch 107/125)
        attron(COLOR_PAIR(pc->pikaHP > 0 ? COLOR_YELLOW : COLOR_RED));
        if(pc->pikaHP > 0) {
            if(pc->pikaChug) { // b744 (#22): the glow reads on his line too, in his own gold
                attron(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
                mvprintw(r++, x, "PIKACHU %d/%d *", pc->pikaHP, pikaMaxHP(*pc));
                attroff(COLOR_PAIR(COLOR_YELLOW) | A_BOLD);
            } else {
                mvprintw(r++, x, "PIKACHU %d/%d", pc->pikaHP, pikaMaxHP(*pc));
            }
        }
        else               mvprintw(r++, x, "PIKACHU FAINTED");
        attroff(COLOR_PAIR(pc->pikaHP > 0 ? COLOR_YELLOW : COLOR_RED));
    }
    if(pc->pcBurnTurns > 0) { // batch 116: the Buldak's 2x spice
        attron(COLOR_PAIR(COLOR_RED));
        mvprintw(r++, x, "ON FIRE %d (-%d/turn)", pc->pcBurnTurns, BULDAK_FIRE_TICK);
        attroff(COLOR_PAIR(COLOR_RED));
    }
    if(pc->scaldLocked) {
        attron(COLOR_PAIR(COLOR_RED));
        mvprintw(r++, x, "SCALDED (armor locked)");
        attroff(COLOR_PAIR(COLOR_RED));
    }
    if(pc->serpentCoil && playerHasEquipped(*pc, "Ring of the coiled serpent")) {
        // b336: the ring is wound -- the next blow strikes from the stillness.
        attron(COLOR_PAIR(COLOR_GREEN));
        mvprintw(r++, x, "COILED (+%d%% next strike)", SERPENT_STRIKE_PCT);
        attroff(COLOR_PAIR(COLOR_GREEN));
    }
    if(dueling) {
        // b336: the locket reads a one-on-one -- the line drops when a second closes in.
        // b764 (owner round-67 #2): "the right sidebar appearance should just be 'DUEL'" -- both
        // figures moved up into the Melee and Eva readouts (cyan, with a '!'), where every other
        // temporary buff has shown itself since b578. Same shape as b652's Warlust line.
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "DUEL");
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    if(pc->stoodGround && playerHasEquipped(*pc, "Armor with Drake's likeness")) {
        // b379 (owner): the plate's brace was invisible -- give it the coiled ring's light.
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "BRACED: THE LINE (+%d DEF)", BASTION_BRACE_DEF); // b631: the pin is the point
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    if(pc->mistHaze > 0 && playerHasEquipped(*pc, "Mistwalker's mantle")) {
        // b764 (owner round-67 #19): the mantle had no readout at all, so the one thing the
        // player must know -- that the haze is ARMED and the next blow will pass through -- was
        // invisible until it fired. Cyan, the standing-buff colour, and it reads off the very
        // same counter TurnHandler checks, so the line and the dodge can never disagree.
        // b777: that counter is PC::mistHaze now -- armed by breaking contact, not by standing.
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "HAZED (next blow finds nobody)");
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    if(pc->stillTurns > 1 && playerHasEquipped(*pc, "Boots of the unmoved")) {
        attron(COLOR_PAIR(COLOR_CYAN)); // b573 (#25): planted -- the aim sharpens while you hold ground
        mvprintw(r++, x, "PLANTED (+%d acc)", BOOTS_UNMOVED_ACC);
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    if(butcherCleaverLive(d)) {
        // b792 (owner round-76): the butcher rider had NO tell anywhere -- it fired on netted/
        // stunned/bleeding foes and nothing on screen ever said so. Lit exactly when the next
        // melee blow will carry the rider (same predicate, same reach as the trigger).
        attron(COLOR_PAIR(COLOR_RED));
        mvprintw(r++, x, "CLEAVER (a hindered foe is in reach)");
        attroff(COLOR_PAIR(COLOR_RED));
    }
    // b652 (owner round-53): "the right sidebar appearance should just be 'Warlust x__'" -- the
    // percentage lives in the red Dmg figure above, where every other temporary buff shows itself.
    if(warlustPct > 0) {
        attron(COLOR_PAIR(COLOR_RED));
        mvprintw(r++, x, "Warlust x%d", warlust);
        attroff(COLOR_PAIR(COLOR_RED));
    }
    if(playerHasSpelunkerTrio(*pc)) { // b565 (#11): the trio's set bonus, lit while all three worn
        attron(COLOR_PAIR(COLOR_YELLOW));
        mvprintw(r++, x, "SPELUNKER'S TRIO (+%d%% gold)", SPELUNKER_INCOME_PCT);
        attroff(COLOR_PAIR(COLOR_YELLOW));
    }
    if(playerHasEquipped(*pc, "Dragonscale aegis") && playerHasEquipped(*pc, "Scalemail cuirass")) {
        attron(COLOR_PAIR(COLOR_GREEN)); // b565 (#12): the scale-set synergy, lit while both worn
        mvprintw(r++, x, "DRAGONSCALE SET");
        attroff(COLOR_PAIR(COLOR_GREEN));
    }
    // b521 (owner round-41): the chime's sidebar readout is GONE -- the on-map '?' blip
    // (drawn only while no foe is in the player's own sight, out to CHIME_MARKER_MAX_RANGE)
    // is the whole warning now; a bearing/range line beside it was redundant clutter.
    // b570 (owner round-45 #6): the harrier's DANCE row is retired -- its recurve boosts MOVE
    // speed after a shot now, shown on the Move readout (blue-with-'!'), not a standalone tag.
    if(playerHasEquipped(*pc, "Skirmisher's greaves") && pc->skirmishStacks > 0) {
        // b577 (owner round-45 #7): the greaves' MOMENTUM -- one stack per step in a fight (its
        // atk-speed rides Atk/Rng, its damage rides Melee, both shown blue+'!'). This names the count.
        attron(COLOR_PAIR(COLOR_BLUE));
        mvprintw(r++, x, "MOMENTUM x%d! (+%d spd +%d dmg)",
                 pc->skirmishStacks, pc->skirmishStacks, SKIRMISH_DMG_PER * pc->skirmishStacks);
        attroff(COLOR_PAIR(COLOR_BLUE));
    }
    if(playerHasEquipped(*pc, "Coconut halves")) {
        // b578 (owner round-45 #8): the coconut halves' CHARGE is a temp buff -- blue with '!',
        // lit once the gallop is up (the next landed blow carries the momentum).
        // b809 (owner round-79 #1: "coconut halves ... make the map glitch a lot on redraws when
        // the player moves in different directions"): this row is drawn WHENEVER THE GLOVES ARE
        // WORN, not only while the gallop is up. Every buff row above the EQUIPMENT block sets the
        // height of the sidebar beneath it, and the charge is the one that toggles on ORDINARY
        // WALKING -- up on the second straight step, gone the moment you turn -- so the whole
        // block from Dmg down to the pack jumped a row every couple of paces. A row that appears
        // and vanishes twice a second is a flicker, not a readout. Two states, one fixed row.
        bool up = pc->chargeSteps >= CHARGE_MIN_STEPS;
        if(up) { attron(COLOR_PAIR(COLOR_BLUE)); }
        mvprintw(r++, x, up ? "CHARGE! (next blow lands hard)" : "(gallop: hold a straight line)");
        if(up) { attroff(COLOR_PAIR(COLOR_BLUE)); }
    }
    if(pc->pikaBuffTurns > 0) { // b580 (#30): Pikachu's chef's-special surge
        attron(COLOR_PAIR(COLOR_YELLOW));
        mvprintw(r++, x, "PIKA SURGE %d! (+%d%% zap)", pc->pikaBuffTurns, PIKA_HOTPOT_DMG_PCT);
        attroff(COLOR_PAIR(COLOR_YELLOW));
    }
    if(pc->overwatchArmed) {
        // b382: the set bolt's watched bearing (compass text local -- Render doesn't
        // see the turn engine's dirLabel).
        const char* ns = pc->overwatchDr < 0 ? "N" : pc->overwatchDr > 0 ? "S" : "";
        const char* ew = pc->overwatchDc < 0 ? "W" : pc->overwatchDc > 0 ? "E" : "";
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "OVERWATCH %s%s (bolt set)", ns, ew);
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    if(pc->goldWarp > 0) { // b261: the doppelganger's gilding -- the map is lying
        attron(COLOR_PAIR(COLOR_YELLOW));
        mvprintw(r++, x, "GOLD-WARPED %d", pc->goldWarp);
        attroff(COLOR_PAIR(COLOR_YELLOW));
    }
    if(pc->wukongTurns > 0) { // b365: the chainmail's furnace window is up
        attron(COLOR_PAIR(COLOR_YELLOW));
        mvprintw(r++, x, "WUKONG'S BLESSING %d", pc->wukongTurns);
        attroff(COLOR_PAIR(COLOR_YELLOW));
    } else if(pc->wukongCooldown > 0 && playerHasEquipped(*pc, "Gold-Laced Chainmail")) {
        mvprintw(r++, x, "FURNACE COOLING %d", pc->wukongCooldown);
    }
    if(playerHasEquipped(*pc, "Shield-bubble armor")) { // batch 109: the pool, or the stars
        if(pc->bubbleDown > 0) {
            attron(COLOR_PAIR(COLOR_RED));
            mvprintw(r++, x, "BUBBLE POPPED %d", pc->bubbleDown);
            attroff(COLOR_PAIR(COLOR_RED));
        } else if(pc->bubbleUp) { // batch 111: raised ('a' toggles) -- absorbing, not regrowing
            // b752: the parry window has to be VISIBLE or the timing verb is a guessing game --
            // "PARRY!" for the one action after a caught blow, in the temp-buff blue, and LOCK in
            // red because that same beat may instead have taken every option away.
            bool parryOpen = pc->bubbleStruck && pc->bubbleParryDmg > 0 && pc->bubbleLock <= 0;
            attron(COLOR_PAIR(pc->bubbleLock > 0 ? COLOR_RED : COLOR_CYAN));
            mvprintw(r++, x, "BUBBLE UP %d/%d%s", pc->bubbleHP, SHIELD_BUBBLE_MAX,
                     pc->bubbleLock > 0 ? " LOCKED" : (parryOpen ? " PARRY!" : ""));
            attroff(COLOR_PAIR(pc->bubbleLock > 0 ? COLOR_RED : COLOR_CYAN));
        } else {
            mvprintw(r++, x, "BUBBLE %d/%d ('a')", pc->bubbleHP, SHIELD_BUBBLE_MAX);
        }
    }
    if(pc->capeBuff != CAPE_NONE && playerHasEquipped(*pc, "Kirby's Tablecloth")) {
        static const char* capeNames[] = { "", "VENOM EDGE", "DASH", "RUSTING TOUCH",
            "BRUTE SWING", "KILLER'S EYE", "FLICKER-STEP", "STONE HIDE", "RUSH",
            "DIE-HARD ARMS", "ALPACA PUNCH", "POROUS SPEED", "COMPILED SHOTS",
            "FLAME OF UDUN", "DEATHLESS GRACE", "RAZOR REFLEX", "CARRION EYE",
            "STRANGLER'S GRIP" }; // b352: the newer species' powers
        attron(COLOR_PAIR(COLOR_MAGENTA));
        // b353 (owner): a cape that drank the chug juice announces the upgrade by name
        mvprintw(r++, x, "CAPE: %s%s", pc->clothShiny ? "SUPER " : "",
                 capeNames[clamp(pc->capeBuff, 0, CAPE_LAST)]);
        attroff(COLOR_PAIR(COLOR_MAGENTA));
    }
    if(playerHasEquipped(*pc, "Kirby's Tablecloth") && clothHoldsBowl(*pc)) {
        // b354 (owner: "a special phrase"): the cloth holds the pot that holds the meals --
        // a container squared. Servings are the pot's, read straight off the PC.
        attron(COLOR_PAIR(COLOR_MAGENTA));
        mvprintw(r++, x, "TABLECLOTH^2: %d simmering ('a')", pc->potServings);
        attroff(COLOR_PAIR(COLOR_MAGENTA));
    } else if(pc->clothFoodCt > 0 && playerHasEquipped(*pc, "Kirby's Tablecloth")) { // batch 131 food bank
        attron(COLOR_PAIR(COLOR_MAGENTA));
        mvprintw(r++, x, "TABLECLOTH: %d food ('a')", pc->clothFoodCt);
        attroff(COLOR_PAIR(COLOR_MAGENTA));
    }
    if(soulOn && soulAny) { // b321: the blade's ether is amplifying worn magic -- named, never
        attron(COLOR_PAIR(ORANGE_PAIR));                    // numbered (the owner's spec)
        mvprintw(r++, x, "SOULSWORD'S MAGIC");
        attroff(COLOR_PAIR(ORANGE_PAIR));
    }
    if(pc->comboHits > 0 && playerHasEquipped(*pc, "The Sensei's Wraps")) { // batch 109
        // b317 (owner: "turn increased crit chance blue"): BLUE, matching the combo-boosted
        // melee figure below -- one color for everything the FLOW is feeding.
        attron(COLOR_PAIR(COLOR_BLUE));
        mvprintw(r++, x, "COMBO x%d (+%d%% dmg, +%d%% crit)", pc->comboHits,
                 min(pc->comboHits, COMBO_CAP_PCT), min(pc->comboHits, COMBO_CAP_PCT) / 2);
        attroff(COLOR_PAIR(COLOR_BLUE));
    }
    if(playerHasEquipped(*pc, "Nell's CO Charm")) { // batch 109: the ten-point CO meter
        if(coOn) {
            // b550 (owner round-44): while the surge burns the charging bar gives way to a pink
            // banner + countdown; the stats above and below already ride x1.5 in the same magenta.
            attron(COLOR_PAIR(COLOR_MAGENTA));
            mvprintw(r++, x, "CO POWER ACTIVE! (%d turn%s left)", pc->coActive, pc->coActive == 1 ? "" : "s");
            attroff(COLOR_PAIR(COLOR_MAGENTA));
        } else {
            // 4 green, 3 yellow, 3 red (owner spec); a FULL bar blinks like a floor artifact,
            // riding the same real-time pulse the artifact glyphs do.
            bool full = pc->coPoints >= CO_POINTS_MAX;
            bool blinkOff = full && (g_flashPhase & 1);
            mvprintw(r, x, "CO ");
            for(int i = 0; i < CO_POINTS_MAX; i++) {
                int pair = i < 4 ? COLOR_GREEN : (i < 7 ? COLOR_YELLOW : COLOR_RED);
                attron(COLOR_PAIR(pair));
                addch(blinkOff ? ' ' : (i < pc->coPoints ? '#' : '.'));
                attroff(COLOR_PAIR(pair));
            }
            if(full) { attron(COLOR_PAIR(COLOR_YELLOW)); printw(" READY!"); attroff(COLOR_PAIR(COLOR_YELLOW)); }
            // b556 (owner round-45): the "+33% crit" tag removed -- the PINK coloring over the Crit%
            // line already reads the charm's crit bonus plainly, so the meter no longer restates it.
            r++;
        }
    }
    if(pc->slowedTurns > 0) { // the kangaroo's haymaker: half pace until it wears off
        attron(COLOR_PAIR(COLOR_RED));
        mvprintw(r++, x, "SLOWED %d", pc->slowedTurns);
        attroff(COLOR_PAIR(COLOR_RED));
    }
    if(pc->frozenHeartTurns > 0) { // b558: the jar of sand stopped the whole floor
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "FROZEN HEART: %d turn%s", pc->frozenHeartTurns,
                 pc->frozenHeartTurns == 1 ? "" : "s");
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    // b390: the SPRINT sidebar tag removed with the mechanic.
    if(pc->jewelShards > 0) { // Heart-of-the-Ocean fragments ride outside the 10-slot pack
        attron(COLOR_PAIR(COLOR_CYAN));
        mvprintw(r++, x, "jewel shards x%d", pc->jewelShards);
        attroff(COLOR_PAIR(COLOR_CYAN));
    }
    // Straggler sense: how many foes remain on this floor (hunting the last wanderers was
    // most of the deep-floor slog); once only a few are left, point toward the nearest.
    if(pc->depth >= 1 && d.numMons > 0 && !d.levelCleared[pc->depth]) {
        int alive = 0, best = 1 << 20;
        const Monster* nearest = NULL;
        for(int i = 0; i < d.numMons; i++) {
            if(d.monsters[i].dead) continue;
            if(d.monsters[i].friendly) continue; // the partner is no foe (batch 107)
            alive++;
            if(d.monsters[i].disguised) continue; // counts as a foe, but the compass won't out it
            int dist = max(abs(d.monsters[i].row - pc->row), abs(d.monsters[i].col - pc->col));
            if(dist < best) { best = dist; nearest = &d.monsters[i]; }
        }
        if(alive > 0 && alive <= FOES_SENSE_COUNT && nearest) {
            const char* ns = nearest->row < pc->row ? "N" : nearest->row > pc->row ? "S" : "";
            const char* ew = nearest->col < pc->col ? "W" : nearest->col > pc->col ? "E" : "";
            mvprintw(r++, x, "Foes left: %d (nearest %s%s)", alive, ns, ew);
        } else if(alive > 0) {
            mvprintw(r++, x, "Foes left: %d", alive);
        }
    }
    // Batch 298 (owner): a cleared layer says so, in green -- every foe down, safe to loot
    // and take the stairs at leisure. (Mutually exclusive with the straggler compass above.)
    if(pc->depth >= 1 && d.levelCleared[pc->depth]) {
        attron(COLOR_PAIR(COLOR_GREEN));
        mvprintw(r++, x, "LAYER CLEARED");
        attroff(COLOR_PAIR(COLOR_GREEN));
    }
    // Great Library (batch 124): a standing prompt above the stats while the ring is worn --
    // and, while inspecting a foe, a yellow header naming whose studied stats these are.
    if(libWorn) {
        attron(COLOR_PAIR(COLOR_YELLOW));
        // b755: a FULL card is a verb, so say which verb -- a capability the player has to know
        // they have, unlike the old silent +25s. One short phrase per class; no figures (b734).
        if(studying && libStk >= LIB_STACK_CAP) {
            static const char* verbFor[LIB_CLASS_COUNT] = {
                "the next one over dies too", // VERMIN
                "you find the joint",         // TANK
                "you read the lunge",         // ASSASSIN
                "you feel it through stone",  // STALKER
                "your blows make it solid",   // SPECTER
                "you catch its arrows",       // SHARPSHOOTER
                "its own trick rebounds"      // HAZARD
            };
            int mc = monsterClassOf(*d.inspectFoe);
            mvprintw(r++, x, "CARD FULL: %s", (mc >= 0 && mc < LIB_CLASS_COUNT) ? verbFor[mc] : "read cover to cover");
        }
        else if(studying)
            mvprintw(r++, x, "STUDIED vs %.20s:", cleanName(d.inspectFoe->name).c_str());
        else if(d.inspectFoe)
            mvprintw(r++, x, "(this foe's class is unstudied)");
        else {
            mvprintw(r++, x, "Inspect ('L') a foe to see your");
            mvprintw(r++, x, "true studied stats against it.");
        }
        attroff(COLOR_PAIR(COLOR_YELLOW));
    }
    // b321: a stat the Soulsword's ether amplifies draws ORANGE -- but every TEMPORARY color
    // buff outranks it (studied yellow, Kappala red, combo blue), per the owner's spec.
    // b548 (owner round-44): a "Dmg" umbrella so Melee/Ranged read plainly as DAMAGE totals.
    mvprintw(r, x, "Dmg  Melee ");
    // b764 (#2/#3): the locket's cyan and the bloodletter's red join the melee readout's
    // source-colour ladder, below the temporary surges and above the Soulsword's orange.
    if(coOn) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attron(COLOR_PAIR(COLOR_YELLOW)); else if(kmelee || warlustPct || bloodOn) attron(COLOR_PAIR(COLOR_RED));
    else if(comboPct || skirmishUp) attron(COLOR_PAIR(COLOR_BLUE)); else if(coiled) attron(COLOR_PAIR(COLOR_GREEN));
    else if(dueling) attron(COLOR_PAIR(COLOR_CYAN));
    else if(soulMel) attron(COLOR_PAIR(ORANGE_PAIR));
    printw("%d%s", meleeShown + libDmg, coOn ? "!" : bangFor(studying || comboPct || coiled || skirmishUp || warlustPct || dueling || bloodOn)); // b578 (#8), b652, b764
    if(coOn) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attroff(COLOR_PAIR(COLOR_YELLOW)); else if(kmelee || warlustPct || bloodOn) attroff(COLOR_PAIR(COLOR_RED));
    else if(comboPct || skirmishUp) attroff(COLOR_PAIR(COLOR_BLUE)); else if(coiled) attroff(COLOR_PAIR(COLOR_GREEN));
    else if(dueling) attroff(COLOR_PAIR(COLOR_CYAN));
    else if(soulMel) attroff(COLOR_PAIR(ORANGE_PAIR));
    if(haveBow) {
        printw("   Ranged ");
        if(coOn) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attron(COLOR_PAIR(COLOR_YELLOW)); else if(krng || warlustPct) attron(COLOR_PAIR(COLOR_RED));
        else if(coiled) attron(COLOR_PAIR(COLOR_GREEN)); else if(soulRng) attron(COLOR_PAIR(ORANGE_PAIR));
        printw("%d%s", rangedShown + libDmg, coOn ? "!" : bangFor(studying || coiled || warlustPct)); // b578 (#8), b652
        if(coOn) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attroff(COLOR_PAIR(COLOR_YELLOW)); else if(krng || warlustPct) attroff(COLOR_PAIR(COLOR_RED));
        else if(coiled) attroff(COLOR_PAIR(COLOR_GREEN)); else if(soulRng) attroff(COLOR_PAIR(ORANGE_PAIR));
        // b793 (owner round-76): the bow's reach, beside the number it feeds -- the same cap
        // the target picker enforces (bowRangeOf). The Quartet's "infinite" prints as a dash.
        int bowR = bowRangeOf(pc->equipment[RANGED_SLOT]);
        if(bowR >= 1000) printw(" rng:all");
        else             printw(" rng:%d", bowR);
    }
    else        printw("   Ranged --");
    r++;
    // Acc's payoff is visible right next to it: the crit chance it buys (batch 46).
    // (Single-space separators: the sidebar is 33 cols wide and four stats must fit.)
    // Each stat the Great Library sharpens against the inspected foe draws yellow (batch 124).
    mvprintw(r, x, "Def ");
    if(coOn) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attron(COLOR_PAIR(COLOR_YELLOW)); else if(soulDef) attron(COLOR_PAIR(ORANGE_PAIR));
    printw("+%d%s", def + libDef + romanDef, coOn ? "!" : "");
    if(coOn) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attroff(COLOR_PAIR(COLOR_YELLOW)); else if(soulDef) attroff(COLOR_PAIR(ORANGE_PAIR));
    printw(" Acc ");
    if(coOn) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attron(COLOR_PAIR(COLOR_YELLOW)); else if(soulAcc) attron(COLOR_PAIR(ORANGE_PAIR));
    printw("+%d%s", acc + libAcc, coOn ? "!" : "");
    if(coOn) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attroff(COLOR_PAIR(COLOR_YELLOW)); else if(soulAcc) attroff(COLOR_PAIR(ORANGE_PAIR));
    printw(" Eva ");
    if(coOn) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attron(COLOR_PAIR(COLOR_YELLOW));
    else if(dueling) attron(COLOR_PAIR(COLOR_CYAN)); else if(soulEva) attron(COLOR_PAIR(ORANGE_PAIR));
    // b764 (#2): the duel's evasion is the same term duelistEvaBonus hands the binder, added
    // here so the readout is the number the melee roll is actually checked against.
    int studiedEva = playerEvasionPct(*pc) + libEva + duelistEvaBonus(d);
    if(studiedEva > EVASION_CAP_PCT) studiedEva = EVASION_CAP_PCT;
    printw("%d%%%s", studiedEva, coOn ? "!" : (dueling ? "!" : ""));
    if(coOn) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(studying) attroff(COLOR_PAIR(COLOR_YELLOW));
    else if(dueling) attroff(COLOR_PAIR(COLOR_CYAN)); else if(soulEva) attroff(COLOR_PAIR(ORANGE_PAIR));
    // b550 (owner round-44): the Crit% carries its bonus's source-color -- MAGENTA (pink) when
    // Nell's CO Charm drives it (its flat crit OVERRIDES the accuracy math, active or not), BLUE
    // when the Sensei's Wraps FLOW feeds it (matching the COMBO counter), plain otherwise.
    printw(" Crit ");
    bool coCharmCrit = playerHasEquipped(*pc, "Nell's CO Charm");
    if(coCharmCrit) attron(COLOR_PAIR(COLOR_MAGENTA)); else if(comboPct) attron(COLOR_PAIR(COLOR_BLUE));
    printw("%d%%%s", playerCritPct(*pc), coOn ? "!" : "");
    if(coCharmCrit) attroff(COLOR_PAIR(COLOR_MAGENTA)); else if(comboPct) attroff(COLOR_PAIR(COLOR_BLUE));
    r++;

    // Ammo tab: the same per-type breakdown the 'A' menu shows (count, damage multiplier,
    // and which type is active). Arrows/bolts are always visible; everything else only
    // earns a row once the player actually holds some (batch 61 -- the old three-name
    // table left five rows printing "(null)"; batch 175 moved stones behind the same rule
    // since the sling's deletion left nothing that grants them).
    static const char* ammoShort[AMMO_TYPE_COUNT] =
        { "arrows", "bolts", "stones", "knives", "barbed", "fire", "hammer", "lantern", "leech",
          "harpoon" }; // batch 175: the b138 harpoon row had no label -- it printed "(null)"
    attron(COLOR_PAIR(COLOR_YELLOW)); mvprintw(r++, x, "== AMMO =="); attroff(COLOR_PAIR(COLOR_YELLOW));
    for(int t = 0; t < AMMO_TYPE_COUNT; t++) {
        if(t >= AMMO_STONE && pc->ammoByType[t] <= 0 && t != pc->activeAmmo) continue;
        int m = ammoMultiplier(t);
        mvprintw(r++, x, "%-7s x%d.%02d %3d%s", ammoShort[t], m / 100, m % 100,
            pc->ammoByType[t], t == pc->activeAmmo ? " *" : "");
    }

    // Off-hand readout (batch 54): the slot is a verb, so the sidebar says what the verb
    // is worth right now -- block percentages and coverage for shields (with the current
    // facing while braced), expected stab damage for the daggers, range for the chain,
    // status for the horn, light radius for a carried torch. One line, always.
    {
        const Item& oh = pc->equipment[OFFHAND_SLOT];
        std::string ohn = oh.type == NONE ? "" : cleanName(oh.name);
        char ohLine[64] = "";
        // Batch 80/83: Miyamoto's Daisho pins the off-hand, but its "off-hand" IS the second blade
        // -- so instead of "(pinned)" the line spells out each blade's expected damage. b572 (owner
        // round-45, DUAL TEMPO): the bump alternates the slow KATANA cut (Kat, the full Melee number)
        // and the fast WAKIZASHI jab (Wak, its own 48..60 range + the same gear); the tempos, not a
        // parry, are the identity now.
        if(cleanName(pc->equipment[WEAPON_SLOT].name) == "Miyamoto's Daisho") {
            int wakExpected = StatRange(DAISHO_WAKI_DAM_LO, DAISHO_WAKI_DAM_SPREAD).avg();
            int wakShown = meleeShown - pc->equipment[WEAPON_SLOT].damage.avg() + wakExpected;
            if(wakShown < 1) wakShown = 1;
            snprintf(ohLine, sizeof(ohLine), "Kat~%d(slow) Wak~%d(fast)", meleeShown, wakShown);
        }
        else if(oh.type == NONE && itemTwoHanded(pc->equipment[WEAPON_SLOT]))
            snprintf(ohLine, sizeof(ohLine), "(pinned by the two-hander)");
        else if(oh.type == Light) { // held light (batch 55): radius + its 's' trick status
            // b519 (owner round-41): the Wicked Lasers Torch lights a corridor to its very end,
            // so its vision reads INFINITE, not a raw +100 -- and its trick is the FULL NOVA on
            // 'a' (not an ordinary light's 's' flare), so name that clock instead.
            if(cleanName(oh.name).find("Wicked Lasers") != std::string::npos) {
                if(pc->lightCooldown > 0)
                    snprintf(ohLine, sizeof(ohLine), "Light  Vis INFINITE  'a' in %d", pc->lightCooldown);
                else
                    snprintf(ohLine, sizeof(ohLine), "Light  Vis INFINITE  'a' NOVA");
            }
            else if(pc->lightCooldown > 0)
                snprintf(ohLine, sizeof(ohLine), "Light  Vis +%d  's' in %d",
                         oh.special.get_base(), pc->lightCooldown);
            else
                snprintf(ohLine, sizeof(ohLine), "Light  Vis +%d  's' ready", oh.special.get_base());
        }
        else if(itemBlocks(oh)) {
            // coverage tag: all sides / front arc / the live facing while braced. The tower
            // (batch 111) instead names the one bearing it does NOT cover -- the planted back.
            char cov[24];
            if(itemBlocksAllAround(oh)) snprintf(cov, sizeof(cov), "(all sides)");
            else if(pc->blocking) {
                static const char* pts[3][3] = {{"NW","N","NE"},{"W","?","E"},{"SW","S","SE"}};
                if(itemBlockBackGap(oh))
                    snprintf(cov, sizeof(cov), "(back %s OPEN)", pts[1 - pc->blockDirR][1 - pc->blockDirC]);
                else if(itemBlockFrontOnly(oh)) // b608: the buckler stops only the braced tile
                    snprintf(cov, sizeof(cov), "(only %s)", pts[pc->blockDirR + 1][pc->blockDirC + 1]);
                else
                    snprintf(cov, sizeof(cov), "(braced %s)", pts[pc->blockDirR + 1][pc->blockDirC + 1]);
            }
            else if(itemBlockBackGap(oh)) snprintf(cov, sizeof(cov), "(all but back)");
            else if(itemBlockFrontOnly(oh)) snprintf(cov, sizeof(cov), "(front tile)"); // b608 buckler
            else snprintf(cov, sizeof(cov), "(front arc)");
            // b547 (owner round-44): "update off-hand section to accurately portray new shield
            // stats." Since b529 most boards cut a FLAT number of points (melee/ranged), not a
            // percentage -- so the readout now prints "-melee/-ranged" for a flat board and only
            // the two scaling walls (tower / Cap) keep the "melee/ranged%%" form. The old line
            // printed a stale percent for EVERY shield, badly overstating a buckler's small cut.
            char blk[20];
            if(itemBlockIsFlat(oh))
                snprintf(blk, sizeof(blk), "-%d/-%d", itemBlockFlat(oh, false), itemBlockFlat(oh, true));
            else
                snprintf(blk, sizeof(blk), "%d/%d%%", itemBlockPct(oh, false), itemBlockPct(oh, true));
            if(itemEvasionGatedToBlock(oh)) // the mind's eye: cut + braced dodge bonus
                snprintf(ohLine, sizeof(ohLine), "Blk %s +Eva%d %s", blk, oh.evasion.avg(), cov);
            else if(ohn == "Captain America's Shield") // b350: the gaze is gone -- the throw is the trick
                snprintf(ohLine, sizeof(ohLine), "Blk %s throw'a' %s", blk, cov);
            else
                snprintf(ohLine, sizeof(ohLine), "Blk %s %s", blk, cov);
        }
        else if(ohn == "a thunderclap rod") {
            if(pc->rodCooldown > 0)
                snprintf(ohLine, sizeof(ohLine), "Stun r%d  charge: %d hits", ROD_STUN_RADIUS, pc->rodCooldown); // b467: recharges by landing blows
            else
                snprintf(ohLine, sizeof(ohLine), "Stun r%d  ready", ROD_STUN_RADIUS);
        }
        else if(ohn == "a bronze warhorn") {
            if(pc->hornCooldown > 0)
                snprintf(ohLine, sizeof(ohLine), "Rout r%d  wind in %d", oh.special.get_base(), pc->hornCooldown);
            else
                snprintf(ohLine, sizeof(ohLine), "Rout r%d  ready", oh.special.get_base());
        }
        else if(isPikaBall(oh)) { // batch 294 (owner): the ball carries the PARTNER, so the
            // off-hand line shows Pikachu's health, not a phantom stab number.
            if(pc->pikaHP > 0)
                snprintf(ohLine, sizeof(ohLine), "Pikachu  %d/%d HP", pc->pikaHP, pikaMaxHP(*pc));
            else
                snprintf(ohLine, sizeof(ohLine), "Pikachu  FAINTED ('a' to feed)");
        }
        else if(ohn == "Retiarius's net") { // b566 (#34): a thrown, one-use tangle
            snprintf(ohLine, sizeof(ohLine), "Cast r%d  roots %d-%d (drops)", NET_RANGE, NET_ROOT_MIN, NET_ROOT_MAX);
        }
        else if(oh.type == OffHand) { // the striking tools: expected stab (mirrors calculateOffhandDamage)
            int stab = pc->permaDamage;
            for(int i = 0; i < EQUIP_SLOTS; i++) {
                if(i == WEAPON_SLOT || i == RANGED_SLOT || pc->equipment[i].type == NONE) continue;
                stab += pc->equipment[i].damage.avg();
            }
            if(kactive) stab += stab * kmelee / 100;
            // b710: the Gatito is a striker again (its 's' stab is quick and opens a fresh body),
            // so it reads on this line with the other blades instead of a bespoke one -- and the
            // tag still has to carry the counter, which is the half of it that fires unprompted.
            if(ohn == "Gatito blade")
                snprintf(ohLine, sizeof(ohLine), "Stab ~%d  quick, opens, parry@%d", stab, GATITO_TURNS);
            else
                snprintf(ohLine, sizeof(ohLine), "Stab ~%d  %s", stab,
                         ohn == "Poison dagger" ? "envenoms" : "");
        }
        if(ohLine[0]) {
            attron(COLOR_PAIR(COLOR_YELLOW)); mvprintw(r++, x, "== OFF-HAND =="); attroff(COLOR_PAIR(COLOR_YELLOW));
            mvprintw(r++, x, "%s", ohLine);
        }
    }

    // No blank separators between sections: a full loadout (up to EQUIP_SLOTS worn +
    // INVENTORY_CAP carried) must fit between the top border and the bottom map border.
    attron(COLOR_PAIR(COLOR_YELLOW)); mvprintw(r++, x, "== EQUIPMENT =="); attroff(COLOR_PAIR(COLOR_YELLOW));
    int shown = 0;
    int nameAvail = max(10, COLS - x - 10); // slot label (9) + margin; never silently vanish a name
    for(int i = 0; i < EQUIP_SLOTS && r < ROWS - 1; i++) {
        if(pc->equipment[i].type == NONE) continue; // only list what's actually worn
        std::string nm = cleanName(pc->equipment[i].name);
        int cpair = itemClassPair(pc->equipment[i]);
        // Miyamoto's Daisho fills both hands with named blades; other two-handers get a tag.
        if(i == WEAPON_SLOT && nm == "Miyamoto's Daisho") {
            sidebarSlotLine(r++, x, eqSlotToString(i).c_str(), "Kanesada (katana)", cpair);
            if(r < ROWS - 1) { sidebarSlotLine(r++, x, "Off-hand", "Kunihiro (wakizashi)", cpair); }
            shown++;
            continue;
        }
        if(i == WEAPON_SLOT && itemTwoHanded(pc->equipment[i])) nm += " (2H)";
        if((int)nm.size() > nameAvail) nm = nm.substr(0, nameAvail - 2) + "..";
        sidebarSlotLine(r++, x, eqSlotToString(i).c_str(), nm.c_str(), cpair);
        shown++;
    }
    if(shown == 0) mvprintw(r++, x, "(nothing equipped)");

    attron(COLOR_PAIR(COLOR_YELLOW)); mvprintw(r++, x, "== PACK (%d/%d) ==", pc->itemCt, pc->maxInventory); attroff(COLOR_PAIR(COLOR_YELLOW));
    if(pc->itemCt == 0) mvprintw(r++, x, "(empty)");
    int i;
    int packAvail = max(10, COLS - x - 3); // index digit + space + margin
    for(i = 0; i < pc->itemCt && r < ROWS - 2; i++) {
        std::string nm = cleanName(pc->inventory[i].name);
        if((int)nm.size() > packAvail) nm = nm.substr(0, packAvail - 2) + "..";
        mvprintw(r, x, "%d ", i); // the index stays neutral; the NAME carries the class colour
        int cpair = itemClassPair(pc->inventory[i]);
        if(cpair >= 0) { attron(COLOR_PAIR(cpair) | A_BOLD); }
        printw("%s", nm.c_str());
        if(cpair >= 0) { attroff(COLOR_PAIR(cpair) | A_BOLD); }
        r++;
    }
    if(i < pc->itemCt) mvprintw(r, x, "...(+%d more)", pc->itemCt - i); // never silently hide items
}

// Batch 261 (owner): the gilded doppelganger corrupts the player's READ of the map.
// While PC::goldWarp holds, warp x GOLD_WARP_PCT_PER percent of drawn terrain cells
// (cap GOLD_WARP_PCT_CAP) lie -- glyph swapped for gilded nonsense. The lies are keyed
// on cell + player-turn, so the floor reads consistently within a turn but SWIMS as the
// clock moves; they touch the render alone (never the real map, never bodies -- fights
// stay readable). Applies to lit terrain and remembered fog alike: memory is what the
// gilding eats. b267 (owner): the corruption CROWDS the sight bubble -- boosted odds out
// to visionDist, inverse-distance falloff beyond, so the far map stays mostly honest and
// the swim happens where the player is actually looking. b269 (owner): each lie wears a
// REAL face -- a (glyph, color) pair some non-special catalog monster or item actually
// renders with (goldWarpFaces, GameData) -- so every lie could legitimately be a thing
// standing there; artifacts, the boss, and the guardian bestiary are never counterfeited.
// b368 (owner: "equipping gold-laced chainmail corrupts map even more - shouldn't happen"):
// the warp math below scales off visionDist, and the chainmail's own gilded glow ADDS to
// visionDist (recomputeVision) -- so wearing the prize widened the boosted near-zone AND
// raised the far falloff, deepening its guardian's curse. The warp now reads the player's
// sight WITHOUT the chainmail's glow. Memoized on the repaint clock: the equip scan runs
// once per frame, not once per cell.
static int goldWarpVision(const PC* pc) {
    static int memoTick = -1, memoVis = 1;
    if(memoTick == g_frameTick) { return memoVis; }
    int vis = pc->visionDist;
    for(int i = 0; i < EQUIP_SLOTS; i++) {
        const Item& it = pc->equipment[i];
        if(it.type != NONE && cleanName(it.name) == "Gold-Laced Chainmail") {
            vis -= it.special.get_base();
        }
    }
    memoTick = g_frameTick;
    memoVis = max(1, vis);
    return memoVis;
}

static bool goldWarpLies(const Dungeon& d, int i, int j, char* glyph, int* pair) {
    int warp = d.player ? d.player->goldWarp : 0;
    if(warp <= 0) { return false; }
    int pct = warp * GOLD_WARP_PCT_PER;
    if(pct > GOLD_WARP_PCT_CAP) { pct = GOLD_WARP_PCT_CAP; }
    int dist = max(abs(i - d.player->row), abs(j - d.player->col));
    int vis = goldWarpVision(d.player);
    if(dist <= vis) {
        pct = min(pct * GOLD_WARP_NEAR_X, GOLD_WARP_NEAR_CAP);
    } else {
        pct = pct * vis / dist;
    }
    // b754: THE TELL. Each cell shows its true face for one repaint in GOLD_WARP_TELL_EVERY, on a
    // phase of its own -- hashed off (row, col) ALONE, so a tile's honest beat is the same beat all
    // run and no two neighbours share it. Ahead of the lie roll because it is not a change to WHICH
    // cells lie, only to when each one stops: the careless player sees the same swimming floor,
    // and a player who stands and watches one suspicious tile resolves it. Deliberately NOT keyed
    // on the turn clock: a cadence that moved could not be learned, and learning it is the point.
    {
        unsigned ph = (unsigned) (i * 2246822519u) ^ (unsigned) (j * 3266489917u);
        ph = (ph >> 3) * 668265263u;
        if((int) (ph % (unsigned) GOLD_WARP_TELL_EVERY) == (g_flashPhase % GOLD_WARP_TELL_EVERY)) {
            return false; // this tile's honest beat -- draw what is really there
        }
    }
    unsigned h = (unsigned) (i * 73856093) ^ (unsigned) (j * 19349663)
               ^ (unsigned) (d.totalPlayerTurns * 83492791);
    h = (h >> 4) * 2654435761u;
    if((int) (h % 100u) >= pct) { return false; }
    const std::vector<WarpFace>& faces = goldWarpFaces();
    const WarpFace& f = faces[(h >> 7) % (unsigned) faces.size()];
    *glyph = f.glyph;
    *pair = f.color;
    // b683: a lie may also PULSE like a guardian. Its own slice of the same hash, so the choice
    // is stable for the turn while the pulse itself rides the real-time clock -- indistinguishable
    // from the real thing, which is the point: the flash stops meaning "a body stands here".
    if((int) ((h >> 17) % 100u) < GOLD_WARP_LIE_FLASH_PCT) {
        *pair = (g_flashPhase & 1) ? COLOR_RED : COLOR_WHITE;
    }
    return true;
}

static void refreshChainmailFlash(const Dungeon& d) {
    g_chainmailFlashOff = false;
    int warp = d.player ? d.player->goldWarp : 0;
    if(warp <= 0) { return; }
    long keep = 10000; // survival odds of the flash: (1 - 30%) compounded once per stack
    for(int k = 0; k < warp && keep > 0; k++) { keep = keep * (100 - GOLD_WARP_FLASH_OFF_PCT) / 100; }
    unsigned h = (unsigned) (d.totalPlayerTurns * 2246822519u) ^ 0x5bf03635u;
    h = (h >> 3) * 2654435761u;
    g_chainmailFlashOff = (long) (h % 10000u) >= keep;
}

void drawDungeon(const Dungeon& dungeon, int fog) {
    g_boardShown = &dungeon;                    // b786: the frame the message gate would hold over
    g_boardStale = false;
    g_frameTick++;                              // repaint counter -- for per-frame memos only
    g_flashPhase = (int) (nowMs() / ARTIFACT_FLASH_MS); // b778: every pulse rides real time
    g_wraithAlive = false; // b340: does the Witch-King stand? (his thralls draw gray)
    for(int i = 0; i < dungeon.numMons; i++) {
        if(!dungeon.monsters[i].dead && dungeon.monsters[i].artifactKind == AK_ONE_RING) {
            g_wraithAlive = true;
            break;
        }
    }
    g_chugGlow = dungeon.player && dungeon.player->pikaChug; // b744: the partner's permanent glow
    g_revealingLantern = dungeon.player                      // b748: nothing hides in its light
                         && playerHasEquipped(*dungeon.player, "Lantern of revealing");
    refreshChainmailFlash(dungeon); // b683: does the gilded lineup pulse at all this turn?
    refreshShardFlashMode(dungeon); // b685: blue, silenced, or the wraith-world's deeper gray
    erase(); // erase() (not clear()) so ncurses diffs the frame instead of forcing a
             // full physical repaint every draw -- kills the flicker (esp. teleport cursor)
    // The 'l' debug toggle reveals the whole floor (all terrain + every monster, x-rayed).
    // Under it, the cells inside the player's real vision radius are tinted orange so you
    // can still see your actual line of sight on top of the full reveal. (A CLEARED floor
    // no longer auto-reveals: the restless spirits rising there -- batch 42 -- mean a clear
    // is a deadline, not a victory lap.)
    if(dungeon.fullMapLit)
        fog = 0;
    bool litTint = dungeon.fullMapLit; // orange-tint the vision radius over the full reveal
    // Batch 74 (owner spec): while the stance is up, the guarded tiles read CYAN -- the
    // three floor tiles of the brace's facing (all eight for a planted room-coverer), the
    // exact geometry attackerInBlockArc answers blows by. Blue-family like every other
    // shield message, and it moves as the player walks the stance around.
    bool stanceUp = dungeon.player->blocking && itemBlocks(dungeon.player->equipment[OFFHAND_SLOT]);
    // b521 (owner round-41): the chime's warning blip shows ONLY while no foe stands in the
    // player's own sight -- once you can see a threat, the radar hint is redundant and (its old
    // bug) a stale red mark could linger on a tile the monster had already walked out of. Compute
    // "is any real foe currently lit" once, and gate the blip paint below on its being false. Same
    // filter as updateChimeBlip (disguised bait / friendly / dummy don't count as a seen threat).
    bool anyFoeVisible = false;
    for(int mi = 0; mi < dungeon.numMons && !anyFoeVisible; mi++) {
        const Monster& fm = dungeon.monsters[mi];
        if(fm.dead || fm.friendly || fm.disguised || fm.artifactKind == AK_DUMMY) { continue; }
        if(entityHidden(dungeon, &fm)) { continue; } // b840: a buried haunt is not a foe in sight
        anyFoeVisible = dungeon.player->visible[fm.row][fm.col].hardness == LIT_HARDNESS;
    }
    for (int i = 0; i < ROWS; i++) {
        for (int j = 0; j <= MAX_USE_COL; j++) { // map occupies cols 0..MAX_USE_COL; sidebar is drawn after
            // Borders
            // b775 (owner, screenshot): the frame was ASYMMETRIC. The horizontal rules ran
            // from column 0, the same column the left '|' stands in, so the top-left and
            // bottom-left corners had a dash sitting on the vertical -- while on the RIGHT
            // the divider lives at SIDEBAR_DIV_COL(115), one clear column past the last dash
            // at MAX_USE_COL(114). The rules now span the INTERIOR only (1..MAX_USE_COL), so
            // both verticals bracket them the same way and the left edge reads like the right.
            if (i == 0 || i == ROWS - 1) {
                if (j == 0) { printw(" "); continue; } // the rule starts inside the frame
                attron(COLOR_PAIR(COLOR_BLUE));
                printw("-");
                attroff(COLOR_PAIR(COLOR_BLUE));
                continue;
            } else if (j == 0) {
                attron(COLOR_PAIR(COLOR_BLUE));
                printw("|");
                attroff(COLOR_PAIR(COLOR_BLUE));
                continue;
            } else if(i == dungeon.player->row && j == dungeon.player->col) {
                // The player is drawn by coordinate (not from the entity grid), so an airborne
                // '@' (off-grid, Cloak of Levitation) still renders -- cyan, floating over
                // whatever stands beneath it.
                // b439 (owner round-34): a shield-bubble bearer reads BLUE -- the build's own
                // color, distinct from the flying cyan. (Damage-flash and flight still win.)
                // b589 (owner round-46 #6): only while the bubble is RAISED ('a') -- a lowered
                // bubble is inert, so the '@' stays its usual magenta until it's actually up.
                int pcColor = (nowMs() < dungeon.player->damageFlashUntil) ? COLOR_RED
                            : dungeon.player->flying > 0                   ? COLOR_CYAN
                            : (dungeon.player->bubbleUp && playerHasEquipped(*dungeon.player, "Shield-bubble armor")) ? COLOR_BLUE
                                                                           : COLOR_MAGENTA;
                // b671 (owner round-55): the '@' is drawn by coordinate and wins every other
                // paint -- which would have hidden the one eruption warning that matters most,
                // the one under the player's own feet. A fusing tile takes the '@' with it:
                // reversed red, the same block the empty tiles flash.
                // b724 (owner round-63 #1): ... and the SECOND thing the '@' would hide is a
                // body standing directly beneath an airborne player. The disc paints over the
                // entity grid, so a wanderer that strolls under the cloak vanished completely
                // and the '5' hover strike had no tell. A flier with something below reads
                // REVERSED (cyan block) -- unmistakable at a glance, and it costs the glyph
                // nothing when the air below is empty. The eruption fuse still outranks it.
                int pcAttr = mkEruptStageAt(dungeon, i, j)
                                 ? (COLOR_PAIR(COLOR_RED) | A_BOLD | A_REVERSE)
                             : bodyBeneathFlier(dungeon)
                                 ? (COLOR_PAIR(pcColor) | A_BOLD | A_REVERSE)
                                 : COLOR_PAIR(pcColor);
                attron(pcAttr);
                printw("@");
                attroff(pcAttr);
                continue;
            }
            // b671 (owner round-55): the GROUND ERUPTION's telegraph, painted over everything on
            // the tile -- the whole point of a fuse is that it cannot be missed. A solid red
            // block while the warning is lit (it flashes twice, dark between), then a bold red
            // '*' for the instant it goes up.
            if(dungeon.mkEruptCt > 0
               && dungeon.player->visible[i][j].hardness == LIT_HARDNESS) {
                int es = mkEruptStageAt(dungeon, i, j);
                if(es) {
                    int attr = COLOR_PAIR(COLOR_RED) | A_BOLD | (es == 1 ? A_REVERSE : 0);
                    attron(attr);
                    printw("%c", es == 1 ? ' ' : '*');
                    attroff(attr);
                    continue;
                }
            }
            // crown_ascent_v2: the climb's telegraphs (the mason's settling dust, the bull's
            // painted lane, the anathema's counted cross) pulse reverse-red on the wall clock
            // -- g_flashPhase, per the b778 rule, never a repaint counter. Under the '@' and
            // the eruption fuse, over everything else: a warning that cannot be missed.
            if(dungeon.ascMarkCt > 0
               && dungeon.player->visible[i][j].hardness == LIT_HARDNESS) {
                bool marked = false;
                for(int k = 0; k < dungeon.ascMarkCt && !marked; k++)
                    marked = dungeon.ascMarkR[k] == i && dungeon.ascMarkC[k] == j;
                if(marked && (g_flashPhase & 1)) {
                    char mg = dungeon.map[i][j].entity
                              ? ((Monster*) dungeon.map[i][j].entity)->symbol : ':';
                    attron(COLOR_PAIR(COLOR_RED) | A_BOLD | A_REVERSE);
                    printw("%c", mg);
                    attroff(COLOR_PAIR(COLOR_RED) | A_BOLD | A_REVERSE);
                    continue;
                }
            }
            // b645 (owner round-53): Meta Knight's knives. They are not entities and hold no
            // cell -- each is a lane and a step index -- so they paint here, over whatever they
            // are flying across (the '@' above still wins; a knife on the player's tile has
            // already resolved). Bold magenta, angled to the lane it is travelling.
            if(dungeon.mkKnifeCt > 0
               && dungeon.player->visible[i][j].hardness == LIT_HARDNESS) {
                char kg = '\0';
                for(int k = 0; k < dungeon.mkKnifeCt; k++) {
                    int st = dungeon.mkKnifeStep[k];
                    if(st < 0 || st >= dungeon.mkKnifeLen[k]) continue;
                    if(dungeon.mkKnifePathR[k][st] != i || dungeon.mkKnifePathC[k][st] != j) continue;
                    int pr = st > 0 ? dungeon.mkKnifePathR[k][st - 1] : i;
                    int pc2 = st > 0 ? dungeon.mkKnifePathC[k][st - 1] : j;
                    int dr = i - pr, dc = j - pc2;
                    kg = (dr == 0) ? '-' : (dc == 0) ? '|' : ((dr > 0) == (dc > 0)) ? '\\' : '/';
                    break;
                }
                if(kg) {
                    attron(COLOR_PAIR(COLOR_MAGENTA) | A_BOLD);
                    printw("%c", kg);
                    attroff(COLOR_PAIR(COLOR_MAGENTA) | A_BOLD);
                    continue;
                }
            }
            // (b702's BAR OF LIGHT used to paint here as a solid block; b769 made it a recolour
            // applied after this loop, so it no longer erases what the tile holds. Its rules are
            // unchanged: any tile already SEEN, not only lit ones -- it is a light, and a light in
            // a dark corridor is exactly the thing you can see from far off -- and never a tile
            // with a body on it, since the bar exempts guardians and friendlies and one may
            // legitimately be standing in it.)
            // b757: the bloated hoarder's BAG -- a real target on its own tile, off the entity grid
            // (the same trick a disguised mimic's bait uses), so it needs its own paint or the
            // player cannot see the thing they are meant to break. Green '&', the treasure glyph,
            // because that is exactly what it reads as: something worth opening.
            if(dungeon.player && dungeon.player->visible[i][j].hardness == LIT_HARDNESS) {
                bool bagHere = false;
                for(int bi = 0; bi < dungeon.numMons && !bagHere; bi++) {
                    const Monster& bh = dungeon.monsters[bi];
                    if(bh.dead || bh.artifactKind != AK_CHUG) { continue; }
                    if(bh.libBaredTurns > 0 && bh.guardAimR == i && bh.guardAimC == j) { bagHere = true; }
                }
                if(bagHere) {
                    attron(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
                    mvaddch(i, j, '&');
                    attroff(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
                    continue;
                }
                // b757: and the elven deadeye's RANGED tile. Shoot from it and the answer is
                // instant -- so it has to be legible from across the room. Reversed yellow 'x'.
                bool rangedHere = false;
                for(int ri = 0; ri < dungeon.numMons && !rangedHere; ri++) {
                    const Monster& rm = dungeon.monsters[ri];
                    if(rm.dead || rm.artifactKind != AK_INFINITY) { continue; }
                    if(rm.guardAimR == i && rm.guardAimC == j) { rangedHere = true; }
                }
                if(rangedHere && !(dungeon.player->row == i && dungeon.player->col == j)) {
                    attron(COLOR_PAIR(COLOR_YELLOW) | A_REVERSE);
                    mvaddch(i, j, 'x');
                    attroff(COLOR_PAIR(COLOR_YELLOW) | A_REVERSE);
                    continue;
                }
            }
            // b756: a guardian's TELEGRAPHED TILE (the marble gargoyle's chosen landing spot). A
            // fuse the player cannot see is not a telegraph, so it is painted over anything on the
            // tile but under the '@' handled above -- reversed cyan, an attribute the eruption fuse
            // (reversed RED) and the netted foe (plain reverse on a species colour) never share.
            if(dungeon.player && dungeon.player->visible[i][j].hardness == LIT_HARDNESS) {
                bool marked = false;
                for(int gi = 0; gi < dungeon.numMons && !marked; gi++) {
                    const Monster& gm = dungeon.monsters[gi];
                    if(gm.dead || gm.guardAimR != i || gm.guardAimC != j) { continue; }
                    if(gm.artifactKind != AK_CLOAK) { continue; } // only the gargoyle DROPS on a tile
                    marked = guardianAirborne(gm);
                }
                if(marked) {
                    attron(COLOR_PAIR(COLOR_CYAN) | A_REVERSE);
                    mvaddch(i, j, 'v');
                    attroff(COLOR_PAIR(COLOR_CYAN) | A_REVERSE);
                    continue;
                }
            }
            // b756: the lidless eye's scorched lane, painted before the bar of light below (a
            // scorch is under your feet; a bar of light is a thing standing in the way).
            if(dungeon.eyeLaneTurns > 0 && !dungeon.map[i][j].entity) {
                bool scorched = false;
                for(int li = 0; li < dungeon.eyeLaneCt && !scorched; li++) {
                    if(dungeon.eyeLaneR[li] == i && dungeon.eyeLaneC[li] == j) { scorched = true; }
                }
                if(scorched && dungeon.player
                   && dungeon.player->visible[i][j].hardness == LIT_HARDNESS) {
                    // The lane arrays are shared by the floor's ONE artifact guardian (see the
                    // Dungeon comment): the lidless eye leaves burning stone, the quicksilver
                    // wraith leaves a silver smear. Same geometry, two very different warnings,
                    // so they must not draw alike.
                    bool wraithTrail = false;
                    for(int wi = 0; wi < dungeon.numMons && !wraithTrail; wi++) {
                        if(!dungeon.monsters[wi].dead
                           && dungeon.monsters[wi].artifactKind == AK_BOOTS) { wraithTrail = true; }
                    }
                    attron(COLOR_PAIR(wraithTrail ? COLOR_CYAN : COLOR_RED));
                    mvaddch(i, j, wraithTrail ? ':' : '"');
                    attroff(COLOR_PAIR(wraithTrail ? COLOR_CYAN : COLOR_RED));
                    continue;
                }
            }
            // b505 (owner round-39): the chime of warning paints the nearest foe's tile RED through
            // the fog, so an unseen hunter is still pinned on the map. b521 (owner round-41): the
            // blip is a plain '?' (identity hidden), it reaches only CHIME_MARKER_MAX_RANGE tiles
            // (enforced in updateChimeBlip), and it shows ONLY while no foe is in the player's own
            // sight -- so it vanishes the instant the hunter walks into view (no stale ghost mark)
            // and can never be 'L'-inspected (its tile is never lit). Drawn over terrain/fog/smoke;
            // the '@' handled above still wins.
            if(!anyFoeVisible && dungeon.chimeBlipR == i && dungeon.chimeBlipC == j
               && playerHasEquipped(*dungeon.player, "Chime of warning")) {
                // b534 (owner round-42): the warning blip is YELLOW and NOT bold -- red + bold
                // is reserved for artifacts, guardians, and genuinely unusual things.
                attron(COLOR_PAIR(COLOR_YELLOW));
                printw("%c", dungeon.chimeBlipGlyph);
                attroff(COLOR_PAIR(COLOR_YELLOW));
                continue;
            }
            // A live smoke cloud obscures its tiles from the PLAYER too: any seen tile inside
            // it renders as blue terrain with its contents (monsters, items) suppressed. The
            // '@' is drawn above by coordinate, so the player never loses themselves in it.
            if(inSmokeCloud(dungeon, i, j)
               && (!fog || dungeon.player->visible[i][j].hardness != UNSEEN_HARDNESS)) {
                char tch = fog && dungeon.player->visible[i][j].hardness != LIT_HARDNESS
                         ? dungeon.player->visible[i][j].type : dungeon.map[i][j].type;
                attron(COLOR_PAIR(COLOR_BLUE));
                printw("%c", tch);
                attroff(COLOR_PAIR(COLOR_BLUE));
                continue;
            }
            if(fog) { // use fog of war, duh
                if(dungeon.player->visible[i][j].hardness != UNSEEN_HARDNESS) { // terrain has been seen
                    if(dungeon.player->visible[i][j].hardness == LIT_HARDNESS) { // terrain is "lit"
                        // b480 (owner round-36): a hidden jewel shard flashes blue on the bare
                        // floor -- the terrain char, drawn bold blue for the length of the flash.
                        // (fullMapLit's persistent reveal moved to the "display whole dungeon"
                        // branch at b509 -- fullMapLit forces fog=0, so this fogged branch never
                        // ran for it in the first place.)
                        // b741 (owner round-63 #19: "make sure heart of ocean shards override
                        // spikeweed shoes visuals"): the glint is AUTHORITATIVE for its tile now,
                        // tested FIRST -- above the entity and item draws, not merely above the
                        // terrain colours. It did already outrank the Spikeweed Shoes' red weed
                        // and magenta spikerock, but only because its `if` happened to sit higher
                        // in a long chain of them; one new overlay inserted in the wrong place
                        // would have silently buried it, which is exactly how b509 lost it to
                        // fullMapLit and b619 lost it to the Glaive Lord's orbit. Priority by
                        // structure rather than by line number. The shard hunt is the floor's
                        // whole event and nothing painted over the floor may hide it.
                        if(shardCellFlashing(i, j)) {
                            // b685: gray, and DIM against the veil's bold-gray world, when the
                            // Ring is up -- the glint is still there, just one shade deeper.
                            int sa = g_shardFlashMode == SHARD_FLASH_GRAY
                                         ? (COLOR_PAIR(GRAY_PAIR) | A_DIM)
                                         : (COLOR_PAIR(COLOR_BLUE) | A_BOLD);
                            attron(sa);
                            printw("%c", dungeon.map[i][j].type);
                            attroff(sa);
                            continue;
                        }
                        if(dungeon.map[i][j].entity && !entityHidden(dungeon, (Monster*) dungeon.map[i][j].entity)) {
                            Monster* ent = (Monster*) dungeon.map[i][j].entity;
                            // b366 (owner): the gilding can swallow its own maker -- while
                            // the warp holds, a lie may cover the doppelganger and its
                            // copies (same per-turn roll as terrain; the lineup flickers
                            // in and out of the corruption).
                            if(ent->artifactKind == AK_CHAINMAIL || ent->artifactKind == AK_DUMMY) {
                                char lieG = dungeon.map[i][j].type;
                                int liePair;
                                if(goldWarpLies(dungeon, i, j, &lieG, &liePair)) {
                                    attron(COLOR_PAIR(liePair));
                                    printw("%c", lieG);
                                    attroff(COLOR_PAIR(liePair));
                                    continue;
                                }
                            }
                            int ec = entityColor(ent), ea = entityAttrs(ent); // b628: netted = reversed
                            attron(COLOR_PAIR(ec) | ea);
                            printw("%c", entityGlyph(ent, i, j));
                            attroff(COLOR_PAIR(ec) | ea);
                            continue;
                        } if(dungeon.map[i][j].item) {
                            Item* item = dungeon.map[i][j].item;
                            int ic = itemColorAt(item, i, j);
                            attron(COLOR_PAIR(ic));
                            printw("%c", item->symbol);
                            attroff(COLOR_PAIR(ic));
                            continue;
                        }
                        // b496 (owner round-37): a sloshed super-evil-soup patch stains the bare
                        // floor a bold, rancid green for the length of its life.
                        {
                            bool evil = false;
                            for(int k = 0; k < dungeon.evilFieldCt; k++)
                                if(dungeon.evilFieldR[k] == i && dungeon.evilFieldC[k] == j) { evil = true; break; }
                            if(evil) {
                                attron(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
                                printw("%c", dungeon.map[i][j].type);
                                attroff(COLOR_PAIR(COLOR_GREEN) | A_BOLD);
                                continue;
                            }
                        }
                        // b645 (owner round-53): the Buldak's spilled ramen pools bold RED on
                        // the bare floor for the length of the patch's life.
                        {
                            bool ramen = false;
                            for(int k = 0; k < dungeon.ramenFieldCt; k++)
                                if(dungeon.ramenFieldR[k] == i && dungeon.ramenFieldC[k] == j) { ramen = true; break; }
                            if(ramen) {
                                attron(COLOR_PAIR(COLOR_RED) | A_BOLD);
                                printw("%c", dungeon.map[i][j].type);
                                attroff(COLOR_PAIR(COLOR_RED) | A_BOLD);
                                continue;
                            }
                        }
                        // The Pixilated Crossbow's enchanting table (b209/b213): a blue
                        // '&' in the arrival room of the floor the crossbow was found on.
                        if(dungeon.player->depth == dungeon.player->tableDepth
                           && dungeon.player->tableState == 1
                           && i == dungeon.player->tableRow && j == dungeon.player->tableCol) {
                            attron(COLOR_PAIR(COLOR_BLUE));
                            printw("&");
                            attroff(COLOR_PAIR(COLOR_BLUE));
                            continue;
                        }
                        // b774: the lit-terrain pair is COLOR_YELLOW, spelled out. It was the
                        // bare literal 3, which is what COLOR_YELLOW happens to equal under
                        // ncurses -- but the colour constants are not a standard, they are the
                        // terminal's own bit order, and PDCurses numbers them B-G-R: 3 is CYAN
                        // there. That one literal is why the player's own lamplight came up
                        // blue on Windows. Every other paint in the file names its colour and
                        // ported without touching a thing.
                        int terrainPair = (stanceUp && dungeon.map[i][j].hardness == 0
                                           && max(abs(i - dungeon.player->row), abs(j - dungeon.player->col)) == 1
                                           && attackerInBlockArc(*dungeon.player, i, j))
                                          ? COLOR_CYAN : COLOR_YELLOW; // guarded tiles read cyan (b74)
                        // Batch 112 (Spikeweed Shoes): the ground cover reads in color --
                        // spikeweed RED, spikerock MAGENTA, the buried potato mine GREEN
                        // (only its planter knows it's there). Guarded-cyan outranks them.
                        if(terrainPair == COLOR_YELLOW && dungeon.map[i][j].hardness == 0) {
                            if(i == dungeon.mineRow && j == dungeon.mineCol)
                                terrainPair = COLOR_GREEN;
                            else if(dungeon.spikeKind[i][j] == SPIKE_WEED)
                                terrainPair = COLOR_RED;
                            else if(dungeon.spikeKind[i][j] == SPIKE_ROCK)
                                terrainPair = COLOR_MAGENTA;
                            else {
                                // b328: a Kappala bloodstain pools RED where a far kill fell
                                for(int si = 0; si < KAPPALA_STAIN_MAX; si++) {
                                    if(dungeon.stainTurns[si] > 0 && dungeon.stainRow[si] == i
                                       && dungeon.stainCol[si] == j) {
                                        terrainPair = COLOR_RED;
                                        break;
                                    }
                                }
                            }
                        }
                        char tGlyph = dungeon.map[i][j].type;
                        // crown_ascent_v2: the threshold's inscribed wall tiles read BOLD
                        // WHITE -- carved writing, not lamplit floor; the bump reads them.
                        if(tGlyph == ASCENT_MSG_TILE) {
                            attron(COLOR_PAIR(COLOR_WHITE) | A_BOLD);
                            printw("%c", tGlyph);
                            attroff(COLOR_PAIR(COLOR_WHITE) | A_BOLD);
                            continue;
                        }
                        int liePair;
                        if(goldWarpLies(dungeon, i, j, &tGlyph, &liePair)) {
                            terrainPair = liePair; // b261/b267: a lie in a stolen face
                        }
                        attron(COLOR_PAIR(terrainPair));
                        printw("%c", tGlyph);
                        attroff(COLOR_PAIR(terrainPair));
                    } else { // terrain has been seen, but shouldn't be updated, no monster data
                        // b217/b263: the table shows in remembered fog only once the player
                        // has personally lit its cell since it rose (PC::tableFound). Until
                        // then the cell reads as its remembered FLOOR -- no blanked hole in
                        // the map to give the table's position away (b263, owner).
                        if(dungeon.player->depth == dungeon.player->tableDepth
                           && dungeon.player->tableState == 1
                           && i == dungeon.player->tableRow && j == dungeon.player->tableCol
                           && dungeon.player->tableFound) {
                            attron(COLOR_PAIR(COLOR_BLUE)); // b209: the table is a fixture
                            printw("&");
                            attroff(COLOR_PAIR(COLOR_BLUE));
                        } else {
                            char rGlyph = dungeon.player->visible[i][j].type;
                            int liePair;
                            if(goldWarpLies(dungeon, i, j, &rGlyph, &liePair)) {
                                attron(COLOR_PAIR(liePair)); // b261/b267: memory, gilded over
                                printw("%c", rGlyph);
                                attroff(COLOR_PAIR(liePair));
                            } else {
                                printw("%c", rGlyph);
                            }
                        }
                    }
                }
                else { // unseen terrain
                    printw(" ");
                }
            } else { // display whole dungeon
                // b509 (owner round-40): the debug full-map light's shard reveal (b504) lived in
                // the FOGGED branch above, but fullMapLit forces fog=0 -- so that code, and every
                // uncollected shard it was meant to show, could never actually run; this is why it
                // "didn't appear to work." This is the branch fullMapLit really draws through. The
                // blue reveal is AUTHORITATIVE for the tile: checked first so it overrides the
                // entity/item draws below, not just terrain, whatever else stands on the cell.
                if(dungeon.fullMapLit) {
                    bool shardHere = false;
                    for(int k = 0; k < dungeon.heartShardCt; k++)
                        if(dungeon.heartShardR[k] == i && dungeon.heartShardC[k] == j) { shardHere = true; break; }
                    if(shardHere) {
                        attron(COLOR_PAIR(COLOR_BLUE) | A_BOLD);
                        printw("%c", dungeon.map[i][j].type);
                        attroff(COLOR_PAIR(COLOR_BLUE) | A_BOLD);
                        continue;
                    }
                }
                if(dungeon.map[i][j].entity && !entityHidden(dungeon, (Monster*) dungeon.map[i][j].entity)) {
                    Monster* ent = (Monster*) dungeon.map[i][j].entity;
                    int ec = entityColor(ent), ea = entityAttrs(ent); // b628: netted = reversed
                    attron(COLOR_PAIR(ec) | ea);
                    printw("%c", entityGlyph(ent, i, j));
                    attroff(COLOR_PAIR(ec) | ea);
                    continue;
                } if(dungeon.map[i][j].item) {
                    Item* item = dungeon.map[i][j].item;
                    int ic = itemColorAt(item, i, j);
                    attron(COLOR_PAIR(ic));
                    printw("%c", item->symbol);
                    attroff(COLOR_PAIR(ic));
                    continue;
                }
                if(dungeon.player->depth == dungeon.player->tableDepth
                   && dungeon.player->tableState == 1
                   && i == dungeon.player->tableRow && j == dungeon.player->tableCol) {
                    attron(COLOR_PAIR(COLOR_BLUE)); // b209: the enchanting table under 'l' too
                    printw("&");
                    attroff(COLOR_PAIR(COLOR_BLUE));
                    continue;
                }
                // Under 'l', tint the terrain of cells inside the real vision radius orange
                // so the player's actual line of sight stands out against the full reveal.
                // The stance's guarded-tile cyan (b74) outranks it -- combat info first.
                if(stanceUp && dungeon.map[i][j].hardness == 0
                   && max(abs(i - dungeon.player->row), abs(j - dungeon.player->col)) == 1
                   && attackerInBlockArc(*dungeon.player, i, j)) {
                    attron(COLOR_PAIR(COLOR_CYAN));
                    printw("%c", dungeon.map[i][j].type);
                    attroff(COLOR_PAIR(COLOR_CYAN));
                } else if(litTint && dungeon.player->visible[i][j].hardness == LIT_HARDNESS) {
                    attron(COLOR_PAIR(ORANGE_PAIR));
                    printw("%c", dungeon.map[i][j].type);
                    attroff(COLOR_PAIR(ORANGE_PAIR));
                } else {
                    printw("%c", dungeon.map[i][j].type);
                }
            }
        }
        printw("\n");
    }
    // b769 (owner round-67 #18): the hood-light on the floor. It used to be painted INSIDE the
    // tile loop as a reverse-video blank, which erased whatever the tile actually held -- an item,
    // a stair, a corpse's glyph all vanished under a solid yellow block while the light held, and
    // the owner asked for "coloration or some other non-interfering method". So it happens here
    // instead, after every tile has drawn its own character: mvchgat recolours the cell in place
    // and touches no glyph at all. Bold yellow reads as lit ground without hiding what is on it.
    // (Entities keep their own colour -- a body standing on the light is still a body first.)
    if(dungeon.beamWardTurns > 0) {
        for(int wi = 0; wi < dungeon.beamWardCt; wi++) {
            int wr = dungeon.beamWardR[wi], wc = dungeon.beamWardC[wi];
            if(wr < 0 || wr >= ROWS || wc < 0 || wc > MAX_USE_COL) { continue; }
            if(dungeon.map[wr][wc].entity) { continue; }
            if(dungeon.player->visible[wr][wc].hardness == UNSEEN_HARDNESS) { continue; }
            mvchgat(wr, wc, 1, A_BOLD, COLOR_YELLOW, NULL);
        }
    }
    // b786 (owner round-75 #7): the braced-shield guard marker must survive a BODY standing on
    // the guarded tile. The cyan floor paint is terrain-only (the entity branch continues past
    // it), so the instant a monster stepped onto a guarded cell the marker vanished -- exactly
    // when the player most wants to know the shield faces it. Same shape as the hood-light
    // above: recolour AFTER the tile loop, touching no glyph. A guarded occupied cell draws its
    // body reversed on cyan -- unmistakably "this one meets the shield".
    if(stanceUp) {
        for(int dr = -1; dr <= 1; dr++) for(int dc = -1; dc <= 1; dc++) {
            if(dr == 0 && dc == 0) { continue; }
            int gr = dungeon.player->row + dr, gc = dungeon.player->col + dc;
            if(gr < 1 || gr > MAX_USE_ROW || gc < 1 || gc > MAX_USE_COL) { continue; }
            if(dungeon.map[gr][gc].hardness != 0) { continue; }
            if(!attackerInBlockArc(*dungeon.player, gr, gc)) { continue; }
            if(!dungeon.map[gr][gc].entity) { continue; } // empty guarded floor keeps its cyan paint
            if(entityHidden(dungeon, (Monster*) dungeon.map[gr][gc].entity)) { continue; }
            mvchgat(gr, gc, 1, A_REVERSE, COLOR_CYAN, NULL);
        }
    }
    // Phosphorescent glow (batch 55): a splashed monster shines THROUGH the stone -- its
    // glyph is drawn cyan wherever it stands, fogged or walled off. That is the algae's whole
    // job: nowhere to hide until it wears off.
    // b825 (owner round-80 #11): "...only display monsters as the cyan blue of the
    // phosphorescent lantern indicator when they AREN'T in the player's actual light range --
    // it's messing with monster colors unnecessarily right now." It was. The pass repainted
    // every glowing body cyan, and applyLightPassives grants the glow to everything INSIDE the
    // pool -- so the bodies standing in plain sight on lit floor, which the ordinary entity
    // draw had just painted in their own danger-tier colour (b799), were being overwritten with
    // one flat cyan. The pass has nothing to add for those: they are already on screen. What it
    // is FOR is the ones the ordinary draw cannot show -- a body that has stepped out of the
    // pool into rock or dark and still carries the algae (glowTurns is set to 2 so the render
    // outlives the monster's own tick), and a body inside a smoke cloud, whose whole tile the
    // smoke branch suppresses (b792). So: skip a cell the player's light is currently reaching,
    // unless smoke is standing on it.
    // b826: ...and skip a body the render is deliberately hiding. This pass never asked
    // entityHidden, so a phosphor-lit invisible body -- the buried Seam Haunt, an invisible
    // boss, a dashing body mid-hop -- was drawn straight through its concealment by the one
    // draw in the file that did not go through the gate.
    // b827 (owner round-80 #13): "on an ascent run the ZOMG spawned with a blue 'Z' instead of
    // the front '/' because of the phosphorescent lantern probably." Exactly that: the pass
    // wrote gm.symbol at the ANCHOR, and a multi-cell bloon's anchor does not draw its symbol
    // -- it draws the front of a six-cell body (bloonBodyGlyphAt). One glowing ZOMG therefore
    // stamped a 'Z' over its own nose. It goes through entityGlyph now, like every other draw
    // in the file, and it paints the WHOLE footprint rather than one cell of it.
    for(int gi = 0; gi < dungeon.numMons; gi++) {
        const Monster& gm = dungeon.monsters[gi];
        if(gm.dead || gm.glowTurns <= 0 || gm.disguised) continue;
        if(entityHidden(dungeon, &gm)) continue; // b826
        int span = monsterIsBloon(gm) ? 3 : 0;   // b827: enough to cover a ZOMG's 2x3 any facing
        for(int gr = gm.row - span; gr <= gm.row + span; gr++) {
            for(int gc = gm.col - span; gc <= gm.col + span; gc++) {
                if(gr < 1 || gr > MAX_USE_ROW || gc < 1 || gc > MAX_USE_COL) continue;
                if(dungeon.map[gr][gc].entity != (Entity*) &gm) continue; // his cells, no other's
                // b825: already drawn in its own colour -- leave it alone.
                if(dungeon.player->visible[gr][gc].hardness == LIT_HARDNESS
                   && !inSmokeCloud(dungeon, gr, gc)) continue;
                attron(COLOR_PAIR(COLOR_CYAN));
                mvprintw(gr, gc, "%c", entityGlyph(&gm, gr, gc));
                attroff(COLOR_PAIR(COLOR_CYAN));
            }
        }
    }
    // The Glaive Lord's orbiters (batch 107): cyan sparks circle the player's figure on the
    // real-time clock (g_flashPhase advances on its own, so they keep spinning while the player
    // stands still -- same rig as the artifact flash, and b778 stopped the orbit JUMPING a random
    // number of positions on every step, which is what a repaint-counted phase did). They only
    // paint over open, unoccupied
    // floor: bodies and walls always win the cell -- and (b619, owner round-49 #9) a jewel-shard
    // flash wins too, so the time-based orbit never covers the Heart of the Ocean's blue glint.
    if(dungeon.player && dungeon.player->equipment[RANGED_SLOT].type != NONE
       && cleanName(dungeon.player->equipment[RANGED_SLOT].name) == "The Glaive Lord's Quartet") {
        // Batch 150 (owner): at FULL strength (four glaives), the orbit sweeps the DIAGONALS too
        // -- four sparks spaced evenly around the full eight-cell ring, so as they spin the set
        // alternates between the cardinal cross and the diagonal X (the diagonals b121 had dropped
        // as "ugly" are wanted back now that there are four to show). While the fourth glaive lies
        // afield (glaiveOut), it drops to THREE sparks on the cardinal cells only -- diagonals out.
        // (The halo still shaves all eight adjacent tiles regardless; this is only the spark path.)
        static const int RING8[8][2] = { {-1,0},{-1,1},{0,1},{1,1},{1,0},{1,-1},{0,-1},{-1,-1} };
        static const int RING4[4][2] = { {-1,0}, {0,1}, {1,0}, {0,-1} };
        attron(COLOR_PAIR(COLOR_GREEN));
        if(dungeon.player->glaiveOut) {
            for(int k = 0; k < 3; k++) {
                const int* off = RING4[(g_flashPhase / 2 + k) % 4];
                int rr = dungeon.player->row + off[0], cc = dungeon.player->col + off[1];
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if(dungeon.map[rr][cc].hardness != 0 || dungeon.map[rr][cc].entity) continue;
                if(shardCellFlashing(rr, cc)) continue; // b619 (owner round-49 #9): the shard flash wins
                mvaddch(rr, cc, '*');
            }
        } else {
            for(int k = 0; k < 4; k++) {
                const int* off = RING8[(g_flashPhase / 2 + 2 * k) % 8];
                int rr = dungeon.player->row + off[0], cc = dungeon.player->col + off[1];
                if(rr < 1 || rr > MAX_USE_ROW || cc < 1 || cc > MAX_USE_COL) continue;
                if(dungeon.map[rr][cc].hardness != 0 || dungeon.map[rr][cc].entity) continue;
                if(shardCellFlashing(rr, cc)) continue; // b619 (owner round-49 #9): a flashing shard
                                                        // shows THROUGH the orbit, never covered by a spark
                mvaddch(rr, cc, '*');
            }
        }
        attroff(COLOR_PAIR(COLOR_GREEN));
    }
    // Sturm's meteor telegraph (batch 139): while a strike is pending (guardState2 holds its
    // target, row*COLS+col+1), paint its blast footprint in reverse red so the player can step
    // clear before it lands. Only over cells they can actually see, and never over a body.
    if(dungeon.player) {
        for(int mi = 0; mi < dungeon.numMons; mi++) {
            const Monster& sm = dungeon.monsters[mi];
            if(sm.dead || sm.artifactKind != AK_STURM || sm.guardState2 == 0) continue;
            int tr = (sm.guardState2 - 1) / COLS, tc = (sm.guardState2 - 1) % COLS;
            attron(COLOR_PAIR(COLOR_RED) | A_REVERSE);
            for(int i = tr - STURM_METEOR_TELE_RADIUS; i <= tr + STURM_METEOR_TELE_RADIUS; i++)
                for(int j = tc - STURM_METEOR_TELE_RADIUS; j <= tc + STURM_METEOR_TELE_RADIUS; j++) {
                    if(i < 1 || i > MAX_USE_ROW || j < 1 || j > MAX_USE_COL) continue;
                    if(dungeon.player->visible[i][j].hardness != LIT_HARDNESS) continue;
                    if(dungeon.map[i][j].entity) continue; // keep bodies (and @) legible
                    mvaddch(i, j, (i == tr && j == tc) ? '*' : ':');
                }
            attroff(COLOR_PAIR(COLOR_RED) | A_REVERSE);
            break; // one Sturm per floor
        }
    }
    // b324: the One Ring's veil -- the WHOLE world view drains to gray while it holds:
    // bright (bold) gray where the player's light falls, dim gray for remembered fog. An
    // attribute sweep AFTER everything above has painted, so every branch (entities, items,
    // telegraphs, orbit sparks) flattens into the wraith-world without each needing to know.
    // (b341, owner: the '@' used to read REVERSED here -- it looked like a stray gray cursor
    // parked on the player. The '@' grays like everything else now.)
    int washPair = -1; // b646: the last wash applied, so the sidebar divider can follow it
    if(dungeon.player && dungeon.player->ringVeil) {
        washScreen(dungeon, fog, GRAY_PAIR);
        washPair = GRAY_PAIR;
    }
    // b564 (owner round-45 #27): while the reaper's shroud hides you, the whole world washes
    // WHITE -- a bright ghost-view the mirror of the Ring's gray veil. Signals the invisibility
    // window at a glance. b597 (owner round-47 #5): the jar of sand's FROZEN HEART freeze shares
    // the exact same white wash -- time stops, and the world pales the same bright way.
    if(dungeon.player && (dungeon.player->reaperTurns > 0 || dungeon.player->frozenHeartTurns > 0)) {
        washScreen(dungeon, fog, COLOR_WHITE);
        washPair = COLOR_WHITE;
    }
    drawSidebar(dungeon);
    // b646 (owner round-53): the map/sidebar divider is painted by drawSidebar, AFTER the
    // washes above -- so under the jar's freeze the whole world paled white and that one
    // rightmost column of '|' stayed blue. Re-wash the divider once the sidebar has drawn it.
    if(washPair >= 0) {
        for(int i = 1; i < ROWS - 1; i++) { mvchgat(i, SIDEBAR_DIV_COL, 1, A_BOLD, washPair, NULL); }
    }
    paintMessage(); // re-render the persistent status line erase() just wiped
    refresh();
}

// Traces one Bresenham ray from the player to (endX, endY), marking each cell it
// passes as lit until it runs out of vision range or hits rock.
static void rayCasting(Dungeon* d, int startX, int startY, int endX, int endY) {
    int dx = abs(endX - startX), dirX = startX < endX ? 1 : -1, dy = -abs(endY - startY), dirY = startY < endY ? 1 : -1;
    int err = dx + dy, e2;
    for(int steps = 0; steps <= d->player->visionDist; steps++) {
        if (startY >= 0 && startY < ROWS && startX >= 0 && startX < COLS) {
            d->player->visible[startY][startX] = init_cell(startY, startX, d->map[startY][startX].type,
                LIT_HARDNESS, d->map[startY][startX].entity);
        }
        if (d->map[startY][startX].hardness > 0 || (startX == endX && startY == endY)) break;

        e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            startX += dirX;
        }
        if (e2 <= dx) {
            err += dx;
            startY += dirY;
        }
    }
}

// The Wicked Lasers(R) Torch's ray rule (batch 108, owner: "instead of disrespecting
// stone entirely, it slightly pierces stone"): a Bresenham ray from (r0,c0) reaches
// (r1,c1) if it crosses at most WICKED_STONE_PIERCE solid cells on the way (the target
// cell included). Distance never matters -- a corridor shines to its very end -- and the
// beam runs a ray or two too wide for every corridor, bleeding into the walls that line
// it. Deep rock stays dark. Shared by the passive light (updateVisible) and the NOVA.
bool wickedRayReaches(const Dungeon* d, int r0, int c0, int r1, int c1) {
    int x = c0, y = r0;
    int dx = abs(c1 - c0), sx = c0 < c1 ? 1 : -1;
    int dy = -abs(r1 - r0), sy = r0 < r1 ? 1 : -1;
    int err = dx + dy;
    int bitten = 0; // solid cells the ray has chewed through so far
    while(!(x == c1 && y == r1)) {
        int e2 = 2 * err;
        if(e2 >= dy) { err += dy; x += sx; }
        if(e2 <= dx) { err += dx; y += sy; }
        if(y < 0 || y >= ROWS || x < 0 || x >= COLS) return false;
        if(d->map[y][x].hardness != 0 && ++bitten > WICKED_STONE_PIERCE) return false;
    }
    return true;
}

// Unoccluded straight line from a ground light at (r0,c0) to (r1,c1)? A local Bresenham
// mirror of the monster-vision trace (Render can't reach TurnSupport's clearLineOfSight --
// TurnInternal.hpp is the turn engine's private seam). Rock anywhere on the path blocks it.
static bool lightRayClear(const Dungeon* d, int r0, int c0, int r1, int c1) {
    int x = c0, y = r0;
    int dx = abs(c1 - c0), sx = c0 < c1 ? 1 : -1;
    int dy = -abs(r1 - r0), sy = r0 < r1 ? 1 : -1;
    int err = dx + dy;
    while(!(x == c1 && y == r1)) {
        int e2 = 2 * err;
        if(e2 >= dy) { err += dy; x += sx; }
        if(e2 <= dx) { err += dx; y += sy; }
        if(x == c1 && y == r1) break; // the endpoint itself may be a wall face -- still lit
        if(d->map[y][x].hardness != 0) return false;
    }
    return true;
}

void updateVisible(Dungeon* d) {
    // b217/b263: the table hides its '&' until the player's own light touches the cell.
    // Catch the frame their light first reaches it and call the discovery (one-shot: sets
    // tableFound, after which the '&' shows in remembered fog too). b263 no longer blanks
    // the cell, so this keys on tableFound, not a fog hole.
    bool tableDark = d->player->tableState == 1 && d->player->depth == d->player->tableDepth
                     && !d->player->tableFound;
    for(int i = 1; i < ROWS; i++) {
        for(int j = 1; j < COLS; j++) {
            if(d->player->visible[i][j].hardness != REMEMBERED_HARDNESS) {
                d->player->visible[i][j].hardness = d->map[i][j].hardness;
            }
        }
    }
    int sightDist = d->player->visionDist;
    int PCx = d->player->col;
    int PCy = d->player->row;

    if(hasWickedTorch(d->player)) {
        // The Wicked Lasers(R) Torch (batch 108 rework): raycast, not a radius fill. Every
        // ray runs INFINITELY far down open ground -- a corridor shines to its very end --
        // and bites WICKED_STONE_PIERCE cells into the rock that lines it (the beam is a
        // ray or two too wide for every corridor). Deep stone keeps its dark again.
        for(int ty = 0; ty < ROWS; ty++)
            for(int tx = 0; tx < COLS; tx++)
                if(wickedRayReaches(d, PCy, PCx, ty, tx))
                    d->player->visible[ty][tx] = init_cell(ty, tx, d->map[ty][tx].type,
                        LIT_HARDNESS, d->map[ty][tx].entity);
    } else {
        for (int dy = -sightDist; dy <= sightDist; dy++) {
            for (int dx = -sightDist; dx <= sightDist; dx++) {
                int tx = PCx + dx, ty = PCy + dy;
                if ((tx >= 0 && tx < COLS && ty >= 0 && ty < ROWS) && max(abs(dx), abs(dy)) <= sightDist) {
                    rayCasting(d, PCx, PCy, tx, ty);
                }
            }
        }
    }
    // Ground lights (batch 47): a light source lying on the floor keeps burning where it
    // lies -- its pool (its ATTR radius, walls occluding) is LIT for the player from any
    // DISTANCE (a glow in the dark carries), but never through rock (batch 52): each lit
    // cell also needs a clear ray from the PLAYER, the same occlusion rule as normal sight.
    // The same pool works both ways: a monster touching its border sees inside it (MonsterAI).
    for(int gr = 1; gr <= MAX_USE_ROW; gr++)
        for(int gc = 1; gc <= MAX_USE_COL; gc++) {
            const Item* it = d->map[gr][gc].item;
            if(!it || it->type != Light) continue;
            int rad = it->special.get_base();
            if(rad < 1) rad = 1;
            for(int ty = gr - rad; ty <= gr + rad; ty++)
                for(int tx = gc - rad; tx <= gc + rad; tx++) {
                    if(ty < 1 || ty > MAX_USE_ROW || tx < 1 || tx > MAX_USE_COL) continue;
                    if(!lightRayClear(d, gr, gc, ty, tx)) continue; // walls contain the glow
                    if(!lightRayClear(d, PCy, PCx, ty, tx)) continue; // ...and hide it from the player
                    d->player->visible[ty][tx] = init_cell(ty, tx, d->map[ty][tx].type,
                        LIT_HARDNESS, d->map[ty][tx].entity);
                }
        }
    // b663 (owner round-54): Meta Knight's ARENA, once the player has set foot in it, is lit
    // whole and stays lit -- torches around every wall of it. No dark corner to read a knife's
    // lane out of, and no unlighting it afterwards: the room is his mark on the floor whether
    // or not he is still standing in it. The bounds are grown by one so the walls light too.
    if(d->mkArenaEntered && d->mkArenaR0 >= 0) {
        for(int i = max(1, d->mkArenaR0 - 1); i <= min(MAX_USE_ROW, d->mkArenaR1 + 1); i++)
            for(int j = max(1, d->mkArenaC0 - 1); j <= min(MAX_USE_COL, d->mkArenaC1 + 1); j++)
                d->player->visible[i][j] = init_cell(i, j, d->map[i][j].type,
                    LIT_HARDNESS, d->map[i][j].entity);
    }
    d->player->visible[PCy][PCx] = init_cell(PCy, PCx, d->map[PCy][PCx].type, d->map[PCy][PCx].hardness, d->map[PCy][PCx].entity);
    if(tableDark
       && d->player->visible[d->player->tableRow][d->player->tableCol].hardness == LIT_HARDNESS) {
        d->player->tableFound = true; // b263: found for good -- the '&' now shows in fog too
        setMessageColor(COLOR_BLUE,
            "Your light falls on a strange table -- the runes along it pulse purple.");
        debugLogEvent("PIXI table discovered at d%d (%d,%d)", d->player->depth,
                      d->player->tableRow, d->player->tableCol);
    }
}

int showStartScreen() {
    clear();
    int row = 1;
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(row++, 18, "T H E   3 2 7   D U N G E O N");
    attroff(COLOR_PAIR(COLOR_YELLOW));
    row++;
    mvprintw(row++, 2, "Descend a monster-infested dungeon and slay every monster to win.");
    mvprintw(row++, 2, "Grab weapons, armor, food and ammo; equip your best gear; eat to heal;");
    mvprintw(row++, 2, "and fire ranged weapons to strike from afar. Deeper floors are deadlier,");
    mvprintw(row++, 2, "and death is permanent.");
    row++;
    attron(COLOR_PAIR(COLOR_CYAN));
    mvprintw(row++, 2, "MOVEMENT                     ACTIONS");
    attroff(COLOR_PAIR(COLOR_CYAN));
    mvprintw(row++, 2, "  7 8 9                      w use/equip    t unequip    r fire ranged");
    mvprintw(row++, 2, "  4 5 6   (5 or space        (eats food or  i inspect    l inspect monster");
    mvprintw(row++, 2, "  1 2 3     = wait)           wears gear)   d drop        x destroy");
    mvprintw(row++, 2, "                             A select ammo   < > take stairs   esc quit");
    mvprintw(row++, 2, "  (press ? in-game any time for the full controls list; q cancels a menu)");
    row++;
    mvprintw(row++, 2, "Your HP, stats, equipment, and inventory are always shown in the right sidebar.");
    mvprintw(row++, 2, "Tip: ranged weapons need ammo (artifacts never run out). Food restores HP.");
    row++;
    attron(COLOR_PAIR(COLOR_GREEN));
    mvprintw(row++, 2, "Press any key to begin your descent...   (q quits; --skip-intro skips this)");
    attroff(COLOR_PAIR(COLOR_GREEN));
    refresh();
    return getch();
}

// In-game controls reference, opened with '?' (lived on 'c' until b246 gave that to the
// up-stairs alias). Mirrors the title-screen key list so the
// player can look up the bindings any time without leaving their run. Blocks on a keypress.
void showControlsScreen() {
    clear();
    int row = 1;
    attron(COLOR_PAIR(COLOR_YELLOW));
    mvprintw(row++, 20, "C O N T R O L S");
    attroff(COLOR_PAIR(COLOR_YELLOW));
    row++;
    attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(row++, 2, "MOVEMENT"); attroff(COLOR_PAIR(COLOR_CYAN));
    mvprintw(row++, 2, "  7 8 9      Move or attack in 8 directions (numpad layout).");
    mvprintw(row++, 2, "  4 5 6      5 or space = wait one turn in place.");
    mvprintw(row++, 2, "  1 2 3");
    mvprintw(row++, 2, "  arrows     No numpad? Arrow keys move; Home/PgUp/End/PgDn take the");
    mvprintw(row++, 2, "             diagonals (they sit in the same corners they point to).");
    mvprintw(row++, 2, "  <  >       Take stairs up / down (while standing on them); c / v also work.");
    row++;
    attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(row++, 2, "CONTROLS"); attroff(COLOR_PAIR(COLOR_CYAN));
    mvprintw(row++, 2, "  w / u  Use or equip an item (eats food, wears gear)   t  Unequip an item");
    mvprintw(row++, 2, "  i      Inspect an item (';' in there looks at         d / /  Drop an item");
    mvprintw(row++, 2, "         something lying on the floor)");
    mvprintw(row++, 2, "  r / *  Fire ranged weapon                            x / .  Destroy an item");
    mvprintw(row++, 2, "  A      Select active ammo type");
    mvprintw(row++, 2, "  a      powerful abilities...");
    mvprintw(row++, 2, "  s      Off-hand/two-handed weapon action");
    mvprintw(row++, 2, "  l  Inspect a monster    (capital I/U/L still work)");
    row++;
    attron(COLOR_PAIR(COLOR_CYAN)); mvprintw(row++, 2, "OTHER"); attroff(COLOR_PAIR(COLOR_CYAN));
    mvprintw(row++, 2, "  q / -    Cancel or leave a menu.");
    mvprintw(row++, 2, "  y/Enter  Confirm a yes/no prompt.");
    if(debugRequested()) { // b833: the save states answer only under -d, so only -d lists them
        mvprintw(row++, 2, "  p / n    Save the whole game state / load the most recent save (testing).");
    }
    mvprintw(row++, 2, "  esc      Quit the game.");
    row++;
    attron(COLOR_PAIR(COLOR_GREEN));
    mvprintw(row++, 2, "Press any key to return to your descent...");
    attroff(COLOR_PAIR(COLOR_GREEN));
    refresh();
    getch();
}

// Renders one level's whole map (fog off) for the end-of-run recap. Reads a saved
// Cell grid rather than the active dungeon, so we can replay every floor visited.
static void drawMapSnapshot(const Cell mp[][COLS], int depth) {
    erase();
    for(int i = 0; i < ROWS; i++) {
        for(int j = 0; j <= MAX_USE_COL; j++) {
            if(i == 0 || i == ROWS - 1) { attron(COLOR_PAIR(COLOR_BLUE)); printw("-"); attroff(COLOR_PAIR(COLOR_BLUE)); continue; }
            if(j == 0)                  { attron(COLOR_PAIR(COLOR_BLUE)); printw("|"); attroff(COLOR_PAIR(COLOR_BLUE)); continue; }
            if(mp[i][j].entity) {
                Monster* ent = (Monster*) mp[i][j].entity;
                attron(COLOR_PAIR(ent->color)); printw("%c", ent->symbol); attroff(COLOR_PAIR(ent->color));
            } else if(mp[i][j].item) { // b205: the debug view shows prize pink too
                int ic = itemColor(mp[i][j].item);
                attron(COLOR_PAIR(ic)); printw("%c", mp[i][j].item->symbol); attroff(COLOR_PAIR(ic));
            } else {
                printw("%c", mp[i][j].type);
            }
        }
        printw("\n");
    }
    move(MESSAGE_ROW, 0); clrtobot();
    attron(COLOR_PAIR(COLOR_YELLOW));
    printw("Your descent... Layer %d", depth);
    attroff(COLOR_PAIR(COLOR_YELLOW));
    refresh();
}

void showEndScreen(const Dungeon& d, const char* outcome) {
    msgCoalesceEnd(); // b203: a scripted end mid-monster-phase still shows what was queued
    // Let the player page back and forth through the layers they actually CLEARED:
    // 6 = next, 4 = previous, any other key moves on to the results. Floors that were
    // never cleared (including one a death happened on) are omitted.
    int layers[MAX_DEPTH + 1]; int nL = 0;
    for(int depth = 1; depth <= MAX_DEPTH; depth++)
        if(d.levelCleared[depth]) layers[nL++] = depth;
    // b768 (owner round-67 #17): drop typed-ahead keys before each hold. playerDeath already
    // flushes before its own freeze, but a HELD movement key keeps repeating into the buffer --
    // the pager's first getch and the final one would each eat one and the recap would flicker
    // past. Every blocking hold in the end sequence starts from an empty buffer.
    flushinp();
    if(nL > 0) {
        int idx = 0;
        for(;;) {
            int dep = layers[idx];
            // the floor the run ended on is live in d.map; the rest are saved snapshots
            if(dep == d.player->depth) drawMapSnapshot(d.map, dep);
            else                       drawMapSnapshot(d.levels[dep].map, dep);
            move(MESSAGE_ROW, 0); clrtobot();
            attron(COLOR_PAIR(COLOR_CYAN));
            printw("Cleared layer %d   [%d/%d]   --  6 next, 4 prev, any other key for results",
                dep, idx + 1, nL);
            attroff(COLOR_PAIR(COLOR_CYAN));
            refresh();
            int k = getch();
            if(k == '6')      idx = (idx + 1) % nL;
            else if(k == '4') idx = (idx - 1 + nL) % nL;
            else break;
        }
    }
    drawDungeon(d, 0); // fog off: reveal the final floor behind the stats
    move(MESSAGE_ROW, 0); clrtobot();
    attron(COLOR_PAIR(COLOR_YELLOW));
    printw("%s\n", outcome);
    attroff(COLOR_PAIR(COLOR_YELLOW));
    printw("Monsters slain: %d | Gold: %d | Final HP: %d/%d | Layers cleared: %d\n",
        d.player->kills, d.player->gold, max(d.player->HP, 0), d.player->maxHP, d.layersCleared);
    printw("Press any key to exit.");
    refresh();
    flushinp(); // b768: as above -- the stats screen is the last thing shown, it must be READ
    getch();
}
