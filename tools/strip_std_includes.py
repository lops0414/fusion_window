#!/usr/bin/env python3
"""一次性维护脚本：把仓库里"文本包含 std 头"的行删掉。

背景（R0 / R57 2026-11-28 改版）：
  std 只允许由 `import std;` 提供；同一个 TU 里既 `import std;` 又
  `#include <string>` 会触发 MSVC C1116（模块 std 导入时报重定义，实测）。
  于是项目头 / 消费端 TU 里所有 `#include <std 头>` 必须清零。

只删 std 头，Win32 / D2D / DWrite / DComp / TSF / CRT 系统头原样保留。

用法：python tools/strip_std_includes.py [--check]
  --check 只报告不写盘（返回非 0 表示还有残留）。
"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# C++ 标准库头 + C 标准库头（全部归 std 模块）。
STD_HEADERS = {
    "algorithm", "any", "array", "atomic", "barrier", "bit", "bitset",
    "cassert", "cbt", "cctype", "cerrno", "cfenv", "cfloat", "charconv",
    "chrono", "cinttypes", "ciso646", "climits", "clocale", "cmath",
    "codecvt", "compare", "complex", "concepts", "condition_variable",
    "coroutine", "csetjmp", "csignal", "cstdarg", "cstddef", "cstdint",
    "cstdio", "cstdlib", "cstring", "ctime", "cuchar", "cwchar", "cwctype",
    "debugging", "deque", "exception", "execution", "expected", "filesystem",
    "flat_map", "flat_set", "format", "forward_list", "fstream", "functional",
    "future", "generator", "hive", "initializer_list", "inplace_vector",
    "iomanip", "ios", "iosfwd", "iostream", "istream", "iterator", "latch",
    "limits", "linalg", "list", "locale", "map", "mdspan", "memory",
    "memory_resource", "mutex", "new", "numbers", "numeric", "optional",
    "ostream", "print", "queue", "random", "ranges", "ratio", "rcu",
    "regex", "scoped_allocator", "semaphore", "set", "shared_mutex",
    "simd", "source_location", "span", "spanstream", "sstream", "stack",
    "stacktrace", "stdexcept", "stdfloat", "stop_token", "streambuf",
    "string", "string_view", "strstream", "syncstream", "system_error",
    "text_encoding", "thread", "tuple", "type_traits", "typeindex",
    "typeinfo", "unordered_map", "unordered_set", "utility", "valarray",
    "variant", "vector", "version",
    # C 标准库的 .h 形态（归 <cxxx>，同样必须走 import std）
    "assert.h", "ctype.h", "errno.h", "fenv.h", "float.h", "inttypes.h",
    "limits.h", "locale.h", "math.h", "setjmp.h", "signal.h", "stdarg.h",
    "stddef.h", "stdint.h", "stdio.h", "stdlib.h", "string.h", "time.h",
    "uchar.h", "wchar.h", "wctype.h",
}

TARGET_DIRS = ["include", "src", "deps", "tests", "examples"]
SKIP_FILES = {
    # 这两个文件本身是模块单元，只允许 import std，不含任何 std 文本包含。
    ROOT / "deps" / "utils" / "console.hpp",
    ROOT / "deps" / "utils" / "property.hpp",
}


def iter_sources():
    for d in TARGET_DIRS:
        base = ROOT / d
        if not base.exists():
            continue
        for p in base.rglob("*"):
            if p.suffix not in {".hpp", ".cpp", ".cppm", ".h", ".ixx"}:
                continue
            if p in SKIP_FILES:
                continue
            yield p


def main() -> int:
    check = "--check" in sys.argv[1:]
    removed: list[tuple[Path, str]] = []
    for path in iter_sources():
        try:
            text = path.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            print(f"skip (non-utf8): {path}", file=sys.stderr)
            continue
        lines = text.splitlines(keepends=True)
        kept = []
        for line in lines:
            stripped = line.strip()
            if stripped.startswith("#include <") and stripped.endswith(">"):
                header = stripped[len("#include <"):-1].strip()
                if header in STD_HEADERS:
                    removed.append((path, stripped))
                    continue
            kept.append(line)
        if not check and len(kept) != len(lines):
            path.write_text("".join(kept), encoding="utf-8")

    if not removed:
        print("strip_std_includes: removed=0")
        return 0

    by_file: dict[Path, int] = {}
    for path, _ in removed:
        by_file[path] = by_file.get(path, 0) + 1
    if check:
        for path, count in sorted(by_file.items()):
            print(f"{path.relative_to(ROOT)}: {count}")
    print(f"strip_std_includes: removed={len(removed)} files={len(by_file)}")
    return 1 if check else 0


if __name__ == "__main__":
    raise SystemExit(main())
