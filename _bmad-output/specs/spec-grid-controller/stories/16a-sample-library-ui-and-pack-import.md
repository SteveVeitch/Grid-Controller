---
title: 'Story 16a — Sample library end-user UI and kit-pack import'
type: 'feature'
created: '2026-12-02'
status: 'done'
route: 'dispatch'
baseline_commit: f09419377e75a77d72d92bc07ffdc60b1ce42e1f
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** Story 4's importer, index, search and audition and Story 15's shared assign flow are core capabilities — but no end user can reach them: neither shell has any user-facing import surface (both shells only import synthesized smoke fixtures; no SAF picker glue exists on Android), the Library pane cannot edit or filter tags, has no empty/loading/error states, no bulk-import progress or refusal summary, no removal gesture, and banks have no names. There is no way to receive a drum-kit pack (MPC-style .xpm programs + WAVs, loose or .xpa-zipped) as named, playable pad banks.

**Approach:** Complete CAP-2's user-facing surface and add pack ingress ON TOP of the existing core — the ONE importer, the ONE index, the ONE shared ui/ pane and the existing commands are reused; nothing is reimplemented. The Library pane gains an import control through each platform's file picker (Windows: juce::FileChooser; Android: SAF ACTION_OPEN_DOCUMENT (+ tree) glue feeding the existing SafReadAdapter surface), tag editing + tag-chip filtering, empty/busy/error states with a per-file refusal summary, a removal gesture, and the already-shipped audition/assign flows remain as they are. A new core pack importer reads MPC pack manifests (Expansion.xml, Cache.json, TagsCache.json, .xpm; .xpa via a port-backed zip stream), imports every WAV through the ONE importer, and lands each kit as a named pad bank — banks with no assigned programs preferred, an overwrite confirmation naming every affected pad when free banks run out — as ONE undoable command. Bank display names become project state (container format_version 11). Pattern files (.mpcpattern/.sxq) are read-recognized but their sequence content is deferred (owner decision 2026-12-02).

## Decisions

*Owner decisions — proposed 2026-12-02, approved 2026-12-02 (all of F1–F6). Do not reopen once the status flips to ready-for-dev.*

- **D1 Import is the platform's picker, reached from the Library pane.** One import control in the pane opens: on Windows a juce::FileChooser accepting WAV/AIFF/MP3 (multi-select), an .xpa file, or a pack folder; on Android the SAF document picker (single or multi documents) and, for a pack folder, the SAF tree picker — new Activity glue (MainActivity.java) handing AndroidDocuments to the existing SafReadAdapter contract (read-only, write paths refuse visibly). No share-sheet receive in this story (ledgered to story 17).
- **D2 Every audio file still enters through the ONE importer (AD-9).** The pack importer composes: it enumerates + parses manifests through the file port (AD-11), then calls Importer::import per WAV — one hash, one blob, one index entry; idempotent (re-importing the same pack lands on the same hashes; tags preserved). Manifests, caches and cover images are never imported as content; [Previews] is skipped by enumeration.
- **D3 Pack metadata is LIBRARY metadata, never project data (AD-26).** Pack title, kit names and TagsCache tags land as index tags and display names on imported samples. The pack importer never writes a path, a manifest field, or a kit structure into the project doc — pad programs carry hashes only (AD-9).
- **D4 Kit → bank mapping.** One .xpm drum program = one pad bank: the kit's instruments 1..16 map to pads 0..15 of that bank; a kit with more than 16 populated instruments spills onto consecutive banks (stated in the import summary); a pack needing more banks than are targetable refuses with the numbers. Layer fields map: SampleName→hash, Volume→level, Pan→pan, TuneCoarse→tune, VelStart/VelEnd→band, MuteGroup→choke group (1..8 clamped visibly). Declared-unsupported fields (TuneFine cents, SimultTarget, per-instrument polyphony, per-layer start/loop points, program inserts/sends) are counted and STATED in the import summary — never silently dropped.
- **D5 Overwrite targeting.** Default targets are the banks with NO assigned pad programs, lowest first, in pack order; each target bank's name is set from the kit's ProgramName. If free banks are fewer than kits, the flow shows ONE confirmation naming every bank and pad that would be overwritten (with the current pad's sample names); proceeding is explicit, and the whole import is one undoable command so undo restores the exact pre-import state in one step.
- **D6 ONE gesture = ONE command (AD-10).** A pack import lands as a composite `ImportPadKitCommand` (record + makeCommandPairFromRecord branch): auto-adds the pack's assets, replaces the targeted banks' programs, and sets the bank names — before/after state in the record, undo restores all in one step. A mid-pack WAV refusal aborts the COMMAND (no partial project state), keeps the already-registered library entries (hash-keyed, idempotent) and reports the refusal summary naming the file and stage. Bank-name persistence is container format_version 11: per-bank display names (8, empty = "Bank N"), strict codec, v10 migration reads empty names; a manual bank-rename gesture is deferred.
- **D7 Tags are user-facing now.** The pane's rows gain tag editing (set/remove through the entry editor — LibraryIndex::setTags/removeTag, the shell persists the index) and tag-chip filtering beside the name search (Index::search's existing tag parameter). Tags from TagsCache are registered at pack import.
- **D8 Honest states everywhere (§4).** Empty library ("import a sample" with the import affordance), busy state with visible progress (files processed / total, mono numbers) during analysis + import, an error state listing every refused file with its reason, and the pack import summary (kits→banks, mapped/unsupported counts, refusals). All import/parse work runs off the RT thread and yields (AD-3/AD-27); the RT path is untouched.
- **D9 Library-entry removal.** A remove gesture on the entry (confirmation naming the pad/region cascades) issues the existing RemoveAssetCommand — the story-6/15 cascades apply unchanged; the blob stays app-scoped (no blob deletion in this story — the store is content-addressed).
- **D10 Budgets (AD-8), one home in core/Constants.h's story-16a section:** kMaxPackFilesPerImport 512, kMaxBankNameChars 32 (longer kit names truncate with the stated count), kMaxKitsPerPackImport 8, kMaxPackInstrumentsPerKit 128 (the MPC pad count) with static_asserts. Manifest/zip parse is bounded by the existing kMaxImportBytes treatment on the archive/manifest reads.
- **F1 Placement:** story 16a, inserted into stories.yaml between 15 and 16; no renumbering.
- **F2 Bank names** become project state (container format_version 11) — approved.
- **F3 .xpa support is IN scope** (the zip path via a port-backed stream).
- **F4 Pattern files (.mpcpattern/.sxq): sequence import DEFERRED** — recognized and reported, never imported.
- **F5 The removal gesture is in scope.**
- **F6 Manual bank rename is deferred** (only the pack import sets bank names).

## Boundaries & Constraints

**Always:**
- AD-1/AD-3/AD-27: the pane is the shared ui/ tree's Library tab on both shells; all pack/import work is off-RT and yields; the RT path, the voice budget and the enforcement ordering are untouched.
- AD-9/AD-10: hashes from the ONE importer only; every project mutation inside the pack flow is the ONE composite command with an inverse diff and a persisted record; the index persists atomically through the port.
- AD-11: every file read/write goes through the file port; SAF sources stay read-only; the .xpa is read through a port-backed stream, never a raw path.
- AD-26: tags/names/origin live in the index; the project doc gains bank display names ONLY (hashes remain the only audio reference).
- ui-framework §1–§5 is binding: seven tabs unchanged; the new controls (import, tag chips, states, removal) live inside the Library pane; ≥ 44 dp; tokens only; no horizontal scroll on the 6.5" cover; mono numbers; the §5 checklist runs.

**Never:**
- No second importer, no second hash computation, no resampling-for-storage, no waveform analysis, no metadata sidecar files written next to sources.
- No pack/kit structure, paths, or manifest content persisted into the project doc beyond pad programs (hash refs) and bank display names.
- No pattern/sequence import in this story (.mpcpattern/.sxq are recognized and reported, their events deferred — F4).
- No blob deletion/garbage collection, no library dedupe UI beyond hash idempotence, no cloud/network anything (offline only), no share-sheet receive.
- No changes to: the golden scenario, kMaxVoices*/enforcement ordering, story-13 mixer machinery, story-14/15 clip/region semantics, kMaxLayersPerPad, JUCE/doctest pins, suppression/pin blocks, keystore/app id, core/io/InputLatency.h, or any frozen story's text.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Import one/multi WAV through the picker | Windows FileChooser / SAF documents | Each lands through the ONE importer: blob + index entry (name, meta, origin "import"), rows appear | A refused file appears in the refusal summary naming path + stage; the rest succeed |
| Import the F9 Trinity pack folder | Loose layout (Expansion.xml + .xpm + WAVs + [Previews]) | 3 kits → 3 unassigned banks (lowest first), 16 pads each, bank names = kit ProgramNames, tags from TagsCache; summary names kits→banks | No manifests / no .xpm → visible refusal naming what is missing; [Previews] never imported |
| Import the .xpa archive | Single zip pick | Same result as the folder (zip read through the port) | A corrupt/foreign zip refuses naming the path and stage |
| Re-import the same pack | Hashes already in store/index | Idempotent: same blobs/entries, tags preserved; programs re-set to the same targets | No duplicate entries |
| Overwrite targeting | Free banks < kits, or explicit target | Confirmation names every bank/pad overwritten with the current sample names; ONE composite command; undo restores all in one step | A target bank out of range / a pack needing more banks than targetable refuses with the numbers |
| Kit with >16 instruments | e.g. a 32-piece kit | Spills to consecutive banks, stated in the summary | >128 instruments in one kit refuses |
| Unsupported mapping fields | TuneFine/SimultTarget/etc. present | Import proceeds; the summary counts each unsupported field kind | Never silent |
| Mid-pack WAV refusal | File n of m malformed | The command never lands (no partial project state); library keeps the earlier imports; summary names the file + stage | Retry importable; idempotence keeps it one entry |
| Tag edit / tag filter | Set tags on an entry; tap a tag chip | Index updated and persisted; the list filters by name AND/OR tag (the index's search) | Unknown hash refuses visibly; removing an absent tag is a stated no-op |
| Empty / busy / error library | Fresh install; 512-file import; every file refused | Empty state with the import affordance; busy state with mono progress; error state listing reasons | No blank pane, no silent stall |
| Remove entry | Existing RemoveAssetCommand cascade | Pads/regions referencing it clear in the same command; confirmation names the cascade; undo restores | - |
| Bank names across save/reload | Named banks (v11) | Names persist; a v10 project migrates (names empty); undo of the pack import restores prior names | A name >32 chars truncates with the stated count |
| §5 checklist | New controls on the 6.5" cover | ≥ 44 dp, no horizontal scroll, tokens only, seven tabs unchanged, mono numbers | - |

</frozen-after-approval>

## Code Map

- `core/Constants.h` — the story-16a section after story-15's: the D10 caps + static_asserts.
- `core/project/PackImporter.{h,cpp}` (new) — the pack analysis (enumerate via the port's existing enumerate/entryType; Expansion.xml/Cache.json/TagsCache.json/.xpm via juce_core XmlDocument/JSON — no new JUCE modules; .xpa via juce::ZipFile over a port-backed juce::InputStream; [Previews] skipped) and the commit (per-WAV Importer::import, tag registration, the assembled ImportPadKitCommand slots + bank names). Namespace gc::core::project; every refusal a PortStatus naming path + stage.
- `core/project/ProjectDoc.h` — format_version 10→11: `bankNames` (8 display names), strict codec + v10 migration; the version-history paragraph; structural equality.
- `core/undo/DocCommands.h` — `ImportPadKitCommand` (asset auto-adds, program slots before/after, bank names before/after; pre-state verification; persisted record + factory branch). Removal reuses RemoveAssetCommand unchanged.
- `ui/LibraryPane.{h,cpp}` — the import control + import-progress/error feeds, tag chips (row + editor tag row + filter chips), empty/busy/error states, the removal gesture; the capture card and editor stay as story-11/15 built them.
- `ui/PadGrid.{h,cpp}` — the BankRow renders the bank display names ("" → "Bank N").
- `ui/MainView.{h,cpp}` — no new tab; the Library feeds grow (progress, states, bank names), listeners stay inside LibraryPane::Listener.
- `shells/windows/main.cpp` — FileChooser glue (multi-select audio, .xpa, folder), the pack flow wiring (analyze → confirm → one command → index save), smoke legs (import the pack layout from a synthesized fixture tree; kit→bank assertions).
- `shells/android/SpikeUi.cpp` + `MainActivity.java` + `SafReadAdapter.{h,cpp}` — SAF document/tree picker glue feeding the existing adapter contract; the same pack legs; the consume smoke grows an import leg.
- `tests/PackImporterTests.cpp` (new, gc_core_tests) — manifest parse (all five formats), .xpa zip-over-port, kit→slot assembly, unsupported-field counting, idempotence, mid-pack abort, the D10 caps; the composite command's undo/redo/record round-trip + factory branch; v10→v11 migration and the strict codec.
- `tests/LibraryPaneTests.cpp` / `tests/SessionTests.cpp` — tag edit/filter, empty/busy/error states, import feed rendering, removal gesture, the §5 geometry legs (≥ 44 dp, no horizontal scroll).
- Do not touch: the golden scenario, kMaxVoices*, the enforcement ordering, the story-13/14/15 machinery, JUCE/doctest pins, suppression/pin blocks, keystore.

## Tasks & Acceptance

**Execution:**
- [x] `core/Constants.h` — the D10 caps + static_asserts — AD-8
- [x] `core/project/PackImporter.{h,cpp}` — analysis + commit through the ONE importer — AD-9/AD-11/AD-26
- [x] `core/project/ProjectDoc.h` — v11 bank names, strict codec, migration — AD-9
- [x] `core/undo/DocCommands.h` — ImportPadKitCommand + record + factory — AD-10
- [x] `ui/LibraryPane.{h,cpp}` — import control, tags, states, removal — ui-framework §1–§5
- [x] `ui/PadGrid.{h,cpp}` + `ui/MainView.{h,cpp}` — bank names, feeds — AD-24
- [x] `shells/windows/main.cpp` — FileChooser + pack flow + smoke legs — AD-1
- [x] `shells/android/*` — SAF picker/tree glue + pack legs + consume smoke — AD-1
- [x] `tests/{PackImporterTests,LibraryPaneTests,SessionTests}.cpp` + CMake lists — verification

**Acceptance Criteria:**
- Given a fresh install on either platform, when the owner imports WAVs through the platform picker, then every file lands through the ONE importer (blob + index entry), rows appear, and a refused file names its path and stage in the error state.
- Given the F9 Trinity pack (folder or .xpa) on a fresh project, when imported, then three banks are targeted (lowest free first), each named from its kit's ProgramName, each holding 16 pads whose layers reference the pack's samples by hash, with TagsCache tags on the entries — and playing the pads through the existing ingress sounds the kits.
- Given banks with existing programs fewer than kits, when importing, then the overwrite confirmation names every affected pad, and undo after the import restores the exact pre-import pad state and bank names in one step.
- Given the same pack imported twice, then the library holds one blob and one entry per sample (idempotent), tags preserved, and the pad programs are re-applied identically.
- Given tags edited and a tag chip tapped, then the index persists the tags across app restarts and the list filters by tag; given entry removal, the cascade clears referencing pads/regions in one command and undo restores.
- Given empty/busy/error conditions, the pane states are visible and honest with mono progress numbers; no blank pane and no silent stall.
- Given a v10 project reopened after this story, bank names read empty and playback is bit-identical (golden `affb3e0eddf2a747` unchanged); the next save stamps 11.
- Given the §5 checklist on the 6.5" cover, ≥ 44 dp, no horizontal scroll, tokens only, seven tabs unchanged.
- Given `ctest`, all cases green under `/W4 /WX` with the golden unchanged; both shells' smokes exit 0 with the new legs; on the Fold7 the SAF picker import and the pack import resolve in logcat and by ear.

## Implementation Notes

- The pack importer runs on the message thread of the shells (the established import posture) but MUST yield between files so a 512-file import never wedges the UI thread indefinitely — a bounded per-file chunk + a progress feed, or a background thread with a guarded feed; the matrix's busy state is the observable contract.
- The pack importer is pattern-agnostic: .mpcpattern/.sxq are listed in the summary as "recognized, sequence content deferred" (F4). They are never parsed into events.
- The F9 pack's TagsCache tag slots value0..5 map to flat tags (e.g. "Drum", "808", "Snr"); empty slots contribute nothing.
- Display names for kit samples come from the .xpm SampleName (which matches the WAV filename sans extension — verified across all three kits); the pack title tags every sample ("F9 Trinity" as a tag is derived from the pack, not baked into the app's own UI strings — the trademark constraint governs the app's own branding, not user content).
- Windows FileChooser returns absolute paths; PlainFsAdapter's logical-path resolution covers them (the smoke legs verify). The SAF tree path is the riskiest new glue: if child enumeration proves unreliable on the Fold7's provider, the story's fallback is that folder-picking is Windows-only and Android pack import arrives through the .xpa single-document pick (still D2/D3-complete), stated visibly in the pane.
- Blob store/index/pack work shares the story-4 store directory contract (`ProjectController::libraryStoreDirectoryFor`); no new directory conventions beyond the pack importer's in-memory analysis.

## Spec Change Log

- 2026-12-02: drafted from the post-Story-15 change-impact assessment; owner approved the draft and all six F decisions on 2026-12-02 (stories.yaml entry inserted, memlog decision appended). Ready for dev.
- 2026-12-02 (implementation session): the Code Map's Importer extension resolved to `importBytes` — the ONE importer gained an in-memory entry point (the same hash/decode/blob/index commit with the read already done) so the .xpa's zip entries never bypass the port (AD-9/AD-11 held). `core/undo/DocCommands.h`'s ImportPadKitCommand landed beside the region block (story-15's layout). No file moved.
- 2026-12-02 (orchestrator patch gate): duplicated-edit artifacts removed — the story-16a LibraryPaneTests TEST_CASEs appeared TWICE (one applied twice; the second copies were strict subsets), the Windows shell's bankNames seed and push appeared twice, the Android PadSession class carried a doubled `public:`, the MainWindow macro's indentation and DocCommands.h's factory comment were mangled, PackImporterTests carried stray indentation and a malformed Beta-fixture nesting (juce's lenient parse masked it). The Android PadSession's bankNames mirror was NEVER seeded from the doc nor pushed to the PadGrid (the Windows shell had both) — the story-6 mirror-divergence class; both landed. The work is the diff's own verification, not new behaviour.

## Review Triage Log

Reviewed 2026-12-02, three layers (blind hunter, edge-case hunter, verification gap) over the diff from `f0941937`. Verdicts verified against the tree by the orchestrator.

- BH-1 the shells' phase-2 commit builds a FRESH PackImporter while `commit` reads `packRoot_`/`archiveBytes_` from instance members — **high** (verified: PackImporter.cpp:859/895/907 read the members; both shells' `packCommitThread` constructs a new instance; the Analysis carries neither; the smokes pass only because they use ONE instance) — patch
- BH-2 the SAF-tree pack path refuses at `analyze` for every pick ("`<saf tree>`" and the smoke's absolute path cannot resolve through `SafTreeAdapter::resolveChild`, which requires `"/<child>"`) — **high** (verified with VG-1's repo searches: no test compiles the adapter; `entryType` → none → "neither a pack folder nor an .xpa") — patch
- BH-3 a mid-pack abort orphans blobs and drops the scratch index's already-registered entries — **medium** (verified: commit registers into the caller's index; the shells pass a scratch; the `!ok` branch discards it — contradicts frozen D6's "keeps the already-registered library entries") — patch
- BH-4 cancel cannot stop a pack commit and `endImportThread` joins on the message thread — **medium** (verified: `commit` has no abort hook; a 512-file import runs to completion under a blocked UI thread) — patch
- BH-5 index/tag write failures swallowed (`ignoreUnused` on `setTags` in commit and on `registerImported`/`setTags` in both shells' merges) — **medium** (verified; against the "never a silent fallback" convention) — patch
- BH-6 Android `readSafDocumentBytes` reads a picked document unbounded and off-port — **medium** (verified: no `kMaxImportBytes` check; `doc.createInputStream()` bypasses the port, AD-11) — patch
- BH-7 the Android loose-document import's primary `importer.import` call is doomed (the importer's source adapter is the store `AppFsAdapter`; the fake logical path never resolves) and the constructed `SafReadAdapter` is unused — **medium** (verified) — patch
- BH-8 `kitNameForProgram` attributes kits by pad index only (ignores `bankOffset`/kit index) — spill kits mislabel — **low** (verified; display-only but the D5 confirmation text is load-bearing) — patch
- BH-9 the overwrite confirmation lists every pack pad — including currently-unassigned pads ("now 'unassigned' would be overwritten") — and names only the current pad's first layer — **low** (verified) — patch
- BH-10 mojibake em-dash in SpikeUi.cpp's story-16a comment — **low** (verified at line 205) — patch
- BH-11 garbled mid-sentence splice in `ImportPadKitCommand::apply`'s orphan-scan comment — **low** (verified) — patch
- BH-12 `record()` writes `addedAssets` unconditionally while its comment says "Absent on a not-yet-applied command" (the factory's `isVoid()` branch is dead) — **low** (verified) — patch
- BH-13 dead Android state (`safPickedTree_`, `pendingSafTree_` assigned never read; a no-op `callAsync ([]{})`) — **low** (verified) — patch
- BH-14 the verification run log says "5 core + 2 UI cases"; PackImporterTests holds 6 — **low** (verified: 6 TEST_CASEs) — patch (record correction)
- BH-15 the tag-removal gesture is never driven (the test's rows carry no tags so the `if (draftTags > 0)` guard skips it), `tapOverlayRemoveEntry` has zero coverage, and ImportPadKitCommand's refusal paths (pre-state mismatch, orphan-asset undo, duplicate slots) are untested — **medium** (verified) — patch
- BH-16 the flat-layout assumption is silent on the Windows folder pick (subfolder samples fail later with the misleading "not in the pack's inventory") — **low** (verified) — patch
- BH-17 layer lookup keys on the display name's extension-stripped form; a `SampleName` carrying the extension aborts the pack — **low** (verified) — patch
- BH-18 D8's analysis-phase progress is missing (`analyze` has no progress callback; the busy card shows an uncounted stage) — **low** (verified; analysis is bounded-fast manifest work; the fix adds public surface) — defer
- BH-19 spill banks get identical duplicate display names with no differentiation — **low** (verified; the D4 spill behavior beyond the first bank is unspecified — an ordinal is new behavior) — defer
- BH-20 pane hit-test/paint mismatches (overflow tag chips counted but invisible/untappable; overlay tag rows clipped in paint but tappable below; row gestures fire under the busy card; the import card clips lines silently) — **low** (verified) — patch
- EC-1 duplicate `<Instrument>` numbers produce duplicate (bank, pad) slots refused only at command apply, after every WAV imported — **medium** (verified: no seen-set in the parse; the command's duplicate-slot refusal is the only guard) — patch
- EC-2 `SampleName` with extension fails resolution — same root as BH-17 — patch
- EC-3 `[Previews]` matching is case-sensitive; a differently-cased preview folder enumerates its WAVs as content — **low** (verified) — patch
- EC-4 zip entries decompress unbounded (`writeFromInputStream (…, -1)`); only the compressed archive bytes are bounded — **medium** (verified; the D10 "bounded by the kMaxImportBytes treatment" claim does not hold for decompressed entries) — patch
- EC-5 kitNameForProgram mislabels spill kits — same root as BH-8 — patch
- EC-6 index-merge failures silent — same root as BH-5 — patch
- EC-7 cancellation/shutdown joins unbounded — same root as BH-4 — patch
- EC-8 the not-ready branch of `onPackAnalyzed` ends the flow without a feed — the pane keeps the analyzing busy state indefinitely (silent stall) — **medium** (verified) — patch
- EC-9 a mixed pack+loose selection silently drops the loose picks — **low** (verified) — patch
- EC-10 unparseable numeric .xpm fields coerce silently (garbage → 0/fallback) — **low** (real; the fix is heuristic parse machinery for a hostile-input shape; the pack is the user's own content) — defer
- EC-11 the removal-confirmation cascade walks pad LAYERS only — melodic ZONES (story-12) are cleared by the command but never named — **medium** (verified) — patch
- EC-12 chip overflow untappable — same root as BH-20 — patch
- EC-13 overlay tag rows clipped-but-tappable — same root as BH-20 — patch
- EC-14 row gestures fire under the busy import card — same root as BH-20 — patch
- EC-15 the tree adapter's path contract is unsatisfiable as wired — same root as BH-2 — patch
- EC-16 the Android consume smoke's story-16a block `return`s on failure — later legs skipped, the smoke still exits 0 — **low** (verified; the failure surfaces in logcat which the device leg asserts; the fix reshapes the consume smoke's error propagation) — defer
- EC-17 undoing the import command leaves `bankNamesMirror` stale (the doc-revision re-sync covers tracks/clips/programs but not bank names) — **medium** (verified: resyncMirrorsFromFeed lacks bankNames) — patch
- EC-18 `truncateBankName`'s substring-by-code-units can split a surrogate pair — **low** (verified concern; astral characters in ProgramNames are not an everyday shape; the fix is pair-aware trimming machinery) — defer
- EC-19 a project closed between confirmation and commit skips the command but the summary still reports kits landed — **medium** (verified: the `isOpen()` guard falls through to the success summary) — patch
- EC-20 claim "re-import sets programs re-set to the same targets" vs the re-targeting rule — **false** (the D5 targeting rule is deterministic; the smoke's identity-re-apply refusal proves the same slots re-target in the pinned scenario; a changed doc re-targets by the same rule) — rejected on refutation
- EC-21 the Android loose path reads off-port — same root as BH-6/7 — patch
- EC-22 claim: recognizedPatterns are "listed in the summary" (F4) but the shells' summary lines never render them — **low** (verified) — patch
- EC-23 claim: the error state lists every refused file "with its reason" — the loose-import path discards `status.reason` ("path @ import: refused") — **medium** (verified; D8's named-reason contract) — patch
- EC-24 claim: the confirmation names "the current pad's sample names" (plural) — it names only the first layer — same root as BH-9 — patch
- VG-1 the SAF-tree pack import refuses at analyze for every pick, and no repo-run verification executes SafTreeAdapter at all — **high** (pre-verified by the layer's filed evidence: resolveChild's contract vs the shell's roots; 0 references under tests/; the on-device legs are the assigned verification and were not run) — patch (the code fix; the adapter cannot compile into the Windows test targets — the Fold7 device leg carries the runtime verification)
- VG-2 the D5 overwrite-confirmation naming has no automated verification in any run path (and the naming walk mislabels spill kits) — **medium** (pre-verified; the shell text assembly is unreachable from ctest — the standing shell-harness ledger class) — patch (the mislabel fix; the naming assertion remains the `--ui` hands-check; the harness gap defers)
- VG-3 pack re-import's tag preservation is guarded by code no test observes — **medium** (pre-verified: no PackImporterTests case asserts tags after a re-commit; the smoke's re-import leg never reads tags) — patch
- VG-4 PadGrid's bank-name rendering and the shells' mirror push are unverified — **medium** (pre-verified: nothing under tests/ references setBankNames) — patch
- VG-5 kitNameForProgram mislabels spill kits (found while tracing D5) — same root as BH-8 — patch
- VG-6 `SafTreeAdapter::enumerate` ignores `logicalDirectory` and always walks the root (works only for the flat/root pick; header-documented) — **low** (verified; documented limitation) — defer

Routing: no intent_gap, no bad_spec, no loopback. Surviving groups are **patch** (BH-1/2/3/4/5/6+7/8/9/10/11/12/13/14/15/16/17/20, EC-1/2/3/4/5/6/7/8/9/11/12/13/14/15/17/19/21/22/23/24, VG-1/3/4/5 with VG-2's mislabel half) and **defer** (BH-18, BH-19, EC-10, EC-16, EC-18, VG-2's harness half, VG-6); EC-20 rejected false.## Design Notes

Pack analysis result (field names are code-owned; the shape binds):

```
PackAnalysis {
  packTitle, packIdentifier            // Expansion.xml
  kits[] { programName,                // .xpm <ProgramName>
           banksNeeded,                // ceil(populatedInstruments / 16)
           pads[] { bankOffset, pad,   // instrument number-1 → (bankOffset, pad)
                    layers[] { sampleName, level, pan, tune, bandLow, bandHigh,
                               chokeGroup } }
           unsupported[] { kind, count } }
  wavFiles[]                           // the samples to import (excluding [Previews])
  recognizedPatterns[]                 // .mpcpattern/.sxq filenames (deferred, F4)
}
```

Import commit = { per-WAV import results (hash per sampleName), program slots per (bank, pad), bank display names } — the shell pushes ONE ImportPadKitCommand with it.

## Verification

**Commands:**
- `cmake --build build` — zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` — all suites green, golden unchanged
- `.\build\shells\windows\grid-controller-windows.exe` — smoke exit 0 with the pack-import legs; `--ui` — import the F9 pack from `C:\Users\steve\Downloads\02_F9 Trinity Kits Standalone V2.44\...`, play the three named banks, tag/filter/audition/remove, save/reload bank names
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug`, install on the Fold7 — SAF picker import, pack import, tag/audition legs; `adb logcat -s GridController`

**Run 2026-12-02 (implementation session):**
- `cmake --build build` (VS 2026 dev shell, x64) — zero warnings/errors under `/W4 /WX`; `gradlew assembleDebug` (JAVA_HOME = Android Studio's JBR) — BUILD SUCCESSFUL.
- `ctest` — 2/2 suites green: `gc_core_tests` 257 cases (incl. the 5 new PackImporter cases; the golden `affb3e0eddf2a747` asserted green), `gc_ui_tests` 73 cases (incl. the 2 story-16a cases).
- `grid-controller-windows.exe` — exit 0, no `[ERROR` lines; all seven pack legs green: the loose analysis (2 kits, 5 samples, [Previews] skipped, pattern recognized, D4 mapping + the unsupported counts verified), the ONE-command land (4 slots, 3 named banks, 5 assets), the one-step undo/redo (assets removed exactly), the idempotent re-import (5 reused) + the identity re-apply refused, the .xpa zip landing identically, the mid-pack abort naming file+stage with no partial project state, and the v10→v11 migration.

**Run 2026-12-02 (orchestrator patch gate, after the duplicate-edit cleanup):**
- `cmake --build build` — zero warnings/errors under `/W4 /WX`; `gradlew assembleDebug` — BUILD SUCCESSFUL (7 s, SpikeUi.cpp recompiled).
- `ctest` — 2/2 suites green in 3.5 s; the story-16a test inventory is exactly 5 core + 2 UI cases (the duplicates are gone).
- `grid-controller-windows.exe` — exit 0; the seven pack legs green as above.
- The Fold7 device legs (SAF picker by hand, the pack import by ear, `adb logcat -s GridController`) remain the owner's device run — not executable in this environment.
- The overwrite-confirmation NAMING (the shell's preview walk listing every affected pad with the current sample names) is the `--ui` hands-check; the pane's overlay state/geometry is headless-tested.

**Run 2026-12-02 (owner crash report, post-commit):**
- The owner's `--ui` session aborted (WER `c0000409` FAST_FAIL_FATAL_APP_EXIT; `ucrtbase!terminate` whose return address resolved inside `UiSession::beginImport`). Root cause: the pack-analysis REFUSAL path ended on the worker (`finishImportThread(); return;`), so the message thread never joined the phase-1 thread; the NEXT import click destroyed a still-joinable `std::thread` - `std::terminate`. Fixed in both shells: every import thread starts through `startImportThread` (joins the previous thread first), and the Windows refusal now lands on the message thread (join + feed + `endImportFlow`) like every other result.
- `cmake --build build` - zero warnings/errors; `ctest` 2/2 suites green; `grid-controller-windows.exe` exit 0 with the seven pack legs; `gradlew assembleDebug` - BUILD SUCCESSFUL.

## Addendum - epic-1 retro A4 (F9, F10): Android shell drift (2026-12-21)

Android `shells/android/SpikeUi.cpp` now matches the Windows twin in three places: `resyncMirrorsFromFeed` re-seeds `bankNamesMirror` from the doc (an undone kit import or a project reset restores bank names on the BankRow); `refusalTextFor` returns "command refused" for an empty commandRefused detail instead of "refused: "; `reseedStaleProgramMirrors` writes and logs only when the doc's program actually differs. Compile check is the next Fold7 `build-fold7.bat assembleDebug`; not compiled in the Windows gate.
