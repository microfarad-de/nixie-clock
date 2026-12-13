/*
 * Crystal drift calibration: calibrationDrift() as used by timerCalibrate()
 */

#include "test.h"
#include "../ClockLogic.h"

static const int32_t DIVIDER = 64;       // TIMER1_DIVIDER
static const int32_t WEEK    = 604800;   // weekly DCF77 sync interval in seconds


TEST (drift_zero_offset) {
  CHECK_EQ (calibrationDrift (0, WEEK, DIVIDER), 0);
  CHECK_EQ (calibrationDrift (0, 1801, DIVIDER), 0);
}


TEST (drift_realistic_values) {
  // timerPeriod is 1 s * 1e6 * DIVIDER; drift = offset ppm of 64e6
  CHECK_EQ (calibrationDrift (100, WEEK, DIVIDER), 10);     // 0.165 ppm, truncated
  CHECK_EQ (calibrationDrift (-100, WEEK, DIVIDER), -10);   // truncation towards zero
  CHECK_EQ (calibrationDrift (6048, WEEK, DIVIDER), 640);   // exactly 10 ppm
  CHECK_EQ (calibrationDrift (-6048, WEEK, DIVIDER), -640);
}


TEST (drift_overflow_regression) {
  // Before fae7b73 the product timeOffsetMs * 1000 * 64 was computed in int32_t and
  // overflowed above ~33.5 s: 50 s over one week gave -1810 instead of 5291.
  CHECK_EQ (calibrationDrift (50000, WEEK, DIVIDER), 5291);
  CHECK_EQ (calibrationDrift (-50000, WEEK, DIVIDER), -5291);
  CHECK_EQ (calibrationDrift (33554, WEEK, DIVIDER), 3550);  // just below the old overflow point
  CHECK_EQ (calibrationDrift (33555, WEEK, DIVIDER), 3550);  // just above it
}


TEST (drift_extremes_allowed_by_guard) {
  // calibrationAllowed() permits |delta| < 60 s and an interval > 1800 s
  CHECK_EQ (calibrationDrift (59999, 1801, DIVIDER), 2132113);
  CHECK_EQ (calibrationDrift (-59999, 1801, DIVIDER), -2132113);
}


TEST (drift_sign_corrects_the_clock) {
  // system clock ahead of DCF77 (positive offset) -> longer timer period -> clock slows down
  CHECK (calibrationDrift (1000, WEEK, DIVIDER) > 0);
  CHECK (calibrationDrift (-1000, WEEK, DIVIDER) < 0);
}
