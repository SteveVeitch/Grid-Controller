#pragma once

// DocCommands.h - the ONE entry point for the project-doc command classes
// (stories 3..20). The commands themselves live in per-domain headers under
// core/undo/ (Epic 1 retro A11, story 26.2); this umbrella includes them all so
// every existing `#include "undo/DocCommands.h"` keeps working, and it carries
// the persisted-history factory makeCommandPairFromRecord (its per-op records
// live in DocCommandFactory.h/.cpp since story 26.3).

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "undo/DocCommandsSupport.h"
#include "undo/DocCommandsTransport.h"
#include "undo/DocCommandsPattern.h"
#include "undo/DocCommandsRecord.h"
#include "undo/DocCommandsMixer.h"
#include "undo/DocCommandsTrack.h"
#include "undo/DocCommandsLibrary.h"
#include "undo/DocCommandsProgram.h"
#include "undo/DocCommandsClip.h"
#include "undo/DocCommandsRegion.h"

// The persisted-history factory (the per-op record rebuilders and the op
// table) lives in DocCommandFactory.h / .cpp (Epic 1 retro A11, story 26.3).
#include "undo/DocCommandFactory.h"
