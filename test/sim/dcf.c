/*
 * Nixie Clock system test harness: DCF77 time signal generator
 *
 * Drives the DCF pin like the receiver module: idle HIGH, pulled LOW at the
 * start of every second for 100 ms (bit 0) or 200 ms (bit 1), no pulse in
 * second 59 (minute mark). The frame sent during a minute encodes the
 * German legal time (CET or CEST) of the following minute, as transmitted
 * by DCF77. The CET/CEST decision is computed here independently of the
 * firmware (last Sunday of March/October, 01:00 UTC).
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sim.h"
#include "sim_cycle_timers.h"

/*
 * Generator state. The signal is driven by one simavr cycle timer (dcfTimer) that fires
 * twice per second: at the start of the second (pulse begins) and at the end of the pulse.
 */
static struct {
  int      active;
  time_t   baseUtc;        // UTC second that starts at baseCycle
  uint64_t baseCycle;      // avr->cycle at which baseUtc starts
  double   cyclesPerSec;   // > SIM_FREQUENCY: the DCF time base runs slower than the simulated crystal
  int      badParity;      // corrupt the minute parity bit (frames must be rejected)
  time_t   wrongFrom;      // minutes in [wrongFrom, wrongTo) announce a time off by wrongOffset
  time_t   wrongTo;
  long     wrongOffset;    // seconds
  long     second;         // index of the current second since baseUtc
  int      pulseHigh;      // 1 while the pin is pulled LOW (pulse active)
} dcf;


/* Last Sunday of a month (month 1..12) at 01:00 UTC */
static time_t lastSunday0100Utc (int year, int month) {
  static const int dim[] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
  struct tm t;
  memset (&t, 0, sizeof t);
  t.tm_year = year - 1900;
  t.tm_mon  = month - 1;
  t.tm_mday = dim[month - 1];
  t.tm_hour = 1;
  time_t last = timegm (&t);
  struct tm g;
  gmtime_r (&last, &g);
  return last - (time_t)g.tm_wday * 86400;
}


/* German summer time (CEST) in effect at this UTC instant (EU rule) */
static int isCest (time_t utc) {
  struct tm g;
  gmtime_r (&utc, &g);
  int year = g.tm_year + 1900;
  return utc >= lastSunday0100Utc (year, 3) && utc < lastSunday0100Utc (year, 10);
}


/* Store value (0..99) as BCD, least significant bit first, into count frame bits from first */
static void putBcd (uint8_t bits[60], int first, int count, int value) {
  int bcd = (value / 10) << 4 | (value % 10);
  for (int i = 0; i < count; i++) bits[first + i] = (bcd >> i) & 1;
}


/* Even parity bit over frame bits first..last (DCF77 parity bits 28, 35 and 58) */
static int parity (const uint8_t bits[60], int first, int last) {
  int p = 0;
  for (int i = first; i <= last; i++) p ^= bits[i];
  return p;
}


/*
 * Encode the frame transmitted during the minute that starts at minuteUtc. DCF77 announces
 * the next minute: the time decoded at the minute mark is the time that starts there.
 * Bits: 17/18 CEST/CET, 20 start of time, 21-27 minute, 29-34 hour, 36-41 day of month,
 * 42-44 weekday (1 = Monday), 45-49 month, 50-57 year (00..99), 28/35/58 parity.
 * Bits 0-16 (weather, call bit, announcements) stay 0.
 */
static void encodeFrame (time_t minuteUtc, uint8_t bits[60]) {
  time_t next = minuteUtc + 60;
  if (minuteUtc >= dcf.wrongFrom && minuteUtc < dcf.wrongTo) next += dcf.wrongOffset;
  int cest = isCest (next);
  time_t local = next + (cest ? 2 : 1) * 3600;
  struct tm t;
  gmtime_r (&local, &t);

  memset (bits, 0, 60);
  bits[17] = cest;
  bits[18] = !cest;
  bits[20] = 1;                                    // start of encoded time
  putBcd (bits, 21, 7, t.tm_min);
  bits[28] = parity (bits, 21, 27);
  putBcd (bits, 29, 6, t.tm_hour);
  bits[35] = parity (bits, 29, 34);
  putBcd (bits, 36, 6, t.tm_mday);
  putBcd (bits, 42, 3, t.tm_wday == 0 ? 7 : t.tm_wday);  // 1 = Monday .. 7 = Sunday
  putBcd (bits, 45, 5, t.tm_mon + 1);
  putBcd (bits, 50, 8, t.tm_year % 100);
  bits[58] = parity (bits, 36, 57);
  if (dcf.badParity) bits[28] ^= 1;
}


/*
 * Absolute cycle at which a second of the signal starts. Computed from the base, not by
 * adding up periods, so rounding does not accumulate; with drift the DCF77 second is
 * longer or shorter than SIM_FREQUENCY cycles.
 */
static avr_cycle_count_t secondStart (avr_t *avr, long second) {
  (void)avr;
  return dcf.baseCycle + (avr_cycle_count_t)(second * dcf.cyclesPerSec + 0.5);
}


/*
 * simavr cycle timer callback: at the start of a second pull the pin LOW for 100 ms
 * (bit 0) or 200 ms (bit 1), or send nothing in second 59; at the end of a pulse release
 * the pin. Returns the absolute cycle of the next call (0 stops the timer).
 */
static avr_cycle_count_t dcfTimer (struct avr_t *avr, avr_cycle_count_t when, void *param) {
  (void)param;
  if (!dcf.active) return 0;

  if (dcf.pulseHigh) {
    // end of pulse: release the pin, wait for the next second
    board_dcf_pin (1);
    dcf.pulseHigh = 0;
    dcf.second++;
    return secondStart (avr, dcf.second);
  }

  time_t utc = dcf.baseUtc + dcf.second;
  int sec = (int)(utc % 60);
  if (sec == 59) {
    // minute mark: no pulse
    dcf.second++;
    return secondStart (avr, dcf.second);
  }

  uint8_t bits[60];
  encodeFrame (utc - sec, bits);
  if (getenv ("DCF_TRACE")) {
    fprintf (stderr, "    [dcf] cycle %llu (sim %.3f s) second %d bit %d\n", (unsigned long long)avr->cycle,
             board_ms () / 1000.0, sec, bits[sec]);
  }
  board_dcf_pin (0);
  dcf.pulseHigh = 1;
  double pulseSec = bits[sec] ? 0.2 : 0.1;
  return when + (avr_cycle_count_t)(pulseSec * dcf.cyclesPerSec + 0.5);
}


/*
 * Start transmitting: the current simulated moment becomes UTC utc (start of that second).
 * driftPpm > 0 makes the DCF77 seconds longer than the simulated crystal's, i.e. the
 * clock's crystal appears fast by that amount (crystal drift calibration tests).
 * badParity corrupts the minute parity of every frame. Restarts a running signal.
 */
void dcf_start (avr_t *avr, time_t utc, double driftPpm, int badParity) {
  dcf_stop (avr);
  dcf.active       = 1;
  dcf.baseUtc      = utc;
  dcf.baseCycle    = avr->cycle;
  dcf.cyclesPerSec = SIM_FREQUENCY * (1.0 + driftPpm * 1e-6);
  dcf.badParity    = badParity;
  dcf.wrongFrom    = dcf.wrongTo = 0;
  dcf.second       = 0;
  dcf.pulseHigh    = 0;
  board_dcf_pin (1);
  avr_cycle_timer_register (avr, 1, dcfTimer, NULL);  // first second starts now
}


/* Stop transmitting and leave the pin HIGH (receiver idle, no signal) */
void dcf_stop (avr_t *avr) {
  if (dcf.active) avr_cycle_timer_cancel (avr, dcfTimer, NULL);
  if (dcf.pulseHigh) board_dcf_pin (1);
  dcf.active    = 0;
  dcf.pulseHigh = 0;
}


/* Signal being transmitted */
int dcf_active (void) {
  return dcf.active;
}


/*
 * False positives: the next frames, starting at the next full minute, announce a time that
 * is off by offsetSec (full minutes) with correct parity. The pulse timing stays right.
 */
void dcf_wrong (int frames, long offsetSec) {
  time_t utc = dcf.baseUtc + dcf.second;
  dcf.wrongFrom   = utc - utc % 60 + 60;
  dcf.wrongTo     = dcf.wrongFrom + 60 * (time_t)frames;
  dcf.wrongOffset = offsetSec;
}


/* Transmitted time at this moment, in ms since local (CET/CEST) midnight */
double dcf_local_ms (avr_t *avr) {
  double sec = (double)(avr->cycle - dcf.baseCycle) / dcf.cyclesPerSec;
  time_t utc = dcf.baseUtc + (time_t)sec;
  long local = (long)((utc + (isCest (utc) ? 2 : 1) * 3600) % 86400);
  return (local + (sec - (double)(time_t)sec)) * 1000.0;
}
