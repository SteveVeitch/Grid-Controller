#!/usr/bin/env python3
"""Shell-twin parity check (Epic 1 retro A13, story 25).

The two application shells - `shells/windows/main.cpp` (class `UiSession`) and
`shells/android/AndroidShell.cpp` (class `PadSession`) - carry near-duplicate
orchestration code. An A4-class defect (the Android shell silently missing a
line the Windows shell had: `bankNamesMirror` in the mirror re-sync) is
invisible to the compiler and only shows up as a behaviour difference on the
device. This script is the mechanical guard:

  1. DRIFT - every same-signature method pair in the two session classes must
     have identical normalised bodies, unless the pair is listed in
     INTENTIONAL_DIFFERENCES with a reason (platform glue: pickers, JNI,
     export start, the Android acceptance harness, ...). Comment text is
     masked; string and character literals are KEPT and compared (a changed
     log string or refusal text is drift, the A4 class). A drifted pair prints
     a unified diff.
  2. RATCHET - the total Windows-side line count of all identical pairs must
     not exceed RATCHET_MAX_IDENTICAL_LINES. New shared logic belongs in
     `ui/`; the ceiling only goes down as twins are extracted
     (story 27, retro A10).
  3. NO RE-FORKING - no method in EXTRACTED_TO_UI (the names moved into the
     shared `ui/` tree) may be defined in either shell again.

The parser is textual and fail-closed: comments are stripped, literals
respected, class bodies brace-matched, nested classes (the tick timers)
included under a `Nested::` key prefix. Exit codes: 0 pass, 1 parity failure,
2 the parser could not find the session classes or the expected method pairs
(a regex regression can never pass silently).

Stated limits: the scan is textual - a twin renamed on one side only is
invisible to rule 1 (the pair keys no longer match); rule 2 still counts its
lines. Overloads key on name and arity, and a duplicated key keeps only the
first definition (none exist in either session class at the story-25
baseline - 177 Windows / 209 Android unique keys).

Usage:
  python scripts/shell_twin_parity.py --windows shells/windows/main.cpp \\
      --android shells/android/AndroidShell.cpp [--verbose]
  python scripts/shell_twin_parity.py --self-test

Run `--self-test` by hand whenever the parser is edited.
"""

import argparse
import difflib
import re
import sys

WINDOWS_CLASS = "UiSession"
ANDROID_CLASS = "PadSession"

# ---------------------------------------------------------------------------
# Policy (edit deliberately; every entry carries a reason).
# ---------------------------------------------------------------------------

# Pairs whose normalised bodies differ by design. Key = "name/arity" (nested
# class prefix included, e.g. "TickTimer::timerCallback/0"). Read by --verbose
# against the live scan; remove an entry when the pair is extracted to ui/
# (story 27) or its drift is fixed.
#
# Measured at the story-25 baseline (HEAD bcb1034): 168 shared pairs, 137
# identical (2,365 Windows lines), 31 documented differences - every one read
# and classified as platform glue or cosmetic (no A4-class silent drift).
INTENTIONAL_DIFFERENCES = {
    # -- platform I/O glue: pickers, SAF, file adapters, export destinations --
    "arrangeExportRequested/3": "both shells use gc::ui::PlatformPickers; the callback starts the platform export (Windows path vs Android SAF bind)",
    "packCommitThread/2": "thread-local fs adapters: Windows PlainFsAdapter vs Android AppFsAdapter + pendingSourceFs",
    "endImportFlow/0": "Android resets pendingSourceFs_ (the SAF source held between phases)",
    "libraryImportCancelled/0": "Android clears the SAF pack title/tags state",
    "libraryAssignToTrackChosen/2": "Windows sets AudioRegion zero-value fields explicitly; Android relies on the struct defaults",
    "tickExport/0": "finishExport (false) vs Android finishExport() (no destination argument)",
    "arrangeExportCancelled/0": "finishExport (true) vs Android finishExport() (no destination argument)",
    "sessionClipRenameCommit/2": "Android routes clip edits through sessionClipEditCommit",
    "sessionClipFollowCommit/2": "Android routes clip edits through sessionClipEditCommit",
    "sessionClipLengthCommit/2": "Android routes clip edits through sessionClipEditCommit",
    # -- pointer member (Windows: unique_ptr) vs value member (Android) ------
    "currentRateHz/0": "audioPort is a unique_ptr on Windows, a value member on Android",
    "captureStampForEvent/1": "audioPort is a unique_ptr on Windows, a value member on Android",
    "libraryAuditionSet/2": "audioPort pointer guard on Windows only",
    "programEditorAudition/2": "audioPort pointer guard on Windows only; anchor/info read order differs (same values)",
    "programEditorKeyAudition/2": "audioPort pointer guard on Windows only; anchor/info read order differs (same values)",
    "sessionSlotTapped/2": "mainView is a unique_ptr on Windows, a value member on Android",
    # -- platform lifecycle / harness ---------------------------------------
    "setup/0": "bootstrap: Windows window/console setup vs Android Activity/services wiring",
    "TickTimer::timerCallback/0": "Android adds updatePlaybackForegroundState (the AD-25 playback service); pointer vs value members",
    "LatencyLegTimer::timerCallback/0": "Android diagnostic leg also checks the +-5 ms envelope and quits; pointer vs value members",
    "padGridPlayHit/3": "input-latency anchor differs by input source (touch event stamp vs pointer)",
    "padGridNoteHit/3": "input-latency anchor differs by input source (touch event stamp vs pointer)",
    # -- cosmetic differences (same behaviour) ------------------------------
    "onPackCommitted/4": "Windows declares namesBefore then assigns; Android assigns at declaration",
    "startMicCapture/0": "namespace qualification of AudioCaptureConfig differs (gc::core::io:: in Windows)",
    "programEditorAddZoneChosen/1": "Windows wraps the log string in gc::String(...), Android passes the literal",
    "onLooseImported/2": "platform wording: files/sample(s) vs documents/document(s) (SAF documents)",
    "programEditorParamCommit/3": "Windows also bounds-checks padId against programs.size() (equivalent: selectedPadId is clamped 0..kPadCount-1)",
    "arrangeRegionRemove/1": "Android pushes the arrange feed eagerly; Windows relies on the tick's feed refresh",
    # story 39.2 (Epic 2 W5): pattern-file export/import pickers (the store
    # bodies live in ui/ShellOrchestration; only the picker halves differ).
    "sequencerPatternExportRequested/1": "both shells use gc::ui::PlatformPickers; the callback binds a SafWriteAdapter on Android vs a filesystem path on Windows",
    "sequencerPatternImportRequested/0": "both shells use gc::ui::PlatformPickers; the callback reads a SafReadAdapter on Android vs a filesystem path on Windows",
    # story 49 (Epic 3 P4): the import thread's body is platform glue - the
    # Windows twin reads PlainFsAdapter paths, the Android twin classifies SAF
    # URIs and reads through the SAF adapters (AppFsAdapter for the store).
    "importThreadRun/1": "thread-local fs adapters: Windows PlainFsAdapter paths vs Android SAF adapters (tree/document classification, SafBridge)",
}

# Maximum Windows-side line count of all identical method pairs. The ceiling
# only ever goes down (story 27 lowers it as twins are extracted).
# Story 27-A: 2365 -> 2300 (findStep, findNoteRecord, eraseNoteRecord,
# eraseStep, refusalTextFor moved to ui/ShellOrchestration).
# Story 27-B: 2300 -> 2193 (resyncMirrorsFromFeed, reseedStaleProgramMirrors,
# serviceTempoMirror moved; ShellMirrors in ui/ShellOrchestration).
# Story 27-C: 2193 -> 2129 (presetRoleMappingForBank, planPreset, PresetPlan
# moved; the preset sort lambda now uses project::stepOrderLess).
# Story 27-D: 2129 -> 2115 (the verdict decisions moved to judgeResetVerdict /
# judgePresetVerdict; the shell service wrappers keep the side effects).
# Story 27-E: 2115 -> 2072 (makeResetFeed and the import feed pane functions
# moved; ImportFeedGate is the guarded channel).
# Story 27-F: 2072 -> 1873 (gridProgramVector, editorSummary, pushPatternToViews,
# pushLibraryFeeds, completeArrangeFeed moved - the pane feeds).
# Story 29 (Epic 2 W1): 1854 -> 1850 (mainViewPlayPressed body moved to
# shell::playTransport; mainViewRedoPressed is a one-line forward pair).
# Story 37 (Epic 2 W5): 1850 -> 1848 (libraryRowOpened feeds the editor through
# shell::bucketPeaks - one shared line replaces the twin conversion loop).
# Story 35 (Epic 2 W2): 1848 -> 1847 (serviceResetVerdict's side effects moved
# to shell::applyResetVerdict; the six project listener forwards and the
# projectSwapJobs helper add fewer lines than the reset preamble and verdict
# wrappers they replace).
# story 48 (Epic 3 P4): the ceiling drops to the measured 1759.
# 1759 -> 1798: story 49 (Epic 3 P4) moves the Android shell onto the shared
# platform pickers and the shared ConfirmCard, so mixerRemoveTrack,
# mainViewConfirmChosen, libraryImportRequested and beginImport become
# identical twin pairs (+39 lines) and the platform-glue allow-list shrinks.
# The transition raises the ceiling; the next extraction story can lower it.
RATCHET_MAX_IDENTICAL_LINES = 1798

# Methods that live in the shared ui/ tree (ui/ShellOrchestration) and must
# not be re-defined in either shell.
# Story 27-A: support helpers. 27-B: the mirror re-sync / re-seed / service.
# 27-C: preset planning. 27-D: the verdict decisions. 27-E: import feed gate.
# 27-F: the pane feeds.
EXTRACTED_TO_UI = [
    "findStep",
    "findNoteRecord",
    "eraseNoteRecord",
    "eraseStep",
    "refusalTextFor",
    "resyncMirrorsFromFeed",
    "reseedStaleProgramMirrors",
    "serviceTempoMirror",
    "presetRoleMappingForBank",
    "planPreset",
    "judgeResetVerdict",
    "judgePresetVerdict",
    "makeResetFeed",
    "pushImportFeedToPane",
    "pushPendingImportFeed",
    "gridProgramVector",
    "editorSummary",
    "pushPatternToViews",
    "pushLibraryFeeds",
    "completeArrangeFeed",
    # story 28.2: the output-route classification handler (applyOutputRoute ->
    # ui/ShellOrchestration serviceOutputRoute), extracted when it grew the
    # route/name memory the chrome needs.
    "applyOutputRoute",
    # story 29 (Epic 2 W1): the undo/redo depth feed and the play/redo forwards.
    "fillHistoryCells",
    "redoLastDocCommand",
    "playTransport",
    # story 37 (Epic 2 W5): the sample editor's peak-bucket builder (both
    # shells feed the editor through shell::bucketPeaks).
    "bucketPeaks",
    # story 35 (Epic 2 W2): project browser glue (list refresh, project cards,
    # the swap quiesce preamble).
    "refreshProjectList",
    "makeProjectFeed",
    "quiesceForProjectSwap",
    # story 39 (Epic 2 W5): pattern files (shared bodies + store reads).
    "patternFileFromMirror",
    "planPatternFile",
    "patternsDirectoryFor",
    "refreshPatternFiles",
    "patternShellSave",
    "patternShellLoad",
    "patternShellAlreadyMatches",
    "patternShellStepCount",
    "patternShellExportTo",
    "patternShellImportFrom",
    "noteMoved",
    "servicePresetResult",
    # story 48 (Epic 3 P4): the shared remove-track confirmation body.
    "removeTrackPromptText",
    "removeTrackCommandFor",
    "requestRemoveTrackConfirm",
    "resolveRemoveTrackConfirm",
]

# Sanity floor: below this many same-signature pairs the parse is treated as
# broken (exit 2). Measured baseline 168; lowered with the ratchet when
# extraction removes pairs. Story 27-A: 163, 27-B: 160, 27-C: 158, 27-E: 155,
# 27-F: 150; story 28.2: 149.
MIN_SHARED_PAIRS = 149


# ---------------------------------------------------------------------------
# Parsing.
# ---------------------------------------------------------------------------

def strip_comments(text):
    """Blank out // and /* */ comments, keeping literals and line structure."""
    out = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if c in ('"', "'"):
            quote = c
            out.append(c)
            i += 1
            while i < n:
                out.append(text[i])
                if text[i] == "\\" and i + 1 < n:
                    out.append(text[i + 1])
                    i += 2
                    continue
                if text[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            while i < n and text[i] != "\n":
                out.append(" ")
                i += 1
            continue
        if c == "/" and i + 1 < n and text[i + 1] == "*":
            out.append("  ")
            i += 2
            while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                out.append("\n" if text[i] == "\n" else " ")
                i += 1
            out.append("  ")
            i += 2 if i + 1 < n else 0
            continue
        out.append(c)
        i += 1
    return "".join(out)


def find_class_body(text, class_name):
    """Return (body_start, body_end) of `class <name> ... { ... }` or None."""
    pattern = re.compile(r"\b(?:class|struct)\s+" + re.escape(class_name) + r"\b")
    for m in pattern.finditer(text):
        # find the opening brace after the class head
        i = m.end()
        depth_angle = 0
        while i < len(text) and text[i] not in "{;":
            i += 1
        if i >= len(text) or text[i] == ";":
            continue  # forward declaration
        open_brace = i
        depth = 0
        nearest = 0
        while i < len(text):
            ch = text[i]
            if ch in ('"', "'"):
                quote = ch
                i += 1
                while i < len(text):
                    if text[i] == "\\":
                        i += 2
                        continue
                    if text[i] == quote:
                        break
                    i += 1
            elif ch == "{":
                depth += 1
                if depth == 1:
                    nearest = i
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return (nearest + 1, i)
            i += 1
    return None


def normalise_body(body):
    """Collapse whitespace, keep literals, map the two session class names."""
    s = body
    s = s.replace(WINDOWS_CLASS, "SESSION").replace(ANDROID_CLASS, "SESSION")
    s = re.sub(r"\s+", " ", s)
    return s.strip()


def split_top_level(text):
    """Split on commas at depth 0 (parens/brackets/angles ignored for angles)."""
    parts = []
    depth = 0
    current = []
    i = 0
    while i < len(text):
        ch = text[i]
        if ch in ('"', "'"):
            quote = ch
            current.append(ch)
            i += 1
            while i < len(text):
                current.append(text[i])
                if text[i] == "\\" and i + 1 < len(text):
                    current.append(text[i + 1])
                    i += 2
                    continue
                if text[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if ch in "([{<":
            depth += 1
        elif ch in ")]}>":
            depth -= 1
        if ch == "," and depth == 0:
            parts.append("".join(current))
            current = []
        else:
            current.append(ch)
        i += 1
    if "".join(current).strip():
        parts.append("".join(current))
    return parts


def method_key(name, params, nested_prefix):
    """Key = [Nested::]name/arity; params unused beyond arity today."""
    arity = len([p for p in split_top_level(params) if p.strip()])
    key = "%s/%d" % (name, arity)
    if nested_prefix:
        key = nested_prefix + "::" + key
    return key


FUNC_HEADER = re.compile(
    r"^(?P<prefix>.*?)\b(?P<name>[A-Za-z_][A-Za-z0-9_:~]*)\s*\((?P<params>[^()]*(?:\([^()]*\)[^()]*)*)\)"
    r"\s*(?P<qual>const|noexcept|override|final|volatile|&\s*|&&\s*|=\s*0|\bnoexcept\s*\([^()]*\)|\s)*$",
    re.S,
)

CLASS_HEADER = re.compile(r"^(?:template\s*<[^>]*>\s*)?(?:class|struct)\s+(?P<name>[A-Za-z_][A-Za-z0-9_]*)\b")


def collect_methods(body, prefix, out, lines_base=0, text_offsets=None):
    """Walk a class body's top-level statements; recurse into nested classes.

    `out` is a dict key -> (normalised_body, line_count, first_line_number).
    Line numbers are absolute when `text` is supplied via text_offsets.
    """
    i = 0
    n = len(body)
    stmt_start = 0
    while i < n:
        ch = body[i]
        if ch in ('"', "'"):
            quote = ch
            i += 1
            while i < n:
                if body[i] == "\\":
                    i += 2
                    continue
                if body[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if ch == ";":
            stmt_start = i + 1
            i += 1
            continue
        if ch == "{":
            # find matching brace
            depth = 0
            j = i
            while j < n:
                c2 = body[j]
                if c2 in ('"', "'"):
                    quote = c2
                    j += 1
                    while j < n:
                        if body[j] == "\\":
                            j += 2
                            continue
                        if body[j] == quote:
                            j += 1
                            break
                        j += 1
                    continue
                if c2 == "{":
                    depth += 1
                elif c2 == "}":
                    depth -= 1
                    if depth == 0:
                        break
                j += 1
            header = body[stmt_start:i].strip()
            block = body[i + 1:j]
            # nested class / struct?
            cm = CLASS_HEADER.match(header)
            if cm and "(" not in header.split(":")[0] and "=" not in header:
                nested_prefix = (prefix + "::" if prefix else "") + cm.group("name")
                collect_methods(block, nested_prefix, out)
            else:
                fm = FUNC_HEADER.match(header) if header else None
                if fm and "(" in header:
                    name = fm.group("name").split("::")[-1]
                    if "::" in fm.group("name"):
                        # out-of-line definition: keep the qualified name
                        name = fm.group("name")
                    key = method_key(name, fm.group("params"), prefix)
                    norm = normalise_body(block)
                    line_count = block.count("\n") + 1
                    out.setdefault(key, []).append((norm, line_count))
            stmt_start = j + 1
            i = j + 1
            continue
        i += 1


def parse_session(path, class_name):
    """Return dict key -> list of (normalised_body, line_count)."""
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        raw = fh.read()
    text = strip_comments(raw)
    span = find_class_body(text, class_name)
    if span is None:
        return None
    body = text[span[0]:span[1]]
    out = {}
    collect_methods(body, "", out)
    return out


def compare(windows_path, android_path):
    """Return (report dict). Raises SystemExit(2) on a parse sanity failure."""
    win = parse_session(windows_path, WINDOWS_CLASS)
    andr = parse_session(android_path, ANDROID_CLASS)
    if win is None:
        sys.stderr.write("shell_twin_parity: class %s not found in %s\n" % (WINDOWS_CLASS, windows_path))
        sys.exit(2)
    if andr is None:
        sys.stderr.write("shell_twin_parity: class %s not found in %s\n" % (ANDROID_CLASS, android_path))
        sys.exit(2)
    if not win or not andr:
        sys.stderr.write("shell_twin_parity: no methods parsed (windows %d, android %d)\n" % (len(win), len(andr)))
        sys.exit(2)

    def entry(d, key):
        lst = d[key]
        return lst[0]

    win_keys = set(win)
    andr_keys = set(andr)
    shared = sorted(win_keys & andr_keys)

    if len(shared) < MIN_SHARED_PAIRS:
        sys.stderr.write("shell_twin_parity: only %d shared method pairs (expected at least %d) - parse is broken\n"
                         % (len(shared), MIN_SHARED_PAIRS))
        sys.exit(2)

    identical = []
    drifted = []
    for key in shared:
        wnorm, wlines = entry(win, key)
        anorm, alines = entry(andr, key)
        if wnorm == anorm:
            identical.append((key, wlines))
        else:
            ratio = difflib.SequenceMatcher(None, wnorm, anorm).ratio()
            drifted.append((key, ratio, wlines, alines))

    identical_lines = sum(lines for _, lines in identical)

    # rule 3: no re-forking of extracted methods
    re_forked = []
    for key in list(win_keys) + list(andr_keys):
        base = key.split("/")[0]
        short = base.split("::")[-1]
        if short in EXTRACTED_TO_UI:
            re_forked.append((short, "windows" if key in win_keys else "android"))
    re_forked = sorted(set(re_forked))

    return {
        "shared": shared,
        "identical": identical,
        "drifted": drifted,
        "identical_lines": identical_lines,
        "re_forked": re_forked,
        "windows_only": sorted(win_keys - andr_keys),
        "android_only": sorted(andr_keys - win_keys),
        "win": win,
        "andr": andr,
        "drifted_lookup": {k: (r, wl, al) for k, r, wl, al in drifted},
    }


def unlisted_drift(report):
    return [d for d in report["drifted"] if d[0] not in INTENTIONAL_DIFFERENCES]


def check(windows_path, android_path, verbose=False):
    report = compare(windows_path, android_path)
    failed = False

    unlisted = unlisted_drift(report)
    if unlisted:
        failed = True
        print("FAIL shell_twin_parity: %d drifted shell twin pair(s) not in INTENTIONAL_DIFFERENCES:" % len(unlisted))
        for key, ratio, wl, al in unlisted:
            print("  - %s (similarity %.3f, windows %d lines, android %d lines)" % (key, ratio, wl, al))
        for key, ratio, wl, al in unlisted:
            wnorm = report["win"][key][0][0]
            anorm = report["andr"][key][0][0]
            print("--- %s (windows -> android)" % key)
            for line in difflib.unified_diff(wnorm.split(" "), anorm.split(" "), lineterm="", n=3):
                print("  " + line)

    if report["identical_lines"] > RATCHET_MAX_IDENTICAL_LINES:
        failed = True
        print("FAIL shell_twin_parity: identical twin lines %d exceed the ratchet ceiling %d "
              "(move new logic into ui/ or lower nothing - the ratchet only goes down)"
              % (report["identical_lines"], RATCHET_MAX_IDENTICAL_LINES))

    if report["re_forked"]:
        failed = True
        print("FAIL shell_twin_parity: method(s) listed in EXTRACTED_TO_UI are defined in a shell again:")
        for name, side in report["re_forked"]:
            print("  - %s (%s)" % (name, side))

    if verbose:
        print("shared pairs: %d | identical: %d (%d windows lines) | drifted: %d | unlisted: %d"
              % (len(report["shared"]), len(report["identical"]), report["identical_lines"],
                 len(report["drifted"]), len(unlisted)))
        for key, ratio, wl, al in sorted(report["drifted"], key=lambda d: d[1]):
            mark = "allowed" if key in INTENTIONAL_DIFFERENCES else "UNLISTED"
            print("  drifted %-46s ratio %.3f  w%d/a%d  [%s]" % (key, ratio, wl, al, mark))
        print("windows only: %s" % ", ".join(report["windows_only"]))
        print("android only: %s" % ", ".join(report["android_only"]))
        print("identical pairs:")
        for key, lines in report["identical"]:
            print("  %-46s %4d lines" % (key, lines))

    if failed:
        return 1
    print("shell_twin_parity: OK (%d shared pairs, %d identical = %d windows lines, %d documented differences)"
          % (len(report["shared"]), len(report["identical"]), report["identical_lines"], len(report["drifted"])))
    return 0


# ---------------------------------------------------------------------------
# Self-test (three embedded snippets; run by hand when the parser changes).
# ---------------------------------------------------------------------------

SELF_TEST_A = """
class UiSession {
    int helper (int a) { return a + 1; }
    void oneLine() override { doIt(); }
};
"""

SELF_TEST_B = """
class PadSession {
    int helper (int a) { return a + 1; }
    void oneLine() override { doIt(); }
};
"""

SELF_TEST_B_DRIFT = """
class PadSession {
    int helper (int a) { return a + 2; }
    void oneLine() override { doIt(); }
};
"""


def self_test():
    import contextlib
    import io
    import tempfile
    import os

    global INTENTIONAL_DIFFERENCES, RATCHET_MAX_IDENTICAL_LINES, MIN_SHARED_PAIRS

    def quiet_check(w, b):
        with contextlib.redirect_stdout(io.StringIO()):
            return check(w, b)
    saved = (dict(INTENTIONAL_DIFFERENCES), RATCHET_MAX_IDENTICAL_LINES, MIN_SHARED_PAIRS)
    ok = True

    def write(tmp, name, text):
        p = os.path.join(tmp, name)
        with open(p, "w", encoding="utf-8") as fh:
            fh.write(text)
        return p

    with tempfile.TemporaryDirectory() as tmp:
        wa = write(tmp, "a.cpp", SELF_TEST_A)
        ba = write(tmp, "b.cpp", SELF_TEST_B)
        bb = write(tmp, "b_drift.cpp", SELF_TEST_B_DRIFT)
        missing = write(tmp, "none.cpp", "class Other { void x() {} };")

        INTENTIONAL_DIFFERENCES = {}
        RATCHET_MAX_IDENTICAL_LINES = 100
        MIN_SHARED_PAIRS = 1

        if quiet_check(wa, ba) != 0:
            print("self-test FAIL: identical pair should pass")
            ok = False
        if quiet_check(wa, bb) != 1:
            print("self-test FAIL: drifting pair should fail")
            ok = False
        INTENTIONAL_DIFFERENCES = {"helper/1": "self-test reason"}
        if quiet_check(wa, bb) != 0:
            print("self-test FAIL: documented drift should pass")
            ok = False
        INTENTIONAL_DIFFERENCES = {}
        RATCHET_MAX_IDENTICAL_LINES = 1
        if quiet_check(wa, ba) != 1:
            print("self-test FAIL: ratchet overrun should fail")
            ok = False
        RATCHET_MAX_IDENTICAL_LINES = 100
        MIN_SHARED_PAIRS = 50
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                check(wa, ba)
            print("self-test FAIL: too few pairs should exit 2")
            ok = False
        except SystemExit as exc:
            if exc.code != 2:
                print("self-test FAIL: too few pairs exited %r" % (exc.code,))
                ok = False
        MIN_SHARED_PAIRS = 1
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                check(wa, missing)
            print("self-test FAIL: missing class should exit 2")
            ok = False
        except SystemExit as exc:
            if exc.code != 2:
                print("self-test FAIL: missing class exited %r" % (exc.code,))
                ok = False

    INTENTIONAL_DIFFERENCES, RATCHET_MAX_IDENTICAL_LINES, MIN_SHARED_PAIRS = saved
    print("shell_twin_parity self-test: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


def main():
    parser = argparse.ArgumentParser(description="Shell-twin parity check (Epic 1 retro A13)")
    parser.add_argument("--windows", default="shells/windows/main.cpp")
    parser.add_argument("--android", default="shells/android/AndroidShell.cpp")
    parser.add_argument("--verbose", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    return check(args.windows, args.android, args.verbose)


if __name__ == "__main__":
    sys.exit(main())
