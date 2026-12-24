# Nixie Clock Firmware

DCF77 radio-controlled 6-tube (IN-8-2) Nixie clock. Arduino C++ for an ATmega328P (Arduino Pro Mini, 8-bit AVR, 2 KB RAM, 1 KB EEPROM). Current version is in `nixie-clock.ino` (`VERSION_MAJOR/MINOR/MAINT`). GPL v3.

## Layout

- `nixie-clock.ino` - everything central: `setup()`/`loop()`, Timer1/Timer2 ISRs, DCF77 sync and drift calibration, EU DST, settings (`Settings_t` + `SettingsLut`), menu state machine, power saving.
- `ClockLogic.{h,cpp}` - hardware-free pure logic used by the `.ino` (EU DST rule, calendar helpers, blanking window, DCF acceptance, drift calibration, timer fractions). Only `<stdint.h>`, no Arduino includes, so it compiles on the host.
- `test/` - regression tests (see Tests and `test/README.md`): host unit tests for `ClockLogic`, and `test/sim/` system tests that run the firmware ELF in simavr (`test/sim/simavr` submodule, the user's simavr fork with timer fixes, harness `board.c`/`dcf.c`/`scenario.c`, scenarios `scenarios/*.scn`). Not compiled into the firmware.
- `Nixie.{h,cpp}` - multiplexed display driver (K155ID1 BCD decoder, 6 anodes, commas). `Nixie.refresh()` must be called often.
- `Brightness.{h,cpp}` - light-sensor auto-dimming, brightness LUT in EEPROM, boost pin.
- `Features.{h,cpp}` - `BuzzerClass`, `AlarmClass`, `CdTimerClass`, `StopwatchClass`, `ChronoClass`.
- `BuildDate.h` - build date (include is commented out in the `.ino`).
- `src/` - git submodules (TimerOne, TimerTwo, Dcf, Adc, Button, Nvm, MathMf). Do not edit them here; they live in separate repos. Init with `git submodule update --init` (URLs use SSH).
- `arduino-mk/` - submodule, Arduino-Makefile used by `Makefile`.
- `doc/` - schematic PNG, BOM, user manual PDF.
- `release.sh` - stamps version/date into the `.ino` header and zips the source with submodules.

## Build

- Arduino IDE: the parent folder name must equal the sketch name (`nixie-clock`). Open `nixie-clock.ino`, Verify/Upload.
- CLI: `make` from the repo root (arduino-mk; `ARDMK_DIR` is set in the `Makefile`, `ARDUINO_DIR` is auto-detected from `/Applications/Arduino.app`). Output and the flash/RAM report go to `build-pro-16MHzatmega328/`. Uploading needs `MONITOR_PORT` and the custom bootloader from github.com/microfarad-de/bootloader.
- Debug flags are `#define`s at the top of `nixie-clock.ino`: `SERIAL_DEBUG` (RS232 log at 115200; disables buzzer and brightness boost because they share pins 0/1), `DEBUG_VALUES` (extra service-menu values), `NIXIE_UPTIME_RESET`. Keep them commented out in commits.

## Tests

- Root targets: `make test` (unit + simulation, ~4 min), `make test-unit`, `make test-sim`, `make test-sim-long` (the simulation ones build the firmware first). Parts in `test/`: `make -C test unit` (host `g++`, `-Werror`, ASan/UBSan, about 2 s; `FILTER=dst` runs only tests whose name contains `dst`), `make -C test system` (all `test/sim/scenarios/*.scn` in parallel, about 4 min; `SCENARIOS=...`, `VERBOSE=1`, `FIRMWARE_ELF=...`), `make -C test system-long` (`scenarios/long/`: drift calibration, calibration in the first night and accuracy over 6 h, alarm timeout and stopwatch limit, about 2 h; not part of `make test`).
- System test setup: `git submodule update --init test/sim/simavr` and `brew install libelf`. simavr is built from a copy of the submodule in `test/build/simavr`. The submodule is the fork `github.com/microfarad-de/simavr`, branch `timer-fixes` (upstream simavr runs phase correct timers 2x fast, misses the immediate tick after a timer restart and loses the counter value when a timer is stopped); simulator fixes go there as commits, not into this repo; no Homebrew simavr or AVR toolchain beyond the Arduino IDE's is needed. How scenarios work, pass/fail rules and the command reference: `test/README.md`.
- Framework: `test/test.h` (`TEST`, `CHECK`, `CHECK_EQ`), runner `test/main.cpp`, one `test/test_<area>.cpp` per area, picked up by wildcard.
- `test/reference.h` holds verbatim copies of the pre-refactor firmware logic (commit `fae7b73`) as oracles; the tests prove `ClockLogic` matches them exhaustively. Do not change behavior there; it documents the old code.
- Rules: new pure logic goes into `ClockLogic` with a unit test; a fix of firmware behavior (menu, display, DCF, power, EEPROM) gets a `.scn` scenario that fails without the fix. After changing firmware code run `make test` and report the flash/RAM delta.
- Changing `Settings_t` layout: update `settingsLayout` in `test/sim/board.c`.
- Not covered by the simulation: real DCF77 noise, the analog side of the display (tube current, the boost circuit itself; the scenarios check the PWM duty and the boost pin), exact watchdog timing in deep sleep (simavr 1.024 s), upload/bootloader. Verify those on hardware or with `SERIAL_DEBUG`.

## Conventions and gotchas

- Cooperative loop, no RTOS: keep `loop()` steps short and keep calling `Nixie.refresh()` between steps, otherwise the display flickers. Never block (no `delay()`).
- Shared state with ISRs: `G.timer1TickFlag`, `timer2*Counter`, system time. Use `volatile`, and `cli()/sei()` around multi-byte writes (see `syncToDcf`).
- No pin is left uninitialized: unconnected pins are `INPUT_PULLUP` (`UNUSED0_PIN`/`UNUSED1_PIN` = A4/A5, set at the start of `setup()`), so they do not float and draw current. When a pin's use changes, update the `#define`s and `test/sim/scenarios/pins.scn`, which checks every pin.
- RAM and flash are tight: use `F("...")` for strings, avoid `String`, `float` and heap allocation.
- `Settings_t` is stored raw in EEPROM at address 0, and the brightness LUT follows it. Changing the struct layout or size invalidates stored data and moves `EEPROM_BRIGHTNESS_ADDR`. Add new fields by consuming a `reserved*` slot, keep the size unchanged, and add a `SettingsLut` entry (id digits, min, max, default) if it is user-editable. Bump `SETTINGS_LUT_SIZE` when adding entries.
- `SettingsLut` values are `int8_t`; bools are stored as 0/1.
- Time: `G.systemTime` is UTC; `G.localTm` is the local time derived via `convertToLocalTime()` (time zone + DST). DST is automatic EU only (time zones 0..2) when `Settings.dstEnabled == 2`: `updateDigits()` derives it every second from UTC (`dstFromSystemTime` -> `dstActiveUtcEU`), never from the displayed time, which is ambiguous in the repeated October hour. Only while the user sets the time or date does it follow the entered local time (`dstFromLocalTime` -> `dstActiveEU`).
- DCF sync is weekly (`DCF_SYNC_WDAY`/`DCF_SYNC_HOUR`) or hourly while `G.manuallyAdjusted`. While `G.calibrationPending` (the last sync did not calibrate, e.g. after a cold start or with the clock 60 s or more off) it also syncs nightly at `DCF_SYNC_HOUR`, at least `DCF_CALIB_MIN_HOURS` after the last sync. Crystal drift calibration (`timerCalibrate`) only runs when the gap since the last sync is over 30 min.
- Menu enums in `MenuState_e` come in `_E` (entry) / non-`_E` pairs and the code relies on their exact order; do not reorder.
- Style: 2-space indent, `Type name (args)` with a space before the parenthesis, each function followed by a `/*********/` separator, section banners in `/***** ... *****/` blocks.

## Docs

- Keep `README.md` and the version/date header in `nixie-clock.ino` accurate. `release.sh` rewrites the header Version/Date lines.
