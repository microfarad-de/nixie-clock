/*
 * Test runner: executes all registered tests, prints a summary and
 * returns a nonzero exit code if any check failed.
 *
 * Optional argument: run only the tests whose name contains this string,
 * e.g. `build/unit-tests dst`.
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

#include <cstring>
#include "test.h"

namespace test {

int currentFailures   = 0;
int maxReportsPerTest = 10;

TestCase *&registry (void) {
  static TestCase *head = nullptr;
  return head;
}

void reportFailure (const char *file, int line, const char *expr) {
  if (++currentFailures > maxReportsPerTest) return;
  std::printf ("    %s:%d: CHECK (%s) failed\n", file, line, expr);
}

} // namespace test


int main (int argc, char **argv) {
  const char *filter = argc > 1 ? argv[1] : nullptr;
  int run = 0, failed = 0;

  // registry is built in reverse order of registration; reverse it for readable output
  test::TestCase *list = nullptr;
  for (test::TestCase *tc = test::registry (); tc; ) {
    test::TestCase *next = tc->next;
    tc->next = list;
    list = tc;
    tc = next;
  }

  for (test::TestCase *tc = list; tc; tc = tc->next) {
    if (filter && !std::strstr (tc->name, filter)) continue;
    test::currentFailures = 0;
    tc->fn ();
    run++;
    if (test::currentFailures) {
      failed++;
      if (test::currentFailures > test::maxReportsPerTest) {
        std::printf ("    ... %d more failed checks not shown\n",
                     test::currentFailures - test::maxReportsPerTest);
      }
      std::printf ("FAIL  %s (%d failed checks)\n", tc->name, test::currentFailures);
    }
    else {
      std::printf ("ok    %s\n", tc->name);
    }
  }

  std::printf ("\n%d tests, %d passed, %d failed\n", run, run - failed, failed);
  return failed ? 1 : 0;
}
