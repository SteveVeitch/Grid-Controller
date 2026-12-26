// Story 45 (Epic 3 P3): an ARGB colour value type (blueprint 1.2).
#pragma once

#include <cstdint>

namespace gc
{
class Colour
{
public:
    Colour() noexcept = default;

    explicit Colour (std::uint32_t argbValue) noexcept : argb (argbValue) {}

    Colour (std::uint8_t red, std::uint8_t green, std::uint8_t blue, std::uint8_t alpha = 255) noexcept
        : argb ((static_cast<std::uint32_t> (alpha) << 24)
                | (static_cast<std::uint32_t> (red) << 16)
                | (static_cast<std::uint32_t> (green) << 8)
                | static_cast<std::uint32_t> (blue))
    {
    }

    std::uint32_t getARGB() const noexcept { return argb; }

    std::uint8_t getAlpha() const noexcept { return static_cast<std::uint8_t> ((argb >> 24) & 0xFFu); }
    std::uint8_t getRed() const noexcept { return static_cast<std::uint8_t> ((argb >> 16) & 0xFFu); }
    std::uint8_t getGreen() const noexcept { return static_cast<std::uint8_t> ((argb >> 8) & 0xFFu); }
    std::uint8_t getBlue() const noexcept { return static_cast<std::uint8_t> (argb & 0xFFu); }

    bool isOpaque() const noexcept { return getAlpha() == 255; }
    bool isTransparent() const noexcept { return getAlpha() == 0; }

    Colour withAlpha (std::uint8_t newAlpha) const noexcept
    {
        return Colour ((argb & 0x00FFFFFFu) | (static_cast<std::uint32_t> (newAlpha) << 24));
    }

    // Clamps to 0..1 and rounds half up (a * 255 + 0.5) - pinned in the story-45 tests.
    Colour withAlpha (float newAlpha) const noexcept
    {
        const float clamped = newAlpha < 0.0f ? 0.0f : (newAlpha > 1.0f ? 1.0f : newAlpha);
        const int scaled = static_cast<int> (clamped * 255.0f + 0.5f);
        return withAlpha (static_cast<std::uint8_t> (scaled));
    }

    // Luminance 0..255 with the integer 299/587/114 weights; contrasting overlays black
    // on light colours and white on dark ones by amount 0..1.
    int luminance() const noexcept
    {
        return (299 * getRed() + 587 * getGreen() + 114 * getBlue() + 500) / 1000;
    }

    Colour contrasting (float amount = 0.5f) const noexcept
    {
        const bool dark = luminance() < 128;
        const float clamped = amount < 0.0f ? 0.0f : (amount > 1.0f ? 1.0f : amount);
        const int a = static_cast<int> (clamped * 255.0f + 0.5f);
        const int target = dark ? 255 : 0;
        const auto mix = [a, target] (int c) { return (target * a + c * (255 - a)) / 255; };
        return Colour (static_cast<std::uint8_t> (mix (getRed())),
                       static_cast<std::uint8_t> (mix (getGreen())),
                       static_cast<std::uint8_t> (mix (getBlue())),
                       getAlpha());
    }

    // Picks whichever of colour1 / colour2 contrasts more with the other.
    static Colour contrasting (Colour colour1, Colour colour2) noexcept
    {
        const int lum1 = colour1.luminance();
        const int lum2 = colour2.luminance();
        if (lum1 - lum2 >= 64 || lum2 - lum1 >= 64)
        {
            return colour2;
        }
        return lum1 >= 128 ? Colour (0xFF000000u) : Colour (0xFFFFFFFFu);
    }

    bool operator== (const Colour& other) const noexcept { return argb == other.argb; }
    bool operator!= (const Colour& other) const noexcept { return argb != other.argb; }

private:
    std::uint32_t argb = 0x00000000u;
};
}
