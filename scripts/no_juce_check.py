#!/usr/bin/env python3
"""Cutover check (Epic 3 P4, story 50 D50-b): the tree stays toolkit-free.

Fails if the old UI toolkit's name (the four letters, any case) appears in
`core/`, `ui/`, `shells/`, `tests/`, `scripts/`, any `CMakeLists.txt`,
`build-*.bat`, `README.md`, `THIRD-PARTY-NOTICES.md` or `LICENSE`.

The check itself lives under `scripts/` and the ctest target is named after it,
so this file is excluded and the token `no_juce_check` is stripped before the
search (that spelling is the only permitted occurrence).

Usage:
  python scripts/no_juce_check.py --root <repo-root>
  python scripts/no_juce_check.py --self-test

Exit codes: 0 pass, 1 the token was found, 2 bad arguments / missing tree.
"""

import argparse
import os
import pathlib
import re
import sys
import tempfile

TOOLKIT_TOKEN = "juce"
ALLOWED_TOKEN = "no_juce_check"
SCANNED_DIRS = ("core", "ui", "shells", "tests", "scripts")
ROOT_GLOBS = ("build-*.bat", "README.md", "THIRD-PARTY-NOTICES.md", "LICENSE")
PRUNE_DIRS = {".git", "build", ".cxx", ".gradle", "__pycache__", "node_modules",
              "CMakeFiles", "out", "bin", "obj", "dist", "captures", ".vs"}


def should_prune(directory: pathlib.Path) -> bool:
    name = directory.name
    if name in PRUNE_DIRS or name.startswith("build-") or name.startswith("cmake-build-"):
        return True
    # The local AddressSanitizer / scratch build trees under the root.
    return False

TOKEN_RE = re.compile(TOOLKIT_TOKEN.encode("ascii"), re.IGNORECASE)
ALLOWED_RE = re.compile(ALLOWED_TOKEN.encode("ascii"), re.IGNORECASE)


def strip_allowed(data: bytes) -> bytes:
    return ALLOWED_RE.sub(b"", data)


def find_hits(relative_path: str, data: bytes):
    """Return a list of (line_number, line_text) for every toolkit token."""
    stripped_per_line = []
    # Strip the allowed token line-wise so line numbers stay right even when
    # the token spans no newline (it never does; defensive).
    for number, raw_line in enumerate(data.splitlines(), start=1):
        line = strip_allowed(raw_line)
        if TOKEN_RE.search(line):
            stripped_per_line.append((number, raw_line.decode("utf-8", errors="replace")))
    return stripped_per_line


def collect_files(root: pathlib.Path):
    """Yield (relative_path, absolute_path) pairs in the scanned set."""
    files = []

    def walk(directory: pathlib.Path):
        for entry in sorted(directory.iterdir()):
            if entry.is_dir():
                if should_prune(entry):
                    continue
                walk(entry)
            elif entry.is_file():
                files.append(entry)

    for name in SCANNED_DIRS:
        directory = root / name
        if directory.is_dir():
            walk(directory)

    for directory, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in sorted(dirnames) if not should_prune(pathlib.Path(directory) / d)]
        current = pathlib.Path(directory)
        for filename in filenames:
            if filename == "CMakeLists.txt":
                files.append(current / filename)

    for pattern in ROOT_GLOBS:
        for candidate in sorted(root.glob(pattern)):
            if candidate.is_file():
                files.append(candidate)

    seen = set()
    for path in files:
        resolved = path.resolve()
        if resolved in seen:
            continue
        seen.add(resolved)
        yield path.relative_to(root).as_posix(), path


def run_check(root: pathlib.Path, self_path: pathlib.Path, verbose: bool = False):
    """Return (scanned_count, hits) where hits is [(path, line_no, line)]."""
    hits = []
    scanned = 0
    for relative, absolute in collect_files(root):
        if absolute.resolve() == self_path.resolve():
            continue
        try:
            data = absolute.read_bytes()
        except OSError as error:
            hits.append((relative, 0, f"<unreadable: {error}>"))
            continue
        scanned += 1
        for number, text in find_hits(relative, data):
            hits.append((relative, number, text.strip()))
    if verbose:
        print(f"no_juce_check: scanned {scanned} files under {root}")
    return scanned, hits


def self_test():
    failures = []
    with tempfile.TemporaryDirectory() as temp:
        root = pathlib.Path(temp)
        (root / "core").mkdir()
        (root / "ui").mkdir()
        (root / "scripts").mkdir()
        (root / "core" / "Clean.cpp").write_text("int clean = 1;\n", encoding="ascii")
        (root / "ui" / "Token.cpp").write_text("// no_juce_check is the only allowed spelling\n", encoding="ascii")
        (root / "README.md").write_text("The no_juce_check ctest guards this.\n", encoding="ascii")
        script = root / "scripts" / "no_juce_check.py"
        script.write_text("# the checker itself names the toolkit\n", encoding="ascii")

        scanned, hits = run_check(root, script)
        if hits:
            failures.append(f"clean tree reported hits: {hits}")
        if scanned != 3:
            failures.append(f"expected 3 scanned files (Clean, Token, README), got {scanned}")

        (root / "ui" / "Hit.cpp").write_text("// legacy JUCE mention\n", encoding="ascii")
        _, hits = run_check(root, script)
        if len(hits) != 1 or hits[0][0] != "ui/Hit.cpp" or hits[0][1] != 1:
            failures.append(f"expected one hit in ui/Hit.cpp:1, got {hits}")

        (root / "CMakeLists.txt").write_text("find_package(Juce)\n", encoding="ascii")
        (root / "build-test.bat").write_text("rem legacy juce build\n", encoding="ascii")
        _, hits = run_check(root, script)
        paths = sorted(hit[0] for hit in hits)
        if paths != ["CMakeLists.txt", "build-test.bat", "ui/Hit.cpp"]:
            failures.append(f"expected CMakeLists.txt + build-test.bat + ui/Hit.cpp hits, got {paths}")

        # Generated / pruned directories are never scanned (local build trees).
        for ignored in ("build", "build-asan", "cmake-build-debug", "out", "dist",
                        ".cxx", "__pycache__", "node_modules"):
            directory = root / ignored
            directory.mkdir(parents=True, exist_ok=True)
            (directory / "Generated.cpp").write_text("// legacy JUCE mention\n", encoding="ascii")
        (root / "core" / "build").mkdir(exist_ok=True)
        (root / "core" / "build" / "Nested.cpp").write_text("// legacy JUCE mention\n", encoding="ascii")
        _, hits = run_check(root, script)
        paths = sorted(hit[0] for hit in hits)
        if paths != ["CMakeLists.txt", "build-test.bat", "ui/Hit.cpp"]:
            failures.append(f"pruned directories leaked into the scan: {paths}")

    if failures:
        for failure in failures:
            print(f"self-test FAIL: {failure}")
        return 1
    print("no_juce_check self-test: PASS")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description="Fail if the old toolkit's name appears in the tree.")
    parser.add_argument("--root", default=str(pathlib.Path(__file__).resolve().parent.parent))
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args(argv)

    if args.self_test:
        return self_test()

    root = pathlib.Path(args.root).resolve()
    if not root.is_dir():
        print(f"no_juce_check: root not found: {root}")
        return 2

    scanned, hits = run_check(root, pathlib.Path(__file__), verbose=args.verbose)
    if hits:
        for relative, number, line in hits:
            print(f"{relative}:{number}: {line}")
        print(f"no_juce_check: FAILED - {len(hits)} toolkit mention(s) in {scanned} scanned files")
        return 1
    print(f"no_juce_check: PASS - {scanned} files scanned, no toolkit mentions")
    return 0


if __name__ == "__main__":
    sys.exit(main())
