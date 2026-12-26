//==============================================================================
// Story 19 (A1-A7): the shell-shared acceptance scenario — see the header.
//==============================================================================

#include "AcceptanceScenario.h"

#include "undo/UndoStack.h"

#include <cmath>
#include <cstring>

namespace gc::acceptance
{
namespace
{
constexpr int kProjectRate = 48000;

//==============================================================================
// A 48 kHz mono 16-bit PCM WAV fixture. Deterministic: the same Fixture always
// produces identical bytes (a rerun imports to the same hash and is a no-op).
//==============================================================================
void pushU16 (std::vector<char>& bytes, std::uint16_t v)
{
    bytes.push_back ((char) (v & 0xff));
    bytes.push_back ((char) ((v >> 8) & 0xff));
}

void pushU32 (std::vector<char>& bytes, std::uint32_t v)
{
    bytes.push_back ((char) (v & 0xff));
    bytes.push_back ((char) ((v >> 8) & 0xff));
    bytes.push_back ((char) ((v >> 16) & 0xff));
    bytes.push_back ((char) ((v >> 24) & 0xff));
}

constexpr double kTwoPi = 6.283185307179586;
} // namespace

const std::array<Fixture, kFixtureCount> kFixtures = { {
    // Kick/bass fundamentals are raised into a phone speaker's range (55/110 Hz
    // made the tiny driver buzz, which reads as "static/grit"). These are still
    // low for musical content but reproducible on-device.
    { "kick",  0.30, { 160.0, 0.0, 0.0 }, 12.0 },
    // Warmer partials than the first cut (3 kHz snare / 6 kHz hat read as
    // harsh "grit" on a phone speaker): 1.8 kHz and 2.5 kHz stay crisp without
    // the piercing top end.
    { "snare", 0.25, { 180.0, 1800.0, 0.0 }, 18.0 },
    { "hat",   0.125, { 2500.0, 0.0, 0.0 }, 60.0 },
    { "bass",  1.00, { 240.0, 0.0, 0.0 }, 0.0 },
    { "chord", 2.00, { 220.0, 277.18, 329.63 }, 0.0 },
    { "tone",  3.00, { 440.0, 0.0, 0.0 }, 0.0 },
} };

const Fixture& fixtureAt (int index)
{
    return kFixtures[(std::size_t) juce::jlimit (0, kFixtureCount - 1, index)];
}

std::vector<char> makeFixtureWavBytes (const Fixture& fixture)
{
    const int frames = (int) std::lround (fixture.seconds * (double) kProjectRate);
    const int dataBytes = frames * 2;   // mono, 16-bit

    std::vector<char> bytes;
    bytes.reserve ((std::size_t) (44 + dataBytes));
    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (bytes, (std::uint32_t) (36 + dataBytes));
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E' });
    bytes.insert (bytes.end(), { 'f', 'm', 't', ' ' });
    pushU32 (bytes, 16u);
    pushU16 (bytes, 1u);                       // PCM
    pushU16 (bytes, 1u);                       // mono
    pushU32 (bytes, (std::uint32_t) kProjectRate);
    pushU32 (bytes, (std::uint32_t) (kProjectRate * 2));
    pushU16 (bytes, 2u);                       // block align
    pushU16 (bytes, 16u);                      // bits
    bytes.insert (bytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (bytes, (std::uint32_t) dataBytes);

    int partialCount = 0;
    for (const double hz : fixture.hz)
        if (hz > 0.0)
            ++partialCount;
    if (partialCount == 0)
        partialCount = 1;

    for (int n = 0; n < frames; ++n)
    {
        const double t = (double) n / (double) kProjectRate;
        double sample = 0.0;
        for (const double hz : fixture.hz)
            if (hz > 0.0)
                sample += std::sin (kTwoPi * hz * t);
        sample /= (double) partialCount;

        double env = 1.0;
        if (fixture.decay > 0.0)
            env = std::exp (-fixture.decay * t);
        // A short fade on the sustained tails so a region loop seam never clicks.
        else
        {
            const double fadeIn = 0.005, fadeOut = 0.02;
            if (t < fadeIn)
                env = t / fadeIn;
            const double remain = fixture.seconds - t;
            if (remain < fadeOut)
                env = juce::jmin (env, remain / fadeOut);
        }

        // Keep each fixture quiet (~-20 dBFS peak): the acceptance scenario
        // sums five looping regions plus three pad tracks at unity track level,
        // so full-amplitude fixtures clipped the master (no limiter by design).
        // 0.10 keeps the worst-case 8-source sum under 0 dBFS.
        const double v = juce::jlimit (-0.95, 0.95, sample * 0.10 * env);
        pushU16 (bytes, (std::uint16_t) (std::int16_t) std::lround (v * 32767.0));
    }

    return bytes;
}

std::array<const char*, kTrackCount> trackNames()
{
    return { { "Drums", "Bass", "Chords", "Chop", "Audio 5", "Audio 6", "Audio 7", "Audio 8" } };
}

//==============================================================================
namespace
{
project::Track makeTrack (std::int64_t id, const char* name)
{
    project::Track track;
    track.id = id;
    track.name = name;
    return track;
}

project::PadProgram makeDrumProgram (int pad, const juce::String& hash, std::int64_t trackId)
{
    project::PadProgram program;
    program.bank = 0;
    program.pad = pad;
    program.kind = gc::core::kPadProgramKindDrum;
    program.outputTrackId = trackId;
    project::PadLayer layer;
    layer.hashHex = hash;
    // A few ms of attack/release: a 0 ms attack is an instant 0->1 step at
    // every hit, and a dense hat stream of those clicks reads as "static/grit"
    // on a phone speaker. The envelope keeps the onsets click-free.
    layer.envAttackMs = 4;
    layer.envReleaseMs = 25;
    program.layers.push_back (layer);
    return program;
}

project::PadProgram makeMelodicProgram (int pad, const juce::String& hash, std::int64_t trackId,
                                        int keyLow, int keyHigh)
{
    project::PadProgram program;
    program.bank = 0;
    program.pad = pad;
    program.kind = gc::core::kPadProgramKindMelodic;
    program.outputTrackId = trackId;
    project::InstrumentZone zone;
    zone.hashHex = hash;
    zone.keyLow = keyLow;
    zone.keyHigh = keyHigh;
    program.zones.push_back (zone);
    // Soften the shared melodic envelope so note onsets/offsets are click-free.
    program.sharedEnvAttackMs = 5;
    program.sharedEnvReleaseMs = 80;
    return program;
}

project::PatternStep makeStep (int pad, int slot, int note)
{
    project::PatternStep step;
    step.bank = 0;
    step.pad = pad;
    step.step = slot;
    step.on = 1;
    step.velocity = 80;   // softer than 100: five layered regions + drums was harsh to the ear
    step.probability = gc::core::kDefaultStepProbability;
    step.ratchet = gc::core::kDefaultRatchet;
    step.length = gc::core::kDefaultStepLengthPercent;
    step.offset = 0;
    step.note = note;
    return step;
}

void addTakeEntry (std::vector<undo::CommitTakeCommand::Entry>& entries, int pad, int slot, int note)
{
    undo::CommitTakeCommand::Entry entry;
    entry.bank = 0;
    entry.pad = pad;
    entry.stepIndex = slot;
    entry.note = note;
    entry.before = undo::SetStepCommand::Slot {};
    entry.after.present = true;
    entry.after.step = makeStep (pad, slot, note);
    entries.push_back (entry);
}

project::InsertSlot emptyInsert (int slot)
{
    project::InsertSlot s;
    s.slot = slot;
    s.type = gc::core::kEffectNone;
    return s;
}

project::InsertSlot makeInsert (int slot, int type)
{
    project::InsertSlot s;
    s.slot = slot;
    s.type = type;
    if (type > gc::core::kEffectNone)
    {
        const int row = type - 1;
        const int count = gc::core::kEffectParamCounts[row];
        for (int i = 0; i < count && i < gc::core::kInsertParamCount; ++i)
            s.params[i] = gc::core::kEffectParamRanges[row][i].def;
    }
    return s;
}

project::InsertSlot insertWithParam (int slot, int type, int param, int value)
{
    auto s = makeInsert (slot, type);
    if (param >= 0 && param < gc::core::kInsertParamCount)
        s.params[param] = value;
    return s;
}

project::AudioRegion makeRegion (std::int64_t trackId, const char* name, const juce::String& hash,
                                 int startBar, int lengthBars, std::int64_t sourceFrames,
                                 bool loop, std::int64_t fadeFrames)
{
    project::AudioRegion region;
    region.trackId = trackId;
    region.name = name;
    region.hashHex = hash;
    region.startBar = startBar;
    region.lengthBars = lengthBars;
    region.sourceOffsetFrames = 0;
    region.sourceLengthFrames = sourceFrames;
    region.fadeInFrames = fadeFrames;
    region.fadeOutFrames = fadeFrames;
    region.loop = loop ? 1 : 0;
    return region;
}

std::int64_t fixtureFramesAtProjectRate (const char* name)
{
    for (const auto& f : kFixtures)
        if (juce::String (f.name) == juce::String (name))
            return (std::int64_t) std::llround (f.seconds * (double) kProjectRate);
    return 1;
}

juce::String hashFor (const Hashes& hashes, const char* name)
{
    const auto it = hashes.find (juce::String (name));
    return it == hashes.end() ? juce::String() : it->second;
}

// The whole pattern: 48 drum records, 16 bass notes, 24 chord notes (88 total).
std::vector<undo::CommitTakeCommand::Entry> makeTakeEntries()
{
    std::vector<undo::CommitTakeCommand::Entry> entries;
    entries.reserve (88);

    for (int slot = 0; slot < gc::core::kMaxPatternLength; slot += 8)   // kick, pad 0
        addTakeEntry (entries, 0, slot, gc::core::kNoteUnset);
    for (int slot = 4; slot < gc::core::kMaxPatternLength; slot += 8)   // snare, pad 1
        addTakeEntry (entries, 1, slot, gc::core::kNoteUnset);
    for (int slot = 0; slot < gc::core::kMaxPatternLength; slot += 2)   // hat, pad 2
        addTakeEntry (entries, 2, slot, gc::core::kNoteUnset);

    int bassIndex = 0;                                                   // bass, pad 3
    for (int slot = 0; slot < gc::core::kMaxPatternLength; slot += 4, ++bassIndex)
        addTakeEntry (entries, 3, slot, 36 + (bassIndex % 12));

    const int chordSlots[] = { 0, 8, 16, 24, 32, 40, 48, 56 };           // chords, pad 4
    for (int c = 0; c < 8; ++c)
    {
        const int triad[3] = { (c % 2 == 0) ? 48 : 50, (c % 2 == 0) ? 52 : 53, (c % 2 == 0) ? 55 : 57 };
        for (int n = 0; n < 3; ++n)
            addTakeEntry (entries, 4, chordSlots[c], triad[n]);
    }
    return entries;
}
} // namespace

std::vector<std::unique_ptr<undo::UndoCommand>> makeSetupCommands (const Hashes& hashes)
{
    using namespace gc::core;
    std::vector<std::unique_ptr<undo::UndoCommand>> commands;

    commands.push_back (std::make_unique<undo::SetTempoCommand> (kDefaultTempoMilliBpm, 100000));
    commands.push_back (std::make_unique<undo::SetPatternLengthCommand> (kDefaultPatternLength,
                                                                         kMaxPatternLength));

    const auto names = trackNames();
    for (int i = 0; i < kTrackCount; ++i)
        commands.push_back (std::make_unique<undo::AddTrackCommand> (
            makeTrack (i + 1, names[(std::size_t) i])));

    for (const auto& f : kFixtures)
        commands.push_back (std::make_unique<undo::AddAssetCommand> (
            project::AssetRef { hashFor (hashes, f.name) }));

    commands.push_back (std::make_unique<undo::SetPadProgramCommand> (
        0, 0, undo::SetPadProgramCommand::Slot {},
        undo::SetPadProgramCommand::Slot { true, makeDrumProgram (0, hashFor (hashes, "kick"), 1) }));
    commands.push_back (std::make_unique<undo::SetPadProgramCommand> (
        0, 1, undo::SetPadProgramCommand::Slot {},
        undo::SetPadProgramCommand::Slot { true, makeDrumProgram (1, hashFor (hashes, "snare"), 1) }));
    commands.push_back (std::make_unique<undo::SetPadProgramCommand> (
        0, 2, undo::SetPadProgramCommand::Slot {},
        undo::SetPadProgramCommand::Slot { true, makeDrumProgram (2, hashFor (hashes, "hat"), 1) }));
    commands.push_back (std::make_unique<undo::SetPadProgramCommand> (
        0, 3, undo::SetPadProgramCommand::Slot {},
        undo::SetPadProgramCommand::Slot { true,
            makeMelodicProgram (3, hashFor (hashes, "bass"), 2, 36, 59) }));
    commands.push_back (std::make_unique<undo::SetPadProgramCommand> (
        0, 4, undo::SetPadProgramCommand::Slot {},
        undo::SetPadProgramCommand::Slot { true,
            makeMelodicProgram (4, hashFor (hashes, "chord"), 3, 48, 83) }));

    commands.push_back (std::make_unique<undo::CommitTakeCommand> (makeTakeEntries()));

    commands.push_back (std::make_unique<undo::AddRegionCommand> (
        makeRegion (4, "Region 1", hashFor (hashes, "chord"), 0, 50,
                    fixtureFramesAtProjectRate ("chord"), true, 0)));
    commands.push_back (std::make_unique<undo::AddRegionCommand> (
        makeRegion (5, "Region 2", hashFor (hashes, "bass"), 2, 48,
                    fixtureFramesAtProjectRate ("bass"), true, 0)));
    commands.push_back (std::make_unique<undo::AddRegionCommand> (
        makeRegion (6, "Region 3", hashFor (hashes, "tone"), 4, 46,
                    fixtureFramesAtProjectRate ("tone"), true, 0)));
    commands.push_back (std::make_unique<undo::AddRegionCommand> (
        makeRegion (7, "Region 4", hashFor (hashes, "chord"), 6, 44,
                    fixtureFramesAtProjectRate ("chord"), false, 0)));
    commands.push_back (std::make_unique<undo::AddRegionCommand> (
        makeRegion (8, "Region 5", hashFor (hashes, "bass"), 8, 42,
                    fixtureFramesAtProjectRate ("bass"), true, 4800)));

    commands.push_back (std::make_unique<undo::AddClipCommand> (1, "Clip 1"));   // id 1
    commands.push_back (std::make_unique<undo::AddClipCommand> (2, "Clip 2"));   // id 2

    commands.push_back (std::make_unique<undo::SetSpanCommand> (
        undo::SetSpanCommand::SpanSlot {},
        undo::SetSpanCommand::SpanSlot { true, project::ArrangementSpan { 1, 16, 32 } }));
    commands.push_back (std::make_unique<undo::SetSpanCommand> (
        undo::SetSpanCommand::SpanSlot {},
        undo::SetSpanCommand::SpanSlot { true, project::ArrangementSpan { 2, 32, 48 } }));

    return commands;
}

int setupCommandCount()
{
    Hashes empty;
    for (const auto& f : kFixtures)
        empty[juce::String (f.name)] = juce::String::repeatedString ("a", 64);
    return (int) makeSetupCommands (empty).size();
}

const std::array<Gesture, kGestureCount>& mixGestures()
{
    static const std::array<Gesture, kGestureCount> gestures = { {
        { "level/pan track 1", GestureKind::levelPan, 1, 0, 0, 0, 1000, 0, 700, -40, 0, 0, 0, 0, 0, 0 },
        { "send A track 2", GestureKind::send, 2, 1, 0, 0, 0, 0, 0, 0, 0, 90, 0, 0, 0, 0 },
        { "insert type track 3", GestureKind::insertType, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0,
          gc::core::kEffectNone, gc::core::kEffectReverb, 0, 0 },
        { "insert param track 3", GestureKind::insertParam, 3, 0, 0, 0, 0, 0, 0, 0, 50, 80,
          gc::core::kEffectReverb, gc::core::kEffectReverb, 0, 0 },
        { "master level", GestureKind::masterLevel, gc::core::kNoTrackId, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1000, 800 },
        { "master insert", GestureKind::insertType, gc::core::kNoTrackId, 0, 0, 0, 0, 0, 0, 0, 0, 0,
          gc::core::kEffectNone, gc::core::kEffectCompressor, 0, 0 },
        { "send B track 5", GestureKind::send, 5, 2, 0, 0, 0, 0, 0, 0, 0, 64, 0, 0, 0, 0 },
        { "level track 8", GestureKind::levelPan, 8, 0, 0, 0, 1000, 0, 600, 0, 0, 0, 0, 0, 0, 0 },
    } };
    return gestures;
}

std::unique_ptr<undo::UndoCommand> makeGestureCommand (const Gesture& g)
{
    switch (g.kind)
    {
        case GestureKind::levelPan:
            return std::make_unique<undo::SetTrackMixerCommand> (g.trackId, g.beforeLevel, g.beforePan,
                                                                g.afterLevel, g.afterPan);
        case GestureKind::send:
            return std::make_unique<undo::SetSendCommand> (g.trackId, g.bus, g.beforeParam, g.afterParam);
        case GestureKind::insertType:
            return std::make_unique<undo::SetInsertCommand> (g.trackId, g.slot, emptyInsert (g.slot),
                                                            makeInsert (g.slot, g.afterType));
        case GestureKind::insertParam:
            return std::make_unique<undo::SetInsertCommand> (
                g.trackId, g.slot, insertWithParam (g.slot, g.beforeType, g.param, g.beforeParam),
                insertWithParam (g.slot, g.afterType, g.param, g.afterParam));
        case GestureKind::masterLevel:
            return std::make_unique<undo::SetMasterMixerCommand> (g.masterBefore, g.masterAfter);
    }
    return nullptr;
}

//==============================================================================
namespace
{
const engine::MixerFeedRow* findRow (const engine::MixerFeed& feed, std::int64_t trackId)
{
    for (int i = 0; i < feed.trackCount; ++i)
        if (feed.tracks[(std::size_t) i].trackId == trackId)
            return &feed.tracks[(std::size_t) i];
    return nullptr;
}
} // namespace

bool feedMatchesGesture (const engine::MixerFeed& feed, const Gesture& g, bool after, juce::String& outReason)
{
    const bool takeAfter = after;
    if (g.kind == GestureKind::masterLevel)
    {
        const int expected = takeAfter ? g.masterAfter : g.masterBefore;
        if (feed.masterLevel != expected)
        {
            outReason = "master level expected " + juce::String (expected) + " got " + juce::String (feed.masterLevel);
            return false;
        }
        return true;
    }

    if (g.kind == GestureKind::insertType)
    {
        int actual = gc::core::kEffectNone;
        if (g.trackId == gc::core::kNoTrackId)
        {
            if (g.slot < 0 || g.slot >= gc::core::kMaxMasterInserts)
            {
                outReason = "master insert slot out of range";
                return false;
            }
            actual = feed.masterInserts[g.slot].type;
        }
        else
        {
            const auto* row = findRow (feed, g.trackId);
            if (row == nullptr) { outReason = "track row missing"; return false; }
            if (g.slot < 0 || g.slot >= gc::core::kMaxInsertsPerTrack)
            {
                outReason = "insert slot out of range";
                return false;
            }
            actual = row->inserts[g.slot].type;
        }
        const int expected = takeAfter ? g.afterType : g.beforeType;
        if (actual != expected)
        {
            outReason = "insert type expected " + juce::String (expected) + " got " + juce::String (actual);
            return false;
        }
        return true;
    }

    const auto* row = findRow (feed, g.trackId);
    if (row == nullptr)
    {
        outReason = "track row " + juce::String ((std::int64_t) g.trackId) + " missing from the mixer feed";
        return false;
    }

    switch (g.kind)
    {
        case GestureKind::levelPan:
        {
            const int lvl = takeAfter ? g.afterLevel : g.beforeLevel;
            const int pan = takeAfter ? g.afterPan : g.beforePan;
            if (row->level != lvl || row->pan != pan)
            {
                outReason = "level/pan expected " + juce::String (lvl) + "/" + juce::String (pan)
                                + " got " + juce::String (row->level) + "/" + juce::String (row->pan);
                return false;
            }
            return true;
        }
        case GestureKind::send:
        {
            if (g.bus < 1 || g.bus > gc::core::kMaxSendBuses)
            {
                outReason = "send bus out of range";
                return false;
            }
            const int expected = takeAfter ? g.afterParam : g.beforeParam;
            if (row->sends[g.bus - 1] != expected)
            {
                outReason = "send expected " + juce::String (expected) + " got "
                                + juce::String (row->sends[g.bus - 1]);
                return false;
            }
            return true;
        }
        case GestureKind::insertParam:
        {
            if (g.slot < 0 || g.slot >= gc::core::kMaxInsertsPerTrack || g.param < 0
                || g.param >= gc::core::kInsertParamCount)
            {
                outReason = "insert param out of range";
                return false;
            }
            const int expected = takeAfter ? g.afterParam : g.beforeParam;
            const int actual = row->inserts[g.slot].params[g.param];
            if (actual != expected)
            {
                outReason = "insert param expected " + juce::String (expected) + " got " + juce::String (actual);
                return false;
            }
            return true;
        }
        default:
            break;
    }
    outReason = "unknown gesture kind";
    return false;
}

bool sameMixerState (const engine::MixerFeed& a, const engine::MixerFeed& b, juce::String& outReason)
{
    if (a.trackCount != b.trackCount)
    {
        outReason = "track count " + juce::String (a.trackCount) + " vs " + juce::String (b.trackCount);
        return false;
    }
    for (int i = 0; i < a.trackCount; ++i)
        if (! (a.tracks[(std::size_t) i] == b.tracks[(std::size_t) i]))
        {
            outReason = "mixer row " + juce::String (i) + " differs";
            return false;
        }
    if (a.masterLevel != b.masterLevel)
    {
        outReason = "master level " + juce::String (a.masterLevel) + " vs " + juce::String (b.masterLevel);
        return false;
    }
    for (int i = 0; i < gc::core::kMaxMasterInserts; ++i)
        if (! (a.masterInserts[i] == b.masterInserts[i]))
        {
            outReason = "master insert " + juce::String (i) + " differs";
            return false;
        }
    return true;
}

bool sameArrangement (const engine::EngineTelemetryFrame& a, const engine::EngineTelemetryFrame& b,
                      juce::String& outReason)
{
    if (a.arrangeFeed.spanCount != b.arrangeFeed.spanCount)
    {
        outReason = "span count differs";
        return false;
    }
    for (int i = 0; i < a.arrangeFeed.spanCount; ++i)
        if (! (a.arrangeFeed.spans[(std::size_t) i] == b.arrangeFeed.spans[(std::size_t) i]))
        {
            outReason = "span " + juce::String (i) + " differs";
            return false;
        }
    if (a.arrangeFeed.regionCount != b.arrangeFeed.regionCount)
    {
        outReason = "region count differs";
        return false;
    }
    for (int i = 0; i < a.arrangeFeed.regionCount; ++i)
        if (! (a.arrangeFeed.regions[(std::size_t) i] == b.arrangeFeed.regions[(std::size_t) i]))
        {
            outReason = "region " + juce::String (i) + " differs";
            return false;
        }

    if (a.sessionFeed.trackCount != b.sessionFeed.trackCount)
    {
        outReason = "session track count differs";
        return false;
    }
    for (int t = 0; t < a.sessionFeed.trackCount; ++t)
    {
        const auto& ra = a.sessionFeed.tracks[(std::size_t) t];
        const auto& rb = b.sessionFeed.tracks[(std::size_t) t];
        if (ra.trackId != rb.trackId) { outReason = "session track id differs"; return false; }
        for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
        {
            const auto& sa = ra.slots[s];
            const auto& sb = rb.slots[s];
            if (sa.clipId != sb.clipId || sa.lengthBars != sb.lengthBars || sa.follow != sb.follow
                || std::strncmp (sa.name, sb.name, sizeof (sa.name)) != 0)
            {
                outReason = "session clip slot " + juce::String (t) + "/" + juce::String (s) + " differs";
                return false;
            }
        }
    }

    const auto& pa = a.patternFeed;
    const auto& pb = b.patternFeed;
    if (pa.length != pb.length || pa.swing != pb.swing || pa.countInBars != pb.countInBars
        || pa.quantiseStrength != pb.quantiseStrength || pa.captureVelocity != pb.captureVelocity
        || pa.stepCount != pb.stepCount)
    {
        outReason = "pattern header differs";
        return false;
    }
    for (int i = 0; i < pa.stepCount; ++i)
        if (! (pa.steps[(std::size_t) i] == pb.steps[(std::size_t) i]))
        {
            outReason = "pattern step " + juce::String (i) + " differs";
            return false;
        }
    if (a.tempoMilliBpm != b.tempoMilliBpm)
    {
        outReason = "tempo differs";
        return false;
    }
    return true;
}

bool buildExpectedDoc (const Hashes& hashes, project::ProjectDoc& out, juce::String& outReason)
{
    project::ProjectDoc doc;
    undo::UndoStack stack (doc);

    for (auto& command : makeSetupCommands (hashes))
        if (auto status = stack.push (std::move (command)); ! status.ok)
        {
            outReason = "setup command refused: " + status.reason;
            return false;
        }

    for (const auto& gesture : mixGestures())
    {
        auto command = makeGestureCommand (gesture);
        if (command == nullptr)
        {
            outReason = "null gesture command";
            return false;
        }
        if (auto status = stack.push (std::move (command)); ! status.ok)
        {
            outReason = juce::String ("gesture '") + gesture.label + "' refused: " + status.reason;
            return false;
        }
    }

    out = doc;
    return true;
}

//==============================================================================
bool ClockMonitor::observe (std::int64_t nowMs, std::int64_t playheadSamples, bool playing, int rateHz)
{
    if (failed_)
        return false;

    if (! baseline_)
    {
        if (! playing)
            return true;   // wait for playback to begin
        baseline_ = true;
        baseMs_ = nowMs;
        basePos_ = playheadSamples;
        return true;
    }

    if (! playing)
    {
        failed_ = true;
        violation_ = { "unexpectedStop", nowMs, basePos_, playheadSamples };
        return false;
    }

    const double expected = (double) basePos_
                            + (double) (nowMs - baseMs_) * (double) rateHz / 1000.0;
    const double advance = (double) (playheadSamples - basePos_);
    const double tolerance = 250.0 * (double) rateHz / 1000.0 + 0.01 * std::abs (advance);

    if ((double) playheadSamples < expected - tolerance)
    {
        failed_ = true;
        violation_ = { "stall", nowMs, (std::int64_t) expected, playheadSamples };
        return false;
    }
    if ((double) playheadSamples > expected + tolerance)
    {
        failed_ = true;
        violation_ = { "jump", nowMs, (std::int64_t) expected, playheadSamples };
        return false;
    }
    return true;
}
} // namespace gc::acceptance
