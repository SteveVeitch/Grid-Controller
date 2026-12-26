// Story 49 (Epic 3 P4, D49-e): the Android implementation of the shared
// gc::ui::PlatformPickers interface over the existing SAF intents
// (ACTION_OPEN_DOCUMENT, ACTION_OPEN_DOCUMENT_TREE, ACTION_CREATE_DOCUMENT).
// Every picker is callback-based and calls its callback exactly once on the
// UI thread; a cancelled picker returns an empty path or an empty array. The
// result bridges are the MainActivity onSaf*Picked natives, routed here by the
// shell.
#pragma once

#include "ui/PlatformPickers.h"
#include "ui/fw/FwMacros.h"

#include "base/String.h"
#include "base/StringArray.h"

namespace gc::shell::android
{
class AndroidPickers final : public gc::ui::PlatformPickers
{
public:
    AndroidPickers() = default;
    GC_DECLARE_NON_COPYABLE (AndroidPickers)

    void pickImportPaths (PathsDone done) override;
    void pickStemsFolder (PathDone done) override;
    void pickMixExportPath (PathDone done) override;
    void pickPatternExportPath (const gc::String& suggestedFileName, PathDone done) override;
    void pickPatternImportPath (PathDone done) override;

    // The JNI result entry points (MainActivity's onActivityResult bridges).
    void onSafPicked (bool tree, const gc::StringArray& uris);
    void onSafExportPicked (bool tree, const gc::String& uri);
    void onSafPatternPicked (bool create, const gc::String& uri);

private:
    PathsDone pendingImport_;
    PathDone pendingStems_;
    PathDone pendingMix_;
    PathDone pendingPatternSave_;
    PathDone pendingPatternLoad_;
};
} // namespace gc::shell::android
