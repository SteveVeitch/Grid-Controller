#pragma once

#include <cstdint>
#include <type_traits>

#include "Constants.h"
#include "project/ProjectDoc.h"

namespace gc::core::seq
{
//==============================================================================
// Story 9 (AD-15/AD-7): THE one step-semantics authority. Probability, ratchet,
// swing, the step gate and the pattern loop are resolved in exactly ONE place —
// this scheduler — against explicitly seeded RNG streams; the RT path consumes
// the resolved events from the snapshot and never re-evaluates step semantics.
// Export (story 16) resolves through the same pure function.
//
// The scheduler is a pure function of (pattern state, tempo, rate, pass start,
// seed) → the resolved event list. Same inputs ⇒ identical events, bit for
// bit, on every target (AD-7: pure integer arithmetic — no libm, no floats in
// the resolution).
//
// Story 10 (AD-15): the recorded per-step timing offset is resolved HERE, in
// the ONE scheduler — the offset is added to the slot's swung step time
// BEFORE the gate math, so the gate end and the ratchet sub-hits shift
// together with the offset (a recorded note behaves exactly like an authored
// step at its slot with a residual). The RT consumes the resolved events and
// never re-derives the recorded timing.
//
// Grid (documented once — mirrors Transport's integer beat grid at the 16th
// scale, Transport.cpp:71-74's correction kept):
//   sixteenth m sits at divFloor(m · rateHz · 15000, tempoMilliBpm) transport
//   samples (a 16th is 1/4 beat: rateHz·60000/4 = rateHz·15000 per 16th
//   index). The grid is exact from transport sample 0 — no drift, ever.
//
// Passes (the "pass start" of AD-15): pass k covers sixteenths [k·L, (k+1)·L)
// for the pattern length L, so its start is sixteenthTime(k·L) — for the
// default L=16 that is exactly the bar start ("the pass-start bar"); any other
// length tiles the same grid at its own period. Each pass seeds ITS OWN stream
// deterministically (seed = mix(projectSeed, streamId, passStart)) and the
// stream advances exactly once per resolved step — the probability draw — so a
// step's ratchet sub-hits are deterministic placements of that one resolution
// and re-resolution can never re-roll a resolved step.
//
// Swing (the documented formula): step m is delayed by
//     (swing − 50)/100 × pairSpan   where pairSpan = sixteenthTime(m+1) − sixteenthTime(m−1)
// for ODD grid sixteenths (the offbeat sits at swing % of its 16th pair, MPC
// style: at 54 % the delay is 4 % of the pair, at 100 % the offbeat lands on
// the next even 16th). swing is applied by GRID index (not per-pass index), so
// the offbeat keeps its placement against the click for every length.
//
// Ratchet: r sub-hits evenly spaced INSIDE the step's sixteenth span, at
//     stepTime + divFloor(r_i · span, r).
//
// Step gate/length (story 21): `length` is the note's sounding time in PERCENT
// of one 16th at the resolution tempo. 0 = natural full decay (no scheduled
// cut, the retired gate's 100); otherwise the step's sounding voices are cut at
//     cutEnd = stepTime + divFloor(length % · span, 100)
// through a scheduled RT cut beside the choke/mute cut paths (the owner's
// option A). A value above 100 sounds across the pattern-pass boundary — the
// cut is NOT clipped at the pass end (blueprint D4/PB-1..PB-4): it rides the
// voice that started it (PB-2), a re-fire while an earlier voice still sounds
// follows today's trigger rule with no steal (PB-3), and the cap is one
// maximum-length pass (PB-4, kMaxStepLengthPercent). A sub-hit whose start lies
// at or beyond the cut end never sounds (the note already ended — the step's
// voices live only inside its length window).
//
// Overflow (AD-5 posture): a horizon that produces more events than the fixed
// window capacity is REFUSED with the numbers (attempted vs capacity) — never
// a silent truncation, never a partial pattern.
//==============================================================================

// The resolved event: one fired (sub-)hit, in TRANSPORT time (the playhead
// time it fires at). The RT maps it to the stream time through the transport
// anchor at consumption. Story 12: the record's NOTE rides the event (the
// drum sentinel kNoteUnset, or the melodic key 0..127 the RT maps through the
// enforcement point's zone select — the scheduler stays a pure function of
// step semantics, AD-15; the note is copied, never evaluated here).
// Trivially copyable — the window travels inside the engine snapshot's three
// triple-buffer slots (fixed snapshot budgets, AD-5).
struct ResolvedEvent
{
    std::int64_t transportTime = 0;   // the transport samples the event fires at
    std::int32_t gateFrames = 0;      // 0 = natural decay; > 0: the voice self-cuts after this many output frames
    std::int16_t padId = -1;          // bank * kPadsPerBank + pad
    std::int16_t note = (std::int16_t) gc::core::kNoteUnset;   // story 12: the drum sentinel or the melodic key
    std::int8_t velocity = 0;         // 1..127 (the step's lane value)
};

// The fixed-capacity resolved-event window (trivially copyable — it travels
// inside the engine snapshot).
struct ResolvedWindow
{
    ResolvedEvent events[kSeqResolvedWindowCapacity] {};
    int count = 0;          // events in the window (sorted by transportTime, then padId)
    int attempted = 0;      // events the horizon produced (the overflow refusal's number)
    bool overflow = false;  // attempted > capacity: the window is refused whole
    bool refused = false;   // the grid-safety envelope refused the resolution
};

static_assert (std::is_trivially_copyable_v<ResolvedWindow>,
               "the resolved window travels inside the engine snapshot (must be trivially copyable)");

struct ResolveInput
{
    const project::Pattern* pattern = nullptr;
    int rateHz = (int) kDefaultSampleRateHz;
    int tempoMilliBpm = 120000;
    std::int64_t firstSixteenth = 0;    // resolve passes from this grid 16th (the current pass's start)
    std::int64_t horizonSixteenth = 0;  // ... up to (exclusive) this grid 16th
    std::uint64_t projectSeed = 0;
};

// The one resolution (AD-15). Fills `out`; never allocates; noexcept (pure
// integer arithmetic over caller-owned storage).
void resolveWindow (const ResolveInput& input, ResolvedWindow& out) noexcept;

//==============================================================================
// Grid helpers (the scheduler owns the 16th-grid math; the engine's re-scope
// check and the Steps pane's playhead column share them — one home).
//==============================================================================

// sixteenth `index` sits at this transport sample position (divFloor grid).
[[nodiscard]] std::int64_t sixteenthTime (int rateHz, int tempoMilliBpm, std::int64_t sixteenthIndex) noexcept;

// Story 10: the SWUNG line — where an authored step at absolute grid 16th
// `sixteenthIndex` plays: the plain grid time, delayed for odd indices by the
// documented swing formula ((swing − 50)/100 of the 16th pair). The ONE
// implementation of that formula — the scheduler resolves authored steps with
// it, and the engine's note-repeat schedule and the take's recorded offsets
// read the same helper (one home, one shape).
[[nodiscard]] std::int64_t swungSixteenthTime (int rateHz, int tempoMilliBpm, std::int64_t sixteenthIndex,
                                               int swingPercent) noexcept;

// The 16th index whose slot contains `position` (two-stage division so the
// position·tempo product never overflows — see the .cpp's documented shape).
[[nodiscard]] std::int64_t sixteenthIndexAt (int rateHz, int tempoMilliBpm, std::int64_t position) noexcept;

// Story 21: the ONE recorded-hold conversion — a hold measured in transport
// samples reads as a step `length` (percent of one 16th, round to nearest,
// floored at the minimum percent and capped at kMaxStepLengthPercent). A
// non-positive hold or a non-positive span reads as natural (0): a press with
// no measurable length must never shrink the note. Used only on the engine
// thread at drain time (the same "computed at drain time" rule as the residual).
[[nodiscard]] int lengthPercentForHold (std::int64_t heldSamples, int rateHz, int tempoMilliBpm) noexcept;

// The pass index containing `position` for a pattern `lengthSteps` long.
[[nodiscard]] std::int64_t passIndexAt (int rateHz, int tempoMilliBpm, int lengthSteps, std::int64_t position) noexcept;

// The transport position bound the grid math is overflow-safe inside (the
// same session envelope Transport.cpp documents — position · tempoMilliBpm far
// below 2^63 — made explicit so the scheduler refuses beyond it, never
// silently). The locate bound (Engine's kMaxLocateSamples = INT64_MAX/4)
// combined with this per-tempo bound keeps every grid product inside int64.
[[nodiscard]] std::int64_t maxSafeGridPosition (int tempoMilliBpm) noexcept;
} // namespace gc::core::seq
