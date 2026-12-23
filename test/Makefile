#
# Regression tests for the Nixie Clock firmware
#
# Targets:
#   make -C test          unit and system (what `make test` in the repo root runs,
#                         without building the firmware)
#   make -C test unit     host unit tests for ClockLogic.cpp (g++, sanitizers)
#   make -C test system   system tests: firmware ELF on simulated ATmega328P (simavr)
#   make -C test system-long   slow system tests (sim/scenarios/long: drift calibration, alarm timeout, 2-hour stopwatch limit)
# Repo root equivalents: make test, test-unit, test-sim, test-sim-long.
#   make -C test clean    remove test build output
#
# Options:
#   make -C test unit FILTER=dst                         unit tests whose name contains "dst"
#   make -C test system SCENARIOS=sim/scenarios/boot.scn run selected scenarios
#   make -C test system VERBOSE=1                        trace every scenario command
#   make -C test system JOBS=1                           scenarios run at once (default: number of CPUs)
#   make -C test system FIRMWARE_ELF=<file>              test another firmware build
#
# The system tests run the firmware ELF as built (`make` in the repo root;
# `make test` in the root builds it first),
# the simavr submodule (`git submodule update --init test/sim/simavr`)
# and libelf (`brew install libelf`). simavr bundles the AVR register headers
# it needs; a Homebrew simavr package is not used.
#

CXX      ?= g++
CXXFLAGS := -std=c++11 -O1 -g -Wall -Wextra -Werror \
            -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
BUILD    := build

UNIT_SRCS := ../ClockLogic.cpp main.cpp $(wildcard test_*.cpp)
UNIT_BIN  := $(BUILD)/unit-tests

FIRMWARE_ELF ?= ../build-pro-16MHzatmega328/nixie-clock.elf
BREW_PREFIX  := $(shell brew --prefix 2>/dev/null || echo /usr/local)
SIMAVR_SRC   := sim/simavr
SIMAVR_COPY  := $(BUILD)/simavr
SIMAVR_LIB   := $(BUILD)/libsimavr.a
SIM_SRCS     := $(wildcard sim/*.c)
SIM_BIN      := $(BUILD)/nixie-sim
SIM_CFLAGS   := -std=gnu11 -O2 -g -Wall -Wextra -Werror \
                -I$(SIMAVR_COPY)/simavr/sim -I$(SIMAVR_COPY)/simavr -I$(BREW_PREFIX)/include
SIM_LDFLAGS  := -L$(BREW_PREFIX)/lib -lelf
SCENARIOS    ?= $(sort $(wildcard sim/scenarios/*.scn))
LONG_SCENARIOS ?= $(sort $(wildcard sim/scenarios/long/*.scn))
SIM_RUN       = ./$(SIM_BIN) $(if $(VERBOSE),-v) $(if $(JOBS),-j $(JOBS)) $(FIRMWARE_ELF)

.PHONY: all unit system system-long clean

all: unit system

# MallocNanoZone=0: on macOS, AddressSanitizer reserves the address range that the
# "nano" malloc zone wants, which prints a harmless "nano zone abandoned" warning
unit: $(UNIT_BIN)
	MallocNanoZone=0 ./$(UNIT_BIN) $(FILTER)

$(UNIT_BIN): $(UNIT_SRCS) ../ClockLogic.h test.h reference.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -I.. -o $@ $(UNIT_SRCS)

system: $(SIM_BIN) $(FIRMWARE_ELF)
	$(SIM_RUN) $(SCENARIOS)

system-long: $(SIM_BIN) $(FIRMWARE_ELF)
	$(SIM_RUN) $(LONG_SCENARIOS)

$(FIRMWARE_ELF):
	@echo "Firmware not built: run 'make' in the repository root first" && false

# simavr from the submodule (fork with the timer fixes), built in a copy so that
# the build output stays in build/; rebuilt when a simavr source changes
# (also after a submodule update)
SIMAVR_DEPS := $(wildcard $(SIMAVR_SRC)/simavr/sim/*.[ch] $(SIMAVR_SRC)/simavr/cores/*.[ch])
$(SIMAVR_LIB): $(SIMAVR_DEPS) | $(BUILD)
	@test -f $(SIMAVR_SRC)/Makefile || (echo "simavr submodule missing: git submodule update --init test/sim/simavr" && false)
	rm -rf $(SIMAVR_COPY)
	mkdir -p $(SIMAVR_COPY)
	cp -R $(SIMAVR_SRC)/simavr $(SIMAVR_SRC)/Makefile.common $(SIMAVR_COPY)/
	$(MAKE) -C $(SIMAVR_COPY)/simavr RELEASE=1 HOMEBREW_PREFIX=$(BREW_PREFIX) config libsimavr
	cp $(SIMAVR_COPY)/simavr/obj-*/libsimavr.a $@

$(SIM_BIN): $(SIM_SRCS) sim/sim.h $(SIMAVR_LIB)
	$(CC) $(SIM_CFLAGS) -o $@ $(SIM_SRCS) $(SIMAVR_LIB) $(SIM_LDFLAGS)

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)
