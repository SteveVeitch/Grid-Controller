#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <limits>
#include <vector>

#include "Constants.h"

namespace gc::core::project
{
// Story 3: the versioned project document (AD-9). Field names are code-owned
// (spine Deferred); the shape is the one fixed by the story's design sketch:
//
//   { "format_version": 4, "sample_rate": 48000, "tempo": 120000,
//     "capture_velocity": 90,
//     "tracks": [ { "id": 1, "name": "...", "level": 100, "pan": 0,
//                   "sends": [], "inserts": [] } ],
//     "assets": [ { "hash": "<hex>" } ],
//     "pads":   [ { "bank": 0, "pad": 3, "output": -1,
//                   "layers": [ { "hash": "<hex>", "level": 1000, ... } ] } ],
//     "patterns": {}, "clips": {}, "arrangement": {} }
//
// Conventions (spine consistency table): persisted musical time is integer
// samples at project rate (int64) — no such field is persisted yet, the
// arrangement content is a later story; velocities are integer 1–127 — the
// capture tier lives at the doc's top level (story 8), the lane values live
// inside pattern/note content (later stories). No absolute paths and no
// platform-proprietary fields anywhere: audio assets are hex content hashes
// only, resolved through the app-scoped library index (AD-26).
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
inline constexpr int kCurrentFormatVersion = 4;

// Later stories own pad/sequencer/clip/arrangement content; the container
// defines only where it lives. These placeholders hold that boundary.
inline constexpr const char* kPatternsKey    = "patterns";
inline constexpr const char* kClipsKey       = "clips";
inline constexpr const char* kArrangementKey = "arrangement";

struct Send
{
    int bus = 1;      // 1..kMaxSendBuses
    int amount = 0;   // integer 0..127

    bool operator== (const Send&) const = default;
};

struct InsertSlot
{
    int slot = 0;               // 0..kMaxInsertsPerTrack-1
    juce::String typeName;      // placeholder: built-in type names arrive with the engine stories

    bool operator== (const InsertSlot&) const = default;
};

struct Track
{
    std::int64_t id = 0;        // caller-assigned in story 3 (the core's once-only allocator arrives with the track-owning story); never recycled
    juce::String name;
    int level = 100;            // integer percentage, 100 = unity gain
    int pan = 0;                // integer -100..100, 0 = centre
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

struct PadProgram
{
    int bank = 0;                    // 0..kPadBanks-1
    int pad = 0;                     // 0..kPadsPerBank-1
    std::int64_t outputTrackId = gc::core::kNoTrackId;   // v3: master only (kNoTrackId)
    std::vector<PadLayer> layers;    // 1..kMaxLayersPerPad — no empty program ever persists

    bool operator== (const PadProgram&) const = default;
};

struct ProjectDoc
{
    int formatVersion = kCurrentFormatVersion;  // provenance: the loaded file's version (equality ignores it)
    int sampleRate = 48000;           // Hz
    int tempoMilliBpm = 120000;       // thousandths of a BPM; 120000 = 120.000 BPM
    int captureVelocity = gc::core::kDefaultCaptureVelocity;   // story 8: the capture tier, one of the locked {50, 90, 120} (Medium the default)
    std::vector<Track> tracks;
    std::vector<AssetRef> assets;
    std::vector<PadProgram> pads;     // sparse: at most one program per (bank, pad)
    // Placeholder sections (later stories own their content); they default to
    // empty objects so saved containers carry the sketch's {} shape, not null.
    juce::var patterns { new juce::DynamicObject() };
    juce::var clips { new juce::DynamicObject() };
    juce::var arrangement { new juce::DynamicObject() };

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
            && tracks == other.tracks
            && assets == other.assets
            && pads == other.pads
            && juce::JSON::toString (patterns, true) == juce::JSON::toString (other.patterns, true)
            && juce::JSON::toString (clips, true) == juce::JSON::toString (other.clips, true)
            && juce::JSON::toString (arrangement, true) == juce::JSON::toString (other.arrangement, true);
    }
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
    out = v.isInt() ? (std::int64_t) (int) v : (std::int64_t) (juce::int64) v;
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

// Track codec, shared with the undo commands (their inverse diffs carry tracks).
[[nodiscard]] inline juce::var trackToVar (const Track& track)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("id", (juce::int64) track.id);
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

    juce::Array<juce::var> inserts;
    for (const auto& insert : track.inserts)
    {
        auto* insertObject = new juce::DynamicObject();
        insertObject->setProperty ("slot", insert.slot);
        insertObject->setProperty ("type", insert.typeName);
        inserts.add (juce::var (insertObject));
    }
    object->setProperty ("inserts", inserts);

    return juce::var (object);
}

[[nodiscard]] inline bool trackFromVar (const juce::var& v, Track& outTrack, juce::String& outReason)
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
    const auto insertsVar = object->getProperty ("inserts");
    if (! insertsVar.isArray())
    {
        outReason = juce::String ("track '") + outTrack.name + "': 'inserts' is not an array";
        return false;
    }
    for (const auto& insertVar : *insertsVar.getArray())
    {
        auto* insertObject = insertVar.getDynamicObject();
        InsertSlot insert;
        if (! detail::requireInt (insertObject, "slot", insert.slot, outReason))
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
        insert.typeName = insertObject != nullptr ? insertObject->getProperty ("type").toString() : juce::String();
        outTrack.inserts.push_back (insert);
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
//==============================================================================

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
// band pair's low<=high invariant, the layer count and the master-only output
// field. The loader, SetPadProgramCommand and the engine's preview path all
// call THIS (no hand-written second or third copy anywhere). `outReason` names
// the first refusal, with the persisted ranges spelled out.
[[nodiscard]] inline bool isValidPadProgram (const PadProgram& program, juce::String& outReason)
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
        outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                        + " requests a track output; story 13 owns pad-to-track routing — v3 carries master only";
        return false;
    }
    if (program.layers.empty() || program.layers.size() > (std::size_t) gc::core::kMaxLayersPerPad)
    {
        outReason = juce::String ("pad program ") + juce::String (program.bank) + "/" + juce::String (program.pad)
                        + " carries " + juce::String ((int) program.layers.size()) + " layers, outside 1.."
                        + juce::String (gc::core::kMaxLayersPerPad) + " (no empty program ever persists)";
        return false;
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
    return true;
}

[[nodiscard]] inline juce::var programToVar (const PadProgram& program)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("bank", program.bank);
    object->setProperty ("pad", program.pad);
    object->setProperty ("output", (juce::int64) program.outputTrackId);
    juce::Array<juce::var> layers;
    for (const auto& layer : program.layers)
        layers.add (layerToVar (layer));
    object->setProperty ("layers", layers);
    return juce::var (object);
}

[[nodiscard]] inline bool programFromVar (const juce::var& v, PadProgram& outProgram, juce::String& outReason)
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
    // The one whole-record rule (ranges, band pair, layer count, master-only
    // output) — the same validator the commands and the preview path call.
    if (! isValidPadProgram (outProgram, outReason))
        return false;
    return true;
}

// The single-field range rule the engine's PREVIEW path reads (AD-10 previews
// carry one persisted integer while it travels): one per-field authority,
// shared with the record validator above — a future layer field added to the
// preview path but not this rule would be the drift the review loop flagged.
// The band pair's low<=high invariant is deliberately NOT here: it is enforced
// at the COMMIT (isValidPadProgram), while an inverted intermediate previews
// nothing (the editor skips it) and never persists.
[[nodiscard]] inline bool isLayerFieldInRange (int fieldIndex, int value)
{
    // Field indices are the ProgramEditor's preview/commit parameter ids:
    // 0 level, 1 pan, 2 tune, 3 filter type, 4 cutoff step, 5 resonance,
    // 6 attack, 7 decay, 8 sustain, 9 release, 10 choke, 11 mute,
    // 12 bandLow, 13 bandHigh.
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
        default: return false;   // an unknown field never passes
    }
}

// The documented v1/v2 migration default (story 7): a single-hash pad entry
// becomes a one-layer program at band 1–127, level 1000, pan 0, tune 0, filter
// off, attack 0 / decay 0 / sustain 100 / release 10 ms. The command factory's
// legacy-record translation shares this exact default program.
[[nodiscard]] inline PadProgram migrateLegacyPadProgram (int bank, int pad, const juce::String& hashHex)
{
    PadProgram program;
    program.bank = bank;
    program.pad = pad;
    program.outputTrackId = gc::core::kNoTrackId;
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

    juce::Array<juce::var> tracks;
    for (const auto& track : doc.tracks)
        tracks.add (trackToVar (track));
    object->setProperty ("tracks", tracks);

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

    object->setProperty (kPatternsKey, doc.patterns);
    object->setProperty (kClipsKey, doc.clips);
    object->setProperty (kArrangementKey, doc.arrangement);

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
        if (! trackFromVar (trackVar, track, outReason))
        {
            outReason = "bad track entry: " + outReason;
            return false;
        }
        for (const auto& existing : outDoc.tracks)
            if (existing.id == track.id)
            {
                outReason = juce::String ("duplicate track id ") + juce::String ((juce::int64) track.id);
                return false;
            }
        outDoc.tracks.push_back (std::move (track));
    }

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
                if (! programFromVar (padVar, program, outReason))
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
            // The assignment⇔asset invariant, extended to layers: every layer
            // hash must be a doc asset (the loader never hands out an
            // invariant-violating doc).
            for (const auto& layer : program.layers)
            {
                bool assetFound = false;
                for (const auto& asset : outDoc.assets)
                    if (asset.hashHex == layer.hashHex)
                    {
                        assetFound = true;
                        break;
                    }
                if (! assetFound)
                {
                    outReason = juce::String ("pad entry names hash '") + layer.hashHex
                                    + "' which is not a project asset (the assignment-asset invariant: assign it first or drop the pad entry)";
                    return false;
                }
            }
            outDoc.pads.push_back (std::move (program));
        }
    }

    outDoc.patterns    = object->getProperty (kPatternsKey);
    outDoc.clips       = object->getProperty (kClipsKey);
    outDoc.arrangement = object->getProperty (kArrangementKey);

    outReason = {};
    return true;
}
} // namespace gc::core::project
