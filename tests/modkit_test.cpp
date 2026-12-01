// SPDX-License-Identifier: MIT

// modkit_test.cpp: modkit's tests, one function per case.
//
//   modkit_test.exe [case ...]
//
// Runs every case, or only the ones named. Prints each case's result and a count; exit status 0 if all pass.
#include "../src/modkit.hpp"

#include <stdio.h>
#include <string.h>

static int g_checks, g_failed;
static const char *g_case;
static bool g_case_failed;

static void check(bool ok, const char *what, int line) {
    g_checks++;
    if (ok) return;
    g_failed++;
    g_case_failed = true;
    printf("FAIL  %s: %s (line %d)\n", g_case, what, line);
}
#define CHECK(cond) check((cond), #cond, __LINE__)

// ---- Memory reads ------------------------------------------------------------------------------------------------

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

// ---- Hooking -----------------------------------------------------------------------------------------------------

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
    // 32-bit: jmp rel32, which reaches every address (here one below the buffer, so the offset wraps).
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
    // f: sub rsp, 0x28; call x; add rsp, 0x28; ret (32-bit: four nops; call x; four nops; ret).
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

// ---- Code and version checks -------------------------------------------------------------------------------------

static void pe_timestamp_reads_the_header() {
    const uint8_t *base = (const uint8_t *)GetModuleHandleW(nullptr);
    uint32_t pe, ts;
    memcpy(&pe, base + 0x3c, 4);
    memcpy(&ts, base + pe + 8, 4);
    CHECK(modkit::pe_timestamp(base) == ts);
    CHECK(modkit::pe_timestamp((const uint8_t *)0x10) == 0);
}

// A made-up image: at 0x100 the bytes 48 8b cf and a call to 0x800; at 0x200 a jump to 0x180.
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

// ---- Patch sets --------------------------------------------------------------------------------------------------

// An "image" of two 64 KB blocks side by side: the first committed and writable, the second a read-only view of a
// section, whose pages can't be made writable, so a write there fails as it would on a protected page. Its bytes are
// all zero. Released by free_split_image.
static uint8_t *split_image(HANDLE *section) {
    *section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READONLY, 0, 0x10000, nullptr);
    if (!*section) return nullptr;
    for (int tries = 0; tries < 16; tries++) {
        uint8_t *at = (uint8_t *)VirtualAlloc(nullptr, 0x20000, MEM_RESERVE, PAGE_NOACCESS);
        if (!at) break;
        VirtualFree(at, 0, MEM_RELEASE);
        uint8_t *a = (uint8_t *)VirtualAlloc(at, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (!a) continue;
        if (MapViewOfFileEx(*section, FILE_MAP_READ, 0, 0, 0x10000, at + 0x10000)) return a;
        VirtualFree(a, 0, MEM_RELEASE);
    }
    CloseHandle(*section);
    return nullptr;
}

static void free_split_image(uint8_t *img, HANDLE section) {
    UnmapViewOfFile(img + 0x10000);
    VirtualFree(img, 0, MEM_RELEASE);
    CloseHandle(section);
}

static const uint8_t kOld[] = {0x75, 0x08}, kNew[] = {0x66, 0x90}, kZero[] = {0, 0}, kOne[] = {1, 1};

static void apply_patches_writes_every_patch_in_order() {
    uint8_t *img = code_page();
    memcpy(img + 0x10, kOld, 2);
    memcpy(img + 0x20, kOld, 2);
    const modkit::Patch list[] = {{0x10, 2, kOld, kNew, "a"}, {0x20, 2, kOld, kNew, "b"}};
    const modkit::PatchResult r = modkit::apply_patches(img, list);
    CHECK(r.written == 2 && !r.mismatch && !r.failed);
    CHECK(!memcmp(img + 0x10, kNew, 2) && !memcmp(img + 0x20, kNew, 2));
    VirtualFree(img, 0, MEM_RELEASE);
}

static void apply_patches_writes_nothing_when_a_byte_differs() {
    uint8_t *img = code_page();
    memcpy(img + 0x10, kOld, 2);
    img[0x20] = 0x75;
    img[0x21] = 0x09;  // one byte off
    const modkit::Patch list[] = {{0x10, 2, kOld, kNew, "a"}, {0x20, 2, kOld, kNew, "b"}};
    const modkit::PatchResult r = modkit::apply_patches(img, list);
    CHECK(r.written == 0 && r.mismatch == &list[1] && !r.failed);
    CHECK(!memcmp(img + 0x10, kOld, 2));
    VirtualFree(img, 0, MEM_RELEASE);
}

static void apply_patches_puts_back_what_it_wrote_when_a_write_fails() {
    HANDLE section;
    uint8_t *img = split_image(&section);
    CHECK(img != nullptr);
    if (!img) return;
    memcpy(img + 0x10, kOld, 2);
    memcpy(img + 0x20, kOld, 2);
    const modkit::Patch list[] = {
        {0x10, 2, kOld, kNew, "a"}, {0x20, 2, kOld, kNew, "b"}, {0x10010, 2, kZero, kOne, "read-only"}};
    const modkit::PatchResult r = modkit::apply_patches(img, list);
    CHECK(r.written == 0 && !r.mismatch && r.failed == &list[2] && r.error != 0);
    CHECK(r.before == 2 && r.undone == 2);
    CHECK(!memcmp(img + 0x10, kOld, 2) && !memcmp(img + 0x20, kOld, 2) && !memcmp(img + 0x10010, kZero, 2));
    free_split_image(img, section);
}

static void write_code_keeps_the_page_protection() {
    uint8_t *img = code_page();
    DWORD old;
    VirtualProtect(img, 0x1000, PAGE_EXECUTE_READ, &old);
    CHECK(modkit::write_code(img + 8, kNew, 2) && !memcmp(img + 8, kNew, 2));
    MEMORY_BASIC_INFORMATION mbi;
    CHECK(VirtualQuery(img, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READ);
    VirtualFree(img, 0, MEM_RELEASE);
}

static void write_code_writes_an_aligned_pointer_whole() {
    uint8_t *img = code_page();
    const uintptr_t v = (uintptr_t)0x1122334455667788ull;
    CHECK(modkit::write_code(img + sizeof(uintptr_t), &v, sizeof v));
    uintptr_t got;
    memcpy(&got, img + sizeof(uintptr_t), sizeof got);
    CHECK(got == v);
    VirtualFree(img, 0, MEM_RELEASE);
}

static void write_code_fails_on_a_page_that_cant_be_made_writable() {
    HANDLE section;
    uint8_t *img = split_image(&section);
    CHECK(img != nullptr);
    if (!img) return;
    CHECK(!modkit::write_code(img + 0x10000, kOne, 2) && img[0x10000] == 0);
    free_split_image(img, section);
}

// ---- Pointer slots -----------------------------------------------------------------------------------------------

static void swap_slot_points_the_slot_elsewhere() {
    uint8_t *img = code_page();
    uintptr_t *slot = (uintptr_t *)img + 2;
    *slot = (uintptr_t)kOld;
    DWORD old;
    VirtualProtect(img, 0x1000, PAGE_READONLY, &old);
    CHECK(modkit::swap_slot(slot, kNew, kOld) && *slot == (uintptr_t)kNew);
    MEMORY_BASIC_INFORMATION mbi;
    CHECK(VirtualQuery(img, &mbi, sizeof mbi) && mbi.Protect == PAGE_READONLY);
    VirtualFree(img, 0, MEM_RELEASE);
}

static void swap_slot_leaves_a_slot_holding_another_pointer() {
    uint8_t *img = code_page();
    uintptr_t *slot = (uintptr_t *)img + 2;
    *slot = (uintptr_t)kZero;  // another mod's hook
    DWORD old;
    VirtualProtect(img, 0x1000, PAGE_READONLY, &old);
    CHECK(!modkit::swap_slot(slot, kNew, kOld) && *slot == (uintptr_t)kZero);
    MEMORY_BASIC_INFORMATION mbi;
    CHECK(VirtualQuery(img, &mbi, sizeof mbi) && mbi.Protect == PAGE_READONLY);
    VirtualFree(img, 0, MEM_RELEASE);
}

static void swap_slot_leaves_a_slot_it_cant_use() {
    uint8_t *img = code_page();
    memset(img, 0, 0x1000);
    CHECK(!modkit::swap_slot(img + 1, kNew, nullptr) && img[1] == 0);  // not aligned
    DWORD old;
    VirtualProtect(img, 0x1000, PAGE_NOACCESS, &old);
    CHECK(!modkit::swap_slot(img, kNew, nullptr));  // not readable
    VirtualFree(img, 0, MEM_RELEASE);
    HANDLE section;
    img = split_image(&section);
    CHECK(img != nullptr);
    if (!img) return;
    CHECK(!modkit::swap_slot(img + 0x10000, kNew, nullptr) && *(uintptr_t *)(img + 0x10000) == 0);  // read-only view
    free_split_image(img, section);
}

// ---- Settings files ----------------------------------------------------------------------------------------------

static void temp_ini(wchar_t *path, const wchar_t *text) {
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    _snwprintf(path, MAX_PATH, L"%lsmodkit_test.ini", dir);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    char buf[512];
    int n = snprintf(buf, sizeof buf, "%ls", text);
    DWORD w;
    WriteFile(f, buf, (DWORD)n, &w, nullptr);
    CloseHandle(f);
}

static void module_dir_ends_with_a_separator() {
    wchar_t dir[MAX_PATH];
    CHECK(modkit::ini::module_dir(nullptr, dir, MAX_PATH));
    size_t n = wcslen(dir);
    CHECK(n > 0 && (dir[n - 1] == L'\\' || dir[n - 1] == L'/'));
    wchar_t tiny[4];
    CHECK(!modkit::ini::module_dir(nullptr, tiny, 4) && !tiny[0]);
}

static void beside_module_swaps_the_extension() {
    wchar_t exe[MAX_PATH], ini[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    CHECK(modkit::ini::beside_module(nullptr, L".ini", ini, MAX_PATH));
    const size_t n = wcslen(exe);  // ...\modkit_test.exe -> ...\modkit_test.ini
    CHECK(wcslen(ini) == n && !wcsncmp(ini, exe, n - 4) && !wcscmp(ini + n - 4, L".ini"));
    CHECK(modkit::ini::beside_module(nullptr, L".settings", ini, MAX_PATH) && !wcscmp(ini + n - 4, L".settings"));
    wchar_t tiny[8];
    CHECK(!modkit::ini::beside_module(nullptr, L".ini", tiny, 8) && !tiny[0]);
}

static void get_float_reads_a_number_or_the_default() {
    wchar_t path[MAX_PATH];
    temp_ini(path, L"[a]\r\nx=12.5\r\ny=abc\r\nz=-3\r\n");
    CHECK(modkit::ini::get_float(path, L"a", L"x", 1) == 12.5f);
    CHECK(modkit::ini::get_float(path, L"a", L"y", 1) == 1.0f);
    CHECK(modkit::ini::get_float(path, L"a", L"z", 1) == -3.0f);
    CHECK(modkit::ini::get_float(path, L"a", L"missing", 4) == 4.0f);
    DeleteFileW(path);
}

static void get_int_reads_a_number_or_the_default() {
    wchar_t path[MAX_PATH];
    temp_ini(path, L"[a]\r\nn=2\r\n");
    CHECK(modkit::ini::get_int(path, L"a", L"n", 1) == 2);
    CHECK(modkit::ini::get_int(path, L"a", L"missing", 5) == 5);
    DeleteFileW(path);
}

static void get_choice_takes_a_name_or_its_number() {
    static const wchar_t *const names[] = {L"off", L"casual_survival", L"all"};
    static const struct {
        const wchar_t *text;
        int want;
    } cases[] = {{L"off", 0},   {L"OFF", 0}, {L"0", 0},  {L"casual_survival", 1}, {L"1", 1},         {L"all", 2},
                 {L"All", 2},   {L"2", 2},   {L"", 1},   {L"3", 1},               {L"everything", 1}, {L"-1", 1}};
    for (const auto &c : cases) {
        wchar_t path[MAX_PATH], text[64];
        _snwprintf(text, 64, L"[s]\r\nv=%ls\r\n", c.text);
        temp_ini(path, text);
        int got = modkit::ini::get_choice(path, L"s", L"v", names, 3, 1);
        char what[96];
        snprintf(what, sizeof what, "v=%ls reads as %d (want %d)", c.text, got, c.want);
        check(got == c.want, what, __LINE__);
        DeleteFileW(path);
    }
    wchar_t path[MAX_PATH];
    temp_ini(path, L"[s]\r\n");
    CHECK(modkit::ini::get_choice(path, L"s", L"v", names, 3, 1) == 1);
    DeleteFileW(path);
}

// ---- The log -----------------------------------------------------------------------------------------------------

struct Capture {
    char text[1 << 17];
    size_t n;
    int lines;
};
static Capture g_cap;
static void capture(void *ctx, const char *text, size_t n) {
    Capture *c = (Capture *)ctx;
    if (c->n + n < sizeof c->text) memcpy(c->text + c->n, text, n), c->n += n, c->text[c->n] = 0;
    c->lines++;
}
static modkit::log::Options captured(int level) {
    memset(&g_cap, 0, sizeof g_cap);
    modkit::log::Options o;
    o.level = level;
    o.output = {capture, &g_cap};
    return o;
}

// The n-th line (from 0) of the capture, without its newline.
static const char *cap_line(int n, char *out, size_t size) {
    const char *p = g_cap.text;
    for (int i = 0; i < n && p; i++) p = strchr(p, '\n'), p = p ? p + 1 : nullptr;
    out[0] = 0;
    if (!p) return out;
    const char *e = strchr(p, '\n');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    if (len >= size) len = size - 1;
    memcpy(out, p, len);
    out[len] = 0;
    return out;
}

static void log_writes_lines_up_to_its_level() {
    modkit::log::open(captured(1));
    modkit::log::line(1, "one %d", 1);
    modkit::log::line(2, "two");
    modkit::log::line(0, "zero");
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 1);
    cap_line(0, l, sizeof l);
    CHECK(strlen(l) == 15 && !strcmp(l + 10, "one 1"));  // "%9llu " then the text
    unsigned long long ms = 99;
    CHECK(sscanf(l, "%llu", &ms) == 1 && ms < 1000);
}

static void log_try_line_never_waits_for_the_lock() {
    modkit::log::open(captured(1));
    AcquireSRWLockExclusive(&modkit::log::detail::lock);  // as if this thread were inside line()
    CHECK(!modkit::log::try_line(1, "while held"));
    ReleaseSRWLockExclusive(&modkit::log::detail::lock);
    CHECK(modkit::log::try_line(1, "once free %d", 2));
    CHECK(!modkit::log::try_line(2, "above the level"));
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 1 && !strcmp(cap_line(0, l, sizeof l) + 10, "once free 2"));
}

static void log_try_line_queues_when_queued() {
    modkit::log::Options o = captured(1);
    o.queued = true;
    modkit::log::open(o);
    CHECK(modkit::log::try_line(1, "queued"));
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 1 && !strcmp(cap_line(0, l, sizeof l) + 10, "queued"));
}

static void log_level_and_on_follow_the_open_log() {
    modkit::log::open(captured(2));
    CHECK(modkit::log::level() == 2 && modkit::log::on(1) && modkit::log::on(2) && !modkit::log::on(3));
    CHECK(!modkit::log::on(0));
    modkit::log::close();
    CHECK(modkit::log::level() == 0 && !modkit::log::on(1));
    modkit::log::line(1, "after close");
    CHECK(g_cap.lines == 0);
}

static void log_clock_adds_the_time_of_day() {
    modkit::log::Options o = captured(1);
    o.clock = true;
    modkit::log::open(o);
    modkit::log::line(1, "tick");
    modkit::log::close();
    char l[128];
    cap_line(0, l, sizeof l);
    unsigned h = 99, m = 99, s = 99, ms = 9999;
    CHECK(sscanf(l + 10, "%2u:%2u:%2u.%3u", &h, &m, &s, &ms) == 4 && h < 24 && m < 60 && s < 61 && ms < 1000);
    CHECK(!strcmp(l + 23, "tick"));
}

static void log_limit_ends_with_one_log_full_line() {
    modkit::log::Options o = captured(1);
    o.max_lines = 3;
    modkit::log::open(o);
    for (int i = 0; i < 5; i++) modkit::log::line(1, "line %d", i);
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 4);
    CHECK(!strcmp(cap_line(2, l, sizeof l) + 10, "line 2"));
    CHECK(!strcmp(cap_line(3, l, sizeof l), "(log full)"));
}

static void log_cuts_a_long_line_to_one_line() {
    static char big[3000];
    memset(big, 'x', sizeof big - 1);
    modkit::log::open(captured(1));
    modkit::log::line(1, "%s", big);
    modkit::log::close();
    CHECK(g_cap.lines == 1 && g_cap.n == 1023 && g_cap.text[1022] == '\n');
}

static void log_file_is_rewritten_at_open() {
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    _snwprintf(path, MAX_PATH, L"%lsmodkit_test.log", dir);
    modkit::log::Options o;
    o.path = path;
    CHECK(modkit::log::open(o));
    modkit::log::line(1, "first run");
    modkit::log::close();
    CHECK(modkit::log::open(o));
    modkit::log::line(1, "second run");
    modkit::log::close();
    char buf[256] = {0};
    DWORD got = 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) ReadFile(f, buf, sizeof buf - 1, &got, nullptr), CloseHandle(f);
    CHECK(strstr(buf, "second run\n") && !strstr(buf, "first run"));
    DeleteFileW(path);
}

static void log_without_its_file_still_feeds_the_output() {
    modkit::log::Options o = captured(1);
    o.path = L"Z:\\modkit-no-such-folder\\x\\y.log";
    CHECK(!modkit::log::open(o));
    modkit::log::line(1, "still here");
    modkit::log::close();
    CHECK(g_cap.lines == 1 && strstr(g_cap.text, "still here\n"));
}

static void log_queued_lines_arrive_in_order() {
    modkit::log::Options o = captured(1);
    o.queued = true;
    o.flush_ms = 1;
    modkit::log::open(o);
    for (int i = 0; i < 300; i++) modkit::log::line(1, "q %d", i);
    modkit::log::close();
    char l[128], want[32];
    CHECK(g_cap.lines == 300);
    bool in_order = true;
    for (int i = 0; i < 300; i++) {
        snprintf(want, sizeof want, "q %d", i);
        in_order = in_order && !strcmp(cap_line(i, l, sizeof l) + 10, want);
    }
    CHECK(in_order);
}

static DWORD WINAPI log_from_thread(LPVOID arg) {
    for (int i = 0; i < 500; i++) modkit::log::line(1, "t%d %d", (int)(intptr_t)arg, i);
    return 0;
}

static void log_queued_from_four_threads_loses_nothing() {
    modkit::log::Options o = captured(1);
    o.queued = true;
    o.flush_ms = 1;
    modkit::log::open(o);
    HANDLE t[4];
    for (int i = 0; i < 4; i++) t[i] = CreateThread(nullptr, 0, log_from_thread, (LPVOID)(intptr_t)i, 0, nullptr);
    WaitForMultipleObjects(4, t, TRUE, 10000);
    for (HANDLE h : t) CloseHandle(h);
    modkit::log::close();
    CHECK(g_cap.lines == 2000 && !strstr(g_cap.text, "dropped"));
    int last[4] = {-1, -1, -1, -1};
    bool each_in_order = true;
    char l[128];
    for (int i = 0; i < g_cap.lines; i++) {
        int who = -1, n = -1;
        if (sscanf(cap_line(i, l, sizeof l) + 10, "t%d %d", &who, &n) == 2 && who >= 0 && who < 4) {
            each_in_order = each_in_order && n == last[who] + 1;
            last[who] = n;
        }
    }
    CHECK(each_in_order && last[0] == 499 && last[3] == 499);
}

static void log_full_queue_drops_lines_and_says_how_many() {
    modkit::log::Options o = captured(1);
    o.queued = true;
    o.queue_lines = 4;
    o.flush_ms = 2000;
    modkit::log::open(o);
    Sleep(100);  // the writer has looked once and is waiting
    for (int i = 0; i < 10; i++) modkit::log::line(1, "d %d", i);
    modkit::log::close();
    char l[128];
    CHECK(g_cap.lines == 5);
    CHECK(!strcmp(cap_line(3, l, sizeof l) + 10, "d 3"));
    CHECK(!strcmp(cap_line(4, l, sizeof l), "(6 lines dropped: the log's queue was full)"));
}

static void log_queued_cuts_a_long_line_to_one_line() {
    static char big[800];
    memset(big, 'y', sizeof big - 1);
    modkit::log::Options o = captured(1);
    o.queued = true;
    modkit::log::open(o);
    modkit::log::line(1, "%s", big);
    modkit::log::close();
    CHECK(g_cap.lines == 1 && g_cap.n == 504 && g_cap.text[503] == '\n');
}

// ---- Runner ------------------------------------------------------------------------------------------------------

struct Case {
    const char *name;
    void (*fn)();
};
#define CASE(f) {#f, f}
static const Case CASES[] = {
    CASE(read_copies_readable_memory),
    CASE(read_fails_below_0x10000_and_zeroes_out),
    CASE(read_fails_on_reserved_memory),
    CASE(read_text_stops_at_nul_and_masks_unprintable),
    CASE(read_text_cuts_long_strings),
    CASE(read_text_unreadable_reads_as_question_mark),
    CASE(executable_tells_code_from_data),
    CASE(put_jump_writes_an_absolute_jump),
    CASE(alloc_near_is_within_a_rel32_jump),
    CASE(redirect_call_sends_the_call_to_the_handler),
    CASE(detour_of_5_bytes_runs_handler_and_original),
    CASE(detour_of_7_bytes_pads_with_int3),
    CASE(detour_refuses_lengths_outside_5_to_32),
    CASE(pe_timestamp_reads_the_header),
    CASE(bytes_at_matches_only_the_same_bytes),
    CASE(rel32_target_reads_calls_and_jumps),
    CASE(call_matches_checks_the_bytes_and_the_target),
    CASE(apply_patches_writes_every_patch_in_order),
    CASE(apply_patches_writes_nothing_when_a_byte_differs),
    CASE(apply_patches_puts_back_what_it_wrote_when_a_write_fails),
    CASE(write_code_keeps_the_page_protection),
    CASE(write_code_writes_an_aligned_pointer_whole),
    CASE(write_code_fails_on_a_page_that_cant_be_made_writable),
    CASE(swap_slot_points_the_slot_elsewhere),
    CASE(swap_slot_leaves_a_slot_holding_another_pointer),
    CASE(swap_slot_leaves_a_slot_it_cant_use),
    CASE(module_dir_ends_with_a_separator),
    CASE(beside_module_swaps_the_extension),
    CASE(get_float_reads_a_number_or_the_default),
    CASE(get_int_reads_a_number_or_the_default),
    CASE(get_choice_takes_a_name_or_its_number),
    CASE(log_writes_lines_up_to_its_level),
    CASE(log_try_line_never_waits_for_the_lock),
    CASE(log_try_line_queues_when_queued),
    CASE(log_level_and_on_follow_the_open_log),
    CASE(log_clock_adds_the_time_of_day),
    CASE(log_limit_ends_with_one_log_full_line),
    CASE(log_cuts_a_long_line_to_one_line),
    CASE(log_file_is_rewritten_at_open),
    CASE(log_without_its_file_still_feeds_the_output),
    CASE(log_queued_lines_arrive_in_order),
    CASE(log_queued_from_four_threads_loses_nothing),
    CASE(log_full_queue_drops_lines_and_says_how_many),
    CASE(log_queued_cuts_a_long_line_to_one_line),
};

int main(int argc, char **argv) {
    int run = 0, cases_failed = 0;
    for (const Case &c : CASES) {
        bool wanted = argc < 2;
        for (int i = 1; i < argc; i++) wanted = wanted || !strcmp(argv[i], c.name);
        if (!wanted) continue;
        g_case = c.name;
        g_case_failed = false;
        c.fn();
        run++;
        cases_failed += g_case_failed;
        printf("%s  %s\n", g_case_failed ? "FAIL" : "ok  ", c.name);
    }
    if (!run) {
        printf("no case named that\n");
        return 2;
    }
    printf("%d of %d cases passed (%d of %d checks)\n", run - cases_failed, run, g_checks - g_failed, g_checks);
    return cases_failed ? 1 : 0;
}
