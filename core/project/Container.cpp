#include "project/Container.h"

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "project/AtomicFile.h"
#include "project/LibraryIndex.h"
#include "undo/UndoStack.h"
#include "base/String.h"
#include "ToolkitTextBridge.h"

namespace gc::core::project
{
gc::String Container::serialise (const ProjectDoc& doc, const undo::UndoStack* undoHistory)
{
    juce::var root = docToVar (doc);
    if (undoHistory != nullptr)
    {
        auto* object = root.getDynamicObject();
        if (object != nullptr)
            object->setProperty ("undo", undoHistory->historyToVar());
    }

    // UTF-8 JSON, single line: the one serializer output (AD-9).
    return fromToolkitText (juce::JSON::toString (root, true));
}

io::PortStatus Container::save (io::IFileAccessPort& fs,
                                const gc::String& logicalPath,
                                const ProjectDoc& doc,
                                const undo::UndoStack* undoHistory)
{
    auto status = writeAtomically (fs, logicalPath, serialise (doc, undoHistory));
    if (! status.ok)
        status.reason = "container save to '" + logicalPath + "': " + status.reason;
    return status;
}

io::PortStatus Container::load (io::IFileAccessPort& fs,
                                const gc::String& logicalPath,
                                ProjectDoc& outDoc,
                                juce::var* outUndoHistory,
                                gc::String& outReason)
{
    bool exists = false;
    if (auto s = fs.exists (logicalPath, exists); ! s.ok)
    {
        outReason = "container load from '" + logicalPath + "': " + s.reason;
        return io::PortStatus::failure (outReason);
    }
    if (! exists)
    {
        outReason = "container load: '" + logicalPath + "' does not exist";
        return io::PortStatus::failure (outReason);
    }

    gc::String jsonText;
    if (auto s = readAllUtf8 (fs, logicalPath, jsonText); ! s.ok)
    {
        outReason = "container load from '" + logicalPath + "': " + s.reason;
        return io::PortStatus::failure (outReason);
    }

    const juce::var root = juce::JSON::parse (toolkitText (jsonText));
    auto* object = root.getDynamicObject();
    if (object == nullptr)
    {
        outReason = "container load from '" + logicalPath + "': the file is not a JSON object";
        return io::PortStatus::failure (outReason);
    }

    // The version gate (AD-9, the LibraryIndex pattern): load accepts
    // 1 ≤ version ≤ current and migrates (v1/v2 read absent pads as
    // unassigned; v1..v3 read the absent capture tier as the Medium default;
    // v1..v4 read the absent pattern record as the default empty pattern;
    // v1..v5 read the absent step offsets as 0 and the absent count-in bars /
    // quantise strength as the story-10 defaults — the doc codec's absent-key
    // migrations); a newer version is refused visibly, naming found vs
    // supported (never silent, never best-effort).
    int version = 0;
    if (! detail::varToInt (object->getProperty ("format_version"), version))
    {
        outReason = "container load from '" + logicalPath + "': the file has no integer format_version";
        return io::PortStatus::failure (outReason);
    }
    if (version < 1 || version > kCurrentFormatVersion)
    {
        outReason = "container load from '" + logicalPath + "': unsupported format_version (found "
                        + gc::String (version) + ", supported 1.." + gc::String (kCurrentFormatVersion) + ")";
        return io::PortStatus::failure (outReason);
    }

    if (! docFromVar (root, outDoc, outReason))
    {
        outReason = "container load from '" + logicalPath + "': " + outReason;
        return io::PortStatus::failure (outReason);
    }

    if (outUndoHistory != nullptr && object->hasProperty ("undo"))
        *outUndoHistory = object->getProperty ("undo");

    outReason = {};
    return io::PortStatus::success();
}

Container::RelinkReport Container::resolveAssets (const ProjectDoc& doc, const LibraryIndex& index)
{
    RelinkReport report;
    for (const auto& asset : doc.assets)
    {
        if (index.lookup (asset.hashHex))
            report.resolvedHashes.push_back (asset.hashHex);
        else
            report.missingHashes.push_back (asset.hashHex); // visible; never path-edited
    }
    return report;
}
} // namespace gc::core::project
