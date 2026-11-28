#ifndef MONSTERAI_H
#define MONSTERAI_H
#include "MapComponents.hpp"

// Returns the cell a monster will try to move into this turn, chosen from its
// traits (erratic / telepathic / intelligent / tunneling) and line of sight.
Cell calculateNextCell(const Monster& m, const Dungeon& d);

// True when the monster has line of sight to the player (same room, or an unblocked
// Bresenham ray within its vision range). The REFLEX opening lunge gates on this.
bool monsterSeesPlayer(const Monster& m, const Dungeon& d);

// Updates one monster's "aware" (hostile) state for this turn: an unmasked player is noticed
// instantly on sight (red '!' alert + notice sound on the transition). While the player wears
// Majora's Mask, sight alone never reveals them -- only the player's own attacks can, on a
// MASK_NOTICE_PERMILLE roll (see applyMaskSneak). Losing sight of the player resets a monster to
// unaware. Call once when the monster acts.
void updateMonsterAwareness(Monster& m, Dungeon& d);

// b777 (owner round-71 #1): "if a monster is displaying the red '!' for notice, it reverts to its
// normal character as soon as it moves... if the player moves while the monster is still displaying
// that notice sign it cancels so they can see what the monster is." The alert is a MOMENT, not a
// state: it announces the instant a body noticed you and then gets out of the way of the sprite.
// Two cancels, and they are two because there are two clocks -- the flashed body taking its NEXT
// action (clearNoticeFlash, from the one seam every monster event funnels through), and the player
// taking ANY action at all (clearAllNoticeFlashes, from takePlayerInput's action seam). Without the
// second one a '!' painted just before the player's turn simply sits there, because the screen is
// not repainted again while getch blocks. Never touches questionFlashUntil -- the masked '?' is a
// different tell with a different life.
void clearNoticeFlash(Monster& m);
void clearAllNoticeFlashes(Dungeon& d);

// Majora's Mask reveal-on-attack: call ONCE per player attack action. While the player is masked,
// every monster that can see them (not just the struck target) and isn't already hostile rolls a
// MASK_NOTICE_PERMILLE chance to turn aware. No-op when the player isn't masked.
// b330: silentSteel=true (a thrown knife) skips the WHOLE commotion -- smoke, mask, veil.
void maskAttackReveal(Dungeon& d, bool silentSteel = false);

// b512 (owner round-40): a REFLEX monster's flat arrow-dodge against a masked player breaks
// its own cover -- reading an arrow well enough to flow around it means it just placed exactly
// where the shooter stands. Call at every REFLEX-arrow-dodge site right after the dodge lands;
// a no-op unless the player is actually masked and this monster hadn't already noticed.
void reflexArrowDodgeReveal(Dungeon& d, Monster& m);

// b678 (owner round-56 #5): the Witch-King's cowardice ends when no thrall is left to hide
// behind, or when he senses (telepathically, floor-wide) the player engaged with one. A thrall
// is a live mind he holds (preBentSpeed > 0); "engaged" is contact. Read by TurnHandler, which
// latches his guardState to 2 -- COMMITTED -- and holds him aware from anywhere on the map.
bool wraithThrallStands(const Dungeon& d);
bool wraithThrallEngaged(const Dungeon& d);

// b676 (owner round-56 #3): true for the one club the reaper's shroud cannot blind -- the
// Witch-King of Angmar and, while he stands, every mind he has bent. Read by the awareness
// gate, the movement gate, and the shroud's own grant (which spares them the blanket unaware).
// b838: Mewtwo belongs to it too (monsterSeesInvisible).
bool monsterPiercesShroud(const Monster& m, const Dungeon& d);

// b838 (owner round-81 #5): Mewtwo sees through EVERY invisibility the player can wear -- Majora's
// Mask, the reaper's shroud, the One Ring's veil and its deep layer. One predicate, asked by each
// invisibility's own gate (the mask/shroud piercer lists, the veil's awareness/movement/attack
// gates, the deep veil's wipe). NOT a smoke bomb (a blind, not invisibility) or flight (the flier
// is out of reach, not unseen).
bool monsterSeesInvisible(const Monster& m);
// b324/b838: can this monster PLACE the veiled player -- the b324 pin (knowsVeiled, earned by the
// player's own strike), or a mind that sees through the veil? What the veil's movement, melee and
// archer gates ask.
bool monsterPlacesVeiled(const Monster& m);

#endif
