#include "ui/ManualContent.h"

namespace gc::ui::manual
{
namespace
{
bool isWordChar (char c) noexcept
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
} // namespace

std::vector<Run> runsFromMarkup (std::string_view markup) noexcept
{
    std::vector<Run> runs;

    std::size_t markers = 0;
    for (std::size_t i = 0; i + 1 < markup.size(); ++i)
        if (markup[i] == '*' && markup[i + 1] == '*')
        {
            ++markers;
            ++i;
        }

    if (markers == 0 || markers % 2 != 0)
    {
        // Plain text, or an unbalanced marker rendered literally (the
        // generator refuses an unbalanced marker in the master).
        runs.push_back ({ markup, false });
        return runs;
    }

    bool bold = false;
    std::size_t start = 0;
    for (std::size_t i = 0; i + 1 < markup.size(); ++i)
    {
        if (markup[i] == '*' && markup[i + 1] == '*')
        {
            if (i > start)
                runs.push_back ({ markup.substr (start, i - start), bold });
            bold = ! bold;
            i += 1;
            start = i + 1;
        }
    }
    if (start < markup.size())
        runs.push_back ({ markup.substr (start), bold });
    return runs;
}

bool isAscii (std::string_view text) noexcept
{
    for (const char c : text)
    {
        const unsigned char byte = (unsigned char) c;
        if (byte == '\t' || byte == '\n')
            continue;
        if (byte < 0x20 || byte > 0x7e)
            return false;
    }
    return true;
}

int chapterIndexForWord (std::string_view word) noexcept
{
    if (word.empty())
        return -1;

    const auto& all = content();
    for (std::size_t i = 0; i < all.chapterCount; ++i)
    {
        const std::string_view title (all.chapters[i].title);
        std::size_t pos = 0;
        while ((pos = title.find (word, pos)) != std::string_view::npos)
        {
            const bool leftOk = pos == 0 || ! isWordChar (title[pos - 1]);
            const std::size_t end = pos + word.size();
            const bool rightOk = end >= title.size() || ! isWordChar (title[end]);
            if (leftOk && rightOk)
                return (int) i;
            pos += 1;
        }
    }
    return -1;
}
} // namespace gc::ui::manual
