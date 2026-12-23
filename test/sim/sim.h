/*
 * Nixie Clock system test harness: shared declarations
 *
 * The harness runs the unmodified firmware ELF on a simulated ATmega328P
 * (simavr) and models the clock hardware around it:
 *   board.c    - simavr setup, inputs (ADC, DCF77 pin), outputs (tubes, buzzer), EEPROM
 *   dcf.c      - DCF77 time signal generator on the DCF pin
 *   scenario.c - scenario file parser and runner (main)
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

#ifndef __SIM_H
#define __SIM_H

#include <stdint.h>
#include <time.h>
#include "sim_avr.h"

#define SIM_FREQUENCY 16000000UL  // ATmega328P clock of the Arduino Pro Mini 16 MHz

/* Buttons, wired to analog inputs */
typedef enum { BTN_MODE, BTN_PLUS, BTN_MINUS, BTN_COUNT } Button_e;

/* ---- board.c ---- */
int      board_init (const char *elfPath);          // fresh chip with the firmware loaded; 0 on success
avr_t   *board_avr (void);                          // the simavr instance (for dcf.c)
uint64_t board_cycle (void);                        // simulated CPU cycles since power-up (across resets)
uint64_t board_ms (void);                           // simulated milliseconds since power-up
int      board_run_until (uint64_t cycle);          // simulate up to board_cycle () == cycle; 0 ok, -1 CPU crashed or stopped
void     board_button (Button_e button, int pressed);   // press (1) or release (0)
void     board_adc (int channel, uint32_t millivolts);  // analog input A0..A7
void     board_dcf_pin (int level);                 // DCF77 input pin level
void     board_power (int on);                      // external power present (A6 and DCF pin)
int      board_display (char out[7]);               // 6 tubes, most significant first; '-' = dark;
                                                    // returns 0 while a digit change is being scanned
int      board_comma (int tube);                    // comma of tube (0 = rightmost) lit recently
void     board_digits_reset (void);                 // start recording the digits shown by each tube
int      board_digits_complete (void);              // tubes that have shown all ten digits since then
int      board_buzzer_active (uint64_t withinMs);   // buzzer pin was high within the last withinMs
int      board_brightness (uint64_t windowMs, double *percent);  // anode on-time share over the next
                                                    // windowMs (simulates it); 0 ok, -1 CPU stopped
int      board_boost (void);                        // brightness boost pin (PD0) high
enum { PIN_INPUT, PIN_INPUT_PULLUP, PIN_OUTPUT };
int      board_pin_mode (const char *pin);          // D0..D13, A0..A5: PIN_INPUT/_PULLUP/_OUTPUT, -1 unknown
int      board_eeprom_save (const char *path);      // dump the 1 KB EEPROM to a file (0 ok)
int      board_eeprom_load (const char *path);      // load the EEPROM from a file (0 ok)
void     board_reboot (void);                       // power-on reset keeping the EEPROM
int      board_setting (const char *name, int32_t value);       // patch a Settings_t field in EEPROM (0 ok)
int      board_setting_read (const char *name, int32_t *value); // read a Settings_t field from EEPROM (0 ok)
int      board_unexpected_resets (void);            // resets other than board_reboot () (watchdog, crash)
int      board_anode_overlaps (void);               // times two tube anodes were high at once

/* ---- dcf.c ---- */
void dcf_start (avr_t *avr, time_t utc, double driftPpm, int badParity);  // transmit from UTC utc on
void dcf_stop (avr_t *avr);                         // stop, pin idle HIGH
int  dcf_active (void);                             // signal being transmitted
void dcf_wrong (int frames, long offsetSec);        // next frames announce a wrong time, valid parity
double dcf_local_ms (avr_t *avr);                   // transmitted time now, ms since local midnight

#endif // __SIM_H
