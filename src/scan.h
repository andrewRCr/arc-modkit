// SPDX-License-Identifier: MIT

// scan.h: finding a game's code by its bytes, so that a mod carries no addresses and a game update that only moves
// the code needs no new build
//
// a mod carries a short pattern of each function's bytes, with wildcards where a build differs (call and jump targets,
// the addresses of globals), and finds them all in one pass over the image's code. a hash of a whole function, those
// bytes left out, checks that what was found is the code the mod was made for. the pass reads each position's two
// bytes once and looks them up in a table of the patterns' first two bytes, so most positions cost one lookup.
//
// the exception table and padding finder are for 64-bit images only: a 32-bit image has no exception table. padding is
// taken only from a gap between two functions the table lists, and only when the whole gap is int3, since a leaf
// function, which the table leaves out, may sit in a gap.

#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "mem.h"

namespace modkit {
namespace scan {

/// a byte pattern: up to 64 bytes, each a value or any value
struct Pattern {
    uint8_t n;          ///< its length
    uint8_t bytes[64];  ///< the values, where any isn't set
    bool any[64];       ///< any value matches here
};

/// one pattern's matches
struct Found {
    uint32_t count;  ///< how many times it occurs
    size_t at;       ///< where the first one starts, from the start of the memory scanned
};

/// a function's place in a 64-bit image's exception table (.pdata), as RVAs
struct Extent {
    uint32_t begin;   ///< its first byte
    uint32_t end;     ///< one past its last
    uint32_t unwind;  ///< its unwind data
};

namespace detail {

inline int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// the pattern matches at p from its third byte on (the pass has compared the first two)
inline bool matches(const uint8_t *p, const Pattern &pat) {
    for (unsigned i = 2; i < pat.n; i++)
        if (!pat.any[i] && p[i] != pat.bytes[i]) return false;
    return true;
}

}  // namespace detail

/// read a pattern written as hex bytes and "??" for any, separated by spaces ("48 8b 05 ?? ?? ?? ??")
/// @return false if it is malformed, empty, longer than 64 bytes, or its first two bytes aren't values
inline bool parse(const char *text, Pattern *out) {
    memset(out, 0, sizeof *out);
    const char *s = text;
    while (*s) {
        if (*s == ' ') {
            s++;
            continue;
        }
        if (out->n == sizeof out->bytes) return false;
        if (s[0] == '?' && s[1] == '?') {
            out->any[out->n++] = true;
        } else {
            const int hi = detail::hex_digit(s[0]), lo = hi < 0 ? -1 : detail::hex_digit(s[1]);
            if (lo < 0) return false;
            out->bytes[out->n++] = (uint8_t)(hi << 4 | lo);
        }
        s += 2;
        if (*s && *s != ' ') return false;
    }
    return out->n >= 2 && !out->any[0] && !out->any[1];
}

/// every pattern's matches in n bytes of memory, in one pass
/// @param out count results, in the patterns' order
inline void find(const uint8_t *mem, size_t n, const Pattern *patterns, size_t count, Found *out) {
    // a bit for each pair of first bytes some pattern starts with
    uint64_t first[65536 / 64] = {};
    for (size_t k = 0; k < count; k++) {
        out[k] = {};
        const unsigned w = patterns[k].bytes[0] | patterns[k].bytes[1] << 8;
        first[w / 64] |= 1ull << (w % 64);
    }
    for (size_t i = 0; i + 1 < n; i++) {
        const unsigned w = mem[i] | mem[i + 1] << 8;
        if (!(first[w / 64] >> (w % 64) & 1)) continue;
        for (size_t k = 0; k < count; k++) {
            const Pattern &p = patterns[k];
            if (p.bytes[0] != mem[i] || p.bytes[1] != mem[i + 1] || i + p.n > n || !detail::matches(mem + i, p))
                continue;
            if (out[k].count++ == 0) out[k].at = i;
        }
    }
}

/// a 64-bit FNV-1a hash of n bytes, with the 4-byte groups at the given offsets hashed as zeros
/// @param masked the offsets of the groups left out, in ascending order, each below n - 3
inline uint64_t masked_hash(const uint8_t *p, size_t n, const uint16_t *masked, size_t n_masked) {
    uint64_t h = 0xcbf29ce484222325ull;
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        while (m < n_masked && masked[m] + 4u <= i) m++;
        const bool out = m < n_masked && masked[m] <= i && i < masked[m] + 4u;
        h = (h ^ (out ? 0 : p[i])) * 0x100000001b3ull;
    }
    return h;
}

/// the jumps (e9 and a rel32) in n bytes of memory that land on target
inline Found jumps_to(const uint8_t *mem, size_t n, const uint8_t *target) {
    Found f = {};
    for (size_t i = 0; i + 5 <= n; i++) {
        if (mem[i] != 0xe9) continue;
        int32_t rel;
        memcpy(&rel, mem + i + 1, 4);
        if (mem + i + 5 + rel != target) continue;
        if (f.count++ == 0) f.at = i;
    }
    return f;
}

/// a section of the image loaded at base, by its name
/// @return false if the headers can't be read or have no such section; rva and size are then 0
inline bool section(const uint8_t *base, const char *name, uint32_t *rva, uint32_t *size) {
    *rva = *size = 0;
    uint32_t pe = 0;
    uint16_t count = 0, optional = 0;
    if (!read(base + 0x3c, &pe) || !read(base + pe + 6, &count) || !read(base + pe + 20, &optional)) return false;
    for (uint16_t i = 0; i < count; i++) {
        uint8_t header[40];
        if (!read(base + pe + 24 + optional + 40u * i, header, sizeof header)) return false;
        if (strncmp((const char *)header, name, 8)) continue;
        memcpy(size, header + 8, 4);
        memcpy(rva, header + 12, 4);
        return true;
    }
    return false;
}

/// the exception table of the 64-bit image loaded at base: every function with unwind data, in order of address.
/// leaf functions, which have none, aren't listed.
/// @return false if the headers can't be read, the image isn't 64-bit, or the table is missing or outside the image
inline bool extents(const uint8_t *base, const Extent **table, uint32_t *count) {
    *table = nullptr, *count = 0;
    uint32_t pe = 0, image_size = 0, directories = 0, dir[2] = {};
    uint16_t magic = 0;
    if (!read(base + 0x3c, &pe) || !read(base + pe + 24, &magic) || magic != 0x20b ||
        !read(base + pe + 24 + 56, &image_size) || !read(base + pe + 24 + 108, &directories) || directories <= 3 ||
        !read(base + pe + 24 + 112 + 3 * 8, dir, sizeof dir))
        return false;
    if (!dir[0] || dir[1] < sizeof(Extent) || dir[0] > image_size || dir[1] > image_size - dir[0]) return false;
    *table = (const Extent *)(base + dir[0]);
    *count = dir[1] / sizeof(Extent);
    return true;
}

/// the first gap between two functions of a 64-bit image's exception table that starts after rva and ends by end, is
/// at least n bytes long, and holds only int3: the padding the compiler leaves between functions, which never runs
/// @param base the image, which the table's RVAs are relative to
/// @param end the RVA no gap may reach past, such as the end of the code section
/// @return the gap's RVA, or 0 if there is none
inline uint32_t padding(const uint8_t *base, const Extent *table, uint32_t count, uint32_t rva, uint32_t n,
                        uint32_t end) {
    // the first function ending after rva: the table is in order of address, so its ends are too
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (table[mid].end > rva)
            hi = mid;
        else
            lo = mid + 1;
    }
    for (uint32_t j = lo; j + 1 < count; j++) {
        const uint32_t start = table[j].end, next = table[j + 1].begin;
        if (next > end) break;
        if (next < start || next - start < n) continue;
        uint32_t k = 0;
        while (k < next - start && base[start + k] == 0xcc) k++;
        if (k == next - start) return start;
    }
    return 0;
}

}  // namespace scan
}  // namespace modkit
