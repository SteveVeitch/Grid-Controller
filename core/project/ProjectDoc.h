#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <vector>

#include "Constants.h"

namespace gc::core::project
{
// Story 3: the versioned project document (AD-9). Field names are code-owned
// (spine Deferred); the shape is the one fixed by the story's design sketch:
//
//   { "format_version": 5, "sample_rate": 48000, "tempo": 120000,
//     "capture_velocity": 90,
//     "tracks": [ { "id": 1, "name": "...", "level": 100, "pan": 0,
//                   "sends": [], "inserts": [] } ],
//     "assets": [ { "hash": "<hex>" } ],
//     "pads":   [ { "bank": 0, "pad": 3, "output": -1,
//                   "layers": [ { "hash": "<hex>", "level": 1000, ... } ] } ],
//     "patterns": { "length": 16, "swing": 50, "seed": 2319853420282945566,
//                   "steps": [ { "bank": 0, "pad": 3, "step": 0, "on": 1,
//                                "velocity": 90, "probability": 100,
//                                "ratchet": 1, "gate": 100 } ] },
//     "clips": {}, "arrangement": {} }
//
// Conventions (spine consistency table): persisted musical time is integer
// samples at project rate (int64) — no such field is persisted yet, the
// arrangement content is a later story; velocities are integer 1–127 — the
// capture tier lives at the doc's top level (story 8), the lane values live
// inside the pattern step records (story 9) and recorded notes (story 12). No
// absolute paths and no platform-proprietary fields anywhere: audio assets are
// hex content hashes only, resolved through the app-scoped library index (AD-26).
//
// Story 6 (AD-9): the container format version becomes 2 with the typed pad
// entries; load accepts 1 ≤ version ≤ current and migrates (the LibraryIndex
// pattern) — a v1 file carries no "pads" array and reads as all pads
// unassigned; a newer version refuses visibly. The assignment⇔asset invariant
// (loopback-1 design): a persisted pad entry whose hash has no matching asset
// is refused at load, naming the hash — the loader never hands out an
// invariant-violating doc.
//
// Story 7 (AD-9): the version becomes 3 with the layered pad program — a pad
// record is now a PROGRAM (up to kMaxLayersPerPad layers, per-layer
// level/pan/tune/filter/envelope, velocity bands, choke/mute group membership
// and the master-only output field). Load accepts 1..3 and migrates: a v1/v2
// file's single-hash pad entry reads as a one-layer program with the
// documented defaults (band 1–127, level 1000, pan 0, tune 0, filter off,
// attack 0 / decay 0 / sustain 100 / release 10 ms); the next save stamps 3.
// The assignment⇔asset invariant EXTENDS to layers: every layer hash must be
// a project asset (the loader refuses an asset-less layer, naming the hash).
//
// Story 8 (AD-9): the version becomes 4 with the capture tier (CAP-5's
// capture leg) — one project-state integer in the locked set {50, 90, 120}
// (Constants.h's tier constants; Medium 90 the default, velocity-model.md).
// Load accepts 1..4 and migrates: a v3 (or older) file carries no
// "capture_velocity" key and reads as Medium 90 (the v1/v2 migration style —
// absent-key-reads-default); a v4 file REQUIRES the key as an integer (the
// layer record's strict rule — a dropped or non-integer key inside v4 is
// malformed, never silently defaulted), and a value outside the locked tier
// set is refused naming them. The next save stamps 4.
//
// Story 9 (AD-9): the version becomes 5 with the pattern (CAP-8 + the step
// velocity lane) — the one project pattern (no variants; clips land in story
// 14): length (1..64 16th slots), MPC-style swing (50..100 %), the one
// project seed (the scheduler's render-scoped streams derive from it, AD-15)
// and the sparse step records (bank/pad/step/on/velocity/probability/
// ratchet/gate). Load accepts 1..5 and migrates: a v4 (or older) file carries
// the empty "patterns": {} placeholder (or no key at all) and reads as the
// default empty pattern — the v3→v4 capture-tier migration style; a v5 file
// REQUIRES the pattern record, strictly (every field an integer — the layer
// record's rule), and the whole record passes the ONE validator
// (isValidPattern) the commands share. The next save stamps 5.
//
// Story 10 (AD-9): the version becomes 6 with the recorded timing (CAP-9) —
// each step record carries `offset`, the signed sample residual to its slot's
// SWUNG 16th line (the same line an authored step plays at; musical time is
// int64 samples at the project rate, the spine's consistency convention), and
// the doc's top level carries the count-in bars (0..2, default 1) and the
// quantise strength (0..100 %, default 100) — both the capture-tier per-field
// template. Load accepts 1..6 and migrates: a v5 (or older) file's step
// records read the absent offset as 0 (lenient) and the absent count-in /
// strength as the defaults; a v6 file REQUIRES all three keys as integers
// (the layer record's strict rule), each step record passes the ONE validator
// (isValidPatternStep, extended with the offset range) and the count-in /
// strength sit inside the Constants ranges. The next save stamps 6.
//
// Story 12 (AD-9): the version becomes 7 with the melodic instrument (CAP-7)
// — a pad program gains a KIND discriminator (0 drum, 1 melodic) whose shape
// is EXCLUSIVE: a drum program carries layers (1..4) and no zones; a melodic
// program carries zones (1..kMaxInstrumentZones) — each a library hash (the
// assignment⇔asset invariant extends to zones), an inclusive key range
// 0..127, a velocity band, per-zone integer tune (±24, the locked range) and
// per-zone loop points in the pool ENTRY'S STORED-RATE domain (loopEnd 0 = no
// loop) — plus the program-level SHARED filter and amp envelope (CAP-7's one
// filter/env; the drum path keeps its per-layer controls). Each pattern step
// record gains `note` (the drum sentinel −1; 0..127 keys a melodic record —
// the (bank, pad, step, note) uniqueness invariant). Load accepts 1..7 and
// migrates: a v6 (or older) program reads as drum kind, a v6 (or older)
// step's absent note reads −1 (the story-10 migration style); a v7 file
// REQUIRES the kind on every program and the note on every step as integers
// (the strict rule — a dropped key is malformed, never defaulted). The next
// save stamps 7.
//
// Story 13 (AD-9): the version becomes 8 with the mixer and the built-in
// effects (CAP-12) — an insert slot is now TYPED (integer `type` 0..6 — the
// six built-in types, 0 = the empty slot — plus the fixed kInsertParamCount
// integer parameter row; the free `typeName` string retires), the doc's top
// level gains the `master` block (level + its two insert slots, D6 — no master
// pan anywhere) and a pad program's `output` field flips from master-only to a
// VALIDATED track id (a doc track id or kNoTrackId = master). Load accepts
// 1..8 and migrates: a v7 (or older) file's placeholder insert strings read as
// EMPTY slots (the placeholder never named a real effect), a v7 (or older)
// file's absent master block mints the default master (level 1000, both slots
// empty), and the next save stamps 8. A v8 file REQUIRES every new field as an
// integer (a dropped key is malformed, never defaulted): each insert entry
// carries slot/type/params, the master block carries level + inserts, and the
// whole record passes the ONE validator (isValidInsertSlot / isValidMasterBus)
// the commands share. A program routing to an id that is not a doc track id is
// refused, naming the id.
//
// Story 14 (AD-9): the version becomes 9 with the clips and the arrangement
// (CAP-10) — the two placeholder objects retire for TYPED vectors: a clip is
// { id, trackId, name, lengthBars, follow, pads, steps } (a per-track variant
// of the routed pads' pattern rows — the pads frozen at capture, the steps the
// existing PatternStep records for those pads; all clips inherit the ONE
// pattern's length/swing/seed grid), and an arrangement span is
// { clipId, startBar, endBar } (bar-aligned [startBar, endBar)). The ONE
// validator pair (isValidClip / isValidArrangementSpan, plus the doc-level
// isValidClipsAndArrangement) is shared by the loader, the commands and the
// persisted-history factory; the budgets are Constants.h's story-14 section
// (6 per track, 48 total, 256 bars, 256 spans, names <= 32 chars; the follow
// kinds are the locked {none, nextInTrack} pair). Load accepts 1..9 and
// migrates: a v8 (or older) file's placeholder clip/arrangement objects read
// as EMPTY vectors (they never carried content); a v9 file REQUIRES both keys
// as arrays (a dropped key is malformed, never defaulted), every clip/span
// record passes the ONE validators (duplicate clip ids refuse; a span naming
// an unknown clip refuses; an out-of-range value refuses naming the field),
// and the next save stamps 9.
//
// Story 15 (AD-9): the version becomes 10 with the audio REGIONS (CAP-11) —
// the typed `regions` array joins the clips/arrangement pattern: a region is
// { id, trackId, name, hashHex, startBar, lengthBars, sourceOffsetFrames,
// sourceLengthFrames, fadeInFrames, fadeOutFrames, loop } — the assignment⇔asset
// invariant EXTENDS to regions (every region hash must be a project asset).
// `startBar` is an integer 0..kMaxArrangementBars-1 and lengthBars ≥ 1 with
// startBar + lengthBars ≤ kMaxArrangementBars (the story-14 span grid); a move
// is a whole-bar move, so the start sample re-derives from the bar grid on
// every load and "moved by one bar remains sample-aligned after save and
// reload" holds by construction. The trim/fades are PROJECT-RATE frames (the
// canonical stream cache's domain). The ONE validator pair
// (isValidRegion / isValidRegions) is shared by the loader, the commands and
// the persisted-history factory; the budgets are Constants.h's story-15
// section (16 per track, 64 total, names <= 32 chars, fades <= 480,000
// frames). Load accepts 1..10 and migrates: a v9 (or older) file carries no
// `regions` key and reads as EMPTY — the next save stamps 10.
//
// Story 16a (AD-9): the version becomes 11 with the BANK DISPLAY NAMES (D6) —
// the project doc's `bankNames` (8 strings, one per pad-grid bank; empty is
// legal and renders "Bank N"). The names are the ONE home: only the pack
// import (ImportPadKitCommand) writes them; a manual bank-rename gesture is
// deferred. No path and no manifest content ever lands here — names are plain
// display strings, and the audio references stay hashes (AD-26). Load accepts
// 1..11 and migrates: a v10 (or older) file carries no `bank_names` key and
// reads ALL names empty (the v9→v10 migration style — the next save stamps
// 11). A v11 file REQUIRES the key as an 8-entry string array (the layer
// record's strict rule — a dropped key is malformed, never defaulted), each
// name inside 0..kMaxBankNameChars UTF-8 bytes (the clip name's byte rule).
// Playback is bit-identical across the migration (the names are display-only;
// the golden `affb3e0eddf2a747` is unchanged).
// Story 21 (CAP-9/CAP-5, post-v1): the version becomes 12 with the STEP LENGTH
// — `PatternStep::gate` (percent of one 16th, 100 = natural) is replaced by
// `length` (percent of one 16th, 0 = NATURAL, cap 100 * kMaxPatternLength).
// A v11 (or older) record's gate migrates: 100 -> 0 (natural), 1..99 -> the
// same integer (the same cut point, so playback is bit-identical and the golden
// `affb3e0eddf2a747` is unchanged). A v12 record REQUIRES an integer `length`
// (pattern steps AND clip steps; the retired `gate` key is never written and is
// ignored when present except that it must be an integer if it is). Persisted
// undo history (read leniently) follows the same split: `length` when present,
// else the required `gate` migrated through the same rule. Clip steps thread
// the container version (`clipFromVar`'s trailing parameter) so a v9..v11 clip
// keeps loading and an old clip history record keeps restoring.
inline constexpr int kCurrentFormatVersion = 12;

// The container version that introduced the step `length` (story 21); referenced
// by the step codec and the persisted-history reader so the version split is
// never a bare literal.
inline constexpr int kStepLengthFormatVersion = 12;

// Story 14 (AD-9): the clips and the arrangement are TYPED project state —
// the placeholder objects retired with v9 (a v8 file's placeholders read as
// empty vectors). Their record shapes are the Clip and ArrangementSpan
// structs below; the ONE validators and the codecs live beside the pattern's.
inline constexpr const char* kPatternsKey    = "patterns";
inline constexpr const char* kClipsKey       = "clips";
inline constexpr const char* kArrangementKey = "arrangement";
inline constexpr const char* kRegionsKey     = "regions";   // story 15 (CAP-11): the audio regions

struct Send
{
    int bus = 1;      // 1..kMaxSendBuses
    int amount = 0;   // integer 0..127

    bool operator== (const Send&) const = default;
};

struct InsertSlot
{
    // Story 13 (CAP-12): the slot is TYPED — an integer type id (0 = the empty
    // slot kEffectNone, 1..6 the six built-in types) and the fixed integer
    // parameter row (the first kEffectParamCounts[type-1] entries carry the
    // type's parameters; the untouched entries stay 0). The free `typeName`
    // placeholder string retired with v8 — a v7 file's placeholder strings
    // read as EMPTY slots (they never named a real effect).
    int slot = 0;               // 0..kMaxInsertsPerTrack-1 (track) / kMaxMasterInserts-1 (master)
    int type = gc::core::kEffectNone;
    int params[gc::core::kInsertParamCount] {};

    bool operator== (const InsertSlot&) const = default;
};

//==============================================================================
// Story 13 (AD-24/D6): the master bus is PROJECT state — persisted (container
// v8), command-mutated (SetMasterMixerCommand / SetInsertCommand's master
// target), undoable. Level only (no pan field, no master pan control); its two
// insert slots run AFTER the send returns (the MixerGraph's fixed order).
//==============================================================================
struct MasterBus
{
    int level = gc::core::kDefaultMasterLevel;   // 0..1000, 1000 = unity
    InsertSlot inserts[gc::core::kMaxMasterInserts] {};

    bool operator== (const MasterBus&) const = default;
};

struct Track
{
    std::int64_t id = 0;        // caller-assigned in story 3 (the core's once-only allocator arrives with the track-owning story); never recycled
    juce::String name;
    int level = gc::core::kDefaultLevel;    // integer 0..1000, 1000 = unity gain (story 13: the default is kDefaultLevel — the engine's /1000 formula is the authority; the literal 100 retired)
    int pan = gc::core::kDefaultPan;        // integer -100..100, 0 = centre
    std::vector<Send> sends;
    std::vector<InsertSlot> inserts;

    bool operator== (const Track&) const = default;
};

struct AssetRef
{
    juce::String hashHex;       // opaque hex content hash — never a path (AD-9)

    bool operator== (const AssetRef&) const = default;
};

//==============================================================================
// Story 7 (AD-24): a pad's program is PROJECT state — persisted, command-mutated
// (SetPadProgramCommand), undoable. The doc carries the programs SPARSELY: only
// programmed pads appear, keyed by (bank, pad), so a fresh doc has none and a
// v1/v2 file's single-hash entries migrate (see docFromVar). padId (the engine
// masks' index) is bank * kPadsPerBank + pad.
//
// One layer: the sample hash (ALWAYS a doc asset — the invariant extends to
// layers), the persisted integer parameters and the velocity band. The ranges
// are enforced by exactly one authority: isValidPadProgram (below), which the
// loader, the commands and the engine's preview path all share.
//
// Choke/mute membership is PER LAYER (a voice inherits both from its layer);
// 0 means "no group", 1..kMax(kChokeGroups/kMuteGroups) names the group.
// outputTrackId is persisted but fixed to master (kNoTrackId) in v3 — any other
// value is refused, naming story 13 (the field's shape is forward-compatible
// without adding routing now).
//==============================================================================
struct PadLayer
{
    juce::String hashHex;            // lowercase hex content hash — never a path (AD-9)
    int level = gc::core::kDefaultLevel;    // 0..1000, 1000 = unity (displayed as dB)
    int pan = gc::core::kDefaultPan;        // -100..100, 0 = centre
    int tune = gc::core::kDefaultTune;      // -24..+24 semitones, the literal ratio table (no cents)
    int filterType = 0;              // 0 off, 1 LP, 2 HP
    int filterCutoffStep = 0;        // 0..63 into kFilterCutoffHz (log-spaced 20 Hz..20 kHz)
    int filterResonance = 0;         // 0..100
    int envAttackMs = gc::core::kDefaultEnvAttackMs;    // 0..2000
    int envDecayMs = gc::core::kDefaultEnvDecayMs;      // 0..2000
    int envSustain = gc::core::kDefaultEnvSustain;      // 0..100 %
    int envReleaseMs = gc::core::kDefaultEnvReleaseMs;  // 0..4000
    int bandLow = gc::core::kDefaultBandLow;    // 1..127, low <= high (inclusive bands; overlaps layer)
    int bandHigh = gc::core::kDefaultBandHigh;  // 1..127
    int chokeGroup = 0;              // 0..8 (0 = none)
    int muteGroup = 0;               // 0..8 (0 = none)

    bool operator== (const PadLayer&) const = default;
};

//==============================================================================
// Story 12 (CAP-7): one zone of a MELODIC program — a multisampled
// instrument's slice. The zone's sample hash is ALWAYS a doc asset (the
// assignment⇔asset invariant extends to zones — the loader refuses an
// asset-less zone, naming the hash). The zone's key range is inclusive
// 0..127 with low <= high (an INVERTED or out-of-range range is refused
// naming the bounds — a zero-width range is owner-ruled legal, memlog 104;
// overlapping ranges are legal — containment ORDER decides, the
// first zone whose keyLow..keyHigh contains the note and whose band contains
// the velocity sounds). The zone's root is its keyLow (the chromatic
// decision: no root-key field — the sample sounds as recorded at keyLow and
// pitch-shifts across its range; the per-zone tune offsets it through the
// locked ±24 table). The loop points persist in the pool ENTRY'S STORED-RATE
// domain (the peaks/source-card's displayed domain — the editor stays honest
// across save/reload); the engine's derivation converts them to project-rate
// frames exactly once (one documented round-nearest scale — the RT never
// converts, AD-6). loopEnd 0 = no loop (the one-shot read).
//
// A melodic zone has NO level/pan, NO filter/envelope and NO choke/mute of
// its own: the program-level SHARED filter/env is CAP-7's THE one, and
// choke/mute groups are drum-only (the Never list).
//==============================================================================
struct InstrumentZone
{
    juce::String hashHex;            // lowercase hex content hash — never a path (AD-9)
    int keyLow = gc::core::kMinNote;             // 0..127, low <= high (the zone's root key)
    int keyHigh = gc::core::kMaxNote;            // 0..127
    int bandLow = gc::core::kDefaultBandLow;     // 1..127, low <= high (inclusive)
    int bandHigh = gc::core::kDefaultBandHigh;   // 1..127
    int tune = gc::core::kDefaultTune;           // -24..+24 semitones, the literal ratio table
    std::int64_t loopStart = gc::core::kLoopNone;   // stored-rate sample positions, 0 <= start <= end
    std::int64_t loopEnd = gc::core::kLoopNone;     // loopEnd 0 = no loop

    bool operator== (const InstrumentZone&) const = default;
};

struct PadProgram
{
    int bank = 0;                    // 0..kPadBanks-1
    int pad = 0;                     // 0..kPadsPerBank-1
    std::int64_t outputTrackId = gc::core::kNoTrackId;   // v3: master only (kNoTrackId)
    // Story 12: the kind discriminator (0 drum, 1 melodic) with an EXCLUSIVE
    // payload — drum programs carry `layers` (1..kMaxLayersPerPad) and no
    // zones; melodic programs carry `zones` (1..kMaxInstrumentZones) and no
    // layers, plus the program-level SHARED filter/env (the melodic card's
    // one card edits once for all zones). isValidPadProgram enforces the
    // exclusivity; the v6→v7 migration reads every existing program as drum.
    int kind = gc::core::kPadProgramKindDrum;
    std::vector<PadLayer> layers;    // drum kind: 1..kMaxLayersPerPad — no empty program ever persists
    std::vector<InstrumentZone> zones;   // melodic kind: 1..kMaxInstrumentZones
    // The shared filter/env (melodic kind only; the ranges are the layer
    // constants — the shared card edits the SAME persisted ranges once for
    // all zones).
    int sharedFilterType = 0;                          // 0 off, 1 LP, 2 HP
    int sharedFilterCutoffStep = 0;                    // 0..63 into kFilterCutoffHz
    int sharedFilterResonance = 0;                     // 0..100
    int sharedEnvAttackMs = gc::core::kDefaultEnvAttackMs;    // 0..2000
    int sharedEnvDecayMs = gc::core::kDefaultEnvDecayMs;      // 0..2000
    int sharedEnvSustain = gc::core::kDefaultEnvSustain;      // 0..100 %
    int sharedEnvReleaseMs = gc::core::kDefaultEnvReleaseMs;  // 0..4000

    bool operator== (const PadProgram&) const = default;
};

//==============================================================================
// Story 9 (AD-24): the pattern is PROJECT state — persisted (container v5),
// command-mutated (SetStepCommand / SetPatternLengthCommand / SetSwingCommand),
// undoable. One project pattern (no variants; clips land in story 14): the
// length (1..64 16th slots), the MPC-style swing (50..100 %), the one project
// seed and the sparse step records.
//
// A step references (bank, pad, step): the Steps grid's rows are the 16 pads
// of the pane's selected bank, and a step triggers that pad's program exactly
// as a live hit does (owner decision, 2026-11-28 — option A). The persisted
// ranges live once in Constants.h's story-9 section and are enforced by ONE
// validator — isValidPattern/isValidPatternStep below — shared by the loader
// and the commands (AD-9); the scheduler resolves them (AD-15).
//
// `on` is a persisted field: a toggled-off step keeps its authored fields (a
// re-toggle restores them) and never fires. A slot ≥ the current length is a
// valid DORMANT record (it never fires until the length grows back) — the
// per-step rule validates the PERSISTED slot range 0..kMaxPatternLength-1, not
// the current length, so a length change never loses authored data.
//
// Story 10 (CAP-9): `offset` joins the persisted record — the signed sample
// residual to the slot's SWUNG 16th line (musical time, int64 samples at the
// project rate; the spine's consistency convention). It is PROJECT state
// through the same commands (SetStepCommand, the take's CommitTakeCommand and
// QuantiseCommand) and the ONE scheduler resolves it (AD-15: the offset is
// added to the slot's swung step time BEFORE the gate math). A record carries
// offset 0 until a take records a residual or a quantise moves it.
//
// Story 12 (CAP-7): `note` joins the persisted record — the drum sentinel
// kNoteUnset (−1) or the melodic note 0..127 that qualifies the record.
// Records are unique per (bank, pad, step, NOTE): a chord on one pad is
// several note-keyed records on the same slot, and the scheduler resolves
// each with its note so the RT replays pitch-exact. A drum record keeps −1
// and renders exactly as before.
//==============================================================================
struct PatternStep
{
    int bank = 0;                                        // 0..kPadBanks-1
    int pad = 0;                                         // 0..kPadsPerBank-1
    int step = 0;                                        // the 16th slot, 0..kMaxPatternLength-1
    int on = 0;                                          // 0 or 1 (off keeps the authored fields, silent)
    int velocity = gc::core::kDefaultCaptureVelocity;    // 1..127 (a new step takes the capture tier)
    int probability = gc::core::kDefaultStepProbability; // 0..100 %
    int ratchet = gc::core::kDefaultRatchet;             // 1..4 sub-hits
    int length = gc::core::kDefaultStepLengthPercent;    // story 21: % of one 16th (0 = natural decay, cap 6400)
    std::int64_t offset = 0;                             // story 10: signed samples to the slot's swung line
    int note = gc::core::kNoteUnset;                     // story 12: the drum sentinel or the melodic note 0..127

    bool operator== (const PatternStep&) const = default;
};

struct Pattern
{
    int length = gc::core::kDefaultPatternLength;   // 16th slots per pass, 1..64
    int swing = gc::core::kDefaultSwingPercent;     // MPC-style swing, 50..100 %
    std::uint64_t seed = gc::core::kDefaultProjectSeed;   // the ONE project seed (AD-15)
    std::vector<PatternStep> steps;                 // ≤ kMaxPatternSteps; at most one per (bank, pad, step, note)

    bool operator== (const Pattern&) const = default;
};

//==============================================================================
// Story 14 (AD-24): a CLIP is PROJECT state — persisted (container v9),
// command-mutated (AddClipCommand / SetClipCommand / RemoveClipCommand /
// LoadClipCommand), undoable. It is a per-track variant of the routed pads'
// pattern rows: a snapshot captured from the CURRENT pattern rows of the pads
// routed to that track (D1) — the pad list (padId = bank * kPadsPerBank + pad)
// is FROZEN at capture and the steps are the existing PatternStep records for
// those pads, verbatim. All clips inherit the ONE pattern's length/swing/seed
// grid (no per-clip pattern length/swing/seed anywhere — the engine composes
// the composite per re-scope and the RT consumes one resolved window as
// today). A clip's events fire through its pads' CURRENT program routing
// wherever that now points. The follow kinds are the locked Constants set
// {none, nextInTrack} (D12).
//==============================================================================
struct Clip
{
    std::int64_t id = 0;         // unique, nonzero, never recycled (the max+1 allocator is the commands' rule)
    std::int64_t trackId = 0;    // the owning doc track id
    juce::String name;           // 1..kMaxClipNameChars (capture auto-names "Clip N", D7)
    int lengthBars = gc::core::kMinClipLengthBars;   // 1..kMaxArrangementBars
    int follow = gc::core::kClipFollowNone;          // the locked follow-kind set (D12)
    std::vector<int> pads;               // the captured pad ids (unique, in range, ≥ 1 — a pad-less clip refuses)
    std::vector<PatternStep> steps;      // the captured pads' frozen records (each valid, each naming a captured pad)

    bool operator== (const Clip&) const = default;
};

// One arrangement span (story 14, AD-24): PROJECT state — persisted (v9),
// command-mutated (CommitArrangementCommand / SetSpanCommand), undoable. The
// bar-aligned half-open window [startBar, endBar) one clip occupies on the
// timeline; the lane is the clip's own track (the span carries no track).
struct ArrangementSpan
{
    std::int64_t clipId = 0;   // names a doc clip (an orphan span is refused at load)
    int startBar = 0;          // 0..kMaxArrangementBars-1
    int endBar = 0;            // startBar < endBar <= kMaxArrangementBars

    bool operator== (const ArrangementSpan&) const = default;
};

//==============================================================================
// Story 15 (AD-24): an audio REGION is PROJECT state — persisted (container
// v10), command-mutated (AddRegionCommand / SetRegionCommand /
// RemoveRegionCommand), undoable. It places a library asset's audio on a
// track's timeline: bar-aligned placement on the story-14 span grid (D2 — a
// move is a whole-bar move, so the start sample re-derives from the bar grid
// on every load), sample-accurate trim inside the region (the source's in/out
// points), linear outer-edge fades (D8) and the region loop. The hash is
// ALWAYS a doc asset (the assignment⇔asset invariant extends to regions);
// sourceOffsetFrames/sourceLengthFrames are PROJECT-RATE frames (the canonical
// stream cache's domain — D3), never a stored-rate index.
//==============================================================================
struct AudioRegion
{
    std::int64_t id = 0;             // unique, nonzero, never recycled (the max+1 allocator is the commands' rule)
    std::int64_t trackId = 0;        // the owning doc track id
    juce::String name;               // 1..kMaxRegionNameChars (assign auto-names "Region N", D1)
    juce::String hashHex;            // lowercase hex content hash — always a doc asset (AD-9)
    int startBar = 0;                // 0..kMaxArrangementBars-1 (the bar-aligned placement, D2)
    int lengthBars = gc::core::kMinRegionLengthBars;   // >= 1 with startBar + lengthBars <= kMaxArrangementBars
    std::int64_t sourceOffsetFrames = 0;   // trim in, project-rate frames (>= 0)
    std::int64_t sourceLengthFrames = 1;   // trim length (>= 1; offset + length <= kMaxDecodedSamples)
    std::int64_t fadeInFrames = 0;         // linear fade over the region's outer start edge (0 = none)
    std::int64_t fadeOutFrames = 0;        // linear fade over the region's outer end edge (0 = none)
    int loop = 0;                    // 0/1 (D8: on = the trimmed source repeats until lengthBars elapse)

    bool operator== (const AudioRegion&) const = default;
};

struct ProjectDoc
{
    int formatVersion = kCurrentFormatVersion;  // provenance: the loaded file's version (equality ignores it)
    int sampleRate = 48000;           // Hz
    int tempoMilliBpm = kDefaultTempoMilliBpm;   // thousandths of a BPM; 120000 = 120.000 BPM
    int captureVelocity = gc::core::kDefaultCaptureVelocity;   // story 8: the capture tier, one of the locked {50, 90, 120} (Medium the default)
    // Story 10 (AD-24): count-in bars and quantise strength are PROJECT state
    // (the capture-tier per-field template) — undoable through the
    // SetCountInBars / SetQuantiseStrength commands; the ONE persisted ranges
    // live in Constants.h's story-10 section.
    int countInBars = gc::core::kDefaultCountInBars;             // 0..2 (0 = the capture opens at the play boundary)
    int quantiseStrength = gc::core::kDefaultQuantiseStrength;   // 0..100 %
    std::vector<Track> tracks;
    // Story 13 (AD-24/D6): the master bus — the doc's one master block (level +
    // the two insert slots). Persisted beside `tracks` (container v8).
    MasterBus master;
    std::vector<AssetRef> assets;
    std::vector<PadProgram> pads;     // sparse: at most one program per (bank, pad)
    // Story 9 (AD-24): the pattern — the typed struct is its one home (the
    // former `patterns` var placeholder retired with v5).
    Pattern pattern;
    // Story 14 (AD-24): the clips and the arrangement spans — PROJECT state
    // (persisted with v9), command-mutated (the clip/span commands in
    // DocCommands.h), undoable. The typed vectors are their one home (the
    // placeholder objects retired with v9).
    std::vector<Clip> clips;
    std::vector<ArrangementSpan> arrangement;
    // Story 15 (AD-24): the audio regions — PROJECT state (persisted with v10),
    // command-mutated (the region commands in DocCommands.h), undoable. The
    // typed vector is its one home (the clips/arrangement pattern).
    std::vector<AudioRegion> regions;
    // Story 16a (AD-24): the 8 bank display names — PROJECT state (persisted
    // with v11), command-mutated (ImportPadKitCommand's bank-name slots),
    // undoable. Empty reads/renders as "Bank N" (the PadGrid's BankRow rule);
    // the ONE writer is the pack-import command.
    std::array<juce::String, gc::core::kPadBanks> bankNames {};

    bool operator== (const ProjectDoc& other) const
    {
        // The placeholder sections compare by serialized JSON text: var equality
        // for objects is pointer identity, which would silently weaken once the
        // sections hold real (distinct) objects from a parse.
        //
        // formatVersion is PROVENANCE, not content (triage #3): it records which
        // file version a doc was loaded from, so a v1-loaded doc compares equal
        // to its own re-saved/reloaded form (the writer always stamps the build's
        // current version). Content equality ignores it — the same rule the
        // LibraryIndex migration uses.
        return sampleRate == other.sampleRate
            && tempoMilliBpm == other.tempoMilliBpm
            && captureVelocity == other.captureVelocity
            && countInBars == other.countInBars
            && quantiseStrength == other.quantiseStrength
            && tracksEqualSemantics (tracks, other.tracks)
            && master == other.master
            && assets == other.assets
            && pads == other.pads
            && pattern == other.pattern
            // Story 14: the typed clip/span vectors compare structurally (the
            // placeholder JSON::toString compare retired with v9).
            && clips == other.clips
            && arrangement == other.arrangement
            // Story 15: the typed region vector compares structurally too.
            && regions == other.regions
            // Story 16a: the bank display names compare elementwise (they are
            // plain display strings — part of the doc's content equality).
            && bankNames == other.bankNames;
    }

private:
    // Story 13: the insert rows' SEMANTIC equality — a track constructed in
    // memory carries an EMPTY inserts vector, the loaded record carries the
    // four-slot fixed row (the loader's canonical shape); both denote the same
    // four slots, empty by default. The doc equality reads the slots, not the
    // vector shape (the loaded == its own re-saved form rule, AD-9).
    [[nodiscard]] static bool sameTrack (const Track& a, const Track& b)
    {
        if (! (a.id == b.id && a.name == b.name && a.level == b.level && a.pan == b.pan && a.sends == b.sends))
            return false;
        for (int i = 0; i < gc::core::kMaxInsertsPerTrack; ++i)
        {
            const InsertSlot& slotA = (std::size_t) i < a.inserts.size() ? a.inserts[(std::size_t) i] : emptyInsertSlot();
            const InsertSlot& slotB = (std::size_t) i < b.inserts.size() ? b.inserts[(std::size_t) i] : emptyInsertSlot();
            if (! (slotA == slotB))
                return false;
        }
        return true;
    }

    [[nodiscard]] static bool tracksEqualSemantics (const std::vector<Track>& a, const std::vector<Track>& b)
    {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (! sameTrack (a[i], b[i]))
                return false;
        return true;
    }

    [[nodiscard]] static const InsertSlot& emptyInsertSlot()
    {
        static const InsertSlot slot {};
        return slot;
    }

public:
};

//==============================================================================
// AD-9: one core serializer. The docToVar/docFromVar pair below is the only
// place the doc's JSON encoding is defined; the container and the library index
// are serialized through it (the index has its own minimal codec).
//==============================================================================

namespace detail
{
// inline (not anonymous-namespace): these live in a header, and unused static
// functions would trip -Wunused-function under the non-MSVC -Werror build.

// juce::var holds several numeric flavours; the persisted integers must arrive
// as integers (never floats or bools) so a hand-edited file cannot drift.
inline bool varToInt (const juce::var& v, std::int64_t& out)
{
    if (! (v.isInt() || v.isInt64()))
        return false;
    // Two steps: a direct var->int64 cast is ambiguous under clang (var has
    // several numeric conversion operators).
    out = v.isInt() ? (std::int64_t) (int) v : (std::int64_t) (std::int64_t) v;
    return true;
}

inline bool varToInt (const juce::var& v, int& out)
{
    std::int64_t wide = 0;
    if (! detail::varToInt (v, wide) || wide < (std::int64_t) std::numeric_limits<int>::min() || wide > (std::int64_t) std::numeric_limits<int>::max())
        return false;
    out = (int) wide;
    return true;
}

inline bool requireInt (const juce::DynamicObject* object, const char* name, std::int64_t& out, juce::String& outReason)
{
    if (object == nullptr || ! detail::varToInt (object->getProperty (name), out))
    {
        outReason = juce::String ("missing or non-integer field '") + name + "'";
        return false;
    }
    return true;
}

inline bool requireInt (const juce::DynamicObject* object, const char* name, int& out, juce::String& outReason)
{
    std::int64_t wide = 0;
    if (! detail::requireInt (object, name, wide, outReason))
        return false;
    if (wide < (std::int64_t) std::numeric_limits<int>::min() || wide > (std::int64_t) std::numeric_limits<int>::max())
    {
        outReason = juce::String ("field '") + name + "' is out of the 32-bit integer range";
        return false;
    }
    out = (int) wide;
    return true;
}

inline bool isHexString (const juce::String& s)
{
    if (s.isEmpty())
        return false;
    for (const auto c : s)
        if (! ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return false;
    return true;
}

// THE content-hash validator (triage #1/#37 — one rule, one implementation):
// exactly 64 LOWERCASE hex digits, the importer's SHA-256 form. The pad loader,
// the pad command and the persisted-history factory all call this; no
// hand-rolled duplicate anywhere. Callers canonicalise (toLowerCase) BEFORE
// calling it, so uppercase input is a caller concern, never a second validator.
inline bool isContentHash64 (const juce::String& s)
{
    if (s.length() != 64)
        return false;
    for (const auto c : s)
        if (! ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    return true;
}
} // namespace detail

//==============================================================================
// Story 13 (AD-9): the ONE insert validator — the loader, the commands and the
// engine's derivation all call THIS (no second copy anywhere). `masterSlot`
// selects the slot budget (kMaxMasterInserts for the master's two slots,
// kMaxInsertsPerTrack for a track's four). The refusal names the budget/type
// set with the numbers.
//==============================================================================
[[nodiscard]] inline bool isValidInsertSlot (const InsertSlot& insert, bool masterSlot, juce::String& outReason)
{
    const int slotBudget = masterSlot ? gc::core::kMaxMasterInserts : gc::core::kMaxInsertsPerTrack;
    if (insert.slot < 0 || insert.slot >= slotBudget)
    {
        outReason = juce::String ("insert slot ") + juce::String (insert.slot) + " is outside 0.."
                        + juce::String (slotBudget - 1) + " (the "
                        + (masterSlot ? juce::String (gc::core::kMaxMasterInserts) : juce::String (gc::core::kMaxInsertsPerTrack))
                        + "-slot budget)";
        return false;
    }
    if (insert.type == gc::core::kEffectNone)
    {
        // The empty slot: every parameter entry must carry the untouched 0
        // (a parameter row on an empty slot is malformed — the type owns the
        // row's meaning).
        for (int i = 0; i < gc::core::kInsertParamCount; ++i)
            if (insert.params[i] != 0)
            {
                outReason = juce::String ("an empty insert slot (type 0) carries a parameter (")
                                + juce::String (i) + " = " + juce::String (insert.params[i]) + ")";
                return false;
            }
        return true;
    }
    int typeIndex = -1;
    for (int t = 0; t < gc::core::kEffectTypeCount; ++t)
        if (gc::core::kEffectTypeIds[t] == insert.type)
        {
            typeIndex = t;
            break;
        }
    if (typeIndex < 0)
    {
        outReason = juce::String ("insert type ") + juce::String (insert.type)
                        + " is outside the built-in set {0 none, 1 filter, 2 EQ, 3 compressor, 4 delay, 5 reverb, 6 saturation}";
        return false;
    }
    for (int i = 0; i < gc::core::kEffectParamCounts[typeIndex]; ++i)
    {
        const auto& range = gc::core::kEffectParamRanges[typeIndex][i];
        if (insert.params[i] < range.min || insert.params[i] > range.max)
        {
            outReason = juce::String ("insert type ") + juce::String (insert.type) + " parameter "
                            + juce::String (i) + " value " + juce::String (insert.params[i])
                            + " is outside " + juce::String (range.min) + ".." + juce::String (range.max);
            return false;
        }
    }
    // The row's untouched entries stay 0 (the strict rule: a type's parameter
    // count owns the row; anything past it is malformed, never defaulted).
    for (int i = gc::core::kEffectParamCounts[typeIndex]; i < gc::core::kInsertParamCount; ++i)
        if (insert.params[i] != 0)
        {
            outReason = juce::String ("insert type ") + juce::String (insert.type) + " parameter "
                            + juce::String (i) + " is outside the type's "
                            + juce::String (gc::core::kEffectParamCounts[typeIndex]) + "-parameter row";
            return false;
        }
    return true;
}

// The insert codec, shared with the undo commands (their inverse diffs carry
// insert slots) and the master block. Story 13: the typed row — slot/type/
// params all integers (the strict rule; the ONE validator owns the ranges).
[[nodiscard]] inline juce::var insertToVar (const InsertSlot& insert)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("slot", insert.slot);
    object->setProperty ("type", insert.type);
    juce::Array<juce::var> params;
    for (int i = 0; i < gc::core::kInsertParamCount; ++i)
        params.add (insert.params[i]);
    object->setProperty ("params", params);
    return juce::var (object);
}

// `masterSlot` threads the slot budget through the ONE validator
// (isValidInsertSlot): the master's two slots (D6) or a track's four. The
// undo factory's rebuilds pass the default (the track budget — the wider
// check; the setInsert factory branch re-checks the target's own budget).
[[nodiscard]] inline bool insertFromVar (const juce::var& v, InsertSlot& outInsert, juce::String& outReason,
                                         bool masterSlot = false)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "insert record is not a JSON object";
        return false;
    }
    if (! detail::requireInt (object, "slot", outInsert.slot, outReason)
        || ! detail::requireInt (object, "type", outInsert.type, outReason))
    {
        outReason = "insert record lacks an integer field (" + outReason + ")";
        return false;
    }
    const auto paramsVar = object->getProperty ("params");
    if (! paramsVar.isArray() || paramsVar.getArray()->size() != gc::core::kInsertParamCount)
    {
        outReason = juce::String ("insert record's 'params' is not a ") + juce::String (gc::core::kInsertParamCount)
                        + "-entry integer array";
        return false;
    }
    for (int i = 0; i < gc::core::kInsertParamCount; ++i)
        if (! detail::varToInt ((*paramsVar.getArray())[i], outInsert.params[i]))
        {
            outReason = juce::String ("insert record's params entry ") + juce::String (i) + " is not an integer";
            return false;
        }
    if (! isValidInsertSlot (outInsert, masterSlot, outReason))
        return false;
    return true;
}

[[nodiscard]] inline juce::var masterToVar (const MasterBus& master)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("level", master.level);
    juce::Array<juce::var> inserts;
    for (int i = 0; i < gc::core::kMaxMasterInserts; ++i)
        inserts.add (insertToVar (master.inserts[i]));
    object->setProperty ("inserts", inserts);
    return juce::var (object);
}

[[nodiscard]] inline bool masterFromVar (const juce::var& v, MasterBus& outMaster, juce::String& outReason)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "master record is not a JSON object";
        return false;
    }
    if (! detail::requireInt (object, "level", outMaster.level, outReason))
    {
        outReason = "the master record requires the integer 'level' (" + outReason + ")";
        return false;
    }
    if (outMaster.level < 0 || outMaster.level > 1000)
    {
        outReason = juce::String ("master level ") + juce::String (outMaster.level) + " is outside 0..1000";
        return false;
    }
    const auto insertsVar = object->getProperty ("inserts");
    if (! insertsVar.isArray() || insertsVar.getArray()->size() != gc::core::kMaxMasterInserts)
    {
        outReason = juce::String ("the master record's 'inserts' is not a ") + juce::String (gc::core::kMaxMasterInserts)
                        + "-entry array";
        return false;
    }
    for (int i = 0; i < gc::core::kMaxMasterInserts; ++i)
    {
        outMaster.inserts[i] = InsertSlot {};
        outMaster.inserts[i].slot = i;
        // The master's slots validate against the MASTER budget (D6) — the
        // ONE validator's masterSlot side, not the track budget.
        if (! insertFromVar ((*insertsVar.getArray())[i], outMaster.inserts[i], outReason, /*masterSlot*/ true))
        {
            outReason = juce::String ("bad master insert entry ") + juce::String (i) + ": " + outReason;
            return false;
        }
    }
    return true;
}

// Track codec, shared with the undo commands (their inverse diffs carry tracks).
[[nodiscard]] inline juce::var trackToVar (const Track& track)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("id", (std::int64_t) track.id);
    object->setProperty ("name", track.name);
    object->setProperty ("level", track.level);
    object->setProperty ("pan", track.pan);

    juce::Array<juce::var> sends;
    for (const auto& send : track.sends)
    {
        auto* sendObject = new juce::DynamicObject();
        sendObject->setProperty ("bus", send.bus);
        sendObject->setProperty ("amount", send.amount);
        sends.add (juce::var (sendObject));
    }
    object->setProperty ("sends", sends);

    // Story 13: only NON-EMPTY slots persist (an empty slot is the
    // constructor's default — the doc's shape carries the typed row whole).
    juce::Array<juce::var> inserts;
    for (const auto& insert : track.inserts)
        if (insert.type != gc::core::kEffectNone)
            inserts.add (insertToVar (insert));
    object->setProperty ("inserts", inserts);

    return juce::var (object);
}

[[nodiscard]] inline bool trackFromVar (const juce::var& v, Track& outTrack, juce::String& outReason,
                                        int formatVersion = kCurrentFormatVersion)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "track is not a JSON object";
        return false;
    }

    std::int64_t id = 0;
    if (! detail::requireInt (object, "id", id, outReason))
        return false;
    outTrack.id = id;

    outTrack.name = object->getProperty ("name").toString();

    if (! detail::requireInt (object, "level", outTrack.level, outReason))
        return false;
    if (! detail::requireInt (object, "pan", outTrack.pan, outReason))
        return false;
    if (outTrack.level < 0 || outTrack.level > 1000)
    {
        outReason = juce::String ("track '") + outTrack.name + "': level " + juce::String (outTrack.level) + " is outside 0..1000";
        return false;
    }
    if (outTrack.pan < -100 || outTrack.pan > 100)
    {
        outReason = juce::String ("track '") + outTrack.name + "': pan " + juce::String (outTrack.pan) + " is outside -100..100";
        return false;
    }

    outTrack.sends.clear();
    const auto sendsVar = object->getProperty ("sends");
    if (! sendsVar.isArray())
    {
        outReason = juce::String ("track '") + outTrack.name + "': 'sends' is not an array";
        return false;
    }
    for (const auto& sendVar : *sendsVar.getArray())
    {
        auto* sendObject = sendVar.getDynamicObject();
        Send send;
        if (! detail::requireInt (sendObject, "bus", send.bus, outReason) || ! detail::requireInt (sendObject, "amount", send.amount, outReason))
        {
            outReason = juce::String ("track '") + outTrack.name + "': bad send entry (" + outReason + ")";
            return false;
        }
        if (send.bus < 1 || send.bus > gc::core::kMaxSendBuses || send.amount < 0 || send.amount > 127)
        {
            outReason = juce::String ("track '") + outTrack.name + "': send bus/amount outside 1.." + juce::String (gc::core::kMaxSendBuses) + "/0..127";
            return false;
        }
        outTrack.sends.push_back (send);
    }

    outTrack.inserts.clear();
    for (int i = 0; i < gc::core::kMaxInsertsPerTrack; ++i)
        outTrack.inserts.push_back (InsertSlot {});
    const auto insertsVar = object->getProperty ("inserts");
    if (! insertsVar.isArray())
    {
        outReason = juce::String ("track '") + outTrack.name + "': 'inserts' is not an array";
        return false;
    }
    // Story 13 (AD-9): the version split. A v7 (or older) file's insert
    // entries carry the placeholder STRING typeName — they never named a real
    // effect, so they read as EMPTY slots (the whole array is the migration's
    // no-op). A v8 record is strict: every entry through the ONE validator,
    // and no two entries may name the same slot (a silent last-wins would
    // drop the earlier entry's row — refused, naming the slot).
    if (formatVersion < 8)
        return true;
    bool seenSlots[gc::core::kMaxInsertsPerTrack] {};
    for (const auto& insertVar : *insertsVar.getArray())
    {
        InsertSlot insert;
        if (! insertFromVar (insertVar, insert, outReason))
        {
            outReason = juce::String ("track '") + outTrack.name + "': bad insert entry (" + outReason + ")";
            return false;
        }
        if (insert.slot < 0 || insert.slot >= gc::core::kMaxInsertsPerTrack)
        {
            outReason = juce::String ("track '") + outTrack.name + "': insert slot " + juce::String (insert.slot)
                            + " is outside 0.." + juce::String (gc::core::kMaxInsertsPerTrack - 1);
            return false;
        }
        if (seenSlots[insert.slot])
        {
            outReason = juce::String ("track '") + outTrack.name + "': duplicate insert entry for slot "
                            + juce::String (insert.slot);
            return false;
        }
        seenSlots[insert.slot] = true;
        outTrack.inserts[(std::size_t) insert.slot] = insert;
    }

    return true;
}

// Asset codec, shared with the undo commands (their inverse diffs carry asset
// refs). Assets are hex content hashes, never paths (AD-9).
[[nodiscard]] inline juce::var assetToVar (const AssetRef& asset)
{
    auto* assetObject = new juce::DynamicObject();
    assetObject->setProperty ("hash", asset.hashHex);
    return juce::var (assetObject);
}

[[nodiscard]] inline bool assetFromVar (const juce::var& v, AssetRef& outAsset, juce::String& outReason)
{
    auto* object = v.getDynamicObject();
    outAsset.hashHex = object != nullptr ? object->getProperty ("hash").toString() : juce::String();
    if (! detail::isHexString (outAsset.hashHex))
    {
        outReason = "asset record has an empty or non-hex hash (assets are hex content hashes, never paths)";
        return false;
    }
    // AD-9: the canonical form is lowercase — case variants must never diverge
    // or dodge the duplicate-add refusal.
    outAsset.hashHex = outAsset.hashHex.toLowerCase();
    return true;
}

//==============================================================================
// Story 7 program codec, shared with the undo commands (their inverse diffs
// carry pad programs). Ranges come from the same core constants the loader,
// the commands and the UI all read (AD-8), and the whole-record rule is the ONE
// validator (isValidPadProgram) — no hand-rolled second copy anywhere. The hash
// discipline is the ONE content-hash validator (isContentHash64); the input is
// canonicalised lowercase first, then validated.
//
// Story 12 (AD-9): the codec gains the kind discriminator, the zone records
// and the shared filter/env fields. `formatVersion` threads the v6-lenient /
// v7-strict split: a v6 (or older) record reads kind drum with the defaults
// for every new field (the story-10 migration style); a v7 record REQUIRES
// the kind and every persisted field as integers (the layer record's strict
// rule — a dropped key is malformed, never defaulted). The default keeps
// every caller strict (the build's own writer always stamps the current
// version); the loader passes the loaded file's version.
//==============================================================================

[[nodiscard]] inline juce::var zoneToVar (const InstrumentZone& zone)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("hash", zone.hashHex);
    object->setProperty ("keyLow", zone.keyLow);
    object->setProperty ("keyHigh", zone.keyHigh);
    object->setProperty ("bandLow", zone.bandLow);
    object->setProperty ("bandHigh", zone.bandHigh);
    object->setProperty ("tune", zone.tune);
    object->setProperty ("loopStart", (std::int64_t) zone.loopStart);
    object->setProperty ("loopEnd", (std::int64_t) zone.loopEnd);
    return juce::var (object);
}

[[nodiscard]] inline bool zoneFromVar (const juce::var& v, InstrumentZone& outZone, juce::String& outReason)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "zone record is not a JSON object";
        return false;
    }
    // Strict required-field rule (the layer record's rule): every persisted
    // field must arrive as an integer — a dropped key is malformed, never
    // defaulted (a silent default would let a hand-edited file drift).
    if (! detail::requireInt (object, "keyLow", outZone.keyLow, outReason)
        || ! detail::requireInt (object, "keyHigh", outZone.keyHigh, outReason)
        || ! detail::requireInt (object, "bandLow", outZone.bandLow, outReason)
        || ! detail::requireInt (object, "bandHigh", outZone.bandHigh, outReason)
        || ! detail::requireInt (object, "tune", outZone.tune, outReason)
        || ! detail::requireInt (object, "loopStart", outZone.loopStart, outReason)
        || ! detail::requireInt (object, "loopEnd", outZone.loopEnd, outReason))
    {
        outReason = "zone record lacks an integer field (" + outReason + ")";
        return false;
    }
    outZone.hashHex = object->getProperty ("hash").toString().toLowerCase();
    if (! detail::isContentHash64 (outZone.hashHex))
    {
        outReason = "zone record has an empty, short or non-hex hash (assets are 64-digit lowercase hex content hashes, never paths)";
        return false;
    }
    return true;
}

[[nodiscard]] inline juce::var layerToVar (const PadLayer& layer)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("hash", layer.hashHex);
    object->setProperty ("level", layer.level);
    object->setProperty ("pan", layer.pan);
    object->setProperty ("tune", layer.tune);
    object->setProperty ("filter", layer.filterType);
    object->setProperty ("cutoff", layer.filterCutoffStep);
    object->setProperty ("res", layer.filterResonance);
    object->setProperty ("attack", layer.envAttackMs);
    object->setProperty ("decay", layer.envDecayMs);
    object->setProperty ("sustain", layer.envSustain);
    object->setProperty ("release", layer.envReleaseMs);
    object->setProperty ("bandLow", layer.bandLow);
    object->setProperty ("bandHigh", layer.bandHigh);
    object->setProperty ("choke", layer.chokeGroup);
    object->setProperty ("mute", layer.muteGroup);
    return juce::var (object);
}

[[nodiscard]] inline bool layerFromVar (const juce::var& v, PadLayer& outLayer, juce::String& outReason)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "layer record is not a JSON object";
        return false;
    }
    // Strict required-field rule: every persisted field must arrive as an
    // integer — a dropped key is malformed, never defaulted (a silent default
    // would let a hand-edited file drift undetected).
    if (! detail::requireInt (object, "level", outLayer.level, outReason)
        || ! detail::requireInt (object, "pan", outLayer.pan, outReason)
        || ! detail::requireInt (object, "tune", outLayer.tune, outReason)
        || ! detail::requireInt (object, "filter", outLayer.filterType, outReason)
        || ! detail::requireInt (object, "cutoff", outLayer.filterCutoffStep, outReason)
        || ! detail::requireInt (object, "res", outLayer.filterResonance, outReason)
        || ! detail::requireInt (object, "attack", outLayer.envAttackMs, outReason)
        || ! detail::requireInt (object, "decay", outLayer.envDecayMs, outReason)
        || ! detail::requireInt (object, "sustain", outLayer.envSustain, outReason)
        || ! detail::requireInt (object, "release", outLayer.envReleaseMs, outReason)
        || ! detail::requireInt (object, "bandLow", outLayer.bandLow, outReason)
        || ! detail::requireInt (object, "bandHigh", outLayer.bandHigh, outReason)
        || ! detail::requireInt (object, "choke", outLayer.chokeGroup, outReason)
        || ! detail::requireInt (object, "mute", outLayer.muteGroup, outReason))
    {
        outReason = "layer record lacks an integer field (" + outReason + ")";
        return false;
    }
    outLayer.hashHex = object->getProperty ("hash").toString().toLowerCase();
    if (! detail::isContentHash64 (outLayer.hashHex))
    {
        outReason = "layer record has an empty, short or non-hex hash (assets are 64-digit lowercase hex content hashes, never paths)";
        return false;
    }
    return true;
}

// The one whole-record rule (declared here, after its helpers): ranges, the
// band pair's low<=high invariant, the layer count and the output routing.
// The loader, SetPadProgramCommand and the engine's preview path all
// call THIS (no hand-written second or third copy anywhere). `outReason` names
// the first refusal, with the persisted ranges spelled out.
//
// Story 12 (AD-9): the KIND rules extend it — the kind is exactly 0 (drum) or
// 1 (melodic); the shape is EXCLUSIVE (a drum program carries layers 1..4 and
// NO zones; a melodic program carries zones 1..kMaxInstrumentZones and NO
// layers — a mixed record is refused naming the field); a melodic zone's
// hash is a 64-digit content hash, its key range is 0..127 with low <= high,
// its band is the layer band's range with low <= high, its tune the locked
// ±24, and its loop points satisfy 0 <= loopStart <= loopEnd with loopEnd 0
// = no loop; the shared filter/env fields carry the layer constants' ranges.
//
// Story 13 (D5): `outputTrackId` names a doc track id or kNoTrackId (master).
// The doc's track ids travel in the `knownTrackIds` array (the loader builds
// it from the loaded tracks, the commands from the doc — ONE authority). A
// negative count means membership is NOT checked here (the persisted-history
// factory's documented leniency: a rebuilt record's route is re-validated by
// the command's own apply against the live doc); a negative id other than
// kNoTrackId is refused either way.
[[nodiscard]] inline bool isValidPadProgram (const PadProgram& program, juce::String& outReason,
                                             const std::int64_t* knownTrackIds = nullptr, int knownTrackIdCount = 0)
{
    if (program.bank < 0 || program.bank >= gc::core::kPadBanks || program.pad < 0 || program.pad >= gc::core::kPadsPerBank)
    {
        outReason = juce::String ("pad program bank/pad ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                        + " is outside 0.." + juce::String (gc::core::kPadBanks - 1)
                        + "/0.." + juce::String (gc::core::kPadsPerBank - 1);
        return false;
    }
    if (program.outputTrackId != gc::core::kNoTrackId)
    {
        // A negative id other than kNoTrackId is refused either way.
        if (program.outputTrackId < 0)
        {
            outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                            + " routes to a negative id (" + juce::String ((std::int64_t) program.outputTrackId)
                            + ", only " + juce::String ((std::int64_t) gc::core::kNoTrackId) + " = master is legal)";
            return false;
        }
        // The membership check runs when the caller passes a NON-NEGATIVE
        // count (the loader, the commands — an empty array refuses any track
        // id, the codec's documented shape). A NEGATIVE COUNT is the
        // persisted-history factory's documented leniency: the rebuilt
        // record's route re-validates at the command's own apply against the
        // live doc.
        if (knownTrackIdCount >= 0)
        {
            bool known = false;
            for (int i = 0; i < knownTrackIdCount; ++i)
                if (knownTrackIds != nullptr && knownTrackIds[i] == program.outputTrackId)
                {
                    known = true;
                    break;
                }
            if (! known)
            {
                outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                                + " routes to track id " + juce::String ((std::int64_t) program.outputTrackId)
                                + ", which is not a doc track id (known tracks: " + juce::String (knownTrackIdCount)
                                + "; " + juce::String ((std::int64_t) gc::core::kNoTrackId) + " = master)";
                return false;
            }
        }
    }
    if (program.kind != gc::core::kPadProgramKindDrum && program.kind != gc::core::kPadProgramKindMelodic)
    {
        outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                        + " carries kind " + juce::String (program.kind) + ", outside the kinds {0 drum, 1 melodic}";
        return false;
    }

    // The kind's exclusive shape: drum = layers and no zones; melodic = zones
    // and no layers. A mixed record is refused naming the offending field.
    if (program.kind == gc::core::kPadProgramKindDrum)
    {
        if (! program.zones.empty())
        {
            outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                            + " is drum kind but carries " + juce::String ((int) program.zones.size())
                            + " zones; the kind's shape is exclusive (drum carries layers, never zones)";
            return false;
        }
        if (program.layers.empty() || program.layers.size() > (std::size_t) gc::core::kMaxLayersPerPad)
        {
            outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                            + " carries " + juce::String ((int) program.layers.size()) + " layers, outside 1.."
                            + juce::String (gc::core::kMaxLayersPerPad) + " (no empty program ever persists)";
            return false;
        }
    }
    else
    {
        if (! program.layers.empty())
        {
            outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                            + " is melodic kind but carries " + juce::String ((int) program.layers.size())
                            + " layers; the kind's shape is exclusive (melodic carries zones, never layers)";
            return false;
        }
        if (program.zones.empty() || program.zones.size() > (std::size_t) gc::core::kMaxInstrumentZones)
        {
            outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                            + " carries " + juce::String ((int) program.zones.size()) + " zones, outside 1.."
                            + juce::String (gc::core::kMaxInstrumentZones) + " (no empty program ever persists)";
            return false;
        }
        // The shared filter/env card's ranges (the layer constants — ONE
        // range set, read here for the melodic kind).
        const juce::String sharedWhich = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                                             + " shared: ";
        if (program.sharedFilterType < 0 || program.sharedFilterType > 2)
        {
            outReason = sharedWhich + juce::String ("filter type ") + juce::String (program.sharedFilterType) + " is outside 0..2 (off/LP/HP)";
            return false;
        }
        if (program.sharedFilterCutoffStep < gc::core::kMinFilterCutoffStep || program.sharedFilterCutoffStep > gc::core::kMaxFilterCutoffStep)
        {
            outReason = sharedWhich + juce::String ("filter cutoff step ") + juce::String (program.sharedFilterCutoffStep)
                            + " is outside " + juce::String (gc::core::kMinFilterCutoffStep)
                            + ".." + juce::String (gc::core::kMaxFilterCutoffStep);
            return false;
        }
        if (program.sharedFilterResonance < gc::core::kMinFilterResonance || program.sharedFilterResonance > gc::core::kMaxFilterResonance)
        {
            outReason = sharedWhich + juce::String ("filter resonance ") + juce::String (program.sharedFilterResonance)
                            + " is outside " + juce::String (gc::core::kMinFilterResonance)
                            + ".." + juce::String (gc::core::kMaxFilterResonance);
            return false;
        }
        if (program.sharedEnvAttackMs < gc::core::kMinEnvAttackMs || program.sharedEnvAttackMs > gc::core::kMaxEnvAttackMs)
        {
            outReason = sharedWhich + juce::String ("attack ") + juce::String (program.sharedEnvAttackMs) + " ms is outside "
                            + juce::String (gc::core::kMinEnvAttackMs) + ".." + juce::String (gc::core::kMaxEnvAttackMs);
            return false;
        }
        if (program.sharedEnvDecayMs < gc::core::kMinEnvDecayMs || program.sharedEnvDecayMs > gc::core::kMaxEnvDecayMs)
        {
            outReason = sharedWhich + juce::String ("decay ") + juce::String (program.sharedEnvDecayMs) + " ms is outside "
                            + juce::String (gc::core::kMinEnvDecayMs) + ".." + juce::String (gc::core::kMaxEnvDecayMs);
            return false;
        }
        if (program.sharedEnvSustain < gc::core::kMinEnvSustain || program.sharedEnvSustain > gc::core::kMaxEnvSustain)
        {
            outReason = sharedWhich + juce::String ("sustain ") + juce::String (program.sharedEnvSustain) + "% is outside "
                            + juce::String (gc::core::kMinEnvSustain) + ".." + juce::String (gc::core::kMaxEnvSustain);
            return false;
        }
        if (program.sharedEnvReleaseMs < gc::core::kMinEnvReleaseMs || program.sharedEnvReleaseMs > gc::core::kMaxEnvReleaseMs)
        {
            outReason = sharedWhich + juce::String ("release ") + juce::String (program.sharedEnvReleaseMs) + " ms is outside "
                            + juce::String (gc::core::kMinEnvReleaseMs) + ".." + juce::String (gc::core::kMaxEnvReleaseMs);
            return false;
        }
    }

    for (std::size_t i = 0; i < program.layers.size(); ++i)
    {
        const auto& layer = program.layers[i];
        const juce::String which = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                                       + " layer " + juce::String ((int) i) + ": ";
        if (! detail::isContentHash64 (layer.hashHex))
        {
            outReason = which + "the hash is not a 64-digit lowercase hex content hash";
            return false;
        }
        if (layer.level < gc::core::kMinLevel || layer.level > gc::core::kMaxLevel)
        {
            outReason = which + juce::String ("level ") + juce::String (layer.level) + " is outside "
                            + juce::String (gc::core::kMinLevel) + ".." + juce::String (gc::core::kMaxLevel);
            return false;
        }
        if (layer.pan < gc::core::kMinPan || layer.pan > gc::core::kMaxPan)
        {
            outReason = which + juce::String ("pan ") + juce::String (layer.pan) + " is outside "
                            + juce::String (gc::core::kMinPan) + ".." + juce::String (gc::core::kMaxPan);
            return false;
        }
        if (layer.tune < gc::core::kMinTune || layer.tune > gc::core::kMaxTune)
        {
            outReason = which + juce::String ("tune ") + juce::String (layer.tune) + " is outside "
                            + juce::String (gc::core::kMinTune) + ".." + juce::String (gc::core::kMaxTune);
            return false;
        }
        if (layer.filterType < 0 || layer.filterType > 2)
        {
            outReason = which + juce::String ("filter type ") + juce::String (layer.filterType) + " is outside 0..2 (off/LP/HP)";
            return false;
        }
        if (layer.filterCutoffStep < gc::core::kMinFilterCutoffStep || layer.filterCutoffStep > gc::core::kMaxFilterCutoffStep)
        {
            outReason = which + juce::String ("filter cutoff step ") + juce::String (layer.filterCutoffStep)
                            + " is outside " + juce::String (gc::core::kMinFilterCutoffStep)
                            + ".." + juce::String (gc::core::kMaxFilterCutoffStep);
            return false;
        }
        if (layer.filterResonance < gc::core::kMinFilterResonance || layer.filterResonance > gc::core::kMaxFilterResonance)
        {
            outReason = which + juce::String ("filter resonance ") + juce::String (layer.filterResonance)
                            + " is outside " + juce::String (gc::core::kMinFilterResonance)
                            + ".." + juce::String (gc::core::kMaxFilterResonance);
            return false;
        }
        if (layer.envAttackMs < gc::core::kMinEnvAttackMs || layer.envAttackMs > gc::core::kMaxEnvAttackMs)
        {
            outReason = which + juce::String ("attack ") + juce::String (layer.envAttackMs) + " ms is outside "
                            + juce::String (gc::core::kMinEnvAttackMs) + ".." + juce::String (gc::core::kMaxEnvAttackMs);
            return false;
        }
        if (layer.envDecayMs < gc::core::kMinEnvDecayMs || layer.envDecayMs > gc::core::kMaxEnvDecayMs)
        {
            outReason = which + juce::String ("decay ") + juce::String (layer.envDecayMs) + " ms is outside "
                            + juce::String (gc::core::kMinEnvDecayMs) + ".." + juce::String (gc::core::kMaxEnvDecayMs);
            return false;
        }
        if (layer.envSustain < gc::core::kMinEnvSustain || layer.envSustain > gc::core::kMaxEnvSustain)
        {
            outReason = which + juce::String ("sustain ") + juce::String (layer.envSustain) + "% is outside "
                            + juce::String (gc::core::kMinEnvSustain) + ".." + juce::String (gc::core::kMaxEnvSustain);
            return false;
        }
        if (layer.envReleaseMs < gc::core::kMinEnvReleaseMs || layer.envReleaseMs > gc::core::kMaxEnvReleaseMs)
        {
            outReason = which + juce::String ("release ") + juce::String (layer.envReleaseMs) + " ms is outside "
                            + juce::String (gc::core::kMinEnvReleaseMs) + ".." + juce::String (gc::core::kMaxEnvReleaseMs);
            return false;
        }
        if (layer.bandLow < gc::core::kMinBandVelocity || layer.bandLow > gc::core::kMaxBandVelocity
            || layer.bandHigh < gc::core::kMinBandVelocity || layer.bandHigh > gc::core::kMaxBandVelocity
            || layer.bandLow > layer.bandHigh)
        {
            outReason = which + juce::String ("band ") + juce::String (layer.bandLow) + ".." + juce::String (layer.bandHigh)
                            + " is not inside " + juce::String (gc::core::kMinBandVelocity)
                            + ".." + juce::String (gc::core::kMaxBandVelocity) + " with low <= high";
            return false;
        }
        if (layer.chokeGroup < 0 || layer.chokeGroup > gc::core::kChokeGroups
            || layer.muteGroup < 0 || layer.muteGroup > gc::core::kMuteGroups)
        {
            outReason = which + juce::String ("choke/mute group ") + juce::String (layer.chokeGroup) + "/"
                            + juce::String (layer.muteGroup) + " is outside 0.."
                            + juce::String (gc::core::kChokeGroups);
            return false;
        }
    }
    // Story 12: the melodic kind's zone rows (drum programs carry none — the
    // exclusivity above; the loop only runs for a melodic record).
    for (std::size_t i = 0; i < program.zones.size(); ++i)
    {
        const auto& zone = program.zones[i];
        const juce::String which = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                                       + " zone " + juce::String ((int) i) + ": ";
        if (! detail::isContentHash64 (zone.hashHex))
        {
            outReason = which + "the hash is not a 64-digit lowercase hex content hash";
            return false;
        }
        if (zone.keyLow < gc::core::kMinNote || zone.keyLow > gc::core::kMaxNote
            || zone.keyHigh < gc::core::kMinNote || zone.keyHigh > gc::core::kMaxNote
            || zone.keyLow > zone.keyHigh)
        {
            outReason = which + juce::String ("key range ") + juce::String (zone.keyLow) + ".." + juce::String (zone.keyHigh)
                            + " is not inside " + juce::String (gc::core::kMinNote) + ".." + juce::String (gc::core::kMaxNote)
                            + " with low <= high (an INVERTED or out-of-range range is refused; zero-width is legal)";
            return false;
        }
        if (zone.bandLow < gc::core::kMinBandVelocity || zone.bandLow > gc::core::kMaxBandVelocity
            || zone.bandHigh < gc::core::kMinBandVelocity || zone.bandHigh > gc::core::kMaxBandVelocity
            || zone.bandLow > zone.bandHigh)
        {
            outReason = which + juce::String ("band ") + juce::String (zone.bandLow) + ".." + juce::String (zone.bandHigh)
                            + " is not inside " + juce::String (gc::core::kMinBandVelocity)
                            + ".." + juce::String (gc::core::kMaxBandVelocity) + " with low <= high";
            return false;
        }
        if (zone.tune < gc::core::kMinTune || zone.tune > gc::core::kMaxTune)
        {
            outReason = which + juce::String ("tune ") + juce::String (zone.tune) + " is outside "
                            + juce::String (gc::core::kMinTune) + ".." + juce::String (gc::core::kMaxTune);
            return false;
        }
        if (zone.loopStart < 0 || zone.loopEnd < 0 || zone.loopEnd < zone.loopStart)
        {
            outReason = which + juce::String ("loop points ") + juce::String ((std::int64_t) zone.loopStart) + ".."
                            + juce::String ((std::int64_t) zone.loopEnd) + " must satisfy 0 <= loopStart <= loopEnd"
                            + " (loopEnd 0 = no loop)";
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline juce::var programToVar (const PadProgram& program)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("bank", program.bank);
    object->setProperty ("pad", program.pad);
    // Story 13 (D5): the output field is a VALIDATED track id (kNoTrackId =
    // master; a doc track id otherwise) — the persisted shape is unchanged.
    object->setProperty ("output", (std::int64_t) program.outputTrackId);
    // Story 12: the kind discriminator + the exclusive payloads + the shared
    // filter/env. Both payload keys are always written (one empty by kind) so
    // the record's shape is uniform; the ONE validator's exclusivity rule
    // refuses a mixed record either way.
    object->setProperty ("kind", program.kind);
    juce::Array<juce::var> layers;
    for (const auto& layer : program.layers)
        layers.add (layerToVar (layer));
    object->setProperty ("layers", layers);
    juce::Array<juce::var> zones;
    for (const auto& zone : program.zones)
        zones.add (zoneToVar (zone));
    object->setProperty ("zones", zones);
    object->setProperty ("sharedFilter", program.sharedFilterType);
    object->setProperty ("sharedCutoff", program.sharedFilterCutoffStep);
    object->setProperty ("sharedRes", program.sharedFilterResonance);
    object->setProperty ("sharedAttack", program.sharedEnvAttackMs);
    object->setProperty ("sharedDecay", program.sharedEnvDecayMs);
    object->setProperty ("sharedSustain", program.sharedEnvSustain);
    object->setProperty ("sharedRelease", program.sharedEnvReleaseMs);
    return juce::var (object);
}

[[nodiscard]] inline bool programFromVar (const juce::var& v, PadProgram& outProgram, juce::String& outReason,
                                          int formatVersion = kCurrentFormatVersion,
                                          const std::int64_t* knownTrackIds = nullptr, int knownTrackIdCount = 0)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "pad program record is not a JSON object";
        return false;
    }
    if (! detail::requireInt (object, "bank", outProgram.bank, outReason)
        || ! detail::requireInt (object, "pad", outProgram.pad, outReason))
    {
        outReason = "bad pad program entry (" + outReason + ")";
        return false;
    }
    if (! detail::requireInt (object, "output", outProgram.outputTrackId, outReason))
    {
        outReason = "bad pad program entry (" + outReason + ")";
        return false;
    }

    // The kind: strictly required inside v7 (a dropped key is malformed,
    // never defaulted); below v7 the note path's precedent applies — an
    // ABSENT key reads the migrated drum default, a PRESENT key parses (the
    // persisted-history rebuild's lenient read: a v7-era history record of a
    // melodic program carries the kind and must rebuild melodic).
    const auto kindVar = object->getProperty ("kind");
    if (kindVar.isVoid())
    {
        if (formatVersion >= 7)
        {
            outReason = "a v7 pad program requires the kind as an integer (a dropped key is malformed, never defaulted)";
            return false;
        }
        outProgram.kind = gc::core::kPadProgramKindDrum;
    }
    else if (! detail::varToInt (kindVar, outProgram.kind))
    {
        outReason = "the pad program record's 'kind' is not an integer";
        return false;
    }

    // The shared filter/env fields: strictly required inside v7 (the layer
    // record's rule); below v7 the same lenient precedent — an ABSENT key
    // reads the migrated default, a PRESENT key parses as an integer.
    struct SharedField { const char* name; int* target; int defaultValue; };
    const SharedField sharedFields[7] =
    {
        { "sharedFilter",   &outProgram.sharedFilterType,      0 },
        { "sharedCutoff",   &outProgram.sharedFilterCutoffStep, 0 },
        { "sharedRes",      &outProgram.sharedFilterResonance,  0 },
        { "sharedAttack",   &outProgram.sharedEnvAttackMs,     gc::core::kDefaultEnvAttackMs },
        { "sharedDecay",    &outProgram.sharedEnvDecayMs,      gc::core::kDefaultEnvDecayMs },
        { "sharedSustain",  &outProgram.sharedEnvSustain,      gc::core::kDefaultEnvSustain },
        { "sharedRelease",  &outProgram.sharedEnvReleaseMs,    gc::core::kDefaultEnvReleaseMs },
    };
    for (const auto& field : sharedFields)
    {
        const auto fieldVar = object->getProperty (field.name);
        if (fieldVar.isVoid())
        {
            if (formatVersion >= 7)
            {
                outReason = juce::String ("a v7 pad program requires the integer '") + field.name
                                + "' field (a dropped key is malformed, never defaulted)";
                return false;
            }
            *field.target = field.defaultValue;
        }
        else if (! detail::varToInt (fieldVar, *field.target))
        {
            outReason = juce::String ("the pad program record's '") + field.name + "' is not an integer";
            return false;
        }
    }

    outProgram.layers.clear();
    const auto layersVar = object->getProperty ("layers");
    if (! layersVar.isArray())
    {
        outReason = "the pad program record's 'layers' is not an array";
        return false;
    }
    for (const auto& layerVar : *layersVar.getArray())
    {
        PadLayer layer;
        if (! layerFromVar (layerVar, layer, outReason))
        {
            outReason = "bad layer entry: " + outReason;
            return false;
        }
        outProgram.layers.push_back (std::move (layer));
    }

    // The zones (story 12): strictly parsed for every version (a v6 file
    // carries no zones key — an empty read; a v7 melodic record's zone
    // entries are strict from birth). A PRESENT key must be an array.
    outProgram.zones.clear();
    const auto zonesVar = object->getProperty ("zones");
    if (! zonesVar.isVoid())
    {
        if (! zonesVar.isArray())
        {
            outReason = "the pad program record's 'zones' is not an array";
            return false;
        }
        for (const auto& zoneVar : *zonesVar.getArray())
        {
            InstrumentZone zone;
            if (! zoneFromVar (zoneVar, zone, outReason))
            {
                outReason = "bad zone entry: " + outReason;
                return false;
            }
            outProgram.zones.push_back (std::move (zone));
        }
    }

    // The one whole-record rule (ranges, band pairs, kind exclusivity, layer/
    // zone counts, the routing id) — the same validator the commands and
    // the preview path call.
    if (! isValidPadProgram (outProgram, outReason, knownTrackIds, knownTrackIdCount))
        return false;
    return true;
}

// The single-field range rule the engine's PREVIEW path reads (AD-10 previews
// carry one persisted integer while it travels): one per-field authority,
// shared with the record validator above — a future layer field added to the
// preview path but not this rule would be the drift the review loop flagged.
// The band pair's low<=high invariant is deliberately NOT here: it is enforced
// at the COMMIT (isValidPadProgram), while an inverted intermediate previews
// nothing (the editor skips it) and never persists. The same holds for the
// story-12 key-range pair and the loop pair.
//
// Story 12: the melodic surface's fields join the SAME switch (no second
// copy) — the shared filter/env card edits the program-level fields, the zone
// rows edit the zone fields. Field indices:
// 0 level, 1 pan, 2 tune, 3 filter type, 4 cutoff step, 5 resonance,
// 6 attack, 7 decay, 8 sustain, 9 release, 10 choke, 11 mute,
// 12 bandLow, 13 bandHigh,
// 14 sharedFilter, 15 sharedCutoff, 16 sharedRes, 17 sharedAttack,
// 18 sharedDecay, 19 sharedSustain, 20 sharedRelease,
// 21 zoneKeyLow, 22 zoneKeyHigh, 23 zoneBandLow, 24 zoneBandHigh,
// 25 zoneTune, 26 zoneLoopStart, 27 zoneLoopEnd.
[[nodiscard]] inline bool isLayerFieldInRange (int fieldIndex, int value)
{
    switch (fieldIndex)
    {
        case 0:  return value >= gc::core::kMinLevel && value <= gc::core::kMaxLevel;
        case 1:  return value >= gc::core::kMinPan && value <= gc::core::kMaxPan;
        case 2:  return value >= gc::core::kMinTune && value <= gc::core::kMaxTune;
        case 3:  return value >= 0 && value <= 2;
        case 4:  return value >= gc::core::kMinFilterCutoffStep && value <= gc::core::kMaxFilterCutoffStep;
        case 5:  return value >= gc::core::kMinFilterResonance && value <= gc::core::kMaxFilterResonance;
        case 6:  return value >= gc::core::kMinEnvAttackMs && value <= gc::core::kMaxEnvAttackMs;
        case 7:  return value >= gc::core::kMinEnvDecayMs && value <= gc::core::kMaxEnvDecayMs;
        case 8:  return value >= gc::core::kMinEnvSustain && value <= gc::core::kMaxEnvSustain;
        case 9:  return value >= gc::core::kMinEnvReleaseMs && value <= gc::core::kMaxEnvReleaseMs;
        case 10: return value >= 0 && value <= gc::core::kChokeGroups;
        case 11: return value >= 0 && value <= gc::core::kMuteGroups;
        case 12:
        case 13: return value >= gc::core::kMinBandVelocity && value <= gc::core::kMaxBandVelocity;
        case 14: return value >= 0 && value <= 2;
        case 15: return value >= gc::core::kMinFilterCutoffStep && value <= gc::core::kMaxFilterCutoffStep;
        case 16: return value >= gc::core::kMinFilterResonance && value <= gc::core::kMaxFilterResonance;
        case 17: return value >= gc::core::kMinEnvAttackMs && value <= gc::core::kMaxEnvAttackMs;
        case 18: return value >= gc::core::kMinEnvDecayMs && value <= gc::core::kMaxEnvDecayMs;
        case 19: return value >= gc::core::kMinEnvSustain && value <= gc::core::kMaxEnvSustain;
        case 20: return value >= gc::core::kMinEnvReleaseMs && value <= gc::core::kMaxEnvReleaseMs;
        case 21:
        case 22: return value >= gc::core::kMinNote && value <= gc::core::kMaxNote;
        case 23:
        case 24: return value >= gc::core::kMinBandVelocity && value <= gc::core::kMaxBandVelocity;
        case 25: return value >= gc::core::kMinTune && value <= gc::core::kMaxTune;
        case 26:
        case 27: return value >= 0 && value <= gc::core::kMaxDecodedSamples;
        default: return false;   // an unknown field never passes
    }
}

// The documented v1/v2 migration default (story 7): a single-hash pad entry
// becomes a one-layer program at band 1–127, level 1000, pan 0, tune 0, filter
// off, attack 0 / decay 0 / sustain 100 / release 10 ms. The command factory's
// legacy-record translation shares this exact default program. Story 12: the
// migration default is DRUM kind (the v6→v7 migration reads every existing
// program as drum — the same rule).
[[nodiscard]] inline PadProgram migrateLegacyPadProgram (int bank, int pad, const juce::String& hashHex)
{
    PadProgram program;
    program.bank = bank;
    program.pad = pad;
    program.outputTrackId = gc::core::kNoTrackId;
    program.kind = gc::core::kPadProgramKindDrum;
    PadLayer layer;
    layer.hashHex = hashHex;
    program.layers.push_back (layer);
    return program;
}

//==============================================================================
// Story 8 (AD-8/AD-9): the ONE CORE tier-set rule. The persisted capture
// velocity must be exactly one of the LOCKED tier constants — the loader
// (docFromVar), the SetCaptureTier command and the persisted-history factory
// share this one rule, and every refusal names the locked tiers. (The UI's
// display guard — PadGrid::isTierVelocity — reads the same locked constants
// by design; it guards the display feed, not the persisted value.)
//==============================================================================
[[nodiscard]] inline bool isValidCaptureVelocity (int velocity, juce::String& outReason)
{
    if (velocity != gc::core::kCaptureTierSoftVelocity
        && velocity != gc::core::kCaptureTierMediumVelocity
        && velocity != gc::core::kCaptureTierHardVelocity)
    {
        outReason = juce::String ("capture velocity ") + juce::String (velocity)
                        + " is not one of the locked tiers {"
                        + juce::String (gc::core::kCaptureTierSoftVelocity) + ", "
                        + juce::String (gc::core::kCaptureTierMediumVelocity) + ", "
                        + juce::String (gc::core::kCaptureTierHardVelocity) + "}";
        return false;
    }
    return true;
}

//==============================================================================
// Story 9 pattern codec, shared with the undo commands (their inverse diffs
// carry step records). The ranges come from Constants.h's story-9 section.
// The ONE rule for the step fields and the whole record is the validator
// (isValidPatternStep / isValidPattern) — the loader, SetStepCommand and the
// factory all call THESE, no hand-written second copy anywhere, for the step
// boundary. The SetPatternLength/SetSwing commands (and their factory branch)
// cannot call the whole-record validator — they move pattern-level fields, not
// step records — so they read the SAME Constants ranges directly
// (kMin/kMaxPatternLength, kMin/kMaxSwingPercent), the story-8 PG1 comment
// rescoping precedent: one persisted range, one home in Constants.h, read
// everywhere; no per-field second validator lives here.
//==============================================================================

// The one per-step rule: bank/pad identity, the persisted slot range (dormant
// slots beyond the current length stay valid — see PatternStep's comment),
// the 0/1 flag and every authored field's range.
[[nodiscard]] inline bool isValidPatternStep (const PatternStep& step, juce::String& outReason)
{
    if (step.bank < 0 || step.bank >= gc::core::kPadBanks || step.pad < 0 || step.pad >= gc::core::kPadsPerBank)
    {
        outReason = juce::String ("pattern step bank/pad ") + juce::String (step.bank) + "/" + juce::String (step.pad)
                        + " is outside 0.." + juce::String (gc::core::kPadBanks - 1)
                        + "/0.." + juce::String (gc::core::kPadsPerBank - 1);
        return false;
    }
    if (step.step < 0 || step.step >= gc::core::kMaxPatternLength)
    {
        outReason = juce::String ("pattern step index ") + juce::String (step.step)
                        + " is outside 0.." + juce::String (gc::core::kMaxPatternLength - 1);
        return false;
    }
    if (step.on != 0 && step.on != 1)
    {
        outReason = juce::String ("pattern step 'on' ") + juce::String (step.on) + " is not 0 or 1";
        return false;
    }
    if (step.velocity < gc::core::kMinStepVelocity || step.velocity > gc::core::kMaxVelocity)
    {
        outReason = juce::String ("pattern step velocity ") + juce::String (step.velocity)
                        + " is outside " + juce::String (gc::core::kMinStepVelocity)
                        + ".." + juce::String (gc::core::kMaxVelocity);
        return false;
    }
    if (step.probability < gc::core::kMinStepProbability || step.probability > gc::core::kMaxStepProbability)
    {
        outReason = juce::String ("pattern step probability ") + juce::String (step.probability)
                        + " is outside " + juce::String (gc::core::kMinStepProbability)
                        + ".." + juce::String (gc::core::kMaxStepProbability);
        return false;
    }
    if (step.ratchet < gc::core::kMinRatchet || step.ratchet > gc::core::kMaxRatchet)
    {
        outReason = juce::String ("pattern step ratchet ") + juce::String (step.ratchet)
                        + " is outside " + juce::String (gc::core::kMinRatchet)
                        + ".." + juce::String (gc::core::kMaxRatchet);
        return false;
    }
    if (step.length < gc::core::kStepLengthNatural || step.length > gc::core::kMaxStepLengthPercent)
    {
        outReason = juce::String ("pattern step length ") + juce::String (step.length)
                        + " is outside " + juce::String (gc::core::kStepLengthNatural)
                        + ".." + juce::String (gc::core::kMaxStepLengthPercent)
                        + "% (0 = natural decay)";
        return false;
    }
    // Story 10 (AD-9): the recorded timing offset — the ONE range bound is
    // Constants.h's kMaxStepOffsetAbsSamples (the slowest-legal-tempo derivation,
    // documented there). The ONE validator is the single guard, shared by the
    // loader, the commands and the persisted-history factory.
    if (step.offset < -gc::core::kMaxStepOffsetAbsSamples || step.offset > gc::core::kMaxStepOffsetAbsSamples)
    {
        outReason = juce::String ("pattern step offset ") + juce::String ((std::int64_t) step.offset)
                        + " is outside -" + juce::String ((std::int64_t) gc::core::kMaxStepOffsetAbsSamples)
                        + ".." + juce::String ((std::int64_t) gc::core::kMaxStepOffsetAbsSamples);
        return false;
    }
    // Story 12 (AD-9): the note identity — the drum sentinel kNoteUnset (−1)
    // or a MIDI key 0..127. Anything else is malformed (the record's note is
    // the (bank, pad, step, note) uniqueness key's fourth field).
    if (step.note != gc::core::kNoteUnset
        && (step.note < gc::core::kMinNote || step.note > gc::core::kMaxNote))
    {
        outReason = juce::String ("pattern step note ") + juce::String (step.note)
                        + " is neither the drum sentinel (" + juce::String (gc::core::kNoteUnset)
                        + ") nor a key inside " + juce::String (gc::core::kMinNote) + ".." + juce::String (gc::core::kMaxNote);
        return false;
    }
    return true;
}

// The one whole-pattern rule: length/swing/seed bounds, the step-record
// budget, per-step rules and the (bank, pad, step, note) uniqueness invariant
// (story 12: a chord on one pad is several note-keyed records on the same
// slot — the note is the uniqueness key's fourth field).
[[nodiscard]] inline bool isValidPattern (const Pattern& pattern, juce::String& outReason)
{
    if (pattern.length < gc::core::kMinPatternLength || pattern.length > gc::core::kMaxPatternLength)
    {
        outReason = juce::String ("pattern length ") + juce::String (pattern.length)
                        + " is outside " + juce::String (gc::core::kMinPatternLength)
                        + ".." + juce::String (gc::core::kMaxPatternLength);
        return false;
    }
    if (pattern.swing < gc::core::kMinSwingPercent || pattern.swing > gc::core::kMaxSwingPercent)
    {
        outReason = juce::String ("pattern swing ") + juce::String (pattern.swing)
                        + " is outside " + juce::String (gc::core::kMinSwingPercent)
                        + ".." + juce::String (gc::core::kMaxSwingPercent);
        return false;
    }
    if (pattern.steps.size() > (std::size_t) gc::core::kMaxPatternSteps)
    {
        outReason = juce::String ("the pattern carries ") + juce::String ((int) pattern.steps.size())
                        + " step records, above the " + juce::String ((int) gc::core::kMaxPatternSteps)
                        + "-record budget";
        return false;
    }
    for (std::size_t i = 0; i < pattern.steps.size(); ++i)
    {
        const auto& step = pattern.steps[i];
        if (! isValidPatternStep (step, outReason))
            return false;
        for (std::size_t j = 0; j < i; ++j)
            if (pattern.steps[j].bank == step.bank && pattern.steps[j].pad == step.pad
                && pattern.steps[j].step == step.step && pattern.steps[j].note == step.note)
            {
                outReason = juce::String ("duplicate pattern step for bank ") + juce::String (step.bank)
                                + " pad " + juce::String (step.pad) + " step " + juce::String (step.step)
                                + " note " + juce::String (step.note);
                return false;
            }
    }
    return true;
}

[[nodiscard]] inline juce::var patternStepToVar (const PatternStep& step)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("bank", step.bank);
    object->setProperty ("pad", step.pad);
    object->setProperty ("step", step.step);
    object->setProperty ("on", step.on);
    object->setProperty ("velocity", step.velocity);
    object->setProperty ("probability", step.probability);
    object->setProperty ("ratchet", step.ratchet);
    // Story 21: the note's sounding time (% of one 16th; 0 = natural decay).
    object->setProperty ("length", step.length);
    // Story 10: the recorded timing residual, musical time in int64 samples.
    object->setProperty ("offset", (std::int64_t) step.offset);
    // Story 12: the note identity (the drum sentinel or the melodic key).
    object->setProperty ("note", step.note);
    return juce::var (object);
}

// Story 21: the ONE v11 -> v12 step-length migration. The retired `gate` was
// "percent of one 16th, 100 = natural"; `length` is "percent of one 16th,
// 0 = natural". So 100 reads as natural and every other legal gate value keeps
// its number — the cut point is unchanged by construction (bit-identical
// playback for every existing project). Shared by the container loader, the
// clip codec and the persisted undo-history reader.
[[nodiscard]] constexpr int migratedStepLength (int legacyGatePercent) noexcept
{
    return legacyGatePercent >= gc::core::kMaxStepGatePercent ? gc::core::kStepLengthNatural
                                                             : legacyGatePercent;
}

// The `requireOffset`/`requireNote` threads are the version splits (stories
// 10/12): a v6 record REQUIRES the offset key and reads an absent note as the
// drum sentinel; a v7 record REQUIRES the note key too (the layer record's
// strict rule — a dropped key is malformed, never defaulted). A PRESENT key
// must always be an integer, whatever the version. The ranges are the ONE
// validator's (isValidPatternStep), called by the whole-record rule — a single
// step codec never hand-rolls a range check.
[[nodiscard]] inline bool patternStepFromVar (const juce::var& v, PatternStep& outStep, juce::String& outReason,
                                              int formatVersion = kCurrentFormatVersion)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "pattern step record is not a JSON object";
        return false;
    }
    // Strict required-field rule (the layer record's rule): every persisted
    // field must arrive as an integer — a dropped key is malformed, never
    // defaulted (a silent default would let a hand-edited file drift).
    if (! detail::requireInt (object, "bank", outStep.bank, outReason)
        || ! detail::requireInt (object, "pad", outStep.pad, outReason)
        || ! detail::requireInt (object, "step", outStep.step, outReason)
        || ! detail::requireInt (object, "on", outStep.on, outReason)
        || ! detail::requireInt (object, "velocity", outStep.velocity, outReason)
        || ! detail::requireInt (object, "probability", outStep.probability, outReason)
        || ! detail::requireInt (object, "ratchet", outStep.ratchet, outReason))
    {
        outReason = "pattern step record lacks an integer field (" + outReason + ")";
        return false;
    }
    // Story 21: `gate` retired in favour of `length`. A record carrying
    // `length` reads it. A record without it is a pre-v12 record and REQUIRES
    // the legacy `gate` key (migrated: 100 -> natural, otherwise the same
    // integer) — but only BELOW v12: a v12 record without `length` is strict
    // and refuses naming the field, even when a `gate` key sits beside the gap
    // (a hand-edited v12 file must not silently fall back to the migration;
    // QA-1). A `gate` key arriving beside `length` is ignored (it is a retired
    // field) but must still be an integer — a present key is always
    // type-checked.
    const auto lengthVar = object->getProperty ("length");
    const auto legacyGateVar = object->getProperty ("gate");
    if (! legacyGateVar.isVoid())
    {
        int legacyGate = 0;
        if (! detail::varToInt (legacyGateVar, legacyGate))
        {
            outReason = "pattern step record's 'gate' is not an integer";
            return false;
        }
        if (lengthVar.isVoid() && formatVersion < kStepLengthFormatVersion)
        {
            if (legacyGate < gc::core::kMinStepGatePercent || legacyGate > gc::core::kMaxStepGatePercent)
            {
                outReason = juce::String ("pattern step gate ") + juce::String (legacyGate)
                                + " is outside " + juce::String (gc::core::kMinStepGatePercent)
                                + ".." + juce::String (gc::core::kMaxStepGatePercent) + "%";
                return false;
            }
            outStep.length = migratedStepLength (legacyGate);
        }
    }
    if (lengthVar.isVoid())
    {
        if (formatVersion >= kStepLengthFormatVersion)
        {
            outReason = "pattern step record lacks the integer 'length' field (a v12 record carries the note length)";
            return false;
        }
        if (legacyGateVar.isVoid())
        {
            outReason = "pattern step record lacks an integer field (gate)";
            return false;
        }
    }
    else if (! detail::varToInt (lengthVar, outStep.length))
    {
        outReason = "pattern step record's 'length' is not an integer";
        return false;
    }
    const bool requireOffset = formatVersion >= 6;
    const auto offsetVar = object->getProperty ("offset");
    if (offsetVar.isVoid())
    {
        if (requireOffset)
        {
            outReason = "pattern step record lacks the integer 'offset' field (a v6 record carries the recorded timing)";
            return false;
        }
        outStep.offset = 0;   // the v5 migration: the absent offset reads 0
    }
    else if (! detail::varToInt (offsetVar, outStep.offset))
    {
        outReason = "pattern step record's 'offset' is not an integer";
        return false;
    }
    // Story 12: the note — required inside v7 (a dropped key is malformed);
    // a v6 (or older) record reads the absent note as the drum sentinel.
    const bool requireNote = formatVersion >= 7;
    const auto noteVar = object->getProperty ("note");
    if (noteVar.isVoid())
    {
        if (requireNote)
        {
            outReason = "pattern step record lacks the integer 'note' field (a v7 record carries the note identity)";
            return false;
        }
        outStep.note = gc::core::kNoteUnset;   // the v6 migration: the absent note reads −1
    }
    else if (! detail::varToInt (noteVar, outStep.note))
    {
        outReason = "pattern step record's 'note' is not an integer";
        return false;
    }
    return true;
}

[[nodiscard]] inline juce::var patternToVar (const Pattern& pattern)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("length", pattern.length);
    object->setProperty ("swing", pattern.swing);
    object->setProperty ("seed", (std::int64_t) pattern.seed);   // 64 bits of entropy, persisted as a signed int64
    juce::Array<juce::var> steps;
    for (const auto& step : pattern.steps)
        steps.add (patternStepToVar (step));
    object->setProperty ("steps", steps);
    return juce::var (object);
}

// `formatVersion` threads the v5-lenient/v6-strict offset split (story 10)
// and the v6-lenient/v7-strict note split (story 12) into the step records;
// the whole-record rule is unchanged. The default keeps every caller strict
// (the build's own writer always stamps the current version); the loader
// passes the loaded file's version.
[[nodiscard]] inline bool patternFromVar (const juce::var& v, Pattern& outPattern, juce::String& outReason,
                                          int formatVersion = kCurrentFormatVersion)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "the pattern record is not a JSON object";
        return false;
    }
    if (! detail::requireInt (object, "length", outPattern.length, outReason)
        || ! detail::requireInt (object, "swing", outPattern.swing, outReason))
    {
        outReason = "the pattern record lacks its integer length/swing (" + outReason + ")";
        return false;
    }
    std::int64_t seed = 0;
    if (! detail::requireInt (object, "seed", seed, outReason))
    {
        outReason = juce::String ("the pattern record requires the seed as an integer: ") + outReason;
        return false;
    }
    outPattern.seed = (std::uint64_t) seed;   // C++20 two's-complement: all 64 bits survive the round trip
    outPattern.steps.clear();
    const auto stepsVar = object->getProperty ("steps");
    if (! stepsVar.isArray())
    {
        outReason = "the pattern record's 'steps' is not an array";
        return false;
    }
    for (const auto& stepVar : *stepsVar.getArray())
    {
        PatternStep step;
        if (! patternStepFromVar (stepVar, step, outReason, formatVersion))
        {
            outReason = "bad pattern step entry: " + outReason;
            return false;
        }
        outPattern.steps.push_back (std::move (step));
    }
    // The one whole-record rule — the same validator the commands call.
    if (! isValidPattern (outPattern, outReason))
        return false;
    return true;
}

//==============================================================================
// Story 14 (AD-9): the ONE clip/span validators + codecs, shared by the
// loader, the clip/arrangement commands and the persisted-history factory —
// no second copy anywhere. The ranges live in Constants.h's story-14 section;
// a step record inside a clip re-uses the ONE pattern-step rule
// (isValidPatternStep) verbatim — a clip's steps ARE pattern steps.
//==============================================================================

// The one per-clip rule: the id (nonzero — ids are unique and never recycled,
// the max+1 allocator is the commands' rule), the routing (a doc track id —
// the lenient unchecked read is the persisted-history factory's, the
// isValidPadProgram precedent), the name (1..kMaxClipNameChars), the length
// (1..kMaxArrangementBars bars), the locked follow set, the captured pad
// identities (unique, in range, at least one) and the frozen step records
// (each valid through isValidPatternStep, each naming one of the clip's
// pads, unique per (bank, pad, step, note)).
[[nodiscard]] inline bool isValidClip (const Clip& clip, juce::String& outReason,
                                       const std::int64_t* knownTrackIds = nullptr, int knownTrackIdCount = 0)
{
    if (clip.id == 0)
    {
        outReason = "a clip id must be nonzero (ids are unique and never recycled)";
        return false;
    }
    if (knownTrackIds != nullptr && knownTrackIdCount >= 0)
    {
        bool trackKnown = false;
        for (int i = 0; i < knownTrackIdCount; ++i)
            if (knownTrackIds[i] == clip.trackId)
            {
                trackKnown = true;
                break;
            }
        if (! trackKnown)
        {
            outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id)
                            + " names track id " + juce::String ((std::int64_t) clip.trackId)
                            + ", which is not a doc track id (known tracks: "
                            + juce::String (knownTrackIdCount < 0 ? 0 : knownTrackIdCount) + ")";
            return false;
        }
    }
    if (clip.trackId <= 0)   // the lenient path still refuses a non-id
    {
        outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id)
                        + " carries track id " + juce::String ((std::int64_t) clip.trackId)
                        + ", which is not a doc track id";
        return false;
    }
    // The name: 1..kMaxClipNameChars UTF-8 BYTES (the feed's fixed name slot
    // holds the bytes plus the terminator — a multi-byte name at the
    // CHARACTER bound would truncate at the slot → doc/feed divergence; the
    // byte bound is the ONE rule and the refusal names it).
    const int nameBytes = (int) clip.name.getNumBytesAsUTF8();
    if (clip.name.isEmpty() || nameBytes > gc::core::kMaxClipNameChars)
    {
        outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id)
                        + " carries a name of " + juce::String (nameBytes)
                        + " UTF-8 bytes, outside 1.." + juce::String (gc::core::kMaxClipNameChars)
                        + " (the feed slot's byte bound)";
        return false;
    }
    if (clip.lengthBars < gc::core::kMinClipLengthBars || clip.lengthBars > gc::core::kMaxArrangementBars)
    {
        outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id)
                        + " carries lengthBars " + juce::String (clip.lengthBars) + ", outside 1.."
                        + juce::String (gc::core::kMaxArrangementBars);
        return false;
    }
    if (clip.follow != gc::core::kClipFollowNone && clip.follow != gc::core::kClipFollowNextInTrack)
    {
        outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id) + " carries follow "
                        + juce::String (clip.follow) + ", outside the locked kinds {"
                        + juce::String (gc::core::kClipFollowNone) + " none, "
                        + juce::String (gc::core::kClipFollowNextInTrack) + " nextInTrack}";
        return false;
    }
    if (clip.pads.empty() || clip.pads.size() > (std::size_t) gc::core::kPadCount)
    {
        outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id) + " captures "
                        + juce::String ((int) clip.pads.size()) + " pads, outside 1.."
                        + juce::String (gc::core::kPadCount) + " (a clip with no routed pads is refused at capture)";
        return false;
    }
    for (std::size_t i = 0; i < clip.pads.size(); ++i)
    {
        const int padId = clip.pads[i];
        if (padId < 0 || padId >= gc::core::kPadCount)
        {
            outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id) + " captures pad "
                            + juce::String (padId) + ", outside 0.." + juce::String (gc::core::kPadCount - 1);
            return false;
        }
        for (std::size_t j = 0; j < i; ++j)
            if (clip.pads[j] == padId)
            {
                outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id)
                                + " captures pad " + juce::String (padId) + " twice (the pad list is unique)";
                return false;
            }
    }
    if (clip.steps.size() > (std::size_t) gc::core::kMaxPatternSteps)
    {
        outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id) + " carries "
                        + juce::String ((int) clip.steps.size()) + " step records, above the "
                        + juce::String ((int) gc::core::kMaxPatternSteps) + "-record budget";
        return false;
    }
    for (std::size_t i = 0; i < clip.steps.size(); ++i)
    {
        const auto& step = clip.steps[i];
        if (! isValidPatternStep (step, outReason))
        {
            outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id) + " step: " + outReason;
            return false;
        }
        const int stepPadId = step.bank * gc::core::kPadsPerBank + step.pad;
        bool padCaptured = false;
        for (const int padId : clip.pads)
            if (padId == stepPadId)
            {
                padCaptured = true;
                break;
            }
        if (! padCaptured)
        {
            outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id) + " carries a step for bank "
                            + juce::String (step.bank) + " pad " + juce::String (step.pad)
                            + ", which the clip does not capture (a clip's steps are its captured pads' records)";
            return false;
        }
        for (std::size_t j = 0; j < i; ++j)
            if (clip.steps[j].bank == step.bank && clip.steps[j].pad == step.pad
                && clip.steps[j].step == step.step && clip.steps[j].note == step.note)
            {
                outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id)
                                + " carries a duplicate step for bank " + juce::String (step.bank)
                                + " pad " + juce::String (step.pad) + " step " + juce::String (step.step)
                                + " note " + juce::String (step.note);
                return false;
            }
    }
    return true;
}

// The one per-span rule: bar-aligned [startBar, endBar) inside the timeline.
[[nodiscard]] inline bool isValidArrangementSpan (const ArrangementSpan& span, juce::String& outReason)
{
    if (span.startBar < 0 || span.endBar <= span.startBar || span.endBar > gc::core::kMaxArrangementBars)
    {
        outReason = juce::String ("arrangement span ") + juce::String ((std::int64_t) span.clipId) + ": bars "
                        + juce::String (span.startBar) + ".." + juce::String (span.endBar)
                        + " is not a bar-aligned [startBar, endBar) inside 0.."
                        + juce::String (gc::core::kMaxArrangementBars) + " (endBar > startBar)";
        return false;
    }
    return true;
}

// The one doc-level rule (the loader AND the commands share it): clip ids are
// unique, the per-track and total budgets hold, every span names an existing
// clip, and no two spans are identical.
[[nodiscard]] inline bool isValidClipsAndArrangement (const std::vector<Clip>& clips,
                                                      const std::vector<ArrangementSpan>& arrangement,
                                                      const std::int64_t* knownTrackIds, int knownTrackIdCount,
                                                      juce::String& outReason)
{
    if (clips.size() > (std::size_t) gc::core::kMaxClipsTotal)
    {
        outReason = juce::String ("the doc carries ") + juce::String ((int) clips.size())
                        + " clips, above the " + juce::String (gc::core::kMaxClipsTotal) + "-clip budget";
        return false;
    }
    int perTrack[gc::core::kMaxTracks] {};
    for (std::size_t i = 0; i < clips.size(); ++i)
    {
        const auto& clip = clips[i];
        if (! isValidClip (clip, outReason, knownTrackIds, knownTrackIdCount))
            return false;
        for (std::size_t j = 0; j < i; ++j)
            if (clips[j].id == clip.id)
            {
                outReason = juce::String ("duplicate clip id ") + juce::String ((std::int64_t) clip.id);
                return false;
            }
        int trackSlot = -1;
        for (int t = 0; t < knownTrackIdCount && knownTrackIds != nullptr; ++t)
            if (knownTrackIds[t] == clip.trackId)
            {
                trackSlot = t;
                break;
            }
        if (trackSlot >= 0 && trackSlot < gc::core::kMaxTracks)
        {
            if (++perTrack[trackSlot] > gc::core::kMaxClipsPerTrack)
            {
                outReason = juce::String ("track id ") + juce::String ((std::int64_t) clip.trackId) + " carries "
                                + juce::String (perTrack[trackSlot]) + " clips, above the "
                                + juce::String (gc::core::kMaxClipsPerTrack) + "-slot budget";
                return false;
            }
        }
    }
    if (arrangement.size() > (std::size_t) gc::core::kMaxArrangementSpans)
    {
        outReason = juce::String ("the doc carries ") + juce::String ((int) arrangement.size())
                        + " arrangement spans, above the "
                        + juce::String (gc::core::kMaxArrangementSpans) + "-span budget";
        return false;
    }
    for (std::size_t i = 0; i < arrangement.size(); ++i)
    {
        const auto& span = arrangement[i];
        if (! isValidArrangementSpan (span, outReason))
            return false;
        bool known = false;
        for (const auto& clip : clips)
            if (clip.id == span.clipId)
            {
                known = true;
                break;
            }
        if (! known)
        {
            outReason = juce::String ("arrangement span names clip id ")
                            + juce::String ((std::int64_t) span.clipId) + ", which is not a doc clip";
            return false;
        }
        for (std::size_t j = 0; j < i; ++j)
            if (arrangement[j] == span)
            {
                outReason = juce::String ("duplicate arrangement span for clip id ")
                                + juce::String ((std::int64_t) span.clipId) + " bars "
                                + juce::String (span.startBar) + ".." + juce::String (span.endBar);
                return false;
            }
    }
    return true;
}

//==============================================================================
// Story 15 (AD-9): the ONE region validator pair — the loader, the commands
// and the persisted-history factory all call THESE (no second copy anywhere).
//
// The one per-region rule (D1/D2/D10): the id (nonzero — ids are unique and
// never recycled, the max+1 allocator is the commands' rule), the routing (a
// doc track id — the lenient unchecked read is the persisted-history
// factory's, the isValidClip precedent), the name (1..kMaxRegionNameChars
// UTF-8 BYTES, the clip name's byte rule), the hash (64-digit LOWERCASE hex
// content hash — the assignment⇔asset invariant's canonical form; the
// ASSET membership is the doc-level rule's), the bar-aligned placement
// (startBar 0..kMaxArrangementBars-1, lengthBars >= kMinRegionLengthBars,
// startBar + lengthBars <= kMaxArrangementBars — the story-14 span grid), the
// project-rate trim (offset >= 0, length >= 1, offset + length <=
// kMaxDecodedSamples) and the fade caps (0..kMaxRegionFadeFrames; playback
// clamps a fade to the region's total frames, D8).
//==============================================================================
[[nodiscard]] inline bool isValidRegion (const AudioRegion& region, juce::String& outReason,
                                         const std::int64_t* knownTrackIds = nullptr, int knownTrackIdCount = 0)
{
    if (region.id == 0)
    {
        outReason = "a region id must be nonzero (ids are unique and never recycled)";
        return false;
    }
    if (knownTrackIds != nullptr && knownTrackIdCount >= 0)
    {
        bool trackKnown = false;
        for (int i = 0; i < knownTrackIdCount; ++i)
            if (knownTrackIds[i] == region.trackId)
            {
                trackKnown = true;
                break;
            }
        if (! trackKnown)
        {
            outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                            + " names track id " + juce::String ((std::int64_t) region.trackId)
                            + ", which is not a doc track id (known tracks: "
                            + juce::String (knownTrackIdCount < 0 ? 0 : knownTrackIdCount) + ")";
            return false;
        }
    }
    if (region.trackId <= 0)   // the lenient path still refuses a non-id
    {
        outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                        + " carries track id " + juce::String ((std::int64_t) region.trackId)
                        + ", which is not a doc track id";
        return false;
    }
    const int nameBytes = (int) region.name.getNumBytesAsUTF8();
    if (region.name.isEmpty() || nameBytes > gc::core::kMaxRegionNameChars)
    {
        outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                        + " carries a name of " + juce::String (nameBytes)
                        + " UTF-8 bytes, outside 1.." + juce::String (gc::core::kMaxRegionNameChars)
                        + " (the feed slot's byte bound)";
        return false;
    }
    if (! detail::isContentHash64 (region.hashHex))
    {
        outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                        + " carries hash '" + region.hashHex
                        + "' which is not a 64-digit lowercase hex content hash (assets are hex hashes, never paths)";
        return false;
    }
    if (region.startBar < 0 || region.startBar >= gc::core::kMaxArrangementBars)
    {
        outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                        + " carries startBar " + juce::String (region.startBar) + ", outside 0.."
                        + juce::String (gc::core::kMaxArrangementBars - 1) + " (the bar grid)";
        return false;
    }
    if (region.lengthBars < gc::core::kMinRegionLengthBars
        || region.startBar + region.lengthBars > gc::core::kMaxArrangementBars)
    {
        outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                        + " carries lengthBars " + juce::String (region.lengthBars)
                        + " at startBar " + juce::String (region.startBar) + ", outside "
                        + juce::String (gc::core::kMinRegionLengthBars) + ".."
                        + juce::String (gc::core::kMaxArrangementBars - region.startBar)
                        + " (startBar + lengthBars must stay inside the "
                        + juce::String (gc::core::kMaxArrangementBars) + "-bar grid)";
        return false;
    }
    if (region.sourceOffsetFrames < 0 || region.sourceLengthFrames < 1
        || region.sourceOffsetFrames + region.sourceLengthFrames > gc::core::kMaxDecodedSamples)
    {
        outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                        + " carries trim frames " + juce::String ((std::int64_t) region.sourceOffsetFrames)
                        + "+" + juce::String ((std::int64_t) region.sourceLengthFrames)
                        + " outside 0 <= offset, 1 <= length, offset + length <= "
                        + juce::String ((std::int64_t) gc::core::kMaxDecodedSamples);
        return false;
    }
    for (int side = 0; side < 2; ++side)
    {
        const std::int64_t fade = side == 0 ? region.fadeInFrames : region.fadeOutFrames;
        if (fade < 0 || fade > gc::core::kMaxRegionFadeFrames)
        {
            outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                            + " carries a " + (side == 0 ? juce::String ("fade-in") : juce::String ("fade-out"))
                            + " of " + juce::String ((std::int64_t) fade) + " frames, outside 0.."
                            + juce::String ((std::int64_t) gc::core::kMaxRegionFadeFrames) + " (the fade cap)";
            return false;
        }
    }
    if (region.loop != 0 && region.loop != 1)
    {
        outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
                        + " carries loop " + juce::String (region.loop) + ", outside {0, 1}";
        return false;
    }
    return true;
}

// The one doc-level rule (the loader AND the commands share it): region ids
// are unique, the per-track and total budgets hold, every region's track is a
// doc track, every region's hash IS a doc asset (the assignment⇔asset
// invariant extends to regions), and no two regions on one track overlap in
// bar time (D6 — exactly one read stream per track).
[[nodiscard]] inline bool isValidRegions (const std::vector<AudioRegion>& regions,
                                          const std::vector<AssetRef>& assets,
                                          const std::int64_t* knownTrackIds, int knownTrackIdCount,
                                          juce::String& outReason)
{
    if (regions.size() > (std::size_t) gc::core::kMaxRegionsTotal)
    {
        outReason = juce::String ("the doc carries ") + juce::String ((int) regions.size())
                        + " regions, above the " + juce::String (gc::core::kMaxRegionsTotal)
                        + "-region budget";
        return false;
    }
    const auto hashIsAsset = [&] (const juce::String& hash)
    {
        for (const auto& asset : assets)
            if (asset.hashHex == hash)
                return true;
        return false;
    };
    int perTrack[gc::core::kMaxTracks] {};
    for (std::size_t i = 0; i < regions.size(); ++i)
    {
        const auto& region = regions[i];
        if (! isValidRegion (region, outReason, knownTrackIds, knownTrackIdCount))
            return false;
        for (std::size_t j = 0; j < i; ++j)
            if (regions[j].id == region.id)
            {
                outReason = juce::String ("duplicate region id ") + juce::String ((std::int64_t) region.id);
                return false;
            }
        if (! hashIsAsset (region.hashHex))
        {
            outReason = juce::String ("region '") + region.name + "' names hash '" + region.hashHex
                            + "' which is not a project asset (the assignment-asset invariant: assign it first or drop the region)";
            return false;
        }
        // The per-track budget (the clips' slot-walk precedent).
        int trackSlot = -1;
        for (int t = 0; t < knownTrackIdCount && knownTrackIds != nullptr; ++t)
            if (knownTrackIds[t] == region.trackId)
            {
                trackSlot = t;
                break;
            }
        if (trackSlot >= 0 && trackSlot < gc::core::kMaxTracks)
        {
            if (++perTrack[trackSlot] > gc::core::kMaxRegionsPerTrack)
            {
                outReason = juce::String ("track id ") + juce::String ((std::int64_t) region.trackId) + " carries "
                                + juce::String (perTrack[trackSlot]) + " regions, above the "
                                + juce::String (gc::core::kMaxRegionsPerTrack) + "-region budget";
                return false;
            }
        }
        // The D6 overlap rule: two regions on the same track may not overlap
        // in bar time.
        for (std::size_t j = 0; j < i; ++j)
        {
            const auto& other = regions[j];
            if (other.trackId != region.trackId)
                continue;
            if (other.startBar < region.startBar + region.lengthBars
                && region.startBar < other.startBar + other.lengthBars)
            {
                outReason = juce::String ("regions '") + other.name + "' (bars "
                                + juce::String (other.startBar) + ".."
                                + juce::String (other.startBar + other.lengthBars) + ") and '"
                                + region.name + "' (bars " + juce::String (region.startBar) + ".."
                                + juce::String (region.startBar + region.lengthBars)
                                + ") overlap on one track";
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] inline juce::var clipToVar (const Clip& clip)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("id", (std::int64_t) clip.id);
    object->setProperty ("trackId", (std::int64_t) clip.trackId);
    object->setProperty ("name", clip.name);
    object->setProperty ("lengthBars", clip.lengthBars);
    object->setProperty ("follow", clip.follow);
    juce::Array<juce::var> pads;
    for (const int padId : clip.pads)
        pads.add (padId);
    object->setProperty ("pads", pads);
    juce::Array<juce::var> steps;
    for (const auto& step : clip.steps)
        steps.add (patternStepToVar (step));
    object->setProperty ("steps", steps);
    return juce::var (object);
}

// The strict read (the layer record's rule): every persisted field must
// arrive — a dropped key is malformed, never defaulted. The track membership
// threads the ONE validator's knownTrackIds (the loader passes the loaded
// tracks; the persisted-history factory passes the lenient -1 and the
// command's own apply re-validates).
[[nodiscard]] inline bool clipFromVar (const juce::var& v, Clip& outClip, juce::String& outReason,
                                       const std::int64_t* knownTrackIds = nullptr, int knownTrackIdCount = 0,
                                       int formatVersion = kCurrentFormatVersion)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "clip record is not a JSON object";
        return false;
    }
    std::int64_t id = 0, trackId = 0;
    if (! detail::requireInt (object, "id", id, outReason)
        || ! detail::requireInt (object, "trackId", trackId, outReason)
        || ! detail::requireInt (object, "lengthBars", outClip.lengthBars, outReason)
        || ! detail::requireInt (object, "follow", outClip.follow, outReason))
    {
        outReason = "clip record lacks an integer field (" + outReason + ")";
        return false;
    }
    outClip.id = id;
    outClip.trackId = trackId;
    // The name: STRICTLY required (the layer record's rule — a dropped key is
    // malformed, never defaulted; a silent "" would read as the misleading
    // "0 characters" refusal downstream).
    if (! object->hasProperty ("name"))
    {
        outReason = "the clip record requires the 'name' key (a dropped key is malformed, never defaulted)";
        return false;
    }
    outClip.name = object->getProperty ("name").toString();
    outClip.pads.clear();
    const auto padsVar = object->getProperty ("pads");
    if (! padsVar.isArray())
    {
        outReason = "the clip record's 'pads' is not an array";
        return false;
    }
    for (const auto& padVar : *padsVar.getArray())
    {
        int padId = 0;
        if (! detail::varToInt (padVar, padId))
        {
            outReason = "the clip record's 'pads' carries a non-integer pad id";
            return false;
        }
        outClip.pads.push_back (padId);
    }
    outClip.steps.clear();
    const auto stepsVar = object->getProperty ("steps");
    if (! stepsVar.isArray())
    {
        outReason = "the clip record's 'steps' is not an array";
        return false;
    }
    for (const auto& stepVar : *stepsVar.getArray())
    {
        PatternStep step;
        if (! patternStepFromVar (stepVar, step, outReason, formatVersion))
        {
            outReason = "bad clip step entry: " + outReason;
            return false;
        }
        outClip.steps.push_back (std::move (step));
    }
    if (! isValidClip (outClip, outReason, knownTrackIds, knownTrackIdCount))
        return false;
    return true;
}

[[nodiscard]] inline juce::var arrangementSpanToVar (const ArrangementSpan& span)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("clipId", (std::int64_t) span.clipId);
    object->setProperty ("startBar", span.startBar);
    object->setProperty ("endBar", span.endBar);
    return juce::var (object);
}

[[nodiscard]] inline bool arrangementSpanFromVar (const juce::var& v, ArrangementSpan& outSpan, juce::String& outReason)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "arrangement span record is not a JSON object";
        return false;
    }
    std::int64_t clipId = 0;
    if (! detail::requireInt (object, "clipId", clipId, outReason)
        || ! detail::requireInt (object, "startBar", outSpan.startBar, outReason)
        || ! detail::requireInt (object, "endBar", outSpan.endBar, outReason))
    {
        outReason = "arrangement span record lacks an integer field (" + outReason + ")";
        return false;
    }
    outSpan.clipId = clipId;
    if (! isValidArrangementSpan (outSpan, outReason))
        return false;
    return true;
}

//==============================================================================
// Story 15 (AD-9): the region codec — the strict read (the layer record's
// rule): every persisted field must arrive, an integer where integers persist
// (a dropped key is malformed, never defaulted). The track membership threads
// the ONE validator's knownTrackIds (the loader passes the loaded tracks; the
// persisted-history factory passes the lenient -1 and the command's own apply
// re-validates).
//==============================================================================
[[nodiscard]] inline juce::var regionToVar (const AudioRegion& region)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("id", (std::int64_t) region.id);
    object->setProperty ("trackId", (std::int64_t) region.trackId);
    object->setProperty ("name", region.name);
    object->setProperty ("hash", region.hashHex);
    object->setProperty ("startBar", region.startBar);
    object->setProperty ("lengthBars", region.lengthBars);
    object->setProperty ("sourceOffsetFrames", (std::int64_t) region.sourceOffsetFrames);
    object->setProperty ("sourceLengthFrames", (std::int64_t) region.sourceLengthFrames);
    object->setProperty ("fadeInFrames", (std::int64_t) region.fadeInFrames);
    object->setProperty ("fadeOutFrames", (std::int64_t) region.fadeOutFrames);
    object->setProperty ("loop", region.loop);
    return juce::var (object);
}

[[nodiscard]] inline bool regionFromVar (const juce::var& v, AudioRegion& outRegion, juce::String& outReason,
                                         const std::int64_t* knownTrackIds = nullptr, int knownTrackIdCount = 0)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "region record is not a JSON object";
        return false;
    }
    std::int64_t id = 0, trackId = 0;
    std::int64_t sourceOffsetFrames = 0, sourceLengthFrames = 0;
    std::int64_t fadeInFrames = 0, fadeOutFrames = 0;
    if (! detail::requireInt (object, "id", id, outReason)
        || ! detail::requireInt (object, "trackId", trackId, outReason)
        || ! detail::requireInt (object, "startBar", outRegion.startBar, outReason)
        || ! detail::requireInt (object, "lengthBars", outRegion.lengthBars, outReason)
        || ! detail::requireInt (object, "sourceOffsetFrames", sourceOffsetFrames, outReason)
        || ! detail::requireInt (object, "sourceLengthFrames", sourceLengthFrames, outReason)
        || ! detail::requireInt (object, "fadeInFrames", fadeInFrames, outReason)
        || ! detail::requireInt (object, "fadeOutFrames", fadeOutFrames, outReason)
        || ! detail::requireInt (object, "loop", outRegion.loop, outReason))
    {
        outReason = "region record lacks an integer field (" + outReason + ")";
        return false;
    }
    outRegion.id = id;
    outRegion.trackId = trackId;
    outRegion.sourceOffsetFrames = sourceOffsetFrames;
    outRegion.sourceLengthFrames = sourceLengthFrames;
    outRegion.fadeInFrames = fadeInFrames;
    outRegion.fadeOutFrames = fadeOutFrames;
    // The name and the hash: STRICTLY required (the clip name's rule — a
    // dropped key is malformed, never defaulted).
    if (! object->hasProperty ("name") || ! object->hasProperty ("hash"))
    {
        outReason = "the region record requires the 'name' and 'hash' keys (a dropped key is malformed, never defaulted)";
        return false;
    }
    outRegion.name = object->getProperty ("name").toString();
    outRegion.hashHex = object->getProperty ("hash").toString().toLowerCase();
    if (! isValidRegion (outRegion, outReason, knownTrackIds, knownTrackIdCount))
        return false;
    return true;
}

//==============================================================================
// Story 16a (AD-9): the bank display names — the ONE rule + the codec, shared
// by the loader (docFromVar), the composite pack-import command
// (DocCommands.h's ImportPadKitCommand) and the persisted-history factory
// (no hand-written second copy anywhere). A name is a plain display string:
// EMPTY is legal (the PadGrid's BankRow renders "Bank N") and the bound is
// kMaxBankNameChars UTF-8 BYTES (the clip/region name-byte precedent — the
// 32-byte budget lives once in Constants.h's story-16a section).
//==============================================================================
[[nodiscard]] inline bool isValidBankName (const juce::String& name, juce::String& outReason)
{
    const int nameBytes = (int) name.getNumBytesAsUTF8();
    if (nameBytes > gc::core::kMaxBankNameChars)
    {
        outReason = juce::String ("bank display name '") + name + "' carries " + juce::String (nameBytes)
                        + " UTF-8 bytes, above the " + juce::String (gc::core::kMaxBankNameChars)
                        + "-byte bound (the pack import truncates and states the count)";
        return false;
    }
    return true;
}

[[nodiscard]] inline juce::var bankNamesToVar (const std::array<juce::String, gc::core::kPadBanks>& names)
{
    juce::Array<juce::var> namesArray;
    for (const auto& name : names)
        namesArray.add (name);
    return juce::var (namesArray);
}

// `formatVersion` threads the v10-lenient/v11-strict split: a v11 record
// REQUIRES the 8-entry string array (the layer record's strict rule — a
// dropped key is malformed, never defaulted); a v10 (or older) record reads
// all names empty (the story-15 migration style).
[[nodiscard]] inline bool bankNamesFromVar (const juce::var& v,
                                            std::array<juce::String, gc::core::kPadBanks>& outNames,
                                            int formatVersion, juce::String& outReason)
{
    outNames.fill (juce::String());
    if (formatVersion < 11)
        return true;   // the migration: a v10 file carries no bank_names key

    if (! v.isArray() || v.getArray()->size() != gc::core::kPadBanks)
    {
        outReason = juce::String ("a v11 container requires 'bank_names' as a ")
                        + juce::String (gc::core::kPadBanks)
                        + "-entry string array (a dropped key is malformed, never defaulted)";
        return false;
    }
    const auto* namesArray = v.getArray();
    for (int b = 0; b < gc::core::kPadBanks; ++b)
    {
        outNames[(std::size_t) b] = (*namesArray)[b].toString();
        if (! isValidBankName (outNames[(std::size_t) b], outReason))
        {
            outReason = juce::String ("bank ") + juce::String (b) + ": " + outReason;
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline juce::var docToVar (const ProjectDoc& doc)
{
    auto* object = new juce::DynamicObject();
    // The writer always stamps the build's current version: the doc's field is
    // for load/comparison only, so a mutated doc can never save a container this
    // build's own loader would refuse.
    object->setProperty ("format_version", kCurrentFormatVersion);
    object->setProperty ("sample_rate", doc.sampleRate);
    object->setProperty ("tempo", doc.tempoMilliBpm);
    // Story 8 (AD-24): the capture tier is PROJECT state — the one integer the
    // live pad hits carry at ingress. A tier change is a SetCaptureTierCommand;
    // serialization writes the post-command value.
    object->setProperty ("capture_velocity", doc.captureVelocity);
    // Story 10 (AD-24): the count-in bars and the quantise strength — the
    // capture-tier per-field template at the doc's top level.
    object->setProperty ("count_in_bars", doc.countInBars);
    object->setProperty ("quantise_strength", doc.quantiseStrength);

    juce::Array<juce::var> tracks;
    for (const auto& track : doc.tracks)
        tracks.add (trackToVar (track));
    object->setProperty ("tracks", tracks);

    // Story 13 (AD-24/D6): the master block — the ONE master state home.
    object->setProperty ("master", masterToVar (doc.master));

    juce::Array<juce::var> assets;
    for (const auto& asset : doc.assets)
    {
        auto* assetObject = new juce::DynamicObject();
        assetObject->setProperty ("hash", asset.hashHex);
        assets.add (juce::var (assetObject));
    }
    object->setProperty ("assets", assets);

    // The pad programs, sparse: only programmed pads are written. (AD-24: the
    // program's one home is the project doc.)
    juce::Array<juce::var> pads;
    for (const auto& program : doc.pads)
        pads.add (programToVar (program));
    object->setProperty ("pads", pads);

    // The pattern (story 9, AD-24): the typed record's one home — steps/lane/
    // pattern length/swing persist here, and the scheduler resolves them (AD-15).
    object->setProperty (kPatternsKey, patternToVar (doc.pattern));
    // Story 14 (AD-9): the typed clips/arrangement vectors (the placeholder
    // var writes retired with v9).
    juce::Array<juce::var> clipsArray;
    for (const auto& clip : doc.clips)
        clipsArray.add (clipToVar (clip));
    object->setProperty (kClipsKey, clipsArray);
    juce::Array<juce::var> spansArray;
    for (const auto& span : doc.arrangement)
        spansArray.add (arrangementSpanToVar (span));
    object->setProperty (kArrangementKey, spansArray);
    // Story 15 (AD-9): the typed regions vector (the clips/arrangement
    // pattern).
    juce::Array<juce::var> regionsArray;
    for (const auto& region : doc.regions)
        regionsArray.add (regionToVar (region));
    object->setProperty (kRegionsKey, regionsArray);
    // Story 16a (AD-9): the 8 bank display names (container v11) — always
    // written (an empty name is a legal entry, the "Bank N" reading).
    object->setProperty ("bank_names", bankNamesToVar (doc.bankNames));

    return juce::var (object);
}

[[nodiscard]] inline bool docFromVar (const juce::var& v, ProjectDoc& outDoc, juce::String& outReason)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "container root is not a JSON object";
        return false;
    }

    if (! detail::requireInt (object, "format_version", outDoc.formatVersion, outReason))
        return false;
    if (! detail::requireInt (object, "sample_rate", outDoc.sampleRate, outReason))
        return false;
    if (! detail::requireInt (object, "tempo", outDoc.tempoMilliBpm, outReason))
        return false;

    // Story 8 (AD-9): the capture tier. Inside v4 the key is REQUIRED as an
    // integer — a dropped or non-integer key is malformed, never silently
    // defaulted (the layer record's strict rule) — and its value must be one
    // of the locked tier constants. A v3 (or older) file carries no key and
    // migrates to the Medium default (the v1/v2 migration style); the next
    // save stamps the current version, so the key exists from then on.
    if (outDoc.formatVersion >= 4)
    {
        if (! detail::requireInt (object, "capture_velocity", outDoc.captureVelocity, outReason))
        {
            outReason = juce::String ("a v4 container requires the capture tier as an integer: ") + outReason;
            return false;
        }
        if (! isValidCaptureVelocity (outDoc.captureVelocity, outReason))
            return false;
    }
    else
    {
        // The migration: overwrite even a reused outDoc, so a v3 load can
        // never leak a stale tier from a previous read — the constructor
        // default is the ONLY source here.
        outDoc.captureVelocity = gc::core::kDefaultCaptureVelocity;
    }

    // Story 10 (AD-9): count-in bars and quantise strength — PROJECT state at
    // the doc's top level (the capture-tier per-field template). Inside v6
    // both keys are REQUIRED integers through the persisted ranges
    // (Constants.h's story-10 section — the same one range the commands and
    // the factory read; no per-field second validator); a v5 (or older) file
    // carries neither and migrates to the defaults (the v3→v4 style); the
    // next save stamps 6.
    if (outDoc.formatVersion >= 6)
    {
        if (! detail::requireInt (object, "count_in_bars", outDoc.countInBars, outReason)
            || ! detail::requireInt (object, "quantise_strength", outDoc.quantiseStrength, outReason))
        {
            outReason = juce::String ("a v6 container requires the count-in bars and quantise strength as integers: ") + outReason;
            return false;
        }
        if (outDoc.countInBars < gc::core::kMinCountInBars || outDoc.countInBars > gc::core::kMaxCountInBars)
        {
            outReason = juce::String ("count-in bars ") + juce::String (outDoc.countInBars)
                            + " is outside " + juce::String (gc::core::kMinCountInBars)
                            + ".." + juce::String (gc::core::kMaxCountInBars);
            return false;
        }
        if (outDoc.quantiseStrength < gc::core::kMinQuantiseStrength
            || outDoc.quantiseStrength > gc::core::kMaxQuantiseStrength)
        {
            outReason = juce::String ("quantise strength ") + juce::String (outDoc.quantiseStrength)
                            + " is outside " + juce::String (gc::core::kMinQuantiseStrength)
                            + ".." + juce::String (gc::core::kMaxQuantiseStrength);
            return false;
        }
    }
    else
    {
        // The migration: overwrite even a reused outDoc, so a v5 load can
        // never leak a stale count-in/strength from a previous read — the
        // constructor defaults are the ONLY source here.
        outDoc.countInBars = gc::core::kDefaultCountInBars;
        outDoc.quantiseStrength = gc::core::kDefaultQuantiseStrength;
    }

    if (outDoc.sampleRate <= 0)
    {
        outReason = juce::String ("sample_rate ") + juce::String (outDoc.sampleRate) + " is not a positive rate";
        return false;
    }
    if (outDoc.tempoMilliBpm <= 0)
    {
        outReason = juce::String ("tempo ") + juce::String (outDoc.tempoMilliBpm) + " is not a positive tempo";
        return false;
    }

    outDoc.tracks.clear();
    const auto tracksVar = object->getProperty ("tracks");
    if (! tracksVar.isArray())
    {
        outReason = "'tracks' is not an array";
        return false;
    }
    for (const auto& trackVar : *tracksVar.getArray())
    {
        Track track;
        if (! trackFromVar (trackVar, track, outReason, outDoc.formatVersion))
        {
            outReason = "bad track entry: " + outReason;
            return false;
        }
        for (const auto& existing : outDoc.tracks)
            if (existing.id == track.id)
            {
                outReason = juce::String ("duplicate track id ") + juce::String ((std::int64_t) track.id);
                return false;
            }
        outDoc.tracks.push_back (std::move (track));
    }

    // Story 13 (AD-9): the master block — strictly required inside v8 (the
    // layer record's rule: a dropped key is malformed, never defaulted); a v7
    // (or older) file carries no key and mints the DEFAULT master (level 1000,
    // both slots empty — the v3→v4 migration style); the next save stamps 8.
    if (outDoc.formatVersion >= 8)
    {
        if (! masterFromVar (object->getProperty ("master"), outDoc.master, outReason))
        {
            outReason = juce::String ("a v8 container requires the master record: ") + outReason;
            return false;
        }
    }
    else
    {
        // The migration: overwrite even a reused outDoc, so a v7 load can never
        // leak a stale master block from a previous read — the constructor
        // default is the ONLY source here.
        outDoc.master = MasterBus {};
    }

    // Story 13 (AD-9): the track ids are now the routing validator's input —
    // the pad programs below validate their output field against THIS set
    // (ONE authority). Built after the tracks load, before the pads parse.
    std::int64_t trackIds[gc::core::kMaxTracks] {};
    int trackIdCount = 0;
    for (const auto& track : outDoc.tracks)
        if (trackIdCount < gc::core::kMaxTracks)
            trackIds[trackIdCount++] = track.id;

    outDoc.assets.clear();
    const auto assetsVar = object->getProperty ("assets");
    if (! assetsVar.isArray())
    {
        outReason = "'assets' is not an array";
        return false;
    }
    for (const auto& assetVar : *assetsVar.getArray())
    {
        auto* assetObject = assetVar.getDynamicObject();
        AssetRef asset;
        asset.hashHex = assetObject != nullptr ? assetObject->getProperty ("hash").toString() : juce::String();

        const bool allHex = detail::isHexString (asset.hashHex);
        if (! allHex)
        {
            outReason = "asset entry has an empty or non-hex hash (assets are hex content hashes, never paths)";
            return false;
        }
        // AD-9's canonical form at the boundary: the pad entries below (and the
        // commands) carry lowercase hashes, so the assignment⇔asset membership
        // check compares like-for-like whatever case the file used.
        asset.hashHex = asset.hashHex.toLowerCase();
        outDoc.assets.push_back (std::move (asset));
    }

    // The pad programs: a v1 file (and any file without the key) reads as
    // all pads unassigned — absent entries are unassigned, never an error. A
    // duplicate (bank, pad) is malformed and refused visibly (the doc invariant
    // is at most one program per pad; the commands maintain it).
    //
    // Story 7 (the v1/v2 → v3 migration): a v1/v2 file's single-hash pad entry
    // reads as a one-layer program with the documented defaults; a v3 file
    // carries full program records. The assignment⇔asset invariant extends to
    // layers: an entry whose LAYER hash has no matching asset is refused,
    // naming the hash — the engine's pool keep-set is the doc's asset list, so
    // an asset-less layer reference would be reclaimed on every doc revision
    // and re-hydrate on its first hit.
    outDoc.pads.clear();
    const auto padsVar = object->getProperty ("pads");
    if (! padsVar.isVoid())
    {
        if (! padsVar.isArray())
        {
            outReason = "'pads' is not an array";
            return false;
        }
        const bool legacyRecords = outDoc.formatVersion < 3;
        for (const auto& padVar : *padsVar.getArray())
        {
            PadProgram program;
            if (legacyRecords)
            {
                // v1/v2 shape: { bank, pad, hash } — migrate (the documented
                // one-layer default program), then fall through to the shared
                // validation below.
                auto* padObject = padVar.getDynamicObject();
                int bank = 0, pad = 0;
                if (padObject == nullptr || ! detail::requireInt (padObject, "bank", bank, outReason)
                    || ! detail::requireInt (padObject, "pad", pad, outReason))
                {
                    outReason = "bad legacy pad entry (" + outReason + ")";
                    return false;
                }
                if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
                {
                    outReason = juce::String ("legacy pad entry bank/pad outside 0..") + juce::String (gc::core::kPadBanks - 1)
                                    + "/0.." + juce::String (gc::core::kPadsPerBank - 1);
                    return false;
                }
                const auto hash = padObject->getProperty ("hash").toString().toLowerCase();
                if (! detail::isContentHash64 (hash))
                {
                    outReason = "legacy pad entry has an empty, short or non-hex hash (assets are 64-digit lowercase hex content hashes, never paths)";
                    return false;
                }
                program = migrateLegacyPadProgram (bank, pad, hash);
            }
            else
            {
                // Story 12: the loaded version threads the v6-lenient/v7-strict
                // kind split (a v6 record reads drum kind; a v7 record
                // requires the kind as an integer). Story 13: the routing
                // validator reads the loaded tracks (ONE authority).
                if (! programFromVar (padVar, program, outReason, outDoc.formatVersion, trackIds, trackIdCount))
                {
                    outReason = "bad pad entry: " + outReason;
                    return false;
                }
            }

            for (const auto& existing : outDoc.pads)
                if (existing.bank == program.bank && existing.pad == program.pad)
                {
                    outReason = juce::String ("duplicate pad assignment for bank ") + juce::String (program.bank)
                                    + " pad " + juce::String (program.pad);
                    return false;
                }
            // The assignment⇔asset invariant, extended to layers (story 7)
            // and zones (story 12): every layer/zone hash must be a doc asset
            // (the loader never hands out an invariant-violating doc).
            const auto hashIsAsset = [&] (const juce::String& hash)
            {
                for (const auto& asset : outDoc.assets)
                    if (asset.hashHex == hash)
                        return true;
                return false;
            };
            for (const auto& layer : program.layers)
                if (! hashIsAsset (layer.hashHex))
                {
                    outReason = juce::String ("pad entry names hash '") + layer.hashHex
                                    + "' which is not a project asset (the assignment-asset invariant: assign it first or drop the pad entry)";
                    return false;
                }
            for (const auto& zone : program.zones)
                if (! hashIsAsset (zone.hashHex))
                {
                    outReason = juce::String ("pad entry zone names hash '") + zone.hashHex
                                    + "' which is not a project asset (the assignment-asset invariant: assign it first or drop the zone)";
                    return false;
                }
            outDoc.pads.push_back (std::move (program));
        }
    }

    // Story 9 (AD-9): the pattern. Inside v5 the record is REQUIRED and strict
    // (the layer-record rule — every field an integer, the whole record through
    // the ONE validator the commands share); a dropped or malformed key refuses
    // naming it. A v4 (or older) file carries the empty "patterns": {}
    // placeholder (or no key at all) and migrates to the default empty pattern
    // — the v3→v4 capture-tier migration style; the next save stamps 5.
    if (outDoc.formatVersion >= 5)
    {
        if (! patternFromVar (object->getProperty (kPatternsKey), outDoc.pattern, outReason, outDoc.formatVersion))
        {
            outReason = juce::String ("a v5 container requires the pattern record: ") + outReason;
            return false;
        }
    }
    else
    {
        // The migration: overwrite even a reused outDoc, so a v4 load can never
        // leak a stale pattern from a previous read — the constructor default
        // is the ONLY source here.
        outDoc.pattern = Pattern {};
    }

    // Story 14 (AD-9): the clips and the arrangement. Inside v9 both keys are
    // REQUIRED arrays (a dropped key is malformed, never defaulted — the
    // layer-record rule), every record through the ONE validators, and the
    // whole set through the doc-level rule (ids unique, the budgets, spans
    // name existing clips). A v8 (or older) file carries the placeholder
    // objects (or nothing) and reads as EMPTY vectors — the next save stamps 9.
    outDoc.clips.clear();
    outDoc.arrangement.clear();
    if (outDoc.formatVersion >= 9)
    {
        const auto clipsVar = object->getProperty (kClipsKey);
        if (! clipsVar.isArray())
        {
            outReason = juce::String ("a v9 container requires '") + kClipsKey
                            + "' as an array (a dropped key is malformed, never defaulted)";
            return false;
        }
        const auto spansVar = object->getProperty (kArrangementKey);
        if (! spansVar.isArray())
        {
            outReason = juce::String ("a v9 container requires '") + kArrangementKey
                            + "' as an array (a dropped key is malformed, never defaulted)";
            return false;
        }
        for (const auto& clipVar : *clipsVar.getArray())
        {
            Clip clip;
            if (! clipFromVar (clipVar, clip, outReason, trackIds, trackIdCount, outDoc.formatVersion))
            {
                outReason = "bad clip entry: " + outReason;
                return false;
            }
            outDoc.clips.push_back (std::move (clip));
        }
        for (const auto& spanVar : *spansVar.getArray())
        {
            ArrangementSpan span;
            if (! arrangementSpanFromVar (spanVar, span, outReason))
            {
                outReason = "bad arrangement entry: " + outReason;
                return false;
            }
            outDoc.arrangement.push_back (std::move (span));
        }
        // The canonical order (the commands' insertion discipline): clips
        // id-ascending, spans (startBar, clipId, endBar)-ascending — a file
        // that carried any other order loads into the SAME canonical shape
        // the commands, the follow walk and the feed's slot mapping assume.
        std::sort (outDoc.clips.begin(), outDoc.clips.end(), [] (const Clip& a, const Clip& b) { return a.id < b.id; });
        std::sort (outDoc.arrangement.begin(), outDoc.arrangement.end(),
                   [] (const ArrangementSpan& a, const ArrangementSpan& b)
                   {
                       if (a.startBar != b.startBar) return a.startBar < b.startBar;
                       if (a.clipId != b.clipId) return a.clipId < b.clipId;
                       return a.endBar < b.endBar;
                   });
        if (! isValidClipsAndArrangement (outDoc.clips, outDoc.arrangement, trackIds, trackIdCount, outReason))
            return false;
    }

    // Story 15 (AD-9): the regions. Inside v10 the key is REQUIRED as an array
    // (a dropped key is malformed, never defaulted — the layer-record rule),
    // every record through the ONE validator (regionFromVar), and the whole
    // set through the doc-level rule (ids unique, the budgets, orphan tracks,
    // non-asset hashes, overlaps). A v9 (or older) file carries no key and
    // reads as EMPTY — the next save stamps 10.
    outDoc.regions.clear();
    if (outDoc.formatVersion >= 10)
    {
        const auto regionsVar = object->getProperty (kRegionsKey);
        if (! regionsVar.isArray())
        {
            outReason = juce::String ("a v10 container requires '") + kRegionsKey
                            + "' as an array (a dropped key is malformed, never defaulted)";
            return false;
        }
        for (const auto& regionVar : *regionsVar.getArray())
        {
            AudioRegion region;
            if (! regionFromVar (regionVar, region, outReason, trackIds, trackIdCount))
            {
                outReason = "bad region entry: " + outReason;
                return false;
            }
            outDoc.regions.push_back (std::move (region));
        }
        // The canonical order (the commands' insertion discipline): regions
        // id-ascending — a file that carried any other order loads into the
        // SAME canonical shape the commands and the feed's slot mapping assume.
        std::sort (outDoc.regions.begin(), outDoc.regions.end(),
                   [] (const AudioRegion& a, const AudioRegion& b) { return a.id < b.id; });
        if (! isValidRegions (outDoc.regions, outDoc.assets, trackIds, trackIdCount, outReason))
            return false;
    }

    // Story 16a (AD-9): the bank display names. Inside v11 the key is REQUIRED
    // as the 8-entry string array (the layer record's strict rule); a v10 (or
    // older) file carries no key and reads ALL names empty (the story-15
    // migration style) — the next save stamps 11, and playback is bit-identical
    // (the names are display-only; the golden is unchanged).
    if (! bankNamesFromVar (object->getProperty ("bank_names"), outDoc.bankNames,
                            outDoc.formatVersion, outReason))
        return false;

    outReason = {};
    return true;
}
} // namespace gc::core::project
