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
#include <stdlib.h>
#include <string.h>
#include "sim.h"
#include "sim_elf.h"
#include "avr_ioport.h"
#include "avr_adc.h"
#include "avr_eeprom.h"

#define EEPROM_SIZE    1024
#define TUBE_WINDOW_MS 40       // a tube counts as dark if not lit within this time (multiplex cycle is 18 ms)

/* Anode of tube 0..5: port letter and bit */
static const char anodePort[6] = { 'B', 'B', 'B', 'D', 'D', 'D' };
static const int  anodeBit[6]  = {  4,   3,   2,   7,   4,   2  };
static const int  buttonAdc[BTN_COUNT] = { 2, 3, 1 };  // mode = A2, plus = A3, minus = A1

/* Simulator and time */
static avr_t   *avr;
static uint64_t cycleOffset;      // simulated cycles before the last reset (avr_reset clears avr->cycle)
static uint64_t lastCycle;        // avr->cycle after the previous instruction, to detect a reset
static int      resets, expectedResets;  // all resets, and those caused by board_reboot()

/* Outputs, decoded from the port writes (portHook) */
static uint8_t  portB, portD;     // last written port values
static char     tubeDigit[6], tubePrevDigit[6];          // digit latched at the last / previous anode rise ('-': none)
static int      tubeCommaOn[6], tubePrevCommaOn[6];      // comma at the last / previous anode rise
static uint64_t tubeLitCycle[6];  // cycle of the last anode rise
static uint64_t commaLitCycle[6]; // cycle of the last anode rise with the comma lit
static int      tubeEverLit[6];   // anode has risen at least once since power-up
static uint16_t digitsSeen[6];    // digits shown since board_digits_reset (), one bit per digit
static int      anodesHigh, anodeOverlaps;   // anodes high now; times two were high at once (a firmware bug)
static uint64_t anodeRiseCycle[6];
static uint64_t anodeHighCycles;  // total time any anode was high (brightness PWM)
static uint64_t buzzerHighCycle;  // last cycle the buzzer pin was high
static int      buzzerEverHigh;

/* Inputs, re-applied after every reset (avr_reset clears the simulated peripherals) */
static uint32_t adcMv[8];         // voltage of analog inputs A0..A7 in mV
static int      dcfSignalLevel = 1;  // level of the DCF77 signal, idle HIGH
static int      powerOn = 1;      // external power; without it the DCF77 pin is LOW


/* Simulated time since power-up, continuing across resets */
uint64_t board_cycle (void) { return cycleOffset + avr->cycle; }
uint64_t board_ms (void)    { return board_cycle () / (SIM_FREQUENCY / 1000); }
avr_t   *board_avr (void)   { return avr; }

/* End-of-scenario invariants (checked by scenario.c) */
int      board_unexpected_resets (void) { return resets - expectedResets; }
int      board_anode_overlaps (void)    { return anodeOverlaps; }


/*
 * Value on the four K155ID1 BCD inputs, bit 0..3 = pins 9, 6, 5, 8 (PB1, PD6, PD5, PB0).
 * 0..9 light that digit; 10..15 light none (the firmware uses 10 for a comma without digit).
 */
static int bcdValue (void) {
  return ((portB >> 1) & 1) | (((portD >> 6) & 1) << 1) | (((portD >> 5) & 1) << 2) | ((portB & 1) << 3);
}


/*
 * Called by simavr on every write to port B or D (param: 'B' or 'D').
 * The firmware multiplexes the tubes: it sets the BCD and comma pins first, then raises
 * one anode for up to ~2.7 ms of a 3 ms slot. So a rising anode edge latches the digit
 * and comma of that tube; the falling edge ends its on-time (brightness). Two anodes
 * high at once would light two tubes with the same digit and is counted as an overlap.
 * The buzzer pin (PD1) toggles while the buzzer sounds; its last high time is kept.
 */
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
      if (v <= 9) digitsSeen[i] |= 1 << v;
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


/*
 * Drive all analog inputs and the DCF77 pin with the stored values. Needed after every
 * reset: avr_reset() clears the simulated ADC and port inputs.
 */
static void applyInputs (void) {
  for (int ch = 0; ch < 8; ch++) {
    avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + ch), adcMv[ch]);
  }
  for (int b = 0; b < BTN_COUNT; b++) {
    // the digital level of the button pins follows their voltage (A1..A3 = PC1..PC3)
    avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_IOPORT_GETIRQ ('C'), buttonAdc[b]), adcMv[buttonAdc[b]] > 2500);
  }
  avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_IOPORT_GETIRQ ('D'), 3), dcfSignalLevel && powerOn);
}


/*
 * Create a fresh ATmega328P at 16 MHz, load the firmware ELF into its flash, hook the
 * output ports and apply the idle inputs. EEPROM starts erased (0xFF), so the firmware
 * initializes its default settings. Called once per scenario (each in its own process).
 * Returns 0 on success, -1 if the ELF cannot be read or simavr lacks the core.
 */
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
  dcfSignalLevel = powerOn = 1;
  applyInputs ();

  cycleOffset = lastCycle = 0;
  resets = expectedResets = 0;
  anodesHigh = anodeOverlaps = 0;
  anodeHighCycles = 0;
  memset (tubeEverLit, 0, sizeof tubeEverLit);
  buzzerEverHigh = 0;
  return 0;
}


/*
 * Simulate until board_cycle() reaches cycle; avr_run() executes one instruction (or one
 * sleep step) per call and runs the cycle timers (peripherals, DCF77 generator) due by then.
 * A reset is detected by avr->cycle going backwards: the cycle count is carried over
 * so the simulated time keeps increasing, and the inputs are applied again.
 * Returns 0, or -1 if the CPU crashed or stopped.
 */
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


/*
 * Press or release a button: its pin (A1..A3) goes to 0 V when pressed, 5 V when
 * released. Both the voltage (older firmware read the buttons with the ADC) and the
 * digital level are driven.
 */
void board_button (Button_e button, int pressed) {
  board_adc (buttonAdc[button], pressed ? 0 : 5000);
  avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_IOPORT_GETIRQ ('C'), buttonAdc[button]), !pressed);
}


/* Set analog input A0..A7 to a voltage in mV (kept for re-applying after a reset) */
void board_adc (int channel, uint32_t millivolts) {
  if (channel < 0 || channel > 7) return;
  adcMv[channel] = millivolts;
  avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + channel), millivolts);
}


/* Set the DCF77 input pin (PD3); used by the DCF77 generator and for power on/off */
void board_dcf_pin (int level) {
  dcfSignalLevel = level;
  avr_raise_irq (avr_io_getirq (avr, AVR_IOCTL_IOPORT_GETIRQ ('D'), 3), level && powerOn);
}


/*
 * External power present or lost. The firmware senses it on A6 (< 512 counts: power save
 * mode) and, while saving power, on the DCF77 pin: the receiver is powered from the
 * external supply, so its output is high only with power. The transmitter keeps sending:
 * a running signal is back, still in step, when power returns.
 */
void board_power (int on) {
  powerOn = on;
  board_dcf_pin (dcfSignalLevel);
  board_adc (6, on ? 5000 : 0);
}


/*
 * Read the display: out = 6 characters, most significant tube first, '-' for a dark tube
 * (not lit within TUBE_WINDOW_MS, e.g. blanked or a blinking digit in its off phase).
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


/* Start recording the digits each tube shows, and the number of tubes that showed all ten */
void board_digits_reset (void) {
  memset (digitsSeen, 0, sizeof digitsSeen);
}

int board_digits_complete (void) {
  int n = 0;
  for (int i = 0; i < 6; i++) n += digitsSeen[i] == 0x3FF;
  return n;
}


/* Comma of tube 0 (rightmost) .. 5 lit within TUBE_WINDOW_MS */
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


/*
 * Configuration of an Arduino pin, read from the port registers (DDRx, PORTx):
 * D0..D7 = PD0..7, D8..D13 = PB0..5, A0..A5 = PC0..5 (A6/A7 are analog only).
 * Returns PIN_INPUT, PIN_INPUT_PULLUP, PIN_OUTPUT, or -1 for an unknown pin name.
 */
int board_pin_mode (const char *pin) {
  int addrDdr, bit;
  if ((pin[0] == 'D' || pin[0] == 'd') && pin[1]) {
    int n = atoi (pin + 1);
    if (n < 0 || n > 13) return -1;
    if (n <= 7) { addrDdr = 0x2A; bit = n; }       // DDRD
    else        { addrDdr = 0x24; bit = n - 8; }   // DDRB
  }
  else if ((pin[0] == 'A' || pin[0] == 'a') && pin[1]) {
    int n = atoi (pin + 1);
    if (n < 0 || n > 5) return -1;
    addrDdr = 0x27; bit = n;                       // DDRC
  }
  else return -1;
  int ddr  = (avr->data[addrDdr] >> bit) & 1;
  int port = (avr->data[addrDdr + 1] >> bit) & 1;  // PORTx follows DDRx in the data space
  if (ddr) return PIN_OUTPUT;
  return port ? PIN_INPUT_PULLUP : PIN_INPUT;
}


/* Brightness boost pin (pin 0 = PD0) high now */
int board_boost (void) {
  return portD & 1;
}


/*
 * Buzzer sounding: the pin (PD1) is high now or was high within the last withinMs.
 * The firmware toggles the pin to make the tone and plays melodies with pauses, so a
 * single sample of the pin would miss it.
 */
int board_buzzer_active (uint64_t withinMs) {
  if (portD & (1 << 1)) return 1;
  return buzzerEverHigh && board_cycle () - buzzerHighCycle <= withinMs * (SIM_FREQUENCY / 1000);
}


/* Copy the whole EEPROM from (set = 0) or to (set = 1) buf; 0 on success */
static int eepromAccess (uint8_t *buf, int set) {
  avr_eeprom_desc_t d = { .ee = buf, .offset = 0, .size = EEPROM_SIZE };
  return avr_ioctl (avr, set ? AVR_IOCTL_EEPROM_SET : AVR_IOCTL_EEPROM_GET, &d);
}


/* Write the 1 KB EEPROM image to a file (scenario command "eeprom save"); 0 on success */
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


/*
 * Replace the EEPROM with a 1 KB image from a file (scenario command "eeprom load").
 * The firmware reads its settings at boot, so a reboot usually follows. 0 on success.
 */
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
  { "timerPeriod",           0, 4 }, { "nixieUptime",           4, 4 },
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


/*
 * Find a Settings_t field in the simulated EEPROM (a pointer into the live EEPROM, so
 * writes take effect at once in the simulated chip).
 * Returns 0 ok, -1 EEPROM not accessible, -2 no valid settings, -3 unknown name.
 */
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


/*
 * Patch a Settings_t field in EEPROM (scenario command "setting"). The firmware keeps its
 * settings in RAM and reads the EEPROM only at boot, so the change applies at the next
 * reboot; a later power loss or the nightly write-back overwrites it with the RAM copy.
 */
int board_setting (const char *name, int32_t value) {
  uint8_t *field;
  int size;
  int rv = settingField (name, &field, &size);
  if (rv) return rv;
  for (int b = 0; b < size; b++) field[b] = (uint8_t)((uint32_t)value >> (8 * b));  // little endian
  return 0;
}


/*
 * Read a Settings_t field from EEPROM (scenario command "expect setting"). This is the
 * stored copy: the firmware writes its RAM settings back on power loss and at 01:00.
 */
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


/*
 * Power-on reset that keeps the EEPROM (scenario command "reboot"): like a cold boot after
 * the supercapacitor ran empty. avr_reset() clears the cycle counter, IO registers and
 * cycle timers; the EEPROM is saved and restored around it to be safe, the DCF77 signal
 * stops, and the reset is counted as expected (not a watchdog or crash reset).
 */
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
  // all pins are inputs after a reset: tubes dark
  portB = portD = 0;
  anodesHigh = 0;
  memset (tubeEverLit, 0, sizeof tubeEverLit);
  memset (commaLitCycle, 0, sizeof commaLitCycle);
  if (d.ee) eepromAccess (buf, 1);
  applyInputs ();
}
