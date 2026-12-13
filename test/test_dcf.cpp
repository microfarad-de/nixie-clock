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
