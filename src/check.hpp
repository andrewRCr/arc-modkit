// SPDX-License-Identifier: MIT

// check.hpp: checks that a game is the build a mod was made for.
//
// Its executable's PE timestamp, and the code a patch expects at the addresses it patches. Addresses are relative to
// the image's base (RVAs).
#pragma once

#include "mem.hpp"

namespace modkit {

/// The PE header's TimeDateStamp of the image loaded at base.
/// @return the timestamp, or 0 if it can't be read.
inline uint32_t pe_timestamp(const uint8_t *base) {
    uint32_t pe = 0, ts = 0;
    if (!read(base + 0x3c, &pe) || !read(base + pe + 8, &ts)) return 0;
    return ts;
}

/// The n bytes at rva are sig (n at most 256).
inline bool bytes_at(const uint8_t *base, uint32_t rva, const uint8_t *sig, size_t n) {
    uint8_t b[256];
    if (n > sizeof b) return false;
    return read(base + rva, b, n) && !memcmp(b, sig, n);
}

/// bytes_at for a signature array, its whole length.
template <size_t N>
inline bool bytes_at(const uint8_t *base, uint32_t rva, const uint8_t (&sig)[N]) {
    return bytes_at(base, rva, sig, N);
}

/// Where the rel32 call or jump at rva (e8 or e9 and four bytes) goes.
/// @param target set to where it goes, as an RVA
/// @return false if the bytes at rva aren't a rel32 call or jump.
inline bool rel32_target(const uint8_t *base, uint32_t rva, uint32_t *target) {
    uint8_t b[5];
    int32_t rel;
    if (!read(base + rva, b, 5) || (b[0] != 0xe8 && b[0] != 0xe9)) return false;
    memcpy(&rel, b + 1, 4);
    *target = rva + 5 + (uint32_t)rel;
    return true;
}

/// The call at rva, with the bytes before it, is as expected and goes to target.
/// @param rva the call's own address (its e8)
/// @param sig the bytes before the call, then the call's e8: its last byte sits at rva
/// @param n sig's length
/// @param target the RVA the call has to go to
inline bool call_matches(const uint8_t *base, uint32_t rva, const uint8_t *sig, size_t n, uint32_t target) {
    uint32_t to;
    if (n < 1 || n - 1 > rva) return false;
    return bytes_at(base, rva - (uint32_t)(n - 1), sig, n) && rel32_target(base, rva, &to) && to == target;
}

/// call_matches for a signature array, its whole length.
template <size_t N>
inline bool call_matches(const uint8_t *base, uint32_t rva, const uint8_t (&sig)[N], uint32_t target) {
    return call_matches(base, rva, sig, N, target);
}

}  // namespace modkit
