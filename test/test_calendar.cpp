/*
 * Calendar helpers: leap years, day of the week, last Sunday of a month
 */

#include "test.h"
#include "reference.h"
#include "../ClockLogic.h"


TEST (leap_years) {
  CHECK_EQ (isLeapYear (1900), false);
  CHECK_EQ (isLeapYear (2000), true);
  CHECK_EQ (isLeapYear (2024), true);
  CHECK_EQ (isLeapYear (2025), false);
  CHECK_EQ (isLeapYear (2100), false);
  for (uint16_t y = 1900; y <= 2200; y++) CHECK_EQ (isLeapYear (y), ref::isLeapYear (y));
}


TEST (day_of_week_known_dates) {
  CHECK_EQ (dayOfWeek (2000,  0,  1), 6);  // Saturday
  CHECK_EQ (dayOfWeek (2001,  0,  1), 1);  // Monday (firmware boot date)
  CHECK_EQ (dayOfWeek (2024,  1, 29), 4);  // Thursday, leap day
  CHECK_EQ (dayOfWeek (2026, 11, 13), 0);  // Sunday
  CHECK_EQ (dayOfWeek (2099, 11, 31), 4);  // Thursday
}


TEST (day_of_week_matches_day_count_2000_2199) {
  static const uint8_t dim[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
  uint8_t expected = 6;  // 2000-01-01 is a Saturday
  for (uint16_t y = 2000; y < 2200; y++) {
    for (uint8_t m = 0; m < 12; m++) {
      uint8_t days = dim[m] + (m == 1 && isLeapYear (y));
      for (uint8_t d = 1; d <= days; d++) {
        CHECK_EQ (dayOfWeek (y, m, d), expected);
        expected = (expected + 1) % 7;
      }
    }
  }
}


TEST (last_sunday_known_eu_dst_dates) {
  CHECK_EQ (lastSundayOfMonth (2024, 2), 31);
  CHECK_EQ (lastSundayOfMonth (2024, 9), 27);
  CHECK_EQ (lastSundayOfMonth (2025, 2), 30);
  CHECK_EQ (lastSundayOfMonth (2025, 9), 26);
  CHECK_EQ (lastSundayOfMonth (2026, 2), 29);
  CHECK_EQ (lastSundayOfMonth (2026, 9), 25);
  CHECK_EQ (lastSundayOfMonth (2027, 2), 28);
  CHECK_EQ (lastSundayOfMonth (2027, 9), 31);
  CHECK_EQ (lastSundayOfMonth (2024, 1), 25);  // February in a leap year
}


TEST (last_sunday_matches_reference_2000_2199) {
  for (uint16_t y = 2000; y < 2200; y++) {
    for (uint8_t m = 0; m < 12; m++) {
      uint8_t s = lastSundayOfMonth (y, m);
      CHECK_EQ (s, ref::lastSundayOfMonth (y, m));
      CHECK_EQ (dayOfWeek (y, m, s), 0);
    }
  }
}
