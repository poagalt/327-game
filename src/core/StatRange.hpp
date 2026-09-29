#ifndef STATRANGE_H
#define STATRANGE_H

# include <stdint.h>
# include <string>

// b622 (owner round-50 #3: "remove dice in favor of a simpler random number generation
// method"). Every stat in the catalogs -- an item's damage/accuracy/evasion/defense/weight/
// speed/special/value, a monster's speed/HP/damage/dodge/accuracy -- is a plain RANGE now:
// one uniform draw between two numbers, no dice count, no sides, no "base+NdS" arithmetic to
// do in your head. The catalogs spell the range out ("9..41" is nine to forty-one; a bare
// "12" is a fixed twelve), so hand-tuning is reading the number you want and writing it.
//
// The ranges the migration produced keep every stat's OLD MEAN exactly (a uniform draw over
// [base+N, base+N*S] has the same average as base+NdS), so the conversion itself moved no
// balance -- it only widened the shape of the draw a little for multi-die stats.
//
// WHICH STATS ROLL (owner: "the random portion of each stat is re-rolled per interaction,
// except for weight"): damage, accuracy, evasion and defense draw fresh EVERY interaction --
// each swing, each shot, each blow taken. WEIGHT and SPEED are flat (the catalog stores them
// as fixed values): they are carried and marched with continuously, not rolled at a moment.
// VALUE reads its average, so a price never shifts under the player between two looks at it.
// Everything the UI previews -- the if-equipped deltas, the sidebar totals, the inspect
// panel -- shows avg(), the middle of the range.
class StatRange {
 private:
  int32_t base;   // the guaranteed part: the low end of the range
  int32_t spread; // how far the draw can run past it (0 = fixed; negative runs DOWNWARD --
                  // dubious food's "-35..10" heals badly or hurts)
 public:
  StatRange() : base(0), spread(0) {}
  StatRange(int32_t base, int32_t spread) : base(base), spread(spread) {}
  // The one draw. base + a uniform value in [0, spread] (or [spread, 0] when it runs down).
  int roll(void) const;
  // The middle of the range -- what every readout shows, and what the placement/value math
  // prices an item by. Floors on a half (a 2..3 stat averages 2), matching the old dice
  // expectation's integer division.
  int avg(void) const;
  int lo(void) const { return spread >= 0 ? base : base + spread; }
  int hi(void) const { return spread >= 0 ? base + spread : base; }
  inline void set_base(int32_t b) { base = b; }
  inline void set_spread(int32_t s) { spread = s; }
  inline int32_t get_base() const { return base; }     // the flat, always-there part
  inline int32_t get_spread() const { return spread; } // 0 for a fixed stat
  std::string text() const; // "9..41" or "12" -- debug dumps and the inspect panel
};

// Parses the catalog notation: "lo..hi" (a range) or "N" (a fixed value). Anything
// unparseable reads as a flat 0.
StatRange makeStat(const std::string& spec);

#endif
