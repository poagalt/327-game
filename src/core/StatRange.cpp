#include <cstdlib>
#include <cstdio>

#include "StatRange.hpp"
#include "GeneralUtil.hpp"

// One uniform draw. generateValue(lo, hi) is the game's single RNG entry point, so a stat
// roll costs exactly one number from the stream (the old dice class burned one per die).
int StatRange::roll(void) const
{
  if (spread == 0) {
    return base;
  }
  return spread > 0 ? base + generateValue(0, spread)
                    : base + generateValue(spread, 0);
}

// The middle of the range, floored (a 2..3 stat averages 2) so integer readouts match the
// old dice expectation, which floored the same way.
int StatRange::avg(void) const
{
  int sum = base + base + spread;
  return sum >= 0 ? sum / 2 : (sum - 1) / 2;
}

std::string StatRange::text() const
{
  char buf[32];
  if (spread == 0) {
    snprintf(buf, sizeof(buf), "%d", base);
  } else {
    snprintf(buf, sizeof(buf), "%d..%d", lo(), hi());
  }
  return std::string(buf);
}

StatRange makeStat(const std::string& spec)
{
  size_t dot = spec.find("..");
  if (dot == std::string::npos) {
    return StatRange(atoi(spec.c_str()), 0); // a bare "N" is a fixed stat
  }
  int lo = atoi(spec.substr(0, dot).c_str());
  int hi = atoi(spec.substr(dot + 2).c_str());
  return StatRange(lo, hi - lo); // "10..4" would simply run downward; the catalogs never do
}
