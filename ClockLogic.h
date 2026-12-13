/*
 * Hardware-independent clock logic
 *
 * Pure functions with no Arduino or AVR dependencies, so that they can be
 * compiled and regression-tested on a host computer (see test/).
 *
 * This source file is part of the Nixie Clock Arduino firmware
 * found under http://www.github.com/microfarad-de/nixie-clock
 *
 * Please visit:
 *   http://www.microfarad.de
 *   http://www.github.com/microfarad-de
 *
 * Copyright (C) 2026 Karim Hraibi (khraibi at gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef __CLOCK_LOGIC_H
#define __CLOCK_LOGIC_H

#include <stdint.h>


/*
 * Check if a year is a leap year
 */
bool isLeapYear (uint16_t year);

/*
 * Day of the week of a date (0 = Sunday .. 6 = Saturday)
 * month: 0..11, mday: 1..31
 */
uint8_t dayOfWeek (uint16_t year, uint8_t month, uint8_t mday);

/*
 * Day of the month of the last Sunday in a month (month: 0..11)
 */
uint8_t lastSundayOfMonth (uint16_t year, uint8_t month);

/*
 * EU daylight saving time rule: DST runs from 01:00 UTC on the last Sunday
 * of March until 01:00 UTC on the last Sunday of October.
 * year/month/mday/hour: current local time (month: 0..11)
 * timeZone:             standard time offset from UTC in hours (0..2)
 * Returns true if DST is in effect.
 */
bool dstActiveEU (uint16_t year, uint8_t month, uint8_t mday, uint8_t hour, int8_t timeZone);

/*
 * Re-evaluate the EU DST status
 * dstActive:   current DST status, updated in place
 * autoEnabled: automatic DST is enabled (Settings.dstEnabled == 2)
 * Leaves dstActive unchanged if auto DST is disabled or timeZone is outside 0..2.
 * Returns true if the DST status has changed.
 */
bool dstUpdateEU (bool *dstActive, bool autoEnabled,
                  uint16_t year, uint8_t month, uint8_t mday, uint8_t hour, int8_t timeZone);

/*
 * DST handling at the change of a local hour
 * Re-evaluates DST once per hour. After a change, re-evaluation is suspended
 * until local midnight: when DST ends, the local time falls back from 03:00
 * to 02:00, and evaluating 02:00 again would switch DST back on.
 * dstActive:   current DST status, updated in place
 * dstAdjusted: guard flag, updated in place
 * Returns true if the DST status has changed.
 */
bool dstOnHourChange (bool *dstActive, bool *dstAdjusted, bool autoEnabled,
                      uint16_t year, uint8_t month, uint8_t mday, uint8_t hour, int8_t timeZone);

/*
 * Check if a screen blanking profile is active
 * mode:     0 = off, 1 = every day, 2 = on weekdays, 3 = on weekends
 *           (any other value counts as off)
 * startHr:  first blanked hour (0..23)
 * finishHr: first hour after the blanked interval (0..23);
 *           finishHr <= startHr wraps around midnight
 * hour:     current local hour (0..23)
 * wday:     current day of the week (0 = Sunday .. 6 = Saturday)
 */
bool blankWindow (uint8_t mode, uint8_t startHr, uint8_t finishHr, uint8_t hour, uint8_t wday);

/*
 * Deviation of the system time from a decoded DCF77 timestamp in ms
 * deltaSec: system time minus DCF77 time in seconds
 * ms:       milliseconds elapsed since the last full second
 * 64-bit: after a cold start the clock is about 25 years off (~8e11 ms),
 * far beyond the int32 range.
 */
int64_t dcfDeltaMs (int32_t deltaSec, int32_t ms);

/*
 * Accept a decoded DCF77 timestamp if the deviation from the system time is
 * small, or if two consecutive timestamps produce a similar deviation
 * deltaMs:     system time minus DCF77 time in ms (dcfDeltaMs)
 * lastDeltaMs: deltaMs of the previous decoded timestamp
 */
bool dcfTimeAccepted (int64_t deltaMs, int64_t lastDeltaMs);

/*
 * Check if a DCF77 synchronization may be used for crystal drift calibration
 * deltaSec:          system time minus DCF77 time in seconds
 * timeSinceLastSync: seconds since the previous successful synchronization
 */
bool calibrationAllowed (int32_t deltaSec, int32_t timeSinceLastSync, bool manuallyAdjusted, bool coldStart);

/*
 * Timer period correction to compensate for crystal drift
 * timeOffsetMs: system time minus DCF77 time in ms, accumulated over measDuration
 * measDuration: measurement duration in seconds (must be > 0)
 * divider:      timer divider (TIMER1_DIVIDER)
 * Returns the value to add to the virtual timer period.
 */
int32_t calibrationDrift (int32_t timeOffsetMs, int32_t measDuration, int32_t divider);

/*
 * Parameters for alternating a hardware timer between two periods in order to
 * achieve a virtual period that is not a multiple of the hardware timer step
 */
struct TimerFraction_s {
  uint32_t fh;    // high fractional part
  uint32_t fl;    // low fractional part
  uint32_t low;   // period rounded down to a multiple of step (µs)
  uint32_t high;  // period rounded up to a multiple of step (µs)
};

/*
 * Derive the timer fraction parameters
 * period:  virtual period, multiplied by divider
 * step:    hardware timer resolution in µs
 * divider: ratio between period and the hardware timer period
 */
TimerFraction_s timerFraction (uint32_t period, uint32_t step, uint32_t divider);


#endif // __CLOCK_LOGIC_H
