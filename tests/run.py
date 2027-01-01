#!/usr/bin/env python3
# SPDX-License-Identifier: MIT

# run.py: build and run arc-modkit's tests
#
#   run.py <x86_64-w64-mingw32-clang++ | i686-w64-mingw32-clang++> [--wine <wine>] [case ...]
#
# compiles each header on its own, with and without WIN32_LEAN_AND_MEAN, with the warnings a mod builds with; builds
# each tests/<name>_test.cpp into <name>_test.exe in arc-modkit's build/ (which Git ignores) and runs it, under Wine
# when not on Windows (wine from PATH, or --wine; WINEPREFIX as set in the environment). a case named on the command
# line runs in the test that has it. exit status 0 if everything passes.
#
# each test program carries a manifest that runs it as its invoker, built with the compiler's windres: Windows treats
# a 32-bit program without one whose name reads like an installer's (patch_test.exe) as one, and won't start it
# without elevation. Wine doesn't, so the runner checks every program for the manifest.

import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(os.path.dirname(HERE), 'src')
FLAGS = ['-std=c++20', '-fno-exceptions', '-fno-rtti', '-O2', '-Wall', '-Wextra', '-Wdocumentation', '-Werror']
MANIFEST = '''<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security>
      <requestedPrivileges>
        <requestedExecutionLevel level="asInvoker" uiAccess="false"/>
      </requestedPrivileges>
    </security>
  </trustInfo>
</assembly>
'''


def manifest_object(cxx, out):
    """an object holding the manifest, for every test program to link"""
    windres = 'windres'.join(cxx.rsplit('clang++', 1))
    manifest, rc, obj = (os.path.join(out, 'test' + ext) for ext in ('.manifest', '.rc', '.o'))
    with open(manifest, 'w', newline='\n') as f:
        f.write(MANIFEST)
    with open(rc, 'w', newline='\n') as f:
        f.write(f'1 24 "{manifest.replace(os.sep, "/")}"\n')  # resource 1 of type RT_MANIFEST
    subprocess.run([windres, '--no-preprocess', rc, '-O', 'coff', '-o', obj], check=True)
    return obj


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
    failed = []
    with tempfile.TemporaryDirectory() as tmp:
        for h in sorted(f for f in os.listdir(SRC) if f.endswith('.h')):
            tu = os.path.join(tmp, h + '.cpp')
            with open(tu, 'w') as f:
                f.write(f'#include "{os.path.join(SRC, h)}"\n')
            # alone, and in a mod that wants the lean windows.h
            for extra, how in (([], ''), (['-DWIN32_LEAN_AND_MEAN'], ' with WIN32_LEAN_AND_MEAN')):
                r = subprocess.run([cxx, *FLAGS, *extra, '-fsyntax-only', tu], capture_output=True, text=True)
                print(f'{"ok  " if r.returncode == 0 else "FAIL"}  {h} compiles on its own{how}', flush=True)
                if r.returncode:
                    print(r.stderr)
                    failed.append(h)
    out = os.path.join(os.path.dirname(HERE), 'build')
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ, WINEDEBUG=os.environ.get('WINEDEBUG', '-all'))
    tests = sorted(f[:-4] for f in os.listdir(HERE) if f.endswith('_test.cpp'))
    manifest = manifest_object(cxx, out)
    exes = {}
    for test in tests:
        exes[test] = os.path.join(out, test + '.exe')
        # gdi32 is for window.h, ws2_32 for network.h's tests
        subprocess.run([cxx, *FLAGS, '-static', '-o', exes[test], os.path.join(HERE, test + '.cpp'), manifest,
                        '-lgdi32', '-lws2_32'], check=True)
        with open(exes[test], 'rb') as f:
            ok = b'level="asInvoker"' in f.read()
        print(f'{"ok  " if ok else "FAIL"}  {test}.exe runs as its invoker (its manifest)', flush=True)
        if not ok:
            failed.append(test + '.exe')
    prefix = [] if os.name == 'nt' else [wine]
    wanted = {test: [] for test in tests}
    if args:
        # each name goes to the test that has it
        has = {test: subprocess.run([*prefix, exes[test], '--list'], env=env, capture_output=True,
                                    text=True).stdout.split() for test in tests}
        unknown = [name for name in args if not any(name in has[t] for t in tests)]
        if unknown:
            sys.exit('no case named ' + ', '.join(unknown))
        wanted = {test: [n for n in args if n in has[test]] for test in tests}
        wanted = {test: names for test, names in wanted.items() if names}
    for test, names in wanted.items():
        print(f'== {test}', flush=True)
        if subprocess.run([*prefix, exes[test], *names], env=env).returncode:
            failed.append(test)
    print('all tests passed' if not failed else 'FAILED: ' + ', '.join(failed))
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
