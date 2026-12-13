#!/usr/bin/env python3
"""Compile one or more *_test.cpp files using the same clang++ flags as
.vscode/tasks.json, and optionally copy the resulting executables to a folder.

Examples:
    python build.py pos_test.cpp
    python build.py pos_test.cpp smash_test.cpp --copy-to D:/share --build-lib
    python build.py --modified --copy-to D:/share   # only git-modified tests
    python build.py                 # build every *_test.cpp in the repo root
"""

import argparse
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))

# Compiler flags mirrored from .vscode/tasks.json ("compile" task).
COMMON_ARGS = [
    "-std=c++17",
    "-O3",
    "-fuse-ld=lld",
    "-flto",
    "-I.",
    "-isystem", "lib",
    "-isystem", "lib/lib",
    "-Llib/build",
    "-lpvzemu",
    "-lshell32",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Wcast-align",
    "-Wcast-qual",
    "-Wctor-dtor-privacy",
    "-Wdisabled-optimization",
    "-Wformat=2",
    "-Winit-self",
    "-Wmissing-include-dirs",
    "-Wold-style-cast",
    "-Woverloaded-virtual",
    "-Wredundant-decls",
    "-Wswitch-default",
    "-Wsign-compare",
    "-Wsign-promo",
    "-Wundef",
    "-Wunused-variable",
    "-Wzero-as-null-pointer-constant",
    "-Wno-deprecated-declarations",
]

OUT_DIR = os.path.join(ROOT, "dest", "bin")


def build_lib():
    """Run the "buildLib" task: configure + build the static lib."""
    print("==> Building lib...")
    build_dir = os.path.join(ROOT, "lib", "build")
    # The tests link against the lib with clang++/lld, so the lib must be built
    # with clang as well; otherwise CMake picks the first compiler on PATH
    # (e.g. MinGW g++), whose objects clang++ cannot link.
    # CMAKE_CXX_FLAGS_RELEASE is overridden because CMake's default for this
    # toolchain adds -D_DLL/--dependent-lib=msvcrt, which clashes with the
    # static CRT the tests link against.
    subprocess.run(
        ["cmake", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         "-DCMAKE_CXX_FLAGS_RELEASE=-O3",
         "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++", ".."],
        cwd=build_dir, check=True,
    )
    subprocess.run(["ninja"], cwd=build_dir, check=True)


def modified_sources():
    """Return *_test.cpp paths that git reports as modified or untracked."""
    out = subprocess.run(
        ["git", "status", "--porcelain", "--", "*_test.cpp"],
        cwd=ROOT, check=True, capture_output=True, text=True,
    ).stdout
    files = []
    for line in out.splitlines():
        # Porcelain format: "XY <path>"; path starts at column 3.
        path = line[3:].strip().strip('"')
        if path.endswith("_test.cpp"):
            files.append(path)
    if not files:
        sys.exit("No modified *_test.cpp files found.")
    return files


def resolve_sources(patterns):
    """Expand the given files/globs (relative to the repo root) into .cpp paths."""
    sources = []
    for pat in patterns:
        matched = glob.glob(os.path.join(ROOT, pat))
        if not matched:
            sys.exit(f"No file matched: {pat}")
        sources.extend(matched)
    # De-duplicate while keeping a stable, sorted order.
    return sorted(set(os.path.abspath(s) for s in sources))


def compile_one(src):
    """Compile a single source file to dest/bin/<name>.exe; return the exe path."""
    name = os.path.splitext(os.path.basename(src))[0]
    exe = os.path.join(OUT_DIR, name + ".exe")
    print(f"==> Compiling {os.path.basename(src)} -> {exe}")
    # Run from the repo root so the relative -I/-L paths resolve like tasks.json.
    subprocess.run(
        ["clang++", *COMMON_ARGS, "-o", exe, src],
        cwd=ROOT, check=True,
    )
    return exe


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("files", nargs="*", default=[],
                        help="*.cpp files or glob patterns (default: all *_test.cpp)")
    parser.add_argument("--modified", action="store_true",
                        help="build only git-modified/untracked *_test.cpp files")
    parser.add_argument("--copy-to", metavar="DIR",
                        help="copy the produced .exe files into DIR (created if missing)")
    parser.add_argument("--build-lib", action="store_true",
                        help="rebuild lib/build before compiling")
    args = parser.parse_args()

    os.makedirs(OUT_DIR, exist_ok=True)

    if args.build_lib:
        build_lib()

    if args.modified:
        if args.files:
            sys.exit("--modified cannot be combined with explicit file arguments.")
        sources = resolve_sources(modified_sources())
    else:
        patterns = args.files if args.files else ["*_test.cpp"]
        sources = resolve_sources(patterns)

    built = [compile_one(src) for src in sources]
    print(f"Built {len(built)} executable(s).")

    if args.copy_to:
        # Resolve a relative destination against the repo root, like the source paths.
        dest = args.copy_to if os.path.isabs(args.copy_to) else os.path.join(ROOT, args.copy_to)
        dest = os.path.normpath(dest)
        os.makedirs(dest, exist_ok=True)
        for exe in built:
            shutil.copy2(exe, dest)
            print(f"Copied {os.path.basename(exe)} -> {dest}")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as e:
        sys.exit(f"Command failed (exit {e.returncode}): {' '.join(map(str, e.cmd))}")
