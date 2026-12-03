// SPDX-License-Identifier: MIT

// ini_test.cpp: tests of ini.h, settings files beside the module
//
//   ini_test.exe [case ...]

#include "../src/ini.h"
#include "../src/test.h"

#include <stdio.h>
#include <string.h>

// ---- settings files ----------------------------------------------------------------------------------------------

static void temp_ini(wchar_t *path, const wchar_t *text) {
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    _snwprintf(path, MAX_PATH, L"%lsini_test.ini", dir);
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
    const size_t n = wcslen(exe);  // ...\ini_test.exe -> ...\ini_test.ini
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
        modkit::test::check(got == c.want, what, __LINE__);
        DeleteFileW(path);
    }
    wchar_t path[MAX_PATH];
    temp_ini(path, L"[s]\r\n");
    CHECK(modkit::ini::get_choice(path, L"s", L"v", names, 3, 1) == 1);
    DeleteFileW(path);
}

static const modkit::test::Case CASES[] = {
    CASE(module_dir_ends_with_a_separator),
    CASE(beside_module_swaps_the_extension),
    CASE(get_float_reads_a_number_or_the_default),
    CASE(get_int_reads_a_number_or_the_default),
    CASE(get_choice_takes_a_name_or_its_number),
};

int main(int argc, char **argv) { return modkit::test::run(CASES, argc, argv); }
