// SPDX-License-Identifier: MIT

// hook.hpp: hooking without a library: a call pointed somewhere else, or a function's start turned into a jump.
//
// Both go through a jump placed in memory within a rel32 jump of the patched code, so the patch itself is a 5-byte
// call or jump wherever the handler is. In a 64-bit process that jump is 14 bytes, absolute, and the memory is looked
// for near the patch; in a 32-bit one a rel32 reaches every address, so it is a 5-byte jump in memory from anywhere.
#pragma once

#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace modkit {

#ifdef _WIN64
/// The size in bytes of the jump put_jump writes: 14 in a 64-bit process, 5 in a 32-bit one.
inline constexpr size_t jump_size = 14;
#else
/// The size in bytes of the jump put_jump writes: 14 in a 64-bit process, 5 in a 32-bit one.
inline constexpr size_t jump_size = 5;
#endif

/// A page of executable memory within a rel32 jump of at. In a 64-bit process it is searched for upward from 32 MB
/// past at; in a 32-bit one any page will do.
/// @return the page, or nullptr if none was free (64-bit: up to 1.75 GB past at).
inline uint8_t *alloc_near(const void *at) {
#ifdef _WIN64
    uint8_t *stub = nullptr;
    uint64_t start = ((uint64_t)at + 0x2000000ull) & ~0xffffull;
    for (uint64_t a = start; a < (uint64_t)at + 0x70000000ull && !stub; a += 0x10000)
        stub = (uint8_t *)VirtualAlloc((void *)a, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    return stub;
#else
    (void)at;
    return (uint8_t *)VirtualAlloc(nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#endif
}

/// Write a jump at p that reaches any address, jump_size bytes: in a 64-bit process jmp [rip+0] then the target's
/// address, in a 32-bit one jmp rel32.
/// @param to the target
inline void put_jump(uint8_t *p, const void *to) {
#ifdef _WIN64
    uint64_t target = (uint64_t)to;
    p[0] = 0xff, p[1] = 0x25;
    memset(p + 2, 0, 4);
    memcpy(p + 6, &target, 8);
#else
    uint32_t rel = (uint32_t)(uintptr_t)to - (uint32_t)(uintptr_t)(p + 5);
    p[0] = 0xe9;
    memcpy(p + 1, &rel, 4);
#endif
}

namespace detail {
/// The rel32 from an instruction ending at from_end to to.
/// @return false if to is out of a rel32's reach (never in a 32-bit process, where the offset wraps).
inline bool rel32(const uint8_t *from_end, const uint8_t *to, int32_t *out) {
#ifdef _WIN64
    int64_t rel = (int64_t)(to - from_end);
    if (rel > 0x7fffffffLL || rel < -0x80000000LL) return false;
    *out = (int32_t)rel;
#else
    *out = (int32_t)((uint32_t)(uintptr_t)to - (uint32_t)(uintptr_t)from_end);
#endif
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
    FlushInstructionCache(GetCurrentProcess(), stub, jump_size);
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(p + 1, &r32, 4);
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}

}  // namespace modkit
