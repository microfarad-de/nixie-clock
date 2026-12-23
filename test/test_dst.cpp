/*
 * EU daylight saving time: the rule for local time (manual setting) and for UTC
 */

#include <string>
#include <ctime>
#include <cstdlib>
#include "test.h"
#include "reference.h"
#include "../ClockLogic.h"


static uint8_t monthLength (uint16_t year, uint8_t month) {
  static const uint8_t dim[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
  return dim[month] + (month == 1 && isLeapYear (year));
}


TEST (dst_rule_matches_reference_2000_2099) {
  test::maxReportsPerTest = 5;
  for (int8_t tz = -1; tz <= 3; tz++) {
    ref::Settings_t s = {};
    s.timeZone   = tz;
    s.dstEnabled = 2;
    for (uint16_t y = 2000; y < 2100; y++) {
      for (uint8_t m = 0; m < 12; m++) {
        for (uint8_t d = 1; d <= monthLength (y, m); d++) {
          for (uint8_t h = 0; h < 24; h++) {
            ref::LocalTm_t tm = { y - 1900, m, d, h };
            for (int initial = 0; initial <= 1; initial++) {
              bool refActive = initial, newActive = initial;
              ref::dstAutoAdjustEU (refActive, s, &tm);
              if (dstAutoEU (2, tz)) newActive = dstActiveEU (y, m, d, h, tz);
              CHECK_EQ (newActive, refActive);
            }
          }
        }
      }
    }
  }
  test::maxReportsPerTest = 10;
}


TEST (dst_auto_only_when_enabled_in_eu_zones) {
  for (int tz = -11; tz <= 14; tz++) {
    CHECK_EQ (dstAutoEU (0, tz), false);
    CHECK_EQ (dstAutoEU (1, tz), false);
    CHECK_EQ (dstAutoEU (2, tz), tz >= 0 && tz <= 2);
  }
}


TEST (dst_utc_transition_hours) {
  // last Sundays 2026: March 29, October 25, both at 01:00 UTC
  CHECK_EQ (dstActiveUtcEU (2026, 2, 28, 23), false);
  CHECK_EQ (dstActiveUtcEU (2026, 2, 29, 0), false);
  CHECK_EQ (dstActiveUtcEU (2026, 2, 29, 1), true);
  CHECK_EQ (dstActiveUtcEU (2026, 9, 24, 23), true);
  CHECK_EQ (dstActiveUtcEU (2026, 9, 25, 0), true);
  CHECK_EQ (dstActiveUtcEU (2026, 9, 25, 1), false);
  CHECK_EQ (dstActiveUtcEU (2026, 9, 25, 23), false);
}


TEST (dst_transition_hours) {
  // last Sundays 2026: March 29, October 25
  for (int8_t tz = 0; tz <= 2; tz++) {
    // March: DST starts at 01:00 UTC, local hour counted in standard time
    CHECK_EQ (dstActiveEU (2026, 2, 29, 0 + tz, tz), false);
    CHECK_EQ (dstActiveEU (2026, 2, 29, 1 + tz, tz), true);
    CHECK_EQ (dstActiveEU (2026, 2, 28, 23, tz), false);
    CHECK_EQ (dstActiveEU (2026, 2, 30, 0, tz), true);
    // October: DST ends at 01:00 UTC, local hour counted in daylight time
    CHECK_EQ (dstActiveEU (2026, 9, 25, 1 + tz, tz), true);
    CHECK_EQ (dstActiveEU (2026, 9, 25, 2 + tz, tz), false);
    CHECK_EQ (dstActiveEU (2026, 9, 24, 23, tz), true);
    CHECK_EQ (dstActiveEU (2026, 9, 26, 0, tz), false);
  }
  // whole months
  CHECK_EQ (dstActiveEU (2026, 1, 28, 12, 1), false);  // February
  CHECK_EQ (dstActiveEU (2026, 3,  1,  0, 1), true);   // April
  CHECK_EQ (dstActiveEU (2026, 8, 30, 23, 1), true);   // September
  CHECK_EQ (dstActiveEU (2026, 10, 1,  0, 1), false);  // November
}


/*
 * Independent oracle: the host's time zone database (tzdata, via localtime_r)
 * for the EU zones with standard offset 0, 1, 2 (London, Berlin, Helsinki).
 * The reference test compares against the original firmware code, which would
 * agree with itself if the rule were wrong; this one would not.
 *
 * For every UTC hour 2000-2099, dstActiveUtcEU() must give the tzdata status,
 * and so must dstActiveEU() for the local time with the DST status of the
 * previous hour (in March the standard time hour, in October the daylight
 * time hour).
 */
TEST (dst_rule_matches_tz_database_2000_2099) {
  static const char *zones[3] = { "Europe/London", "Europe/Berlin", "Europe/Helsinki" };
  const char *oldTz = getenv ("TZ");
  std::string savedTz = oldTz ? oldTz : "";

  for (int8_t tz = 0; tz <= 2; tz++) {
    setenv ("TZ", zones[tz], 1);
    tzset ();
    const time_t start = 946684800;   // 2000-01-01 00:00 UTC
    const time_t end   = 4102444800;  // 2100-01-01 00:00 UTC
    struct tm truth, utc, shown;
    localtime_r (&start, &truth);
    bool prevDst = truth.tm_isdst > 0;
    int changes = 0;

    for (time_t t = start; t < end; t += 3600) {
      localtime_r (&t, &truth);
      bool dst = truth.tm_isdst > 0;
      CHECK_EQ (truth.tm_gmtoff, (long)(tz + dst) * 3600);  // the zone matches the time zone setting
      gmtime_r (&t, &utc);
      CHECK_EQ (dstActiveUtcEU (utc.tm_year + 1900, utc.tm_mon, utc.tm_mday, utc.tm_hour), dst);
      time_t local = t + (tz + prevDst) * 3600;
      gmtime_r (&local, &shown);
      CHECK_EQ (dstActiveEU (shown.tm_year + 1900, shown.tm_mon, shown.tm_mday, shown.tm_hour, tz), dst);
      if (dst != prevDst) changes++;
      prevDst = dst;
    }
    CHECK_EQ (changes, 200);  // two changes a year
  }

  if (oldTz) setenv ("TZ", savedTz.c_str (), 1);
  else       unsetenv ("TZ");
  tzset ();
}
