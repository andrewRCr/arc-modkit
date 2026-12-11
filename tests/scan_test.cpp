// SPDX-License-Identifier: MIT

// scan_test.cpp: tests of scan.h, finding a game's code by its bytes
//
//   scan_test.exe [case ...]
//
// in made-up memory: how a pattern is read and which are refused; a pattern found once, twice or not at all, at either
// end of the memory and never past it, with wildcards and several patterns in one pass; the hash changing with any
// byte but the masked ones; the jumps landing on an address, forward and back; a section and the exception table
// found in a made-up image's headers, and a table that isn't there or lies outside the image refused; padding taken
// only from a gap between functions made of int3 throughout and long enough. and in this program's own image: its
// code section, and in a 64-bit build its exception table and the padding in it.

#include "../src/scan.h"
#include "../src/test.h"

#include <windows.h>

#include <string.h>

namespace {

modkit::scan::Pattern read(const char *text) {
    modkit::scan::Pattern p;
    CHECK(modkit::scan::parse(text, &p));
    return p;
}

modkit::scan::Found find_one(const uint8_t *mem, size_t n, const char *text) {
    const modkit::scan::Pattern p = read(text);
    modkit::scan::Found f;
    modkit::scan::find(mem, n, &p, 1, &f);
    return f;
}

void a_pattern_is_read_with_wildcards() {
    const modkit::scan::Pattern p = read("48 8B 05 ?? ?? ?? ??  c3");
    CHECK(p.n == 8 && p.bytes[0] == 0x48 && p.bytes[1] == 0x8b && p.bytes[2] == 0x05 && p.bytes[7] == 0xc3);
    CHECK(!p.any[2] && p.any[3] && p.any[6] && !p.any[7]);
}

void malformed_patterns_are_refused() {
    modkit::scan::Pattern p;
    CHECK(!modkit::scan::parse("", &p));
    CHECK(!modkit::scan::parse("48", &p));            // one byte
    CHECK(!modkit::scan::parse("?? 8b 05", &p));      // a wildcard first
    CHECK(!modkit::scan::parse("48 ?? 05", &p));      // or second
    CHECK(!modkit::scan::parse("48 8b 5", &p));       // half a byte
    CHECK(!modkit::scan::parse("48 8b 0g", &p));      // not hex
    CHECK(!modkit::scan::parse("48 8b058b", &p));     // no space between bytes
    char long_one[65 * 3 + 1] = {};
    for (int i = 0; i < 65; i++) memcpy(long_one + 3 * i, "90 ", 3);
    CHECK(!modkit::scan::parse(long_one, &p));        // 65 bytes
    long_one[64 * 3 - 1] = 0;
    CHECK(modkit::scan::parse(long_one, &p) && p.n == 64);
}

void a_pattern_found_once_gives_its_place() {
    const uint8_t mem[] = {0xcc, 0x48, 0x8b, 0x05, 1, 2, 3, 4, 0xc3, 0xcc};
    const modkit::scan::Found f = find_one(mem, sizeof mem, "48 8b 05 ?? ?? ?? ?? c3");
    CHECK(f.count == 1 && f.at == 1);
}

void a_pattern_found_twice_is_counted_twice() {
    const uint8_t mem[] = {0x48, 0x8b, 0x05, 9, 0xc3, 0x48, 0x8b, 0x05, 7, 0xc3};
    const modkit::scan::Found f = find_one(mem, sizeof mem, "48 8b 05 ?? c3");
    CHECK(f.count == 2 && f.at == 0);
}

void a_pattern_not_there_counts_zero() {
    const uint8_t mem[] = {0x48, 0x8b, 0x05, 9, 0xc2, 0x48, 0x8b};
    CHECK(find_one(mem, sizeof mem, "48 8b 05 ?? c3").count == 0);
}

void a_match_at_the_end_is_found_and_none_runs_past_it() {
    const uint8_t mem[] = {0x90, 0x48, 0x8b, 0x05, 0xc3};
    CHECK(find_one(mem, sizeof mem, "48 8b 05 c3").count == 1);
    // the same bytes cut one short: the pattern would run past the end
    CHECK(find_one(mem, sizeof mem - 1, "48 8b 05 c3").count == 0);
    CHECK(find_one(mem, sizeof mem, "05 c3 ??").count == 0);
}

void several_patterns_are_found_in_one_pass() {
    const uint8_t mem[] = {0x48, 0x8b, 0x05, 1, 0x48, 0x8b, 0x0d, 2, 0xe8, 0, 0, 0, 0};
    modkit::scan::Pattern p[3] = {read("48 8b 05 ??"), read("48 8b 0d ??"), read("e8 00 ?? ?? 00")};
    modkit::scan::Found f[3];
    modkit::scan::find(mem, sizeof mem, p, 3, f);
    CHECK(f[0].count == 1 && f[0].at == 0);
    CHECK(f[1].count == 1 && f[1].at == 4);
    CHECK(f[2].count == 1 && f[2].at == 8);
}

void the_hash_changes_with_any_byte_but_the_masked_ones() {
    uint8_t code[16];
    for (int i = 0; i < 16; i++) code[i] = (uint8_t)(0x40 + i);
    const uint16_t masked[] = {2, 9};
    const uint64_t h = modkit::scan::masked_hash(code, sizeof code, masked, 2);
    for (int i = 0; i < 16; i++) {
        code[i] ^= 0x5a;
        const bool out = (i >= 2 && i < 6) || (i >= 9 && i < 13);
        CHECK((modkit::scan::masked_hash(code, sizeof code, masked, 2) == h) == out);
        code[i] ^= 0x5a;
    }
    CHECK(modkit::scan::masked_hash(code, sizeof code, nullptr, 0) != h);
}

void the_jumps_landing_on_an_address_are_found() {
    uint8_t mem[32] = {};
    // a jump at 2 forward to 20, one at 24 back to 20, and one at 10 that lands elsewhere
    const int32_t forward = 20 - 7, back = 20 - 29, elsewhere = 3;
    mem[2] = 0xe9, memcpy(mem + 3, &forward, 4);
    mem[24] = 0xe9, memcpy(mem + 25, &back, 4);
    mem[10] = 0xe9, memcpy(mem + 11, &elsewhere, 4);
    const modkit::scan::Found f = modkit::scan::jumps_to(mem, sizeof mem, mem + 20);
    CHECK(f.count == 2 && f.at == 2);
    CHECK(modkit::scan::jumps_to(mem, sizeof mem, mem + 21).count == 0);
}

void a_section_is_found_by_its_name() {
    alignas(8) uint8_t img[0x200] = {};
    const uint32_t pe = 0x80;
    const uint16_t count = 2, optional = 0xf0;
    memcpy(img + 0x3c, &pe, 4);
    memcpy(img + pe + 6, &count, 2);
    memcpy(img + pe + 20, &optional, 2);
    uint8_t *h = img + pe + 24 + optional;
    const uint32_t text[2] = {0x1234, 0x1000}, data[2] = {0x88, 0x3000};
    memcpy(h, ".text", 5), memcpy(h + 8, text, 8);
    memcpy(h + 40, ".data", 5), memcpy(h + 48, data, 8);
    uint32_t rva, size;
    CHECK(modkit::scan::section(img, ".data", &rva, &size) && rva == 0x3000 && size == 0x88);
    CHECK(modkit::scan::section(img, ".text", &rva, &size) && rva == 0x1000 && size == 0x1234);
    CHECK(!modkit::scan::section(img, ".tex", &rva, &size) && rva == 0 && size == 0);
    CHECK(!modkit::scan::section(img, ".pdata", &rva, &size));
}

// a made-up 64-bit image: its headers, an exception table at 0x200 of `count` functions, and code from 0x400
struct MadeUp {
    alignas(8) uint8_t img[0x600] = {};
    MadeUp(const modkit::scan::Extent *functions, uint32_t count) {
        const uint32_t pe = 0x80, image_size = sizeof img, directories = 16, table[2] = {0x200, 12 * count};
        const uint16_t magic = 0x20b;
        memcpy(img + 0x3c, &pe, 4);
        memcpy(img + pe + 24, &magic, 2);
        memcpy(img + pe + 24 + 56, &image_size, 4);
        memcpy(img + pe + 24 + 108, &directories, 4);
        memcpy(img + pe + 24 + 112 + 3 * 8, table, 8);
        memcpy(img + 0x200, functions, 12 * count);
    }
};

void the_exception_table_is_read_from_the_headers() {
    const modkit::scan::Extent functions[] = {{0x400, 0x420, 0}, {0x430, 0x440, 0}};
    MadeUp m(functions, 2);
    const modkit::scan::Extent *table;
    uint32_t count;
    CHECK(modkit::scan::extents(m.img, &table, &count) && count == 2 && table == (const modkit::scan::Extent *)(m.img + 0x200));
    CHECK(table[1].begin == 0x430 && table[1].end == 0x440);
    const uint32_t outside[2] = {0x5f8, 24};  // runs past the image's end
    memcpy(m.img + 0x80 + 24 + 112 + 3 * 8, outside, 8);
    CHECK(!modkit::scan::extents(m.img, &table, &count) && !table && count == 0);
    const uint32_t none[2] = {0, 0};
    memcpy(m.img + 0x80 + 24 + 112 + 3 * 8, none, 8);
    CHECK(!modkit::scan::extents(m.img, &table, &count));
    MadeUp narrow(functions, 2);
    const uint16_t pe32 = 0x10b;  // a 32-bit image has no such table
    memcpy(narrow.img + 0x80 + 24, &pe32, 2);
    CHECK(!modkit::scan::extents(narrow.img, &table, &count));
}

void padding_is_a_gap_of_int3_only() {
    // gaps: 0x420 (16 bytes of int3), 0x440 (16, with a leaf function's byte at 0x448), 0x460 (16 of int3), 0x480
    // (8 of int3)
    const modkit::scan::Extent functions[] = {
        {0x400, 0x420, 0}, {0x430, 0x440, 0}, {0x450, 0x460, 0}, {0x470, 0x480, 0}, {0x488, 0x4a0, 0}};
    MadeUp m(functions, 5);
    memset(m.img + 0x400, 0x90, 0x100);
    memset(m.img + 0x420, 0xcc, 16), memset(m.img + 0x440, 0xcc, 16), memset(m.img + 0x460, 0xcc, 16);
    memset(m.img + 0x480, 0xcc, 8);
    m.img[0x448] = 0xc3;
    const modkit::scan::Extent *table;
    uint32_t count;
    CHECK(modkit::scan::extents(m.img, &table, &count));
    CHECK(modkit::scan::padding(m.img, table, count, 0x410, 14, 0x500) == 0x420);  // from inside a function
    CHECK(modkit::scan::padding(m.img, table, count, 0x400, 16, 0x500) == 0x420);  // the gap's whole length
    CHECK(modkit::scan::padding(m.img, table, count, 0x420, 14, 0x500) == 0x460);  // after a gap: the next whole one
    CHECK(modkit::scan::padding(m.img, table, count, 0x428, 14, 0x500) == 0x460);  // from inside a gap
    CHECK(modkit::scan::padding(m.img, table, count, 0x400, 17, 0x500) == 0);      // none long enough
    CHECK(modkit::scan::padding(m.img, table, count, 0x460, 8, 0x500) == 0x480);   // a short gap, for a short ask
    CHECK(modkit::scan::padding(m.img, table, count, 0x430, 14, 0x46f) == 0);      // the gap at 0x460 runs past the end
    CHECK(modkit::scan::padding(m.img, table, count, 0x4a0, 1, 0x500) == 0);       // after the last function
}

// this program's own image, as the loader laid it out: its code found by name; in a 64-bit build, its exception
// table lists functions inside the code, in order, and some gap between them is int3 padding
void this_programs_own_image_is_read() {
    const uint8_t *base = (const uint8_t *)GetModuleHandleW(nullptr);
    uint32_t text, size;
    CHECK(modkit::scan::section(base, ".text", &text, &size) && text > 0 && size > 0);
    const modkit::scan::Extent *table;
    uint32_t count;
#ifdef _WIN64
    CHECK(modkit::scan::extents(base, &table, &count) && count > 10);
    bool inside = true, ordered = true;
    for (uint32_t i = 0; i < count; i++) {
        inside &= table[i].begin >= text && table[i].end <= text + size && table[i].begin < table[i].end;
        if (i) ordered &= table[i - 1].end <= table[i].begin;
    }
    CHECK(inside && ordered);
    const uint32_t gap = modkit::scan::padding(base, table, count, 0, 2, text + size);
    CHECK(gap >= text && gap < text + size && base[gap] == 0xcc && base[gap + 1] == 0xcc);
#else
    CHECK(!modkit::scan::extents(base, &table, &count) && !table && count == 0);
#endif
}

const modkit::test::Case kCases[] = {
    CASE(a_pattern_is_read_with_wildcards),
    CASE(malformed_patterns_are_refused),
    CASE(a_pattern_found_once_gives_its_place),
    CASE(a_pattern_found_twice_is_counted_twice),
    CASE(a_pattern_not_there_counts_zero),
    CASE(a_match_at_the_end_is_found_and_none_runs_past_it),
    CASE(several_patterns_are_found_in_one_pass),
    CASE(the_hash_changes_with_any_byte_but_the_masked_ones),
    CASE(the_jumps_landing_on_an_address_are_found),
    CASE(a_section_is_found_by_its_name),
    CASE(the_exception_table_is_read_from_the_headers),
    CASE(padding_is_a_gap_of_int3_only),
    CASE(this_programs_own_image_is_read),
};

}  // namespace

int main(int argc, char **argv) { return modkit::test::run(kCases, argc, argv); }
