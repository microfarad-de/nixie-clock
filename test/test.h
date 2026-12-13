/*
 * Minimal unit test framework for host-side regression tests
 *
 * Usage:
 *   TEST (name) { CHECK (cond); CHECK_EQ (actual, expected); }
 *
 * Tests register themselves at static initialization time and are run by
 * main.cpp. A failing check prints file:line and the values involved and
 * marks the test as failed; the test continues with the next check.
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

#ifndef __TEST_H
#define __TEST_H

#include <cstdio>
#include <cstdint>

namespace test {

typedef void (*TestFn) (void);

struct TestCase {
  const char *name;
  TestFn      fn;
  TestCase   *next;
};

TestCase *&registry (void);
extern int currentFailures;   // failed checks in the running test
extern int maxReportsPerTest; // limit output of failing checks inside loops

struct Registrar {
  Registrar (TestCase *tc) {
    tc->next = registry ();
    registry () = tc;
  }
};

void reportFailure (const char *file, int line, const char *expr);

template <typename A, typename B>
void reportMismatch (const char *file, int line, const char *actualExpr, const char *expectedExpr,
                     const A &actual, const B &expected) {
  if (++currentFailures > maxReportsPerTest) return;
  std::printf ("    %s:%d: CHECK_EQ (%s, %s)\n      actual:   %lld\n      expected: %lld\n",
               file, line, actualExpr, expectedExpr, (long long)actual, (long long)expected);
}

} // namespace test


#define TEST(name) \
  static void test_##name (void); \
  static test::TestCase testCase_##name = { #name, test_##name, nullptr }; \
  static test::Registrar testRegistrar_##name (&testCase_##name); \
  static void test_##name (void)

#define CHECK(cond) \
  do { if (!(cond)) test::reportFailure (__FILE__, __LINE__, #cond); } while (0)

#define CHECK_EQ(actual, expected) \
  do { \
    const auto a_ = (actual); \
    const auto e_ = (expected); \
    if (!(a_ == e_)) test::reportMismatch (__FILE__, __LINE__, #actual, #expected, a_, e_); \
  } while (0)


#endif // __TEST_H
