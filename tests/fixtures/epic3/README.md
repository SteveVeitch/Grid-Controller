# Epic 3 pre-cutover behaviour fixtures (story 40)

Recorded with the toolkit still linked, at commit `e944b89` (the last commit
before Epic 3 starts), by the story-40 capture tool (target
`gc_capture_epic3`, deleted in story 50). These files are the **expected
outputs** the Epic 3 replacements (stories 42-46) must reproduce. They are
committed data, not a ctest; the gate is 5/5 from story 50.

## Regenerate

The capture tool exists only in history. From the repository root with a
scratch worktree at `e944b89` (or the last commit touching the capture tool),
Windows Release build:

```
git worktree add <dir> e944b89
cd <dir>
build-windows.bat
build\tests\gc_capture_epic3.exe tests\fixtures\epic3
```

The capture tool is built from the still-linked toolkit. For a scratch
worktree at `e944b89` (before the tool existed), copy the capture tool and the
`gc_capture_epic3` target block from the story-40 `tests/CMakeLists.txt` into
it and run the same command. Two consecutive runs into empty directories must
give byte-identical files (AC3, verified). The tool does not delete files
already present in the output directory: regenerate into an empty directory.

Clean-room rule: every replacement is written from these fixtures and a
behavioural description; no toolkit source or header is copied into the
repository.

Note (story 43): from story 43 the in-tree JSON writer is gc::Json (byte-identical on these fixtures). Regenerating the JSON fixtures now would exercise gc::Json rather than record the toolkit; the `json/*.json` bytes committed here were captured at e944b89 and stay the truth.

Note (story 44): the capture tool still records the toolkit's behaviour for zip/XML and for its SHA-256 and resampler (and is linked against those toolkit modules directly now that gc_core links none), but its audio capture calls the in-tree guarded decode, which from story 44 uses the own WAV/AIFF/MP3 readers. The `audio/*` fixtures were captured at e944b89 and stay the truth (the own readers/resampler reproduce them bit for bit; the MP3 recording is all zeros and minimp3 matches it exactly). The tool is deleted in story 50.

## Sets

| Folder | Contents | Used by |
|---|---|---|
| `text/formatting.tsv` | `key<TAB>value`: integer and double `String` text (default, 0/2/17 decimal places, scientific), `String::formatted` specifiers the project uses, `toHexString` of integers and bytes | story 42 |
| `text/hashing.tsv` | `key<TAB>hashCode64<TAB>hashCode`: the string hashes the autosave name and test containers use (empty, ASCII, paths, UTF-8, control characters, long input) | story 42 |
| `text/paths.tsv` | `key<TAB>value`: the Windows lexical path text (`getFullPathName`, `getChildFile`, `getSiblingFile`, `getParentDirectory`, `getFileName`, `getFileNameWithoutExtension`) over drive, UNC, mixed separator, `.`/`..`, trailing separator and empty-child shapes | story 42 |
| `json/vars-one-line.json`, `json/vars-indented.json`, `json/scalars.tsv` | JSON writer bytes (one-line and indented) over nested objects, arrays, escapes, control characters and raw UTF-8; top-level scalar and array shapes | story 43 |
| `json/container-pushes.json`, `json/container-pushes-indented.json`, `json/container-after-undo.json` | The v12 project container of a fixture project after five commands (tempo, capture tier, pattern length, swing, quantise) and after one undo (so both undo and redo history entries are recorded) | story 43 |
| `sha256/digests.tsv` | SHA-256 hex digests: empty, short, NIST vectors, block-boundary lengths, 100000-byte pattern | story 44 |
| `zip/archive.zip`, `zip/readback.tsv` | A stored + a deflated entry written by the current zip builder (fixed DOS-safe timestamp 1980-01-01), and the read-back metadata + content hashes | story 43 |
| `xml/*.xpm`, `xml/parsed.txt` | The kit-pack program fixtures of `PackImporterTests` (alpha, beta, nested) plus an entities/comments fixture and a malformed one; for each: parse result, tree dump (tag, attributes in order, `getAllSubText`, text children) and `toString()` | story 43 |
| `audio/*.bin` | Input bytes: WAV 16/24/32-bit integer, 32-bit float, 64-bit float and WAVE_FORMAT_EXTENSIBLE (24-bit); AIFF 16-bit (44.1 kHz mono, 48 kHz stereo, 80-bit sample-rate field); a two-frame MP3 | stories 43/44 |
| `audio/*.decoded.f32`, `audio/*.resampled.f32`, `audio/manifest.tsv` | Decoded PCM (interleaved float32 little-endian, one 4-byte value per channel per frame), and the same PCM resampled to the other rate (44.1k <-> 48k) through the Catmull-Rom interpolator; `manifest.tsv` holds metadata (format, channels, rate, bits, samples) and SHA-256 of each PCM blob | story 44 |

Notes:

- The 64-bit float WAV is **refused** by the current guarded decode (the old
  toolkit's WAV reader accepted 8/16/24/32-bit only). `audio/manifest.tsv`
  records the verbatim refusal text and no decoded PCM; the replacement must
  refuse it the same way.
- Audio inputs are committed with `git add -f` (the repository ignores audio
  extensions by default). Their names are `.bin` because the decode probes by
  content, not extension.
- Raw PCM is stored as little-endian IEEE-754 float32; compare bit patterns.
- `json/*.json` files end with one `\n` appended by the capture tool.
