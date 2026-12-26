#include "base/Utf8.h"

namespace gc
{
bool isValidUtf8 (const void* data, std::size_t size) noexcept
{
    const auto* bytes = static_cast<const unsigned char*> (data);
    std::size_t i = 0;

    while (i < size)
    {
        const unsigned char b0 = bytes[i];

        if (b0 < 0x80)
        {
            ++i;
            continue;
        }

        if (b0 >= 0xC2 && b0 <= 0xDF)
        {
            if (i + 1 >= size)
                return false;
            const unsigned char b1 = bytes[i + 1];
            if (b1 < 0x80 || b1 > 0xBF)
                return false;
            i += 2;
            continue;
        }

        if (b0 >= 0xE0 && b0 <= 0xEF)
        {
            if (i + 2 >= size)
                return false;
            const unsigned char b1 = bytes[i + 1];
            const unsigned char b2 = bytes[i + 2];
            if (b2 < 0x80 || b2 > 0xBF)
                return false;

            if (b0 == 0xE0)
            {
                if (b1 < 0xA0 || b1 > 0xBF)
                    return false;
            }
            else if (b0 == 0xED)
            {
                if (b1 < 0x80 || b1 > 0x9F)
                    return false;
            }
            else if (b1 < 0x80 || b1 > 0xBF)
            {
                return false;
            }

            i += 3;
            continue;
        }

        if (b0 >= 0xF0 && b0 <= 0xF4)
        {
            if (i + 3 >= size)
                return false;
            const unsigned char b1 = bytes[i + 1];
            const unsigned char b2 = bytes[i + 2];
            const unsigned char b3 = bytes[i + 3];
            if (b2 < 0x80 || b2 > 0xBF || b3 < 0x80 || b3 > 0xBF)
                return false;

            if (b0 == 0xF0)
            {
                if (b1 < 0x90 || b1 > 0xBF)
                    return false;
            }
            else if (b0 == 0xF4)
            {
                if (b1 < 0x80 || b1 > 0x8F)
                    return false;
            }
            else if (b1 < 0x80 || b1 > 0xBF)
            {
                return false;
            }

            i += 4;
            continue;
        }

        return false;
    }

    return true;
}
} // namespace gc
