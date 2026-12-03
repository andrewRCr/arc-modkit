// SPDX-License-Identifier: MIT

// hook_test.cpp: tests of hook.h, call redirects, detours and jumps
//
//   hook_test.exe [case ...]

#include "../src/hook.h"
#include "../src/mem.h"
#include "../src/test.h"

#include <stdio.h>
#include <string.h>

// ---- hooking -----------------------------------------------------------------------------------------------------

static uint8_t *code_page() {
    return (uint8_t *)VirtualAlloc(nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
}

static void put_jump_writes_an_absolute_jump() {
#ifdef _WIN64
    uint8_t b[14];
    modkit::put_jump(b, (const void *)0x1122334455667788ull);
    uint64_t target;
    memcpy(&target, b + 6, 8);
    CHECK(modkit::jump_size == 14);
    CHECK(b[0] == 0xff && b[1] == 0x25 && !b[2] && !b[3] && !b[4] && !b[5] && target == 0x1122334455667788ull);
#else
    // 32-bit: jmp rel32, which reaches every address (here one below the buffer, so the offset wraps)
    uint8_t b[5];
    modkit::put_jump(b, (const void *)0x10);
    uint32_t rel;
    memcpy(&rel, b + 1, 4);
    CHECK(modkit::jump_size == 5);
    CHECK(b[0] == 0xe9 && (uint32_t)(uintptr_t)(b + 5) + rel == 0x10);
#endif
}

static void alloc_near_is_within_a_rel32_jump() {
    uint8_t *page = code_page();
    uint8_t *stub = modkit::alloc_near(page);
    CHECK(stub && modkit::executable(stub));
#ifdef _WIN64
    int64_t d = stub - page;
    CHECK(d > 0 && d < 0x7fffffffLL);
#endif
    VirtualFree(stub, 0, MEM_RELEASE);
    VirtualFree(page, 0, MEM_RELEASE);
}

static int returns_two() { return 2; }

static void redirect_call_sends_the_call_to_the_handler() {
    // f: sub rsp, 0x28; call x; add rsp, 0x28; ret (32-bit: four nops; call x; four nops; ret)
    // x (at +0x20): mov eax, 1; ret
    uint8_t *f = code_page();
#ifdef _WIN64
    static const uint8_t body[] = {0x48, 0x83, 0xec, 0x28, 0xe8, 0, 0, 0, 0, 0x48, 0x83, 0xc4, 0x28, 0xc3};
#else
    static const uint8_t body[] = {0x90, 0x90, 0x90, 0x90, 0xe8, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90, 0xc3};
#endif
    static const uint8_t x[] = {0xb8, 0x01, 0x00, 0x00, 0x00, 0xc3};
    memcpy(f, body, sizeof body);
    memcpy(f + 0x20, x, sizeof x);
    int32_t rel = 0x20 - (4 + 5);
    memcpy(f + 5, &rel, 4);
    int (*fn)() = (int (*)())(void *)f;
    CHECK(fn() == 1);
    CHECK(modkit::redirect_call(f + 4, (const void *)returns_two));
    CHECK(fn() == 2 && f[4] == 0xe8);
    VirtualFree(f, 0, MEM_RELEASE);
}

static int (*g_orig5)();
static int plus_100() { return g_orig5() + 100; }

static void detour_of_5_bytes_runs_handler_and_original() {
    // mov [rsp+8], rbx; mov eax, 7; ret (32-bit: mov eax, 7; ret, so the moved instruction is the one that sets the
    // result, and a trampoline that skipped it would return something else)
    uint8_t *f = code_page();
#ifdef _WIN64
    static const uint8_t body[] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0xb8, 0x07, 0x00, 0x00, 0x00, 0xc3};
#else
    static const uint8_t body[] = {0xb8, 0x07, 0x00, 0x00, 0x00, 0xc3};
#endif
    memcpy(f, body, sizeof body);
    CHECK(modkit::detour(f, 5, (const void *)plus_100, (void **)&g_orig5));
    CHECK(f[0] == 0xe9);
    CHECK(((int (*)())(void *)f)() == 107 && g_orig5() == 7);
    VirtualFree(f, 0, MEM_RELEASE);
}

static intptr_t (*g_orig7)(intptr_t);
static intptr_t times_10(intptr_t x) { return g_orig7(x) * 10; }

static void detour_of_7_bytes_pads_with_int3() {
    // mov rax, rcx; add rax, 1; ret (32-bit, the argument on the stack: mov eax, [esp+4]; add eax, 1; ret)
    uint8_t *f = code_page();
#ifdef _WIN64
    static const uint8_t body[] = {0x48, 0x8b, 0xc1, 0x48, 0x83, 0xc0, 0x01, 0xc3};
#else
    static const uint8_t body[] = {0x8b, 0x44, 0x24, 0x04, 0x83, 0xc0, 0x01, 0xc3};
#endif
    memcpy(f, body, sizeof body);
    CHECK(modkit::detour(f, 7, (const void *)times_10, (void **)&g_orig7));
    CHECK(f[0] == 0xe9 && f[5] == 0xcc && f[6] == 0xcc && f[7] == 0xc3);
    CHECK(((intptr_t (*)(intptr_t))(void *)f)(4) == 50 && g_orig7(4) == 5);
    VirtualFree(f, 0, MEM_RELEASE);
}

static void detour_refuses_lengths_outside_5_to_32() {
    uint8_t *f = code_page();
    void *orig = nullptr;
    CHECK(!modkit::detour(f, 4, (const void *)returns_two, &orig) && !orig);
    CHECK(!modkit::detour(f, 33, (const void *)returns_two, &orig) && !orig);
    CHECK(f[0] == 0);
    VirtualFree(f, 0, MEM_RELEASE);
}

static const modkit::test::Case CASES[] = {
    CASE(put_jump_writes_an_absolute_jump),
    CASE(alloc_near_is_within_a_rel32_jump),
    CASE(redirect_call_sends_the_call_to_the_handler),
    CASE(detour_of_5_bytes_runs_handler_and_original),
    CASE(detour_of_7_bytes_pads_with_int3),
    CASE(detour_refuses_lengths_outside_5_to_32),
};

int main(int argc, char **argv) { return modkit::test::run(CASES, argc, argv); }
