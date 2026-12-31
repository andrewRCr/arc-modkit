// SPDX-License-Identifier: MIT

// window.h: a game's window that starts out black, not white
//
// a game often gives its window Windows' own window color as a background, which is white, and shows the window well
// before it draws its first frame. where the exe registers the window's class with RegisterClassExW, through its import
// table, that pointer can lead to a function that makes the background black and passes the call on. the table is plain
// data, so none of the game's code changes.
//
// it uses gdi32.dll, so a mod that calls it links that (-lgdi32).

#pragma once

#include <windows.h>
#include <stdint.h>

#include "patch.h"

namespace modkit::window {

namespace detail {
inline decltype(&RegisterClassExW) real;  ///< the call as the exe had it
inline void (*on_black)();                ///< what start_black was given to call
inline volatile LONG registered;          ///< the exe has registered a class since start_black
inline volatile LONG blackened;           ///< one of them was made black

/// stands in for RegisterClassExW
inline ATOM WINAPI register_class(const WNDCLASSEXW *c) {
    InterlockedExchange(&registered, 1);
    if (!c || c->hbrBackground != (HBRUSH)(COLOR_WINDOW + 1)) return real(c);
    WNDCLASSEXW black = *c;
    black.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    const ATOM atom = real(&black);
    if (atom && !InterlockedExchange(&blackened, 1) && on_black) on_black();
    return atom;
}

/// for EnumWindows: note in *found that this process has a window on screen
inline BOOL CALLBACK is_ours(HWND w, LPARAM found) {
    DWORD process = 0;
    GetWindowThreadProcessId(w, &process);
    if (process != GetCurrentProcessId() || !IsWindowVisible(w)) return TRUE;
    *(bool *)found = true;
    return FALSE;
}
}  // namespace detail

/// give the exe's windows a black background where it asks for the system's window color, usually white. any other
/// background is left as it is. it has to run before the game registers its window's class, so call it from the DLL's
/// entry point; calling it again changes nothing.
/// @param base the exe in memory
/// @param on_black called once, on the game's thread, when the first class was registered with the black background
/// @return false if the exe doesn't import RegisterClassExW by name, or its pointer couldn't be changed
inline bool start_black(void *base, void (*on_black)() = nullptr) {
    void **slot = import_slot(base, "user32.dll", "RegisterClassExW");
    if (!slot || !*slot) return false;
    if (*slot == (void *)detail::register_class) return true;
    detail::real = (decltype(detail::real))*slot;
    detail::on_black = on_black;
    const auto ours = (uintptr_t)detail::register_class;
    return write_code(slot, &ours, sizeof ours);
}

/// whether the game's window is on screen without its class having been seen: start_black ran too late. it can also be
/// too late with no sign yet, between the class being registered and the window showing.
inline bool too_late() {
    bool window = false;
    if (!detail::registered) EnumWindows(detail::is_ours, (LPARAM)&window);
    return window && !detail::registered;
}

}  // namespace modkit::window
