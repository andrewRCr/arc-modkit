// SPDX-License-Identifier: MIT

// patch_test.cpp: tests of patch.h: patch sets, code writes, pointer slots and imports
//
//   patch_test.exe [case ...]

#include "../src/patch.h"
#include "../src/test.h"
#include "fakes.h"

#include <stdio.h>
#include <string.h>

// ---- patch sets --------------------------------------------------------------------------------------------------

static uint8_t *code_page() {
    return (uint8_t *)VirtualAlloc(nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
}

// an "image" of two 64 KB blocks side by side: the first committed and writable, the second a read-only view of a
// section, whose pages can't be made writable, so a write there fails as it would on a protected page. its bytes are
// all zero. released by free_split_image.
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

// ---- pointer slots -----------------------------------------------------------------------------------------------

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

// ---- imports -----------------------------------------------------------------------------------------------------

static void import_slot_finds_what_this_program_calls_through() {
    void **slot = modkit::import_slot(GetModuleHandleW(nullptr), "kernel32.DLL", "VirtualProtect");
    CHECK(slot != nullptr);
    if (!slot) return;
    CHECK(*slot == (void *)VirtualProtect);
    CHECK(*slot == (void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "VirtualProtect"));
}

static void import_slot_finds_a_call_imported_by_number() {
    MadeUpExe m("WS2_32.dll", {{"socket", 23}, {"connect", 4}, {"getaddrinfo", 0}});
    CHECK(modkit::import_slot(m.base, "ws2_32.dll", "connect", 4) == m.slots + 1);
    CHECK(modkit::import_slot(m.base, "ws2_32.dll", "getaddrinfo") == m.slots + 2);
    CHECK(!modkit::import_slot(m.base, "ws2_32.dll", "connect"));     // the exe doesn't say its name
    CHECK(!modkit::import_slot(m.base, "ws2_32.dll", "connect", 5));  // another number
}

static void import_slot_finds_nothing_that_isnt_imported() {
    void *self = GetModuleHandleW(nullptr);
    CHECK(!modkit::import_slot(self, "kernel32.dll", "virtualprotect"));      // another case
    CHECK(!modkit::import_slot(self, "user32.dll", "VirtualProtect"));        // another DLL
    CHECK(!modkit::import_slot(self, "kernel32.dll", "NoSuchFunctionHere"));
    CHECK(!modkit::import_slot(self, "nosuch.dll", "VirtualProtect"));
}

static const modkit::test::Case CASES[] = {
    CASE(apply_patches_writes_every_patch_in_order),
    CASE(apply_patches_writes_nothing_when_a_byte_differs),
    CASE(apply_patches_puts_back_what_it_wrote_when_a_write_fails),
    CASE(write_code_keeps_the_page_protection),
    CASE(write_code_writes_an_aligned_pointer_whole),
    CASE(write_code_fails_on_a_page_that_cant_be_made_writable),
    CASE(swap_slot_points_the_slot_elsewhere),
    CASE(swap_slot_leaves_a_slot_holding_another_pointer),
    CASE(swap_slot_leaves_a_slot_it_cant_use),
    CASE(import_slot_finds_what_this_program_calls_through),
    CASE(import_slot_finds_a_call_imported_by_number),
    CASE(import_slot_finds_nothing_that_isnt_imported),
};

int main(int argc, char **argv) { return modkit::test::run(CASES, argc, argv); }
