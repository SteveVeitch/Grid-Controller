// Story 42 (Epic 3): an array of strings, replacing gc::StringArray.
#pragma once

#include "base/String.h"

#include <algorithm>
#include <initializer_list>
#include <utility>
#include <vector>

namespace gc
{
class StringArray
{
public:
    StringArray() = default;
    StringArray (std::initializer_list<String> items) : items_ (items) {}
    explicit StringArray (const std::vector<String>& items) : items_ (items) {}

    void add (const String& value) { items_.push_back (value); }
    void add (String&& value) { items_.push_back (std::move (value)); }

    void addArray (const StringArray& other) { items_.insert (items_.end(), other.items_.begin(), other.items_.end()); }

    void addArray (const String* items, int numItems)
    {
        for (int i = 0; i < numItems; ++i)
        {
            items_.push_back (items[i]);
        }
    }

    void addIfNotAlreadyThere (const String& value, bool ignoreCase = false)
    {
        if (! contains (value, ignoreCase))
        {
            add (value);
        }
    }

    static StringArray fromTokens (const String& stringToTokenise, const String& breakCharacters,
                                   const String& quoteCharacters);
    static StringArray fromLines (const String& stringToBreakUp);

    void addTokens (const String& text)
    {
        const int len = text.length();
        int index = 0;
        while (index < len)
        {
            while (index < len && text[index] <= 0x20)
            {
                ++index;
            }
            const int start = index;
            while (index < len && text[index] > 0x20)
            {
                ++index;
            }
            if (index > start)
            {
                add (text.substring (start, index));
            }
        }
    }

    void addLines (const String& text)
    {
        const int len = text.length();
        int start = 0;
        for (int index = 0; index <= len; ++index)
        {
            if (index == len || text[index] == '\n' || text[index] == '\r')
            {
                if (index > start)
                {
                    add (text.substring (start, index));
                }
                if (index < len && text[index] == '\r' && index + 1 < len && text[index + 1] == '\n')
                {
                    ++index;
                }
                start = index + 1;
            }
        }
    }

    bool contains (const String& value, bool ignoreCase = false) const
    {
        for (const auto& item : items_)
        {
            if (ignoreCase ? item.equalsIgnoreCase (value) : item == value)
            {
                return true;
            }
        }
        return false;
    }

    int indexOf (const String& value, bool ignoreCase = false) const
    {
        for (int i = 0; i < size(); ++i)
        {
            const auto& item = items_[static_cast<std::size_t> (i)];
            if (ignoreCase ? item.equalsIgnoreCase (value) : item == value)
            {
                return i;
            }
        }
        return -1;
    }

    void insert (int index, const String& value)
    {
        const int clamped = index < 0 ? 0 : (index > size() ? size() : index);
        items_.insert (items_.begin() + clamped, value);
    }

    void remove (int index)
    {
        if (index >= 0 && index < size())
        {
            items_.erase (items_.begin() + index);
        }
    }

    void removeString (const String& value, bool ignoreCase = false)
    {
        const int index = indexOf (value, ignoreCase);
        if (index >= 0)
        {
            remove (index);
        }
    }

    void removeEmptyStrings()
    {
        items_.erase (std::remove_if (items_.begin(), items_.end(),
                                      [] (const String& s) { return s.isEmpty(); }),
                      items_.end());
    }

    void trim()
    {
        for (auto& item : items_)
        {
            item = item.trim();
        }
    }

    void sort (bool ignoreCase = false)
    {
        std::stable_sort (items_.begin(), items_.end(),
                          [ignoreCase] (const String& a, const String& b)
                          {
                              const int result = ignoreCase ? a.compareIgnoreCase (b) : a.compare (b);
                              return result < 0;
                          });
    }

    String joinIntoString (const String& separator) const
    {
        String out;
        for (int i = 0; i < size(); ++i)
        {
            if (i > 0)
            {
                out += separator;
            }
            out += items_[static_cast<std::size_t> (i)];
        }
        return out;
    }

    String get (int index) const
    {
        if (index < 0 || index >= size())
        {
            return String();
        }
        return items_[static_cast<std::size_t> (index)];
    }

    String getUnchecked (int index) const { return items_[static_cast<std::size_t> (index)]; }
    const String& getReference (int index) const { return items_[static_cast<std::size_t> (index)]; }
    String& getReference (int index) { return items_[static_cast<std::size_t> (index)]; }
    const String& operator[] (int index) const { return items_[static_cast<std::size_t> (index)]; }
    String& operator[] (int index) { return items_[static_cast<std::size_t> (index)]; }

    void set (int index, const String& value)
    {
        if (index >= 0 && index < size())
        {
            items_[static_cast<std::size_t> (index)] = value;
        }
    }

    int size() const noexcept { return static_cast<int> (items_.size()); }
    int length() const noexcept { return size(); }
    bool isEmpty() const noexcept { return items_.empty(); }

    bool operator== (const StringArray& other) const { return items_ == other.items_; }
    bool operator!= (const StringArray& other) const { return ! (*this == other); }
    void clear() { items_.clear(); }
    void swapWith (StringArray& other) noexcept { items_.swap (other.items_); }

    std::vector<String>::iterator begin() noexcept { return items_.begin(); }
    std::vector<String>::iterator end() noexcept { return items_.end(); }
    std::vector<String>::const_iterator begin() const noexcept { return items_.begin(); }
    std::vector<String>::const_iterator end() const noexcept { return items_.end(); }

private:
    std::vector<String> items_;
};
} // namespace gc
