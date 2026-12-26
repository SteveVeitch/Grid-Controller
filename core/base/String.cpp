// Story 42 (Epic 3): gc::String implementation. Clean-room: written from the
// behavioural spec and the story-40 vectors, not from toolkit source.
#include "base/String.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ostream>
#include <utility>

namespace gc
{
namespace
{
    int decodeNext (const char* p, const char* end, char32_t& out)
    {
        const auto* u = reinterpret_cast<const unsigned char*> (p);
        const auto byte0 = u[0];
        if (byte0 < 0x80)
        {
            out = byte0;
            return 1;
        }
        int length = 0;
        char32_t value = 0;
        if ((byte0 & 0xe0) == 0xc0)
        {
            length = 2;
            value = byte0 & 0x1f;
        }
        else if ((byte0 & 0xf0) == 0xe0)
        {
            length = 3;
            value = byte0 & 0x0f;
        }
        else if ((byte0 & 0xf8) == 0xf0)
        {
            length = 4;
            value = byte0 & 0x07;
        }
        else
        {
            out = byte0;
            return 1;
        }
        if (p + length > end)
        {
            out = byte0;
            return 1;
        }
        for (int i = 1; i < length; ++i)
        {
            if ((u[i] & 0xc0) != 0x80)
            {
                out = byte0;
                return 1;
            }
            value = (value << 6) | (u[i] & 0x3f);
        }
        out = value;
        return length;
    }

    void appendCodePoint (std::string& out, char32_t cp)
    {
        const auto c = static_cast<std::uint32_t> (cp);
        if (c < 0x80)
        {
            out.push_back (static_cast<char> (c));
        }
        else if (c < 0x800)
        {
            out.push_back (static_cast<char> (0xc0 | (c >> 6)));
            out.push_back (static_cast<char> (0x80 | (c & 0x3f)));
        }
        else if (c < 0x10000)
        {
            out.push_back (static_cast<char> (0xe0 | (c >> 12)));
            out.push_back (static_cast<char> (0x80 | ((c >> 6) & 0x3f)));
            out.push_back (static_cast<char> (0x80 | (c & 0x3f)));
        }
        else
        {
            out.push_back (static_cast<char> (0xf0 | (c >> 18)));
            out.push_back (static_cast<char> (0x80 | ((c >> 12) & 0x3f)));
            out.push_back (static_cast<char> (0x80 | ((c >> 6) & 0x3f)));
            out.push_back (static_cast<char> (0x80 | (c & 0x3f)));
        }
    }

    std::string encodeCodePoint (char32_t cp)
    {
        std::string out;
        appendCodePoint (out, cp);
        return out;
    }

    int countCodePoints (const std::string& text)
    {
        int count = 0;
        const char* p = text.data();
        const char* end = p + text.size();
        while (p < end)
        {
            char32_t cp = 0;
            p += decodeNext (p, end, cp);
            ++count;
        }
        return count;
    }

    // Byte offset of the given code-point index (clamped to the text).
    int byteOffsetForCodePoint (const std::string& text, int codePointIndex)
    {
        if (codePointIndex <= 0)
        {
            return 0;
        }
        const char* begin = text.data();
        const char* p = begin;
        const char* end = begin + text.size();
        int index = 0;
        while (p < end && index < codePointIndex)
        {
            char32_t cp = 0;
            p += decodeNext (p, end, cp);
            ++index;
        }
        return static_cast<int> (p - begin);
    }

    int codePointIndexForByte (const std::string& text, int byteOffset)
    {
        if (byteOffset <= 0)
        {
            return 0;
        }
        const char* begin = text.data();
        const char* end = begin + text.size();
        const char* limit = begin + std::min<int> (byteOffset, static_cast<int> (text.size()));
        const char* p = begin;
        int index = 0;
        while (p < limit && p < end)
        {
            char32_t cp = 0;
            p += decodeNext (p, end, cp);
            ++index;
        }
        return index;
    }

    std::string asciiLower (const std::string& text)
    {
        std::string out = text;
        for (auto& c : out)
        {
            if (c >= 'A' && c <= 'Z')
            {
                c = static_cast<char> (c - 'A' + 'a');
            }
        }
        return out;
    }

    bool asciiEqualIgnoreCase (const char* a, const char* b, std::size_t length)
    {
        for (std::size_t i = 0; i < length; ++i)
        {
            char ca = a[i];
            char cb = b[i];
            if (ca >= 'A' && ca <= 'Z') ca = static_cast<char> (ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = static_cast<char> (cb - 'A' + 'a');
            if (ca != cb)
            {
                return false;
            }
        }
        return true;
    }


    std::string repeatText (const std::string& text, int times)
    {
        if (times <= 0 || text.empty())
        {
            return {};
        }
        std::string out;
        out.reserve (text.size() * static_cast<std::size_t> (times));
        for (int i = 0; i < times; ++i)
        {
            out += text;
        }
        return out;
    }
} // namespace

//==============================================================================
// Construction / statics
//==============================================================================

String::String (const char* utf8)
{
    if (utf8 != nullptr)
    {
        utf8_ = utf8;
    }
}

String::String (const char* utf8, int byteLength)
{
    if (utf8 != nullptr && byteLength > 0)
    {
        utf8_.assign (utf8, static_cast<std::size_t> (byteLength));
    }
}

String::String (const wchar_t* wide)
{
    if (wide == nullptr)
    {
        return;
    }
    if (sizeof (wchar_t) == 2)
    {
        // UTF-16 input (Windows wchar_t): join surrogate pairs.
        const auto* p = reinterpret_cast<const unsigned short*> (wide);
        while (*p != 0)
        {
            std::uint32_t cp = *p++;
            if (cp >= 0xd800u && cp <= 0xdbffu && *p >= 0xdc00u && *p <= 0xdfffu)
            {
                cp = 0x10000u + ((cp - 0xd800u) << 10) + (*p++ - 0xdc00u);
            }
            appendCodePoint (utf8_, static_cast<char32_t> (cp));
        }
    }
    else
    {
        for (const wchar_t* p = wide; *p != 0; ++p)
        {
            appendCodePoint (utf8_, static_cast<char32_t> (*p));
        }
    }
}

String String::fromUTF8 (const char* utf8, int byteLength)
{
    if (utf8 == nullptr)
    {
        return String();
    }
    if (byteLength < 0)
    {
        return String (utf8);
    }
    return String (std::string_view (utf8, static_cast<std::size_t> (byteLength)));
}

String String::charToString (char32_t character)
{
    return String (encodeCodePoint (character));
}

String String::repeatedString (const String& stringToRepeat, int numberOfTimesToRepeat)
{
    return String (repeatText (stringToRepeat.utf8_, numberOfTimesToRepeat));
}

std::string String::integerToText (std::int64_t value)
{
    char buffer[32];
    const auto result = std::to_chars (buffer, buffer + sizeof buffer, value);
    return std::string (buffer, result.ptr);
}

std::string String::unsignedToText (std::uint64_t value)
{
    char buffer[32];
    const auto result = std::to_chars (buffer, buffer + sizeof buffer, value);
    return std::string (buffer, result.ptr);
}

std::string String::doubleToDefaultText (double value)
{
    char buffer[64];
    const int written = std::snprintf (buffer, sizeof buffer, "%g", value);
    if (written <= 0)
    {
        return {};
    }
    return std::string (buffer, std::min<int> (written, static_cast<int> (sizeof buffer) - 1));
}

std::string String::doubleToFixedText (double value, int decimalPlaces, bool scientific)
{
    if (decimalPlaces <= 0)
    {
        return doubleToDefaultText (value);
    }
    char spec[16];
    std::snprintf (spec, sizeof spec, scientific ? "%%.%de" : "%%.%df", decimalPlaces);
    const int needed = std::snprintf (nullptr, 0, spec, value);
    if (needed <= 0)
    {
        return {};
    }
    std::vector<char> buffer (static_cast<std::size_t> (needed) + 1, '\0');
    std::snprintf (buffer.data(), buffer.size(), spec, value);
    std::string text (buffer.data(), static_cast<std::size_t> (needed));
    if (text.size() > 48)
    {
        text.resize (48);
    }
    return text;
}

String String::toHexString (std::uint64_t value)
{
    char buffer[32];
    const auto result = std::to_chars (buffer, buffer + sizeof buffer, value, 16);
    return String (std::string (buffer, result.ptr));
}

String String::toHexString (std::int64_t value)
{
    return toHexString (static_cast<std::uint64_t> (value));
}

String String::toHexString (int value)
{
    return toHexString (static_cast<std::uint64_t> (static_cast<std::int64_t> (value)));
}

String String::toHexString (const void* data, int sizeInBytes, int groupSize)
{
    if (data == nullptr || sizeInBytes <= 0)
    {
        return String();
    }
    if (groupSize <= 0)
    {
        groupSize = 1;
    }
    const auto* bytes = static_cast<const unsigned char*> (data);
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve (static_cast<std::size_t> (sizeInBytes) * 2 + static_cast<std::size_t> (sizeInBytes) / 2);
    for (int i = 0; i < sizeInBytes; ++i)
    {
        if (i > 0 && (i % groupSize) == 0)
        {
            out.push_back (' ');
        }
        out.push_back (digits[bytes[i] >> 4]);
        out.push_back (digits[bytes[i] & 0x0f]);
    }
    return String (out);
}

//==============================================================================
// Queries
//==============================================================================

int String::length() const
{
    return countCodePoints (utf8_);
}

char32_t String::operator[] (int index) const
{
    if (index < 0)
    {
        return 0;
    }
    const char* p = utf8_.data();
    const char* end = p + utf8_.size();
    int current = 0;
    while (p < end)
    {
        char32_t cp = 0;
        p += decodeNext (p, end, cp);
        if (current == index)
        {
            return cp;
        }
        ++current;
    }
    return 0;
}

bool String::contains (const String& other, bool ignoreCase) const
{
    return indexOf (other, 0, ignoreCase) >= 0;
}

int String::indexOf (const String& other, int startIndex, bool ignoreCase) const
{
    if (other.isEmpty())
    {
        const int len = length();
        return startIndex <= 0 ? 0 : (startIndex > len ? len : startIndex);
    }
    if (startIndex < 0)
    {
        startIndex = 0;
    }
    const int startByte = byteOffsetForCodePoint (utf8_, startIndex);
    if (startByte > static_cast<int> (utf8_.size()))
    {
        return -1;
    }
    std::size_t position = std::string::npos;
    if (ignoreCase)
    {
        const std::string haystack = asciiLower (utf8_);
        const std::string needle = asciiLower (other.utf8_);
        position = haystack.find (needle, static_cast<std::size_t> (startByte));
    }
    else
    {
        position = utf8_.find (other.utf8_, static_cast<std::size_t> (startByte));
    }
    if (position == std::string::npos)
    {
        return -1;
    }
    return codePointIndexForByte (utf8_, static_cast<int> (position));
}

int String::indexOfChar (char32_t character, int startIndex) const
{
    return indexOf (String (encodeCodePoint (character)), startIndex, false);
}

int String::lastIndexOf (const String& other, bool ignoreCase) const
{
    if (other.isEmpty())
    {
        return length();
    }
    std::size_t position = std::string::npos;
    if (ignoreCase)
    {
        position = asciiLower (utf8_).rfind (asciiLower (other.utf8_));
    }
    else
    {
        position = utf8_.rfind (other.utf8_);
    }
    if (position == std::string::npos)
    {
        return -1;
    }
    return codePointIndexForByte (utf8_, static_cast<int> (position));
}

int String::lastIndexOfChar (char32_t character) const
{
    return lastIndexOf (String (encodeCodePoint (character)), false);
}

bool String::startsWith (const String& other, bool ignoreCase) const
{
    if (other.utf8_.size() > utf8_.size())
    {
        return false;
    }
    if (ignoreCase)
    {
        return asciiEqualIgnoreCase (utf8_.data(), other.utf8_.data(), other.utf8_.size());
    }
    return utf8_.compare (0, other.utf8_.size(), other.utf8_) == 0;
}

bool String::startsWithChar (char32_t character) const
{
    const char32_t first = (*this)[0];
    return length() > 0 && first == character;
}

bool String::endsWith (const String& other, bool ignoreCase) const
{
    if (other.utf8_.size() > utf8_.size())
    {
        return false;
    }
    const std::size_t offset = utf8_.size() - other.utf8_.size();
    if (ignoreCase)
    {
        return asciiEqualIgnoreCase (utf8_.data() + offset, other.utf8_.data(), other.utf8_.size());
    }
    return utf8_.compare (offset, other.utf8_.size(), other.utf8_) == 0;
}

bool String::endsWithChar (char32_t character) const
{
    std::string encoded = encodeCodePoint (character);
    return utf8_.size() >= encoded.size()
           && utf8_.compare (utf8_.size() - encoded.size(), encoded.size(), encoded) == 0;
}

//==============================================================================
// Slicing
//==============================================================================

String String::substring (int startIndex) const
{
    return substring (startIndex, length());
}

String String::substring (int startIndex, int endIndex) const
{
    const int len = length();
    const int start = startIndex < 0 ? 0 : (startIndex > len ? len : startIndex);
    int end = endIndex < 0 ? 0 : (endIndex > len ? len : endIndex);
    if (end < start)
    {
        end = start;
    }
    const int startByte = byteOffsetForCodePoint (utf8_, start);
    const int endByte = byteOffsetForCodePoint (utf8_, end);
    return String (std::string_view (utf8_.data() + startByte, static_cast<std::size_t> (endByte - startByte)));
}

String String::dropLastCharacters (int numberToDrop) const
{
    return substring (0, length() - (numberToDrop > 0 ? numberToDrop : 0));
}

String String::dropFirstCharacters (int numberToDrop) const
{
    return substring (numberToDrop > 0 ? numberToDrop : 0);
}

String String::getLastCharacters (int numberToKeep) const
{
    const int len = length();
    const int keep = numberToKeep < 0 ? 0 : (numberToKeep > len ? len : numberToKeep);
    return substring (len - keep, len);
}

String String::fromFirstOccurrenceOf (const String& substringToFind, bool includeSubStringInResult,
                                      bool ignoreCase) const
{
    const int index = indexOf (substringToFind, 0, ignoreCase);
    if (index < 0)
    {
        return String();
    }
    return substring (includeSubStringInResult ? index : index + substringToFind.length());
}

String String::fromLastOccurrenceOf (const String& substringToFind, bool includeSubStringInResult,
                                     bool ignoreCase) const
{
    const int index = lastIndexOf (substringToFind, ignoreCase);
    if (index < 0)
    {
        return String();
    }
    return substring (includeSubStringInResult ? index : index + substringToFind.length());
}

String String::upToFirstOccurrenceOf (const String& substringToFind, bool includeSubStringInResult,
                                      bool ignoreCase) const
{
    const int index = indexOf (substringToFind, 0, ignoreCase);
    if (index < 0)
    {
        return *this;
    }
    return substring (0, includeSubStringInResult ? index + substringToFind.length() : index);
}

String String::upToLastOccurrenceOf (const String& substringToFind, bool includeSubStringInResult,
                                     bool ignoreCase) const
{
    const int index = lastIndexOf (substringToFind, ignoreCase);
    if (index < 0)
    {
        return *this;
    }
    return substring (0, includeSubStringInResult ? index + substringToFind.length() : index);
}

//==============================================================================
// Editing
//==============================================================================

String String::replace (const String& search, const String& replacement, bool ignoreCase) const
{
    if (search.isEmpty())
    {
        return *this;
    }
    const std::string haystack = ignoreCase ? asciiLower (utf8_) : utf8_;
    const std::string needle = ignoreCase ? asciiLower (search.utf8_) : search.utf8_;

    std::string out;
    out.reserve (utf8_.size());
    std::size_t position = 0;
    for (;;)
    {
        const std::size_t found = haystack.find (needle, position);
        if (found == std::string::npos)
        {
            out.append (utf8_, position, std::string::npos);
            break;
        }
        out.append (utf8_, position, found - position);
        out.append (replacement.utf8_);
        position = found + needle.size();
    }
    return String (out);
}

String String::replaceCharacter (char32_t characterToReplace, char32_t characterToInsert) const
{
    std::string out;
    out.reserve (utf8_.size());
    const char* p = utf8_.data();
    const char* end = p + utf8_.size();
    while (p < end)
    {
        char32_t cp = 0;
        p += decodeNext (p, end, cp);
        appendCodePoint (out, cp == characterToReplace ? characterToInsert : cp);
    }
    return String (out);
}

String& String::append (const String& other)
{
    utf8_ += other.utf8_;
    return *this;
}

String& String::append (const char* utf8, int numBytes)
{
    if (utf8 != nullptr && numBytes > 0)
    {
        utf8_.append (utf8, static_cast<std::size_t> (numBytes));
    }
    return *this;
}

String& String::append (const char* utf8)
{
    if (utf8 != nullptr)
    {
        utf8_ += utf8;
    }
    return *this;
}

String String::trim() const
{
    const char* begin = utf8_.data();
    const char* end = begin + utf8_.size();
    const char* p = begin;
    while (p < end)
    {
        char32_t cp = 0;
        const int step = decodeNext (p, end, cp);
        if (cp > 0x20)
        {
            break;
        }
        p += step;
    }
    const char* q = p;
    const char* lastGood = p;
    while (q < end)
    {
        char32_t cp = 0;
        const int step = decodeNext (q, end, cp);
        if (cp > 0x20)
        {
            lastGood = q + step;
        }
        q += step;
    }
    return String (std::string_view (p, static_cast<std::size_t> (lastGood - p)));
}

String String::trimEnd() const
{
    const char* begin = utf8_.data();
    const char* end = begin + utf8_.size();
    const char* p = begin;
    const char* lastGood = begin;
    while (p < end)
    {
        char32_t cp = 0;
        const int step = decodeNext (p, end, cp);
        if (cp > 0x20)
        {
            lastGood = p + step;
        }
        p += step;
    }
    return String (std::string_view (begin, static_cast<std::size_t> (lastGood - begin)));
}

String String::toUpperCase() const
{
    std::string out = utf8_;
    for (auto& c : out)
    {
        if (c >= 'a' && c <= 'z')
        {
            c = static_cast<char> (c - 'a' + 'A');
        }
    }
    return String (out);
}

String String::toLowerCase() const
{
    return String (asciiLower (utf8_));
}

//==============================================================================
// Comparison
//==============================================================================

bool String::equalsIgnoreCase (const String& other) const
{
    return utf8_.size() == other.utf8_.size()
           && asciiEqualIgnoreCase (utf8_.data(), other.utf8_.data(), utf8_.size());
}

int String::compare (const String& other) const
{
    return utf8_.compare (other.utf8_);
}

int String::compareIgnoreCase (const String& other) const
{
    return asciiLower (utf8_).compare (asciiLower (other.utf8_));
}

//==============================================================================
// Parsing / conversion
//==============================================================================

int String::toInt() const
{
    const std::int64_t value = toInt64();
    if (value > 2147483647LL)
    {
        return 2147483647;
    }
    if (value < -2147483648LL)
    {
        return -2147483648;
    }
    return static_cast<int> (value);
}

std::int64_t String::toInt64() const
{
    const char* p = utf8_.c_str();
    const char* end = p + utf8_.size();
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
    {
        ++p;
    }
    bool negative = false;
    if (p < end && (*p == '+' || *p == '-'))
    {
        negative = *p == '-';
        ++p;
    }
    std::uint64_t magnitude = 0;
    bool anyDigit = false;
    while (p < end && *p >= '0' && *p <= '9')
    {
        anyDigit = true;
        magnitude = magnitude * 10u + static_cast<std::uint64_t> (*p - '0');
        ++p;
    }
    if (! anyDigit)
    {
        return 0;
    }
    if (negative)
    {
        return -static_cast<std::int64_t> (magnitude);
    }
    return static_cast<std::int64_t> (magnitude);
}

double String::getDoubleValue() const
{
    char* endPointer = nullptr;
    const double value = std::strtod (utf8_.c_str(), &endPointer);
    if (endPointer == utf8_.c_str())
    {
        return 0.0;
    }
    return value;
}

int String::copyToUTF8 (char* dest, int bufferSize) const
{
    if (dest == nullptr || bufferSize <= 0)
    {
        return 0;
    }
    const std::size_t maxBytes = static_cast<std::size_t> (bufferSize - 1);
    const std::size_t count = std::min (utf8_.size(), maxBytes);
    if (count > 0)
    {
        std::memcpy (dest, utf8_.data(), count);
    }
    dest[count] = '\0';
    return static_cast<int> (count) + 1;
}

const wchar_t* String::toWideCharPointer() const
{
    static thread_local std::vector<wchar_t> buffer;
    buffer.clear();

    const char* p = utf8_.data();
    const char* end = p + utf8_.size();
    while (p < end)
    {
        char32_t cp = 0;
        p += decodeNext (p, end, cp);
        if (sizeof (wchar_t) == 2)
        {
            if (cp <= 0xffff)
            {
                buffer.push_back (static_cast<wchar_t> (cp));
            }
            else
            {
                const std::uint32_t value = static_cast<std::uint32_t> (cp) - 0x10000u;
                buffer.push_back (static_cast<wchar_t> (0xd800u + (value >> 10)));
                buffer.push_back (static_cast<wchar_t> (0xdc00u + (value & 0x3ffu)));
            }
        }
        else
        {
            buffer.push_back (static_cast<wchar_t> (cp));
        }
    }
    buffer.push_back (L'\0');
    return buffer.data();
}

//==============================================================================
// Hashing
//==============================================================================

std::int64_t String::hashCode64() const
{
    std::uint64_t hash = 0;
    const char* p = utf8_.data();
    const char* end = p + utf8_.size();
    while (p < end)
    {
        char32_t cp = 0;
        p += decodeNext (p, end, cp);
        hash = hash * 101u + static_cast<std::uint64_t> (cp);
    }
    return static_cast<std::int64_t> (hash);
}

std::int32_t String::hashCode() const
{
    std::uint32_t hash = 0;
    const char* p = utf8_.data();
    const char* end = p + utf8_.size();
    while (p < end)
    {
        char32_t cp = 0;
        p += decodeNext (p, end, cp);
        hash = hash * 31u + static_cast<std::uint32_t> (cp);
    }
    return static_cast<std::int32_t> (hash);
}

//==============================================================================
// Operators
//==============================================================================

String operator+ (const String& a, const String& b)
{
    String result (a);
    result += b;
    return result;
}

String operator+ (const String& a, const char* b)
{
    String result (a);
    result += b;
    return result;
}

String operator+ (const char* a, const String& b)
{
    String result (a);
    result += b;
    return result;
}

String operator+ (const String& a, const std::string& b)
{
    String result (a);
    result.append (b.data(), static_cast<int> (b.size()));
    return result;
}

String operator+ (const std::string& a, const String& b)
{
    String result (a);
    result += b;
    return result;
}

String operator+ (const String& a, char b)
{
    String result (a);
    result += b;
    return result;
}

String operator+ (char a, const String& b)
{
    String result;
    result += a;
    result += b;
    return result;
}

String operator+ (String&& a, const String& b)
{
    a += b;
    return std::move (a);
}

String operator+ (String&& a, const char* b)
{
    a += b;
    return std::move (a);
}

String& operator<< (String& target, const String& value)
{
    target += value;
    return target;
}

String&& operator<< (String&& target, const String& value)
{
    target += value;
    return std::move (target);
}

String& operator<< (String& target, const char* value)
{
    target += value;
    return target;
}

String&& operator<< (String&& target, const char* value)
{
    target += value;
    return std::move (target);
}

String& operator<< (String& target, char value)
{
    target += value;
    return target;
}

String&& operator<< (String&& target, char value)
{
    target += value;
    return std::move (target);
}

String& operator<< (String& target, const std::string& value)
{
    target.append (value.data(), static_cast<int> (value.size()));
    return target;
}

String&& operator<< (String&& target, const std::string& value)
{
    target.append (value.data(), static_cast<int> (value.size()));
    return std::move (target);
}

std::ostream& operator<< (std::ostream& stream, const String& value)
{
    stream.write (value.toRawUTF8(), static_cast<std::streamsize> (value.getNumBytesAsUTF8()));
    return stream;
}

//==============================================================================
// Code-point iterator
//==============================================================================

char32_t StringIterator::operator*() const
{
    return owner_ != nullptr ? (*owner_)[index_] : 0;
}

StringIterator& StringIterator::operator++()
{
    ++index_;
    return *this;
}
} // namespace gc
