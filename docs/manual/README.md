# User manual - authoring rules

`GridController-User-Manual.md` is the **one authored master** of the user manual.
The build generates everything else from it; never edit generated files:

- `build/ui/manual/ManualContent.cpp` (compiled into `gc_ui`, identical on Windows and Fold7) - regenerated on every build.
- `build/ui/manual/GridController-User-Manual.html` (staged into `dist/` by `scripts/stage-manual.ps1`).

## The currency rule

**A change that adds, removes, renames, moves or alters a user-facing feature ships
with its manual update in the same commit.** That includes:

- a control or its label (button, cell, chip, card, drawer, overlay);
- a gesture (tap, hold, drag, pinch) or a flow;
- a default, range, limit or refusal message;
- a confirmation or a warning text;
- a feature removed or renamed - grep the master for the old wording and fix every mention;
- the version number when it changes (it comes from `PROJECT_VERSION`, not the master).

Feature code without manual wording is an incomplete change.

## What the generator enforces

`scripts/generate_manual.py` runs on every build and in `manual_source_check`
(ctest), and fails when:

- any byte is non-ASCII (no curly quotes, dashes, arrows - write `-`, `->`, 44 dp);
- a chapter is unnumbered/out of order, or a chapter/section has no text;
- a chapter title does not name one of the seven tabs;
- a `**NAME**` control label is not a word-bounded literal in `ui/*.h` / `ui/*.cpp`
  (or one of the exact runtime-label patterns in the script);
- **an ALL-CAPS control label painted by `ui/` is not mentioned anywhere in the master**
  (a new label cannot ship undocumented - write it into the master, or add a
  reasoned entry to `NON_MANUAL_UI_LITERALS` in the script if it is genuinely
  never user-facing);
- the built `ManualContent.cpp` drifts from the master (`--check`).

The generator does NOT prove the prose is true. The QA pass spot-checks changed
manual claims against the paint/gesture code.

## Push guard

`.githooks/pre-push` (enable once per clone: `git config core.hooksPath .githooks`) refuses a push that changes code under `ui/`, `core/` or `shells/` without also changing `GridController-User-Manual.md` - unless a commit message in the push carries `[no-manual]` (a change that is genuinely not user-facing: a refactor, a test-only fix). It also runs the generator validation before the push goes out, so an undocumented ALL-CAPS label or a stale `**NAME**` label cannot be pushed. `SKIP_MANUAL_HOOK=1 git push ...` bypasses it in an emergency.

## Format (strict markdown subset)

| Line | Meaning |
|---|---|
| `# N. Title` | Chapter (numbered 1..N in order; one per tab is chapters 3-9). |
| `## Title` | Section inside the current chapter. Every block must be inside a section. |
| `- text` | Bullet (one line = one bullet). |
| `> text` | Callout (consecutive `>` lines join). Rendered with a `NOTE:` prefix. |
| blank line | Block separator. |
| anything else | Paragraph; consecutive lines join with one space. |
| `**NAME**` | A painted control name, exactly as the app draws it (checked against `ui/`). |

No links, tables, code blocks, nested lists or italics. ASCII only.

## Writing rules

- Button names exactly as painted, in `**NAME**`; capitals where the app uses
  capitals (transport buttons are `**Play**`, `**Rec**`; pane cells are
  `**IMPORT**`, `**PRESET**`). Values built at run time (bank numbers, group
  names, `LEN 90%`) are written in plain text or as the matching `**NAME**` form.
- Short paragraphs, concrete gestures ("Tap **IMPORT**", "Drag the level cell up"),
  one idea per bullet.
- State the default, the range and the limit where the app has one.
- A callout (`>`) for anything destructive or refused by design (the generator
  renders it with `NOTE:`).

## Checking locally

```
python scripts/generate_manual.py --source docs/manual/GridController-User-Manual.md \
    --ui-dir ui --version 1.0.1 --cpp "$env:TEMP\mc.cpp" --html "$env:TEMP\mc.html"
```

`build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` runs the same
validation plus `manual_source_check` (byte-compare against the built content).

## Adding a chapter

Chapter numbers are part of the title text (`# 16. Title`). After adding one,
check `ui-framework.md` section 3's inventory and the controls glossary
(chapter 15) still read correctly, and run the tests - the tab-coverage check
requires each of Perform, Steps, Mix, Program, Session, Arrange, Library to
appear as a word in some chapter title.
