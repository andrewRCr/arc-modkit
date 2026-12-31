// SPDX-License-Identifier: MIT

// window_test.cpp: tests of window.h, on this program's own import of RegisterClassExW
//
//   window_test.exe [case ...]

#include "../src/window.h"
#include "../src/test.h"

static const HBRUSH WHITE = (HBRUSH)(COLOR_WINDOW + 1);

static HMODULE self() { return GetModuleHandleW(nullptr); }

static int g_told;
static void tell() { g_told++; }

// this program as it was before start_black, whatever ran before
static void start_over() {
    using namespace modkit::window;
    void **slot = modkit::import_slot(self(), "user32.dll", "RegisterClassExW");
    CHECK(slot != nullptr);
    if (slot && detail::real) modkit::write_code(slot, &detail::real, sizeof detail::real);
    detail::real = nullptr;
    detail::on_black = nullptr;
    detail::registered = 0;
    detail::blackened = 0;
    g_told = 0;
}

// register a class with a background as a game does, and read back the one it got
static HBRUSH background_of(const wchar_t *name, HBRUSH given) {
    WNDCLASSEXW c = {};
    c.cbSize = sizeof c;
    c.lpfnWndProc = DefWindowProcW;
    c.hInstance = self();
    c.hbrBackground = given;
    c.lpszClassName = name;
    CHECK(RegisterClassExW(&c) != 0);
    CHECK(c.hbrBackground == given);  // the caller's own struct is left alone
    WNDCLASSEXW got = {};
    got.cbSize = sizeof got;
    CHECK(GetClassInfoExW(c.hInstance, name, &got));
    UnregisterClassW(name, c.hInstance);
    return got.hbrBackground;
}

static void a_white_window_becomes_black() {
    start_over();
    CHECK(background_of(L"before", WHITE) == WHITE);
    CHECK(modkit::window::start_black(self()));
    CHECK(background_of(L"after", WHITE) == (HBRUSH)GetStockObject(BLACK_BRUSH));
}

static void another_background_is_left_alone() {
    start_over();
    CHECK(modkit::window::start_black(self(), tell));
    HBRUSH gray = (HBRUSH)GetStockObject(GRAY_BRUSH);
    CHECK(background_of(L"gray", gray) == gray);
    CHECK(background_of(L"none", nullptr) == nullptr);
    CHECK(!g_told);
}

static void the_first_black_class_is_told_once() {
    start_over();
    CHECK(modkit::window::start_black(self(), tell));
    background_of(L"other", nullptr);
    CHECK(!g_told);
    background_of(L"first", WHITE);
    CHECK(g_told == 1);
    background_of(L"second", WHITE);
    CHECK(g_told == 1);
}

static void a_class_that_isnt_registered_isnt_told() {
    start_over();
    CHECK(modkit::window::start_black(self(), tell));
    WNDCLASSEXW c = {};  // no size, so Windows refuses it
    c.hbrBackground = WHITE;
    CHECK(!RegisterClassExW(&c));
    CHECK(!g_told);
}

static void starting_twice_changes_nothing() {
    start_over();
    CHECK(modkit::window::start_black(self(), tell) && modkit::window::start_black(self()));
    CHECK(background_of(L"twice", WHITE) == (HBRUSH)GetStockObject(BLACK_BRUSH));
    CHECK(g_told == 1);
}

static void a_module_without_the_import_is_left_alone() {
    CHECK(!modkit::window::start_black(GetModuleHandleW(L"kernel32.dll")));
}

static void a_window_already_up_is_too_late() {
    start_over();
    CHECK(!modkit::window::too_late());
    HWND w = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP | WS_VISIBLE, 0, 0, 1, 1,
                             nullptr, nullptr, self(), nullptr);
    if (!w) return modkit::test::skip("no window can be made here");
    CHECK(modkit::window::start_black(self()));
    CHECK(modkit::window::too_late());
    background_of(L"seen", WHITE);  // a class seen after all
    CHECK(!modkit::window::too_late());
    DestroyWindow(w);
}

static const modkit::test::Case CASES[] = {
    CASE(a_white_window_becomes_black),
    CASE(another_background_is_left_alone),
    CASE(the_first_black_class_is_told_once),
    CASE(a_class_that_isnt_registered_isnt_told),
    CASE(starting_twice_changes_nothing),
    CASE(a_module_without_the_import_is_left_alone),
    CASE(a_window_already_up_is_too_late),
};

int main(int argc, char **argv) { return modkit::test::run(CASES, argc, argv); }
