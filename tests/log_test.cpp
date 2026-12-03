// SPDX-License-Identifier: MIT

// log_test.cpp: tests of log.h, the log
//
//   log_test.exe [case ...]

#include "../src/log.h"
#include "../src/test.h"

#include <stdio.h>
#include <string.h>

// ---- the log -----------------------------------------------------------------------------------------------------

struct Capture {
    char text[1 << 17];
    size_t n;
    int lines;
};
static Capture g_cap;
static void capture(void *ctx, const char *text, size_t n) {
    Capture *c = (Capture *)ctx;
    if (c->n + n < sizeof c->text) memcpy(c->text + c->n, text, n), c->n += n, c->text[c->n] = 0;
    c->lines++;
}
static modkit::log::Options captured(int level) {
    memset(&g_cap, 0, sizeof g_cap);
    modkit::log::Options o;
    o.level = level;
    o.output = {capture, &g_cap};
    return o;
}

// the n-th line (from 0) of the capture, without its newline
static const char *cap_line(int n, char *out, size_t size) {
    const char *p = g_cap.text;
    for (int i = 0; i < n && p; i++) p = strchr(p, '\n'), p = p ? p + 1 : nullptr;
    out[0] = 0;
    if (!p) return out;
    const char *e = strchr(p, '\n');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    if (len >= size) len = size - 1;
    memcpy(out, p, len);
    out[len] = 0;
    return out;
}

static void log_writes_lines_up_to_its_level() {
    modkit::log::open(captured(1));
    modkit::log::line(1, "one %d", 1);
    modkit::log::line(2, "two");
    modkit::log::line(0, "zero");
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 1);
    cap_line(0, l, sizeof l);
    CHECK(strlen(l) == 15 && !strcmp(l + 10, "one 1"));  // "%9llu " then the text
    unsigned long long ms = 99;
    CHECK(sscanf(l, "%llu", &ms) == 1 && ms < 1000);
}

static void log_try_line_never_waits_for_the_lock() {
    modkit::log::open(captured(1));
    AcquireSRWLockExclusive(&modkit::log::detail::lock);  // as if this thread were inside line()
    CHECK(!modkit::log::try_line(1, "while held"));
    ReleaseSRWLockExclusive(&modkit::log::detail::lock);
    CHECK(modkit::log::try_line(1, "once free %d", 2));
    CHECK(!modkit::log::try_line(2, "above the level"));
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 1 && !strcmp(cap_line(0, l, sizeof l) + 10, "once free 2"));
}

static void log_try_line_queues_when_queued() {
    modkit::log::Options o = captured(1);
    o.queued = true;
    modkit::log::open(o);
    CHECK(modkit::log::try_line(1, "queued"));
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 1 && !strcmp(cap_line(0, l, sizeof l) + 10, "queued"));
}

static void log_level_and_on_follow_the_open_log() {
    modkit::log::open(captured(2));
    CHECK(modkit::log::level() == 2 && modkit::log::on(1) && modkit::log::on(2) && !modkit::log::on(3));
    CHECK(!modkit::log::on(0));
    modkit::log::close();
    CHECK(modkit::log::level() == 0 && !modkit::log::on(1));
    modkit::log::line(1, "after close");
    CHECK(g_cap.lines == 0);
}

static void log_clock_adds_the_time_of_day() {
    modkit::log::Options o = captured(1);
    o.clock = true;
    modkit::log::open(o);
    modkit::log::line(1, "tick");
    modkit::log::close();
    char l[128];
    cap_line(0, l, sizeof l);
    unsigned h = 99, m = 99, s = 99, ms = 9999;
    CHECK(sscanf(l + 10, "%2u:%2u:%2u.%3u", &h, &m, &s, &ms) == 4 && h < 24 && m < 60 && s < 61 && ms < 1000);
    CHECK(!strcmp(l + 23, "tick"));
}

static void log_limit_ends_with_one_log_full_line() {
    modkit::log::Options o = captured(1);
    o.max_lines = 3;
    modkit::log::open(o);
    for (int i = 0; i < 5; i++) modkit::log::line(1, "line %d", i);
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 4);
    CHECK(!strcmp(cap_line(2, l, sizeof l) + 10, "line 2"));
    CHECK(!strcmp(cap_line(3, l, sizeof l), "(log full)"));
}

static void log_cuts_a_long_line_to_one_line() {
    static char big[3000];
    memset(big, 'x', sizeof big - 1);
    modkit::log::open(captured(1));
    modkit::log::line(1, "%s", big);
    modkit::log::close();
    CHECK(g_cap.lines == 1 && g_cap.n == 1023 && g_cap.text[1022] == '\n');
}

static void log_file_is_rewritten_at_open() {
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    _snwprintf(path, MAX_PATH, L"%lslog_test.log", dir);
    modkit::log::Options o;
    o.path = path;
    CHECK(modkit::log::open(o));
    modkit::log::line(1, "first run");
    modkit::log::close();
    CHECK(modkit::log::open(o));
    modkit::log::line(1, "second run");
    modkit::log::close();
    char buf[256] = {0};
    DWORD got = 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) ReadFile(f, buf, sizeof buf - 1, &got, nullptr), CloseHandle(f);
    CHECK(strstr(buf, "second run\n") && !strstr(buf, "first run"));
    DeleteFileW(path);
}

static void log_without_its_file_still_feeds_the_output() {
    modkit::log::Options o = captured(1);
    o.path = L"Z:\\modkit-no-such-folder\\x\\y.log";
    CHECK(!modkit::log::open(o));
    modkit::log::line(1, "still here");
    modkit::log::close();
    CHECK(g_cap.lines == 1 && strstr(g_cap.text, "still here\n"));
}

static void log_queued_lines_arrive_in_order() {
    modkit::log::Options o = captured(1);
    o.queued = true;
    o.flush_ms = 1;
    modkit::log::open(o);
    for (int i = 0; i < 300; i++) modkit::log::line(1, "q %d", i);
    modkit::log::close();
    char l[128], want[32];
    CHECK(g_cap.lines == 300);
    bool in_order = true;
    for (int i = 0; i < 300; i++) {
        snprintf(want, sizeof want, "q %d", i);
        in_order = in_order && !strcmp(cap_line(i, l, sizeof l) + 10, want);
    }
    CHECK(in_order);
}

static DWORD WINAPI log_from_thread(LPVOID arg) {
    for (int i = 0; i < 500; i++) modkit::log::line(1, "t%d %d", (int)(intptr_t)arg, i);
    return 0;
}

static void log_queued_from_four_threads_loses_nothing() {
    modkit::log::Options o = captured(1);
    o.queued = true;
    o.flush_ms = 1;
    modkit::log::open(o);
    HANDLE t[4];
    for (int i = 0; i < 4; i++) t[i] = CreateThread(nullptr, 0, log_from_thread, (LPVOID)(intptr_t)i, 0, nullptr);
    WaitForMultipleObjects(4, t, TRUE, 10000);
    for (HANDLE h : t) CloseHandle(h);
    modkit::log::close();
    CHECK(g_cap.lines == 2000 && !strstr(g_cap.text, "dropped"));
    int last[4] = {-1, -1, -1, -1};
    bool each_in_order = true;
    char l[128];
    for (int i = 0; i < g_cap.lines; i++) {
        int who = -1, n = -1;
        if (sscanf(cap_line(i, l, sizeof l) + 10, "t%d %d", &who, &n) == 2 && who >= 0 && who < 4) {
            each_in_order = each_in_order && n == last[who] + 1;
            last[who] = n;
        }
    }
    CHECK(each_in_order && last[0] == 499 && last[3] == 499);
}

static void log_full_queue_drops_lines_and_says_how_many() {
    modkit::log::Options o = captured(1);
    o.queued = true;
    o.queue_lines = 4;
    o.flush_ms = 2000;
    modkit::log::open(o);
    Sleep(100);  // the writer has looked once and is waiting
    for (int i = 0; i < 10; i++) modkit::log::line(1, "d %d", i);
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 5);
    CHECK(!strcmp(cap_line(3, l, sizeof l) + 10, "d 3"));
    CHECK(!strcmp(cap_line(4, l, sizeof l), "(6 lines dropped: the log's queue was full)"));
}

static void log_queued_cuts_a_long_line_to_one_line() {
    static char big[800];
    memset(big, 'y', sizeof big - 1);
    modkit::log::Options o = captured(1);
    o.queued = true;
    modkit::log::open(o);
    modkit::log::line(1, "%s", big);
    modkit::log::close();
    CHECK(g_cap.lines == 1 && g_cap.n == 504 && g_cap.text[503] == '\n');
}

static const modkit::test::Case CASES[] = {
    CASE(log_writes_lines_up_to_its_level),
    CASE(log_try_line_never_waits_for_the_lock),
    CASE(log_try_line_queues_when_queued),
    CASE(log_level_and_on_follow_the_open_log),
    CASE(log_clock_adds_the_time_of_day),
    CASE(log_limit_ends_with_one_log_full_line),
    CASE(log_cuts_a_long_line_to_one_line),
    CASE(log_file_is_rewritten_at_open),
    CASE(log_without_its_file_still_feeds_the_output),
    CASE(log_queued_lines_arrive_in_order),
    CASE(log_queued_from_four_threads_loses_nothing),
    CASE(log_full_queue_drops_lines_and_says_how_many),
    CASE(log_queued_cuts_a_long_line_to_one_line),
};

int main(int argc, char **argv) { return modkit::test::run(CASES, argc, argv); }
