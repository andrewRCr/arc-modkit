# arc-modkit

The shared code that my DLL mods for Windows games are built on: a log, memory reads, hooking, checks that the game is
the build a mod was made for, finding code by its bytes, a window that starts out black, a game kept off the network,
settings files, and the harness their tests run on. It is part of the same work as the mods that carry it, and lives at
https://github.com/andrewRCr/arc-modkit.

C++20, header-only, no outside libraries, for 64-bit (x86-64) and 32-bit (x86) games; built with llvm-mingw's clang.
MIT licensed (`LICENSE`). Its C++ namespace is `modkit`.

Its version is `MODKIT_VERSION`, in `version.h`. Before 1.0, any version may change what a header offers: a mod keeps
the copy it was built and tested with until it chooses to take a newer one.

| Header | What it gives |
| --- | --- |
| `log.h` | `modkit::log::open(options)` once, then `modkit::log::line(level, format, ...)` from any thread. Each line starts with the milliseconds since the log opened, and optionally the time of day. Options: the file (rewritten at open), the level, a line limit ending in one `(log full)` line, a queue emptied by a writer thread for hooks on busy paths (a full queue drops lines and the writer reports how many), and one more output for each line (an in-game console, a test's capture). `on(level)` says whether a line would be written. `try_line` never waits, for an exception handler. |
| `mem.h` | `modkit::read(addr, out, n)`: copy memory that may not be there without faulting; `read_text`: a NUL-terminated string, printable ASCII only; `executable(p)`. |
| `hook.h` | `redirect_call(call, fn)`: point one rel32 call at a handler; `detour(at, n, fn, &orig)`: turn a function's first n bytes into a jump to a handler, with a trampoline to call the original; `alloc_near`, `put_jump` (`jump_size` bytes: 14 in a 64-bit process, 5 in a 32-bit one). |
| `check.h` | `pe_timestamp(base)`; `bytes_at(base, rva, sig)`; `rel32_target`; `call_matches(base, rva, sig, target)`: a call with the bytes before it, aimed where expected. |
| `ini.h` | `modkit::ini::module_dir`; `beside_module`: a file beside the module, named as the module with another extension (its ini, its log); `get_float`, `get_int`, and `get_choice`: one of a list of words (any case) or its number. |
| `scan.h` | Finding a game's code by its bytes, so a mod carries no addresses: `parse` a pattern (`"48 8b 05 ?? ?? ?? ??"`), `find` many in one pass, `masked_hash` a whole function with the bytes a build moves left out, `jumps_to` an address, a `section` by name; for 64-bit images, the exception table (`extents`) and the int3 `padding` between functions, for jumps of a mod's own. |
| `patch.h` | `apply_patches(base, list)`: changes at several RVAs, each with the bytes expected there, checked first and then all written, the ones written put back if a later write fails; `write_code(p, bytes, n)`: one write over code or read-only data (a pointer-sized, aligned one in a single store); `swap_slot(slot, to, expect)`: a pointer slot (a vtable entry) pointed elsewhere if it still holds the game's own, in one compare-exchange; `import_slot(base, dll, function, ordinal)`: the pointer a module calls an import through, by its name or its number. |
| `network.h` | A game kept off the network as if the cable were out: `modkit::network::block(base, on_refused)` refuses the exe's own connections, datagrams and name lookups, and leaves this computer's own, Steam's and other mods' DLLs alone; `refused(base)` tries each and counts those refused, sending nothing. It can run in the DLL's entry point, and two mods may both use it. |
| `window.h` | A game's window that starts out black where the game asks for white: `modkit::window::start_black(base, on_black)`, from the DLL's entry point, with a function to call once it has worked; `too_late()` says if the window was up first. Needs `-lgdi32`. |
| `version.h` | `MODKIT_VERSION`. |
| `test.h` | For tests only: `modkit::test::run(cases, argc, argv)` runs a test file's cases (`CASE(fn)`), all of them or those named on the command line, and returns the exit status; `CHECK(cond)` and `check(ok, what)`; `skip(why)`; `option("--name")` reads an option's value; `--list` prints the case names; a crash fails the program and names its case. |

Every header stands alone and compiles under `-Wall -Wextra -Wdocumentation -Werror`, with or without
`WIN32_LEAN_AND_MEAN` (arc-modkit never sets it); a mod includes only the ones it uses, or `modkit.h` for all of them
but `test.h`. Each declaration has a doc comment. Nothing runs before a mod calls it, and no global needs a
constructor, so a DLL can start its own thread from its entry point and do everything there.

## In a mod

A mod carries a copy of arc-modkit's headers in its own `src/arc-modkit/`, with this README, the `LICENSE` and a
`STAMP` that holds the version and a hash of the copied files, so the mod can check that its copy is unchanged. The
copy is never edited in the mod: changes are made in arc-modkit and copied out again.

## Tests

In arc-modkit's own repository, `src/` holds the headers and `tests/` a test file for each:

    python3 tests/run.py <x86_64-w64-mingw32-clang++> [--wine <wine>] [case ...]
    python3 tests/run.py <i686-w64-mingw32-clang++> [--wine <wine>] [case ...]

`run.py` compiles each header on its own (with and without `WIN32_LEAN_AND_MEAN`), then builds each
`tests/<header>_test.cpp` and runs it (under Wine when not on Windows): one function per case, named, so a failure
names its case and one case can run alone. Run it with both compilers: the hooking cases use machine code for the
build's own architecture.
