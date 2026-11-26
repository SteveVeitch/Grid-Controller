#include "project/LibraryIndex.h"

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "project/AtomicFile.h"
#include "project/ProjectDoc.h" // detail::isHexString / varToInt — the doc codec's validation helpers

namespace gc::core::project
{
io::PortStatus LibraryIndex::registerHash (const juce::String& hashHex, const juce::String& name)
{
    const juce::String canonical = canonicalHash (hashHex);
    if (! detail::isHexString (canonical))
        return io::PortStatus::failure ("library index: refused non-hex or empty hash (assets are hex content hashes)");
    entries_[canonical] = Entry { canonical, name };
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
    if (version != kIndexFormatVersion)
        return io::PortStatus::failure ("library index load from '" + logicalPath + "': unsupported format_version (found "
                                            + juce::String (version) + ", supported " + juce::String (kIndexFormatVersion) + ")");

    const auto entriesVar = object->getProperty ("entries");
    if (! entriesVar.isArray())
        return io::PortStatus::failure ("library index load from '" + logicalPath + "': 'entries' is not an array");

    std::map<juce::String, Entry> loaded;
    for (const auto& entryVar : *entriesVar.getArray())
    {
        auto* entryObject = entryVar.getDynamicObject();
        Entry entry;
        entry.hashHex = entryObject != nullptr ? entryObject->getProperty ("hash").toString() : juce::String();
        entry.name = entryObject != nullptr ? entryObject->getProperty ("name").toString() : juce::String();
        if (! detail::isHexString (entry.hashHex))
            return io::PortStatus::failure ("library index load from '" + logicalPath + "': an entry has an empty or non-hex hash");
        loaded[entry.hashHex] = std::move (entry);
    }

    entries_ = std::move (loaded);
    return io::PortStatus::success();
}
} // namespace gc::core::project
