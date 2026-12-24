#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace gc::core
{
// AD-8: every budget constant is defined exactly once, here, and is identical for
// both targets — the Windows test bed is compiled to the same ceilings as the
// device, so a test-bed pass predicts device behaviour.

inline constexpr double      kDefaultSampleRateHz = 48000.0;  // AD-8 default rate; nothing above 48 kHz in v1
inline constexpr int         kMinBufferFrames     = 128;      // AD-13 latency envelope
inline constexpr int         kMaxBufferFrames     = 256;
inline constexpr int         kMaxVoices           = 64;
inline constexpr int         kMaxVoicesPerProgram = 32;
inline constexpr int         kMaxTracks           = 8;
inline constexpr int         kMaxInsertsPerTrack  = 4;
inline constexpr int         kMaxMasterInserts    = 2;
inline constexpr int         kMaxSendBuses        = 4;
inline constexpr std::size_t kSamplePoolBytes     = std::size_t { 512 } * 1024u * 1024u;

// Story 1: the deterministic test tone (the first sound).
inline constexpr double kTestToneFrequencyHz = 440.0;
inline constexpr float  kTestToneAmplitude   = 0.2f;

// Story 3: project container, undo and autosave.
inline constexpr int         kMaxUndoDepth           = 100;  // AD-10: bounded multi-level stack of inverse diffs
inline constexpr int         kAutosaveIntervalSeconds = 30;  // AD-17 autosave policy interval (owner-renegotiable)
inline constexpr std::size_t kMaxContainerBytes      = std::size_t { 64 } * 1024u * 1024u; // load guard: refuse absurd files with a visible reason

// Story 4: sample import budgets (AD-8 — defined once, identical for both
// targets). The importer reads the source fully into memory (the file port has
// no streaming read until the audio-track stories), so kMaxImportBytes also
// bounds the importer's peak RAM; kMaxDecodedSamples bounds how long a file the
// bounded defensive decode will walk (validation) and the audition will hold as
// PCM. Both refusals surface the numbers, never a silent truncation.
inline constexpr std::size_t  kMaxImportBytes     = std::size_t { 256 } * 1024u * 1024u; // 256 MiB of source bytes
inline constexpr std::int64_t kMaxDecodedSamples  = std::int64_t { 48000 } * 60 * 30;    // 30 minutes at the project rate, per channel
inline constexpr int          kMaxImportChannels  = 2;                                   // the app is mono/stereo end to end — refuse more

// Story 5: the engine (AD-8 — defined once, identical for both targets).
inline constexpr int          kMaxSamplePoolEntries      = 256;   // hydrated blob entries the pool's fixed table reserves (hydration itself is on-demand, AD-5)
inline constexpr int          kMaxVelocity               = 127;   // velocity convention (spine consistency table); voice gain = velocity / kMaxVelocity, linear, documented once
inline constexpr int          kEngineSubBlockFrames      = 256;   // the RT callback renders in fixed sub-blocks of this many frames, so output is bit-identical whatever the device grant (AD-7)
inline constexpr int          kMetronomeClickLengthSamples = 240; // 5 ms at 48 kHz; the preallocated click voice, outside the 64-voice user budget (AD-5)
inline constexpr int          kMetronomeBeatsPerBar      = 4;     // the click's accent cycle (downbeat = beat k with k % kMetronomeBeatsPerBar == 0)
inline constexpr float        kMetronomeClickAccentGain  = 0.50f; // downbeat click peak
inline constexpr float        kMetronomeClickBeatGain    = 0.35f; // off-beat click peak
inline constexpr float        kSendReturnGain            = 1.0f;  // send-bus returns sum to master at unity (return level is a later story's refinement)
// Story 33 (D33-d): the slow doc-apply log threshold (ms) - one log line per
// single command apply that exceeds it, naming the op label and the duration.
inline constexpr int          kSlowApplyLogMs             = 50;

// Story 6: the pad grid (CAP-4) — AD-8: defined once, identical for both
// targets; the loader, the commands, the engine masks and both shells' UIs all
// read these, so a bad bank/pad is refused with the very same constants
// everywhere.
inline constexpr int kPadBanks        = 8;                          // the 8 bank buttons
inline constexpr int kPadsPerBank     = 16;                         // the 4x4 grid per bank
inline constexpr int kPadCount        = kPadBanks * kPadsPerBank;   // 128 pads total
// The no-track sentinel: a pad hit's routing track until story 13 owns pad→track
// routing — findStripIndex misses it and the voice renders to the master strip.
// Negative on purpose: a doc track id is never negative, so the miss is total.
inline constexpr std::int64_t kNoTrackId = -1;

// Mask width: pad masks are two uint64 words (one bit per pad,
// padId = bank * kPadsPerBank + pad). Every pad-index consumer depends on this.
static_assert (kPadCount <= 128, "pad masks are 2 x uint64 (128 bits): kPadCount must stay within the mask width");

//==============================================================================
// Story 8: the capture tier (CAP-5's capture leg) — velocity is AUTHORED, not
// sensed (velocity-model.md §1): one project-state integer the live pad hits
// carry at ingress, persisted in the doc's capture_velocity field. The three
// tier values are LOCKED — the loader, the SetCaptureTier command and the
// persisted-history factory read exactly these constants (AD-8), so a value
// outside the set is refused naming them, identically everywhere. Medium is
// the default for a new project (and the v1..v3 migration default, AD-9).
// (Story 6's kDefaultVelocity 90 — the same Medium value carried while no
// tier UI existed — is retired here; kDefaultCaptureVelocity is the value's
// one home, reading the tier constants.)
//==============================================================================
inline constexpr int kCaptureTierSoftVelocity   = 50;
inline constexpr int kCaptureTierMediumVelocity = 90;
inline constexpr int kCaptureTierHardVelocity   = 120;
inline constexpr int kDefaultCaptureVelocity    = kCaptureTierMediumVelocity;

// The set is LOCKED: the three tiers are pairwise distinct and each is a legal
// velocity (1..kMaxVelocity) — a future edit that duplicates a tier or escapes
// the range fails the build here, before the loader, the commands or any UI
// can drift.
static_assert (kCaptureTierSoftVelocity != kCaptureTierMediumVelocity
                   && kCaptureTierMediumVelocity != kCaptureTierHardVelocity
                   && kCaptureTierSoftVelocity != kCaptureTierHardVelocity,
               "the capture tiers are locked and pairwise distinct");
static_assert ((kCaptureTierSoftVelocity >= 1 && kCaptureTierSoftVelocity <= kMaxVelocity)
                   && (kCaptureTierMediumVelocity >= 1 && kCaptureTierMediumVelocity <= kMaxVelocity)
                   && (kCaptureTierHardVelocity >= 1 && kCaptureTierHardVelocity <= kMaxVelocity),
               "every capture tier is a velocity inside 1..kMaxVelocity");

//==============================================================================
// Story 7: the drum program (CAP-6) — AD-8: every layer/group/range/default
// constant lives exactly once, here, and the loader, the commands, the engine
// derivation, the preview path and both shells' UIs all read the same values.
//==============================================================================
inline constexpr int kMaxLayersPerPad = 4;    // up to 4 layers stack on one pad
inline constexpr int kChokeGroups     = 8;    // group ids 1..8; 0 = no group
inline constexpr int kMuteGroups      = 8;    // group ids 1..8; 0 = no group

// Persisted layer parameter ranges (integers; the loader and the commands are
// the only writers and both enforce exactly these — the ProgramEditor's
// preview path validates its single field through the same shared rule).
inline constexpr int kMinLevel        = 0;      // level 0..1000, 1000 = unity
inline constexpr int kMaxLevel        = 1000;
inline constexpr int kDefaultLevel    = 1000;   // a migrated/added layer starts at unity
inline constexpr int kMinPan          = -100;   // pan -100..100, 0 = centre
inline constexpr int kMaxPan          = 100;
inline constexpr int kDefaultPan      = 0;
inline constexpr int kMinTune         = -24;    // semitones, indexed into kTuneRatios
inline constexpr int kMaxTune         = 24;
inline constexpr int kDefaultTune     = 0;
inline constexpr int kMinFilterCutoffStep = 0;  // 0..63 into kFilterCutoffHz
inline constexpr int kMaxFilterCutoffStep = 63;
inline constexpr int kMinFilterResonance  = 0;  // 0..100
inline constexpr int kMaxFilterResonance  = 100;
inline constexpr int kMinEnvAttackMs  = 0;      // 0..2000 ms
inline constexpr int kMaxEnvAttackMs  = 2000;
inline constexpr int kDefaultEnvAttackMs  = 0;
inline constexpr int kMinEnvDecayMs   = 0;      // 0..2000 ms
inline constexpr int kMaxEnvDecayMs   = 2000;
inline constexpr int kDefaultEnvDecayMs   = 0;
inline constexpr int kMinEnvSustain   = 0;      // 0..100 %
inline constexpr int kMaxEnvSustain   = 100;
inline constexpr int kDefaultEnvSustain   = 100;
inline constexpr int kMinEnvReleaseMs = 0;      // 0..4000 ms
inline constexpr int kMaxEnvReleaseMs = 4000;
inline constexpr int kDefaultEnvReleaseMs = 10; // the documented migration default
inline constexpr int kMinBandVelocity = 1;      // velocity bands, inclusive 1..127
inline constexpr int kMaxBandVelocity = 127;
inline constexpr int kDefaultBandLow  = 1;      // new layers stack: 1..127 until narrowed
inline constexpr int kDefaultBandHigh = 127;

// The fixed 64-step filter cutoff table (log-spaced 20 Hz..20 kHz; the loader
// and the commands only persist the STEP, so the Hz values are literals — no
// transcendental ever runs in the derivation, AD-7/AD-8).
inline constexpr int   kFilterCutoffStepCount = 64;
inline constexpr float kFilterCutoffHz[kFilterCutoffStepCount] =
{
    20.00000000f,     22.31767985f,     24.90394169f,     27.78990989f,
    31.01031560f,     34.60391478f,     38.61395458f,     43.08869380f,
    48.08198367f,     53.65391591f,     59.87154589f,     66.80969967f,
    74.55187441f,     83.19124326f,     92.83177667f,    103.58949358f,
   115.59385768f,    128.98933542f,    143.93713460f,    160.61714443f,
   179.23010039f,    200.00000000f,    223.17679850f,    249.03941695f,
   277.89909887f,    310.10315597f,    346.03914777f,    386.13954578f,
   430.88693801f,    480.81983670f,    536.53915906f,    598.71545894f,
   668.09699670f,    745.51874406f,    831.91243261f,    928.31776672f,
  1035.89493585f,   1155.93857683f,   1289.89335421f,   1439.37134600f,
  1606.17144428f,   1792.30100389f,   2000.00000000f,   2231.76798502f,
  2490.39416947f,   2778.99098875f,   3101.03155967f,   3460.39147769f,
  3861.39545777f,   4308.86938006f,   4808.19836702f,   5365.39159056f,
  5987.15458944f,   6680.96996703f,   7455.18744063f,   8319.12432614f,
  9283.17766723f,  10358.94935846f,  11559.38576831f,  12898.93354208f,
 14393.71346002f,  16061.71444278f,  17923.01003893f,  20000.00000000f,
};

// The literal tuning-ratio table: ratio = 2^(tune/12), tune -24..+24 (49
// entries, index tune + 24). No transcendental ever runs near the audio path
// (AD-7); the table IS the authority and is identical on every target.
inline constexpr int   kTuneStepCount = 49;
inline constexpr double kTuneRatios[kTuneStepCount] =
{
    0.25000000000000000, 0.26486577358982383, 0.28061551207734325,
    0.29730177875068026, 0.31498026247371830, 0.33370996354250859,
    0.35355339059327379, 0.37457676921917038, 0.39685026299204990,
    0.42044820762685725, 0.44544935907016964, 0.47193715634084676,
    0.50000000000000000, 0.52973154717964765, 0.56123102415468651,
    0.59460355750136051, 0.62996052494743660, 0.66741992708501718,
    0.70710678118654746, 0.74915353843834076, 0.79370052598409979,
    0.84089641525371450, 0.89089871814033927, 0.94387431268169353,
    1.0000000000000000,  1.0594630943592953,  1.1224620483093730,
    1.1892071150027210,  1.2599210498948732,  1.3348398541700344,
    1.4142135623730951,  1.4983070768766815,  1.5874010519681994,
    1.6817928305074290,  1.7817974362806785,  1.8877486253633868,
    2.0000000000000000,  2.1189261887185906,  2.2449240966187460,
    2.3784142300054421,  2.5198420997897464,  2.6696797083400687,
    2.8284271247461903,  2.9966141537533630,  3.1748021039363992,
    3.3635856610148580,  3.5635948725613571,  3.7754972507267741,
    4.0000000000000000,
};

// The filter's bounded mid-band boost (resonance 100 ⇒ g = 2.0, +6.02 dB at
// the cascade's mid band) and the fixed polynomial sine's half range — the f1
// derivation's documented clamp (2·fixedSin(ω/2) ≤ 1.4142 at the quarter-rate
// cutoff; clamped to 1.4 for unconditional stability at every rate).
// Fidelity note: the 64-step cutoff table spans 20..20000 Hz, but the
// derivation clamps the cutoff to a quarter of the stream rate before the
// sine — at 48 kHz every step above ~12.9 kHz (steps 57..63) clamps to the
// same coefficient, so those persisted steps render identically. Documented
// here once (the persisted shape stays forward-compatible with a higher rate).
inline constexpr float kFilterResonanceMaxGain = 2.0f;
inline constexpr float kFilterF1Clamp         = 1.4f;

// Story 13: the filter effect's SVF damping window (the resonance 0..100's
// mapping span — the 0.05 floor + the window span must reach EXACTLY 1.0 at
// resonance 100, the self-oscillation cap; pinned so the window's reach can
// never drift away from the comment's promise, AD-8).
inline constexpr float kSvfDampingWindowSpan = 0.475f;
static_assert (0.05f + kFilterResonanceMaxGain * kSvfDampingWindowSpan == 1.0f,
               "the SVF damping window must reach exactly 1.0 at resonance 100 (0.05 floor + the window span)");

// The shared voice cut ramp (AD-18: choke cut / pad mute / mute-group cut all
// use this one fast path — 64 samples inside the 256-frame sub-block, so the
// cut is audible and complete within one buffer at every granted rate; the
// authored envelope release shapes normal playback only).
inline constexpr int kVoiceCutRampSamples = 64;

//==============================================================================
// Story 9: the step sequencer (CAP-8 + the step velocity lane) — AD-8: every
// range/default/capacity constant lives exactly once, here, and the loader,
// the ONE pattern validator (ProjectDoc.h's isValidPattern/isValidPatternStep),
// the step commands, the scheduler (core/seq/Sequencer) and both shells' UIs
// all read the same values.
//==============================================================================
// Persisted per-step fields (integers; the ONE validator and SetStepCommand
// enforce exactly these — the layer-record discipline):
inline constexpr int kMinStepProbability     = 0;    // percent 0..100 (0 = never fires)
inline constexpr int kMaxStepProbability     = 100;
inline constexpr int kDefaultStepProbability = 100;  // a new step always fires until narrowed
inline constexpr int kMinRatchet             = 1;    // sub-hits per step, 1..4
inline constexpr int kMaxRatchet             = 4;
inline constexpr int kDefaultRatchet         = 1;    // a plain single hit
inline constexpr int kMinStepGatePercent     = 1;    // RETIRED (story 21): the v5..v11 `gate` bounds,
inline constexpr int kMaxStepGatePercent     = 100;  // read only by the step codec's migration branch
inline constexpr int kMinStepVelocity        = 1;    // the lane convention's low bound (kMaxVelocity is the top)
// A step's velocity uses the convention's 1..kMaxVelocity (above); a new step
// takes the doc's capture tier as its initial lane value (velocity-model.md §1,
// the authored-velocity default), so no separate default lives here.
// Pattern shape:
inline constexpr int kMinPatternLength       = 1;    // 16th slots in one pass, 1..64
inline constexpr int kMaxPatternLength       = 64;
// Story 21 (CAP-9/CAP-5): the step's `length` — the note's sounding time in
// PERCENT OF ONE 16th at the current tempo, so a note value survives a tempo
// change and every pre-story-21 project plays bit-identically (a v11 gate of
// `g` migrates to `g`, and 100 migrates to natural). `0` = NATURAL: no
// scheduled cut, the sample's own decay (the retired gate's 100). The cap is
// one maximum-length pattern pass; a hold is NOT clipped at the pass end (the
// cut rides the voice that started it — blueprint D4/PB-1..PB-4).
inline constexpr int kStepLengthNatural       = 0;
inline constexpr int kMinStepLengthPercent    = 1;
inline constexpr int kMaxStepLengthPercent    = 100 * kMaxPatternLength;   // 6400 %
inline constexpr int kDefaultStepLengthPercent = kStepLengthNatural;
inline constexpr int kDefaultPatternLength   = 16;   // one bar of 4/4
// Story 30: the Steps LEN steppers' ladder (blueprint D30-b). Ascending and
// inside the legal 1..64 range; the display-only reach helper, not a new bound.
inline constexpr int kPatternLengthLadder[5] = { 4, 8, 16, 32, 64 };
// Story 9a: the beat header's grouping — the 16th slots per beat. The UI's ONE
// beat/bar rule (the core's grid stays the scheduler's sixteenth math); pinned
// so the default pattern is exactly one 4/4 bar.
inline constexpr int kSixteenthsPerBeat      = 4;
inline constexpr int kMinSwingPercent        = 50;   // MPC-style swing of the 16th pair, 50..100
inline constexpr int kMaxSwingPercent        = 100;
inline constexpr int kDefaultSwingPercent    = 50;   // straight (no swing)
// Budgets (AD-5: exceeding either is refused with the numbers, never silently):
inline constexpr std::size_t kMaxPatternSteps = 512; // persisted step records (the loader AND the commands refuse above it)
// The resolved-event window: the scheduler's fixed capacity. Its shape is
// pinned against the pattern budget — two passes (the current one and the
// next, the RT's loop-continuity lookahead) of the worst legal pattern (every
// record on, every one at kMaxRatchet) must fit without an overflow refusal.
inline constexpr int kSeqResolvedWindowCapacity = 4096;
// The one project seed (persisted in the pattern record): the deterministic
// probability streams derive from it and each pass's start — AD-15's
// render-scoped seeds. A new project's default; recorded 2026-11-28.
inline constexpr std::uint64_t kDefaultProjectSeed = 0x202611285EEDC0DEull;

// The bounds pin themselves: a default outside its range, or a window that
// cannot hold two full passes of the worst legal pattern, fails the build here
// — before the loader, the commands, the scheduler or any UI can drift.
static_assert (kMinStepProbability <= kDefaultStepProbability && kDefaultStepProbability <= kMaxStepProbability,
               "the default step probability sits inside 0..100");
static_assert (kMinRatchet <= kDefaultRatchet && kDefaultRatchet <= kMaxRatchet,
               "the default ratchet sits inside 1..4");
static_assert (kMinStepGatePercent >= 1 && kMaxStepGatePercent == 100,
               "the retired step gate bounds stay 1..100 (the v11 migration reads them)");
static_assert (kStepLengthNatural < kMinStepLengthPercent && kMinStepLengthPercent <= 100
                   && kMaxStepLengthPercent == 100 * kMaxPatternLength,
               "the step length: natural 0 < min 1 <= one 16th, capped at one maximum-length pass");
static_assert (kMinPatternLength >= 1 && kMinPatternLength <= kDefaultPatternLength
                   && kDefaultPatternLength <= kMaxPatternLength,
               "the default pattern length sits inside 1..64");
static_assert (kPatternLengthLadder[0] > 0
                   && kPatternLengthLadder[0] < kPatternLengthLadder[1]
                   && kPatternLengthLadder[1] < kPatternLengthLadder[2]
                   && kPatternLengthLadder[2] < kPatternLengthLadder[3]
                   && kPatternLengthLadder[3] < kPatternLengthLadder[4]
                   && kPatternLengthLadder[4] <= kMaxPatternLength
                   && kPatternLengthLadder[0] >= kMinPatternLength,
               "the LEN stepper ladder ascends and lies inside 1..64");
static_assert (kSixteenthsPerBeat > 0 && kSixteenthsPerBeat * kMetronomeBeatsPerBar == kDefaultPatternLength,
               "the default pattern is exactly one 4/4 bar of 16ths");
static_assert (kMinSwingPercent == 50 && kMinSwingPercent <= kDefaultSwingPercent
                   && kDefaultSwingPercent <= kMaxSwingPercent,
               "swing is an MPC-style 50..100 % (50 = straight)");
static_assert (kSeqResolvedWindowCapacity >= 2 * (int) kMaxPatternSteps * kMaxRatchet,
               "the resolved window must hold two full passes of the worst legal pattern without overflow");

//==============================================================================
// Story 10: real-time record and quantise (CAP-9) — AD-8: every range/default/
// capacity constant lives exactly once, here, and the loader (ProjectDoc.h),
// the take/quantise/settings commands (DocCommands.h), the engine's capture
// scheduler and both shells' UIs all read the same values.
//==============================================================================
// The count-in pre-roll: 0 bars = the capture opens at the play boundary (no
// count); 1..2 bars of metronome clicks play before the transport starts.
inline constexpr int kMinCountInBars         = 0;
inline constexpr int kMaxCountInBars         = 2;
inline constexpr int kDefaultCountInBars     = 1;
// Quantise strength (the owner gesture's target): every record's offset moves
// proportionally toward its slot's grid line — offset → offset × (1−strength/100).
inline constexpr int kMinQuantiseStrength     = 0;
inline constexpr int kMaxQuantiseStrength     = 100;
inline constexpr int kDefaultQuantiseStrength = 100;   // a fresh quantise lands on-grid

// The persisted per-step timing offset's absolute bound (kMaxStepOffsetAbsSamples):
// a recorded hit's offset is its residual to its slot's SWUNG 16th line — the
// slot is the round-to-nearest 16th of the capture time (half rounds up), so the
// residual is at most half a 16th span against the plain grid line, plus the
// swing displacement (swing 100 % delays an odd 16th by its full pair's half on
// each side = one span). Derived once, at the SLOWEST LEGAL TEMPO — the ONE
// persisted tempo floor, kMinPersistedTempoMilliBpm (1 milli-BPM), and
// the pinned project-rate ceiling kDefaultSampleRateHz (nothing above 48 kHz in
// v1, AD-8):
//   span(slowest) = kDefaultSampleRateHz · 15000 / 1           (one 16th)
//   bound         = 3 · span(slowest) / 2                      (−1.5·span … +0.5·span)
// Every legal tempo's residual is inside it by construction; the bound is the
// ONE validator's corruption guard, not a musical limit.
inline constexpr std::int64_t kMaxStepOffsetAbsSamples =
    ((std::int64_t) kDefaultSampleRateHz * 15000 * 3) / 2;
// The offset is persisted inside the step record as an integer (the
// swing/gate/ratchet fields' rule); the bound must stay inside the 32-bit
// persisted-integer range the codec enforces. (2^31 − 1 written as the
// literal: windows.h's min/max macros would expand a numeric_limits max()
// call inside this header — the shells' pre-existing restraint.)
static_assert (kMaxStepOffsetAbsSamples <= 2147483647,
               "the step-offset bound must stay inside the persisted 32-bit integer range");

// The note-repeat resolved-event window's capacity: the engine resolves the
// repeat firings for the held pads over the SAME two-pass coverage the
// sequencer window resolves. Worst realistic hold: kPadsPerBank pads held at
// once (the panel's finger count) across 2 · kMaxPatternLength grid slots.
inline constexpr int kMaxNoteRepeatWindowEvents = kPadsPerBank * 2 * kMaxPatternLength;
static_assert (kMaxNoteRepeatWindowEvents >= 1 && kMaxNoteRepeatWindowEvents <= kSeqResolvedWindowCapacity,
               "the note-repeat window shares the resolved-window shape and must fit its capacity");

// The count-in click schedule's capacity: one click per beat of the count
// (bars × beats-per-bar, the metronome's own accent cycle).
inline constexpr int kMaxCountInClicks = kMaxCountInBars * kMetronomeBeatsPerBar;
static_assert (kMaxCountInClicks >= kMetronomeBeatsPerBar,
               "a one-bar count-in must fit its click schedule");

// The record/Q/undo surface: the transport strip's six-button cell width (the
// shared ui/ tree's geometry constant; ≥ the 44 dp touch-target floor of the
// ui-framework §2/§5 checklist).
inline constexpr int kTransportStripButtonWidth = 48;
static_assert (kTransportStripButtonWidth >= 44, "the transport strip's buttons clear the 44 dp touch target");

// Story 29 (Epic 2 W1): the one press-and-hold interval (about a third of a
// second) — the Session clip hold (SessionGrid) and the transport strip's Undo
// hold for redo share this value.
inline constexpr int kHoldGestureMs = 350;
static_assert (kHoldGestureMs > 0 && kHoldGestureMs < 1000,
               "the hold gesture fits inside a second");

//==============================================================================
// Tempo authoring (2026-12-05, owner request): CAP-1 makes the tempo PROJECT
// state but v1 shipped no authoring surface — the transport strip's tempo cell
// is now an editable control (tap opens the tempo drawer). The command is the
// existing undoable SetTempoCommand; these constants are the CONTROL's reach
// and its two nudge steps (a UI rule, not a persisted-range change: the loader
// still accepts any positive integer tempo, and a doc loaded outside the reach
// moves toward it by the step rather than jumping to the bound).
//==============================================================================
inline constexpr int kTempoNudgeFineMilliBpm = 1000;     // 1 BPM
inline constexpr int kTempoNudgeCoarseMilliBpm = 10000;  // 10 BPM
inline constexpr int kTempoControlMinMilliBpm = 20000;   // 20.0 BPM
inline constexpr int kTempoControlMaxMilliBpm = 300000;  // 300.0 BPM
// The loader/command floor for the persisted tempo (1 milli-BPM, an integer
// above zero). NOT the UI reach (kTempoControlMinMilliBpm, 20 BPM) - the ONE
// home shared by the loader and the tempo commands (Epic 1 retro A11 / F13;
// moved here from DocCommands.h).
inline constexpr int kMinPersistedTempoMilliBpm = 1;
inline constexpr int kDefaultTempoMilliBpm = 120000;     // 120.0 BPM - the project's default tempo (ProjectDoc uses this)
static_assert (kDefaultTempoMilliBpm >= kTempoControlMinMilliBpm
                   && kDefaultTempoMilliBpm <= kTempoControlMaxMilliBpm,
               "the default tempo must sit inside the control's reach");
static_assert (kTempoControlMaxMilliBpm <= (std::numeric_limits<int>::max)() - kTempoNudgeCoarseMilliBpm,
               "a coarse nudge at the top bound must not overflow");

// The ONE nudge rule (the ui/ component and both shells' listeners read it):
// moving at or beyond a bound in the delta's direction is inert; otherwise the
// target is clamped into the reach. int64 arithmetic, no overflow at any doc
// value the loader accepts. A doc tempo OUTSIDE the reach moves toward it one
// nudge step at a time (never a jump to a bound).
[[nodiscard]] constexpr int nudgedTempoMilliBpm (int baseMilliBpm, int deltaMilliBpm) noexcept
{
    if (deltaMilliBpm == 0)
        return baseMilliBpm;   // the no-op nudge is inert whatever the base
    const std::int64_t target = (std::int64_t) baseMilliBpm + (std::int64_t) deltaMilliBpm;
    if (deltaMilliBpm > 0 && baseMilliBpm >= kTempoControlMaxMilliBpm)
        return baseMilliBpm;
    if (deltaMilliBpm < 0 && baseMilliBpm <= kTempoControlMinMilliBpm)
        return baseMilliBpm;
    if (baseMilliBpm > kTempoControlMaxMilliBpm && deltaMilliBpm < 0) return (int) std::max<std::int64_t> ((std::int64_t) kTempoControlMaxMilliBpm, target);
    if (baseMilliBpm > kTempoControlMaxMilliBpm && deltaMilliBpm > 0) return baseMilliBpm;   // moving away: inert
    if (baseMilliBpm < kTempoControlMinMilliBpm && deltaMilliBpm > 0) return (int) std::min<std::int64_t> ((std::int64_t) kTempoControlMinMilliBpm, target);
    if (baseMilliBpm < kTempoControlMinMilliBpm && deltaMilliBpm < 0) return baseMilliBpm;   // moving away: inert
    return (int) std::min<std::int64_t> ((std::int64_t) kTempoControlMaxMilliBpm,
                                         std::max<std::int64_t> ((std::int64_t) kTempoControlMinMilliBpm, target));
}

//==============================================================================
// Story 11: microphone sampling (CAP-3) — AD-8: every capture budget/constant
// lives exactly once, here, and the capture recorder, the importer's capture
// commit/mints and both shells' capture flows all read the same values.
//==============================================================================
// The take cap: a capture longer than this auto-stops and commits what fit,
// stated with the numbers — never a silent truncation.
inline constexpr int kMaxCaptureSeconds = 300;   // 5 minutes

// The bounded PCM store's per-channel sample cap, derived from the PINNED RATE
// CEILING (kDefaultSampleRateHz — "nothing above 48 kHz in v1", AD-8), not from
// the wall clock: a capture at exactly the ceiling runs 300 s inside this cap;
// a device that granted a lower rate simply takes longer to fill it. The
// recorder stops on whichever bound arrives first (frames ≥ rate·300 s or the
// store cap) — both stated with the numbers.
inline constexpr std::int64_t kMaxCaptureSamplesPerChannel =
    (std::int64_t) kDefaultSampleRateHz * (std::int64_t) kMaxCaptureSeconds;

// The RT appends into a preallocated lock-free SPSC ring of this many frames
// (per channel); the non-RT drain rides the shells' existing 10 Hz UI tick, so
// the ring only needs to absorb one tick's cadence — seconds of headroom over
// the 100 ms cadence, at the pinned rate ceiling ≈ 5.5 s (and more at any lower
// granted rate). Power of two so the ring arithmetic is a mask (no division on
// the RT path). An overflow (the drain falling behind even this headroom) is a
// counted, visible loss — never a silent drop.
inline constexpr std::size_t kCaptureRingFrames = std::size_t { 1 } << 18;   // 262144 frames

// The normalise target: exactly −1 dBFS, pinned as the literal 10^(−1/20)
// (computed once here in the comment, never at runtime — no libm, AD-7/AD-8):
// 10^(−1/20) = 0.89125094413319820… The normalise mint scales every sample by
// ONE straight IEEE multiply of this constant; nothing else in the take moves.
inline constexpr float kNormaliseTargetLinear = 0.89125094413319820f;

// The audition's fixed velocity (story 11): the LibraryPane's hash-level
// one-shot trigger has no tier context (the capture tiers are the
// PERFORMANCE-hit convention, not an audition gain control) — one pinned
// value both shells' audition triggers ride, sitting inside every velocity
// band so any assigned program sounds.
inline constexpr int kAuditionVelocity = 100;

// The story-11 pins: the ring's power-of-two shape, the store cap inside a
// 32-bit-float RIFF container's per-channel reach, and the normalise target
// strictly inside (0, 1) — a value ≥ 1 would clip instead of peak, and a value
// ≤ 0 has no gain meaning.
static_assert ((kCaptureRingFrames & (kCaptureRingFrames - 1)) == 0 && kCaptureRingFrames > 0,
               "the capture ring's frame count must be a power of two (mask arithmetic on the RT path)");
static_assert (kMaxCaptureSamplesPerChannel > 0
                   && kMaxCaptureSamplesPerChannel <= 2147483647,
               "the capture sample cap must stay inside the canonical WAV container's 32-bit reach");
static_assert (kNormaliseTargetLinear > 0.0f && kNormaliseTargetLinear < 1.0f,
               "the −1 dBFS normalise target must be a strict peak scale inside (0, 1)");
static_assert (kAuditionVelocity >= 1 && kAuditionVelocity <= kMaxVelocity,
               "the audition velocity is a velocity inside the 1..kMaxVelocity convention");

//==============================================================================
// Story 12: the melodic instrument (CAP-7) — AD-8: every zone/note/pitch/loop
// constant lives exactly once, here, and the loader (ProjectDoc.h), the
// commands, the engine's derivation/enforcement and both shells' UIs all read
// the same values.
//==============================================================================
// A melodic program carries 1..kMaxInstrumentZones zones (the loader refuses
// the 9th naming the budget; the success clause's three-zone instrument fits
// with headroom).
inline constexpr int kMaxInstrumentZones = 8;
static_assert (kMaxInstrumentZones >= 3, "the declared polyphony story's success instrument (three zones) must fit the zone budget");

// The per-pad program KIND discriminator (container v7): a pad's program is
// EITHER drum layers (CAP-6, today's record) OR a melodic instrument (CAP-7) —
// the kind's shape is exclusive (a mixed record is refused naming the field).
inline constexpr int kPadProgramKindDrum    = 0;
inline constexpr int kPadProgramKindMelodic = 1;

// The drum/no-note sentinel: a pattern step whose note is kNoteUnset is a drum
// hit (identity rendering); a step with a note 0..127 is note-keyed (the
// melodic record). Negative on purpose: a persisted note is never negative
// except the sentinel.
inline constexpr int kNoteUnset = -1;
inline constexpr int kMinNote   = 0;    // the MIDI key range, inclusive 0..127
inline constexpr int kMaxNote   = 127;

// The key-distance ratio table (the kTuneRatios derivation-comment precedent):
// kKeyRatios[d + kKeyRatioHalfRange] = 2^(d/12) for d in -128..+127 (the full
// ±127-semitone distance domain the (note − keyLow) mapping can produce, since
// notes are 0..127 and so is keyLow). Literal doubles — computed once HERE in
// the comment, never at runtime; two table lookups and one IEEE multiply give
// the melodic ratio (no libm near the audio path, AD-7/AD-8).
inline constexpr int kKeyRatioHalfRange = 128;
inline constexpr int kKeyRatioCount     = 2 * kKeyRatioHalfRange;   // 256 entries
inline constexpr double kKeyRatios[kKeyRatioCount] =
{
    0.00061519582514398127, 0.00065177727254396188, 0.00069053396600248786,
    0.00073159525238119247, 0.00077509816990634713, 0.00082118790552120557,
    0.00087001827943392551, 0.0009217522584782159, 0.0009765625,
    0.0010346319280852498, 0.0010961543440521217, 0.0011613350732448448,
    0.0012303916502879625, 0.0013035545450879238, 0.0013810679320049757,
    0.0014631905047623849, 0.0015501963398126943, 0.0016423758110424111,
    0.001740036558867851, 0.0018435045169564318, 0.001953125,
    0.0020692638561704995, 0.0021923086881042433, 0.0023226701464896895,
    0.0024607833005759251, 0.0026071090901758475, 0.0027621358640099515,
    0.0029263810095247699, 0.0031003926796253885, 0.0032847516220848223,
    0.003480073117735702, 0.0036870090339128636, 0.00390625,
    0.0041385277123409964, 0.0043846173762084892, 0.004645340292979379,
    0.0049215666011518475, 0.0052142181803516976, 0.0055242717280199029,
    0.0058527620190495363, 0.0062007853592507805, 0.0065695032441696445,
    0.0069601462354713997, 0.0073740180678257316, 0.0078125,
    0.0082770554246819929, 0.0087692347524169784, 0.009290680585958758,
    0.0098431332023036951, 0.010428436360703395, 0.011048543456039806,
    0.011705524038099073, 0.012401570718501561, 0.013139006488339289,
    0.013920292470942799, 0.014748036135651463, 0.015625,
    0.016554110849363986, 0.017538469504833957, 0.018581361171917516,
    0.01968626640460739, 0.02085687272140679, 0.022097086912079612,
    0.023411048076198145, 0.024803141437003122, 0.026278012976678578,
    0.027840584941885599, 0.029496072271302926, 0.03125,
    0.033108221698727971, 0.035076939009667914, 0.037162722343835032,
    0.03937253280921478, 0.041713745442813581, 0.044194173824159223,
    0.046822096152396291, 0.049606282874006244, 0.052556025953357156,
    0.055681169883771198, 0.058992144542605852, 0.0625,
    0.066216443397455957, 0.0701538780193358, 0.074325444687670064,
    0.078745065618429574, 0.083427490885627134, 0.088388347648318447,
    0.093644192304792609, 0.09921256574801246, 0.10511205190671431,
    0.11136233976754242, 0.11798428908521168, 0.125,
    0.13243288679491191, 0.1403077560386716, 0.14865088937534013,
    0.15749013123685915, 0.16685498177125427, 0.17677669529663689,
    0.18728838460958522, 0.19842513149602492, 0.21022410381342863,
    0.22272467953508485, 0.23596857817042335, 0.25,
    0.26486577358982383, 0.28061551207734325, 0.29730177875068026,
    0.3149802624737183, 0.33370996354250859, 0.35355339059327379,
    0.37457676921917038, 0.3968502629920499, 0.42044820762685725,
    0.44544935907016964, 0.47193715634084676, 0.5,
    0.52973154717964765, 0.56123102415468651, 0.59460355750136051,
    0.6299605249474366, 0.66741992708501718, 0.70710678118654757,
    0.74915353843834076, 0.79370052598409979, 0.8408964152537145,
    0.89089871814033927, 0.94387431268169353, 1.0,
    1.0594630943592953, 1.122462048309373, 1.189207115002721,
    1.2599210498948732, 1.3348398541700344, 1.4142135623730951,
    1.4983070768766815, 1.5874010519681994, 1.681792830507429,
    1.7817974362806785, 1.8877486253633868, 2.0,
    2.1189261887185906, 2.244924096618746, 2.3784142300054421,
    2.5198420997897464, 2.6696797083400687, 2.8284271247461903,
    2.996614153753363, 3.1748021039363992, 3.363585661014858,
    3.5635948725613571, 3.7754972507267741, 4.0,
    4.2378523774371812, 4.4898481932374912, 4.7568284600108841,
    5.0396841995794928, 5.3393594166801366, 5.6568542494923806,
    5.993228307506727, 6.3496042078727974, 6.727171322029716,
    7.1271897451227151, 7.5509945014535473, 8.0,
    8.4757047548743625, 8.9796963864749824, 9.5136569200217682,
    10.079368399158986, 10.678718833360273, 11.313708498984761,
    11.986456615013454, 12.699208415745595, 13.454342644059432,
    14.25437949024543, 15.101989002907095, 16.0,
    16.951409509748721, 17.959392772949972, 19.027313840043536,
    20.158736798317967, 21.357437666720553, 22.627416997969522,
    23.972913230026901, 25.398416831491197, 26.908685288118864,
    28.508758980490853, 30.203978005814196, 32.0,
    33.902819019497443, 35.918785545899944, 38.054627680087073,
    40.317473596635935, 42.714875333441107, 45.254833995939045,
    47.945826460053802, 50.796833662982394, 53.817370576237728,
    57.017517960981706, 60.407956011628393, 64.0,
    67.805638038994886, 71.837571091799887, 76.109255360174146,
    80.63494719327187, 85.429750666882214, 90.509667991878089,
    95.891652920107603, 101.59366732596479, 107.63474115247546,
    114.03503592196341, 120.81591202325679, 128.0,
    135.61127607798977, 143.67514218359977, 152.21851072034829,
    161.26989438654374, 170.85950133376443, 181.01933598375618,
    191.78330584021521, 203.18733465192958, 215.26948230495091,
    228.07007184392683, 241.63182404651357, 256.0,
    271.22255215597971, 287.35028436719938, 304.43702144069658,
    322.53978877308765, 341.71900266752868, 362.03867196751236,
    383.56661168043064, 406.37466930385892, 430.53896460990183,
    456.14014368785394, 483.26364809302686, 512.0,
    542.44510431195943, 574.70056873439876, 608.87404288139317,
    645.0795775461753, 683.43800533505737, 724.07734393502471,
    767.13322336086128, 812.74933860771785, 861.07792921980365,
    912.28028737570787, 966.52729618605372, 1024.0,
    1084.8902086239189, 1149.4011374687975, 1217.7480857627863,
    1290.1591550923506, 1366.8760106701147, 1448.1546878700494,
    1534.2664467217226,
};

// The table pins itself: the domain is symmetric about d = 0 (ratio exactly 1),
// the octave pairs are exact powers of two, and the count covers the domain.
static_assert (kKeyRatioCount == 2 * kKeyRatioHalfRange
                   && kKeyRatios[kKeyRatioHalfRange] == 1.0
                   && kKeyRatios[kKeyRatioHalfRange + 12] == 2.0
                   && kKeyRatios[kKeyRatioHalfRange - 12] == 0.5
                   && kKeyRatios[kKeyRatioHalfRange + 24] == 4.0,
               "the key-ratio table's domain is the symmetric ±128 half range with exact octave entries");

// The zone loop points: persisted integer sample positions in the pool ENTRY'S
// STORED-RATE domain (the peaks/source-card's displayed domain — the doc keeps
// the editor honest), converted to project-rate frames exactly once per
// program rebuild in the engine's derivation (one documented round-nearest
// scale — the RT never converts, AD-6). loopEnd 0 = no loop (today's one-shot
// read; loopStart 0 with a nonzero loopEnd loops from the data's start).
inline constexpr std::int64_t kLoopNone = 0;
static_assert (kLoopNone == 0, "loopEnd 0 is the documented no-loop sentinel");

// The melodic program's shared filter/env ranges are the layer constants
// above (kMinFilterCutoffStep.. etc.) — the shared card edits the SAME
// persisted ranges, once for all zones; no second copy of any bound.
static_assert (kMaxVoicesPerProgram >= kMaxInstrumentZones,
               "one voice per sounding note: the per-program ceiling must hold every zone sounding at once");

//==============================================================================
// Story 13: the mixer's built-in effects (CAP-12) — AD-8: every effect type id,
// per-type parameter range/default and pinned DSP constant lives exactly once,
// here, and the ONE insert validator (ProjectDoc.h's isValidInsertSlot), the
// commands, the engine's derivation, the effects and both shells' UIs all read
// the same values.
//==============================================================================
// The six built-in CAP-12 effect types (the Never list: no seventh type, no
// plugin hosting). kEffectNone (0) is the EMPTY slot — a v7 file's placeholder
// insert strings read as empty slots, and this id is their one home.
inline constexpr int kEffectNone       = 0;
inline constexpr int kEffectFilter     = 1;
inline constexpr int kEffectEq         = 2;
inline constexpr int kEffectCompressor = 3;
inline constexpr int kEffectDelay      = 4;
inline constexpr int kEffectReverb     = 5;
inline constexpr int kEffectSaturation = 6;
inline constexpr int kEffectTypeCount  = 6;   // filter..saturation (the six CAP-12 names)

// The fixed parameter row per insert slot: every type's parameters live in the
// SAME kInsertParamCount-wide integer row (the loader, the commands and the
// snapshot rows all carry it whole); each type owns its first
// kEffectParamCount[type] entries and the rest stay defaulted (the ONE
// validator refuses a value outside a row field's range — see
// kEffectParamRanges below).
inline constexpr int kInsertParamCount = 4;

// Per-type parameter counts (order: filter, EQ, compressor, delay, reverb,
// saturation — indexed by type-1).
inline constexpr int kEffectParamCounts[kEffectTypeCount] = { 2, 4, 4, 3, 3, 2 };

// Per-type parameter ranges + defaults (row-indexed; type-1 row order). Every
// range is [min, max] inclusive with the default inside it — the static_asserts
// pin that, so the ONE validator can never disagree with a default.
//
//   filter    0 cutoff step 0..63 into kFilterCutoffHz (the SAME table the
//             voice filter reads — one cutoff authority), 1 resonance 0..100.
//   EQ        0 low gain −12..12, 1 mid gain −12..12, 2 high gain −12..12,
//             3 mid-frequency step 0..63 into kFilterCutoffHz.
//   comp      0 threshold 0..100 (% of full scale), 1 ratio 1..20 (:1),
//             2 attack 0..100 ms, 3 release 10..1000 ms.
//   delay     0 time step 0..kDelayTimeStepCount-1 into kDelayTimeMs (free ms,
//             the D3 no-tempo-sync rule), 1 feedback 0..90 %, 2 mix 0..100 %.
//   reverb    0 size 1..100, 1 damping 0..100 %, 2 mix 0..100 %.
//   saturate  0 drive 0..100, 1 mix 0..100 %.
struct EffectParamRange { int min; int max; int def; };
inline constexpr EffectParamRange kEffectParamRanges[kEffectTypeCount][kInsertParamCount] =
{
    // filter
    { { 0, 63, 32 }, { 0, 100, 20 }, { 0, 0, 0 }, { 0, 0, 0 } },
    // EQ (the out-of-count entries are placeholders the validator never reads)
    { { -12, 12, 0 }, { -12, 12, 0 }, { -12, 12, 0 }, { 0, 63, 32 } },
    // compressor
    { { 0, 100, 50 }, { 1, 20, 4 }, { 0, 100, 5 }, { 10, 1000, 100 } },
    // delay
    { { 0, 31, 8 }, { 0, 90, 35 }, { 0, 100, 30 }, { 0, 0, 0 } },
    // reverb
    { { 1, 100, 50 }, { 0, 100, 50 }, { 0, 100, 30 }, { 0, 0, 0 } },
    // saturation
    { { 0, 100, 30 }, { 0, 100, 100 }, { 0, 0, 0 }, { 0, 0, 0 } },
};

inline constexpr int kEffectTypeIds[kEffectTypeCount] =
{ kEffectFilter, kEffectEq, kEffectCompressor, kEffectDelay, kEffectReverb, kEffectSaturation };

// The delay's free-ms step table (D3: no tempo sync — the time is free ms at
// every step). 32 steps, 10..1000 ms; literals computed once HERE (linear
// division in the comment: step i = 10 + i·(990/31) rounded — no libm, AD-7/8).
inline constexpr int   kDelayTimeStepCount = 32;
inline constexpr float kDelayTimeMs[kDelayTimeStepCount] =
{
    10.0f,   41.93548387f,  73.87096774f, 105.80645161f, 137.74193548f, 169.67741935f,
    201.61290323f, 233.54838710f, 265.48387097f, 297.41935484f, 329.35483871f, 361.29032258f,
    393.22580645f, 425.16129032f, 457.09677419f, 489.03225806f, 520.96774194f, 552.90322581f,
    584.83870968f, 616.77419355f, 648.70967742f, 680.64516129f, 712.58064516f, 744.51612903f,
    776.45161290f, 808.38709677f, 840.32258065f, 872.25806452f, 904.19354839f, 936.12903226f,
    968.06451613f, 1000.0f,
};

// The EQ's integer-gain → linear factor table: index = gain + 12 (25 entries).
// factor = 10^(gain/20), literals computed once HERE (never at runtime — no
// libm, AD-7/AD-8); ±12 dB is the capped shelf range.
inline constexpr int   kEqGainTableCount = 25;
inline constexpr float kEqGainFactors[kEqGainTableCount] =
{
    0.251188643f, 0.281838293f, 0.316227766f, 0.354813389f, 0.398107171f,
    0.446683592f, 0.501187234f, 0.562341325f, 0.630957344f, 0.707945784f,
    0.794328235f, 0.891250944f, 1.000000000f, 1.122018454f, 1.258925412f,
    1.412537545f, 1.584893192f, 1.778279410f, 1.995262315f, 2.238721139f,
    2.511886432f, 2.818382931f, 3.162277660f, 3.548133892f, 3.981071706f,
};

// The effects' fixed-size state buffers (AD-5: fixed-size per slot with a
// pinned worst-case budget). Both are per-channel float rings allocated inside
// EVERY preallocated effect instance (AD-5: one instance per built-in type per
// slot, reserved at budget maxima — 8 strips × 4 slots + master 2 + 4 send
// returns = 38 instances; the delay+reverb pair inside all of them is the
// pinned worst case: 38 × (2·48000 + 2·24000) floats ≈ 22 MB, reserved once
// at construction — never allocated in the playback path (AD-5).
//   delay: the longest table step (1000 ms) at the pinned rate ceiling.
//   reverb: the 500 ms buffer the size parameter scales down (size 100 = the
//   full buffer; smaller sizes read a shorter span — the state never grows).
inline constexpr int kEffectDelayBufferFrames  = (int) kDefaultSampleRateHz;        // 48000
inline constexpr int kEffectReverbBufferFrames = (int) kDefaultSampleRateHz / 2;    // 24000
static_assert (kEffectDelayBufferFrames >= (int) (kDelayTimeMs[kDelayTimeStepCount - 1]
                                                   * kDefaultSampleRateHz / 1000.0f),
               "the delay ring must hold the longest table step at the pinned rate ceiling");
static_assert (kEffectDelayBufferFrames >= kEngineSubBlockFrames
                   && kEffectReverbBufferFrames >= kEngineSubBlockFrames,
               "both effect rings must hold a full sub-block without wraparound aliasing");

// The master bus (D6): level only, no pan field and no master pan control
// anywhere. Range/default are the track's own (0..1000, 1000 = unity).
inline constexpr int kDefaultMasterLevel = kDefaultLevel;

// The four FIXED-FUNCTION send returns (D2): A reverb, B delay, C filter,
// D saturation — post-fader at kSendReturnGain, no return parameter UI, no bus
// type assignment, no pre/post toggle. Their pinned internal parameters (the
// return effect's kEffectParamRanges row defaults, with the tail shapes the
// send-to-return clause expects — the reverb tail outlives its source).
inline constexpr int kSendReturnAType = kEffectReverb;
inline constexpr int kSendReturnBType = kEffectDelay;
inline constexpr int kSendReturnCType = kEffectFilter;
inline constexpr int kSendReturnDType = kEffectSaturation;
// The returns' pinned parameter rows (indexed bus-1; row entries past the
// type's count are 0 — the validator's untouched-placeholder rule).
inline constexpr int kSendReturnParams[kMaxSendBuses][kInsertParamCount] =
{
    { 80, 50, 40, 0 },   // A reverb: size 80, damping 50, mix 40
    { 12, 35, 40, 0 },   // B delay: time step 12 (~393 ms, kDelayTimeMs[12]), feedback 35, mix 40
    { 47, 20, 0, 0 },    // C filter: cutoff step 47 (~4.8 kHz), resonance 20
    { 40, 100, 0, 0 },   // D saturation: drive 40, mix 100
};

// The returns' type table (indexed bus-1) — D2's fixed-function assignment.
inline constexpr int kSendReturnTypes[kMaxSendBuses] =
{ kSendReturnAType, kSendReturnBType, kSendReturnCType, kSendReturnDType };

// The story-13 pins: the six types are distinct, every range is well-formed
// with its default inside, the six type ids match their constants, the delay
// table spans exactly 10..1000 ms, and the EQ table is symmetric about unity.
static_assert (kEffectTypeCount == 6 && kInsertParamCount == 4, "the insert parameter row is 4 wide over six types");
static_assert (kEffectTypeIds[0] == kEffectFilter && kEffectTypeIds[1] == kEffectEq
                   && kEffectTypeIds[2] == kEffectCompressor && kEffectTypeIds[3] == kEffectDelay
                   && kEffectTypeIds[4] == kEffectReverb && kEffectTypeIds[5] == kEffectSaturation,
               "the built-in type id table lists exactly the six CAP-12 effect types in order");
static_assert (kSendReturnAType == kEffectReverb && kSendReturnBType == kEffectDelay
                   && kSendReturnCType == kEffectFilter && kSendReturnDType == kEffectSaturation,
               "the four send returns are the fixed-function A reverb / B delay / C filter / D saturation pair (D2)");
// The per-type parameter table pins itself (evaluated at compile time — a
// constexpr lambda walk, since namespace scope forbids statements).
inline constexpr bool kEffectParamTableWellFormed = [] ()
{
    for (int type = 0; type < kEffectTypeCount; ++type)
    {
        if (kEffectParamCounts[type] < 1 || kEffectParamCounts[type] > kInsertParamCount)
            return false;
        for (int p = 0; p < kEffectParamCounts[type]; ++p)
            if (! (kEffectParamRanges[type][p].min <= kEffectParamRanges[type][p].def
                   && kEffectParamRanges[type][p].def <= kEffectParamRanges[type][p].max))
                return false;
    }
    return true;
}();
static_assert (kEffectParamTableWellFormed,
               "every built-in type owns 1..4 parameter row entries and every default sits inside its range");
static_assert (kSendReturnTypes[0] == kEffectReverb && kSendReturnTypes[1] == kEffectDelay
                   && kSendReturnTypes[2] == kEffectFilter && kSendReturnTypes[3] == kEffectSaturation,
               "the send-return type table lists the D2 fixed-function assignment in bus order");
static_assert (kDelayTimeStepCount == 32
                   && kDelayTimeMs[0] == 10.0f && kDelayTimeMs[kDelayTimeStepCount - 1] == 1000.0f,
               "the delay time table spans 10..1000 ms over 32 free-ms steps");
static_assert (kEqGainTableCount == 25 && kEqGainFactors[12] == 1.0f
                   && kEqGainFactors[11] < 1.0f && kEqGainFactors[13] > 1.0f,
               "the EQ gain factor table is symmetric about its unity entry (gain 0)");

//==============================================================================
// Story 14: clips and arrangement capture (CAP-10) — AD-8: every budget/
// follow/default constant lives exactly once, here, and the ONE clip/span
// validators (ProjectDoc.h's isValidClip/isValidArrangementSpan), the clip
// commands (DocCommands.h), the engine's clip table/boundary scheduler and
// both shells' Session/Arrange panes all read the same values.
//==============================================================================
// The clip budgets: 6 slots per track (the mock's row), 48 clips total across
// the 8 tracks. A 7th clip on one track (or the 49th overall) is refused
// naming the budget — never a silent degradation.
inline constexpr int kMaxClipsPerTrack = 6;
inline constexpr int kMaxClipsTotal    = 48;

// The arrangement's shape: 256 bars of timeline (a span's bars stay below it,
// a clip's lengthBars inside 1..256) and 256 persisted spans. A full take
// table drops further events with a counted refusal naming the numbers.
inline constexpr int kMaxArrangementBars  = 256;
inline constexpr int kMaxArrangementSpans = 256;

// A clip name is 1..32 characters (capture auto-names "Clip N"; a longer
// rename is refused naming the bound).
inline constexpr int kMaxClipNameChars = 32;

// The two follow kinds (D12: owner-locked set — no third kind, no probability
// or named-target follows in v1). 0 = none, 1 = nextInTrack (the next
// non-empty slot in the track's row, cyclic; a row whose only clip is itself
// follows to none).
inline constexpr int kClipFollowNone        = 0;
inline constexpr int kClipFollowNextInTrack = 1;
inline constexpr int kClipFollowKindCount   = 2;

// A clip's length: 1..kMaxArrangementBars bars (D1: the clip length is bars,
// not the pattern's 16ths — the follow fires at the boundary after
// lengthBars elapse from the launch).
inline constexpr int kMinClipLengthBars = 1;

// The story-14 pins: the budgets nest, the follow set is exactly the two
// locked kinds, and a clip's length is always a legal timeline length.
static_assert (kMaxClipsPerTrack >= 1 && kMaxClipsTotal >= kMaxClipsPerTrack
                   && kMaxTracks * kMaxClipsPerTrack >= kMaxClipsTotal,
               "the clip budgets are well-formed (the 8 tracks' slots cover the total budget)");
static_assert (kMaxArrangementBars >= 1 && kMaxArrangementBars <= 256
                   && kMaxArrangementSpans >= 1,
               "the arrangement bounds stay inside the pinned 256-bar/256-span shape");
static_assert (kMinClipLengthBars >= 1 && kMinClipLengthBars <= kMaxArrangementBars,
               "a clip's minimum length is a legal timeline length");
static_assert (kClipFollowNone != kClipFollowNextInTrack
                   && kClipFollowNextInTrack == kClipFollowKindCount - 1,
               "the follow kinds are the locked {none, nextInTrack} pair (D12)");
static_assert (kMaxClipNameChars >= 1 && kMaxClipNameChars <= 64,
               "a clip name's bound stays inside the fixed feed slots that carry it");

//==============================================================================
// Story 15: audio tracks (CAP-11) — AD-8: every region/stream/cache constant
// lives exactly once, here, and the ONE region validator (ProjectDoc.h's
// isValidRegion / isValidRegions), the region commands (DocCommands.h), the
// streamer (core/engine/TrackStreamer), the engine's derivation and both
// shells' Arrange/Library panes all read the same values.
//==============================================================================
// The region budgets (D10): 16 regions per track, 64 total. A 17th region on
// one track (or the 65th overall) is refused naming the budget — never a
// silent degradation.
inline constexpr int kMaxRegionsPerTrack = 16;
inline constexpr int kMaxRegionsTotal    = 64;

// A region name is 1..32 characters (assign auto-names "Region N", D1; a
// longer rename is refused naming the bound) — the same shape as the clip
// name's bound.
inline constexpr int kMaxRegionNameChars = 32;

// Region shape (D2/D10): bar-aligned placement on the story-14 span grid,
// sample-accurate trim inside the region, and the fade/length bounds.
inline constexpr int kMinRegionLengthBars = 1;

// The fade cap (D10): a fade longer than 480,000 frames (10 s at 48 kHz) is
// refused naming the cap. Fades are LINEAR over the region's OUTER timeline
// edges (D8) and clamp to the region's total frames.
inline constexpr std::int64_t kMaxRegionFadeFrames = 480000;

// The streaming path (D3/D4 — AD-6/AD-20): the canonical PCM cache is
// interleaved little-endian float32 (the ONE channel layout both shells'
// adapters stream), the mint writes it in bounded chunks of this many frames
// (peak RAM bounded by the source file, never the decoded length), and the
// engine fills one fixed ring per track.
inline constexpr int kStreamCacheChunkFrames = 4096;
inline constexpr int kStreamChannels         = 2;   // stereo interleaved (mono sources duplicate ch0)

// The per-track ring: kStreamRingFrames frames ≈ 2 s at 48 kHz, interleaved
// stereo — ≈ 6 MB total for 8 tracks. The RT only copies from the ring into
// its track's strip accumulator (D4); the engine thread fills it. The ring
// NESTS UNDER the sub-block frame size: the RT's per-sub-block reads and the
// producer's block writes both walk the ring in whole sub-blocks, so the
// frame count must be an exact multiple (the static_assert pins it).
inline constexpr int kStreamRingFrames = 96000;

// The read window opens this many bars before the region's start bar (D4) —
// the engine-thread fill's lookahead so the ring is ready at the region's
// first sample.
inline constexpr int kStreamLookaheadBars = 2;

// The edit-during-playback seam (AD-20): the RT finishes the current buffer
// on the old bounds and switches at the next buffer boundary with a fixed
// linear crossfade of this many frames (old tail out, new in).
inline constexpr int kStreamSeamFrames = 64;

// The story-15 pins: the budgets nest, the name/fade caps are legal, and the
// ring's shape holds both the RT sub-block walk and the seam.
static_assert (kMaxRegionsPerTrack >= 1 && kMaxRegionsTotal >= kMaxRegionsPerTrack
                   && kMaxTracks * kMaxRegionsPerTrack >= kMaxRegionsTotal,
               "the region budgets are well-formed (the 8 tracks' slots cover the total budget)");
static_assert (kMinRegionLengthBars >= 1 && kMinRegionLengthBars <= kMaxArrangementBars,
               "a region's minimum length is a legal timeline length");
static_assert (kMaxRegionNameChars >= 1 && kMaxRegionNameChars <= 64,
               "a region name's bound stays inside the fixed feed slots that carry it");
static_assert (kMaxRegionFadeFrames > 0,
               "the fade cap is a positive frame count");
static_assert (kStreamRingFrames > 0 && kStreamRingFrames % kEngineSubBlockFrames == 0,
               "the stream ring nests under the sub-block frame size (the RT's per-sub-block walk)");
static_assert (kStreamRingFrames >= kStreamSeamFrames * 8,
               "the ring comfortably holds the edit seam's crossfade window");
static_assert (kStreamCacheChunkFrames > 0 && kStreamCacheChunkFrames <= 65536,
               "the cache mint's bounded chunk walk stays inside one decode window");
static_assert (kStreamLookaheadBars >= 1 && kStreamLookaheadBars < kMaxArrangementBars,
               "the stream lookahead is a legal bar count");
static_assert (kStreamSeamFrames >= 1 && kStreamSeamFrames <= kVoiceCutRampSamples * 4,
               "the edit seam is a short, bounded crossfade window");
static_assert (kStreamChannels == 2,
               "the canonical cache is interleaved stereo (mono sources duplicate channel 0)");



//==============================================================================
// Story 16a (CAP-2's end-user surface + the kit-pack ingress) — AD-8: every
// pack-import budget constant lives exactly once, here, and the pack importer
// (core/project/PackImporter), the composite command (DocCommands.h's
// ImportPadKitCommand), the container codec (ProjectDoc.h's v11 bank names)
// and both shells' pack flows all read the same values.
//==============================================================================
// A pack import walks at most this many files (manifests + samples + previews
// inventory): the F9-scale packs sit far below it, and the bound is the
// busy-progress contract's total (the refusal names it).
inline constexpr int kMaxPackFilesPerImport = 512;
// A kit's program-name-derived bank display name is 1..32 UTF-8 BYTES (the
// clip/region name-byte precedent): a longer ProgramName truncates, the count
// stated in the import summary — never a silent cut. Empty is legal (a bank
// whose name is empty renders "Bank N" — the v10 migration's reading).
inline constexpr int kMaxBankNameChars = 32;
// At most 8 kits land from ONE pack import (the pad grid has exactly 8 banks;
// a pack needing more refuses with the numbers).
inline constexpr int kMaxKitsPerPackImport = 8;
// The MPC drum-program pad count: a kit with more instruments than this
// refuses (stated with both numbers — the F9 packs carry 128 pad slots).
inline constexpr int kMaxPackInstrumentsPerKit = 128;

// The story-16a pins: the caps nest against the pad-grid shape and the
// existing name-byte bound, and every budget is positive.
static_assert (kMaxPackFilesPerImport > 0 && kMaxPackInstrumentsPerKit >= kPadCount,
                "the pack caps cover at least one full 16-pad bank per kit");
static_assert (kMaxBankNameChars >= 1 && kMaxBankNameChars <= 64,
                "a bank display name's bound stays inside the fixed feed slots that carry it");
static_assert (kMaxKitsPerPackImport >= 1 && kMaxKitsPerPackImport * kPadsPerBank <= kPadCount,
                "the kit cap's worst case (one bank per kit) fits the pad-grid bank budget");


//==============================================================================
// Story 16 (CAP-13: export and the null-test harness) - AD-8: every export
// format constant and the render driver's bounded chunk live exactly once,
// here; the exporter (core/export/MixdownExporter), both shells' export flows
// and the tests all read the same values.
//==============================================================================
// The deliverable bit depths (D3): 16- and 24-bit integer PCM WAV. 32-bit
// float export is a permanent non-goal (SPEC's non-goals).
inline constexpr int kExportBitDepth16 = 16;
inline constexpr int kExportBitDepth24 = 24;
// The deliverable sample rates (D3). The project rate is 48 kHz; 44.1 kHz is
// the ONE sink-side conversion (the declared rates, nothing else).
inline constexpr int kExportRate44100 = 44100;
inline constexpr int kExportRate48000 = 48000;
// The arrangement export's tail: whole bars past the last arranged bar so the
// effect/send returns decay INSIDE the file (the card states it). At the
// timeline's last bar the tail shrinks (never past kMaxArrangementBars).
inline constexpr int kExportTailBars = 2;
// The render driver's per-pass frame cap: each message-thread chunk renders at
// most this many frames, so the busy feed paints and no UI command can land
// mid-render (the story-16a bounded-chunk posture).
inline constexpr int kExportChunkFrames = 16384;
// The stems' file-name bound (the fixed feed/buffer conventions): a sanitized
// track name shorter than this always fits the writer's name assembly.
inline constexpr int kExportStemNameChars = 64;

// The story-16 pins: the format set is exactly the two declared depths and
// rates, the tail is short and legal, and the chunk nests under the RT's
// sub-block discipline (a chunk is a whole number of sub-blocks).
static_assert (kExportBitDepth16 == 16 && kExportBitDepth24 == 24,
                "the export depths are the two declared integer PCM depths");
static_assert (kExportRate44100 == 44100 && kExportRate48000 == 48000,
                "the export rates are the two declared deliverable rates");
static_assert (kExportTailBars >= 0 && kExportTailBars <= 8,
                "the export tail is a short, legal bar count");
static_assert (kExportChunkFrames > 0 && kEngineSubBlockFrames > 0
                   && kExportChunkFrames % kEngineSubBlockFrames == 0,
                "the export chunk is a whole number of RT sub-blocks (the one block discipline)");
static_assert (kExportStemNameChars >= kMaxRegionNameChars,
                "the stem name bound covers the longest persisted track-ish name");

//==============================================================================
// Story 37 (Epic 2 W5): the sample editor's trim stepper step (D37-d) - one
// tap moves IN/OUT by 10 ms at the entry's stored sample rate, rounded to
// whole frames. UI-transient handles only; TRIM is still the one commit.
//==============================================================================
inline constexpr int kSampleEditorStepMs = 10;
static_assert (kSampleEditorStepMs > 0, "the trim stepper step is a positive number of milliseconds");

//==============================================================================
// Story 34 (Epic 2 W2): the projects store (D34-a..D34-h) - one named project
// per <appData>/projects/<name>.gcp plus a sibling autosave and a registry
// file <appData>/projects.json. A project's name is its file stem (D34-b).
//==============================================================================
inline constexpr int kMaxProjectNameChars = 32;
inline constexpr int kProjectRegistryFormatVersion = 1;
inline constexpr const char* kDefaultProjectStem = "Project-1";
inline constexpr const char* kProjectFileSuffix = ".gcp";
inline constexpr const char* kAutosaveFileSuffix = ".autosave";

static_assert (kMaxProjectNameChars > 0 && kMaxProjectNameChars <= 64,
               "a project name's bound is positive and stays a sane file-stem length");
static_assert (kProjectRegistryFormatVersion >= 1, "the registry format is versioned from 1");
static_assert (kDefaultProjectStem[0] != '\0', "the default project stem is non-empty");

//==============================================================================
// Story 38 (Epic 2 W5): the portable pattern file (D38-a..D38-e) - one bank's
// step records plus the pattern length and swing (never the tempo). ASCII JSON,
// every key required, unknown keys refused, 256 KiB cap, suffix .gcpat.
//==============================================================================
inline constexpr int kPatternFileFormatVersion = 1;
inline constexpr std::size_t kMaxPatternFileBytes = std::size_t { 256 } * 1024u;
inline constexpr int kMaxPatternFileNameChars = 32;
inline constexpr const char* kPatternFileSuffix = ".gcpat";
inline constexpr int kMaxPatternFilePadRoleChars = 16;

static_assert (kPatternFileFormatVersion >= 1, "the pattern file format is versioned from 1");
static_assert (kMaxPatternFileBytes > 0 && kMaxPatternFileBytes <= kMaxContainerBytes,
               "the pattern file cap is positive and nests under the container load guard");
static_assert (kMaxPatternFileNameChars > 0 && kMaxPatternFileNameChars <= kMaxBankNameChars,
               "a pattern name's bound is positive and stays inside the persisted name bounds");
static_assert (kMaxPatternFilePadRoleChars > 0 && kMaxPatternFilePadRoleChars <= kMaxPatternFileNameChars,
               "a pad role label's bound nests under the pattern name bound");
static_assert (kPatternFileSuffix[0] == '.', "the pattern file suffix starts with a dot");
} // namespace gc::core
