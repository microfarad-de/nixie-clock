/*
 * Hardware-independent clock logic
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

#include "ClockLogic.h"


/***********************************
 * Absolute value of a 32-bit integer
 * (avoids the Arduino abs() macro vs. stdlib abs() ambiguity)
 ***********************************/
static int32_t abs32 (int32_t x) {
  return x < 0 ? -x : x;
}
/*********/



/***********************************
 * Check if a year is a leap year
 ***********************************/
bool isLeapYear (uint16_t year) {
  return ((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0);
}
/*********/



/***********************************
 * Day of the week (Sakamoto's method)
 ***********************************/
uint8_t dayOfWeek (uint16_t year, uint8_t month, uint8_t mday) {
  static const uint8_t t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
  if (month < 2) year--;
  return (year + year / 4 - year / 100 + year / 400 + t[month] + mday) % 7;
}
/*********/



/***********************************
 * Get last Sunday of a month (0..11)
 ***********************************/
uint8_t lastSundayOfMonth (uint16_t year, uint8_t month) {
  static const uint8_t daysInMonth[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

  uint8_t lastDay = daysInMonth[month];
  if (month == 1 && isLeapYear (year)) lastDay = 29;  // February

  return lastDay - dayOfWeek (year, month, lastDay);
}
/*********/



/***********************************
 * Check if DST is active in EU
 ***********************************/
bool dstActiveEU (uint16_t year, uint8_t month, uint8_t mday, uint8_t hour, int8_t timeZone) {
  uint8_t sunday;

  // Jan, Feb, Nov, Dec -> standard time
  if (month < 2 || month > 9) return false;

  // Apr - Sep -> DST
  if (month > 2 && month < 9) return true;

  // March -> DST starts at 01:00 UTC (local hour counted in standard time)
  if (month == 2) {
    sunday = lastSundayOfMonth (year, 2);
    if (mday > sunday) return true;
    if (mday < sunday) return false;
    return hour >= 1 + timeZone;
  }

  // October -> DST ends at 01:00 UTC (local hour counted in daylight time)
  sunday = lastSundayOfMonth (year, 9);
  if (mday < sunday) return true;
  if (mday > sunday) return false;
  return hour < 2 + timeZone;
}
/*********/



/***********************************
 * Re-evaluate the EU DST status
 ***********************************/
bool dstUpdateEU (bool *dstActive, bool autoEnabled,
                  uint16_t year, uint8_t month, uint8_t mday, uint8_t hour, int8_t timeZone) {
  bool lastDstActive = *dstActive;

  if (!autoEnabled) return false;
  if (timeZone < 0 || timeZone > 2) return false;  // only CET-adjacent zones follow the EU rule

  *dstActive = dstActiveEU (year, month, mday, hour, timeZone);

  return lastDstActive != *dstActive;
}
/*********/



/***********************************
 * DST handling at the change of a local hour
 ***********************************/
bool dstOnHourChange (bool *dstActive, bool *dstAdjusted, bool autoEnabled,
                      uint16_t year, uint8_t month, uint8_t mday, uint8_t hour, int8_t timeZone) {
  if (!*dstAdjusted) {
    *dstAdjusted = dstUpdateEU (dstActive, autoEnabled, year, month, mday, hour, timeZone);
    return *dstAdjusted;
  }
  // re-enable DST evaluation after midnight
  if (hour == 0) *dstAdjusted = false;
  return false;
}
/*********/



/***********************************
 * Check if a screen blanking profile is active
 ***********************************/
bool blankWindow (uint8_t mode, uint8_t startHr, uint8_t finishHr, uint8_t hour, uint8_t wday) {
  bool inWindow;

  if (mode < 1 || mode > 3) return false;

  if (startHr < finishHr) inWindow = hour >= startHr && hour < finishHr;
  else                    inWindow = hour >= startHr || hour < finishHr;
  if (!inWindow) return false;

  if (mode == 2) return wday >= 1 && wday <= 5;  // weekdays
  if (mode == 3) return wday == 0 || wday == 6;  // weekends
  return true;                                   // every day
}
/*********/



/***********************************
 * Deviation of the system time from a
 * DCF77 timestamp in milliseconds
 ***********************************/
int64_t dcfDeltaMs (int32_t deltaSec, int32_t ms) {
  return (int64_t)deltaSec * 1000 + ms;
}
/*********/



/***********************************
 * Validate a decoded DCF77 timestamp
 ***********************************/
bool dcfTimeAccepted (int64_t deltaMs, int64_t lastDeltaMs) {
  int64_t diff = deltaMs - lastDeltaMs;
  return (deltaMs > -500 && deltaMs < 500) || (diff > -500 && diff < 500);
}
/*********/



/***********************************
 * Check if a DCF77 sync may be used for calibration
 ***********************************/
bool calibrationAllowed (int32_t deltaSec, int32_t timeSinceLastSync, bool manuallyAdjusted, bool coldStart) {
  return abs32 (deltaSec) < 60 && timeSinceLastSync > 1800 && !manuallyAdjusted && !coldStart;
}
/*********/



/***********************************
 * Timer period correction for crystal drift
 ***********************************/
int32_t calibrationDrift (int32_t timeOffsetMs, int32_t measDuration, int32_t divider) {
  // 64-bit intermediate: timeOffsetMs * 1000 * divider overflows int32_t beyond ~33.5 s
  return (int32_t)(((int64_t)timeOffsetMs * 1000 * divider) / measDuration);
}
/*********/



/***********************************
 * Derive the timer fraction parameters
 ***********************************/
TimerFraction_s timerFraction (uint32_t period, uint32_t step, uint32_t divider) {
  TimerFraction_s r;
  uint32_t f = period % (step * divider);
  r.fh   = f / divider;
  r.fl   = f % divider;
  r.low  = (period - f) / divider;
  r.high = r.low + step;
  return r;
}
/*********/
