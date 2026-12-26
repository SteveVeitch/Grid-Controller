// Story 45 (Epic 3 P3): an offscreen ARGB8888 canvas the tests paint into and
// read back with getPixelAt (D45-e). A copyable value type that owns a Canvas.
#pragma once

#include "ui/fw/Canvas.h"
#include "ui/fw/Colour.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace gc
{
class Image
{
public:
    Image() = default;
    Image (int width, int height) { resize (width, height); }

    Image (const Image& other)
        : storage (other.storage), w (other.w), h (other.h)
    {
        backing.setTarget (storage.empty() ? nullptr : storage.data(), w, h);
    }

    Image& operator= (const Image& other)
    {
        if (this != &other)
        {
            storage = other.storage;
            w = other.w;
            h = other.h;
            backing.setTarget (storage.empty() ? nullptr : storage.data(), w, h);
        }
        return *this;
    }

    void resize (int width, int height)
    {
        w = width > 0 ? width : 0;
        h = height > 0 ? height : 0;
        storage.assign (static_cast<std::size_t> (w) * static_cast<std::size_t> (h), 0u);
        backing.setTarget (storage.empty() ? nullptr : storage.data(), w, h);
    }

    int getWidth() const noexcept { return w; }
    int getHeight() const noexcept { return h; }

    Colour getPixelAt (int x, int y) const noexcept
    {
        if (x < 0 || y < 0 || x >= w || y >= h)
        {
            return Colour();
        }
        return Colour (storage[static_cast<std::size_t> (y) * static_cast<std::size_t> (w) + static_cast<std::size_t> (x)]);
    }

    void setPixelAt (int x, int y, Colour colour) noexcept
    {
        if (x < 0 || y < 0 || x >= w || y >= h)
        {
            return;
        }
        storage[static_cast<std::size_t> (y) * static_cast<std::size_t> (w) + static_cast<std::size_t> (x)] = colour.getARGB();
    }

    void clear (Colour colour = Colour()) noexcept
    {
        std::fill (storage.begin(), storage.end(), colour.getARGB());
    }

    Canvas& canvas() noexcept { return backing; }
    const Canvas& canvas() const noexcept { return backing; }

    const std::uint32_t* pixels() const noexcept { return storage.empty() ? nullptr : storage.data(); }

private:
    std::vector<std::uint32_t> storage;
    int w = 0;
    int h = 0;
    Canvas backing;
};
}
