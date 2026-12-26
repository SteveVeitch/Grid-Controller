// Story 42 (Epic 3): the core's own small math helpers, replacing the toolkit's
// juce::jlimit / juce::jmin / juce::jmax / juce::MathConstants /
// juce::ignoreUnused. Behavioural spec only; no toolkit source was consulted
// beyond the pre-cutover fixtures.
#pragma once

namespace gc
{
template <typename T>
constexpr T clamp (T low, T high, T value)
{
    return value < low ? low : (value > high ? high : value);
}

template <typename T>
constexpr T minOf (T a, T b)
{
    return a < b ? a : b;
}

template <typename T>
constexpr T minOf (T a, T b, T c)
{
    return minOf (minOf (a, b), c);
}

template <typename T>
constexpr T maxOf (T a, T b)
{
    return a > b ? a : b;
}

template <typename T>
constexpr T maxOf (T a, T b, T c)
{
    return maxOf (maxOf (a, b), c);
}

// Variadic no-op that marks parameters as used (same call shape as the toolkit
// helper it replaces).
template <typename... Args>
constexpr void ignoreUnused (Args&&...) noexcept
{
}

template <typename T>
struct MathConstants
{
    static constexpr T pi = static_cast<T> (3.14159265358979323846);
    static constexpr T twoPi = static_cast<T> (6.28318530717958647692);
    static constexpr T halfPi = static_cast<T> (1.57079632679489661923);
    static constexpr T euler = static_cast<T> (2.71828182845904523536);
    static constexpr T sqrt2 = static_cast<T> (1.41421356237309504880);
};
} // namespace gc
