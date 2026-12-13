/*
 * EU daylight saving time: rule, status update and the hourly guard in loop()
 */

#include <vector>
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
              bool refChanged = ref::dstAutoAdjustEU (refActive, s, &tm);
              bool newChanged = dstUpdateEU (&newActive, true, y, m, d, h, tz);
              CHECK_EQ (newActive, refActive);
              CHECK_EQ (newChanged, refChanged);
            }
            if (tz >= 0 && tz <= 2) {
              bool expected = false;
              ref::dstAutoAdjustEU (expected, s, &tm);
              CHECK_EQ (dstActiveEU (y, m, d, h, tz), expected);
            }
          }
        }
      }
    }
  }
  test::maxReportsPerTest = 10;
}


TEST (dst_disabled_or_unsupported_zone_keeps_state) {
  for (int initial = 0; initial <= 1; initial++) {
    bool active = initial;
    CHECK_EQ (dstUpdateEU (&active, false, 2026, 6, 15, 12, 1), false);  // auto DST off, July
    CHECK_EQ (active, (bool)initial);
    CHECK_EQ (dstUpdateEU (&active, true, 2026, 6, 15, 12, -1), false);  // UTC-1
    CHECK_EQ (active, (bool)initial);
    CHECK_EQ (dstUpdateEU (&active, true, 2026, 6, 15, 12, 3), false);   // UTC+3
    CHECK_EQ (active, (bool)initial);
  }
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
 * The other DST tests compare against the original firmware code, which
 * would agree with itself if the rule were wrong; this one would not.
 *
 * dstActiveEU() gets the local time as the clock shows it at the change of
 * an hour, i.e. still with the DST status of the previous hour (in March the
 * standard time hour, in October the daylight time hour). For every UTC hour
 * 2000-2099 the test builds that local time and expects the tzdata status.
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
    struct tm truth, shown;
    localtime_r (&start, &truth);
    bool prevDst = truth.tm_isdst > 0;
    int changes = 0;

    for (time_t t = start; t < end; t += 3600) {
      localtime_r (&t, &truth);
      bool dst = truth.tm_isdst > 0;
      CHECK_EQ (truth.tm_gmtoff, (long)(tz + dst) * 3600);  // the zone matches the time zone setting
      time_t local = t + (tz + prevDst) * 3600;              // what the clock shows at this hour change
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


/*
 * Simulates the firmware clock hour by hour through a whole year.
 * The firmware derives the local time from UTC with the current DST status
 * and runs the DST handler whenever the local hour changes. A DST change
 * moves the local hour immediately, which the firmware notices as another
 * hour change on its next second tick; the simulation repeats until stable.
 */
struct SimClock {
  int8_t   tz;
  bool     autoDst;
  bool     dstActive   = false;
  bool     dstAdjusted = false;
  bool     refActive   = false;
  bool     refAdjusted = false;
  int      lastHour    = -1;
  int      changes     = 0;

  struct Local { uint16_t year; uint8_t month, mday, hour; };

  // UTC hours since 2026-01-01 00:00 to a local date
  static Local toLocal (long hours) {
    Local l;
    l.year = 2026;
    long day = hours / 24;
    l.hour = (uint8_t)(hours % 24);
    l.month = 0;
    if (day < 0) { l.year = 2025; l.month = 11; l.mday = (uint8_t)(31 + day + 1); return l; }
    while (day >= monthLength (l.year, l.month)) {
      day -= monthLength (l.year, l.month);
      if (++l.month == 12) { l.month = 0; l.year++; }
    }
    l.mday = (uint8_t)(day + 1);
    return l;
  }

  Local local (long utcHours) const { return toLocal (utcHours + tz + (dstActive ? 1 : 0)); }

  // Process one UTC hour; returns the settled local hour
  int step (long utcHours) {
    for (int guard = 0; guard < 4; guard++) {
      Local l = local (utcHours);
      if (l.hour == lastHour) break;
      ref::Settings_t s = {};
      s.timeZone   = tz;
      s.dstEnabled = autoDst ? 2 : 0;
      ref::LocalTm_t tm = { l.year - 1900, l.month, l.mday, l.hour };
      ref::loopDstOnHourChange (refAdjusted, refActive, s, &tm, l.hour);
      if (dstOnHourChange (&dstActive, &dstAdjusted, autoDst, l.year, l.month, l.mday, l.hour, tz)) changes++;
      CHECK_EQ (dstActive, refActive);
      CHECK_EQ (dstAdjusted, refAdjusted);
      lastHour = l.hour;
    }
    return local (utcHours).hour;
  }
};

static long utcHour (uint8_t month, uint8_t mday, uint8_t hour) {
  long h = 0;
  for (uint8_t m = 0; m < month; m++) h += monthLength (2026, m) * 24;
  return h + (mday - 1) * 24 + hour;
}


TEST (dst_guard_matches_reference_whole_year) {
  for (int8_t tz = 0; tz <= 2; tz++) {
    for (int autoDst = 0; autoDst <= 1; autoDst++) {
      SimClock c;
      c.tz = tz;
      c.autoDst = autoDst;
      for (long h = 0; h < 365 * 24; h++) c.step (h);
      CHECK_EQ (c.changes, autoDst ? 2 : 0);  // exactly one change in March and one in October
    }
  }
}


TEST (dst_autumn_repeats_hour_2_without_flip_back) {
  for (int8_t tz = 0; tz <= 2; tz++) {
    SimClock c;
    c.tz = tz;
    c.autoDst = true;
    long start = utcHour (9, 24, 0);           // 2026-10-24 00:00 UTC
    for (long h = 0; h < start; h++) c.step (h);
    std::vector<int> seen;
    for (long h = start; h < start + 48; h++) seen.push_back (c.step (h));
    // the local hour advances by one every hour, except for exactly one repeated hour
    int repeats = 0;
    for (size_t i = 1; i < seen.size (); i++) {
      if (seen[i] == seen[i - 1]) repeats++;
      else CHECK_EQ (seen[i], (seen[i - 1] + 1) % 24);
    }
    CHECK_EQ (repeats, 1);
    CHECK_EQ (c.dstActive, false);
    CHECK_EQ (c.changes, 2);  // March and October only, no flip-back
  }
  // tz 1 exact sequence around the change: 00 01 02 (CEST) 02 03 04 (CET)
  SimClock c;
  c.tz = 1;
  c.autoDst = true;
  long start = utcHour (9, 24, 22);
  for (long h = 0; h < start; h++) c.step (h);
  const int expected[] = { 0, 1, 2, 2, 3, 4 };
  for (int i = 0; i < 6; i++) CHECK_EQ (c.step (start + i), expected[i]);
}


TEST (dst_spring_skips_hour_2) {
  SimClock c;
  c.tz = 1;
  c.autoDst = true;
  long start = utcHour (2, 28, 23);          // 2026-03-28 23:00 UTC = 03-29 00:00 CET
  for (long h = 0; h < start; h++) c.step (h);
  const int expected[] = { 0, 1, 3, 4, 5 };
  for (int i = 0; i < 5; i++) CHECK_EQ (c.step (start + i), expected[i]);
  CHECK_EQ (c.dstActive, true);
}


TEST (dst_guard_resets_at_midnight) {
  bool active = true, adjusted = true;
  CHECK_EQ (dstOnHourChange (&active, &adjusted, true, 2026, 9, 25, 5, 1), false);
  CHECK_EQ (adjusted, true);                      // still suspended
  CHECK_EQ (dstOnHourChange (&active, &adjusted, true, 2026, 9, 26, 0, 1), false);
  CHECK_EQ (adjusted, false);                     // re-armed at 00:00, no evaluation yet
  CHECK_EQ (active, true);
  CHECK_EQ (dstOnHourChange (&active, &adjusted, true, 2026, 9, 26, 1, 1), true);
  CHECK_EQ (active, false);                       // evaluated at 01:00
}
