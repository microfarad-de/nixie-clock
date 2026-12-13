/*
 * Nixie Clock system test harness: simulated board
 *
 * Pin mapping (see nixie-clock.ino):
 *   anodes      tube 0..5 = pins 12, 11, 10, 7, 4, 2 = PB4, PB3, PB2, PD7, PD4, PD2
 *   BCD         bit 0..3  = pins 9, 6, 5, 8           = PB1, PD6, PD5, PB0
 *   comma       pin 13 = PB5
 *   DCF77       pin 3  = PD3 (input, idle HIGH, pulses LOW; also senses external power)
 *   buzzer      pin 1  = PD1;  brightness boost  pin 0 = PD0
 *   buttons     mode = A2, plus = A3, minus = A1 (pressed < 400 ADC counts)
 *   light       A0;  external power A6 (< 512 counts enters power save);  supercap A7
 * Tube 0 is the rightmost tube (seconds units in the time display).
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
#include <string.h>
#include "sim.h"
#include "sim_elf.h"
#include "avr_ioport.h"
#include "avr_adc.h"
#include "avr_eeprom.h"

#define EEPROM_SIZE    1024
#define TUBE_WINDOW_MS 40       // a tube counts as dark if not lit within this time (multiplex cycle is 18 ms)

static const char anodePort[6] = { 'B', 'B', 'B', 'D', 'D', 'D' };
static const int  anodeBit[6]  = {  4,   3,   2,   7,   4,   2  };
static const int  buttonAdc[BTN_COUNT] = { 2, 3, 1 };  // mode = A2, plus = A3, minus = A1

static avr_t   *avr;
static uint64_t cycleOffset;      // simulated cycles before the last reset (avr_reset clears avr->cycle)
static uint64_t lastCycle;
static int      resets, expectedResets;

static uint8_t  portB, portD;
static char     tubeDigit[6], tubePrevDigit[6];
static int      tubeCommaOn[6], tubePrevCommaOn[6];
static uint64_t tubeLitCycle[6];
static uint64_t commaLitCycle[6];
static int      tubeEverLit[6];
static int      anodesHigh, anodeOverlaps;
static uint64_t anodeRiseCycle[6];
static uint64_t anodeHighCycles;  // total time any anode was high (brightness PWM)
static uint64_t buzzerHighCycle;
static int      buzzerEverHigh;

static uint32_t adcMv[8];
static int      dcfPinLevel = 1;


uint64_t board_cycle (void) { return cycleOffset + avr->cycle; }
uint64_t board_ms (void)    { return board_cycle () / (SIM_FREQUENCY / 1000); }
avr_t   *board_avr (void)   { return avr; }
int      board_unexpected_resets (void) { return resets - expectedResets; }
int      board_anode_overlaps (void)    { return anodeOverlaps; }


static int bcdValue (void) {
  return ((portB >> 1) & 1) | (((portD >> 6) & 1) << 1) | (((portD >> 5) & 1) << 2) | ((portB & 1) << 3);
}


static void portHook (struct avr_irq_t *irq, uint32_t value, void *param) {
  (void)irq;
  char port = (char)(intptr_t)param;
  uint8_t old = port == 'B' ? portB : portD;
  uint8_t now = (uint8_t)value;
  uint64_t c = board_cycle ();

  if (port == 'B') portB = now; else portD = now;

  for (int i = 0; i < 6; i++) {
    if (anodePort[i] != port) continue;
    int was = (old >> anodeBit[i]) & 1, is = (now >> anodeBit[i]) & 1;
    if (!was && is) {
      int v = bcdValue ();
      tubePrevDigit[i]   = tubeEverLit[i] && board_cycle () - tubeLitCycle[i] <= TUBE_WINDOW_MS * (SIM_FREQUENCY / 1000)
                           ? tubeDigit[i] : 0;           // 0: dark before this scan
      tubePrevCommaOn[i] = tubeCommaOn[i];
      tubeDigit[i]    = v <= 9 ? (char)('0' + v) : '-';  // BCD 10..15: K155ID1 lights no digit
      tubeCommaOn[i]  = (portB >> 5) & 1;
      tubeLitCycle[i] = c;
      if (tubeCommaOn[i]) commaLitCycle[i] = c;
      tubeEverLit[i]  = 1;
      anodeRiseCycle[i] = c;
      if (++anodesHigh > 1) anodeOverlaps++;
    }
    else if (was && !is) {
      if (anodesHigh > 0) anodesHigh--;
      anodeHighCycles += c - anodeRiseCycle[i];
    }
  }

  if (port == 'D' && ((now | old) & (1 << 1))) {  // buzzer PD1 high now or just released
    buzzerHighCycle = c;
    buzzerEverHigh  = 1;
  }
}


/*
 * simavr's default sleep callback (avr_callback_sleep_raw) waits in real time until the
 * wall clock catches up with the simulated time. The simulation runs ~10x faster than
 * real time, so a sleeping CPU (power save mode) would block for most of the simulated
 * time already elapsed. Simulated time only: return at once.
 */
static void noSleep (avr_t *avr, avr_cycle_count_t howLong) {
  (void)avr;
  (void)howLong;
}


static void applyInputs (void) {
  for (int ch = 0; ch < 8; ch++) {
    avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + ch), adcMv[ch]);
  }
  avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_IOPORT_GETIRQ ('D'), 3), dcfPinLevel);
}


int board_init (const char *elfPath) {
  static elf_firmware_t fw;
  memset (&fw, 0, sizeof fw);
  if (elf_read_firmware (elfPath, &fw)) {
    fprintf (stderr, "cannot read firmware %s\n", elfPath);
    return -1;
  }
  avr = avr_make_mcu_by_name ("atmega328p");
  if (!avr) {
    fprintf (stderr, "simavr has no atmega328p core\n");
    return -1;
  }
  avr_init (avr);
  avr->sleep = noSleep;
  avr->log = LOG_WARNING;
  avr_load_firmware (avr, &fw);
  avr->frequency = SIM_FREQUENCY;
  avr->vcc = avr->avcc = avr->aref = 5000;

  avr_irq_register_notify (avr_io_getirq (avr, AVR_IOCTL_IOPORT_GETIRQ ('B'), IOPORT_IRQ_PIN_ALL), portHook, (void *)(intptr_t)'B');
  avr_irq_register_notify (avr_io_getirq (avr, AVR_IOCTL_IOPORT_GETIRQ ('D'), IOPORT_IRQ_PIN_ALL), portHook, (void *)(intptr_t)'D');

  // idle inputs: buttons released, medium light, external power present, supercap charged
  const uint32_t idle[8] = { 2500, 5000, 5000, 5000, 0, 0, 5000, 1000 };
  memcpy (adcMv, idle, sizeof adcMv);
  dcfPinLevel = 1;
  applyInputs ();

  cycleOffset = lastCycle = 0;
  resets = expectedResets = 0;
  anodesHigh = anodeOverlaps = 0;
  anodeHighCycles = 0;
  memset (tubeEverLit, 0, sizeof tubeEverLit);
  buzzerEverHigh = 0;
  return 0;
}


int board_run_until (uint64_t cycle) {
  while (board_cycle () < cycle) {
    int state = avr_run (avr);
    if (state == cpu_Done || state == cpu_Crashed) {
      fprintf (stderr, "    CPU stopped (state %d) at %.3f s, pc 0x%04x\n",
               state, board_cycle () / (double)SIM_FREQUENCY, avr->pc);
      return -1;
    }
    if (avr->cycle < lastCycle) {  // avr_reset() sets the cycle counter to 0 (watchdog or reboot)
      cycleOffset += lastCycle;
      resets++;
      applyInputs ();
    }
    lastCycle = avr->cycle;
  }
  return 0;
}


void board_button (Button_e button, int pressed) {
  board_adc (buttonAdc[button], pressed ? 0 : 5000);
}


void board_adc (int channel, uint32_t millivolts) {
  if (channel < 0 || channel > 7) return;
  adcMv[channel] = millivolts;
  avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + channel), millivolts);
}


void board_dcf_pin (int level) {
  dcfPinLevel = level;
  avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_IOPORT_GETIRQ ('D'), 3), level);
}


void board_power (int on) {
  // the DCF77 receiver is powered from the external supply: its output pulls the pin up only with power
  if (!on) dcf_stop (avr);
  board_dcf_pin (on);
  board_adc (6, on ? 5000 : 0);
}


/*
 * Each tube is latched at its own anode edge, so a read during a digit change can mix
 * old and new tubes (e.g. 01:59:59 between 01:58:59 and 01:59:00). Returns 1 only if
 * every lit tube showed the same digit and comma in its last two scans.
 */
int board_display (char out[7]) {
  uint64_t now = board_cycle ();
  uint64_t window = (uint64_t)TUBE_WINDOW_MS * (SIM_FREQUENCY / 1000);
  int stable = 1;
  for (int pos = 0; pos < 6; pos++) {
    int i = 5 - pos;
    int lit = tubeEverLit[i] && now - tubeLitCycle[i] <= window;
    out[pos] = lit ? tubeDigit[i] : '-';
    if (lit && (tubeDigit[i] != tubePrevDigit[i] || tubeCommaOn[i] != tubePrevCommaOn[i])) stable = 0;
  }
  out[6] = 0;
  return stable;
}


int board_comma (int tube) {
  if (tube < 0 || tube > 5) return 0;
  uint64_t window = (uint64_t)TUBE_WINDOW_MS * (SIM_FREQUENCY / 1000);
  return commaLitCycle[tube] && board_cycle () - commaLitCycle[tube] <= window;
}


/*
 * Display brightness: the share of time (percent) a tube anode is high over the next
 * windowMs. The firmware dims by shortening the anode on-time within each 3 ms
 * multiplexing slot (Nixie.cpp: up to MAX_ON_DURATION 2680 µs, so at most ~89%).
 */
int board_brightness (uint64_t windowMs, double *percent) {
  uint64_t c0 = board_cycle (), h0 = anodeHighCycles;
  if (board_run_until (c0 + windowMs * (SIM_FREQUENCY / 1000))) return -1;
  *percent = 100.0 * (double)(anodeHighCycles - h0) / (double)(board_cycle () - c0);
  return 0;
}


int board_boost (void) {
  return portD & 1;  // brightness boost, pin 0 = PD0
}


int board_buzzer_active (uint64_t withinMs) {
  if (portD & (1 << 1)) return 1;
  return buzzerEverHigh && board_cycle () - buzzerHighCycle <= withinMs * (SIM_FREQUENCY / 1000);
}


static int eepromAccess (uint8_t *buf, int set) {
  avr_eeprom_desc_t d = { .ee = buf, .offset = 0, .size = EEPROM_SIZE };
  return avr_ioctl (avr, set ? AVR_IOCTL_EEPROM_SET : AVR_IOCTL_EEPROM_GET, &d);
}


int board_eeprom_save (const char *path) {
  uint8_t buf[EEPROM_SIZE];
  avr_eeprom_desc_t d = { .ee = NULL, .offset = 0, .size = EEPROM_SIZE };
  if (avr_ioctl (avr, AVR_IOCTL_EEPROM_GET, &d) != 0 || !d.ee) return -1;
  memcpy (buf, d.ee, EEPROM_SIZE);  // GET returns a pointer into the simulated EEPROM
  FILE *f = fopen (path, "wb");
  if (!f) return -1;
  size_t n = fwrite (buf, 1, EEPROM_SIZE, f);
  fclose (f);
  return n == EEPROM_SIZE ? 0 : -1;
}


int board_eeprom_load (const char *path) {
  uint8_t buf[EEPROM_SIZE];
  FILE *f = fopen (path, "rb");
  if (!f) return -1;
  size_t n = fread (buf, 1, EEPROM_SIZE, f);
  fclose (f);
  if (n != EEPROM_SIZE) return -1;
  return eepromAccess (buf, 1);
}


/*
 * Byte offsets of the Settings_t fields in EEPROM (nixie-clock.ino, EEPROM_SETTINGS_ADDR = 0).
 * Verified against an EEPROM dump of the firmware defaults. If Settings_t changes, update
 * this table: board_setting() refuses to write when the reset code is not at its offset.
 */
static const struct { const char *name; int offset; int size; } settingsLayout[] = {
  { "timerPeriod",           0, 4 },
  { "timeZone",             10, 1 }, { "dstEnabled",           11, 1 },
  { "dcfSyncEnabled",       12, 1 }, { "dcfSignalIndicator",   13, 1 },
  { "blankScreenMode",      15, 1 }, { "blankScreenStartHr",   16, 1 }, { "blankScreenFinishHr",  17, 1 },
  { "cathodePoisonPrevent", 18, 1 }, { "cppStartHr",           19, 1 },
  { "clockDriftCorrect",    20, 1 },
  { "brightnessAutoAdjust", 22, 1 }, { "brightnessBoost",      23, 1 },
  { "blankScreenMode2",     24, 1 }, { "blankScreenStartHr2",  25, 1 }, { "blankScreenFinishHr2", 26, 1 },
  { "alarmHour",            32, 1 }, { "alarmMinute",          33, 1 },
  { "alarmMode",            34, 2 }, { "alarmLastMode",        36, 2 },  // AlarmMode_e: 2-byte enum
  { "weekStartDay",         38, 1 }, { "calWeekAdjust",        39, 1 },
};
#define SETTINGS_RESET_CODE_OFFSET 28  // uint32_t 0xDEADBEEF, little endian


/* Find a Settings_t field in the simulated EEPROM: 0 ok, -2 no valid settings, -3 unknown name */
static int settingField (const char *name, uint8_t **field, int *size) {
  avr_eeprom_desc_t d = { .ee = NULL, .offset = 0, .size = EEPROM_SIZE };
  if (avr_ioctl (avr, AVR_IOCTL_EEPROM_GET, &d) != 0 || !d.ee) return -1;
  const uint8_t *rc = d.ee + SETTINGS_RESET_CODE_OFFSET;
  if (rc[0] != 0xEF || rc[1] != 0xBE || rc[2] != 0xAD || rc[3] != 0xDE) {
    return -2;  // EEPROM not initialized yet, or Settings_t layout changed
  }
  for (size_t i = 0; i < sizeof settingsLayout / sizeof settingsLayout[0]; i++) {
    if (!strcmp (settingsLayout[i].name, name)) {
      *field = d.ee + settingsLayout[i].offset;
      *size  = settingsLayout[i].size;
      return 0;
    }
  }
  return -3;
}


int board_setting (const char *name, int32_t value) {
  uint8_t *field;
  int size;
  int rv = settingField (name, &field, &size);
  if (rv) return rv;
  for (int b = 0; b < size; b++) field[b] = (uint8_t)((uint32_t)value >> (8 * b));  // little endian
  return 0;
}


int board_setting_read (const char *name, int32_t *value) {
  uint8_t *field;
  int size;
  int rv = settingField (name, &field, &size);
  if (rv) return rv;
  uint32_t v = 0;
  for (int b = 0; b < size; b++) v |= (uint32_t)field[b] << (8 * b);
  *value = size == 1 ? (int32_t)(int8_t)v : (int32_t)v;  // 1-byte fields: int8_t (SettingsLut)
  return 0;
}


void board_reboot (void) {
  uint8_t buf[EEPROM_SIZE];
  avr_eeprom_desc_t d = { .ee = NULL, .offset = 0, .size = EEPROM_SIZE };
  avr_ioctl (avr, AVR_IOCTL_EEPROM_GET, &d);
  if (d.ee) memcpy (buf, d.ee, EEPROM_SIZE);
  dcf_stop (avr);
  cycleOffset += avr->cycle;
  expectedResets++;
  resets++;
  avr_reset (avr);
  lastCycle = avr->cycle;
  if (d.ee) eepromAccess (buf, 1);
  applyInputs ();
}
