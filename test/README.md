# Regression Tests

Two layers, both run from the command line on the Mac:

| Suite | What runs | Repo root | In `test/` | Time |
|---|---|---|---|---|
| Unit | `ClockLogic.cpp` compiled for the host with `g++`, ASan and UBSan | `make test-unit` | `make -C test unit` | ~2 s |
| System (simulation) | the firmware ELF, unmodified, on a simulated ATmega328P (simavr) with simulated buttons, DCF77 receiver, tubes, power and EEPROM: scenarios in `sim/scenarios/` | `make test-sim` | `make -C test system` | ~4 min |
| System, long | same, slow scenarios in `sim/scenarios/long/`: crystal drift calibration, calibration in the first night and accuracy over 6 simulated hours, the 30 min alarm timeout and the stopwatch limit of 1:59:59.9 | `make test-sim-long` | `make -C test system-long` | ~2 h |

`make test` in the repository root runs unit and system (not long). The root simulation targets build the firmware first; the `make -C test` ones test whatever ELF is in `build-pro-16MHzatmega328/`, so run `make` first after changing firmware code. Options such as `SCENARIOS`, `VERBOSE` and `FILTER` (below) work with both.

## Setup (once)

```sh
git submodule update --init test/sim/simavr
brew install libelf
```

That is all: simavr is built from the submodule, and its source bundles the AVR register headers for its chip models, so no AVR toolchain is needed for it (the firmware itself is built with the Arduino IDE's avr-gcc as usual). A Homebrew `simavr` package is not needed and not used. Without a Homebrew avr-gcc, simavr's Makefile prints "Please install avr-gcc"; that warning is harmless here (avr-gcc is only needed for simavr's own example firmware, which is not built).

The submodule is a fork of upstream simavr, `github.com/microfarad-de/simavr`, branch `timer-fixes`: upstream master plus timer fixes (one commit each, the commit messages explain them). Upstream simavr runs phase correct PWM timers (TimerOne, TimerTwo) at twice the real interrupt rate, so the clock would run 2x fast, and it misses the immediate tick after a timer restart that the DCF77 sync relies on. `test/Makefile` copies the submodule to `test/build/simavr` (so the build output stays out of the submodule) and builds `libsimavr.a` there; it rebuilds when a simavr source file changes, e.g. after `git submodule update`.

## Unit tests

- Framework: `test.h` (`TEST`, `CHECK`, `CHECK_EQ`), runner `main.cpp`, one `test_<area>.cpp` per area, picked up by wildcard.
- `make -C test unit FILTER=dst` runs only tests whose name contains `dst`.
- `reference.h` holds verbatim copies of the pre-refactor firmware logic (commit `fae7b73`) as oracles; tests compare `ClockLogic` against them exhaustively. Do not change behavior there. These prove the refactoring kept the behavior, including any mistakes in the original.
- Independent oracles, so that a wrong rule cannot agree with itself: the host's time zone database (`Europe/London`, `Europe/Berlin`, `Europe/Helsinki` for time zones 0-2) checks `dstActiveUtcEU` and `dstActiveEU` for every hour 2000-2099, and the host C library (`gmtime_r`) checks `dayOfWeek` and `lastSundayOfMonth` for every day 1970-2199.
- Prefer such independent oracles (standards, system libraries, hand-computed values) for new logic; when behavior changes on purpose, an equivalence test against `reference.h` has to go, the independent checks stay.
- UBSan turns signed overflow into a test failure: `dcf_delta_ms_is_exact` fails on the old int32 `delta * 1000 + ms` in `syncToDcf` (the clock is ~25 years off after a cold start). That fix changes no observable behavior on the AVR (the overflow wrapped the same way for both frames), so no scenario can show it.

## System tests

### How it works

The system tests run the same `nixie-clock.elf` that arduino-mk builds for flashing; nothing is recompiled or stubbed for the simulation.

1. `test/Makefile` passes the ELF path (`FIRMWARE_ELF`, default `../build-pro-16MHzatmega328/nixie-clock.elf`) and the scenario files to `build/nixie-sim`.
2. `nixie-sim` (`sim/scenario.c`) starts one process per scenario, up to one per CPU at a time.
3. Each process loads the ELF into a fresh simulated ATmega328P (`board_init()` in `sim/board.c`: `elf_read_firmware()`, `avr_make_mcu_by_name ("atmega328p")`, `avr_load_firmware()`). EEPROM starts erased, so the firmware initializes its default settings. The CPU starts at address 0 and runs the C runtime, `setup()` and `loop()` as on the chip (without the bootloader).
4. The scenario file is executed line by line. Commands either drive the simulation (simulated time, buttons, DCF77 signal, power) or check its state.

Harness files: `sim/board.c` (pins, ADC inputs, display decoding, EEPROM, resets), `sim/dcf.c` (DCF77 signal generator), `sim/scenario.c` (scenario parser and runner), `sim/sim.h` (their interface).

### Pass and fail

The checkpoints of a scenario are its `expect` commands; everything else sets up the situation they check. A scenario fails at the first of:

- an `expect` that does not match;
- a `run until display ... max <duration>` whose pattern does not appear in time (an implicit check: "the clock must sync to 18:0x within 4 minutes");
- a command error (unknown command or setting name, bad pattern, `eeprom load` failure), so a typo cannot let a scenario pass;
- the simulated CPU crashing or stopping.

After the last line, every scenario also checks two invariants: no unexpected reset (watchdog or crash) and never two tube anodes driven at the same time.

A failed scenario stops at the failing line; the others still run. `nixie-sim`, and with it `make`, exits nonzero if any scenario failed.

Example, abridged from `sim/scenarios/dst_autumn.scn`:

```
run 1s
setting blankScreenMode2 0       # drive: switch off the 02-05 blanking profile ...
reboot                           # ... which takes effect at the next boot
dcf 2026-10-25 00:55:00 UTC      # drive: DCF77 signal, CEST, 5 min before the change
run until display 02:5?:?? max 4min   # implicit check: synced within 4 min
run until display 02:59:59 max 4min
run 2500ms
expect display 02:00:0?          # checkpoint: 01:00 UTC = 02:00 CET
run 5s
expect display 02:00:0?          # checkpoint: no flip-back to 03:00 CEST
```

### Running

```sh
make -C test system                                         # all scenarios in sim/scenarios/
make -C test system-long                                    # all scenarios in sim/scenarios/long/
make -C test system SCENARIOS=sim/scenarios/dst_autumn.scn  # one scenario (also works for long/ ones)
make -C test system SCENARIOS=... VERBOSE=1                 # trace every command with the simulated time
make -C test system FIRMWARE_ELF=/path/to/other.elf         # test another build (e.g. an older commit)
DCF_TRACE=1 make -C test system SCENARIOS=...               # log every generated DCF77 pulse
```

Output: one line per scenario (`ok` or `FAIL`, simulated and wall time). A failure prints the file, line, simulated time, and expected and actual value, for example:

```
    dst_spring.scn:19: [t=4:04.506] expected display 03:00:0?, actual 01:59:02
FAIL  dst_spring.scn (simulated 245 s in 24.0 s)
```

### Scenarios

| Scenario | Checks |
|---|---|
| `pins.scn` | every Arduino pin is configured: unused A4/A5 are inputs with pull-up (no floating pins), the used pins are outputs or inputs as wired, also in power save |
| `boot.scn` | blank EEPROM boots with defaults; the clock counts exactly one second per simulated second |
| `dcf_sync.scn` | DCF77 sets the time on the second complete frame; the comma of tube 1 follows the pulses while syncing and goes off after; the display matches DCF77 to the second |
| `dcf_reject.scn` | frames with bad parity leave the time unchanged; a valid signal afterwards syncs |
| `dcf_false.scn` | false positives (wrong time, valid parity): a single wrong frame, two wrong frames that disagree, and a wrong frame during a cold start never set the time |
| `dcf_calib_wait.scn` | no nightly calibration sync when 03:00 comes less than 12 h after the cold start sync |
| `dst_spring.scn` | 2026-03-29: 02:00 CET becomes 03:00 CEST |
| `dst_autumn.scn` | 2026-10-25: 03:00 CEST becomes 02:00 CET at the very second, no flip-back |
| `dst_setting.scn` | automatic DST switched on minutes before the October change: CEST at once, CET at the change |
| `menu_date.scn` | plus/minus cycle time, date, week, alarm display; 60 s menu timeout |
| `set_time.scn` | manual time and date setting: hour/minute wrap, seconds reset, day wrap, day clamped to the month length, calendar week adjustment; DST re-evaluated by the date setting (no jump at the next hour change); a DCF77 resync at the next full hour after a manual change |
| `set_time_edges.scn` | limits and wraps of the manual setting: hour minus 00 -> 23, seconds >= 30 round up, day minus wraps to the month length, month minus January -> December, year held at 2001 and 2130 (accelerated scrolling), day clamped to 29 in a leap year, calendar week held at 1 and 53 |
| `settings_menu.scn` | settings editor via the service display: all 16 settings in order, wrap at both limits, negative values (comma), drift correction, auto brightness and boost toggles; a changed time zone applies at once; values reach the EEPROM |
| `settings_dcf.scn` | DCF77 sync switched off (2.1): none after power-up or at the full hour, but a manual start works; signal indicator off (2.2): the comma stays lit while syncing |
| `settings_time.scn` | daylight saving time always on (1.2 = 1) and calendar weeks starting on Sunday (1.3 = 7) |
| `settings_hours.scn` | changed hours of blanking profile 2 (4.2, 4.3) and of the cathode poisoning prevention (5.1, 5.2) take effect |
| `blinking.scn` | the digits being set blink and light up at once on a button press; the display blinks once when a long press leaves a setting, starts/stops/resets the countdown or resets the stopwatch, not when it opens a setting or changes the brightness |
| `alarm_set.scn` | alarm time and day mode set in the menu (all modes, both directions); on a Saturday a weekdays alarm stays silent and a weekends alarm rings; long plus stops it; values reach the EEPROM |
| `alarm_corrupt.scn` | out-of-range alarm settings in EEPROM are repaired at boot; long plus toggles the alarm on (repaired last mode) and off |
| `alarm.scn` | enable the alarm in the alarm display; it rings at the set time, mode snoozes (comma blinks), long mode cancels the snooze |
| `alarm_snooze.scn` | silent until the last second before the alarm; the display blinks while ringing; a snoozed alarm rings again after 8 min; a long press while ringing stops it for good |
| `alarm_cancel.scn` | a long press of any button cancels a snooze and blinks the display once; no further ringing |
| `stopwatch.scn` | stopwatch (Timer2) reads 60.0 s after 60.05 s; long mode resets it; pause freezes the split time (blinking) while counting goes on |
| `countdown.scn` | countdown timer counts down, buzzes at zero, mode stops the buzzer |
| `countdown_edges.scn` | minutes beyond 59 carry into the hour (accelerated scrolling); long mode pauses a running countdown and resets a paused one to the set time; a whole hour (1:00:00) stays 1:00:00 on reset (regression test for the `ChronoClass::roundup` fix) |
| `service_menu.scn` | service display: the 5 values (Timer1 period, tube uptime, last sync date and time, firmware version) with their scrolling, plus/minus wrap |
| `service_calibration.scn` | the calibration value (µs per second and 1/64 µs) for a fast and a slow crystal, and after a change through setting 1.4 |
| `service_sync.scn` | last sync date and time: zeros before the first sync, then the local (summer) time of the first and the second sync; a rejected frame does not change it |
| `blanking.scn` | weekday profile 08-17 darkens the tubes at 08:00 and lights them at 17:00 |
| `blanking_modes.scn` | profile 1 schedules off, every day, weekdays and weekends on a Monday and a Saturday |
| `blanking_wake.scn` | profile 2: a button wakes the blanked display, the service display re-arms the blanking, the window end lights the tubes; permanent blanking (mode 4) |
| `slot_machine.scn` | "slot machine" effect every minute (mode 2) or every 10 minutes (mode 3): each tube shows all ten digits, then the time again; only in the time display |
| `cpp_hour.scn` | cathode poisoning prevention at a preset hour (mode 1): every 10 s all digits cycle with commas lit at maximum brightness, overriding blanking |
| `brightness.scn` | long minus dims, the light sensor (A0) moves along the brightness LUT, the LUT survives a cold boot, the boost pin takes over above 99 |
| `brightness_light.scn` | light sensor dimming in detail: a sweep from a bright room (0 V) to a dark room (5 V) never makes the display brighter, the filter changes brightness gradually, no sampling while a button is held, the dim end of the LUT reaches 0, no effect with auto-adjustment off |
| `power_loss.scn` | without external power the tubes go dark and the time keeps running; it is correct when power returns |
| `uptime.scn` | the tube runtime counter runs only while the display is active, not while blanked or in power save; the service display shows it in hours |
| `deep_sleep.scn` | supercapacitor below the threshold: deep sleep on watchdog ticks keeps the time within seconds, DCF77 resync at once after power returns |
| `eeprom_persist.scn` | a setting survives power loss plus cold boot (power save writes the settings) |
| `nightly_eeprom.scn` | the 01:00 write-back saves settings changed outside the settings menu |
| `long/calibration.scn` | a crystal 200 ppm fast is measured over 30+ min between two syncs and `timerPeriod` is corrected by about +12,800 |
| `long/drift_settled.scn` | after the calibration the clock stays in step for an hour and the next sync keeps `timerPeriod` within ±100 (1.6 ppm) of the ideal value |
| `long/accuracy.scn` | after a cold start the clock syncs and calibrates at 03:00 of the next night, 12.6 h later, and is still within 15 ms of DCF77 after 6 h without a sync |
| `long/alarm_timeout.scn` | an alarm nobody stops ends after 30 min and does not ring again |
| `long/stopwatch_cap.scn` | the stopwatch marks the hour (comma on tube 4) and stops at 1:59:59.9 (2 simulated hours) |

By design: the calendar week is `week_of_year () + 1` (avr-libc), not ISO 8601; in some years it differs by one (2001, starting on a Monday, shows week 2 on January 1) and the user corrects it with the week adjustment (`calWeekAdjust`). `set_time_edges.scn` expects the firmware's value.

### Simulated hardware

| Hardware | Simulation |
|---|---|
| Tubes | Anodes (pins 12, 11, 10, 7, 4, 2), BCD (9, 6, 5, 8) and comma (13) are watched; each tube's digit is latched when its anode goes high. A tube not lit for 40 ms is dark. Brightness = share of time an anode is high (the firmware shortens the on-time within each 3 ms tube slot; at most ~88%). Brightness values 0..99 map linearly to the on-time (27 µs per step); values 0..2 all give the ~21 µs floor of the polling main loop. |
| Brightness boost | Pin 0 (PD0) is watched |
| Buttons mode/plus/minus | A2/A3/A1 at 0 V (pressed) or 5 V, driven both as digital level (the firmware reads them as digital inputs, debounced over ~20 ms by `Button.read ()`) and as voltage (older firmware read them with the ADC) |
| DCF77 receiver | Pin 3: complete DCF77 frames (time of the next minute, CET/CEST computed independently by the EU rule, parity bits), 100/200 ms pulses, no pulse in second 59 |
| External power | A6 (5 V or 0 V) together with pin 3 (the receiver output is low without power) |
| Supercapacitor | A7 = 1.0 V (930 counts against the internal 1.1 V reference, above the 800 deep sleep threshold); `adc A7 700` for deep sleep |
| Light sensor | A0 = 2.5 V. On the board a photoresistor from A0 to ground with a 67 kOhm pull-up to 5 V: bright light pulls A0 towards 0 V (brightest LUT end), darkness towards 5 V (dimmest end). The harness sets the voltage directly, without a photoresistor model. The firmware filters it slowly, starting from 0 at boot, so let 30 s pass before checking brightness. The filter `(avg * 31 + adc) >> 5` truncates: a rising voltage (the room getting darker) stops up to 31 counts short, so 5 V ends at about 992 counts, LUT index 61, never 62 or 63 |
| Watchdog | simavr watchdog: in deep sleep its interrupt counts the seconds, 1.024 s each (128 kHz / 2^17) |
| EEPROM | simavr EEPROM, starts erased (0xFF); survives `reboot` |

Boot time is 2001-01-01 00:00 UTC, shown as 01:00:00 (time zone +1).

### Scenario commands

One command per line, `#` starts a comment. Durations: `ms`, `s`, `min`, `h` (e.g. `1500ms`, `4min`). Display patterns have six characters, most significant tube first, with optional `:` or `.` separators: a digit, `-` for a dark tube, `?` for any.

Drive the simulation:

| Command | Meaning |
|---|---|
| `run <duration>` | simulate |
| `run until display <pattern> [max <duration>]` | simulate until the display matches (default max 10 min); fails on timeout, so it is also a check |
| `press <mode\|plus\|minus> [<duration>]` | press (default 150 ms) and release, then 150 ms for the debounce filter |
| `hold <button>` / `release <button>` | press or release without simulating |
| `dcf <YYYY-MM-DD> <HH:MM[:SS]> [UTC] [badparity] [drift <ppm>]` | start the DCF77 signal at that UTC time; `badparity` corrupts the minute parity; `drift` makes the DCF77 time base slower by `ppm` (same as a fast crystal) |
| `dcfwrong <frames> <offset>` | the next frames, from the next full minute on, announce a time that is ahead by the offset (full minutes, e.g. `1h`) with valid parity |
| `nodcf` | stop the signal (pin stays high) |
| `adc <A0..A7> <mV>` | set an analog input |
| `power off` / `power on` | external power loss and return; a running DCF77 signal goes on in the background and is received again when power returns |
| `setting <name> <value>` | patch a `Settings_t` field in the simulated EEPROM; takes effect at the next `reboot` (names: `settingsLayout` in `sim/board.c`) |
| `reboot` | power-on reset, EEPROM kept |
| `eeprom save\|load <file>` | dump or load the 1 KB EEPROM |
| `print` | print the display with the simulated time (debugging, no check) |

Check (the checkpoints; a mismatch fails the scenario):

| Command | Passes if |
|---|---|
| `expect display <pattern>` | the display matches now (read once stable, not during a digit change) |
| `expect comma <tube> on\|off` | the comma of tube 0 (rightmost) .. 5 is lit or dark |
| `expect comma <tube> blinking\|solid` | the comma blinks / stays lit over the next 3 s, which this command simulates |
| `expect blinks <min> <max> <duration>` | the whole display goes dark that many times within the duration, which this command simulates (e.g. `1 1 2s` for a single blink) |
| `expect alldigits <duration>` | every tube shows all ten digits within the duration, which this command simulates |
| `expect accuracy <min> <max>` | the displayed time is ahead of the transmitted DCF77 time by that many ms (negative: late); needs the time display and a running signal, takes about 5 s |
| `expect buzzer on\|off` | the buzzer pin was active / inactive within the last second |
| `expect brightness <min> <max>` | the anode on-time share (percent) over the next 200 ms, which this command simulates, is in the range (`-v` prints the value) |
| `expect boost on\|off` | the brightness boost pin is high / low now |
| `expect pin <D0..D13\|A0..A5> input\|input-pullup\|output` | the pin is configured that way now (from `DDRx`/`PORTx`) |
| `expect setting <name> <min> [<max>]` | the `Settings_t` field in EEPROM is in the range (the firmware writes RAM settings back at 01:00 and on power loss) |

### Adding a scenario

1. Write `sim/scenarios/<feature>.scn`. Start with a comment that says what is checked and why.
2. Keep it under a few simulated minutes (the simulator runs about 10x real time); put slower ones in `sim/scenarios/long/`.
3. Defaults that can get in the way: the second blanking profile darkens the tubes 02:00-05:00 every day, the first one 08:00-17:00 on weekdays, and the slot machine effect runs every 10 minutes. Switch them off with `setting blankScreenMode2 0`, `setting cathodePoisonPrevent 0` and `reboot`.
4. Timing of the first DCF77 sync after boot: the first complete frame is rejected (the clock is 25 years off) and the second is accepted, so the time is set 2-3 minutes after `dcf` (2 only when the signal starts within about 2 s of boot). Start the signal at least 4 minutes before the moment under test.
5. Check that the scenario fails when the behavior it covers is broken (temporarily break the firmware, `make`, run it).

A bug fix in firmware behavior (not only `ClockLogic`) gets a scenario that fails without the fix.

### Known simulation limits

- `Settings_t` field offsets are hard-coded in `sim/board.c`; update them when the struct changes (`setting` fails if the reset code is not at its offset).
- Timer behavior that upstream simavr gets wrong and the fork's `timer-fixes` branch fixes: phase correct PWM periods (2x too fast), the immediate overflow after stopping a timer, writing TCNT = 0 and starting it (which `syncToDcf` relies on; checked on hardware), the counter value lost when a timer is stopped and started (which `setPeriod` does; the calibrated clock lost 1.4 ppm), and timers switched off in the power reduction register (PRR) still raising interrupts (Timer1 kept counting in deep sleep, `millis()` in power save). Upstream fixed the unmapped Timer2 modes 1 and 5 itself (2026-08). Other simavr behavior is upstream's.
- A timer switched off in PRR keeps its phase in the simulation (no events, but the counter is not frozen as on the chip): after it is switched on again, its next tick can come up to one period earlier or later than on hardware.
- Sleep modes do not stop clocks in simavr; the firmware switches its timers off in PRR anyway, which is modeled.
- Checks exactly on a second boundary race the tick (the display updates a few ms after it): check mid-second, e.g. `run 3500ms` instead of `run 3s` after starting a signal at a full second.
- simavr's sleep callback waits in real time; `board.c` replaces it, so power save mode does not slow the simulation down.
