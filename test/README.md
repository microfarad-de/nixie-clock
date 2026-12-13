# Regression tests

Two layers, both run from the command line on the Mac:

| Layer | What runs | Command | Time |
|---|---|---|---|
| Unit | `ClockLogic.cpp` compiled for the host with `g++`, ASan and UBSan | `make -C test unit` | ~2 s |
| System | the firmware ELF, unmodified, on a simulated ATmega328P (simavr) with simulated buttons, DCF77 receiver, tubes, power and EEPROM | `make -C test system` | ~1 min |

`make test` in the repository root builds the firmware and runs both. `make -C test system-long` runs the slow scenarios in `sim/scenarios/long/` (simulated hours).

## Setup (once)

```sh
git submodule update --init test/sim/simavr
brew trust osx-cross/avr && brew install simavr   # brings libelf and the avr-libc headers
```

The Homebrew simavr itself is not used: simavr 1.8 runs phase correct PWM timers (TimerOne, TimerTwo) at twice the real interrupt rate, so the clock would run 2x fast, and it misses the immediate tick after a timer restart that the DCF77 sync relies on. `test/Makefile` copies the submodule to `test/build/simavr`, applies `sim/simavr-timer.patch` (the header of that file explains the fix) and builds `libsimavr.a` from the copy. The submodule itself stays unmodified.

## Unit tests

- Framework: `test.h` (`TEST`, `CHECK`, `CHECK_EQ`), runner `main.cpp`, one `test_<area>.cpp` per area, picked up by wildcard.
- `make -C test unit FILTER=dst` runs only tests whose name contains `dst`.
- `reference.h` holds verbatim copies of the pre-refactor firmware logic (commit `fae7b73`) as oracles; tests compare `ClockLogic` against them exhaustively. Do not change behavior there.

## System tests

Each scenario file in `sim/scenarios/` runs on a freshly powered-up simulator with blank EEPROM (so the firmware starts with its default settings), in its own process; scenarios run in parallel.

```sh
make -C test system                                         # all scenarios
make -C test system SCENARIOS=sim/scenarios/dst_autumn.scn  # one scenario
make -C test system SCENARIOS=... VERBOSE=1                 # trace every command with the simulated time
make -C test system FIRMWARE_ELF=/path/to/other.elf         # test another build (e.g. an older commit)
DCF_TRACE=1 make -C test system SCENARIOS=...               # log every generated DCF77 pulse
```

Output: one line per scenario (`ok` or `FAIL`, simulated and wall time). A failure prints the file, line, simulated time, and expected and actual value, for example:

```
    dst_spring.scn:19: [t=4:04.506] expected display 03:00:0?, actual 01:59:02
FAIL  dst_spring.scn (simulated 245 s in 24.0 s)
```

Every scenario also checks two invariants at the end: no unexpected reset (watchdog or crash) and never two anodes driven at the same time.

### Simulated hardware

| Hardware | Simulation |
|---|---|
| Tubes | Anodes (pins 12, 11, 10, 7, 4, 2), BCD (9, 6, 5, 8) and comma (13) are watched; each tube's digit is latched when its anode goes high. A tube not lit for 40 ms is dark. |
| Buttons mode/plus/minus | A2/A3/A1 at 0 V (pressed) or 5 V |
| DCF77 receiver | Pin 3: complete DCF77 frames (time of the next minute, CET/CEST computed independently by the EU rule, parity bits), 100/200 ms pulses, no pulse in second 59 |
| External power | A6 (5 V or 0 V) together with pin 3 (the receiver output is low without power) |
| Supercapacitor | A7 = 1.0 V (930 counts against the internal 1.1 V reference, above the 800 deep sleep threshold) |
| Light sensor | A0 = 2.5 V |
| EEPROM | simavr EEPROM, starts erased (0xFF); survives `reboot` |

Boot time is 2001-01-01 00:00 UTC, shown as 01:00:00 (time zone +1).

### Scenario commands

One command per line, `#` starts a comment. Durations: `ms`, `s`, `min`, `h` (e.g. `1500ms`, `4min`). Display patterns have six characters, most significant tube first, with optional `:` or `.` separators: a digit, `-` for a dark tube, `?` for any.

| Command | Meaning |
|---|---|
| `run <duration>` | simulate |
| `run until display <pattern> [max <duration>]` | simulate until the display matches (default max 10 min), fail on timeout |
| `press <mode\|plus\|minus> [<duration>]` | press (default 150 ms) and release, then 150 ms for the debounce filter |
| `hold <button>` / `release <button>` | press or release without simulating |
| `dcf <YYYY-MM-DD> <HH:MM[:SS]> [UTC] [badparity] [drift <ppm>]` | start the DCF77 signal at that UTC time; `badparity` corrupts the minute parity; `drift` makes the DCF77 time base slower by `ppm` (same as a fast crystal) |
| `nodcf` | stop the signal (pin stays high) |
| `adc <A0..A7> <mV>` | set an analog input |
| `power off` / `power on` | external power loss and return |
| `setting <name> <value>` | patch a `Settings_t` field in the simulated EEPROM; takes effect at the next `reboot` (names: `settingsLayout` in `sim/board.c`) |
| `reboot` | power-on reset, EEPROM kept |
| `eeprom save\|load <file>` | dump or load the 1 KB EEPROM |
| `expect display <pattern>` | display now (read once stable, not during a digit change) |
| `expect comma <tube> on\|off` | comma of tube 0 (rightmost) .. 5 |
| `expect buzzer on\|off` | buzzer pin active within the last second |
| `expect setting <name> <min> [<max>]` | value of a `Settings_t` field in EEPROM (the firmware writes RAM settings back at 01:00 and on power loss) |
| `print` | print the display (debugging) |

### Adding a scenario

1. Write `sim/scenarios/<feature>.scn`. Start with a comment that says what is checked and why.
2. Keep it under a few simulated minutes (the simulator runs about 10x real time); put slower ones in `sim/scenarios/long/`.
3. Defaults that can get in the way: the second blanking profile darkens the tubes 02:00-05:00 every day, the first one 08:00-17:00 on weekdays, and the slot machine effect runs every 10 minutes. Switch them off with `setting blankScreenMode2 0`, `setting cathodePoisonPrevent 0` and `reboot`.
4. Timing of the first DCF77 sync after boot: the first complete frame is rejected (the clock is 25 years off) and the second is accepted, so the time is set 2-3 minutes after `dcf` (2 only when the signal starts within about 2 s of boot). Start the signal at least 4 minutes before the moment under test.
5. Check that the scenario fails when the behavior it covers is broken (temporarily break the firmware, `make`, run it).

A bug fix in firmware behavior (not only `ClockLogic`) gets a scenario that fails without the fix.

### Known simulation limits

- `Settings_t` field offsets are hard-coded in `sim/board.c`; update them when the struct changes (`setting` fails if the reset code is not at its offset).
- Deep sleep (supercapacitor below threshold, watchdog interrupt time keeping) is not covered yet.
- Timer behavior that simavr 1.8 gets wrong and `sim/simavr-timer.patch` fixes: phase correct PWM periods (2x too fast), unmapped Timer2 modes 1 and 5, and the immediate overflow after stopping a timer, writing TCNT = 0 and starting it (which `syncToDcf` relies on; checked on hardware). The patch header explains each.
- simavr's sleep callback waits in real time; `board.c` replaces it, so power save mode does not slow the simulation down.
