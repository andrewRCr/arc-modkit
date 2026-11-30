// SPDX-License-Identifier: MIT

// log.hpp: a mod's log, written from any thread with one call.
//
// One call, modkit::log::line(level, printf format, ...), from any thread, with its options set once when it opens.
// Each line starts with the milliseconds since the log opened (and, if asked, the time of day) and goes to the log
// file and to one more output a mod can plug in (an in-game console, a test's capture).
//
// By default a line is written as it is logged, under a lock. A mod whose hooks log on busy paths (every frame, a
// game's audio thread) opens it queued: logging then only formats the line into a slot of a fixed queue, never
// waiting on the file, and a writer thread empties the queue. A full queue drops the line and counts it; the writer
// reports the count. try_line() never waits either way, for an exception handler: the lock isn't recursive, so a
// handler that waited for it on a thread that faulted while writing a line would wait forever.
//
// Nothing here runs before open(), and its state needs no constructor, so a DLL can log from its own threads only.
#pragma once

#include <windows.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace modkit::log {

/// Another place each finished line goes (newline included), one line at a time: under the log's lock, or on the
/// writer thread when the log is queued.
struct Output {
    void (*write)(void *ctx, const char *text, size_t n);  ///< called with ctx, each line and its length in bytes
    void *ctx;                                              ///< passed to write as it is
};

/// How the log is opened: set once, at open().
struct Options {
    const wchar_t *path = nullptr;  ///< the log file, rewritten at open; nullptr: no file
    int level = 1;                  ///< lines of a higher level are dropped; 0 writes none
    bool clock = false;             ///< the local time of day after the elapsed milliseconds
    unsigned max_lines = 20000;     ///< then one "(log full)" line and nothing more; 0: no limit
    bool queued = false;            ///< line() only queues; a writer thread writes
    unsigned queue_lines = 4096;    ///< queued: lines that can wait at once
    unsigned flush_ms = 20;         ///< queued: how often the writer empties the queue, in milliseconds
    Output output = {};             ///< where else each line goes
};

/// The log's state and its writer: not for a mod to call.
namespace detail {

constexpr size_t LINE = 1024;  ///< the longest line written, newline included

/// One line in the queue.
struct Slot {
    volatile LONG ready;  ///< 1 once text holds the line, 0 once the writer has written it
    int n;                ///< the line's length in bytes, newline included
    char text[504];       ///< the line; a queued line is cut to this
};

inline SRWLOCK lock = SRWLOCK_INIT;  ///< held to write a line unqueued, and to open and close
inline HANDLE file;                  ///< the log file; nullptr: none
inline Options opt;                  ///< the options the log was opened with
inline volatile int current;         ///< the open log's level; 0 until open
inline ULONGLONG t0;                 ///< GetTickCount64() at open, for each line's elapsed milliseconds
inline LONG written;                 ///< lines written; under the lock, or by the writer alone
inline volatile LONG queued_count;   ///< lines queued, for the line limit
inline Slot *queue;                  ///< queue_lines slots, used in turn; nullptr: not queued
inline volatile LONG64 qw, qr;       ///< the next slot to fill, and the next to write
inline volatile LONG64 dropped;      ///< lines dropped because the queue was full
inline LONG64 dropped_reported;      ///< dropped as of the writer's last report
inline HANDLE writer;                ///< the writer thread; nullptr: none
inline volatile LONG stop;           ///< 1 once close() asks the writer to finish

/// Write one finished line to the file and the output; with the line limit, the line that reaches it is followed by
/// "(log full)". Called under the lock, or by the writer alone.
inline void emit(const char *text, size_t n) {
    if (opt.max_lines && (unsigned)written >= opt.max_lines) return;
    DWORD w;
    if (file) WriteFile(file, text, (DWORD)n, &w, nullptr);
    if (opt.output.write) opt.output.write(opt.output.ctx, text, n);
    if (opt.max_lines && (unsigned)++written == opt.max_lines) {
        static const char full[] = "(log full)\n";
        if (file) WriteFile(file, full, sizeof full - 1, &w, nullptr);
        if (opt.output.write) opt.output.write(opt.output.ctx, full, sizeof full - 1);
    }
}

/// Write every queued line that is ready, in order, then the count of lines dropped since the last report.
inline void drain() {
    for (;;) {
        Slot &s = queue[qr % opt.queue_lines];
        if (!InterlockedCompareExchange(&s.ready, 0, 0)) break;
        emit(s.text, (size_t)s.n);
        InterlockedExchange(&s.ready, 0);
        InterlockedIncrement64(&qr);
    }
    LONG64 d = InterlockedCompareExchange64(&dropped, 0, 0);
    if (d != dropped_reported) {
        char buf[64];
        int n = snprintf(buf, sizeof buf, "(%lld lines dropped: the log's queue was full)\n", d - dropped_reported);
        dropped_reported = d;
        if (n > 0) emit(buf, (size_t)n);
    }
}

/// The writer thread: empties the queue every flush_ms until close() stops it, then once more.
inline DWORD WINAPI writer_main(LPVOID) {
    for (;;) {
        bool last = InterlockedCompareExchange(&stop, 0, 0) != 0;
        drain();
        if (last) return 0;
        Sleep(opt.flush_ms);
    }
}

/// Format one line into buf: the elapsed milliseconds, the time of day if asked, the text, a newline.
/// @return the line's length in bytes, cut to fit size.
inline int format(char *buf, size_t size, const char *fmt, va_list ap) {
    int n = snprintf(buf, size, "%9llu ", (unsigned long long)(GetTickCount64() - t0));
    if (opt.clock) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        n += snprintf(buf + n, size - (size_t)n, "%02u:%02u:%02u.%03u ", st.wHour, st.wMinute, st.wSecond,
                      st.wMilliseconds);
    }
    int m = vsnprintf(buf + n, size - (size_t)n - 1, fmt, ap);
    n += m > 0 ? m : 0;
    if (n > (int)size - 2) n = (int)size - 2;
    buf[n++] = '\n';
    return n;
}

}  // namespace detail

/// The level the log was opened with (0 when closed): lines at or below it are written.
inline int level() { return detail::current; }

/// A line of level lv would be written: for work done only to log.
inline bool on(int lv) { return lv >= 1 && lv <= detail::current; }

/// Stop the writer (writing what is queued) and close the file. Lines logged after this are dropped. Call it only
/// when no other thread can still be logging: a queued line in flight could land in the freed queue.
inline void close() {
    using namespace detail;
    AcquireSRWLockExclusive(&lock);
    current = 0;
    ReleaseSRWLockExclusive(&lock);
    if (writer) {
        InterlockedExchange(&stop, 1);
        WaitForSingleObject(writer, 5000);
        CloseHandle(writer);
        writer = nullptr;
    }
    AcquireSRWLockExclusive(&lock);
    if (queue) {
        drain();
        VirtualFree(queue, 0, MEM_RELEASE);
        queue = nullptr;
    }
    if (file) CloseHandle(file);
    file = nullptr;
    ReleaseSRWLockExclusive(&lock);
}

/// Open the log with these options, closing it first if it is open. A queue that can't be set up falls back to
/// writing each line as it comes.
/// @return false if the file can't be created; the output, if any, still gets the lines.
inline bool open(const Options &o) {
    using namespace detail;
    close();
    AcquireSRWLockExclusive(&lock);
    opt = o;
    written = 0;
    queued_count = 0;
    qw = 0;
    qr = 0;
    dropped = 0;
    dropped_reported = 0;
    stop = 0;
    bool ok = true;
    if (o.path && o.level > 0) {
        HANDLE h = CreateFileW(o.path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                               nullptr);
        file = h == INVALID_HANDLE_VALUE ? nullptr : h;
        ok = file != nullptr;
    }
    if (o.queued && o.level > 0 && o.queue_lines) {
        queue = (Slot *)VirtualAlloc(nullptr, o.queue_lines * sizeof(Slot), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        writer = queue ? CreateThread(nullptr, 0, writer_main, nullptr, 0, nullptr) : nullptr;
        if (!writer && queue) VirtualFree(queue, 0, MEM_RELEASE), queue = nullptr;
    }
    opt.queued = writer != nullptr;
    t0 = GetTickCount64();
    current = o.level;
    ReleaseSRWLockExclusive(&lock);
    return ok;
}

namespace detail {

/// line() and try_line(): format one line, then write it, or queue it when the log is queued.
/// @param wait unqueued: wait for the lock; false: drop the line if the lock is held
/// @return true if the line was written or queued
inline bool put(int level, bool wait, const char *fmt, va_list ap) {
    if (level < 1 || level > current) return false;
    char buf[LINE];
    int n = format(buf, sizeof buf, fmt, ap);
    if (!opt.queued) {
        if (wait) AcquireSRWLockExclusive(&lock);
        else if (!TryAcquireSRWLockExclusive(&lock)) return false;
        bool ok = current != 0;
        if (ok) emit(buf, (size_t)n);
        ReleaseSRWLockExclusive(&lock);
        return ok;
    }
    if (opt.max_lines && (unsigned)InterlockedIncrement(&queued_count) > opt.max_lines) return false;
    LONG64 w = InterlockedCompareExchange64(&qw, 0, 0);
    for (;;) {
        if (w - InterlockedCompareExchange64(&qr, 0, 0) >= (LONG64)opt.queue_lines) {
            InterlockedIncrement64(&dropped);
            return false;
        }
        LONG64 seen = InterlockedCompareExchange64(&qw, w + 1, w);
        if (seen == w) break;
        w = seen;
    }
    Slot &s = queue[w % opt.queue_lines];
    if (n > (int)sizeof s.text) {  // cut short, still one line
        n = (int)sizeof s.text;
        buf[n - 1] = '\n';
    }
    memcpy(s.text, buf, (size_t)n);
    s.n = n;
    InterlockedExchange(&s.ready, 1);
    return true;
}

}  // namespace detail

/// Log one line: a printf format and its values, no newline. Dropped if its level is above the log's.
inline void line(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
inline void line(int level, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    detail::put(level, true, fmt, ap);
    va_end(ap);
}

/// line() that never waits, for an exception handler or anything else that may run while this thread is already
/// writing a line: unqueued, the line is dropped if another write holds the lock. Queued, it is queued as line() does.
/// @return true if the line was written or queued
inline bool try_line(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
inline bool try_line(int level, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    bool ok = detail::put(level, false, fmt, ap);
    va_end(ap);
    return ok;
}

}  // namespace modkit::log
