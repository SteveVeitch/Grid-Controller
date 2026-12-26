#include "project/ProjectController.h"

#include "Constants.h"
#include "project/AtomicFile.h"

#include <algorithm>

namespace gc::core::project
{
ProjectController::ProjectController (io::IFileAccessPort& fs, io::IPlatformServicesPort& services)
    : fs_ (fs), services_ (services) {}

ProjectController::~ProjectController()
{
    // A destroyed controller releases its lock (a dying process's handles close
    // with it — this is the in-process equivalent of process death).
    juce::ignoreUnused (close());
}

void ProjectController::log (io::LogSeverity severity, const juce::String& message) const
{
    services_.log (severity, message);
}

juce::String ProjectController::autosavePathFor (io::IPlatformServicesPort& services, const juce::String& projectLogicalPath)
{
    // Story 34 (D34-c): a SIBLING of the project file, so a backup is a folder
    // copy and several projects in one directory each keep their own autosave.
    // The source path's hash stays in the name: two same-named projects in
    // different directories must never share (and never restore) one autosave slot.
    juce::ignoreUnused (services);
    const juce::String fileName = juce::File (projectLogicalPath).getFileName();
    return juce::File (projectLogicalPath)
        .getSiblingFile (fileName + "-" + juce::String ((std::int64_t) projectLogicalPath.hashCode64()) + kAutosaveFileSuffix)
        .getFullPathName();
}

juce::String ProjectController::autosavePathFor (const juce::String& projectLogicalPath) const
{
    return autosavePathFor (services_, projectLogicalPath);
}

juce::String ProjectController::legacyAutosavePathFor (io::IPlatformServicesPort& services, const juce::String& projectLogicalPath)
{
    // The pre-story-34 autosave location (app-data root, same name rule) — used
    // only by the one-time migration (D34-h).
    const juce::String fileName = juce::File (projectLogicalPath).getFileName();
    return juce::File (services.appDataDirectory())
        .getChildFile (fileName + "-" + juce::String ((std::int64_t) projectLogicalPath.hashCode64()) + kAutosaveFileSuffix)
        .getFullPathName();
}

juce::String ProjectController::stemForProjectPath (const juce::String& projectLogicalPath)
{
    const juce::File file (projectLogicalPath);
    const juce::String name = file.getFileName();
    if (name.endsWithIgnoreCase (kProjectFileSuffix))
        return name.dropLastCharacters ((int) juce::String (kProjectFileSuffix).length());
    return file.getFileNameWithoutExtension();
}

juce::String ProjectController::projectsDirectoryFor (io::IPlatformServicesPort& services)
{
    return juce::File (services.appDataDirectory()).getChildFile ("projects").getFullPathName();
}

juce::String ProjectController::registryPathFor (io::IPlatformServicesPort& services)
{
    return juce::File (services.appDataDirectory()).getChildFile ("projects.json").getFullPathName();
}

juce::String ProjectController::projectPathFor (io::IPlatformServicesPort& services, const juce::String& name)
{
    return juce::File (projectsDirectoryFor (services)).getChildFile (name + kProjectFileSuffix).getFullPathName();
}

bool ProjectController::isValidProjectName (const juce::String& name, juce::String& outReason)
{
    outReason.clear();
    if (name.isEmpty())
    {
        outReason = "the project name is empty (use 1 to " + juce::String (kMaxProjectNameChars)
                    + " characters: letters, digits, '-' or '_')";
        return false;
    }
    if (name.length() > kMaxProjectNameChars)
    {
        outReason = "the project name is longer than " + juce::String (kMaxProjectNameChars) + " characters";
        return false;
    }
    for (const auto ch : name)
    {
        const auto c = (juce::juce_wchar) ch;
        const bool allowed = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (! allowed)
        {
            outReason = "the project name contains '" + juce::String::charToString (c)
                        + "' (only letters, digits, '-' and '_' are allowed)";
            return false;
        }
    }
    return true;
}

juce::String ProjectController::nextDefaultProjectName (const std::vector<juce::String>& existing)
{
    const juce::String prefix = juce::String (kDefaultProjectStem).upToLastOccurrenceOf ("-", false, false) + "-";
    for (int index = 1;; ++index)
    {
        const juce::String candidate = prefix + juce::String (index);
        bool used = false;
        for (const auto& name : existing)
            if (name.equalsIgnoreCase (candidate))
            {
                used = true;
                break;
            }
        if (! used)
            return candidate;
    }
}

io::PortStatus ProjectController::listProjects (std::vector<juce::String>& outNames) const
{
    outNames.clear();
    const juce::String directory = projectsDirectoryFor (services_);
    io::EntryType type = io::EntryType::none;
    if (auto s = fs_.entryType (directory, type); ! s.ok)
        return io::PortStatus::failure ("could not list the projects directory '" + directory + "': " + s.reason);
    if (type != io::EntryType::directory)
        return io::PortStatus::success();

    std::vector<juce::String> entries;
    if (auto s = fs_.enumerate (directory, entries); ! s.ok)
        return io::PortStatus::failure ("could not list the projects directory '" + directory + "': " + s.reason);

    const juce::String suffix (kProjectFileSuffix);
    for (const auto& entry : entries)
    {
        if (! entry.endsWithIgnoreCase (suffix))
            continue;
        io::EntryType entryType = io::EntryType::none;
        if (auto s = fs_.entryType (juce::File (directory).getChildFile (entry).getFullPathName(), entryType); ! s.ok)
            continue;
        if (entryType != io::EntryType::file)
            continue;
        outNames.push_back (entry.dropLastCharacters (suffix.length()));
    }

    std::sort (outNames.begin(), outNames.end(),
               [] (const juce::String& a, const juce::String& b) { return a.compareIgnoreCase (b) < 0; });
    return io::PortStatus::success();
}

void ProjectController::loadRegistry() const
{
    registryLoaded_ = true;
    activeProject_.clear();
    recentProjects_.clear();

    const juce::String path = registryPathFor (services_);
    bool exists = false;
    if (auto s = fs_.exists (path, exists); ! s.ok)
    {
        log (io::LogSeverity::warning, "registry check for '" + path + "': " + s.reason);
        return;
    }
    if (! exists)
        return;

    juce::String text;
    if (auto s = readAllUtf8 (fs_, path, text); ! s.ok)
    {
        log (io::LogSeverity::warning, "registry '" + path + "' could not be read (" + s.reason + "); starting with an empty registry");
        return;
    }

    const juce::var parsed = juce::JSON::parse (text);
    const auto* object = parsed.getDynamicObject();
    if (object == nullptr)
    {
        log (io::LogSeverity::warning, "registry '" + path + "' is not a JSON object; starting with an empty registry");
        return;
    }

    const juce::var format = object->getProperty ("format");
    if (! format.isInt() || (int) format != kProjectRegistryFormatVersion)
    {
        log (io::LogSeverity::warning, "registry '" + path + "' has an unsupported format; starting with an empty registry");
        return;
    }

    const juce::var active = object->getProperty ("active");
    if (active.isString())
    {
        juce::String reason;
        if (isValidProjectName (active.toString(), reason))
            activeProject_ = active.toString();
        else
            log (io::LogSeverity::warning, "registry '" + path + "' carries an invalid active name; ignoring it");
    }

    const juce::var recent = object->getProperty ("recent");
    if (auto* array = recent.getArray())
        for (const auto& item : *array)
        {
            juce::String reason;
            if (item.isString() && isValidProjectName (item.toString(), reason))
                recentProjects_.push_back (item.toString());
        }
}

io::PortStatus ProjectController::writeRegistry()
{
    juce::DynamicObject::Ptr object = new juce::DynamicObject();
    object->setProperty ("format", (int) kProjectRegistryFormatVersion);
    object->setProperty ("active", activeProject_);
    juce::Array<juce::var> recent;
    for (const auto& name : recentProjects_)
        recent.add (name);
    object->setProperty ("recent", recent);

    const juce::String path = registryPathFor (services_);
    const juce::String text = juce::JSON::toString (juce::var (object.get()), false);
    if (auto s = writeAtomically (fs_, path, text); ! s.ok)
    {
        log (io::LogSeverity::warning, "registry '" + path + "' could not be written: " + s.reason);
        return s;
    }
    return io::PortStatus::success();
}

void ProjectController::noteProjectUsed (const juce::String& name)
{
    if (name.isEmpty())
        return;
    if (! registryLoaded_)
        loadRegistry();
    activeProject_ = name;
    for (auto it = recentProjects_.begin(); it != recentProjects_.end(); ++it)
        if (it->equalsIgnoreCase (name))
        {
            recentProjects_.erase (it);
            break;
        }
    recentProjects_.insert (recentProjects_.begin(), name);
    juce::ignoreUnused (writeRegistry());
}

const juce::String& ProjectController::activeProjectName() const
{
    if (! registryLoaded_)
        loadRegistry();
    return activeProject_;
}

io::PortStatus ProjectController::migrateLegacyProject (const juce::String& legacyLogicalPath)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);

    bool projectExists = false;
    if (auto s = fs_.exists (legacyLogicalPath, projectExists); ! s.ok)
        return io::PortStatus::failure ("migration refused for '" + legacyLogicalPath + "': " + s.reason);

    const juce::String legacyAutosave = legacyAutosavePathFor (services_, legacyLogicalPath);
    bool autosaveExists = false;
    if (auto s = fs_.exists (legacyAutosave, autosaveExists); ! s.ok)
        return io::PortStatus::failure ("migration refused for '" + legacyLogicalPath + "': " + s.reason);

    if (! projectExists && ! autosaveExists)
        return io::PortStatus::success();   // nothing left to migrate (idempotent by the files, not the list)

    const juce::String targetPath = projectPathFor (services_, kDefaultProjectStem);
    const juce::String targetAutosave = autosavePathFor (targetPath);
    bool targetExists = false;
    if (auto s = fs_.exists (targetPath, targetExists); ! s.ok)
        return io::PortStatus::failure ("migration refused for '" + legacyLogicalPath + "': " + s.reason);
    bool targetAutosaveExists = false;
    if (auto s = fs_.exists (targetAutosave, targetAutosaveExists); ! s.ok)
        return io::PortStatus::failure ("migration refused for '" + legacyLogicalPath + "': " + s.reason);
    if (targetExists || targetAutosaveExists)
    {
        const juce::String reason = "migration refused for '" + legacyLogicalPath
                                    + "': the target '" + targetPath + "' already exists beside the legacy files";
        log (io::LogSeverity::warning, reason);
        return io::PortStatus::failure (reason);
    }

    if (projectExists)
    {
        if (auto s = fs_.rename (legacyLogicalPath, targetPath); ! s.ok)
        {
            log (io::LogSeverity::warning, "migration of '" + legacyLogicalPath + "' failed: " + s.reason
                                               + " (the launch proceeds on the legacy path)");
            return io::PortStatus::failure ("migration refused for '" + legacyLogicalPath + "': " + s.reason);
        }
    }

    if (autosaveExists)
    {
        if (auto s = fs_.rename (legacyAutosave, targetAutosave); ! s.ok)
        {
            // Roll the project rename back so both legacy files stay together.
            if (projectExists)
                juce::ignoreUnused (fs_.rename (targetPath, legacyLogicalPath));
            log (io::LogSeverity::warning, "migration of the autosave '" + legacyAutosave + "' failed: " + s.reason
                                               + " (the launch proceeds on the legacy path)");
            return io::PortStatus::failure ("migration refused for '" + legacyAutosave + "': " + s.reason);
        }
    }

    noteProjectUsed (kDefaultProjectStem);
    log (io::LogSeverity::info, "migrated the legacy project '" + legacyLogicalPath + "' into the projects store as '"
                                    + juce::String (kDefaultProjectStem) + "'");
    return io::PortStatus::success();
}

juce::String ProjectController::libraryIndexPathFor (io::IPlatformServicesPort& services)
{
    return juce::File (services.appDataDirectory()).getChildFile ("library-index.json").getFullPathName();
}

juce::String ProjectController::libraryIndexPath() const
{
    return libraryIndexPathFor (services_);
}

juce::String ProjectController::libraryStoreDirectoryFor (io::IPlatformServicesPort& services)
{
    return juce::File (services.appDataDirectory()).getChildFile ("library").getFullPathName();
}

juce::String ProjectController::libraryStoreDirectory() const
{
    return libraryStoreDirectoryFor (services_);
}

io::PortStatus ProjectController::acquireLockFor (const juce::String& projectLogicalPath)
{
    lockPath_ = projectLogicalPath + ".lock";
    io::FileHandle handle = io::kInvalidFileHandle;
    if (auto s = fs_.openExclusiveCreate (lockPath_, handle); ! s.ok)
    {
        log (io::LogSeverity::error, "project lock refused for '" + projectLogicalPath + "': " + s.reason);
        return io::PortStatus::failure ("cannot open '" + projectLogicalPath + "' for editing: " + s.reason);
    }
    lockHandle_ = handle;
    return io::PortStatus::success();
}

void ProjectController::releaseLock()
{
    if (lockHandle_ != io::kInvalidFileHandle)
    {
        // Order matters: the lock handle has no delete-sharing, so the handle is
        // closed before the file is removed. A failed removal is a visible
        // warning (the stale-lock takeover still lets the next instance in).
        if (auto s = fs_.close (lockHandle_); ! s.ok)
            log (io::LogSeverity::warning, s.reason);
        lockHandle_ = io::kInvalidFileHandle;

        if (lockPath_.isNotEmpty())
        {
            bool exists = false;
            if (auto s = fs_.exists (lockPath_, exists); ! s.ok)
                log (io::LogSeverity::warning, s.reason);
            else if (exists && ! fs_.remove (lockPath_).ok)
                log (io::LogSeverity::warning, "could not remove the lock file '" + lockPath_ + "'");
        }
        lockPath_ = {};
    }
}

io::PortStatus ProjectController::create (const juce::String& logicalPath)
{
    if (isOpen_)
    {
        const juce::String reason = "create refused: a project is already open; close it first";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    if (logicalPath.isEmpty())
        return io::PortStatus::failure ("create refused: the logical path is empty");

    bool exists = false;
    if (auto s = fs_.exists (logicalPath, exists); ! s.ok)
        return io::PortStatus::failure ("create refused for '" + logicalPath + "': " + s.reason);
    if (exists)
    {
        const juce::String reason = "create refused: '" + logicalPath + "' already exists";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    if (auto s = acquireLockFor (logicalPath); ! s.ok)
        return s;

    doc_ = ProjectDoc {};
    relinkReport_ = {};
    projectPath_ = logicalPath;
    projectName_ = stemForProjectPath (logicalPath);
    isOpen_ = true;
    readOnly_ = false;
    autosavePending_ = false;
    lastAutosaveSeconds_ = 0;
    revisionAtLastWrite_ = undo_.revision(); // the fresh doc starts clean
    lastWriteWasAutosave_ = false;

    log (io::LogSeverity::info, "created a new project at '" + logicalPath + "'");
    return io::PortStatus::success();
}

io::PortStatus ProjectController::createNamed (const juce::String& name, bool makeRegistryActive)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    if (isOpen_)
    {
        const juce::String reason = "create refused: a project is already open; close it first";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    juce::String nameReason;
    if (! isValidProjectName (name, nameReason))
    {
        const juce::String reason = "create refused: " + nameReason;
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    const juce::String path = projectPathFor (services_, name);
    std::vector<juce::String> existing;
    if (auto s = listProjects (existing); ! s.ok)
        return s;
    bool nameTaken = false;
    for (const auto& other : existing)
        if (other.equalsIgnoreCase (name))
        {
            nameTaken = true;
            break;
        }
    bool pathExists = false;
    if (auto s = fs_.exists (path, pathExists); ! s.ok)
        return io::PortStatus::failure ("create refused for '" + path + "': " + s.reason);
    const juce::String autosavePath = autosavePathFor (path);
    bool autosaveExists = false;
    if (auto s = fs_.exists (autosavePath, autosaveExists); ! s.ok)
        return io::PortStatus::failure ("create refused for '" + path + "': " + s.reason);
    if (nameTaken || pathExists || autosaveExists)
    {
        const juce::String reason = "create refused: a project named '" + name + "' already exists";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    if (auto s = acquireLockFor (path); ! s.ok)
        return s;

    // D34-f: the fresh project is written at once (stage + commit) so the
    // projects list never shows a project without a file.
    ProjectDoc freshDoc;
    undo::UndoStack freshHistory (freshDoc);
    const juce::String freshText = Container::serialise (freshDoc, &freshHistory);
    const std::string freshBytes (freshText.toRawUTF8());
    if (auto staged = stageAtomicWrite (fs_, path, freshBytes.data(), freshBytes.size()); ! staged.ok)
    {
        releaseLock();
        staged.reason = "create refused: container save to '" + path + "': " + staged.reason;
        log (io::LogSeverity::error, staged.reason);
        return staged;
    }
    if (auto committed = commitStagedWrite (fs_, path); ! committed.ok)
    {
        releaseLock();
        committed.reason = "create refused: container save to '" + path + "': " + committed.reason;
        log (io::LogSeverity::error, committed.reason);
        return committed;
    }

    {
        undo::QuiescenceGate::ScopedCommand scope (undo_.gate());
        doc_ = ProjectDoc {};
        undo_.clear();
        relinkReport_ = {};
        undo_.gate().clearDeferredRequests();
    }
    projectPath_ = path;
    projectName_ = name;
    isOpen_ = true;
    readOnly_ = false;
    autosavePending_ = false;
    lastAutosaveSeconds_ = 0;
    revisionAtLastWrite_ = undo_.revision();
    lastWriteWasAutosave_ = false;

    if (makeRegistryActive)
        noteProjectUsed (name);
    log (io::LogSeverity::info, "created a new named project '" + name + "' at '" + path + "'");
    return io::PortStatus::success();
}

void ProjectController::rememberProjectUsed (const juce::String& name)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    noteProjectUsed (name);
}

void ProjectController::resolveAssetsAndLog()
{
    // AD-26: assets relink by hash through the app-scoped index. A missing index
    // is visible but not fatal — open still succeeds, the report lists the gaps.
    const juce::String indexPath = libraryIndexPath();
    LibraryIndex index;
    if (auto s = index.load (fs_, indexPath); ! s.ok)
    {
        log (io::LogSeverity::warning, s.reason);
        log (io::LogSeverity::warning, "continuing without the library index: every asset reference will relink as missing");
    }

    relinkReport_ = Container::resolveAssets (doc_, index);

    juce::String missingList;
    for (const auto& missing : relinkReport_.missingHashes)
        missingList += juce::String ("\n  missing: ") + missing;

    if (relinkReport_.missingHashes.empty())
        log (io::LogSeverity::info, juce::String ("relink: ") + juce::String ((int) relinkReport_.resolvedHashes.size()) + " asset(s) resolved by hash");
    else
        log (io::LogSeverity::warning, juce::String ("relink: ") + juce::String ((int) relinkReport_.resolvedHashes.size())
                                            + " resolved, " + juce::String ((int) relinkReport_.missingHashes.size())
                                            + " missing from the library index:" + missingList
                                            + "\n(the report is surfaced, never path-edited)");
}

io::PortStatus ProjectController::loadFrom (const juce::String& logicalPath, bool acquireLock)
{
    // Kill-mid-save hygiene: a partial temp beside the target is ignored and
    // removed (logged), and the old complete file loads. Only the lock holder
    // may clean up beside the target — a read-only (second instance) path must
    // never delete the live holder's in-flight temp.
    if (acquireLock)
    {
        bool staleRemoved = false;
        if (auto s = removeStaleTemp (fs_, logicalPath, staleRemoved); ! s.ok)
            log (io::LogSeverity::warning, s.reason);
        else if (staleRemoved)
            log (io::LogSeverity::info, "removed a stale partial temp beside '" + logicalPath + "' (a previous save was interrupted)");
    }

    ProjectDoc loadedDoc;
    juce::var historyVar;
    juce::String reason;
    if (auto s = Container::load (fs_, logicalPath, loadedDoc, &historyVar, reason); ! s.ok)
    {
        log (io::LogSeverity::error, reason);
        return s;
    }

    doc_ = std::move (loadedDoc);
    undo_.clear();
    if (! historyVar.isVoid())
    {
        juce::String restoreReason;
        if (auto s = undo_.restoreHistory (historyVar, restoreReason); ! s.ok)
        {
            log (io::LogSeverity::error, restoreReason);
            return s;
        }
    }

    projectPath_ = logicalPath;
    projectName_ = stemForProjectPath (logicalPath);
    isOpen_ = true;
    readOnly_ = ! acquireLock;
    relinkReport_ = {};
    autosavePending_ = false;
    revisionAtLastWrite_ = undo_.revision();
    lastWriteWasAutosave_ = false;   // the project file (openOrRestore overrides for an autosave source)

    log (io::LogSeverity::info, juce::String ("opened '") + logicalPath + "' (undo history: " + juce::String (undo_.depth())
                                    + " entries, redo: " + juce::String (undo_.redoDepth()) + ")");
    return io::PortStatus::success();
}

io::PortStatus ProjectController::open (const juce::String& logicalPath)
{
    if (isOpen_)
    {
        const juce::String reason = "open refused: a project is already open; close it first";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    if (logicalPath.isEmpty())
        return io::PortStatus::failure ("open refused: the logical path is empty");

    if (auto s = acquireLockFor (logicalPath); ! s.ok)
        return s;

    if (auto s = loadFrom (logicalPath, true); ! s.ok)
    {
        releaseLock();
        isOpen_ = false;
        return s;
    }

    resolveAssetsAndLog();
    return io::PortStatus::success();
}

io::PortStatus ProjectController::openReadonly (const juce::String& logicalPath)
{
    if (logicalPath.isEmpty())
        return io::PortStatus::failure ("read-only open refused: the logical path is empty");

    if (auto s = loadFrom (logicalPath, false); ! s.ok)
    {
        isOpen_ = false;
        return s;
    }

    log (io::LogSeverity::warning, "opened '" + logicalPath + "' read-only (no lock held; saving and autosave are disabled)");
    resolveAssetsAndLog();
    return io::PortStatus::success();
}

io::PortStatus ProjectController::openOrRestore (const juce::String& logicalPath)
{
    // Restore policy (see the header): the autosave is only present while newer
    // than the last explicit save, so it is preferred whenever it exists; the
    // project file is the source when the autosave is absent — and the visible
    // fallback when a corrupt autosave refuses to load.
    bool projectExists = false;
    if (auto s = fs_.exists (logicalPath, projectExists); ! s.ok)
        return io::PortStatus::failure ("open refused for '" + logicalPath + "': " + s.reason);

    const juce::String autosavePath = autosavePathFor (logicalPath);
    bool autosaveExists = false;
    if (auto s = fs_.exists (autosavePath, autosaveExists); ! s.ok)
        return io::PortStatus::failure ("open refused for '" + logicalPath + "': " + s.reason);

    if (! autosaveExists && ! projectExists)
    {
        const juce::String reason = "cannot open '" + logicalPath + "': it does not exist, and no autosave for it is present";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    if (auto s = acquireLockFor (logicalPath); ! s.ok)
        return s;

    if (autosaveExists)
        log (io::LogSeverity::info, "restoring the last autosave '" + autosavePath + "' (newer than the project file)");

    const juce::String sourcePath = autosaveExists ? autosavePath : logicalPath;
    if (auto s = loadFrom (sourcePath, true); ! s.ok)
    {
        if (! autosaveExists)
        {
            releaseLock();
            isOpen_ = false;
            return s; // the project file itself is the source and it failed
        }

        // The autosave is corrupt/unloadable: fall back to the project file, visibly.
        log (io::LogSeverity::warning, "the autosave '" + autosavePath + "' could not be loaded (" + s.reason
                                            + ") — falling back to the project file '" + logicalPath + "'");
        if (! projectExists)
        {
            releaseLock();
            isOpen_ = false;
            const juce::String reason = "cannot open '" + logicalPath + "': the autosave is corrupt and no project file exists";
            log (io::LogSeverity::error, reason);
            return io::PortStatus::failure (reason);
        }

        if (auto s2 = loadFrom (logicalPath, true); ! s2.ok)
        {
            releaseLock();
            isOpen_ = false;
            return s2;
        }
        log (io::LogSeverity::info, "restored the project file after the corrupt autosave");
    }
    else if (autosaveExists)
    {
        log (io::LogSeverity::info, "process-death restore complete: the autosave is a complete, undo-consistent state");
    }
    lastWriteWasAutosave_ = autosaveExists;   // restored an autosave (not the project file)
    projectPath_ = logicalPath; // an autosave source must not rename the project
    projectName_ = stemForProjectPath (logicalPath);

    resolveAssetsAndLog();
    return io::PortStatus::success();
}

io::PortStatus ProjectController::saveTo (const juce::String& logicalPath, const juce::String& what)
{
    if (readOnly_)
    {
        const juce::String reason = "write refused: '" + projectPath_ + "' is open read-only";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // The doc + undo boundary is captured atomically by the container write (the
    // quiescence gate was checked by the caller — AD-17).
    if (auto s = Container::save (fs_, logicalPath, doc_, &undo_); ! s.ok)
    {
        log (io::LogSeverity::error, s.reason);
        return s;
    }

    revisionAtLastWrite_ = undo_.revision();
    lastWriteWasAutosave_ = (logicalPath == autosavePathFor (projectPath_));
    log (io::LogSeverity::info, what + " written to '" + logicalPath + "' (" + juce::String (undo_.depth()) + " undo entries)");
    // An autosave beside the project is now stale by definition: the explicit
    // save is newer. Removing it keeps the openOrRestore policy sound.
    if (logicalPath != autosavePathFor (projectPath_))
    {
        bool autosaveExists = false;
        if (auto s = fs_.exists (autosavePathFor (projectPath_), autosaveExists); ! s.ok)
            log (io::LogSeverity::warning, s.reason);
        else if (autosaveExists && ! fs_.remove (autosavePathFor (projectPath_)).ok)
            log (io::LogSeverity::warning, "could not remove the superseded autosave '" + autosavePathFor (projectPath_) + "'");
    }

    return io::PortStatus::success();
}

io::PortStatus ProjectController::save()
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    if (! isOpen_)
    {
        const juce::String reason = "save refused: no project is open";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    if (readOnly_)
    {
        const juce::String reason = "save refused: '" + projectPath_ + "' is open read-only";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    if (! undo_.gate().isQuiescent())
    {
        // AD-17: the two non-quiescent causes are distinct. A capture session
        // pending commit (story 10) REFUSES with the reason — the take must
        // commit or be cancelled first; a command mid-application is deferred
        // at the gate and applied at the next quiescent point — logged with a
        // reason, as before.
        if (undo_.gate().holdReason() == gc::core::undo::QuiescenceGate::HoldReason::capturePending)
        {
            const juce::String reason = "save refused: a capture session is pending commit "
                                            + juce::String ("(the take must commit or be cancelled first — AD-17)");
            log (io::LogSeverity::error, reason);
            return io::PortStatus::failure (reason);
        }
        undo_.gate().deferSave();
        log (io::LogSeverity::info, "save deferred at the quiescence gate: a command is mid-application");
        return io::PortStatus::success();
    }

    return saveTo (projectPath_, "explicit save");
}

io::PortStatus ProjectController::resetToNewProject()
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    if (! isOpen_)
    {
        const juce::String reason = "reset refused: no project is open";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }
    if (readOnly_)
    {
        const juce::String reason = "reset refused: '" + projectPath_ + "' is open read-only";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // Epic-1 retro A5 (F3/F4): two-phase on disk. The fresh project does not
    // read the live doc, so an engine capture hold does not gate it.
    //
    // 1. Stage the fresh project (empty history) in temp+flush+close: a failure
    //    leaves the old project file AND its autosave untouched.
    ProjectDoc freshDoc;
    undo::UndoStack freshHistory (freshDoc);
    const juce::String freshText = Container::serialise (freshDoc, &freshHistory);
    const std::string freshBytes (freshText.toRawUTF8());
    if (auto staged = stageAtomicWrite (fs_, projectPath_, freshBytes.data(), freshBytes.size()); ! staged.ok)
    {
        staged.reason = "container save to '" + projectPath_ + "': " + staged.reason;
        log (io::LogSeverity::error, staged.reason);
        return staged;
    }
    const juce::String tempPath = projectPath_ + kAtomicTempSuffix;

    // 2. Remove the superseded autosave BEFORE committing the fresh project: a
    //    failed check or removal is a refusal that changes nothing on disk (the
    //    staged temp is discarded, the old project file and autosave remain).
    //    This closes F4: the old project can never resurrect from a stale
    //    autosave on relaunch.
    const juce::String autosavePath = autosavePathFor (projectPath_);
    bool autosaveExists = false;
    if (auto s = fs_.exists (autosavePath, autosaveExists); ! s.ok)
    {
        juce::ignoreUnused (fs_.remove (tempPath));
        const juce::String reason = "reset refused: the superseded autosave '" + autosavePath
                                        + "' could not be checked: " + s.reason
                                        + " - the project was not reset";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }
    if (autosaveExists)
        if (auto s = fs_.remove (autosavePath); ! s.ok)
        {
            juce::ignoreUnused (fs_.remove (tempPath));
            const juce::String reason = "reset refused: the superseded autosave '" + autosavePath
                                            + "' could not be removed: " + s.reason
                                            + " - the project was not reset (retry once the file is released)";
            log (io::LogSeverity::error, reason);
            return io::PortStatus::failure (reason);
        }

    // 3. Commit the staged fresh project over the old one.
    if (auto committed = commitStagedWrite (fs_, projectPath_); ! committed.ok)
    {
        committed.reason = "container save to '" + projectPath_ + "': " + committed.reason;
        autosavePending_ = true;   // the old doc is still live: re-autosave it at the next tick
        const juce::String reason = "reset refused: " + committed.reason
                                        + "; the superseded autosave was already removed - the previous project file is intact "
                                          "and is re-autosaved at the next tick";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // 4. The in-memory transition is atomic under the same gate discipline every
    //    command application uses.
    {
        undo::QuiescenceGate::ScopedCommand scope (undo_.gate());
        doc_ = ProjectDoc {};
        undo_.clear();
        relinkReport_ = {};
        undo_.gate().clearDeferredRequests();   // a stale deferred save must not rewrite after the reset
    }

    revisionAtLastWrite_ = undo_.revision();   // 0: the fresh state is what is on disk
    lastWriteWasAutosave_ = false;
    autosavePending_ = false;
    lastAutosaveSeconds_ = 0;
    log (io::LogSeverity::info, "project reset: a fresh empty project is open (the sample library is kept)");
    return io::PortStatus::success();
}

void ProjectController::requestAutosave()
{
    if (! isOpen_)
    {
        log (io::LogSeverity::warning, "autosave request ignored: no project is open");
        return;
    }
    autosavePending_ = true;
}

io::PortStatus ProjectController::tick (std::int64_t nowSeconds)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    if (! isOpen_)
        return io::PortStatus::success();

    // The gate first: serializations deferred earlier apply at the next quiescent
    // point (which is here, if the gate is free now) — the explicit save before
    // the autosave.
    if (! undo_.gate().isQuiescent())
        return io::PortStatus::success(); // still mid-command; the gate holds everything

    if (undo_.gate().takeDeferredSave())
    {
        log (io::LogSeverity::info, "applying the explicit save deferred at the quiescence gate");
        if (auto s = saveTo (projectPath_, "explicit save"); ! s.ok)
            return s;
    }
    if (undo_.gate().takeDeferredAutosave())
        autosavePending_ = true;

    // A backward clock jump resyncs the interval clock instead of going negative
    // (a negative interval would stall the autosave forever).
    if (nowSeconds < lastAutosaveSeconds_)
        lastAutosaveSeconds_ = nowSeconds;

    const bool intervalDue = nowSeconds - lastAutosaveSeconds_ >= gc::core::kAutosaveIntervalSeconds;
    if (! (autosavePending_ || intervalDue) || readOnly_)
        return io::PortStatus::success();

    if (! hasUnsavedChanges() && ! autosavePending_)
    {
        // Nothing changed since the last write: an autosave would rewrite identical
        // bytes. Quiet no-op (the interval stays armed for the next change).
        lastAutosaveSeconds_ = nowSeconds;
        return io::PortStatus::success();
    }

    const juce::String autosavePath = autosavePathFor (projectPath_);
    if (auto s = saveTo (autosavePath, "autosave"); ! s.ok)
        return s;

    autosavePending_ = false;
    lastAutosaveSeconds_ = nowSeconds;
    return io::PortStatus::success();
}

ProjectController::SaveState ProjectController::saveState (std::int64_t docRevision) const
{
    if (! isOpen_)
        return SaveState::closed;
    if (readOnly_)
        return SaveState::readOnly;
    if (docRevision != revisionAtLastWrite_.load())
        return SaveState::unsaved;
    return lastWriteWasAutosave_.load() ? SaveState::autosaved : SaveState::saved;
}

io::PortStatus ProjectController::close()
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    return closeLocked();
}

io::PortStatus ProjectController::closeLocked()
{
    if (! isOpen_)
        return io::PortStatus::success();

    releaseLock();
    undo_.gate().clearDeferredRequests(); // a deferred request must not fire against the next open
    isOpen_ = false;
    readOnly_ = false;
    projectPath_ = {};
    projectName_ = {};
    relinkReport_ = {};
    autosavePending_ = false;
    return io::PortStatus::success();
}

io::PortStatus ProjectController::switchToPathLocked (const juce::String& logicalPath)
{
    if (! isOpen_)
    {
        const juce::String reason = "switch refused: no project is open";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }
    if (logicalPath.isEmpty())
        return io::PortStatus::failure ("switch refused: the logical path is empty");

    const juce::String previousPath = projectPath_;
    if (logicalPath == previousPath)
        return io::PortStatus::success();

    // Refuse an unknown target before touching the outgoing project.
    bool targetExists = false;
    if (auto s = fs_.exists (logicalPath, targetExists); ! s.ok)
        return io::PortStatus::failure ("switch refused for '" + logicalPath + "': " + s.reason);
    const juce::String targetAutosave = autosavePathFor (logicalPath);
    bool targetAutosaveExists = false;
    if (auto s = fs_.exists (targetAutosave, targetAutosaveExists); ! s.ok)
        return io::PortStatus::failure ("switch refused for '" + logicalPath + "': " + s.reason);
    if (! targetExists && ! targetAutosaveExists)
    {
        const juce::String reason = "switch refused: the project '" + logicalPath + "' does not exist";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    if (! undo_.gate().isQuiescent())
    {
        const juce::String reason = undo_.gate().holdReason()
                                                == undo::QuiescenceGate::HoldReason::capturePending
                                        ? "switch refused: a capture session is pending commit "
                                          "(the take must commit or be cancelled first - AD-17)"
                                        : "switch refused: a command is mid-application (retry when quiescent)";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // D34-d: the outgoing project is saved as an AUTOSAVE (never an explicit
    // save), so the save state stays honest (AUTOSAVED on return).
    if (! readOnly_ && hasUnsavedChanges())
    {
        if (auto s = saveTo (autosavePathFor (previousPath), "autosave"); ! s.ok)
        {
            const juce::String reason = "switch refused: could not autosave '" + previousPath + "': " + s.reason;
            log (io::LogSeverity::error, reason);
            return io::PortStatus::failure (reason);
        }
    }

    juce::ignoreUnused (closeLocked());
    if (auto s = openOrRestore (logicalPath); ! s.ok)
    {
        const juce::String reason = "switch refused: " + s.reason;
        log (io::LogSeverity::error, reason);
        // The user is never left with nothing open: re-open the previous
        // project (openOrRestore restores its autosave when one was written).
        if (auto reopened = openOrRestore (previousPath); ! reopened.ok)
        {
            const juce::String both = reason + "; re-opening '" + previousPath + "' also failed: " + reopened.reason;
            log (io::LogSeverity::error, both);
            return io::PortStatus::failure (both);
        }
        return io::PortStatus::failure (reason);
    }

    // The registry follows the switch when the target is a stored project.
    const juce::String projectsDir = projectsDirectoryFor (services_);
    const juce::String fileDir = juce::File (logicalPath).getParentDirectory().getFullPathName();
    const juce::String fileName = juce::File (logicalPath).getFileName();
    if (fileDir.equalsIgnoreCase (projectsDir) && fileName.endsWithIgnoreCase (kProjectFileSuffix))
        noteProjectUsed (stemForProjectPath (logicalPath));

    log (io::LogSeverity::info, "switched to project '" + projectName_ + "' at '" + logicalPath + "'");
    return io::PortStatus::success();
}

io::PortStatus ProjectController::switchToPath (const juce::String& logicalPath)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    return switchToPathLocked (logicalPath);
}

io::PortStatus ProjectController::renameOpenProject (const juce::String& newName)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    if (! isOpen_)
    {
        const juce::String reason = "rename refused: no project is open";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }
    if (readOnly_)
    {
        const juce::String reason = "rename refused: '" + projectPath_ + "' is open read-only";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }
    if (! undo_.gate().isQuiescent())
    {
        const juce::String reason = "rename refused: a command is mid-application (retry when quiescent)";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    juce::String nameReason;
    if (! isValidProjectName (newName, nameReason))
    {
        const juce::String reason = "rename refused: " + nameReason;
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    const juce::String oldPath = projectPath_;
    const juce::String oldName = projectName_;
    if (newName.equalsIgnoreCase (oldName))
    {
        const juce::String reason = "rename refused: the project is already named '" + oldName + "'";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    const juce::String newPath = projectPathFor (services_, newName);
    const juce::String newAutosave = autosavePathFor (newPath);
    std::vector<juce::String> existing;
    if (auto s = listProjects (existing); ! s.ok)
        return s;
    bool taken = false;
    for (const auto& other : existing)
        if (other.equalsIgnoreCase (newName))
        {
            taken = true;
            break;
        }
    bool newPathExists = false;
    if (auto s = fs_.exists (newPath, newPathExists); ! s.ok)
        return io::PortStatus::failure ("rename refused for '" + newPath + "': " + s.reason);
    bool newAutosaveExists = false;
    if (auto s = fs_.exists (newAutosave, newAutosaveExists); ! s.ok)
        return io::PortStatus::failure ("rename refused for '" + newPath + "': " + s.reason);
    if (taken || newPathExists || newAutosaveExists)
    {
        const juce::String reason = "rename refused: a project named '" + newName + "' already exists";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // 1. Write the current state to the new path through the stage/commit pair.
    const juce::String text = Container::serialise (doc_, &undo_);
    const std::string bytes (text.toRawUTF8());
    if (auto staged = stageAtomicWrite (fs_, newPath, bytes.data(), bytes.size()); ! staged.ok)
    {
        staged.reason = "rename refused: container save to '" + newPath + "': " + staged.reason;
        log (io::LogSeverity::error, staged.reason);
        return staged;
    }
    if (auto committed = commitStagedWrite (fs_, newPath); ! committed.ok)
    {
        committed.reason = "rename refused: container save to '" + newPath + "': " + committed.reason;
        log (io::LogSeverity::error, committed.reason);
        return committed;
    }

    // 2. The superseded autosave is NOT moved: the new file now holds the
    //    current state, so moving the older autosave beside it would make the
    //    next open restore stale state (the autosave is preferred). It is
    //    removed in step 4 once the new project is live.

    // 3. Move the lock: acquire the new lock, then release the old one.
    const juce::String oldLockPath = lockPath_;
    const io::FileHandle oldLockHandle = lockHandle_;
    if (auto s = acquireLockFor (newPath); ! s.ok)
    {
        lockPath_ = oldLockPath;   // acquireLockFor changed lockPath_; the old lock is still held
        juce::ignoreUnused (fs_.remove (newPath));
        const juce::String reason = "rename refused: could not lock '" + newPath + "': " + s.reason;
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }
    const juce::String newLockPath = lockPath_;
    const io::FileHandle newLockHandle = lockHandle_;
    lockPath_ = oldLockPath;
    lockHandle_ = oldLockHandle;
    releaseLock();
    lockPath_ = newLockPath;
    lockHandle_ = newLockHandle;

    // 4. The project now lives at the new path: update the in-memory state and
    //    the registry, then remove the old project file.
    projectPath_ = newPath;
    projectName_ = newName;
    revisionAtLastWrite_ = undo_.revision();
    lastWriteWasAutosave_ = false;
    for (auto it = recentProjects_.begin(); it != recentProjects_.end();)
    {
        if (it->equalsIgnoreCase (oldName))
            it = recentProjects_.erase (it);
        else
            ++it;
    }
    noteProjectUsed (newName);

    // 5. Best-effort cleanup of the superseded files: the rename IS applied
    //    from step 4 on, so a leftover file is logged as a warning (and the
    //    listing still shows it) but never reported as a refused rename.
    const juce::String oldAutosave = autosavePathFor (oldPath);
    for (const auto& stale : { oldAutosave, oldPath })
    {
        bool exists = false;
        if (auto s = fs_.exists (stale, exists); ! s.ok)
        {
            log (io::LogSeverity::warning,
                 "rename cleanup: could not check the superseded '" + stale + "': " + s.reason);
            continue;
        }
        if (! exists)
            continue;
        if (auto s = fs_.remove (stale); ! s.ok)
            log (io::LogSeverity::warning,
                 "rename cleanup: the superseded '" + stale + "' could not be removed: " + s.reason);
    }

    log (io::LogSeverity::info, "renamed the open project from '" + oldName + "' to '" + newName + "'");
    return io::PortStatus::success();
}

io::PortStatus ProjectController::duplicateOpenProject (const juce::String& newName)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    if (! isOpen_)
    {
        const juce::String reason = "duplicate refused: no project is open";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }
    if (! undo_.gate().isQuiescent())
    {
        const juce::String reason = "duplicate refused: a command is mid-application (retry when quiescent)";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    juce::String nameReason;
    if (! isValidProjectName (newName, nameReason))
    {
        const juce::String reason = "duplicate refused: " + nameReason;
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }
    if (newName.equalsIgnoreCase (projectName_))
    {
        const juce::String reason = "duplicate refused: a project named '" + newName + "' already exists";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    const juce::String newPath = projectPathFor (services_, newName);
    const juce::String newAutosave = autosavePathFor (newPath);
    std::vector<juce::String> existing;
    if (auto s = listProjects (existing); ! s.ok)
        return s;
    bool taken = false;
    for (const auto& other : existing)
        if (other.equalsIgnoreCase (newName))
        {
            taken = true;
            break;
        }
    bool newPathExists = false;
    if (auto s = fs_.exists (newPath, newPathExists); ! s.ok)
        return io::PortStatus::failure ("duplicate refused for '" + newPath + "': " + s.reason);
    bool newAutosaveExists = false;
    if (auto s = fs_.exists (newAutosave, newAutosaveExists); ! s.ok)
        return io::PortStatus::failure ("duplicate refused for '" + newPath + "': " + s.reason);
    if (taken || newPathExists || newAutosaveExists)
    {
        const juce::String reason = "duplicate refused: a project named '" + newName + "' already exists";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // Serialise the live doc and its undo history; the source stays open and
    // the registry's active project does not change.
    const juce::String text = Container::serialise (doc_, &undo_);
    if (auto s = writeAtomically (fs_, newPath, text); ! s.ok)
    {
        const juce::String reason = "duplicate refused: container save to '" + newPath + "': " + s.reason;
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    log (io::LogSeverity::info, "duplicated the open project as '" + newName + "' at '" + newPath + "'");
    return io::PortStatus::success();
}

io::PortStatus ProjectController::deleteProject (const juce::String& name)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);

    juce::String nameReason;
    if (! isValidProjectName (name, nameReason))
    {
        const juce::String reason = "delete refused: " + nameReason;
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // Resolve the stored project (canonical case when listed).
    std::vector<juce::String> existing;
    if (auto s = listProjects (existing); ! s.ok)
        return s;
    juce::String canonical;
    for (const auto& other : existing)
        if (other.equalsIgnoreCase (name))
        {
            canonical = other;
            break;
        }
    if (canonical.isEmpty())
    {
        const juce::String reason = "delete refused: there is no project named '" + name + "'";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // D34-e: the open project cannot be deleted.
    if (isOpen_ && projectName_.equalsIgnoreCase (canonical))
    {
        const juce::String reason = "delete refused: '" + canonical + "' is the open project; open another project first";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    const juce::String path = projectPathFor (services_, canonical);
    const juce::String autosave = autosavePathFor (path);
    const juce::String lockFile = path + ".lock";

    // Remove the non-listing companions first so a partial failure leaves the
    // project file (the listing truth) present; an orphan autosave would block
    // the name from ever being reused.
    for (const auto& target : { lockFile, autosave, path })
    {
        bool exists = false;
        if (auto s = fs_.exists (target, exists); ! s.ok)
            return io::PortStatus::failure ("delete refused for '" + canonical + "': " + s.reason);
        if (exists)
            if (auto s = fs_.remove (target); ! s.ok)
            {
                const juce::String reason = "delete refused: '" + target + "' could not be removed: " + s.reason;
                log (io::LogSeverity::error, reason);
                return io::PortStatus::failure (reason);
            }
    }

    // Update the registry: drop the name from recent and clear active when it
    // was the deleted project.
    if (! registryLoaded_)
        loadRegistry();
    for (auto it = recentProjects_.begin(); it != recentProjects_.end();)
    {
        if (it->equalsIgnoreCase (canonical))
            it = recentProjects_.erase (it);
        else
            ++it;
    }
    if (activeProject_.equalsIgnoreCase (canonical))
        activeProject_.clear();
    juce::ignoreUnused (writeRegistry());

    log (io::LogSeverity::info, "deleted project '" + canonical + "'");
    return io::PortStatus::success();
}

io::PortStatus ProjectController::switchTo (const juce::String& name)
{
    const std::lock_guard<std::mutex> lock (serializationMutex_);
    if (! isOpen_)
    {
        const juce::String reason = "switch refused: no project is open";
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    juce::String nameReason;
    if (! isValidProjectName (name, nameReason))
    {
        const juce::String reason = "switch refused: " + nameReason;
        log (io::LogSeverity::error, reason);
        return io::PortStatus::failure (reason);
    }

    // Resolve the stored project (canonical case when listed).
    juce::String canonical = name;
    std::vector<juce::String> existing;
    if (auto s = listProjects (existing); ! s.ok)
        return s;
    bool listed = false;
    for (const auto& other : existing)
        if (other.equalsIgnoreCase (name))
        {
            canonical = other;
            listed = true;
            break;
        }

    const juce::String targetPath = projectPathFor (services_, canonical);
    if (! listed)
    {
        bool exists = false;
        if (auto s = fs_.exists (targetPath, exists); ! s.ok)
            return io::PortStatus::failure ("switch refused for '" + canonical + "': " + s.reason);
        bool autosaveExists = false;
        if (auto s = fs_.exists (autosavePathFor (targetPath), autosaveExists); ! s.ok)
            return io::PortStatus::failure ("switch refused for '" + canonical + "': " + s.reason);
        if (! exists && ! autosaveExists)
        {
            const juce::String reason = "switch refused: there is no project named '" + name + "'";
            log (io::LogSeverity::error, reason);
            return io::PortStatus::failure (reason);
        }
    }

    return switchToPathLocked (targetPath);
}
} // namespace gc::core::project
