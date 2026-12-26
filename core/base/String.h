// Story 42 (Epic 3): a UTF-8 string value type with the method surface the
// trees use, replacing gc::String. Number text is pinned to the story-40
// vectors (tests/fixtures/epic3/text/formatting.tsv). Behavioural spec only.
#pragma once

#include <cstdint>
#include <cstdio>
#include <iosfwd>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace gc
{
class String
{
public:
    // --- construction ----------------------------------------------------
    String() = default;
    String (const char* utf8);
    String (const char* utf8, int byteLength);
    String (const wchar_t* wide);
    String (const std::string& utf8) : utf8_ (utf8) {}
    String (std::string_view utf8) : utf8_ (utf8) {}

    template <typename T,
              std::enable_if_t<std::is_integral_v<T> && ! std::is_same_v<std::decay_t<T>, char32_t>, int> = 0>
    String (T value)
        : utf8_ (integralToText (value))
    {
    }

    String (float value) : utf8_ (doubleToDefaultText (static_cast<double> (value))) {}
    String (double value) : utf8_ (doubleToDefaultText (value)) {}
    String (double value, int numberOfDecimalPlaces, bool useScientificNotation = false)
        : utf8_ (doubleToFixedText (value, numberOfDecimalPlaces, useScientificNotation))
    {
    }

    // --- statics ---------------------------------------------------------
    static String fromUTF8 (const char* utf8, int byteLength = -1);
    static String charToString (char32_t character);
    static String repeatedString (const String& stringToRepeat, int numberOfTimesToRepeat);
    static String toHexString (std::int64_t value);
    static String toHexString (std::uint64_t value);
    static String toHexString (int value);
    static String toHexString (const void* data, int sizeInBytes, int groupSize = 1);

    template <typename... Args>
    static String formatted (const char* format, const Args&... args)
    {
        const int needed = std::snprintf (nullptr, 0, format, args...);
        if (needed <= 0)
        {
            return String();
        }
        std::vector<char> buffer (static_cast<std::size_t> (needed) + 1, '\0');
        std::snprintf (buffer.data(), buffer.size(), format, args...);
        return String (std::string (buffer.data(), static_cast<std::size_t> (needed)));
    }

    // --- queries ---------------------------------------------------------
    bool isEmpty() const noexcept { return utf8_.empty(); }
    bool isNotEmpty() const noexcept { return ! utf8_.empty(); }

    int length() const;
    int getNumBytesAsUTF8() const noexcept { return static_cast<int> (utf8_.size()); }

    char32_t operator[] (int index) const;

    bool contains (const String& other, bool ignoreCase = false) const;
    bool containsIgnoreCase (const String& other) const { return contains (other, true); }
    bool containsChar (char32_t character) const { return indexOfChar (character) >= 0; }

    bool startsWith (const String& other, bool ignoreCase = false) const;
    bool startsWithIgnoreCase (const String& other) const { return startsWith (other, true); }
    bool startsWithChar (char32_t character) const;

    bool endsWith (const String& other, bool ignoreCase = false) const;
    bool endsWithIgnoreCase (const String& other) const { return endsWith (other, true); }
    bool endsWithChar (char32_t character) const;

    int indexOf (const String& other, int startIndex = 0, bool ignoreCase = false) const;
    int indexOfIgnoreCase (const String& other, int startIndex = 0) const { return indexOf (other, startIndex, true); }
    int indexOfChar (char32_t character, int startIndex = 0) const;
    int lastIndexOf (const String& other, bool ignoreCase = false) const;
    int lastIndexOfIgnoreCase (const String& other) const { return lastIndexOf (other, true); }
    int lastIndexOfChar (char32_t character) const;

    // --- slicing ---------------------------------------------------------
    String substring (int startIndex) const;
    String substring (int startIndex, int endIndex) const;
    String dropLastCharacters (int numberToDrop) const;
    String dropFirstCharacters (int numberToDrop) const;
    String getLastCharacters (int numberToKeep) const;

    String fromFirstOccurrenceOf (const String& substringToFind, bool includeSubStringInResult,
                                  bool ignoreCase) const;
    String fromLastOccurrenceOf (const String& substringToFind, bool includeSubStringInResult,
                                 bool ignoreCase) const;
    String upToFirstOccurrenceOf (const String& substringToFind, bool includeSubStringInResult,
                                  bool ignoreCase) const;
    String upToLastOccurrenceOf (const String& substringToFind, bool includeSubStringInResult,
                                 bool ignoreCase) const;

    // --- editing ---------------------------------------------------------
    String replace (const String& search, const String& replacement, bool ignoreCase = false) const;
    String replaceCharacter (char32_t characterToReplace, char32_t characterToInsert) const;
    String& append (const String& other);
    String& append (const char* utf8, int numBytes);
    String& append (const char* utf8);
    void clear() noexcept { utf8_.clear(); }

    String trim() const;
    String trimEnd() const;
    String toUpperCase() const;
    String toLowerCase() const;

    // --- comparison ------------------------------------------------------
    bool equalsIgnoreCase (const String& other) const;
    int compare (const String& other) const;
    int compareIgnoreCase (const String& other) const;

    bool operator== (const String& other) const noexcept { return utf8_ == other.utf8_; }
    bool operator!= (const String& other) const noexcept { return utf8_ != other.utf8_; }
    bool operator< (const String& other) const noexcept { return utf8_ < other.utf8_; }
    bool operator> (const String& other) const noexcept { return utf8_ > other.utf8_; }
    bool operator<= (const String& other) const noexcept { return utf8_ <= other.utf8_; }
    bool operator>= (const String& other) const noexcept { return utf8_ >= other.utf8_; }

    // --- parsing / conversion -------------------------------------------
    int toInt() const;
    std::int64_t toInt64() const;
    int getIntValue() const { return toInt(); }
    double getDoubleValue() const;

    const char* toRawUTF8() const noexcept { return utf8_.c_str(); }
    std::string toStdString() const { return utf8_; }
    const std::string& stdString() const noexcept { return utf8_; }

    int copyToUTF8 (char* dest, int bufferSize) const;
    const wchar_t* toWideCharPointer() const;

    // --- hashing ---------------------------------------------------------
    std::int64_t hashCode64() const;
    std::int32_t hashCode() const;

    // --- operators -------------------------------------------------------
    String& operator+= (const String& other) { utf8_ += other.utf8_; return *this; }
    String& operator+= (const char* utf8) { if (utf8 != nullptr) utf8_ += utf8; return *this; }
    String& operator+= (char c) { utf8_ += c; return *this; }

    // Internal helpers used by TextFormatter and friends.
    static std::string integerToText (std::int64_t value);
    static std::string unsignedToText (std::uint64_t value);

    template <typename T>
    static std::string integralToText (T value)
    {
        if constexpr (std::is_signed_v<T>)
        {
            return integerToText (static_cast<std::int64_t> (value));
        }
        else
        {
            return unsignedToText (static_cast<std::uint64_t> (value));
        }
    }
    static std::string doubleToDefaultText (double value);
    static std::string doubleToFixedText (double value, int decimalPlaces, bool scientific);

private:
    std::string utf8_;
    mutable std::vector<wchar_t> wideBuffer_;
};

// --- concatenation -------------------------------------------------------
String operator+ (const String& a, const String& b);
String operator+ (const String& a, const char* b);
String operator+ (const char* a, const String& b);
String operator+ (const String& a, const std::string& b);
String operator+ (const std::string& a, const String& b);
String operator+ (const String& a, char b);
String operator+ (char a, const String& b);
String operator+ (String&& a, const String& b);
String operator+ (String&& a, const char* b);

// --- literal comparisons -------------------------------------------------
inline bool operator== (const String& a, const char* b) { return a == String (b); }
inline bool operator!= (const String& a, const char* b) { return a != String (b); }
inline bool operator== (const char* a, const String& b) { return String (a) == b; }
inline bool operator!= (const char* a, const String& b) { return String (a) != b; }
inline bool operator< (const String& a, const char* b) { return a < String (b); }
inline bool operator< (const char* a, const String& b) { return String (a) < b; }

// --- stream-style appending ---------------------------------------------
String& operator<< (String& target, const String& value);
String&& operator<< (String&& target, const String& value);
String& operator<< (String& target, const char* value);
String&& operator<< (String&& target, const char* value);
String& operator<< (String& target, char value);
String&& operator<< (String&& target, char value);
String& operator<< (String& target, const std::string& value);
String&& operator<< (String&& target, const std::string& value);

template <typename T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
String& operator<< (String& target, T value)
{
    target += String (value);
    return target;
}

template <typename T, std::enable_if_t<std::is_floating_point_v<T>, int> = 0>
String& operator<< (String& target, T value)
{
    target += String (static_cast<double> (value));
    return target;
}

template <typename T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
String&& operator<< (String&& target, T value)
{
    target += String (value);
    return std::move (target);
}

template <typename T, std::enable_if_t<std::is_floating_point_v<T>, int> = 0>
String&& operator<< (String&& target, T value)
{
    target += String (static_cast<double> (value));
    return std::move (target);
}

std::ostream& operator<< (std::ostream& stream, const String& value);

// --- code-point iteration -------------------------------------------------
class StringIterator
{
public:
    StringIterator (const String* owner, int index) : owner_ (owner), index_ (index) {}

    char32_t operator*() const;
    StringIterator& operator++();
    StringIterator operator++ (int) { StringIterator copy (*this); ++(*this); return copy; }
    bool operator== (const StringIterator& other) const { return index_ == other.index_; }
    bool operator!= (const StringIterator& other) const { return index_ != other.index_; }

private:
    const String* owner_ = nullptr;
    int index_ = 0;
};

inline StringIterator begin (const String& value) { return StringIterator (&value, 0); }
inline StringIterator end (const String& value) { return StringIterator (&value, value.length()); }
} // namespace gc
