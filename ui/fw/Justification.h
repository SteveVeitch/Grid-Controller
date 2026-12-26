// Story 45 (Epic 3 P3): text justification constants (blueprint 1.2).
#pragma once

namespace gc
{
class Justification
{
public:
    enum Flags
    {
        left = 1,
        right = 2,
        horizontallyCentred = 4,
        top = 8,
        bottom = 16,
        verticallyCentred = 32
    };

    Justification (int initialFlags = 0) noexcept : flags (initialFlags) {}

    int getFlags() const noexcept { return flags; }
    bool testFlags (int flagMask) const noexcept { return (flags & flagMask) != 0; }

    static const Justification centred;
    static const Justification centredLeft;
    static const Justification centredRight;
    static const Justification topLeft;
    static const Justification topRight;
    static const Justification bottomLeft;
    static const Justification bottomRight;

private:
    int flags = 0;
};

inline const Justification Justification::centred (horizontallyCentred | verticallyCentred);
inline const Justification Justification::centredLeft (left | verticallyCentred);
inline const Justification Justification::centredRight (right | verticallyCentred);
inline const Justification Justification::topLeft (left | top);
inline const Justification Justification::topRight (right | top);
inline const Justification Justification::bottomLeft (left | bottom);
inline const Justification Justification::bottomRight (right | bottom);
}
