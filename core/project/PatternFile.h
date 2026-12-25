#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "project/ProjectDoc.h"

namespace gc::core::project
{
// Story 38 (D38-a..D38-e): the portable pattern file - ONE bank's step records
// plus the pattern length and swing (never the tempo: tempo is a transport
// setting shared by every bank). ASCII JSON, every key required, unknown keys
// refused, 256 KiB cap. Records map by pad index; padRoles holds the pad's
// role at save time as informational metadata (not a remap, not yet shown).

struct PatternFileStep
{
    int pad = 0;
    int step = 0;
    int note = gc::core::kNoteUnset;
    int velocity = gc::core::kDefaultCaptureVelocity;
    std::int64_t offset = 0;
    int probability = gc::core::kDefaultStepProbability;
    int ratchet = gc::core::kDefaultRatchet;
    int length = gc::core::kDefaultStepLengthPercent;
    int on = 0;

    [[nodiscard]] PatternStep toPatternStep (int bank) const;

    bool operator== (const PatternFileStep&) const = default;
};

struct PatternFileData
{
    juce::String name;
    int length = gc::core::kDefaultPatternLength;
    int swing = gc::core::kDefaultSwingPercent;
    juce::String padRoles[16];
    std::vector<PatternFileStep> steps;

    bool operator== (const PatternFileData&) const = default;
};

class PatternFile final
{
public:
    static constexpr const char* kFormatName = "grid-controller-pattern";

    // The ONE pattern-file / project name rule (story 34 / 39): 1..32 ASCII
    // letters, digits, '-' or '_'. No path separators, no spaces, no whitespace.
    [[nodiscard]] static bool isValidPatternFileName (const juce::String& name, juce::String& outReason);

    // The strict data rule shared by the writer and the parser: name rule,
    // range fields, non-ASCII / over-long roles, the 512-record budget, valid
    // step ranges and unique (pad, step, note).
    [[nodiscard]] static bool validatePatternFileData (const PatternFileData& data, juce::String& outReason);

    // The file JSON:
    // { "format": "grid-controller-pattern", "format_version": 1,
    //   "name": "<= 32 chars", "length": 16, "swing": 50,
    //   "pad_roles": [16 strings, each empty or <= 16 chars],
    //   "steps": [ { "pad": 0, "step": 4, "note": -1, "velocity": 90,
    //                "offset": 0, "probability": 100, "ratchet": 1,
    //                "length": 0, "on": 1 }, ... ] }
    [[nodiscard]] static juce::String serialisePatternFile (const PatternFileData& data);

    // Strict parse: ASCII only, size cap, object shape, every key required,
    // unknown keys refused, every field in range, duplicate (pad, step, note)
    // refused. outReason names the first bad field.
    [[nodiscard]] static bool parsePatternFile (const juce::String& text,
                                                PatternFileData& out,
                                                juce::String& outReason);

    // Atomic write (stage + flush + rename over the target).
    [[nodiscard]] static io::PortStatus writePatternFile (io::IFileAccessPort& fs,
                                                          const juce::String& logicalPath,
                                                          const PatternFileData& data);

    // Bounded read: refuses a file above kMaxPatternFileBytes through the
    // load guard before the text is parsed.
    [[nodiscard]] static io::PortStatus readPatternFile (io::IFileAccessPort& fs,
                                                         const juce::String& logicalPath,
                                                         PatternFileData& out,
                                                         juce::String& outReason);
};
} // namespace gc::core::project
