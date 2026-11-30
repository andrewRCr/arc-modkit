// SPDX-License-Identifier: MIT

// hook.hpp: hooking without a library: a call pointed somewhere else, or a function's start turned into a jump.
//
// Both go through a 14-byte absolute jump placed in memory within a rel32 jump of the patched code, so the patch
// itself is a 5-byte call or jump wherever the handler is.
#pragma once

#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace modkit {

/// A page of executable memory within a rel32 jump of at, searching upward from 32 MB past it.
/// @return the page, or nullptr if none was free up to 1.75 GB past at.
inline uint8_t *alloc_near(const void *at) {
    uint8_t *stub = nullptr;
    uint64_t start = ((uint64_t)at + 0x2000000ull) & ~0xffffull;
    for (uint64_t a = start; a < (uint64_t)at + 0x70000000ull && !stub; a += 0x10000)
        stub = (uint8_t *)VirtualAlloc((void *)a, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    return stub;
}

/// Write a 14-byte absolute jump at p: jmp [rip+0], then the target's address.
/// @param to the target
inline void put_jump(uint8_t *p, const void *to) {
    uint64_t target = (uint64_t)to;
    p[0] = 0xff, p[1] = 0x25;
    memset(p + 2, 0, 4);
    memcpy(p + 6, &target, 8);
}

namespace detail {
/// The rel32 from an instruction ending at from_end to to.
/// @return false if to is out of a rel32's reach.
inline bool rel32(const uint8_t *from_end, const uint8_t *to, int32_t *out) {
    int64_t rel = (int64_t)(to - from_end);
    if (rel > 0x7fffffffLL || rel < -0x80000000LL) return false;
    *out = (int32_t)rel;
    return true;
}
}  // namespace detail

/// Send a function's calls to fn. Its first n bytes become a jump to a stub that jumps to fn, padded with int3. The
/// stub: +0 the jump to fn, +16 the moved bytes, then the jump back.
/// @param at the function's start
/// @param n 5 to 32: whole instructions that run the same anywhere, with no jump into them
/// @param orig set to the moved bytes followed by a jump back, to call the function itself
/// @return false if n is out of range, no memory near at was free, or its page couldn't be made writable.
inline bool detour(void *at, size_t n, const void *fn, void **orig) {
    uint8_t *p = (uint8_t *)at;
    if (n < 5 || n > 32) return false;
    uint8_t *stub = alloc_near(p);
    int32_t r32;
    if (!stub || !detail::rel32(p + 5, stub, &r32)) return false;
    put_jump(stub, fn);
    memcpy(stub + 16, p, n);
    put_jump(stub + 16 + n, p + n);
    FlushInstructionCache(GetCurrentProcess(), stub, 64);
    *orig = stub + 16;
    DWORD old;
    if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[0] = 0xe9;
    memcpy(p + 1, &r32, 4);
    for (size_t i = 5; i < n; i++) p[i] = 0xcc;
    VirtualProtect(p, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, n);
    return true;
}

/// Point one 5-byte rel32 call (e8) at fn, through a jump placed within the call's reach.
/// @return false if no memory near the call was free or its page couldn't be made writable.
inline bool redirect_call(void *call, const void *fn) {
    uint8_t *p = (uint8_t *)call;
    uint8_t *stub = alloc_near(p);
    int32_t r32;
    if (!stub || !detail::rel32(p + 5, stub, &r32)) return false;
    put_jump(stub, fn);
    FlushInstructionCache(GetCurrentProcess(), stub, 14);
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(p + 1, &r32, 4);
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}

}  // namespace modkit
