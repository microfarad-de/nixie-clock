#
# Regression tests for the Nixie Clock firmware
#
# Targets:
#   make -C test          run all test suites (currently: unit)
#   make -C test unit     host unit tests for ClockLogic.cpp (g++, sanitizers)
#   make -C test clean    remove test build output
#
# Run a subset of unit tests by name:
#   make -C test unit FILTER=dst
#

CXX      ?= g++
CXXFLAGS := -std=c++11 -O1 -g -Wall -Wextra -Werror \
            -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
BUILD    := build

UNIT_SRCS := ../ClockLogic.cpp main.cpp $(wildcard test_*.cpp)
UNIT_BIN  := $(BUILD)/unit-tests

.PHONY: all unit clean

all: unit

# MallocNanoZone=0: on macOS, AddressSanitizer reserves the address range that the
# "nano" malloc zone wants, which prints a harmless "nano zone abandoned" warning
unit: $(UNIT_BIN)
	MallocNanoZone=0 ./$(UNIT_BIN) $(FILTER)

$(UNIT_BIN): $(UNIT_SRCS) ../ClockLogic.h test.h reference.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -I.. -o $@ $(UNIT_SRCS)

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)
