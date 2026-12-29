#!/usr/bin/env python3
"""Cross-platform GLSL -> SPIR-V compiler wrapper scoped strictly to the repository."""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

SHADER_EXTENSIONS = {".vert", ".frag", ".comp", ".geom", ".tesc", ".tese"}


def find_compiler(repo_root: Path) -> tuple[Path, str] | None:
    search_dirs: list[Path] = [
        repo_root / "third_party" / "tools",
        repo_root / "build" / "_deps" / "glslang-build" / "StandAlone",
        repo_root / "build" / "debug" / "_deps" / "glslang-build" / "StandAlone",
        repo_root / "build" / "release" / "_deps" / "glslang-build" / "StandAlone",
    ]
    vulkan_sdk = os.environ.get("VULKAN_SDK")
    if vulkan_sdk:
        search_dirs.append(Path(vulkan_sdk) / "Bin")
        search_dirs.append(Path(vulkan_sdk) / "bin")

    exe_suffix = ".exe" if os.name == "nt" else ""
    for directory in search_dirs:
        for name, kind in (("glslc", "glslc"), ("glslangValidator", "glslang"), ("glslang", "glslang")):
            candidate = directory / f"{name}{exe_suffix}"
            if candidate.is_file():
                return candidate, kind

    for name, kind in (("glslc", "glslc"), ("glslangValidator", "glslang"), ("glslang", "glslang")):
        found = shutil.which(name)
        if found:
            return Path(found), kind

    return None


def compile_shader(compiler: Path, kind: str, src: Path, dst: Path) -> bool:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if kind == "glslc":
        cmd = [str(compiler), "--target-env=vulkan1.3", "-O", str(src), "-o", str(dst)]
    else:
        cmd = [str(compiler), "--target-env", "vulkan1.3", "-V", str(src), "-o", str(dst)]

    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        sys.stderr.write(f"[FAIL] {src}:\n{result.stdout}{result.stderr}\n")
        return False
    print(f"[OK] {src.name} -> {dst}")
    return True


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Compile GLSL shaders to Vulkan 1.3 SPIR-V.")
    parser.add_argument(
        "--src",
        type=Path,
        default=repo_root / "libs" / "vkforge" / "shaders",
        help="Source shaders directory",
    )
    parser.add_argument("--out", type=Path, default=repo_root / "build" / "shaders", help="Output SPIR-V directory")
    args = parser.parse_args()

    src_dir = args.src.resolve()
    out_dir = args.out.resolve()
    if repo_root not in out_dir.parents and out_dir != repo_root:
        sys.stderr.write(f"Refusing to write outside repository root: {out_dir}\n")
        return 2

    if not src_dir.exists():
        print(f"No shaders directory found at {src_dir}.")
        return 0

    shaders = sorted(p for p in src_dir.rglob("*") if p.is_file() and p.suffix in SHADER_EXTENSIONS)
    if not shaders:
        print(f"No GLSL shader files found under {src_dir}.")
        return 0

    found = find_compiler(repo_root)
    if found is None:
        sys.stderr.write(
            "No SPIR-V compiler (glslc or glslangValidator) found.\n"
            "Install locally into third_party/tools/ or configure CMake with -DAIMTRAINER_FETCH_GLSLANG=ON.\n"
        )
        return 1

    compiler, kind = found
    print(f"Using {kind}: {compiler}")
    all_ok = True
    for shader in shaders:
        rel = shader.relative_to(src_dir)
        dst = out_dir / f"{rel}.spv"
        if not compile_shader(compiler, kind, shader, dst):
            all_ok = False
    return 0 if all_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
