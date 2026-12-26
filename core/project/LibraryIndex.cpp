#include "project/LibraryIndex.h"

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "project/AtomicFile.h"
#include "project/ProjectDoc.h" // detail::isHexString / varToInt — the doc codec's validation helpers

namespace gc::core::project
{
namespace
{
// Keeps the first spelling of every tag, deduplicated case-insensitively,
// dropping empties — the canonical stored form of a user's tag set.
juce::StringArray canonicalTags (const juce::StringArray& tags)
{
    juce::StringArray canonical;
    for (const auto& rawTag : tags)
    {
        const juce::String tag = rawTag.trim();
        if (tag.isEmpty())
            continue;
        bool duplicate = false;
        for (const auto& kept : canonical)
            if (kept.equalsIgnoreCase (tag))
            {
                duplicate = true;
                break;
            }
        if (! duplicate)
            canonical.add (tag);
    }
    return canonical;
}

// Parses the optional per-entry tag array; an absent/empty array (the v1
// migration shape) yields no tags.
juce::StringArray tagsFromVar (const juce::var& tagsVar)
{
    juce::StringArray tags;
    if (tagsVar.isArray())
        for (const auto& tagVar : *tagsVar.getArray())
            tags.add (tagVar.toString());
    return tags;
}

LibraryIndex::FormatMeta metaFromVar (const juce::var& metaVar, bool& outHasMeta)
{
    outHasMeta = false;
    LibraryIndex::FormatMeta meta;
    auto* metaObject = metaVar.getDynamicObject();
    if (metaObject == nullptr)
        return meta; // defaulted (v1 migration, or a defensively tolerated gap)

    LibraryIndex::FormatMeta parsed;
    const bool anyField = metaObject->hasProperty ("format") || metaObject->hasProperty ("sample_rate")
                       || metaObject->hasProperty ("channels") || metaObject->hasProperty ("bits")
                       || metaObject->hasProperty ("length_samples");
    if (! anyField)
        return meta;

    parsed.format = metaObject->getProperty ("format").toString();
    std::int64_t length = 0;
    int rate = 0, channels = 0, bits = 0;
    if (detail::varToInt (metaObject->getProperty ("sample_rate"), rate)
        && detail::varToInt (metaObject->getProperty ("channels"), channels)
        && detail::varToInt (metaObject->getProperty ("bits"), bits)
        && detail::varToInt (metaObject->getProperty ("length_samples"), length))
    {
        parsed.sampleRate = rate;
        parsed.channels = channels;
        parsed.bits = bits;
        parsed.lengthSamples = length;
    }
    else
    {
        // A malformed meta object must never fail the whole index load (the
        // entry and its tags are the data; the metadata is descriptive) — but
        // it must not arrive as bogus numbers either.
        return LibraryIndex::FormatMeta {};
    }

    outHasMeta = true;
    return parsed;
}

juce::var metaToVar (const LibraryIndex::FormatMeta& meta)
{
    auto* metaObject = new juce::DynamicObject();
    metaObject->setProperty ("format", meta.format);
    metaObject->setProperty ("sample_rate", meta.sampleRate);
    metaObject->setProperty ("channels", meta.channels);
    metaObject->setProperty ("bits", meta.bits);
    metaObject->setProperty ("length_samples", (std::int64_t) meta.lengthSamples);
    return juce::var (metaObject);
}
} // namespace

io::PortStatus LibraryIndex::registerHash (const juce::String& hashHex, const juce::String& name)
{
    const juce::String canonical = canonicalHash (hashHex);
    if (! detail::isHexString (canonical))
        return io::PortStatus::failure ("library index: refused non-hex or empty hash (assets are hex content hashes)");

    const auto it = entries_.find (canonical);
    if (it != entries_.end())
        it->second.name = name; // rename only: tags and metadata are preserved
    else
        entries_[canonical] = Entry { canonical, name, {}, {}, false };
    return io::PortStatus::success();
}

io::PortStatus LibraryIndex::registerImported (const juce::String& hashHex, const juce::String& name,
                                               const FormatMeta& meta, const juce::String& origin)
{
    const juce::String canonical = canonicalHash (hashHex);
    if (! detail::isHexString (canonical))
        return io::PortStatus::failure ("library index: refused non-hex or empty hash (assets are hex content hashes)");

    // The origin marking must be one of the two named markings (AD-26) — a
    // typo'd origin is refused naming the field, never stored.
    if (origin != juce::String (kOriginImport) && origin != juce::String (kOriginCapture))
        return io::PortStatus::failure ("library index: refused origin '" + origin
                                            + "' (the marking is '" + juce::String (kOriginImport)
                                            + "' or '" + juce::String (kOriginCapture) + "')");

    const auto it = entries_.find (canonical);
    if (it != entries_.end())
    {
        it->second.name = name; // tags preserved (the user's data)
        it->second.meta = meta;
        it->second.hasMeta = true;
        // The origin is the entry's birth record: set at first registration,
        // never rewritten (an identical hash re-registered through another
        // route keeps its original marking).
    }
    else
    {
        Entry entry;
        entry.hashHex = canonical;
        entry.name = name;
        entry.meta = meta;
        entry.hasMeta = true;
        entry.origin = origin;
        entries_[canonical] = std::move (entry);
    }
    return io::PortStatus::success();
}

bool LibraryIndex::lookup (const juce::String& hashHex) const
{
    return entries_.find (canonicalHash (hashHex)) != entries_.end();
}

juce::String LibraryIndex::nameFor (const juce::String& hashHex) const
{
    const auto it = entries_.find (canonicalHash (hashHex));
    return it != entries_.end() ? it->second.name : juce::String();
}

juce::String LibraryIndex::originFor (const juce::String& hashHex) const
{
    const auto it = entries_.find (canonicalHash (hashHex));
    // An absent entry reads as the migration default ("import"): the shells
    // only render indexed entries, so this is a defensive default, never a
    // silent rewrite.
    return it != entries_.end() ? it->second.origin : juce::String (kOriginImport);
}

const LibraryIndex::Entry* LibraryIndex::find (const juce::String& hashHexIn) const
{
    const auto it = entries_.find (canonicalHash (hashHexIn));
    return it != entries_.end() ? &it->second : nullptr;
}

io::PortStatus LibraryIndex::setTags (const juce::String& hashHex, const juce::StringArray& tags)
{
    const auto it = entries_.find (canonicalHash (hashHex));
    if (it == entries_.end())
        return io::PortStatus::failure ("library index: cannot tag '" + hashHex + "': no entry with that hash");
    it->second.tags = canonicalTags (tags);
    return io::PortStatus::success();
}

io::PortStatus LibraryIndex::removeTag (const juce::String& hashHex, const juce::String& tag)
{
    const auto it = entries_.find (canonicalHash (hashHex));
    if (it == entries_.end())
        return io::PortStatus::failure ("library index: cannot untag '" + hashHex + "': no entry with that hash");

    juce::StringArray kept;
    for (const auto& candidate : it->second.tags)
        if (! candidate.equalsIgnoreCase (tag.trim()))
            kept.add (candidate);
    it->second.tags = std::move (kept);
    return io::PortStatus::success();
}

std::vector<LibraryIndex::Entry> LibraryIndex::search (const juce::String& nameQuery, const juce::String& tag) const
{
    const juce::String query = nameQuery.trim();
    const juce::String wantedTag = canonicalTag (tag);

    std::vector<Entry> matches;
    for (const auto& [hash, entry] : entries_)
    {
        juce::ignoreUnused (hash);
        if (query.isNotEmpty() && ! entry.name.containsIgnoreCase (query))
            continue;
        if (wantedTag.isNotEmpty())
        {
            bool hasTag = false;
            for (const auto& candidate : entry.tags)
                if (candidate.equalsIgnoreCase (wantedTag))
                {
                    hasTag = true;
                    break;
                }
            if (! hasTag)
                continue;
        }
        matches.push_back (entry);
    }
    return matches;
}

std::vector<LibraryIndex::Entry> LibraryIndex::entries() const
{
    std::vector<Entry> all;
    all.reserve (entries_.size());
    for (const auto& [hash, entry] : entries_)
    {
        juce::ignoreUnused (hash);
        all.push_back (entry);
    }
    return all;
}

io::PortStatus LibraryIndex::save (io::IFileAccessPort& fs, const juce::String& logicalPath) const
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("format_version", kIndexFormatVersion);

    juce::Array<juce::var> entries;
    for (const auto& [hash, entry] : entries_)
    {
        juce::ignoreUnused (hash);
        auto* entryObject = new juce::DynamicObject();
        entryObject->setProperty ("hash", entry.hashHex);
        entryObject->setProperty ("name", entry.name);

        juce::Array<juce::var> tags;
        for (const auto& tag : entry.tags)
            tags.add (tag);
        entryObject->setProperty ("tags", tags);

        // A v1-migrated entry carries no metadata: the key is omitted, so the
        // migration marker (hasMeta=false) survives a save/load round trip
        // (metaFromVar reads an absent meta as defaulted).
        if (entry.hasMeta)
            entryObject->setProperty ("meta", metaToVar (entry.meta));

        // v3 (story 11): the recorded-origin marking — every entry carries it.
        entryObject->setProperty ("origin", entry.origin);
        entries.add (juce::var (entryObject));
    }
    object->setProperty ("entries", entries);

    const juce::String jsonText = juce::JSON::toString (juce::var (object), true);
    auto status = writeAtomically (fs, logicalPath, jsonText);
    if (! status.ok)
        status.reason = "library index save to '" + logicalPath + "': " + status.reason;
    return status;
}

io::PortStatus LibraryIndex::load (io::IFileAccessPort& fs, const juce::String& logicalPath)
{
    bool exists = false;
    if (auto s = fs.exists (logicalPath, exists); ! s.ok)
        return io::PortStatus::failure ("library index load from '" + logicalPath + "': " + s.reason);
    if (! exists)
        return io::PortStatus::failure ("library index load: '" + logicalPath + "' does not exist");

    juce::String jsonText;
    if (auto s = readAllUtf8 (fs, logicalPath, jsonText); ! s.ok)
        return io::PortStatus::failure ("library index load from '" + logicalPath + "': " + s.reason);
    const juce::var root = juce::JSON::parse (jsonText);
    auto* object = root.getDynamicObject();
    if (object == nullptr)
        return io::PortStatus::failure ("library index load from '" + logicalPath + "': the file is not a JSON object");

    int version = 0;
    if (! detail::varToInt (object->getProperty ("format_version"), version))
        return io::PortStatus::failure ("library index load from '" + logicalPath + "': the file has no integer format_version");
    if (version > kIndexFormatVersion || version < 1)
        return io::PortStatus::failure ("library index load from '" + logicalPath + "': unsupported format_version (found "
                                            + juce::String (version) + ", supported " + juce::String (kIndexFormatVersion) + ")");

    const auto entriesVar = object->getProperty ("entries");
    if (! entriesVar.isArray())
        return io::PortStatus::failure ("library index load from '" + logicalPath + "': 'entries' is not an array");

    std::map<juce::String, Entry> loaded;
    // The v1→v2→v3 migration rule (AD-26): a pre-v3 file's entries default to
    // the "import" origin (the recorded-source marking did not exist yet); a
    // v3 file's entries parse their origin strictly.
    const bool migrateOriginToV3 = version < 3;
    for (const auto& entryVar : *entriesVar.getArray())
    {
        auto* entryObject = entryVar.getDynamicObject();
        Entry entry;
        entry.hashHex = entryObject != nullptr ? entryObject->getProperty ("hash").toString() : juce::String();
        entry.name = entryObject != nullptr ? entryObject->getProperty ("name").toString() : juce::String();
        if (! detail::isHexString (entry.hashHex))
            return io::PortStatus::failure ("library index load from '" + logicalPath + "': an entry has an empty or non-hex hash");

        // v1 entries carry no tags/meta: the migration keeps the entry, with
        // empty tags and defaulted metadata. v2+ entries parse both arrays.
        entry.tags = canonicalTags (tagsFromVar (entryObject != nullptr ? entryObject->getProperty ("tags") : juce::var()));
        entry.meta = metaFromVar (entryObject != nullptr ? entryObject->getProperty ("meta") : juce::var(), entry.hasMeta);

        if (migrateOriginToV3)
        {
            entry.origin = juce::String (kOriginImport);
        }
        else
        {
            entry.origin = entryObject != nullptr ? entryObject->getProperty ("origin").toString() : juce::String();
            if (entry.origin != juce::String (kOriginImport) && entry.origin != juce::String (kOriginCapture))
                return io::PortStatus::failure ("library index load from '" + logicalPath
                                                    + "': an entry's origin field is missing or not one of '"
                                                    + juce::String (kOriginImport) + "'/'"
                                                    + juce::String (kOriginCapture) + "' (found '"
                                                    + entry.origin + "')");
        }

        loaded[entry.hashHex] = std::move (entry);
    }

    entries_ = std::move (loaded);
    return io::PortStatus::success();
}
} // namespace gc::core::project
