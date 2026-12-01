#!/usr/bin/env python3
# SPDX-License-Identifier: MIT

# run.py: build and run modkit's tests
#
#   run.py <x86_64-w64-mingw32-clang++ | i686-w64-mingw32-clang++> [--wine <wine>] [case ...]
#
# compiles each header on its own, with and without WIN32_LEAN_AND_MEAN, with the warnings a mod builds with; builds
# modkit_test.exe into modkit's build/ (which Git ignores) and runs it, under Wine when not on Windows (wine from PATH,
# or --wine; WINEPREFIX as set in the environment). exit status 0 if everything passes.

import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(os.path.dirname(HERE), 'src')
FLAGS = ['-std=c++20', '-fno-exceptions', '-fno-rtti', '-O2', '-Wall', '-Wextra', '-Wdocumentation', '-Werror']


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit('usage: run.py <x86_64-w64-mingw32-clang++ | i686-w64-mingw32-clang++> [--wine <wine>] [case ...]')
    cxx, args = args[0], args[1:]
    wine = 'wine'
    if '--wine' in args:
        i = args.index('--wine')
        wine = args[i + 1]
        del args[i:i + 2]
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for h in sorted(f for f in os.listdir(SRC) if f.endswith('.hpp')):
            tu = os.path.join(tmp, h + '.cpp')
            with open(tu, 'w') as f:
                f.write(f'#include "{os.path.join(SRC, h)}"\n')
            # alone, and in a mod that wants the lean windows.h
            for extra, how in (([], ''), (['-DWIN32_LEAN_AND_MEAN'], ' with WIN32_LEAN_AND_MEAN')):
                r = subprocess.run([cxx, *FLAGS, *extra, '-fsyntax-only', tu], capture_output=True, text=True)
                print(f'{"ok  " if r.returncode == 0 else "FAIL"}  {h} compiles on its own{how}', flush=True)
                if r.returncode:
                    print(r.stderr)
                    failed += 1
    out = os.path.join(os.path.dirname(HERE), 'build')
    os.makedirs(out, exist_ok=True)
    exe = os.path.join(out, 'modkit_test.exe')
    subprocess.run([cxx, *FLAGS, '-static', '-o', exe, os.path.join(HERE, 'modkit_test.cpp')], check=True)
    cmd = [exe, *args] if os.name == 'nt' else [wine, exe, *args]
    env = dict(os.environ, WINEDEBUG=os.environ.get('WINEDEBUG', '-all'))
    r = subprocess.run(cmd, env=env)
    sys.exit(1 if failed or r.returncode else 0)


if __name__ == '__main__':
    main()
