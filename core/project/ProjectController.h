#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/PortStatus.h"
#include "project/Container.h"
#include "project/LibraryIndex.h"
#include "project/ProjectDoc.h"
#include "undo/UndoStack.h"

namespace gc::core::project
{
// Story 3 orchestration — AD-17 (save/autosave begin only at command-quiescent
// points; the doc + undo boundary are captured atomically) and AD-11 (the
// exclusive-lock protocol; every file touch goes through IFileAccessPort).
//
// Autosave policy (planning decision, owner-renegotiable): the interval constant
// lives in Constants.h (30 s default); the shell's timer drives tick(); a request
// arriving mid-command is deferred at the gate and applied at the next quiescent
// point. Autosave writes the same atomic container format under the app-scoped
// directory (services.appDataDirectory()), and every autosave, open and refusal
// logs through IPlatformServicesPort::log.
//
// Restore policy (CAP-1, process death): the autosave exists only while it is
// newer than the last explicit save (an explicit save clears it), so openOrRestore
// prefers the autosave whenever it is present — the last autosave is a complete,
// undo-consistent state (AD-17), and a crash before the first explicit save still
// restores. A corrupt/unloadable autosave falls back to the project file with a
// visible log; a refusal never degrades silently. Known tiny crash-window: an
// explicit save writes the project file and removes the superseded autosave in
// two steps, so a death in between leaves the (older) autosave present and the
// next restore takes it — one autosave-interval's edits can be lost, never a
// corrupt file.
class ProjectController
{
public:
    ProjectController (io::IFileAccessPort& fs, io::IPlatformServicesPort& services);

    // Releases the lock when the controller goes away (the process-death
    // equivalent: a dying process's file handles close with it).
    ~ProjectController();

    [[nodiscard]] const ProjectDoc& doc() const { return doc_; }   // AD-10: mutations go through commands, never this ref
    [[nodiscard]] undo::UndoStack& undo() { return undo_; }
    [[nodiscard]] bool isOpen() const { return isOpen_; }
    [[nodiscard]] bool isReadOnly() const { return readOnly_; }

    // A fresh doc at a logical path. The lock is acquired immediately; nothing is
    // written until the first save (serialization writes post-command state).
    // Refused visibly when the project file already exists or the lock is held.
    [[nodiscard]] io::PortStatus create (const juce::String& logicalPath);

    // Lock protocol + version-gated load + relink. Refusal carries a visible
    // reason (a second instance gets one naming the held lock — its read-only
    // fallback is openReadonly).
    [[nodiscard]] io::PortStatus open (const juce::String& logicalPath);

    // Read-only fallback (AD-11): no lock, no autosave, no save — and visible.
    [[nodiscard]] io::PortStatus openReadonly (const juce::String& logicalPath);

    // CAP-1 process-death restore: prefers the last autosave whenever one exists
    // (it is only present while newer than the last explicit save), loading the
    // project file when the autosave is absent and falling back to it with a
    // visible log when the autosave is corrupt; refused when neither exists.
    [[nodiscard]] io::PortStatus openOrRestore (const juce::String& logicalPath);

    // Explicit save: the project's own logical path, quiescence-gated. A request
    // mid-command is deferred at the gate (logged with a reason) and applied at
    // the next quiescent point (tick). Also clears the autosave (see policy above).
    [[nodiscard]] io::PortStatus save();

    // Autosave: interval-gated at tick(); this requests one at the next quiescent
    // point regardless of the interval.
    void requestAutosave();

    // The shell's timer drives this: applies deferred serialization requests and
    // evaluates the autosave interval against the quiescence gate. Serialised
    // against resetToNewProject()/save()/close() by serializationMutex_.
    [[nodiscard]] io::PortStatus tick (std::int64_t nowSeconds);

    // Story 22 (owner request 2026-12-15) + epic-1 retro A5 (F3/F4): reset to a
    // brand-new empty project. Two-phase on disk: the fresh project is staged
    // to the temp file, the superseded autosave is removed (a failed removal is
    // a refusal that changes nothing on disk), and only then is the temp renamed
    // over the project. Then the in-memory doc is replaced with its default
    // state, the bounded undo/redo history cleared and the relink report
    // dropped, so a relaunch can never restore the old project. The sample
    // library (index, blobs, names, tags) is untouched. Not undoable — a
    // lifecycle transition, like create/load. Refused with a reason when no
    // project is open, the open project is read-only, the stage/remove fails
    // (nothing on disk changed), or the final rename fails after the autosave
    // was removed (the previous project file is intact and is re-autosaved at
    // the next tick). The engine thread calls this (AD-3).
    [[nodiscard]] io::PortStatus resetToNewProject();

    [[nodiscard]] const Container::RelinkReport& relinkReport() const { return relinkReport_; }
    // Revision-based dirty tracking (see UndoStack::revision): undo/redo count.
    [[nodiscard]] bool hasUnsavedChanges() const { return isOpen_ && undo_.revision() != revisionAtLastWrite_; }

    // Story 28.1 (Epic 1 retro A14): the read-only save state for the chrome.
    // The ONE owner of the write/autosave policy is this controller (AD-24): it
    // publishes the state, the shell copies it into the transport state and the
    // view paints it - nothing else derives a save state. `docRevision` is the
    // engine frame's docRevision (the same undo_.revision() number taken on the
    // engine thread, safe to read from the message thread while the engine
    // runs): a revision still equal to the last write is saved/autosaved, a
    // different one is unsaved. Safe to call from any thread.
    enum class SaveState : std::uint8_t { closed, readOnly, saved, autosaved, unsaved };
    [[nodiscard]] SaveState saveState (std::int64_t docRevision) const;

    // Story 34 (D34-c): the autosave's logical path is a SIBLING of the project
    // file (same directory) — the project file's name plus the source path's
    // hash (no absolute paths ever enter the doc or the container; same-named
    // projects in different directories never share a slot).
    [[nodiscard]] static juce::String autosavePathFor (io::IPlatformServicesPort& services, const juce::String& projectLogicalPath);
    [[nodiscard]] juce::String autosavePathFor (const juce::String& projectLogicalPath) const;

    // Story 34 (D34-a/D34-b): the named projects store. The shell creates the
    // projects directory (the file port has no mkdir, the library-store
    // precedent). A project's name is its file stem: letters, digits, '-' and
    // '_', 1..32 characters, unique ignoring case.
    [[nodiscard]] static juce::String projectsDirectoryFor (io::IPlatformServicesPort& services);
    [[nodiscard]] static juce::String registryPathFor (io::IPlatformServicesPort& services);
    [[nodiscard]] static juce::String projectPathFor (io::IPlatformServicesPort& services, const juce::String& name);
    [[nodiscard]] static bool isValidProjectName (const juce::String& name, juce::String& outReason);
    [[nodiscard]] static juce::String nextDefaultProjectName (const std::vector<juce::String>& existing);
    // Enumerates the projects store: keeps '.gcp' entries that are files, sorted
    // case-insensitively. A missing directory is an empty list.
    [[nodiscard]] io::PortStatus listProjects (std::vector<juce::String>& outNames) const;
    // The open project's stem (empty when none is open).
    [[nodiscard]] const juce::String& projectName() const { return projectName_; }

    // The registry file <appData>/projects.json:
    // { "format": 1, "active": "<name>", "recent": ["<name>", ...] }.
    // activeProjectName() loads the registry once.
    [[nodiscard]] const juce::String& activeProjectName() const;

    // Story 34 (D34-h): move the legacy single project (and its autosave) into
    // the projects store as Project-1 on first launch. Idempotent; a failed
    // rename leaves the legacy files in place and reports the reason.
    [[nodiscard]] io::PortStatus migrateLegacyProject (const juce::String& legacyLogicalPath);

    // Story 34 (D34-f): create a named project in the store, written at once
    // (fresh container via stage+commit), then the in-memory default state;
    // registry active = name.
    [[nodiscard]] io::PortStatus createNamed (const juce::String& name, bool makeRegistryActive = true);

    // Story 34: remember a project as registry active/recent (the launch
    // fallback and any shell-side open path use this one entry point).
    void rememberProjectUsed (const juce::String& name);

    // Story 34 (D34-d): switch the open project to a named project in the
    // store, under serializationMutex_. The outgoing project is saved as an
    // AUTOSAVE (never an explicit save) when writable with unsaved changes;
    // its lock is released and the target opened with openOrRestore. On a
    // failure the previous project is re-opened so the user is never left with
    // nothing open, and the refusal is returned. The registry's active project
    // follows the switch.
    [[nodiscard]] io::PortStatus switchTo (const juce::String& name);
    // The path form the engine's projectOpen handler calls (D34-g): the same
    // switch body, without the name validation. A path inside the projects
    // store updates the registry.
    [[nodiscard]] io::PortStatus switchToPath (const juce::String& logicalPath);

    // Story 34.3: the open-project management operations, under
    // serializationMutex_. Rename writes the current state to the new path
    // (stage+commit), moves the autosave and the lock to the new name and
    // removes the old files; duplicate serialises the live doc + history to a
    // new path with the source left open (registry active unchanged); delete
    // refuses the open project (D34-e) and otherwise removes the project file,
    // its autosave and a stale lock, updating the registry.
    [[nodiscard]] io::PortStatus renameOpenProject (const juce::String& newName);
    [[nodiscard]] io::PortStatus duplicateOpenProject (const juce::String& newName);
    [[nodiscard]] io::PortStatus deleteProject (const juce::String& name);

    // AD-26: the app-scoped library index path and the blob store directory —
    // the two homes story 4's importer and the shells place their data (the
    // shell owns creating the directories; the file port has no mkdir). Static
    // forms mirror autosavePathFor: usable before any controller exists.
    [[nodiscard]] static juce::String libraryIndexPathFor (io::IPlatformServicesPort& services);
    [[nodiscard]] juce::String libraryIndexPath() const;
    [[nodiscard]] static juce::String libraryStoreDirectoryFor (io::IPlatformServicesPort& services);
    [[nodiscard]] juce::String libraryStoreDirectory() const;

    // Releases the lock (close the handle, then remove the lock file).
    [[nodiscard]] io::PortStatus close();

private:
    [[nodiscard]] io::PortStatus loadFrom (const juce::String& logicalPath, bool acquireLock);
    [[nodiscard]] io::PortStatus closeLocked();
    [[nodiscard]] io::PortStatus switchToPathLocked (const juce::String& logicalPath);
    // Callers hold serializationMutex_.
    [[nodiscard]] io::PortStatus saveTo (const juce::String& logicalPath, const juce::String& what);
    [[nodiscard]] io::PortStatus acquireLockFor (const juce::String& projectLogicalPath);
    void releaseLock();
    void resolveAssetsAndLog();
    void log (io::LogSeverity severity, const juce::String& message) const;

    // Story 34 registry helpers (under serializationMutex_ or message-thread
    // only): load once, stage+commit write, and remember a project as active.
    void loadRegistry() const;
    [[nodiscard]] io::PortStatus writeRegistry();
    void noteProjectUsed (const juce::String& name);
    [[nodiscard]] static juce::String legacyAutosavePathFor (io::IPlatformServicesPort& services, const juce::String& projectLogicalPath);
    [[nodiscard]] static juce::String stemForProjectPath (const juce::String& projectLogicalPath);

    // Epic-1 retro A5 (F3): serialises tick()/save()/resetToNewProject()/close()
    // across the engine thread (reset) and the message thread (tick). Non-RT
    // only — AD-3 forbids locks on the RT callback, not here. Nothing called
    // under it may wait for the engine or message thread (both log sinks and
    // the file adapters satisfy this today); the engine thread may stall for at
    // most one container write behind a tick autosave, and the message thread
    // for at most one reset's file work.
    std::mutex serializationMutex_;
    io::IFileAccessPort& fs_;
    io::IPlatformServicesPort& services_;
    ProjectDoc doc_;
    undo::UndoStack undo_ { doc_ };   // declared after doc_: the stack operates on it
    Container::RelinkReport relinkReport_;
    juce::String projectPath_;
    juce::String projectName_;
    juce::String lockPath_;
    io::FileHandle lockHandle_ = io::kInvalidFileHandle;
    bool isOpen_ = false;
    bool readOnly_ = false;
    std::int64_t lastAutosaveSeconds_ = 0;
    bool autosavePending_ = false;
    // Story 28.1: atomic because saveState() reads them from the message thread
    // while the engine thread writes them (save/reset); the values are the same
    // ones hasUnsavedChanges() always compared.
    std::atomic<std::int64_t> revisionAtLastWrite_ { 0 };
    std::atomic<bool> lastWriteWasAutosave_ { false };
    // Story 34: the registry mirror (mutable so activeProjectName() is const).
    mutable bool registryLoaded_ = false;
    mutable juce::String activeProject_;
    mutable std::vector<juce::String> recentProjects_;
};
} // namespace gc::core::project
