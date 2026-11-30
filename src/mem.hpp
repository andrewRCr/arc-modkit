// SPDX-License-Identifier: MIT

// mem.hpp: reading memory that may not be there: game structures, followed through pointers that can be stale.
#pragma once

#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace modkit {

/// Copy n bytes from addr into out without faulting. An address below 0x10000 (a null pointer plus a field offset)
/// always fails.
/// @return false on failure, with out zeroed.
inline bool read(const void *addr, void *out, size_t n) {
    SIZE_T got = 0;
    memset(out, 0, n);
    if ((uintptr_t)addr < 0x10000) return false;
    return ReadProcessMemory(GetCurrentProcess(), addr, out, n, &got) && got == n;
}

/// read for one value of type T.
template <class T>
inline bool read(const void *addr, T *out) {
    return read(addr, out, sizeof *out);
}

/// A NUL-terminated string at p, copied into out with anything outside printable ASCII shown as '?'. A string longer
/// than out is cut short; one that can't be read at all reads as "?".
/// @param size out's size in bytes
inline void read_text(const void *p, char *out, size_t size) {
    size_t n = 0;
    char chunk[16];
    if (!size) return;
    out[0] = 0;
    while (p && n + 1 < size && read((const char *)p + n, chunk, sizeof chunk)) {
        for (size_t i = 0; i < sizeof chunk && n + 1 < size; i++) {
            if (!chunk[i]) {
                out[n] = 0;
                return;
            }
            out[n++] = (chunk[i] >= 0x20 && chunk[i] < 0x7f) ? chunk[i] : '?';
        }
    }
    out[n] = 0;
    if (!n) snprintf(out, size, "?");
}

/// The page holding p can be executed.
inline bool executable(const void *p) {
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof mbi)) return false;
    return (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

}  // namespace modkit
