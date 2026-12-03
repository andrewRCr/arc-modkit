// SPDX-License-Identifier: MIT

// test.h: the test harness modkit's tests and each mod's share: named cases, checks, and a runner
//
// a test file is a program of its own: its cases are functions listed in an array of Case, and its main returns
// run(). run() runs every case, or only the ones named on the command line, and prints each case's result and a count;
// a failed check prints its case and what failed, and so does a crash: an exception nothing handles. only tests
// include this header, and modkit.h leaves it out: nothing here belongs in a mod's DLL.

#pragma once

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

namespace modkit::test {

/// one case: a function, run under its own name
struct Case {
    const char *name;  ///< the function's name, as the command line names it
    void (*fn)();      ///< the case itself
};

namespace detail {

/// the run in progress: its counts, the running case and the command line
struct State {
    int checks;          ///< checks made
    int failed;          ///< checks failed
    const char *name;    ///< the case running
    bool case_failed;    ///< a check in the running case failed
    bool case_skipped;   ///< the running case called skip()
    int argc;            ///< how many arguments main was given
    char **argv;         ///< main's arguments, which option() reads
    FILE *out;           ///< where results are printed: stdout, unless a test of this harness captures them
};

/// the one run in progress
inline State state = {0, 0, "", false, false, 0, nullptr, nullptr};

/// where the harness prints
inline FILE *out() { return state.out ? state.out : stdout; }

/// whether the command line names the case, an option's value aside
inline bool named(int argc, char **argv, const char *name) {
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--list")) continue;
        if (!strncmp(argv[i], "--", 2)) i++;
        else if (!strcmp(argv[i], name)) return true;
    }
    return false;
}

/// name the running case when an exception nothing handles ends the program, whose exit status is then its code
inline LONG WINAPI crashed(EXCEPTION_POINTERS *e) {
    fprintf(out(), "FAIL  %s: crashed, exception 0x%08lx at %p\n", state.name, e->ExceptionRecord->ExceptionCode,
            e->ExceptionRecord->ExceptionAddress);
    fflush(out());
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace detail

/// count one check, and print it with the running case's name if it failed
/// @param ok whether the check passed
/// @param what what was checked, printed if it failed
/// @param line the test file's line, printed if not 0
inline void check(bool ok, const char *what, int line = 0) {
    detail::State &s = detail::state;
    s.checks++;
    if (ok) return;
    s.failed++;
    s.case_failed = true;
    if (line) fprintf(detail::out(), "FAIL  %s: %s (line %d)\n", s.name, what, line);
    else fprintf(detail::out(), "FAIL  %s: %s\n", s.name, what);
}

/// mark the running case skipped, to return from it next: it counts as neither passed nor failed
/// @param why what the case needs and wasn't given, printed with the case's name
inline void skip(const char *why) {
    detail::state.case_skipped = true;
    fprintf(detail::out(), "skip  %s: %s\n", detail::state.name, why);
}

/// whether a check in the running case has failed so far, for a test's own after-case step
inline bool case_failed() { return detail::state.case_failed; }

/// the value given after an option on the command line, such as the file in `--image <file>`
/// @return the value, or nullptr if the option isn't there
inline const char *option(const char *name) {
    const detail::State &s = detail::state;
    for (int i = 1; i + 1 < s.argc; i++)
        if (!strcmp(s.argv[i], name)) return s.argv[i + 1];
    return nullptr;
}

/// run the cases, all of them or the ones named on the command line, and print each one's result and a count
///
/// the command line holds case names and options. an option starts with `--` and takes the argument after it as its
/// value (option() reads it), except `--list`, which prints every case's name and runs none.
/// @param cases the test file's cases, in the order they run
/// @param n how many cases
/// @param argc main's argc
/// @param argv main's argv
/// @param before run before each case, to reset what a case leaves behind, or nullptr
/// @param after run after each case (case_failed() says how it went), or nullptr
/// @return the exit status: 0 if every case run passed or was skipped, 1 if one failed, 2 if the command line names
/// a case there isn't or an option lacks its value. a crash ends the program with its exception's code
inline int run(const Case *cases, size_t n, int argc, char **argv, void (*before)() = nullptr,
               void (*after)() = nullptr) {
    detail::State &s = detail::state;
    s.checks = s.failed = 0;
    s.argc = argc, s.argv = argv;
    FILE *o = detail::out();
    bool list = false, named = false, unknown = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--list")) {
            list = true;
        } else if (!strncmp(argv[i], "--", 2)) {
            if (++i == argc) return fprintf(o, "%s needs a value\n", argv[i - 1]), 2;
        } else {
            named = true;
            bool found = false;
            for (size_t c = 0; c < n && !found; c++) found = !strcmp(argv[i], cases[c].name);
            if (!found) fprintf(o, "no case named %s\n", argv[i]), unknown = true;
        }
    }
    if (unknown) return 2;
    if (list) {
        for (size_t c = 0; c < n; c++) fprintf(o, "%s\n", cases[c].name);
        return 0;
    }
    LPTOP_LEVEL_EXCEPTION_FILTER previous = SetUnhandledExceptionFilter(detail::crashed);
    int ran = 0, cases_failed = 0, skipped = 0;
    for (size_t c = 0; c < n; c++) {
        if (named && !detail::named(argc, argv, cases[c].name)) continue;
        s.name = cases[c].name;
        s.case_failed = s.case_skipped = false;
        if (before) before();
        cases[c].fn();
        if (after) after();
        ran++;
        if (s.case_failed) cases_failed++, fprintf(o, "FAIL  %s\n", s.name);
        else if (s.case_skipped) skipped++;
        else fprintf(o, "ok    %s\n", s.name);
        fflush(o);
    }
    SetUnhandledExceptionFilter(previous);
    s.name = "";
    fprintf(o, "%d of %d cases passed", ran - cases_failed - skipped, ran);
    if (skipped) fprintf(o, ", %d skipped", skipped);
    fprintf(o, " (%d of %d checks)\n", s.checks - s.failed, s.checks);
    fflush(o);
    return cases_failed ? 1 : 0;
}

/// run an array of cases: run(cases, count, ...) with the count taken from the array
/// @param cases the test file's cases, in the order they run
/// @param argc main's argc
/// @param argv main's argv
/// @param before run before each case, or nullptr
/// @param after run after each case, or nullptr
/// @return the exit status, as the other run() gives it
template <size_t N>
inline int run(const Case (&cases)[N], int argc, char **argv, void (*before)() = nullptr, void (*after)() = nullptr) {
    return run(cases, N, argc, argv, before, after);
}

}  // namespace modkit::test

/// check a condition: a failure prints the condition as written and its line
#define CHECK(cond) ::modkit::test::check((cond), #cond, __LINE__)

/// a Case named as its function
#define CASE(fn) ::modkit::test::Case{#fn, fn}
