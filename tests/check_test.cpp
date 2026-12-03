// SPDX-License-Identifier: MIT

// check_test.cpp: tests of check.h, checks that a game is the build a mod was made for
//
//   check_test.exe [case ...]

#include "../src/check.h"
#include "../src/test.h"

#include <stdio.h>
#include <string.h>

// ---- code and version checks -------------------------------------------------------------------------------------

static void pe_timestamp_reads_the_header() {
    const uint8_t *base = (const uint8_t *)GetModuleHandleW(nullptr);
    uint32_t pe, ts;
    memcpy(&pe, base + 0x3c, 4);
    memcpy(&ts, base + pe + 8, 4);
    CHECK(modkit::pe_timestamp(base) == ts);
    CHECK(modkit::pe_timestamp((const uint8_t *)0x10) == 0);
}

// a made-up image: at 0x100 the bytes 48 8b cf and a call to 0x800; at 0x200 a jump to 0x180
static uint8_t *fake_image() {
    uint8_t *img = (uint8_t *)VirtualAlloc(nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    static const uint8_t before[] = {0x48, 0x8b, 0xcf, 0xe8};
    memcpy(img + 0x100 - 3, before, sizeof before);
    int32_t rel = 0x800 - (0x100 + 5);
    memcpy(img + 0x101, &rel, 4);
    img[0x200] = 0xe9;
    rel = 0x180 - (0x200 + 5);
    memcpy(img + 0x201, &rel, 4);
    return img;
}

static void bytes_at_matches_only_the_same_bytes() {
    uint8_t *img = fake_image();
    static const uint8_t sig[] = {0x48, 0x8b, 0xcf};
    static const uint8_t other[] = {0x48, 0x8b, 0xce};
    CHECK(modkit::bytes_at(img, 0x100 - 3, sig));
    CHECK(!modkit::bytes_at(img, 0x100 - 3, other));
    CHECK(!modkit::bytes_at(img, 0x300, sig));
    VirtualFree(img, 0, MEM_RELEASE);
}

static void rel32_target_reads_calls_and_jumps() {
    uint8_t *img = fake_image();
    uint32_t to = 0;
    CHECK(modkit::rel32_target(img, 0x100, &to) && to == 0x800);
    CHECK(modkit::rel32_target(img, 0x200, &to) && to == 0x180);
    CHECK(!modkit::rel32_target(img, 0x300, &to));
    VirtualFree(img, 0, MEM_RELEASE);
}

static void call_matches_checks_the_bytes_and_the_target() {
    uint8_t *img = fake_image();
    static const uint8_t sig[] = {0x48, 0x8b, 0xcf, 0xe8};
    static const uint8_t other[] = {0x48, 0x8b, 0xce, 0xe8};
    CHECK(modkit::call_matches(img, 0x100, sig, 0x800));
    CHECK(!modkit::call_matches(img, 0x100, sig, 0x900));
    CHECK(!modkit::call_matches(img, 0x100, other, 0x800));
    CHECK(!modkit::call_matches(img, 0x2, sig, 0x800));  // the bytes before would start before the image
    VirtualFree(img, 0, MEM_RELEASE);
}

static const modkit::test::Case CASES[] = {
    CASE(pe_timestamp_reads_the_header),
    CASE(bytes_at_matches_only_the_same_bytes),
    CASE(rel32_target_reads_calls_and_jumps),
    CASE(call_matches_checks_the_bytes_and_the_target),
};

int main(int argc, char **argv) { return modkit::test::run(CASES, argc, argv); }
