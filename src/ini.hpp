// SPDX-License-Identifier: MIT

// ini.hpp: settings files: a mod's .ini beside its DLL, read with the Windows profile functions.
#pragma once

#include <windows.h>
#include <stddef.h>
#include <wchar.h>

namespace modkit::ini {

/// The folder a module was loaded from, with its trailing separator.
/// @param size out's size in wide characters
/// @return false (and out empty) if it can't be found or doesn't fit.
inline bool module_dir(HMODULE module, wchar_t *out, size_t size) {
    if (!size) return false;
    out[0] = 0;
    DWORD n = GetModuleFileNameW(module, out, (DWORD)size);
    if (!n || n >= size) {
        out[0] = 0;
        return false;
    }
    while (n && out[n - 1] != L'\\' && out[n - 1] != L'/') n--;
    out[n] = 0;
    return n > 0;
}

/// A number, or def if the key is missing or doesn't start with one.
inline float get_float(const wchar_t *path, const wchar_t *section, const wchar_t *key, float def) {
    wchar_t buf[64], *end;
    GetPrivateProfileStringW(section, key, L"", buf, 64, path);
    float v = wcstof(buf, &end);
    return end == buf ? def : v;
}

/// A whole number, or def if the key is missing.
inline int get_int(const wchar_t *path, const wchar_t *section, const wchar_t *key, int def) {
    return (int)GetPrivateProfileIntW(section, key, def, path);
}

/// One of count names (any case), or the index itself written as a number.
/// @return the name's index, or def for anything else.
inline int get_choice(const wchar_t *path, const wchar_t *section, const wchar_t *key, const wchar_t *const *names,
                      int count, int def) {
    wchar_t v[64];
    GetPrivateProfileStringW(section, key, L"", v, 64, path);
    for (int i = 0; i < count; i++) {
        wchar_t num[12];
        _snwprintf(num, 12, L"%d", i);
        if (!_wcsicmp(v, names[i]) || !wcscmp(v, num)) return i;
    }
    return def;
}

}  // namespace modkit::ini
