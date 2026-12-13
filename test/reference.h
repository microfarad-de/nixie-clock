/*
 * Reference implementations (test oracles)
 *
 * Verbatim copies of the logic in nixie-clock.ino as of commit fae7b73,
 * before it was extracted into ClockLogic.cpp. The tests compare the new
 * functions against these to prove the refactoring kept the behavior.
 * Only global variable accesses were turned into parameters; the
 * expressions themselves are unchanged. Do not "fix" bugs here: this file
 * documents the old behavior.
 *
 * This source file is part of the Nixie Clock Arduino firmware
 * found under http://www.github.com/microfarad-de/nixie-clock
 *
 * Copyright (C) 2026 Karim Hraibi (khraibi at gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef __REFERENCE_H
#define __REFERENCE_H

#include <cstdint>
#include <cstdlib>

namespace ref {

// Stand-ins for the globals referenced by the original code
struct Settings_t {
  int8_t  timeZone;
  int8_t  dstEnabled;
  uint8_t blankScreenMode;
  uint8_t blankScreenStartHr;
  uint8_t blankScreenFinishHr;
  uint8_t blankScreenMode2;
  uint8_t blankScreenStartHr2;
  uint8_t blankScreenFinishHr2;
};

struct LocalTm_t {
  int tm_year;  // years since 1900
  int tm_mon;   // 0..11
  int tm_mday;  // 1..31
  int tm_hour;  // 0..23
};


/*
 * Day of the week by counting days from 2000-01-01 (a Saturday).
 * Independent of ClockLogic's dayOfWeek(); replaces the avr-libc mktime()
 * call that the original lastSundayOfMonth() used to obtain tm_wday.
 */
inline uint8_t weekdayByCounting (uint16_t year, uint8_t month, uint8_t mday) {
  static const uint8_t dim[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
  static long yearStart[201];  // days from 2000-01-01 to January 1st of 2000..2200
  static bool init = false;
  if (!init) {
    yearStart[0] = 0;
    for (int i = 1; i <= 200; i++) {
      int y = 2000 + i - 1;
      yearStart[i] = yearStart[i - 1] + (((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) ? 366 : 365);
    }
    init = true;
  }
  long days = yearStart[year - 2000];  // valid for 2000..2200
  for (uint8_t m = 0; m < month; m++) {
    days += dim[m];
    if (m == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) days++;
  }
  days += mday - 1;
  return (uint8_t)((6 + days) % 7);
}


// ---- original isLeapYear() ----
inline bool isLeapYear (uint16_t year) {
  return ((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0);
}


// ---- original lastSundayOfMonth(), mktime() replaced by weekdayByCounting() ----
inline uint8_t lastSundayOfMonth (uint16_t year, uint8_t month) {
  static const uint8_t daysInMonth[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };

  uint8_t lastDay = daysInMonth[month];
  if (month == 1 && isLeapYear(year)) {   // February
    lastDay = 29;
  }

  uint8_t tm_wday = weekdayByCounting (year, month, lastDay);

  return lastDay - tm_wday;   // 0=Sun..6=Sat
}


// ---- original dstAutoAdjustEU(), G.dstActive/Settings/G.localTm as parameters ----
inline bool dstAutoAdjustEU (bool &dstActive, const Settings_t &Settings, const LocalTm_t *localTm) {
  if (Settings.dstEnabled != 2) {
    return false;
  }

  if (Settings.timeZone < 0 || Settings.timeZone > 2) {
    return false;
  }

  bool lastDstActive = dstActive;

  uint16_t year  = localTm->tm_year + 1900;
  uint8_t  month = localTm->tm_mon;     // 0..11
  uint8_t  mday  = localTm->tm_mday;
  uint8_t  hour  = localTm->tm_hour;

  uint8_t marchSunday   = lastSundayOfMonth(year, 2);  // March
  uint8_t octoberSunday = lastSundayOfMonth(year, 9);  // October

  // Jan, Feb, Nov, Dec → standard time
  if (month < 2 || month > 9) {
    dstActive = false;
  }

  // Apr–Sep → DST
  else if (month > 2 && month < 9) {
    dstActive = true;
  }

  // March → DST starts at 02:00
  else if (month == 2) {
    if      (mday > marchSunday) dstActive = true;
    else if (mday < marchSunday) dstActive = false;
    else    dstActive = (hour >= 1 + Settings.timeZone);
  }

  // October → DST ends at 03:00
  else if (month == 9) {
    if      (mday < octoberSunday) dstActive = true;
    else if (mday > octoberSunday) dstActive = false;
    else    dstActive = (hour < 2 + Settings.timeZone);
  }

  else {
    dstActive = false;
  }

  return lastDstActive != dstActive;
}


// ---- original DST block of loop(), called when hour != lastHour ----
inline void loopDstOnHourChange (bool &dstAdjusted, bool &dstActive, const Settings_t &Settings,
                                 const LocalTm_t *localTm, int8_t hour) {
  if (!dstAdjusted) {
    dstAdjusted = dstAutoAdjustEU (dstActive, Settings, localTm);
  }
  else if (hour == 0) {
    dstAdjusted = false;
  }
}


// ---- original blanking condition of loop() ----
inline bool blankingCondition (const Settings_t &Settings, bool cppEffectEnabled, int8_t hour, int8_t wday) {
  return
     (Settings.blankScreenMode == 4 ||
       ( ( (
             (Settings.blankScreenMode >= 1 && Settings.blankScreenMode <= 3 ) && (
               (Settings.blankScreenStartHr <  Settings.blankScreenFinishHr &&  hour >= Settings.blankScreenStartHr && hour < Settings.blankScreenFinishHr  ) ||
               (Settings.blankScreenStartHr >= Settings.blankScreenFinishHr && (hour >= Settings.blankScreenStartHr || hour < Settings.blankScreenFinishHr) )
             ) &&
             (Settings.blankScreenMode != 2 || (wday >= 1 && wday <= 5) ) && (Settings.blankScreenMode != 3 || wday == 0 || wday == 6)
           ) ||
           (
             (Settings.blankScreenMode2 >= 1 && Settings.blankScreenMode2 <= 3 ) && (
               (Settings.blankScreenStartHr2 <  Settings.blankScreenFinishHr2 &&  hour >= Settings.blankScreenStartHr2 && hour < Settings.blankScreenFinishHr2  ) ||
               (Settings.blankScreenStartHr2 >= Settings.blankScreenFinishHr2 && (hour >= Settings.blankScreenStartHr2 || hour < Settings.blankScreenFinishHr2) )
             ) &&
             (Settings.blankScreenMode2 != 2 || (wday >= 1 && wday <= 5) ) && (Settings.blankScreenMode2 != 3 || wday == 0 || wday == 6)
           )
         ) && !cppEffectEnabled
       )
     );
}


// Arduino's abs() is a type-generic macro; labs() is its host equivalent for int32_t.

// ---- original DCF77 acceptance condition of syncToDcf() ----
inline bool dcfTimeAccepted (int32_t deltaMs, int32_t lastDeltaMs) {
  return (labs(deltaMs) < 500 || labs (deltaMs - lastDeltaMs) < 500);
}


// ---- original calibration guard of syncToDcf() ----
inline bool calibrationAllowed (int32_t delta, int32_t timeSinceLastSync, bool manuallyAdjusted, bool coldStart) {
  return (labs (delta) < 60 && timeSinceLastSync > 1800 && !manuallyAdjusted && !coldStart);
}


// ---- original arithmetic of timerCalculate() for one timer ----
inline void timerCalculate (uint32_t period, uint32_t step, uint32_t divider,
                            uint32_t &fh, uint32_t &fl, uint32_t &low, uint32_t &high) {
  uint32_t f;
  f                  = period % (step * divider);
  fh                 = f / divider;
  fl                 = f % divider;
  low                = (period - f) / divider;
  high               = low + step;
}

} // namespace ref

#endif // __REFERENCE_H
