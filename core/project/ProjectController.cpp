#include "project/ProjectController.h"

#include "Constants.h"
#include "project/AtomicFile.h"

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
    // Path joining via juce_core (portable); the app-scoped directory is the
    // logical root — no absolute path ever enters the doc or the container. The
    // source path's hash is mixed into the name: two same-named projects in
    // different directories must never share (and never restore) one autosave slot.
    const juce::String fileName = juce::File (projectLogicalPath).getFileName();
    return juce::File (services.appDataDirectory())
               .getChildFile (fileName + "-" + juce::String ((juce::int64) projectLogicalPath.hashCode64()) + ".autosave")
               .getFullPathName();
}

juce::String ProjectController::autosavePathFor (const juce::String& projectLogicalPath) const
{
    return autosavePathFor (services_, projectLogicalPath);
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
    isOpen_ = true;
    readOnly_ = false;
    autosavePending_ = false;
    lastAutosaveSeconds_ = 0;
    revisionAtLastWrite_ = undo_.revision(); // the fresh doc starts clean
    lastWriteWasAutosave_ = false;

    log (io::LogSeverity::info, "created a new project at '" + logicalPath + "'");
    return io::PortStatus::success();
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
    if (! isOpen_)
        return io::PortStatus::success();

    releaseLock();
    undo_.gate().clearDeferredRequests(); // a deferred request must not fire against the next open
    isOpen_ = false;
    readOnly_ = false;
    projectPath_ = {};
    relinkReport_ = {};
    autosavePending_ = false;
    return io::PortStatus::success();
}
} // namespace gc::core::project
