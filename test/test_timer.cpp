/*
 * Timer period fractions: timerFraction() as used by timerCalculate()
 */

#include "test.h"
#include "reference.h"
#include "../ClockLogic.h"

static const uint32_t TIMER1_DIVIDER = 64;
static const uint32_t TIMER2_DIVIDER = 40;
static const uint32_t DEFAULT_PERIOD = 1000000 * TIMER1_DIVIDER;
static const uint32_t MIN_PERIOD     = DEFAULT_PERIOD - DEFAULT_PERIOD / 100;
static const uint32_t MAX_PERIOD     = DEFAULT_PERIOD + DEFAULT_PERIOD / 100;


static void checkProperties (uint32_t period, uint32_t step, uint32_t divider) {
  TimerFraction_s tf = timerFraction (period, step, divider);
  CHECK_EQ (tf.low * divider + tf.fh * divider + tf.fl, period);  // nothing lost
  CHECK_EQ (tf.high - tf.low, step);
  CHECK (tf.fh < step);
  CHECK (tf.fl < divider);
  CHECK_EQ (tf.low % step, 0u);

  uint32_t fh, fl, low, high;
  ref::timerCalculate (period, step, divider, fh, fl, low, high);
  CHECK_EQ (tf.fh, fh);
  CHECK_EQ (tf.fl, fl);
  CHECK_EQ (tf.low, low);
  CHECK_EQ (tf.high, high);
}


TEST (timer1_fraction_properties) {
  const uint32_t steps[] = { 1, 4, 8, 16, 64 };
  const uint32_t periods[] = { DEFAULT_PERIOD, MIN_PERIOD, MAX_PERIOD, DEFAULT_PERIOD + 1,
                               DEFAULT_PERIOD - 1, DEFAULT_PERIOD + 5291, DEFAULT_PERIOD - 12345 };
  for (uint32_t step : steps)
    for (uint32_t period : periods)
      checkProperties (period, step, TIMER1_DIVIDER);
}


TEST (timer2_fraction_properties) {
  // Timer2 runs at Timer1 period / 40 (25 ms), its period input is the Timer1 period in µs
  const uint32_t steps[] = { 1, 4, 8, 16, 32, 64, 128 };
  for (uint32_t step : steps)
    for (uint32_t period = MIN_PERIOD / TIMER1_DIVIDER; period <= MAX_PERIOD / TIMER1_DIVIDER; period += 997)
      checkProperties (period, step, TIMER2_DIVIDER);
}


TEST (timer_fraction_sweep_matches_reference) {
  for (uint32_t period = MIN_PERIOD; period <= MAX_PERIOD; period += 1009)
    checkProperties (period, 4, TIMER1_DIVIDER);
}


TEST (timer_default_period_is_exact) {
  TimerFraction_s tf = timerFraction (DEFAULT_PERIOD, 4, TIMER1_DIVIDER);
  CHECK_EQ (tf.low, 1000000u);
  CHECK_EQ (tf.fh, 0u);
  CHECK_EQ (tf.fl, 0u);
}
