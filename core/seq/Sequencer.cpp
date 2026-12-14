#include "seq/Sequencer.h"

#include <algorithm>
#include <limits>

namespace gc::core::seq
{
namespace
{
// divFloor on the (documented) non-negative transport domain — the Transport
// grid's helper shape, kept byte-for-byte in spirit so the two grids agree.
[[nodiscard]] constexpr std::int64_t divFloor (std::int64_t numerator, std::int64_t denominator) noexcept
{
    const std::int64_t quotient = numerator / denominator;
    if ((numerator % denominator) != 0 && ((numerator < 0) != (denominator < 0)))
        return quotient - 1;
    return quotient;
}

// The splitmix64 finalizer (pure integer, no libm — AD-7). One stream per
// render pass; the state advances exactly once per resolved step (the
// probability draw).
[[nodiscard]] inline std::uint64_t mix64 (std::uint64_t z) noexcept
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

// The probability stream's id (one stream in story 9: the per-pass probability
// draw; later stories may add more ids for their own streams).
constexpr std::uint64_t kProbabilityStreamId = 1;

// The per-pass seed derivation (documented once): the project seed and the
// stream id are mixed independently, then the pass start folds in — the same
// (projectSeed, streamId, passStart) triple AD-15 names.
[[nodiscard]] inline std::uint64_t seedStream (std::uint64_t projectSeed, std::uint64_t streamId,
                                               std::int64_t passStart) noexcept
{
    return mix64 (projectSeed ^ mix64 (streamId)) ^ mix64 ((std::uint64_t) passStart);
}

// One candidate step: the resolved step's identity plus the authored fields
// (copied — no doc pointers outlive the resolution call's discipline).
struct Candidate
{
    std::int64_t gridIndex = 0;   // the step's absolute grid 16th index
    std::int64_t offset = 0;      // story 10: the record's timing residual (AD-15)
    int bank = 0;
    int pad = 0;
    int slot = 0;                 // the step index within the pattern (0..length-1)
    int velocity = 0;
    int probability = 0;
    int ratchet = 0;
    int length = 0;                    // story 21: % of one 16th, 0 = natural
    int note = gc::core::kNoteUnset;   // story 12: the record's note (copied, never evaluated here)
};
} // namespace

std::int64_t sixteenthTime (int rateHz, int tempoMilliBpm, std::int64_t sixteenthIndex) noexcept
{
    // divFloor(index · rateHz · 15000, tempoMilliBpm) — the 16th grid (the
    // Transport beat grid at the 16th scale). The caller keeps
    // index · rateHz · 15000 inside int64 via maxSafeGridPosition's envelope
    // (documented in the header).
    const std::int64_t numerator = (std::int64_t) rateHz * 15000;
    const std::int64_t denominator = tempoMilliBpm > 0 ? tempoMilliBpm : 1;
    return divFloor (sixteenthIndex * numerator, denominator);
}

std::int64_t swungSixteenthTime (int rateHz, int tempoMilliBpm, std::int64_t sixteenthIndex, int swingPercent) noexcept
{
    // The swing formula's one implementation (see the header): odd ABSOLUTE
    // grid sixteenths are delayed by (swing − 50)/100 of their 16th pair
    // (pairSpan = t(m+1) − t(m−1)), divFloor rounding — toward earlier.
    std::int64_t time = sixteenthTime (rateHz, tempoMilliBpm, sixteenthIndex);
    const int swing = std::clamp (swingPercent, kMinSwingPercent, kMaxSwingPercent);
    if ((sixteenthIndex & 1) != 0 && swing > kMinSwingPercent)
    {
        const std::int64_t pairSpan = sixteenthTime (rateHz, tempoMilliBpm, sixteenthIndex + 1)
                                          - sixteenthTime (rateHz, tempoMilliBpm, sixteenthIndex - 1);
        time += divFloor ((std::int64_t) (swing - kMinSwingPercent) * pairSpan, 100);
    }
    return time;
}

std::int64_t sixteenthIndexAt (int rateHz, int tempoMilliBpm, std::int64_t position) noexcept
{
    // m = divFloor(position · tempoMilliBpm, rateHz · 15000). The direct
    // product overflows for extreme (position, tempo) pairs, so the division
    // runs in two stages — exact for every position the locate bound allows:
    //   q·tempo ≤ (INT64_MAX/4 / rate·15000) · INT32_MAX < 2^63, and
    //   r < rate·15000 ≤ 7.2e8 so r·tempo < 1.6e18 < 2^63.
    const std::int64_t numerator = (std::int64_t) rateHz * 15000;
    const std::int64_t denominator = tempoMilliBpm > 0 ? tempoMilliBpm : 1;
    if (position <= 0)
        return 0;
    const std::int64_t q = position / numerator;
    const std::int64_t r = position % numerator;
    return q * denominator + divFloor (r * denominator, numerator);
}

int lengthPercentForHold (std::int64_t heldSamples, int rateHz, int tempoMilliBpm) noexcept
{
    if (heldSamples <= 0 || tempoMilliBpm <= 0)
        return kStepLengthNatural;
    const std::int64_t span = sixteenthTime (rateHz, tempoMilliBpm, 1);
    if (span <= 0)
        return kStepLengthNatural;
    // Round to nearest percent — the hold's own musical length, not a cut.
    const std::int64_t percent = divFloor (heldSamples * 100 + span / 2, span);
    return (int) std::clamp<std::int64_t> (percent, kMinStepLengthPercent, kMaxStepLengthPercent);
}

std::int64_t passIndexAt (int rateHz, int tempoMilliBpm, int lengthSteps, std::int64_t position) noexcept
{
    const int length = lengthSteps >= 1 ? lengthSteps : 1;
    return sixteenthIndexAt (rateHz, tempoMilliBpm, position) / length;
}

std::int64_t maxSafeGridPosition (int tempoMilliBpm) noexcept
{
    // The worst grid product is sixteenthIndex · rate·15000, and the index the
    // scheduler reaches is ≈ position · tempo / (rate·15000), so the product is
    // ≈ position · tempo. Keeping position ≤ (INT64_MAX/4) / tempo bounds every
    // grid product inside int64 with headroom (the locate bound is INT64_MAX/4).
    const std::int64_t tempo = tempoMilliBpm > 0 ? tempoMilliBpm : 1;
    return (std::numeric_limits<std::int64_t>::max() / 4) / tempo;
}

void resolveWindow (const ResolveInput& input, ResolvedWindow& out) noexcept
{
    out = ResolvedWindow {};

    const int rateHz = input.rateHz;
    const int tempoMilliBpm = input.tempoMilliBpm;
    const project::Pattern* pattern = input.pattern;
    if (pattern == nullptr || rateHz <= 0 || tempoMilliBpm <= 0
        || input.firstSixteenth < 0 || input.horizonSixteenth <= input.firstSixteenth)
    {
        out.refused = true;   // a malformed resolution request is refused, never guessed
        return;
    }

    // The persisted ranges are the ONE validator's domain (the loader and the
    // commands enforce them); the scheduler clamps defensively and resolves —
    // a value that could not persist cannot be reached here in practice.
    const int length = std::clamp (pattern->length, kMinPatternLength, kMaxPatternLength);
    const int swing = std::clamp (pattern->swing, kMinSwingPercent, kMaxSwingPercent);

    const std::int64_t horizonEnd = sixteenthTime (rateHz, tempoMilliBpm, input.horizonSixteenth);
    // The grid-safety envelope (the header's documented bound): beyond it the
    // grid products would overflow — refuse with the flag, never silently.
    if (horizonEnd > maxSafeGridPosition (tempoMilliBpm))
    {
        out.refused = true;
        return;
    }

    // Gather the ON steps whose slot plays, in the canonical (slot, bank, pad)
    // order — the stream consumption order is deterministic whatever order the
    // doc carries the records in, and every pass replays the same order.
    Candidate candidates[kMaxPatternSteps] {};
    int candidateCount = 0;
    for (const auto& step : pattern->steps)
    {
        if (step.on == 0)
            continue;   // a toggled-off record keeps its fields and never fires
        if (step.step < 0 || step.step >= length)
            continue;   // a dormant slot (≥ the current length) never fires
        if (candidateCount >= (int) kMaxPatternSteps)
            break;      // the ONE validator already refuses a doc above the budget
        Candidate& candidate = candidates[candidateCount++];
        candidate.gridIndex = step.step;   // the slot within the pattern (per-pass offset added below)
        candidate.bank = step.bank;
        candidate.pad = step.pad;
        candidate.slot = step.step;
        candidate.velocity = step.velocity;
        candidate.probability = step.probability;
        candidate.ratchet = step.ratchet;
        candidate.length = step.length;
        candidate.note = step.note;        // story 12: the note identity rides the candidate (AD-15)
        candidate.offset = step.offset;    // story 10: the recorded residual rides the candidate (AD-15)
    }

    for (int i = 1; i < candidateCount; ++i)   // insertion sort (n ≤ 512)
        for (int j = i; j > 0; --j)
        {
            const Candidate& a = candidates[j - 1];
            const Candidate& b = candidates[j];
            if (a.gridIndex < b.gridIndex
                || (a.gridIndex == b.gridIndex && (a.bank < b.bank || (a.bank == b.bank && a.pad <= b.pad))))
                break;
            std::swap (candidates[j - 1], candidates[j]);
        }

    // Resolve the passes that tile the coverage: each pass seeds ITS OWN stream
    // from (projectSeed, streamId, passStart) — the render-scoped seeds of
    // AD-15 — and advances exactly once per resolved step (the same records
    // replay every pass at their shifted grid positions).
    std::int64_t passStartSixteenth = input.firstSixteenth;
    while (passStartSixteenth < input.horizonSixteenth)
    {
        const std::int64_t passStart = sixteenthTime (rateHz, tempoMilliBpm, passStartSixteenth);
        std::uint64_t state = seedStream (input.projectSeed, kProbabilityStreamId, passStart);

        for (int i = 0; i < candidateCount; ++i)
        {
            const Candidate& candidate = candidates[i];

            // One draw per resolved step — the probability roll is the stream's
            // whole consumption; the ratchet sub-hits are deterministic
            // placements of that one resolution (see the header's note).
            state = mix64 (state);
            const int probability = std::clamp (candidate.probability, kMinStepProbability, kMaxStepProbability);
            if ((int) (state % 100ull) >= probability)
                continue;   // the draw said no

            const std::int64_t gridIndex = passStartSixteenth + candidate.slot;
            const std::int64_t stepTime0 = sixteenthTime (rateHz, tempoMilliBpm, gridIndex);
            const std::int64_t stepTime1 = sixteenthTime (rateHz, tempoMilliBpm, gridIndex + 1);
            const std::int64_t span = stepTime1 - stepTime0;   // ≥ 0 (monotonic grid)

            // Swing (the documented formula, through the ONE helper — the same
            // lines the engine's repeat schedule and the take's recorded
            // offsets read): the odd grid sixteenths are delayed by
            // (swing − 50)/100 of their 16th pair.
            std::int64_t stepTime = swungSixteenthTime (rateHz, tempoMilliBpm, gridIndex, swing);

            // Story 10 (AD-15): THE OFFSET SEAM — the record's timing residual
            // shifts resolution inside the ONE scheduler, added to the slot's
            // swung step time BEFORE the gate math, so the gate end and the
            // ratchet sub-hits shift together with it (a recorded note plays
            // exactly like an authored step at its slot with a residual). An
            // off-grid offset can push an event past its pass end — the same
            // final-sort behaviour swing already produces.
            stepTime += candidate.offset;

            // The step's length: 0 = natural full decay (no scheduled cut);
            // otherwise the cut lands at cutEnd (may cross the pass boundary).
            const int lengthPercent = std::clamp (candidate.length, kStepLengthNatural, kMaxStepLengthPercent);
            const bool cutActive = lengthPercent > kStepLengthNatural;
            const std::int64_t cutEnd = cutActive ? stepTime + divFloor ((std::int64_t) lengthPercent * span, 100)
                                                  : 0;

            const int padId = candidate.bank * kPadsPerBank + candidate.pad;
            const int ratchet = std::clamp (candidate.ratchet, kMinRatchet, kMaxRatchet);
            for (int r = 0; r < ratchet; ++r)
            {
                // r sub-hits evenly spaced inside the step's sixteenth span. A
                // sub-hit at or past the cut end never sounds — the step's
                // voices live only INSIDE the length window (the sub-hit at the
                // cut end would be a zero-length blip).
                const std::int64_t subTime = stepTime + divFloor ((std::int64_t) r * span, (std::int64_t) ratchet);
                if (cutActive && subTime >= cutEnd)
                    continue;   // the note already ended: this sub-hit never sounds
                const int gateFrames = cutActive
                                           ? (int) std::max<std::int64_t> (1, cutEnd - subTime)
                                           : 0;

                ++out.attempted;
                if (out.count >= kSeqResolvedWindowCapacity)
                {
                    out.overflow = true;   // AD-5: refused with the numbers, never truncated
                    continue;
                }
                ResolvedEvent& event = out.events[out.count++];
                event.transportTime = subTime;
                event.padId = (std::int16_t) padId;
                // The same defensive clamp the sibling fields get: an
                // out-of-range in-memory velocity would truncate through the
                // int8 event slot into a negative value.
                event.velocity = (std::int8_t) std::clamp (candidate.velocity, kMinStepVelocity, kMaxVelocity);
                event.gateFrames = gateFrames;
                event.note = (std::int16_t) candidate.note;   // story 12: the pitch identity, copied through
            }
        }

        passStartSixteenth += length;
    }

    // Delivery order: sort the window by (transportTime, padId). The pass loop
    // produces nearly-sorted runs (a fully-swung last 16th can land past its
    // pass's end), so the insertion sort is cheap and the RT consumes in order.
    for (int i = 1; i < out.count; ++i)
        for (int j = i; j > 0; --j)
        {
            const ResolvedEvent& a = out.events[j - 1];
            const ResolvedEvent& b = out.events[j];
            if (a.transportTime < b.transportTime
                || (a.transportTime == b.transportTime && a.padId <= b.padId))
                break;
            std::swap (out.events[j - 1], out.events[j]);
        }
}
} // namespace gc::core::seq
