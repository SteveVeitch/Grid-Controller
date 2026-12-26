// Story 45 (Epic 3 P3): geometry value types (blueprint 1.2).
// Rectangle is named Rect and Line is named LineSeg (Win32 macro collisions).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace gc
{
template <typename T>
struct Point
{
    Point() = default;
    Point (T initialX, T initialY) noexcept : x (initialX), y (initialY) {}

    // Story 47: conversion between Point<int> and Point<float> (the panes mix them).
    template <typename U, std::enable_if_t<! std::is_same_v<U, T>, int> = 0>
    Point (const Point<U>& other) noexcept
        : x (static_cast<T> (other.x)), y (static_cast<T> (other.y))
    {
    }

    T getX() const noexcept { return x; }
    T getY() const noexcept { return y; }
    void setX (T newX) noexcept { x = newX; }
    void setY (T newY) noexcept { y = newY; }

    Point<int> toInt() const noexcept { return { static_cast<int> (x), static_cast<int> (y) }; }
    Point<float> toFloat() const noexcept { return { static_cast<float> (x), static_cast<float> (y) }; }

    Point translated (T dx, T dy) const noexcept { return { static_cast<T> (x + dx), static_cast<T> (y + dy) }; }

    float getDistanceFrom (Point other) const noexcept
    {
        const float dx = static_cast<float> (x) - static_cast<float> (other.x);
        const float dy = static_cast<float> (y) - static_cast<float> (other.y);
        return std::sqrt (dx * dx + dy * dy);
    }

    Point operator+ (Point other) const noexcept { return { static_cast<T> (x + other.x), static_cast<T> (y + other.y) }; }
    Point operator- (Point other) const noexcept { return { static_cast<T> (x - other.x), static_cast<T> (y - other.y) }; }

    bool operator== (Point other) const noexcept { return x == other.x && y == other.y; }
    bool operator!= (Point other) const noexcept { return ! (*this == other); }

    T x {}, y {};
};

template <typename T>
struct Rect
{
    Rect() = default;
    Rect (T initialX, T initialY, T initialWidth, T initialHeight) noexcept
        : x (initialX), y (initialY), w (initialWidth), h (initialHeight)
    {
    }

    static Rect fromXYWH (T x, T y, T w, T h) noexcept { return Rect (x, y, w, h); }

    T getX() const noexcept { return x; }
    T getY() const noexcept { return y; }
    T getWidth() const noexcept { return w; }
    T getHeight() const noexcept { return h; }
    T getRight() const noexcept { return static_cast<T> (x + w); }
    T getBottom() const noexcept { return static_cast<T> (y + h); }
    T getCentreX() const noexcept { return static_cast<T> (x + w / 2); }
    T getCentreY() const noexcept { return static_cast<T> (y + h / 2); }

    Point<T> getCentre() const noexcept { return { getCentreX(), getCentreY() }; }
    Point<T> getTopLeft() const noexcept { return { x, y }; }
    Point<T> getTopRight() const noexcept { return { getRight(), y }; }
    Point<T> getBottomLeft() const noexcept { return { x, getBottom() }; }
    Point<T> getBottomRight() const noexcept { return { getRight(), getBottom() }; }

    bool isEmpty() const noexcept { return w <= T (0) || h <= T (0); }

    bool contains (Point<T> p) const noexcept
    {
        return p.x >= x && p.x < getRight() && p.y >= y && p.y < getBottom();
    }

    bool contains (Rect other) const noexcept
    {
        return other.x >= x && other.getRight() <= getRight()
            && other.y >= y && other.getBottom() <= getBottom();
    }

    bool intersects (Rect other) const noexcept
    {
        return x < other.getRight() && other.x < getRight()
            && y < other.getBottom() && other.y < getBottom();
    }

    Rect getIntersection (Rect other) const noexcept
    {
        const T left = std::max (x, other.x);
        const T top = std::max (y, other.y);
        const T right = std::min (getRight(), other.getRight());
        const T bottom = std::min (getBottom(), other.getBottom());
        if (right <= left || bottom <= top)
        {
            return Rect();
        }
        return Rect (left, top, static_cast<T> (right - left), static_cast<T> (bottom - top));
    }

    Rect reduced (T amount) const noexcept
    {
        return Rect (static_cast<T> (x + amount), static_cast<T> (y + amount),
                     static_cast<T> (w - T (2) * amount), static_cast<T> (h - T (2) * amount));
    }

    Rect reduced (T dh, T dv) const noexcept
    {
        return Rect (static_cast<T> (x + dh), static_cast<T> (y + dv),
                     static_cast<T> (w - T (2) * dh), static_cast<T> (h - T (2) * dv));
    }

    Rect withTrimmedTop (T amount) const noexcept
    {
        return Rect (x, static_cast<T> (y + amount), w, static_cast<T> (h - amount));
    }
    Rect withTrimmedBottom (T amount) const noexcept
    {
        return Rect (x, y, w, static_cast<T> (h - amount));
    }
    Rect withTrimmedLeft (T amount) const noexcept
    {
        return Rect (static_cast<T> (x + amount), y, static_cast<T> (w - amount), h);
    }
    Rect withTrimmedRight (T amount) const noexcept
    {
        return Rect (x, y, static_cast<T> (w - amount), h);
    }

    Rect removeFromLeft (T amount) noexcept
    {
        const T take = std::min (amount, w);
        const Rect strip (x, y, take, h);
        x = static_cast<T> (x + take);
        w = static_cast<T> (w - take);
        return strip;
    }
    Rect removeFromTop (T amount) noexcept
    {
        const T take = std::min (amount, h);
        const Rect strip (x, y, w, take);
        y = static_cast<T> (y + take);
        h = static_cast<T> (h - take);
        return strip;
    }
    Rect removeFromRight (T amount) noexcept
    {
        const T take = std::min (amount, w);
        const Rect strip (static_cast<T> (x + w - take), y, take, h);
        w = static_cast<T> (w - take);
        return strip;
    }
    Rect removeFromBottom (T amount) noexcept
    {
        const T take = std::min (amount, h);
        const Rect strip (x, static_cast<T> (y + h - take), w, take);
        h = static_cast<T> (h - take);
        return strip;
    }

    Rect translated (T dx, T dy) const noexcept
    {
        return Rect (static_cast<T> (x + dx), static_cast<T> (y + dy), w, h);
    }

    Rect& translate (T dx, T dy) noexcept
    {
        x = static_cast<T> (x + dx);
        y = static_cast<T> (y + dy);
        return *this;
    }

    Rect withTop (T newTop) const noexcept
    {
        return Rect (x, newTop, w, static_cast<T> (getBottom() - newTop));
    }

    Rect withX (T newX) const noexcept { return Rect (newX, y, w, h); }
    Rect withY (T newY) const noexcept { return Rect (x, newY, w, h); }
    Rect withWidth (T newW) const noexcept { return Rect (x, y, newW, h); }
    Rect withHeight (T newH) const noexcept { return Rect (x, y, w, newH); }
    Rect withBottom (T newBottom) const noexcept { return Rect (x, y, w, static_cast<T> (newBottom - y)); }

    Rect withSizeKeepingCentre (T newW, T newH) const noexcept
    {
        return Rect (static_cast<T> (x + (w - newW) / 2), static_cast<T> (y + (h - newH) / 2), newW, newH);
    }

    void setWidth (T newW) noexcept { w = newW; }
    void setX (T newX) noexcept { x = newX; }
    void setY (T newY) noexcept { y = newY; }

    Rect<int> toInt() const noexcept { return { static_cast<int> (x), static_cast<int> (y), static_cast<int> (w), static_cast<int> (h) }; }
    Rect<float> toFloat() const noexcept { return { static_cast<float> (x), static_cast<float> (y), static_cast<float> (w), static_cast<float> (h) }; }

    bool operator== (Rect other) const noexcept { return x == other.x && y == other.y && w == other.w && h == other.h; }
    bool operator!= (Rect other) const noexcept { return ! (*this == other); }

    T x {}, y {}, w {}, h {};
};

template <typename T>
struct LineSeg
{
    LineSeg() = default;
    LineSeg (Point<T> startPoint, Point<T> endPoint) noexcept : start (startPoint), end (endPoint) {}

    Point<T> getStart() const noexcept { return start; }
    Point<T> getEnd() const noexcept { return end; }

    float getLength() const noexcept { return start.getDistanceFrom (end); }

    Point<T> start {}, end {};
};

using PointInt = Point<int>;
using PointFloat = Point<float>;
using LineSegFloat = LineSeg<float>;
}
