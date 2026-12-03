// SPDX-License-Identifier: MIT

// mem_test.cpp: tests of mem.h, reading memory that may not be there
//
//   mem_test.exe [case ...]

#include "../src/mem.h"
#include "../src/test.h"

#include <stdio.h>
#include <string.h>

// ---- memory reads ------------------------------------------------------------------------------------------------

static void read_copies_readable_memory() {
    int src[3] = {1, 2, 3}, dst[3] = {0};
    CHECK(modkit::read(src, dst, sizeof dst));
    CHECK(dst[0] == 1 && dst[1] == 2 && dst[2] == 3);
    int one = 0;
    CHECK(modkit::read(&src[2], &one) && one == 3);
}

static void read_fails_below_0x10000_and_zeroes_out() {
    int dst = 7;
    CHECK(!modkit::read((const void *)0x8, &dst));
    CHECK(dst == 0);
}

static void read_fails_on_reserved_memory() {
    void *p = VirtualAlloc(nullptr, 0x1000, MEM_RESERVE, PAGE_NOACCESS);
    int dst = 7;
    CHECK(p && !modkit::read(p, &dst) && dst == 0);
    VirtualFree(p, 0, MEM_RELEASE);
}

static void read_text_stops_at_nul_and_masks_unprintable() {
    char out[32];
    modkit::read_text("ab\x01" "c\0zz", out, sizeof out);
    CHECK(!strcmp(out, "ab?c"));
}

static void read_text_cuts_long_strings() {
    char out[5];
    modkit::read_text("abcdefghijklmnopqrstuvwxyz", out, sizeof out);
    CHECK(!strcmp(out, "abcd"));
}

static void read_text_unreadable_reads_as_question_mark() {
    char out[8] = "x";
    modkit::read_text((const void *)0x10, out, sizeof out);
    CHECK(!strcmp(out, "?"));
    modkit::read_text(nullptr, out, sizeof out);
    CHECK(!strcmp(out, "?"));
}

static void executable_tells_code_from_data() {
    static int data;
    CHECK(modkit::executable((const void *)&read_copies_readable_memory));
    CHECK(!modkit::executable(&data));
}

static const modkit::test::Case CASES[] = {
    CASE(read_copies_readable_memory),
    CASE(read_fails_below_0x10000_and_zeroes_out),
    CASE(read_fails_on_reserved_memory),
    CASE(read_text_stops_at_nul_and_masks_unprintable),
    CASE(read_text_cuts_long_strings),
    CASE(read_text_unreadable_reads_as_question_mark),
    CASE(executable_tells_code_from_data),
};

int main(int argc, char **argv) { return modkit::test::run(CASES, argc, argv); }
