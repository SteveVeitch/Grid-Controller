#include "base/StringArray.h"

#include <algorithm>

namespace gc
{
StringArray StringArray::fromLines (const String& stringToBreakUp)
{
    StringArray lines;
    lines.addLines (stringToBreakUp);
    return lines;
}

StringArray StringArray::fromTokens (const String& stringToTokenise, const String& breakCharacters,
                                     const String& quoteCharacters)
{
    StringArray tokens;
    const int len = stringToTokenise.length();
    int index = 0;
    while (index < len)
    {
        while (index < len)
        {
            bool isBreak = false;
            for (const char32_t breakChar : breakCharacters)
            {
                if (stringToTokenise[index] == breakChar)
                {
                    isBreak = true;
                    break;
                }
            }
            if (! isBreak)
            {
                break;
            }
            ++index;
        }
        if (index >= len)
        {
            break;
        }
        String token;
        bool quoteOpen = false;
        char32_t quoteChar = 0;
        while (index < len)
        {
            const char32_t c = stringToTokenise[index];
            if (quoteOpen)
            {
                if (c == quoteChar)
                {
                    quoteOpen = false;
                }
                else
                {
                    token.append (String::charToString (c));
                }
                ++index;
                continue;
            }
            bool isBreak = false;
            for (const char32_t breakChar : breakCharacters)
            {
                if (c == breakChar)
                {
                    isBreak = true;
                    break;
                }
            }
            if (isBreak)
            {
                break;
            }
            bool isQuote = false;
            for (const char32_t quoteCandidate : quoteCharacters)
            {
                if (c == quoteCandidate)
                {
                    isQuote = true;
                    quoteChar = quoteCandidate;
                    break;
                }
            }
            if (isQuote)
            {
                quoteOpen = true;
                ++index;
                continue;
            }
            token.append (String::charToString (c));
            ++index;
        }
        if (token.isNotEmpty())
        {
            tokens.add (token);
        }
    }
    return tokens;
}
} // namespace gc
