# modkit

Code shared by DLL mods for Windows games, 64-bit (x86-64) or 32-bit (x86): a log, memory reads, hooking, checks that
the game is the build a mod was made for, and settings files. C++20, header-only, no outside libraries; built with
llvm-mingw's clang. MIT licensed (`LICENSE`).

| Header | What it gives |
| --- | --- |
| `log.hpp` | `modkit::log::open(options)` once, then `modkit::log::line(level, format, ...)` from any thread. Each line starts with the milliseconds since the log opened, and optionally the time of day. Options: the file (rewritten at open), the level, a line limit ending in one `(log full)` line, a queue emptied by a writer thread for hooks on busy paths (a full queue drops lines and the writer reports how many), and one more output for each line (an in-game console, a test's capture). `on(level)` says whether a line would be written. `try_line` never waits, for an exception handler. |
| `mem.hpp` | `modkit::read(addr, out, n)`: copy memory that may not be there without faulting; `read_text`: a NUL-terminated string, printable ASCII only; `executable(p)`. |
| `hook.hpp` | `redirect_call(call, fn)`: point one rel32 call at a handler; `detour(at, n, fn, &orig)`: turn a function's first n bytes into a jump to a handler, with a trampoline to call the original; `alloc_near`, `put_jump` (`jump_size` bytes: 14 in a 64-bit process, 5 in a 32-bit one). |
| `check.hpp` | `pe_timestamp(base)`; `bytes_at(base, rva, sig)`; `rel32_target`; `call_matches(base, rva, sig, target)`: a call with the bytes before it, aimed where expected. |
| `ini.hpp` | `modkit::ini::module_dir`; `beside_module`: a file beside the module, named as the module with another extension (its ini, its log); `get_float`, `get_int`, and `get_choice`: one of a list of words (any case) or its number. |
| `patch.hpp` | `apply_patches(base, list)`: changes at several RVAs, each with the bytes expected there, checked first and then all written, the ones written put back if a later write fails; `write_code(p, bytes, n)`: one write over code or read-only data (a pointer-sized, aligned one in a single store); `swap_slot(slot, to, expect)`: a pointer slot (a vtable entry) pointed elsewhere if it still holds the game's own, in one compare-exchange. |
| `version.hpp` | `MODKIT_VERSION`. |

Every header stands alone and compiles under `-Wall -Wextra -Wdocumentation -Werror`, with or without
`WIN32_LEAN_AND_MEAN` (modkit never sets it); a mod includes only the ones it uses, or `modkit.hpp` for all of them.
Each declaration has a doc comment. Nothing runs before a mod calls it, and no global needs a constructor, so a DLL
can start its own thread from its entry point and do everything there.

## Use in a mod

A mod holds a copy in its own `src/modkit/`, written by modkit's sync tool and never edited there: the
copy carries this license and a `STAMP` with modkit's version and a hash of its files, which
the sync tool's check compares. Changes are made here and copied out.

## Tests

    python3 tests/run.py <x86_64-w64-mingw32-clang++> [--wine <wine>] [case ...]
    python3 tests/run.py <i686-w64-mingw32-clang++> [--wine <wine>] [case ...]

Compiles each header on its own (with and without `WIN32_LEAN_AND_MEAN`), then builds and runs
`tests/modkit_test.cpp` (under Wine when not on Windows): one function per case, named, so a failure names its case
and one case can be run alone. Run it with both compilers: the hooking cases use machine code for the build's own
architecture.
