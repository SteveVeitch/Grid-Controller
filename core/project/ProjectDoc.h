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
//   { "format_version": 2, "sample_rate": 48000, "tempo": 120000,
//     "tracks": [ { "id": 1, "name": "...", "level": 100, "pan": 0,
//                   "sends": [], "inserts": [] } ],
//     "assets": [ { "hash": "<hex>" } ],
//     "pads":   [ { "bank": 0, "pad": 3, "hash": "<hex>" } ],
//     "patterns": {}, "clips": {}, "arrangement": {} }
//
// Conventions (spine consistency table): persisted musical time is integer
// samples at project rate (int64) — no such field is persisted yet, the
// arrangement content is a later story; velocities are integer 1–127 (they
// live inside pattern content, also later stories). No absolute paths and no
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
inline constexpr int kCurrentFormatVersion = 2;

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

// Story 6 (AD-24): a pad's assigned sample is PROJECT state — persisted,
// command-mutated (SetPadAssignmentCommand), undoable. The doc carries the
// assignments SPARSELY: only assigned pads appear, keyed by (bank, pad), so a
// fresh doc has none and a v1 file reads as all-unassigned. padId (the engine
// masks' index) is bank * kPadsPerBank + pad.
struct PadAssignment
{
    int bank = 0;               // 0..kPadBanks-1
    int pad = 0;                // 0..kPadsPerBank-1
    juce::String hashHex;       // lowercase hex content hash — never a path (AD-9)

    bool operator== (const PadAssignment&) const = default;
};

struct ProjectDoc
{
    int formatVersion = kCurrentFormatVersion;  // provenance: the loaded file's version (equality ignores it)
    int sampleRate = 48000;           // Hz
    int tempoMilliBpm = 120000;       // thousandths of a BPM; 120000 = 120.000 BPM
    std::vector<Track> tracks;
    std::vector<AssetRef> assets;
    std::vector<PadAssignment> pads;  // sparse: at most one entry per (bank, pad)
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

// Pad codec, shared with the undo commands (their inverse diffs carry pad
// entries). Ranges come from the same core constants the loader, the commands
// and the UI all read (AD-8: a bad bank/pad is refused with the same constants
// everywhere). The hash discipline is the ONE content-hash validator
// (isContentHash64) — the input is canonicalised lowercase first, then
// validated (triage #1: no hand-rolled second validator).
[[nodiscard]] inline juce::var padToVar (const PadAssignment& pad)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("bank", pad.bank);
    object->setProperty ("pad", pad.pad);
    object->setProperty ("hash", pad.hashHex);
    return juce::var (object);
}

[[nodiscard]] inline bool padFromVar (const juce::var& v, PadAssignment& outPad, juce::String& outReason)
{
    auto* object = v.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "pad record is not a JSON object";
        return false;
    }

    if (! detail::requireInt (object, "bank", outPad.bank, outReason)
        || ! detail::requireInt (object, "pad", outPad.pad, outReason))
    {
        outReason = "bad pad entry (" + outReason + ")";
        return false;
    }
    if (outPad.bank < 0 || outPad.bank >= gc::core::kPadBanks || outPad.pad < 0 || outPad.pad >= gc::core::kPadsPerBank)
    {
        outReason = juce::String ("pad entry bank/pad outside 0..") + juce::String (gc::core::kPadBanks - 1)
                        + "/0.." + juce::String (gc::core::kPadsPerBank - 1);
        return false;
    }

    // Canonicalise FIRST, then the one validator (triage #1): the loader and
    // the command share exactly this rule.
    outPad.hashHex = object->getProperty ("hash").toString().toLowerCase();
    if (! detail::isContentHash64 (outPad.hashHex))
    {
        outReason = "pad entry has an empty, short or non-hex hash (assets are 64-digit lowercase hex content hashes, never paths)";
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

    // The pad assignments, sparse: only assigned pads are written. (AD-24: the
    // assigned flag's one home is the project doc.)
    juce::Array<juce::var> pads;
    for (const auto& pad : doc.pads)
        pads.add (padToVar (pad));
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

    // The pad assignments: a v1 file (and any file without the key) reads as
    // all pads unassigned — absent entries are unassigned, never an error. A
    // duplicate (bank, pad) is malformed and refused visibly (the doc invariant
    // is at most one assignment per pad; the commands maintain it). The
    // assignment⇔asset invariant (loopback-1 design): an entry whose hash has
    // no matching asset is refused, naming the hash — the engine's pool keep-set
    // is the doc's asset list, so an asset-less pad reference would be reclaimed
    // on every doc revision and re-hydrate on its first hit.
    outDoc.pads.clear();
    const auto padsVar = object->getProperty ("pads");
    if (! padsVar.isVoid())
    {
        if (! padsVar.isArray())
        {
            outReason = "'pads' is not an array";
            return false;
        }
        for (const auto& padVar : *padsVar.getArray())
        {
            PadAssignment pad;
            if (! padFromVar (padVar, pad, outReason))
            {
                outReason = "bad pad entry: " + outReason;
                return false;
            }
            for (const auto& existing : outDoc.pads)
                if (existing.bank == pad.bank && existing.pad == pad.pad)
                {
                    outReason = juce::String ("duplicate pad assignment for bank ") + juce::String (pad.bank)
                                    + " pad " + juce::String (pad.pad);
                    return false;
                }
            bool assetFound = false;
            for (const auto& asset : outDoc.assets)
                if (asset.hashHex == pad.hashHex)
                {
                    assetFound = true;
                    break;
                }
            if (! assetFound)
            {
                outReason = juce::String ("pad entry names hash '") + pad.hashHex
                                + "' which is not a project asset (the assignment-asset invariant: assign it first or drop the pad entry)";
                return false;
            }
            outDoc.pads.push_back (std::move (pad));
        }
    }

    outDoc.patterns    = object->getProperty (kPatternsKey);
    outDoc.clips       = object->getProperty (kClipsKey);
    outDoc.arrangement = object->getProperty (kArrangementKey);

    outReason = {};
    return true;
}
} // namespace gc::core::project
