/*
 * Screen blanking: blankWindow() and the combined condition in loop()
 */

#include "test.h"
#include "reference.h"
#include "../ClockLogic.h"


// The blanking condition in loop(), written with blankWindow() as in nixie-clock.ino
static bool loopBlankingCondition (const ref::Settings_t &s, bool cppEffectEnabled, int8_t hour, int8_t wday) {
  return s.blankScreenMode == 4 ||
       ( ( blankWindow (s.blankScreenMode,  s.blankScreenStartHr,  s.blankScreenFinishHr,  hour, wday) ||
           blankWindow (s.blankScreenMode2, s.blankScreenStartHr2, s.blankScreenFinishHr2, hour, wday) )
         && !cppEffectEnabled
       );
}


TEST (blanking_matches_reference_single_profile_exhaustive) {
  test::maxReportsPerTest = 5;
  // modes beyond the settings range (5, 255) must count as off
  const uint8_t modes[] = { 0, 1, 2, 3, 4, 5, 255 };
  for (uint8_t mode : modes) {
    for (uint8_t start = 0; start < 24; start++) {
      for (uint8_t finish = 0; finish < 24; finish++) {
        for (int8_t hour = 0; hour < 24; hour++) {
          for (int8_t wday = 0; wday < 7; wday++) {
            for (int cpp = 0; cpp <= 1; cpp++) {
              ref::Settings_t s = {};
              // profile 1 under test, profile 2 off
              s.blankScreenMode = mode; s.blankScreenStartHr = start; s.blankScreenFinishHr = finish;
              CHECK_EQ (loopBlankingCondition (s, cpp, hour, wday), ref::blankingCondition (s, cpp, hour, wday));
              // profile 2 under test, profile 1 off (profile 2 has no permanent mode 4)
              ref::Settings_t s2 = {};
              s2.blankScreenMode2 = mode; s2.blankScreenStartHr2 = start; s2.blankScreenFinishHr2 = finish;
              CHECK_EQ (loopBlankingCondition (s2, cpp, hour, wday), ref::blankingCondition (s2, cpp, hour, wday));
            }
          }
        }
      }
    }
  }
  test::maxReportsPerTest = 10;
}


TEST (blanking_matches_reference_both_profiles_random) {
  uint32_t seed = 12345;  // fixed seed: reproducible
  auto rnd = [&seed] (uint32_t n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; };
  for (int i = 0; i < 2000000; i++) {
    ref::Settings_t s = {};
    s.blankScreenMode      = rnd (5);
    s.blankScreenStartHr   = rnd (24);
    s.blankScreenFinishHr  = rnd (24);
    s.blankScreenMode2     = rnd (4);
    s.blankScreenStartHr2  = rnd (24);
    s.blankScreenFinishHr2 = rnd (24);
    bool cpp    = rnd (2);
    int8_t hour = rnd (24);
    int8_t wday = rnd (7);
    CHECK_EQ (loopBlankingCondition (s, cpp, hour, wday), ref::blankingCondition (s, cpp, hour, wday));
  }
}


TEST (blanking_named_cases) {
  // wday: 0 = Sunday, 1 = Monday, 6 = Saturday
  CHECK_EQ (blankWindow (1, 22, 6, 23, 3), true);    // overnight window, before midnight
  CHECK_EQ (blankWindow (1, 22, 6,  5, 3), true);    // overnight window, after midnight
  CHECK_EQ (blankWindow (1, 22, 6,  6, 3), false);   // finish hour is not blanked
  CHECK_EQ (blankWindow (1, 22, 6, 21, 3), false);
  CHECK_EQ (blankWindow (1,  8, 8, 13, 3), true);    // start == finish: whole day
  CHECK_EQ (blankWindow (2,  8, 17, 10, 1), true);   // weekdays: Monday
  CHECK_EQ (blankWindow (2,  8, 17, 10, 6), false);  // weekdays: Saturday
  CHECK_EQ (blankWindow (3,  8, 17, 10, 0), true);   // weekends: Sunday
  CHECK_EQ (blankWindow (3,  8, 17, 10, 5), false);  // weekends: Friday
  CHECK_EQ (blankWindow (0,  8, 17, 10, 1), false);  // off
  CHECK_EQ (blankWindow (4,  8, 17, 10, 1), false);  // permanent mode is handled by loop(), not here
}


TEST (blanking_default_settings) {
  // defaults from SettingsLut: profile 1 weekdays 08-17, profile 2 every day 02-05
  ref::Settings_t s = {};
  s.blankScreenMode  = 2; s.blankScreenStartHr  = 8; s.blankScreenFinishHr  = 17;
  s.blankScreenMode2 = 1; s.blankScreenStartHr2 = 2; s.blankScreenFinishHr2 = 5;
  CHECK_EQ (loopBlankingCondition (s, false,  9, 1), true);   // Monday 09:00
  CHECK_EQ (loopBlankingCondition (s, false,  9, 6), false);  // Saturday 09:00
  CHECK_EQ (loopBlankingCondition (s, false,  3, 6), true);   // Saturday 03:00 (profile 2)
  CHECK_EQ (loopBlankingCondition (s, true,   3, 6), false);  // cathode poisoning prevention overrides
  CHECK_EQ (loopBlankingCondition (s, false, 17, 1), false);
}
