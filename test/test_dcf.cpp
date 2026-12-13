/*
 * DCF77 timestamp acceptance and the calibration guard in syncToDcf()
 */

#include "test.h"
#include "reference.h"
#include "../ClockLogic.h"


TEST (dcf_accepts_small_deviation) {
  CHECK_EQ (dcfTimeAccepted (0, 0), true);
  CHECK_EQ (dcfTimeAccepted (499, 100000), true);
  CHECK_EQ (dcfTimeAccepted (-499, 100000), true);
  CHECK_EQ (dcfTimeAccepted (500, 100000), false);
  CHECK_EQ (dcfTimeAccepted (-500, 100000), false);
}


TEST (dcf_accepts_consistent_large_deviation) {
  // after a cold start the clock is far off; two frames with the same offset are accepted
  CHECK_EQ (dcfTimeAccepted (3600000, 3600000), true);
  CHECK_EQ (dcfTimeAccepted (3600000, 3600499), true);
  CHECK_EQ (dcfTimeAccepted (3600000, 3600500), false);
  CHECK_EQ (dcfTimeAccepted (-3600000, -3599501), true);
  CHECK_EQ (dcfTimeAccepted (3600000, 0), false);  // first frame after a jump is rejected
}


TEST (dcf_delta_ms_is_exact) {
  CHECK_EQ (dcfDeltaMs (0, 0), (int64_t)0);
  CHECK_EQ (dcfDeltaMs (-1, 250), (int64_t)-750);
  CHECK_EQ (dcfDeltaMs (3600, 999), (int64_t)3600999);
  // beyond the int32 range: the old int32 "delta * 1000 + ms" overflowed here
  // (signed overflow, undefined behavior; it only worked because two consecutive
  // frames happened to wrap to the same value)
  CHECK_EQ (dcfDeltaMs (2147484, 0), (int64_t)2147484000);
  CHECK_EQ (dcfDeltaMs (INT32_MIN, 0), (int64_t)INT32_MIN * 1000);
  CHECK_EQ (dcfDeltaMs (INT32_MAX, 999), (int64_t)INT32_MAX * 1000 + 999);
}


TEST (dcf_cold_start_sync) {
  // after a cold start the clock shows 2001-01-01 00:00 UTC, DCF77 says 2026-12-14 17:02 UTC
  const int32_t bootTime = 978307200;    // 2001-01-01 00:00:00 UTC
  const int32_t dcfTime  = 1797267720;   // 2026-12-14 17:02:00 UTC
  int32_t sysTime = bootTime + 120;      // 2 min after power-up
  int64_t first  = dcfDeltaMs (sysTime - dcfTime, 30);
  int64_t second = dcfDeltaMs (sysTime + 60 - (dcfTime + 60), 35);  // next frame, 60 s later
  CHECK (first < -800000000000LL);                    // ~25 years
  CHECK_EQ (dcfTimeAccepted (first, 0), false);       // first frame: rejected
  CHECK_EQ (dcfTimeAccepted (second, first), true);   // second frame agrees: accepted
  // a second frame that disagrees by a second (e.g. a bit error that survived the parity check)
  int64_t bad = dcfDeltaMs (sysTime + 60 - (dcfTime + 61), 35);
  CHECK_EQ (dcfTimeAccepted (bad, first), false);
  // frames whose int32 values would wrap to the same number are still told apart
  int64_t wrapTwin = first + 4294967296LL;            // differs by 2^32 ms (~50 days)
  CHECK_EQ (dcfTimeAccepted (wrapTwin, first), false);
}


TEST (dcf_acceptance_matches_reference) {
  const int32_t values[] = { 0, 1, -1, 499, 500, 501, -499, -500, -501, 60000, -60000,
                             3600000, 3600499, 3600500, -3600000, 1000000000, -1000000000 };
  for (int32_t d : values) {
    for (int32_t last : values) {
      CHECK_EQ (dcfTimeAccepted (d, last), ref::dcfTimeAccepted (d, last));
    }
  }
}


TEST (calibration_guard) {
  CHECK_EQ (calibrationAllowed (0, 604800, false, false), true);   // weekly sync
  CHECK_EQ (calibrationAllowed (59, 1801, false, false), true);
  CHECK_EQ (calibrationAllowed (-59, 1801, false, false), true);
  CHECK_EQ (calibrationAllowed (60, 1801, false, false), false);   // offset too large
  CHECK_EQ (calibrationAllowed (-60, 1801, false, false), false);
  CHECK_EQ (calibrationAllowed (0, 1800, false, false), false);    // interval too short
  CHECK_EQ (calibrationAllowed (0, 604800, true, false), false);   // clock was set manually
  CHECK_EQ (calibrationAllowed (0, 604800, false, true), false);   // first sync after power-up
}


TEST (calibration_guard_matches_reference) {
  const int32_t deltas[] = { 0, 59, 60, -59, -60, 1000, -1000 };
  const int32_t since[]  = { 0, 1800, 1801, 604800, -1 };
  for (int32_t d : deltas)
    for (int32_t t : since)
      for (int m = 0; m <= 1; m++)
        for (int c = 0; c <= 1; c++)
          CHECK_EQ (calibrationAllowed (d, t, m, c), ref::calibrationAllowed (d, t, m, c));
}
