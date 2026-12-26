// Story 42 (Epic 3): a simple value-semantic array, replacing the toolkit array
// for the core's own uses (its var arrays stay until story 43).
#pragma once

#include <algorithm>
#include <initializer_list>
#include <utility>
#include <vector>
#include "base/Math.h"

namespace gc
{
template <typename T>
class Array
{
public:
    Array() = default;
    Array (std::initializer_list<T> items) : items_ (items) {}
    explicit Array (const std::vector<T>& items) : items_ (items) {}

    void add (const T& value) { items_.push_back (value); }
    void add (T&& value) { items_.push_back (std::move (value)); }

    void addArray (const Array& other) { items_.insert (items_.end(), other.items_.begin(), other.items_.end()); }

    void addArray (const T* items, int numItems)
    {
        for (int i = 0; i < numItems; ++i)
        {
            items_.push_back (items[i]);
        }
    }

    void addIfNotAlreadyThere (const T& value)
    {
        if (! contains (value))
        {
            add (value);
        }
    }

    void insert (int index, const T& value)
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

    void removeRange (int startIndex, int numberToRemove)
    {
        const int start = startIndex < 0 ? 0 : (startIndex > size() ? size() : startIndex);
        const int count = numberToRemove < 0 ? 0 : gc::minOf (numberToRemove, size() - start);
        if (count > 0)
        {
            items_.erase (items_.begin() + start, items_.begin() + start + count);
        }
    }

    void removeAllInstancesOf (const T& value)
    {
        items_.erase (std::remove (items_.begin(), items_.end(), value), items_.end());
    }

    T get (int index) const
    {
        if (index < 0 || index >= size())
        {
            return T {};
        }
        return items_[static_cast<std::size_t> (index)];
    }

    T getUnchecked (int index) const { return items_[static_cast<std::size_t> (index)]; }

    const T& getReference (int index) const { return items_[static_cast<std::size_t> (index)]; }
    T& getReference (int index) { return items_[static_cast<std::size_t> (index)]; }

    T& operator[] (int index) { return items_[static_cast<std::size_t> (index)]; }
    const T& operator[] (int index) const { return items_[static_cast<std::size_t> (index)]; }

    void set (int index, const T& newValue)
    {
        if (index >= 0 && index < size())
        {
            items_[static_cast<std::size_t> (index)] = newValue;
        }
    }

    bool contains (const T& value) const
    {
        return std::find (items_.begin(), items_.end(), value) != items_.end();
    }

    int indexOf (const T& value) const
    {
        for (int i = 0; i < size(); ++i)
        {
            if (items_[static_cast<std::size_t> (i)] == value)
            {
                return i;
            }
        }
        return -1;
    }

    int size() const noexcept { return static_cast<int> (items_.size()); }
    int length() const noexcept { return size(); }
    bool isEmpty() const noexcept { return items_.empty(); }

    void clear() { items_.clear(); }
    void clearQuick() { items_.clear(); }
    void reserve (int capacity) { items_.reserve (static_cast<std::size_t> (capacity > 0 ? capacity : 0)); }

    void swapWith (Array& other) noexcept { items_.swap (other.items_); }

    template <typename Comparator>
    void sort (Comparator comparator)
    {
        std::stable_sort (items_.begin(), items_.end(), comparator);
    }

    typename std::vector<T>::iterator begin() noexcept { return items_.begin(); }
    typename std::vector<T>::iterator end() noexcept { return items_.end(); }
    typename std::vector<T>::const_iterator begin() const noexcept { return items_.begin(); }
    typename std::vector<T>::const_iterator end() const noexcept { return items_.end(); }

private:
    std::vector<T> items_;
};
} // namespace gc
