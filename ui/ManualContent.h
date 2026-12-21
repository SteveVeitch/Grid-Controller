#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace gc::ui::manual
{
//==============================================================================
// Story 23: the compiled user manual. The content is static data generated at
// build time from docs/manual/GridController-User-Manual.md by
// scripts/generate_manual.py (ManualContent.cpp - never committed); it carries
// no engine, doc, container or undo state and both shells render the same text.
//
// Block text keeps its **NAME** markup; runsFromMarkup is the ONE reader.
//==============================================================================
enum class BlockKind : unsigned char { paragraph, bullet, callout };

struct Block
{
    BlockKind kind;
    const char* text;          // never null; ASCII; **NAME** marks a painted control name
};

struct Section
{
    const char* title;
    const Block* blocks;
    std::size_t blockCount;
};

struct Chapter
{
    const char* title;         // "N. Title"
    const Section* sections;
    std::size_t sectionCount;
};

struct Content
{
    const Chapter* chapters;
    std::size_t chapterCount;
    const char* appVersion;    // the generator's --version (PROJECT_VERSION)
};

// Defined in the generated ManualContent.cpp.
const Content& content() noexcept;

// One styled run of a block's text. `bold` marks a **NAME** control label.
struct Run
{
    std::string_view text;
    bool bold;
};

// The ONE markup reader: ** toggles bold; an unbalanced marker (odd count) is
// returned literally as one plain run.
std::vector<Run> runsFromMarkup (std::string_view markup) noexcept;

// True when every byte is a printable ASCII byte (tab / LF allowed).
bool isAscii (std::string_view text) noexcept;

// The first chapter whose title contains `word` as a whole word; -1 = none.
int chapterIndexForWord (std::string_view word) noexcept;
} // namespace gc::ui::manual
