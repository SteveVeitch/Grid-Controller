#!/usr/bin/env python3
"""Story 23 - the user manual generator and checker.

One authored source (docs/manual/GridController-User-Manual.md, a strict
markdown subset, ASCII only) is turned into:

  * ManualContent.cpp  - the compiled content the shared ui/ overlay renders
                         (both shells get identical text, no asset plumbing);
  * GridController-User-Manual.html - the standalone release page.

Validation runs in every mode and fails non-zero naming file and line:

  * ASCII only (tab, LF, printable 0x20-0x7E);
  * chapter numbering 1..N in order; every chapter/section has a block;
  * every one of the seven tab names appears as a whole word in a chapter title;
  * every **NAME** control label appears as a word-bounded literal in ui/*.h or
    ui/*.cpp, or matches an exact run-time-built label pattern;
  * every ALL-CAPS control label painted by ui/ appears in the master (a new
    feature's label cannot ship undocumented; non-controls go in the reasoned
    NON_MANUAL_UI_LITERALS allow-list);
  * balanced ** markers.

--check regenerates the C++ in memory and byte-compares it with the built
file, so the compiled content can never drift from the master.

Python 3 standard library only.
"""

import argparse
import html
import re
import sys
from pathlib import Path

TAB_NAMES = ("Perform", "Steps", "Mix", "Program", "Session", "Arrange", "Library")

# Control labels the paint code builds at run time (never a whole literal), as
# exact patterns: "B" + 0..7, "G" + group number, etc. Anything that is a plain
# literal in ui/ is found by the literal scan instead. Kept deliberately tight -
# a misspelt label must fail, so no loose single-letter prefixes.
RUNTIME_LABEL_PATTERNS = (
    r"^B[0-7]$",                        # Steps bank row ("B" + number)
    r"^Bank [0-7]$",                    # Perform bank row ("Bank " + number)
    r"^G\d+$",                          # choke / mute group chip ("G" + number)
    r"^L\d+$",                          # drum layer row ("L" + number)
    r"^Z\d+$",                          # melodic zone row ("Z" + number)
    r"^Soft 50$",                       # the three capture tier labels
    r"^Medium 90$",
    r"^Hard 120$",
    r"^\+ Add zone \(up to \d+\)$",     # melodic add-zone row
)

WORD_CHARS = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")

# Technical UI string literals that are never manual content. Kept short and
# each entry needs a reason: a NEW user-facing label must be written into the
# manual master, so this list is the deliberate escape hatch for non-controls.
NON_MANUAL_UI_LITERALS = {
    "MIC DISABLED: ",   # capture-card refusal prefix; the visible reason follows it
    "OVERWRITE BANK ",  # preset confirm title built at run time ("OVERWRITE BANK " + bank + "?"); the manual documents OVERWRITE
    "NOTE:",            # the callout prefix painted by ManualPane itself
}

LABEL_CHARS = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 :.,-><%/()?+_")


def cpp_string_literals(path):
    """Every double-quoted literal in a C++ file, ignoring comments and char
    literals (so a comment that mentions PROB 100% is not a painted label)."""
    text = Path(path).read_text(encoding="utf-8", errors="replace")
    literals = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            while i < n and text[i] != "\n":
                i += 1
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            i += 2
            while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                i += 1
            i += 2
        elif c == '"':
            i += 1
            buf = []
            while i < n and text[i] != '"':
                if text[i] == "\\" and i + 1 < n:
                    buf.append(text[i + 1])
                    i += 2
                else:
                    buf.append(text[i])
                    i += 1
            i += 1
            literals.append("".join(buf))
        elif c == "'":
            i += 1
            while i < n and text[i] != "'":
                i += 2 if text[i] == "\\" else 1
            i += 1
        else:
            i += 1
    return literals


def looks_like_control_label(literal):
    """An ALL-CAPS display literal (e.g. 'IMPORT', 'LEN FULL', 'BT route' is not
    one because it has lowercase letters)."""
    if len(literal.strip()) < 2:
        return False
    if any(ch not in LABEL_CHARS for ch in literal):
        return False
    if not any(ch.isupper() for ch in literal):
        return False
    return any(literal[i].isupper() and literal[i + 1].isupper() for i in range(len(literal) - 1))


def audit_ui_labels(ui_dir, manual_text):
    """Control labels painted by ui/ that the manual never mentions. A new
    feature's labels must be documented in the master; anything genuinely not
    user-facing belongs in NON_MANUAL_UI_LITERALS with a reason."""
    missing = set()
    for path in sorted(Path(ui_dir).glob("*.h")) + sorted(Path(ui_dir).glob("*.cpp")):
        for literal in cpp_string_literals(path):
            if literal in NON_MANUAL_UI_LITERALS:
                continue
            if not looks_like_control_label(literal):
                continue
            if literal.strip() in manual_text:
                continue
            missing.add(literal.strip())
    return sorted(missing)


def contains_as_words(token, literal):
    """True when `token` appears in `literal` bounded by non-word characters
    (so 'Play' does not match inside 'Playback')."""
    start = 0
    while True:
        index = literal.find(token, start)
        if index < 0:
            return False
        left_ok = index == 0 or literal[index - 1] not in WORD_CHARS
        end = index + len(token)
        right_ok = end >= len(literal) or literal[end] not in WORD_CHARS
        if left_ok and right_ok:
            return True
        start = index + 1

KIND_CPP = {
    "paragraph": "BlockKind::paragraph",
    "bullet": "BlockKind::bullet",
    "callout": "BlockKind::callout",
}


class ManualError(Exception):
    pass


class Block:
    def __init__(self, kind, text, line):
        self.kind = kind
        self.text = text
        self.line = line


class Section:
    def __init__(self, title, line):
        self.title = title
        self.line = line
        self.blocks = []


class Chapter:
    def __init__(self, title, number, line):
        self.title = title
        self.number = number
        self.line = line
        self.sections = []
        self.blocks = []   # chapter-level blocks are refused by validate (sections own blocks)


def fail(source, line, message):
    raise ManualError(f"{source}:{line}: {message}")


def read_source(path):
    raw = path.read_bytes()
    for index, byte in enumerate(raw):
        if byte not in (0x09, 0x0A, 0x20) and not (0x20 <= byte <= 0x7E):
            line = raw[:index].count(b"\n") + 1
            raise ManualError(
                f"{path}:{line}: non-ASCII byte 0x{byte:02x} (display strings are ASCII only)"
            )
    return raw.decode("ascii")


def parse(source_path, text):
    chapters = []
    chapter = None
    section = None
    paragraph = []      # list of (lineNo, text)
    callout = []        # list of (lineNo, text)

    def flush_paragraph():
        nonlocal paragraph
        if paragraph:
            joined = " ".join(part for _, part in paragraph)
            target = section if section is not None else chapter
            if target is None:
                fail(source_path, paragraph[0][0], "paragraph before the first chapter")
            target.blocks.append(Block("paragraph", joined, paragraph[0][0]))
            paragraph = []

    def flush_callout():
        nonlocal callout
        if callout:
            joined = " ".join(part for _, part in callout)
            target = section if section is not None else chapter
            if target is None:
                fail(source_path, callout[0][0], "callout before the first chapter")
            target.blocks.append(Block("callout", joined, callout[0][0]))
            callout = []

    def flush_all():
        flush_paragraph()
        flush_callout()

    for line_no, raw_line in enumerate(text.split("\n"), start=1):
        line = raw_line.rstrip()
        if line == "":
            flush_all()
            continue
        if line.startswith("# "):
            flush_all()
            title = line[2:].strip()
            match = re.match(r"^(\d+)\.\s+(.+)$", title)
            if not match:
                fail(source_path, line_no, "chapter title must be 'N. Title'")
            number = int(match.group(1))
            expected = len(chapters) + 1
            if number != expected:
                fail(source_path, line_no, f"chapter number {number} out of order (expected {expected})")
            chapter = Chapter(title, number, line_no)
            section = None
            chapters.append(chapter)
            continue
        if line.startswith("## "):
            flush_all()
            if chapter is None:
                fail(source_path, line_no, "section before the first chapter")
            section = Section(line[3:].strip(), line_no)
            chapter.sections.append(section)
            continue
        if line.startswith("- "):
            flush_all()
            target = section if section is not None else chapter
            if target is None:
                fail(source_path, line_no, "bullet before the first chapter")
            target.blocks.append(Block("bullet", line[2:].strip(), line_no))
            continue
        if line.startswith("> "):
            flush_paragraph()
            callout.append((line_no, line[2:].strip()))
            continue
        if line.startswith(">"):
            flush_paragraph()
            callout.append((line_no, line[1:].strip()))
            continue
        if line.startswith("#") or line[:1] in ("`", "|", " ") or line.startswith("* "):
            fail(source_path, line_no, f"unsupported markdown line: {line[:40]!r}")
        flush_callout()
        paragraph.append((line_no, line.strip()))

    flush_all()
    if not chapters:
        fail(source_path, 1, "no chapters found")
    return chapters


def collect_ui_literals(ui_dir):
    literals = []
    literal_re = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
    for path in sorted(Path(ui_dir).glob("*.h")) + sorted(Path(ui_dir).glob("*.cpp")):
        content = path.read_text(encoding="utf-8", errors="replace")
        literals.extend(literal_re.findall(content))
    return literals


def validate(source_path, chapters, ui_dir):
    # Every chapter and section needs real content.
    for chapter in chapters:
        if chapter.blocks:
            fail(
                source_path,
                chapter.blocks[0].line,
                f"chapter '{chapter.title}' has text outside a section (add a '## ' heading first)",
            )
        if not chapter.sections:
            fail(source_path, chapter.line, f"chapter '{chapter.title}' has no sections")
        if not chapter.title:
            fail(source_path, chapter.line, "empty chapter title")
        for section in chapter.sections:
            if not section.title:
                fail(source_path, section.line, "empty section title")
            if not section.blocks:
                fail(source_path, section.line, f"section '{section.title}' has no blocks")

    literals = collect_ui_literals(ui_dir)
    label_re = re.compile(r"\*\*(.+?)\*\*")

    for chapter in chapters:
        for section in chapter.sections:
            for block in section.blocks:
                if not block.text.strip():
                    fail(source_path, block.line, "empty block")
                if block.text.count("**") % 2 != 0:
                    fail(source_path, block.line, "unbalanced ** markers")
                for token in label_re.findall(block.text):
                    if "*" in token or token.strip() == "":
                        fail(source_path, block.line, f"bad control label token {token!r}")
                    if any(contains_as_words(token, lit) for lit in literals):
                        continue
                    if any(re.match(pattern, token) for pattern in RUNTIME_LABEL_PATTERNS):
                        continue
                    fail(
                        source_path,
                        block.line,
                        f"control label '{token}' is not a literal in ui/ (a painted name changed?)",
                    )

    titles = "\n".join(chapter.title for chapter in chapters)
    for tab in TAB_NAMES:
        if not re.search(r"\b" + re.escape(tab) + r"\b", titles):
            fail(source_path, 1, f"no chapter title names the tab '{tab}'")

    # Every ALL-CAPS control label painted by ui/ must be documented in the
    # master: a new feature's label cannot ship without manual wording. (The
    # manual is authored here; a label that is genuinely internal goes in the
    # script's NON_MANUAL_UI_LITERALS allow-list with a reason.)
    plain_manual = "\n".join(
        block.text
        for chapter in chapters
        for section in chapter.sections
        for block in section.blocks
    )
    uncovered = audit_ui_labels(ui_dir, plain_manual)
    if uncovered:
        listing = ", ".join(repr(label) for label in uncovered)
        fail(
            source_path,
            1,
            "ui/ paints control label(s) the manual does not document: "
            f"{listing}. Add them to docs/manual/GridController-User-Manual.md "
            "(the generated content must stay in step with the app), or add a "
            "reasoned entry to NON_MANUAL_UI_LITERALS in scripts/generate_manual.py "
            "for a literal that is never user-facing.",
        )


def cpp_escape(text):
    return text.replace("\\", "\\\\").replace('"', '\\"')


def generate_cpp(chapters, version):
    out = []
    out.append("// generated from docs/manual/GridController-User-Manual.md - do not edit")
    out.append("// Story 23: the compiled user manual content (see scripts/generate_manual.py).")
    out.append('#include "ui/ManualContent.h"')
    out.append("")
    out.append("namespace gc::ui::manual")
    out.append("{")
    for ci, chapter in enumerate(chapters):
        for si, section in enumerate(chapter.sections):
            name = f"chapter{ci}Section{si}"
            out.append(f"const Block {name}[] = {{")
            for block in section.blocks:
                out.append(
                    f'    {{ {KIND_CPP[block.kind]}, "{cpp_escape(block.text)}" }},'
                )
            out.append("};")
        out.append(f"const Section chapter{ci}Sections[] = {{")
        for si, section in enumerate(chapter.sections):
            out.append(
                f'    {{ "{cpp_escape(section.title)}", chapter{ci}Section{si}, '
                f"std::size_t {{ {len(section.blocks)} }} }},"
            )
        out.append("};")
    out.append("const Chapter chapters[] = {")
    for ci, chapter in enumerate(chapters):
        out.append(
            f'    {{ "{cpp_escape(chapter.title)}", chapter{ci}Sections, '
            f"std::size_t {{ {len(chapter.sections)} }} }},"
        )
    out.append("};")
    out.append("")
    out.append("const Content& content() noexcept")
    out.append("{")
    out.append(
        f'    static const Content c {{ chapters, std::size_t {{ {len(chapters)} }}, '
        f'"{cpp_escape(version)}" }};'
    )
    out.append("    return c;")
    out.append("}")
    out.append("} // namespace gc::ui::manual")
    out.append("")
    return "\n".join(out)


def html_inline(text):
    parts = text.split("**")
    out = []
    for index, part in enumerate(parts):
        escaped = html.escape(part, quote=False)
        if index % 2 == 1:
            out.append(f"<strong>{escaped}</strong>")
        else:
            out.append(escaped)
    return "".join(out)


def generate_html(chapters, version):
    lines = []
    lines.append("<!DOCTYPE html>")
    lines.append('<html lang="en">')
    lines.append("<head>")
    lines.append('<meta charset="utf-8">')
    lines.append(
        '<meta name="viewport" content="width=device-width, initial-scale=1">'
    )
    lines.append(
        f'<meta name="generator" content="Grid Controller user manual generator v{html.escape(version)}">'
    )
    lines.append(f"<title>Grid Controller User Manual v{html.escape(version)}</title>")
    lines.append("<style>")
    lines.append(
        "body{font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;"
        "background:#101418;color:#e8ecf2;max-width:860px;margin:0 auto;padding:24px 20px 64px;line-height:1.5}"
    )
    lines.append("h1{font-size:1.7em;margin:2em 0 0.4em;border-bottom:2px solid #ffb454;padding-bottom:6px;color:#ffb454}")
    lines.append("h2{font-size:1.2em;margin:1.4em 0 0.4em;color:#ffd27a}")
    lines.append("p{margin:0.5em 0}")
    lines.append("ul{margin:0.4em 0 0.8em;padding-left:1.4em}")
    lines.append("li{margin:0.3em 0}")
    lines.append("strong{color:#ffb454}")
    lines.append(".callout{background:#1d222a;border-left:4px solid #8a94a2;padding:8px 12px;margin:0.8em 0;border-radius:3px}")
    lines.append(".callout strong:first-child{color:#ff6f61}")
    lines.append("nav.toc{background:#181c22;border:1px solid #2a313b;border-radius:4px;padding:12px 18px;margin:20px 0}")
    lines.append("nav.toc ol{margin:6px 0 0;padding-left:1.4em}")
    lines.append("nav.toc a{color:#e8ecf2;text-decoration:none}")
    lines.append("nav.toc a:hover{color:#ffb454}")
    lines.append("header.title p{color:#8a94a2}")
    lines.append("@media print{body{background:#fff;color:#111;max-width:none}strong{color:#111}h1{color:#111;border-color:#111}.callout{background:#f3f3f3}.callout strong:first-child{color:#111}nav.toc{background:#fff}nav.toc a{color:#111}}")
    lines.append("</style>")
    lines.append("</head>")
    lines.append("<body>")
    lines.append('<header class="title">')
    lines.append("<h1>Grid Controller User Manual</h1>")
    lines.append(
        f"<p>Version {html.escape(version)} - every feature in the app, one chapter per tab.</p>"
    )
    lines.append("</header>")
    lines.append('<nav class="toc" aria-label="Contents"><strong>Contents</strong><ol>')
    for ci, chapter in enumerate(chapters):
        lines.append(
            f'<li><a href="#chapter-{ci + 1}">{html.escape(chapter.title)}</a></li>'
        )
    lines.append("</ol></nav>")
    for ci, chapter in enumerate(chapters):
        lines.append(f'<section id="chapter-{ci + 1}">')
        lines.append(f"<h1>{html.escape(chapter.title)}</h1>")
        for section in chapter.sections:
            lines.append(f"<h2>{html.escape(section.title)}</h2>")
            bullets_open = False
            for block in section.blocks:
                if block.kind == "bullet":
                    if not bullets_open:
                        lines.append("<ul>")
                        bullets_open = True
                    lines.append(f"<li>{html_inline(block.text)}</li>")
                    continue
                if bullets_open:
                    lines.append("</ul>")
                    bullets_open = False
                if block.kind == "callout":
                    lines.append(
                        f'<div class="callout"><strong>NOTE:</strong> {html_inline(block.text)}</div>'
                    )
                else:
                    lines.append(f"<p>{html_inline(block.text)}</p>")
            if bullets_open:
                lines.append("</ul>")
        lines.append("</section>")
    lines.append("</body>")
    lines.append("</html>")
    lines.append("")
    return "\n".join(lines)


def main(argv):
    parser = argparse.ArgumentParser(description="Generate the Grid Controller user manual.")
    parser.add_argument("--source", required=True)
    parser.add_argument("--ui-dir", required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--cpp")
    parser.add_argument("--html")
    parser.add_argument("--check")
    args = parser.parse_args(argv)

    source_path = Path(args.source)
    try:
        text = read_source(source_path)
        chapters = parse(source_path, text)
        validate(source_path, chapters, args.ui_dir)
    except ManualError as error:
        print(f"generate_manual: {error}", file=sys.stderr)
        return 1

    cpp_text = generate_cpp(chapters, args.version)

    if args.check:
        try:
            built = Path(args.check).read_bytes()
        except OSError as error:
            print(f"generate_manual: cannot read {args.check}: {error}", file=sys.stderr)
            return 2
        if built != cpp_text.encode("ascii"):
            print(
                f"generate_manual: {args.check} does not match the master {source_path}",
                file=sys.stderr,
            )
            return 2

    if args.cpp:
        Path(args.cpp).parent.mkdir(parents=True, exist_ok=True)
        Path(args.cpp).write_bytes(cpp_text.encode("ascii"))
    if args.html:
        html_text = generate_html(chapters, args.version)
        Path(args.html).parent.mkdir(parents=True, exist_ok=True)
        Path(args.html).write_bytes(html_text.encode("ascii"))
    if not (args.check or args.cpp or args.html):
        print("generate_manual: nothing to do (give --cpp, --html or --check)", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
