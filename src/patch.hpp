// SPDX-License-Identifier: MIT

// patch.hpp: changes to a game's code made as one set: every patch's bytes checked first, then all written, or none;
// and one pointer slot swapped, if it still holds the game's own pointer.
//
// A mod that changes several places in the game lists them as patches: where (an RVA), the bytes expected there and
// the bytes that replace them. apply_patches checks every patch before it writes any, writes them in the list's order,
// and if a write fails (its page can't be made writable), puts back the ones already written, newest first. The game
// is left with every patch or, as far as the writes back allow, with none.
//
// A hook through a vtable takes one slot, which a game thread may read at any moment and another mod may want too.
// swap_slot checks and writes it in one compare-exchange, so neither a half-written pointer nor another mod's hook
// can come between the check and the write.
#pragma once

#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "check.hpp"

namespace modkit {

namespace detail {
/// Run write() with the n bytes at p made writable, then put their protection back and flush the instruction cache.
/// @return false if they couldn't be made writable; write() isn't run then.
template <class F>
inline bool with_writable(void *p, size_t n, F write) {
    DWORD old;
    if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    write();
    VirtualProtect(p, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, n);
    return true;
}
}  // namespace detail

/// Write n bytes over code or read-only data at p: its pages made writable, the bytes copied, their protection put
/// back and the instruction cache flushed. A pointer-sized write to an address aligned to it (a vtable slot) is one
/// store, so another thread reading the slot meanwhile sees the old pointer or the new one, never a mix.
/// @return false if the pages couldn't be made writable; nothing is written then.
inline bool write_code(void *p, const void *bytes, size_t n) {
    return detail::with_writable(p, n, [&] {
        if (n == sizeof(uintptr_t) && (uintptr_t)p % sizeof(uintptr_t) == 0) {
            uintptr_t v;
            memcpy(&v, bytes, sizeof v);
            __atomic_store_n((uintptr_t *)p, v, __ATOMIC_SEQ_CST);
        } else {
            memcpy(p, bytes, n);
        }
    });
}

/// Point a pointer slot in code or read-only data (a vtable entry) at `to`, if it still holds `expect`, in one
/// compare-exchange: a thread reading the slot meanwhile sees the old pointer or the new one, and a pointer another mod
/// writes there between the check and the write is left in place. A slot found holding anything else is left without
/// its page's protection being touched; otherwise the protection is put back after.
/// @param slot a pointer-sized slot, aligned to its size
/// @param to the pointer it gets
/// @param expect the pointer it must hold: the game's own
/// @return false, with the slot left as it was, if it isn't aligned or readable, holds another pointer, or its page
/// couldn't be made writable
inline bool swap_slot(void *slot, const void *to, const void *expect) {
    uintptr_t want = (uintptr_t)expect, now = 0;
    if ((uintptr_t)slot % sizeof(uintptr_t) || !read(slot, &now, sizeof now) || now != want) return false;
    bool swapped = false;
    bool writable = detail::with_writable(slot, sizeof(uintptr_t), [&] {
        swapped = __atomic_compare_exchange_n((uintptr_t *)slot, &want, (uintptr_t)to, false, __ATOMIC_SEQ_CST,
                                              __ATOMIC_SEQ_CST);
    });
    return writable && swapped;
}

/// One change: n bytes at rva, expected to be `expect`, to become `write`.
struct Patch {
    uint32_t rva;           ///< where, relative to the image's base
    uint32_t n;             ///< how many bytes, 1 to 256
    const uint8_t *expect;  ///< the bytes that must be there
    const uint8_t *write;   ///< the bytes written in their place
    const char *what;       ///< what it changes, for the mod's log
};

/// What apply_patches did. Exactly one of these holds: every patch was written (written == count); a patch's bytes
/// weren't as expected (mismatch set, nothing written); or a write failed (failed set).
struct PatchResult {
    size_t written = 0;              ///< patches written and left in place
    const Patch *mismatch = nullptr;  ///< the first patch whose bytes weren't as expected
    const Patch *failed = nullptr;    ///< the patch whose write failed
    DWORD error = 0;                 ///< GetLastError() after the failed write
    size_t before = 0;               ///< after a failed write: how many patches were written before it
    size_t undone = 0;               ///< of those, how many were put back (before == undone: the image is as it was)
};

/// Check every patch's bytes in the image at base; if all are as expected, write them in order. If a write fails,
/// put back the ones written before it, newest first. Patches in the list must not overlap.
///
/// A patch can be a pointer slot, such as a vtable entry: its expected bytes the original pointer, its written bytes
/// the new one. If the slot is pointer-sized and aligned, write_code writes it in one store. The check comes before
/// the write as a separate read, though, not a compare-exchange: a slot another thread or mod may change at the same
/// time takes swap_slot instead.
inline PatchResult apply_patches(uint8_t *base, const Patch *patches, size_t count) {
    PatchResult r;
    for (size_t i = 0; i < count; i++)
        if (!bytes_at(base, patches[i].rva, patches[i].expect, patches[i].n)) {
            r.mismatch = &patches[i];
            return r;
        }
    size_t i = 0;
    for (; i < count; i++)
        if (!write_code(base + patches[i].rva, patches[i].write, patches[i].n)) break;
    if (i == count) {
        r.written = count;
        return r;
    }
    r.failed = &patches[i];
    r.error = GetLastError();
    r.before = i;
    while (i-- > 0) r.undone += write_code(base + patches[i].rva, patches[i].expect, patches[i].n);
    return r;
}

/// apply_patches for a patch array, its whole length.
template <size_t N>
inline PatchResult apply_patches(uint8_t *base, const Patch (&patches)[N]) {
    return apply_patches(base, patches, N);
}

}  // namespace modkit
