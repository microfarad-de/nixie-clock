/*
 * Nixie Clock system test harness: scenario runner
 *
 * Usage: nixie-sim [-v] [-j jobs] <firmware.elf> <scenario.scn>...
 * Each scenario runs in its own process on a freshly powered-up simulator with
 * blank EEPROM; up to <jobs> scenarios (default: number of CPUs) run in parallel.
 * Exit code 0 if all scenarios pass. See test/README.md for the commands.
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
#include <strings.h>
#include <time.h>
#include <stdarg.h>
#include <unistd.h>
#include <sys/wait.h>
#include "sim.h"

#define MAX_TOKENS 12
#define MAX_JOBS   32
#define CYCLES_PER_MS (SIM_FREQUENCY / 1000)

static int verbose;  // -v: print every command with the simulated time

/* Position in the scenario file, for error messages */
typedef struct {
  const char *file;
  int         line;
} Ctx;


/* Simulated time since power-up as "m:ss.mmm" */
static void simTime (char *out, size_t n) {
  uint64_t ms = board_ms ();
  snprintf (out, n, "%llu:%02llu.%03llu", (unsigned long long)(ms / 60000),
            (unsigned long long)(ms / 1000 % 60), (unsigned long long)(ms % 1000));
}


/*
 * Report a failed command: "file:line: [t=...] message". fmt takes exactly two %s
 * arguments (pass "" for unused ones). Always returns -1, which ends the scenario.
 */
static int fail (const Ctx *c, const char *fmt, const char *a, const char *b) {
  char t[32];
  simTime (t, sizeof t);
  printf ("    %s:%d: [t=%s] ", c->file, c->line, t);
  printf (fmt, a, b);
  printf ("\n");
  return -1;
}


/* "250ms", "5s", "3min", "1h" -> milliseconds; -1 on error */
static long long parseDuration (const char *s) {
  char *end;
  double v = strtod (s, &end);
  if (end == s) return -1;
  if (!strcmp (end, "ms"))  return (long long)v;
  if (!strcmp (end, "s"))   return (long long)(v * 1000);
  if (!strcmp (end, "min")) return (long long)(v * 60000);
  if (!strcmp (end, "h"))   return (long long)(v * 3600000);
  return -1;
}


/* Normalize a display pattern: drop ':' and '.', expect 6 characters of 0-9, '?', '-' */
static int normalizePattern (const char *in, char out[7]) {
  int n = 0;
  for (; *in; in++) {
    if (*in == ':' || *in == '.') continue;
    if (n >= 6) return -1;
    if (!((*in >= '0' && *in <= '9') || *in == '?' || *in == '-')) return -1;
    out[n++] = *in;
  }
  out[n] = 0;
  return n == 6 ? 0 : -1;
}


/* Display matches a normalized pattern: '?' matches anything (also a dark tube) */
static int matches (const char *display, const char *pattern) {
  for (int i = 0; i < 6; i++) {
    if (pattern[i] != '?' && pattern[i] != display[i]) return 0;
  }
  return 1;
}


/* 6 display characters as "HH:MM:SS" for messages */
static void formatDisplay (const char *d, char out[16]) {
  snprintf (out, 16, "%c%c:%c%c:%c%c", d[0], d[1], d[2], d[3], d[4], d[5]);
}


/* Simulate ms milliseconds; 0, or -1 if the CPU stopped */
static int runMs (long long ms) {
  return board_run_until (board_cycle () + (uint64_t)ms * CYCLES_PER_MS);
}


/* Read the display once it is stable (not in the middle of a digit change); runs up to 100 ms */
static int readDisplay (char disp[7]) {
  for (int i = 0; i < 100; i++) {
    if (board_display (disp)) return 0;
    if (runMs (1)) return -1;
  }
  board_display (disp);
  return 0;  // a display that keeps changing (slot machine effect) is reported as is
}


/* Simulate ms and count how often the whole display goes dark; -1 if the CPU stopped */
static int countBlinks (long long ms) {
  char disp[7];
  int blinks = 0, wasDark = 0;
  for (long long t = 0; t < ms; t += 5) {
    if (runMs (5)) return -1;
    board_display (disp);
    int dark = matches (disp, "------");
    if (dark && !wasDark) blinks++;
    wasDark = dark;
  }
  return blinks;
}


/* Simulate ms and count the on/off changes of a comma, *on: lit at the end; -1 if the CPU stopped */
static int countCommaChanges (int tube, long long ms, int *on) {
  int changes = 0;
  *on = board_comma (tube);
  for (long long t = 0; t < ms; t += 5) {
    if (runMs (5)) return -1;
    int now = board_comma (tube);
    if (now != *on) changes++;
    *on = now;
  }
  return changes;
}


/*
 * Displayed time minus transmitted DCF77 time in ms (negative: the clock is late), for the
 * time display. Taken when the seconds digit changes; the smallest delay of 5 changes, as
 * the multiplexing shows a change up to 18 ms late. -1 if the CPU stopped, else 0.
 */
static int measureClock (double *offsetMs) {
  char disp[7], last;
  for (int n = 0; n < 5; n++) {
    board_display (disp);
    last = disp[5];
    for (int i = 0; i < 2000 && disp[5] == last; i++) {
      if (runMs (1)) return -1;
      board_display (disp);
    }
    double dcfMs = dcf_local_ms (board_avr ());
    if (readDisplay (disp)) return -1;
    long shown = ((disp[0] - '0') * 10 + disp[1] - '0') * 3600L + ((disp[2] - '0') * 10 + disp[3] - '0') * 60L +
                 (disp[4] - '0') * 10 + disp[5] - '0';
    double offset = shown * 1000.0 - dcfMs;
    if (n == 0 || offset > *offsetMs) *offsetMs = offset;
  }
  return 0;
}


/* Button name -> Button_e; -1 if unknown */
static int parseButton (const char *s) {
  if (!strcmp (s, "mode"))  return BTN_MODE;
  if (!strcmp (s, "plus"))  return BTN_PLUS;
  if (!strcmp (s, "minus")) return BTN_MINUS;
  return -1;
}


/* "2026-10-25" "00:56" or "00:56:30" -> UTC time_t; -1 on error */
static time_t parseUtc (const char *date, const char *clock) {
  struct tm t;
  memset (&t, 0, sizeof t);
  int y, mo, d, h, mi, s = 0;
  if (sscanf (date, "%d-%d-%d", &y, &mo, &d) != 3) return -1;
  int n = sscanf (clock, "%d:%d:%d", &h, &mi, &s);
  if (n < 2) return -1;
  t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d;
  t.tm_hour = h; t.tm_min = mi; t.tm_sec = s;
  return timegm (&t);
}


/*
 * Execute one scenario command (argv[0]) with its arguments; the command reference is
 * in test/README.md. Commands either drive the simulation (run, press, dcf, power, ...)
 * or check its state (expect ...; run until display ... max is a check too).
 * Returns 0 to continue with the next line, -1 if the scenario fails here.
 */
static int execute (const Ctx *c, int argc, char **argv) {
  const char *cmd = argv[0];
  char disp[7], pat[7], a[16], b[16];

  // run <duration> | run until display <pattern> [max <duration>]
  if (!strcmp (cmd, "run")) {
    if (argc >= 4 && !strcmp (argv[1], "until") && !strcmp (argv[2], "display")) {
      if (normalizePattern (argv[3], pat)) return fail (c, "bad display pattern '%s'%s", argv[3], "");
      long long max = 600000;
      if (argc >= 6 && !strcmp (argv[4], "max")) max = parseDuration (argv[5]);
      if (max < 0) return fail (c, "bad duration%s%s", "", "");
      // poll every 5 ms: fine enough to catch a blinking digit's lit phase (500 ms)
      uint64_t end = board_cycle () + (uint64_t)max * CYCLES_PER_MS;
      while (board_cycle () < end) {
        if (runMs (5)) return -1;
        if (board_display (disp) && matches (disp, pat)) return 0;  // skip reads during a digit change
      }
      formatDisplay (disp, a);
      return fail (c, "timeout waiting for display %s, last display %s", argv[3], a);
    }
    if (argc != 2) return fail (c, "usage: run <duration> | run until display <pattern> [max <duration>]%s%s", "", "");
    long long ms = parseDuration (argv[1]);
    if (ms < 0) return fail (c, "bad duration '%s'%s", argv[1], "");
    return runMs (ms);
  }

  // expect display|comma|buzzer|brightness|boost|setting ...: the checkpoints
  if (!strcmp (cmd, "expect")) {
    if (argc == 3 && !strcmp (argv[1], "display")) {
      if (normalizePattern (argv[2], pat)) return fail (c, "bad display pattern '%s'%s", argv[2], "");
      if (readDisplay (disp)) return -1;
      if (matches (disp, pat)) return 0;
      formatDisplay (disp, a);
      return fail (c, "expected display %s, actual %s", argv[2], a);
    }
    if (argc == 4 && !strcmp (argv[1], "comma")) {
      int tube = atoi (argv[2]);
      int want = !strcmp (argv[3], "on");
      if (!strcmp (argv[3], "blinking") || !strcmp (argv[3], "solid")) {
        // watched over the next 3 s
        int on, changes = countCommaChanges (tube, 3000, &on);
        if (changes < 0) return -1;
        if (!strcmp (argv[3], "solid") ? (changes == 0 && on) : changes >= 4) return 0;
        snprintf (a, sizeof a, "%d", changes);
        return fail (c, "expected comma %s, on/off changes in 3 s: %s", argv[3], a);
      }
      if (!want && strcmp (argv[3], "off")) return fail (c, "bad comma state '%s'%s", argv[3], "");
      if (board_comma (tube) == want) return 0;
      return fail (c, "expected comma of tube %s %s", argv[2], argv[3]);
    }
    if (argc == 5 && !strcmp (argv[1], "blinks")) {
      long long ms = parseDuration (argv[4]);
      if (ms < 0) return fail (c, "bad duration '%s'%s", argv[4], "");
      int blinks = countBlinks (ms);
      if (blinks < 0) return -1;
      if (blinks >= atoi (argv[2]) && blinks <= atoi (argv[3])) return 0;
      snprintf (a, sizeof a, "%d", blinks);
      return fail (c, "display went dark %s time(s) in %s", a, argv[4]);
    }
    if (argc == 3 && !strcmp (argv[1], "alldigits")) {
      long long ms = parseDuration (argv[2]);
      if (ms < 0) return fail (c, "bad duration '%s'%s", argv[2], "");
      board_digits_reset ();
      if (runMs (ms)) return -1;
      if (board_digits_complete () == 6) return 0;
      snprintf (a, sizeof a, "%d", board_digits_complete ());
      return fail (c, "only %s of 6 tubes showed all digits within %s", a, argv[2]);
    }
    if (argc == 4 && !strcmp (argv[1], "accuracy")) {
      double ms;
      if (!dcf_active ()) return fail (c, "expect accuracy needs a running DCF77 signal%s%s", "", "");
      if (measureClock (&ms)) return -1;
      if (verbose) printf ("    clock - DCF77 = %.0f ms\n", ms);
      if (ms >= atof (argv[2]) && ms <= atof (argv[3])) return 0;
      snprintf (a, sizeof a, "%.0f", ms);
      return fail (c, "the clock is %s ms ahead of DCF77, outside the expected range%s", a, "");
    }
    if (argc == 3 && !strcmp (argv[1], "buzzer")) {
      int want = !strcmp (argv[2], "on");
      if (board_buzzer_active (1000) == want) return 0;
      return fail (c, "expected buzzer %s within the last second%s", argv[2], "");
    }
    if (argc == 4 && !strcmp (argv[1], "brightness")) {
      // measured over the next 200 ms (about 11 multiplex cycles), so this check simulates
      double pct;
      if (board_brightness (200, &pct)) return fail (c, "CPU stopped%s%s", "", "");
      if (verbose) printf ("    brightness %.1f%%\n", pct);
      if (pct >= atof (argv[2]) && pct <= atof (argv[3])) return 0;
      snprintf (a, sizeof a, "%.1f", pct);
      return fail (c, "brightness %s%% outside the expected range%s", a, "");
    }
    if (argc == 3 && !strcmp (argv[1], "boost")) {
      int want = !strcmp (argv[2], "on");
      if (board_boost () == want) return 0;
      return fail (c, "expected brightness boost %s%s", argv[2], "");
    }
    if (argc == 4 && !strcmp (argv[1], "pin")) {
      // pin configuration from DDRx/PORTx: unused pins must be input-pullup (no floating inputs)
      static const char *names[] = { "input", "input-pullup", "output" };
      int mode = board_pin_mode (argv[2]);
      if (mode < 0) return fail (c, "unknown pin '%s' (D0..D13, A0..A5)%s", argv[2], "");
      if (!strcmp (argv[3], names[mode])) return 0;
      return fail (c, "expected pin %s to be %s", argv[2], argv[3]);
    }
    if ((argc == 4 || argc == 5) && !strcmp (argv[1], "setting")) {
      int32_t value;
      int rv = board_setting_read (argv[2], &value);
      if (rv == -2) return fail (c, "setting %s: EEPROM holds no valid settings%s", argv[2], "");
      if (rv) return fail (c, "setting %s: unknown field (see settingsLayout in board.c)%s", argv[2], "");
      long lo = strtol (argv[3], NULL, 10);
      long hi = argc == 5 ? strtol (argv[4], NULL, 10) : lo;
      if (value >= lo && value <= hi) return 0;
      snprintf (a, sizeof a, "%ld", (long)value);
      return fail (c, "setting %s in EEPROM is %s, outside the expected range", argv[2], a);
    }
    return fail (c, "usage: expect display <pattern> | comma <tube> on|off|blinking|solid | blinks <min> <max> <duration> | alldigits <duration> | accuracy <min ms> <max ms> | buzzer on|off | brightness <min%%> <max%%> | boost on|off | pin <pin> input|input-pullup|output | setting <name> <min> [<max>]%s%s", "", "");
  }

  // press <button> [duration] | hold <button> | release <button>
  // The firmware filters the button inputs (IIR on the ADC value), so a press needs some
  // tens of ms to register; press uses 150 ms by default and 150 ms after the release.
  // A press of 500 ms or more is a long press.
  if (!strcmp (cmd, "press") || !strcmp (cmd, "hold") || !strcmp (cmd, "release")) {
    if (argc < 2) return fail (c, "usage: %s <mode|plus|minus> [duration]%s", cmd, "");
    int btn = parseButton (argv[1]);
    if (btn < 0) return fail (c, "unknown button '%s'%s", argv[1], "");
    if (!strcmp (cmd, "hold"))    { board_button (btn, 1); return 0; }
    if (!strcmp (cmd, "release")) { board_button (btn, 0); return 0; }
    long long ms = argc >= 3 ? parseDuration (argv[2]) : 150;
    if (ms < 0) return fail (c, "bad duration '%s'%s", argv[2], "");
    board_button (btn, 1);
    if (runMs (ms)) return -1;
    board_button (btn, 0);
    return runMs (150);  // let the debounce filter see the release
  }

  // dcf <date> <time> [UTC] [badparity] [drift <ppm>]: start the DCF77 signal (dcf.c)
  if (!strcmp (cmd, "dcf")) {
    if (argc < 3) return fail (c, "usage: dcf <YYYY-MM-DD> <HH:MM[:SS]> [UTC] [badparity] [drift <ppm>]%s%s", "", "");
    time_t utc = parseUtc (argv[1], argv[2]);
    if (utc < 0) return fail (c, "bad date/time '%s %s'", argv[1], argv[2]);
    double drift = 0;
    int badParity = 0;
    for (int i = 3; i < argc; i++) {
      if (!strcmp (argv[i], "UTC")) continue;
      else if (!strcmp (argv[i], "badparity")) badParity = 1;
      else if (!strcmp (argv[i], "drift") && i + 1 < argc) drift = atof (argv[++i]);
      else return fail (c, "unknown dcf option '%s'%s", argv[i], "");
    }
    dcf_start (board_avr (), utc, drift, badParity);
    return 0;
  }

  // dcfwrong <frames> <offset>: the next frames announce a wrong time with valid parity
  if (!strcmp (cmd, "dcfwrong")) {
    long long ms = argc == 3 ? parseDuration (argv[2]) : -1;
    if (ms < 0 || ms % 60000) return fail (c, "usage: dcfwrong <frames> <offset in full minutes>%s%s", "", "");
    if (!dcf_active ()) return fail (c, "dcfwrong needs a running DCF77 signal%s%s", "", "");
    dcf_wrong (atoi (argv[1]), (long)(ms / 1000));
    return 0;
  }

  if (!strcmp (cmd, "nodcf")) {
    dcf_stop (board_avr ());
    return 0;
  }

  // adc <A0..A7> <mV>: light sensor A0, supercapacitor A7, ...
  if (!strcmp (cmd, "adc")) {
    if (argc != 3 || (argv[1][0] != 'A' && argv[1][0] != 'a')) return fail (c, "usage: adc <A0..A7> <millivolts>%s%s", "", "");
    board_adc (atoi (argv[1] + 1), (uint32_t)atoi (argv[2]));
    return 0;
  }

  if (!strcmp (cmd, "power")) {
    if (argc != 2) return fail (c, "usage: power on|off%s%s", "", "");
    board_power (!strcmp (argv[1], "on"));
    return 0;
  }

  if (!strcmp (cmd, "eeprom")) {
    if (argc != 3) return fail (c, "usage: eeprom save|load <file>%s%s", "", "");
    int rv = !strcmp (argv[1], "save") ? board_eeprom_save (argv[2]) : board_eeprom_load (argv[2]);
    if (rv) return fail (c, "eeprom %s %s failed", argv[1], argv[2]);
    return 0;
  }

  // setting <name> <value>: patch the EEPROM copy, applies at the next reboot
  if (!strcmp (cmd, "setting")) {
    if (argc != 3) return fail (c, "usage: setting <Settings_t field> <value>  (then: reboot)%s%s", "", "");
    int rv = board_setting (argv[1], atoi (argv[2]));
    if (rv == -2) return fail (c, "setting %s: EEPROM holds no valid settings yet (run the firmware first)%s", argv[1], "");
    if (rv == -3) return fail (c, "setting %s: unknown field (see settingsLayout in board.c)%s", argv[1], "");
    if (rv) return fail (c, "setting %s failed%s", argv[1], "");
    return 0;
  }

  if (!strcmp (cmd, "reboot")) {
    board_reboot ();
    return 0;
  }

  if (!strcmp (cmd, "print")) {
    if (readDisplay (disp)) return -1;
    formatDisplay (disp, a);
    simTime (b, sizeof b);
    printf ("    %s:%d: [t=%s] display %s\n", c->file, c->line, b, a);
    return 0;
  }

  return fail (c, "unknown command '%s'%s", cmd, "");
}


/*
 * Run one scenario file on a fresh simulator: execute its lines until the end or the
 * first failure ('#' starts a comment), then check the invariants of every scenario
 * (no unexpected reset, never two anodes at once). Prints one "ok"/"FAIL" line with
 * the simulated and wall-clock time. Returns 0 if the scenario passed.
 */
static int runScenario (const char *elf, const char *path) {
  FILE *f = fopen (path, "r");
  if (!f) {
    printf ("FAIL  %s (cannot open)\n", path);
    return -1;
  }
  if (board_init (elf)) {
    fclose (f);
    printf ("FAIL  %s (cannot start simulator)\n", path);
    return -1;
  }

  const char *name = strrchr (path, '/') ? strrchr (path, '/') + 1 : path;
  clock_t t0 = clock ();
  char line[512];
  Ctx c = { name, 0 };
  int rv = 0;

  while (rv == 0 && fgets (line, sizeof line, f)) {
    c.line++;
    char *hash = strchr (line, '#');
    if (hash) *hash = 0;
    char *argv[MAX_TOKENS];
    int argc = 0;
    for (char *tok = strtok (line, " \t\r\n"); tok && argc < MAX_TOKENS; tok = strtok (NULL, " \t\r\n")) argv[argc++] = tok;
    if (argc == 0) continue;
    if (verbose) {
      char t[32];
      simTime (t, sizeof t);
      printf ("    %s:%d: [t=%s] %s\n", name, c.line, t, argv[0]);
    }
    rv = execute (&c, argc, argv);
  }
  fclose (f);

  // invariants checked after every scenario
  if (rv == 0 && board_unexpected_resets ()) {
    char n[16];
    snprintf (n, sizeof n, "%d", board_unexpected_resets ());
    rv = fail (&c, "unexpected reset(s): %s%s", n, "");
  }
  if (rv == 0 && board_anode_overlaps ()) {
    char n[16];
    snprintf (n, sizeof n, "%d", board_anode_overlaps ());
    rv = fail (&c, "two anodes were driven at once %s time(s)%s", n, "");
  }

  double wall = (double)(clock () - t0) / CLOCKS_PER_SEC;
  printf ("%s  %s (simulated %.0f s in %.1f s)\n", rv ? "FAIL" : "ok  ", name, board_ms () / 1000.0, wall);
  return rv;
}


/* simavr logger: drop its info and debug output ("Loaded N bytes of Flash data") */
static void quietLogger (avr_t *avr, const int level, const char *format, va_list ap) {
  (void)avr;
  if (level <= LOG_WARNING) vfprintf (stderr, format, ap);
}


/* Scenario in a child process, its output collected in a temporary file */
typedef struct {
  pid_t pid;
  FILE *out;
} Job;


/* Wait for any running scenario, copy its output to stdout; returns 0 if it passed */
static int finishJob (Job pool[], int poolSize) {
  int status = 0;
  pid_t pid = wait (&status);
  for (int s = 0; s < poolSize; s++) {
    if (pool[s].pid != pid) continue;
    rewind (pool[s].out);
    char buf[4096];
    size_t n;
    while ((n = fread (buf, 1, sizeof buf, pool[s].out)) > 0) fwrite (buf, 1, n, stdout);
    fclose (pool[s].out);
    pool[s].pid = 0;
    break;
  }
  return WIFEXITED (status) && WEXITSTATUS (status) == 0 ? 0 : -1;
}


/*
 * nixie-sim [-v] [-j jobs] <firmware.elf> <scenario.scn>...
 * Runs every scenario in its own child process (fork), at most <jobs> at a time.
 * A child's output goes to a temporary file and is printed when it finishes, so the
 * output of parallel scenarios does not interleave. Exit code 0 if all passed,
 * 1 if any failed, 2 on a usage or system error.
 */
int main (int argc, char **argv) {
  int jobs = (int)sysconf (_SC_NPROCESSORS_ONLN);
  int opt;
  while ((opt = getopt (argc, argv, "vj:")) != -1) {
    if (opt == 'v') verbose = 1;
    else if (opt == 'j') jobs = atoi (optarg);
    else return 2;
  }
  if (argc - optind < 2) {
    fprintf (stderr, "usage: %s [-v] [-j jobs] <firmware.elf> <scenario.scn>...\n", argv[0]);
    return 2;
  }
  if (jobs < 1) jobs = 1;
  if (jobs > MAX_JOBS) jobs = MAX_JOBS;
  setvbuf (stdout, NULL, _IOLBF, 0);  // show progress per scenario also when piped
  avr_global_logger_set (quietLogger);

  const char *elf = argv[optind];
  int total = argc - optind - 1, failed = 0, next = 0, running = 0;
  Job pool[MAX_JOBS];
  memset (pool, 0, sizeof pool);
  time_t t0 = time (NULL);

  // each scenario runs in its own process: a fresh simulator, and the scenarios run in parallel
  while (next < total || running > 0) {
    if (next < total && running < jobs) {
      int slot = 0;
      while (pool[slot].pid) slot++;
      FILE *out = tmpfile ();
      if (!out) { perror ("tmpfile"); return 2; }
      fflush (stdout);
      pid_t pid = fork ();
      if (pid < 0) { perror ("fork"); return 2; }
      if (pid == 0) {
        dup2 (fileno (out), STDOUT_FILENO);
        dup2 (fileno (out), STDERR_FILENO);
        int rv = runScenario (elf, argv[optind + 1 + next]);
        fflush (stdout);
        fflush (stderr);
        _exit (rv ? 1 : 0);
      }
      pool[slot].pid = pid;
      pool[slot].out = out;
      next++;
      running++;
    }
    else {
      if (finishJob (pool, jobs)) failed++;
      running--;
    }
  }

  printf ("\n%d scenarios, %d passed, %d failed (%ld s)\n", total, total - failed, failed, (long)(time (NULL) - t0));
  return failed ? 1 : 0;
}
