// SPDX-License-Identifier: MIT

// fakes.h: a made-up exe with an import table, for the tests of what reads or changes one

#pragma once

#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <initializer_list>

// the smallest image with an import table: calls from one DLL, by number where there is one
struct MadeUpExe {
    struct Call { const char *name; uint16_t ordinal; };
    uint8_t *base = (uint8_t *)VirtualAlloc(nullptr, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    void **slots = (void **)(base + 0x800);

    MadeUpExe(const char *dll, std::initializer_list<Call> calls) {
        auto *dos = (IMAGE_DOS_HEADER *)base;
        dos->e_lfanew = 0x80;
        auto *nt = (IMAGE_NT_HEADERS *)(base + 0x80);
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = 0x400;
        auto *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + 0x400);
        d->OriginalFirstThunk = 0x600, d->Name = 0x500, d->FirstThunk = 0x800;
        strcpy((char *)base + 0x500, dll);
        auto *t = (IMAGE_THUNK_DATA *)(base + 0x600);
        uint32_t at = 0x1000;
        int i = 0;
        for (const Call &c : calls) {
            if (c.ordinal) {
                t[i].u1.Ordinal = IMAGE_ORDINAL_FLAG | c.ordinal;
            } else {
                t[i].u1.AddressOfData = at;
                strcpy((char *)((IMAGE_IMPORT_BY_NAME *)(base + at))->Name, c.name);
                at += 0x40;
            }
            slots[i++] = (void *)(uintptr_t)(0x1000 + i);  // anything: it isn't called
        }
        DWORD old;
        VirtualProtect(base, 0x2000, PAGE_READONLY, &old);  // as an exe's table is once it is loaded
    }
    ~MadeUpExe() { VirtualFree(base, 0, MEM_RELEASE); }
};
