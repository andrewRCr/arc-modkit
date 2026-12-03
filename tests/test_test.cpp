// SPDX-License-Identifier: MIT

// test_test.cpp: tests of the test harness, test.h
//
//   test_test.exe [case ...]
//
// each case runs a made-up test file's cases through run(), with its own command line, and checks the exit status
// and what run() printed, captured in a temporary file. the run in progress is put back afterwards. a crash ends a
// program, so the crash case runs this one again with --crash, whose one case raises an exception.

#include "../src/test.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>

// ---- a made-up test file -----------------------------------------------------------------------------------------

static const char *g_option_seen;
static int g_before, g_after, g_after_failed;

static void passes() {
    CHECK(1 + 1 == 2);
    CHECK(true);
}

static void fails() {
    CHECK(1 + 1 == 3);
    CHECK(true);
}

static void fails_described() { modkit::test::check(false, "described"); }

static void skips() { modkit::test::skip("no file given"); }

static void reads_its_option() {
    g_option_seen = modkit::test::option("--image");
    CHECK(!modkit::test::option("--other"));
}

static void before_each() { g_before++; }

static void after_each() {
    g_after++;
    g_after_failed += modkit::test::case_failed();
}

static const modkit::test::Case INNER[] = {
    CASE(passes), CASE(fails), CASE(fails_described), CASE(skips), CASE(reads_its_option),
};

// run INNER with a command line of args, capturing what it prints into text; returns the exit status
static int inner(const char *const *args, int nargs, char *text, size_t size, bool with_steps = false) {
    char *argv[16] = {(char *)"inner.exe"};
    for (int i = 0; i < nargs; i++) argv[i + 1] = (char *)args[i];
    modkit::test::detail::State saved = modkit::test::detail::state;
    FILE *f = tmpfile();
    modkit::test::detail::state.out = f;
    g_option_seen = nullptr;
    g_before = g_after = g_after_failed = 0;
    int status = with_steps ? modkit::test::run(INNER, nargs + 1, argv, before_each, after_each)
                            : modkit::test::run(INNER, nargs + 1, argv);
    modkit::test::detail::state = saved;
    size_t n = 0;
    if (f) {
        rewind(f);
        n = fread(text, 1, size - 1, f);
        fclose(f);
    }
    text[n] = 0;
    return status;
}

// ---- cases -------------------------------------------------------------------------------------------------------

static void run_passes_when_every_check_passes() {
    char text[4096];
    const char *args[] = {"passes"};
    CHECK(inner(args, 1, text, sizeof text) == 0);
    CHECK(!strcmp(text, "ok    passes\n1 of 1 cases passed (2 of 2 checks)\n"));
}

static void a_failed_check_fails_its_case_and_names_its_line() {
    char text[4096];
    const char *args[] = {"fails"};
    CHECK(inner(args, 1, text, sizeof text) == 1);
    CHECK(strstr(text, "FAIL  fails: 1 + 1 == 3 (line "));
    CHECK(strstr(text, "FAIL  fails\n0 of 1 cases passed (1 of 2 checks)\n"));
}

static void a_described_check_prints_its_description() {
    char text[4096];
    const char *args[] = {"fails_described"};
    CHECK(inner(args, 1, text, sizeof text) == 1);
    CHECK(!strcmp(text, "FAIL  fails_described: described\nFAIL  fails_described\n0 of 1 cases passed (0 of 1 checks)\n"));
}

static void a_skipped_case_neither_passes_nor_fails() {
    char text[4096];
    const char *args[] = {"skips", "passes"};
    CHECK(inner(args, 2, text, sizeof text) == 0);
    CHECK(strstr(text, "skip  skips: no file given\n"));
    CHECK(!strstr(text, "ok    skips"));
    CHECK(strstr(text, "1 of 2 cases passed, 1 skipped (2 of 2 checks)\n"));
}

static void run_runs_every_case_in_order_when_none_is_named() {
    char text[4096];
    CHECK(inner(nullptr, 0, text, sizeof text) == 1);
    const char *p = strstr(text, "ok    passes");
    const char *q = strstr(text, "FAIL  fails\n");
    const char *r = strstr(text, "ok    reads_its_option");
    CHECK(p && q && r && p < q && q < r);
    CHECK(strstr(text, "2 of 5 cases passed, 1 skipped (4 of 6 checks)\n"));
}

static void run_runs_only_the_cases_named() {
    char text[4096];
    const char *args[] = {"reads_its_option", "passes"};
    CHECK(inner(args, 2, text, sizeof text) == 0);
    CHECK(!strstr(text, "fails"));
    CHECK(strstr(text, "2 of 2 cases passed (3 of 3 checks)\n"));
}

static void run_refuses_a_name_it_does_not_have() {
    char text[4096];
    const char *args[] = {"passes", "nope"};
    CHECK(inner(args, 2, text, sizeof text) == 2);
    CHECK(!strcmp(text, "no case named nope\n"));
}

static void option_reads_the_value_after_its_name() {
    char text[4096];
    const char *args[] = {"--image", "game.bin", "reads_its_option"};
    CHECK(inner(args, 3, text, sizeof text) == 0);
    CHECK(g_option_seen && !strcmp(g_option_seen, "game.bin"));
    CHECK(strstr(text, "1 of 1 cases passed"));
}

static void an_option_without_its_value_is_refused() {
    char text[4096];
    const char *args[] = {"passes", "--image"};
    CHECK(inner(args, 2, text, sizeof text) == 2);
    CHECK(!strcmp(text, "--image needs a value\n"));
}

static void list_prints_every_name_and_runs_none() {
    char text[4096];
    const char *args[] = {"--list"};
    CHECK(inner(args, 1, text, sizeof text) == 0);
    CHECK(!strcmp(text, "passes\nfails\nfails_described\nskips\nreads_its_option\n"));
}

static void before_and_after_run_around_each_case() {
    char text[4096];
    const char *args[] = {"passes", "fails", "skips"};
    CHECK(inner(args, 3, text, sizeof text, true) == 1);
    CHECK(g_before == 3 && g_after == 3 && g_after_failed == 1);
}

static void the_run_in_progress_is_untouched() {
    int checks = modkit::test::detail::state.checks;
    const char *name = modkit::test::detail::state.name;
    char text[4096];
    inner(nullptr, 0, text, sizeof text);
    CHECK(modkit::test::detail::state.checks == checks && !strcmp(modkit::test::detail::state.name, name));
}

static void crashes() { RaiseException(0xe0000001, 0, 0, nullptr); }

static const modkit::test::Case CRASHING[] = {CASE(passes), CASE(crashes), CASE(fails)};

static void a_crash_names_its_case() {
    char exe[MAX_PATH], dir[MAX_PATH], path[MAX_PATH], cmd[MAX_PATH + 16];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    GetTempPathA(MAX_PATH, dir);
    snprintf(path, sizeof path, "%stest_test_crash.txt", dir);
    snprintf(cmd, sizeof cmd, "\"%s\" --crash", exe);
    SECURITY_ATTRIBUTES inherit = {sizeof inherit, nullptr, TRUE};
    HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, nullptr);
    STARTUPINFOA si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = f;
    PROCESS_INFORMATION pi = {};
    DWORD status = 0;
    if (CreateProcessA(exe, cmd, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 10000);
        GetExitCodeProcess(pi.hProcess, &status);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(f);
    char text[4096] = {};
    if (FILE *r = fopen(path, "rb")) fread(text, 1, sizeof text - 1, r), fclose(r);
    DeleteFileA(path);
    char *to = text;  // the child's stdout is in text mode: its lines end in CRLF
    for (const char *p = text; *p; p++)
        if (*p != '\r') *to++ = *p;
    *to = 0;
    CHECK(status == 0xe0000001);
    CHECK(strstr(text, "ok    passes\nFAIL  crashes: crashed, exception 0xe0000001 at "));
    CHECK(!strstr(text, "fails"));
}

static const modkit::test::Case CASES[] = {
    CASE(run_passes_when_every_check_passes),
    CASE(a_failed_check_fails_its_case_and_names_its_line),
    CASE(a_described_check_prints_its_description),
    CASE(a_skipped_case_neither_passes_nor_fails),
    CASE(run_runs_every_case_in_order_when_none_is_named),
    CASE(run_runs_only_the_cases_named),
    CASE(run_refuses_a_name_it_does_not_have),
    CASE(option_reads_the_value_after_its_name),
    CASE(an_option_without_its_value_is_refused),
    CASE(list_prints_every_name_and_runs_none),
    CASE(before_and_after_run_around_each_case),
    CASE(the_run_in_progress_is_untouched),
    CASE(a_crash_names_its_case),
};

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--crash")) return modkit::test::run(CRASHING, 1, argv);
    return modkit::test::run(CASES, argc, argv);
}
