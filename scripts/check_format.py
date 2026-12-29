#!/usr/bin/env python3
"""Checks or applies clang-format across all first-party C++ sources and headers."""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

CPP_EXTENSIONS = {".hpp", ".h", ".cpp", ".cc", ".cxx"}
SEARCH_ROOTS = ("include", "src", "tests", "libs/vkforge")


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify or apply clang-format on first-party C++ files.")
    parser.add_argument("--fix", action="store_true", help="Format files in place instead of checking")
    args = parser.parse_args()

    clang_format = shutil.which("clang-format")
    if clang_format is None:
        sys.stderr.write("clang-format was not found on PATH.\n")
        return 1

    repo_root = Path(__file__).resolve().parent.parent
    files: list[Path] = []
    for root_name in SEARCH_ROOTS:
        root = repo_root / root_name
        if root.exists():
            files.extend(sorted(p for p in root.rglob("*") if p.is_file() and p.suffix in CPP_EXTENSIONS))

    if not files:
        print("No C++ source files found.")
        return 0

    cmd = [clang_format, "-style=file"]
    if args.fix:
        cmd.append("-i")
    else:
        cmd.extend(["--dry-run", "--Werror"])
    cmd.extend(str(f) for f in files)

    result = subprocess.run(cmd, cwd=repo_root)
    if result.returncode == 0:
        verb = "Formatted" if args.fix else "Verified"
        print(f"{verb} {len(files)} C++ file(s) cleanly.")
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
