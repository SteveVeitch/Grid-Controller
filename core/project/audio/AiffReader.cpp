#include "project/audio/AiffReader.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace gc
{
namespace
{
std::uint16_t readU16Be (const std::uint8_t* p) noexcept
{
    return static_cast<std::uint16_t> ((static_cast<unsigned> (p[0]) << 8)
                                       | static_cast<unsigned> (p[1]));
}

std::uint16_t readU16Le (const std::uint8_t* p) noexcept
{
    return static_cast<std::uint16_t> (static_cast<unsigned> (p[0])
                                       | (static_cast<unsigned> (p[1]) << 8));
}

std::uint32_t readU32Be (const std::uint8_t* p) noexcept
{
    return (static_cast<std::uint32_t> (p[0]) << 24)
         | (static_cast<std::uint32_t> (p[1]) << 16)
         | (static_cast<std::uint32_t> (p[2]) << 8)
         | static_cast<std::uint32_t> (p[3]);
}

std::uint32_t readU32Le (const std::uint8_t* p) noexcept
{
    return static_cast<std::uint32_t> (p[0])
         | (static_cast<std::uint32_t> (p[1]) << 8)
         | (static_cast<std::uint32_t> (p[2]) << 16)
         | (static_cast<std::uint32_t> (p[3]) << 24);
}

std::uint64_t readU64Be (const std::uint8_t* p) noexcept
{
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i)
        value = (value << 8) | static_cast<std::uint64_t> (p[i]);
    return value;
}

bool tagEquals (const std::uint8_t* p, const char* tag) noexcept
{
    return std::memcmp (p, tag, 4) == 0;
}

class AiffReader final : public AudioReader
{
public:
    AiffReader (const std::uint8_t* bytes, std::size_t size, std::size_t dataOffset,
                unsigned int channels, double rate, unsigned int bits,
                unsigned int bytesPerFrame, bool isFloat, bool littleEndian)
        : bytes_ (bytes), size_ (size), dataOffset_ (dataOffset),
          bytesPerFrame_ (bytesPerFrame), bytesPerSample_ (bits / 8),
          isFloat_ (isFloat), littleEndian_ (littleEndian)
    {
        numChannels = channels;
        sampleRate = rate;
        bitsPerSample = bits;
    }

    bool read (float* const* destChannels, int numDestChannels,
               std::int64_t startSample, int numSamples) override
    {
        if (destChannels == nullptr || numDestChannels <= 0 || numSamples <= 0)
            return true;

        for (int ch = 0; ch < numDestChannels; ++ch)
        {
            float* out = destChannels[ch];
            if (out == nullptr)
                continue;

            const unsigned int sourceChannel = (numChannels == 0)
                                                   ? 0u
                                                   : static_cast<unsigned int> (
                                                         (ch < static_cast<int> (numChannels)) ? ch : (static_cast<int> (numChannels) - 1));
            for (int i = 0; i < numSamples; ++i)
            {
                const std::int64_t frame = startSample + i;
                if (frame < 0 || frame >= lengthInSamples)
                {
                    out[i] = 0.0f;
                    continue;
                }

                const std::size_t offset = dataOffset_
                                         + static_cast<std::size_t> (frame) * bytesPerFrame_
                                         + static_cast<std::size_t> (sourceChannel) * bytesPerSample_;
                if (offset > size_ || size_ - offset < bytesPerSample_)
                {
                    out[i] = 0.0f;
                    continue;
                }
                out[i] = decodeSample (bytes_ + offset);
            }
        }
        return true;
    }

private:
    float decodeSample (const std::uint8_t* p) const noexcept
    {
        if (isFloat_)
        {
            if (bitsPerSample == 32)
            {
                const std::uint32_t raw = readU32Be (p);
                float value = 0.0f;
                std::memcpy (&value, &raw, sizeof value);
                return value;
            }

            const std::uint64_t raw = readU64Be (p);
            double value = 0.0;
            std::memcpy (&value, &raw, sizeof value);
            return static_cast<float> (value);
        }

        if (bitsPerSample == 8)
        {
            const int value = static_cast<int> (static_cast<std::int8_t> (p[0]));
            return static_cast<float> (static_cast<double> (value) / 128.0);
        }

        const auto read16 = [this] (const std::uint8_t* q) { return littleEndian_ ? readU16Le (q) : readU16Be (q); };
        const auto read32 = [this] (const std::uint8_t* q) { return littleEndian_ ? readU32Le (q) : readU32Be (q); };

        if (bitsPerSample == 16)
        {
            const std::int16_t value = static_cast<std::int16_t> (read16 (p));
            return static_cast<float> (static_cast<double> (value) / 32768.0);
        }
        if (bitsPerSample == 24)
        {
            const std::uint32_t raw = littleEndian_
                                          ? (static_cast<std::uint32_t> (p[0])
                                             | (static_cast<std::uint32_t> (p[1]) << 8)
                                             | (static_cast<std::uint32_t> (p[2]) << 16))
                                          : ((static_cast<std::uint32_t> (p[0]) << 16)
                                             | (static_cast<std::uint32_t> (p[1]) << 8)
                                             | static_cast<std::uint32_t> (p[2]));
            std::int32_t value = static_cast<std::int32_t> (raw);
            if ((value & 0x800000) != 0)
                value = static_cast<std::int32_t> (static_cast<std::uint32_t> (value) | 0xFF000000u);
            return static_cast<float> (static_cast<double> (value) / 8388608.0);
        }

        // 32-bit PCM
        const std::uint32_t raw = read32 (p);
        std::int32_t value = 0;
        std::memcpy (&value, &raw, sizeof value);
        return static_cast<float> (static_cast<double> (value) / 2147483648.0);
    }

    const std::uint8_t* bytes_ = nullptr;
    std::size_t size_ = 0;
    std::size_t dataOffset_ = 0;
    unsigned int bytesPerFrame_ = 0;
    unsigned int bytesPerSample_ = 0;
    bool isFloat_ = false;
    bool littleEndian_ = false;
};
} // namespace

std::unique_ptr<AudioReader> makeAiffReader (const char* data, std::size_t size)
{
    if (data == nullptr || size < 12)
        return nullptr;

    const auto* bytes = reinterpret_cast<const std::uint8_t*> (data);
    if (! tagEquals (bytes, "FORM"))
        return nullptr;
    if (! tagEquals (bytes + 8, "AIFF") && ! tagEquals (bytes + 8, "AIFC"))
        return nullptr;

    const std::uint32_t formLength = readU32Be (bytes + 4);
    if (formLength < 4)
        return nullptr;

    std::size_t end = size;
    const std::uint64_t declaredEnd = 8ull + static_cast<std::uint64_t> (formLength);
    if (declaredEnd < static_cast<std::uint64_t> (end))
        end = static_cast<std::size_t> (declaredEnd);

    bool hasComm = false;
    bool hasSsnd = false;
    bool commInvalid = false;
    unsigned int channels = 0;
    std::uint32_t frames = 0;
    unsigned int bits = 0;
    std::int64_t rateInt = 0;
    bool isFloat = false;
    bool littleEndian = false;
    std::size_t dataOffset = 0;
    std::int64_t lengthInSamples = 0;

    std::size_t pos = 12;
    while (pos + 8 <= end)
    {
        const std::uint8_t* tag = bytes + pos;
        const std::uint32_t length = readU32Be (bytes + pos + 4);
        const std::size_t payload = pos + 8;

        if (tagEquals (tag, "COMM"))
        {
            if (payload + static_cast<std::size_t> (length) > end || length < 18)
            {
                commInvalid = true;
                break;
            }

            const std::uint8_t* comm = bytes + payload;
            channels = readU16Be (comm);
            frames = readU32Be (comm + 2);
            bits = readU16Be (comm + 6);

            const std::uint8_t* rateBytes = comm + 8;
            bool rateOk = (rateBytes[0] & 0x80u) == 0;
            rateOk = rateOk && rateBytes[0] >= 0x3E && rateBytes[0] <= 0x40;
            if (rateBytes[0] == 0x40 && rateBytes[1] > 0x1C)
                rateOk = false;
            if (! rateOk)
            {
                commInvalid = true;
                break;
            }

            const int exponent = (static_cast<int> (rateBytes[0] & 0x7Fu) << 8) | static_cast<int> (rateBytes[1]);
            const std::uint64_t mantissa = readU64Be (rateBytes + 2);
            const double rate = std::ldexp (static_cast<double> (mantissa),
                                            exponent - 16383 - 63);
            rateInt = static_cast<std::int64_t> (rate);
            if (rateInt <= 0)
            {
                commInvalid = true;
                break;
            }

            if (length > 18)
            {
                if (length < 22)
                {
                    commInvalid = true;
                    break;
                }
                const std::uint8_t* comp = comm + 18;
                if (tagEquals (comp, "NONE") || tagEquals (comp, "twos"))
                {
                    isFloat = false;
                    littleEndian = false;
                }
                else if (tagEquals (comp, "sowt"))
                {
                    isFloat = false;
                    littleEndian = true;
                }
                else if (tagEquals (comp, "fl32") || tagEquals (comp, "FL32"))
                {
                    isFloat = true;
                    littleEndian = false;
                }
                else if (tagEquals (comp, "fl64") || tagEquals (comp, "FL64"))
                {
                    isFloat = true;
                    littleEndian = false;
                }
                else
                {
                    commInvalid = true;
                    break;
                }
            }

            hasComm = true;
        }
        else if (tagEquals (tag, "SSND"))
        {
            if (payload + static_cast<std::size_t> (length) > end)
            {
                // Truncated SSND: the COMM frame count stands (the truncation
                // guard above compares its claimed payload with the real bytes).
                if (hasComm)
                {
                    hasSsnd = true;
                    dataOffset = payload;
                    lengthInSamples = static_cast<std::int64_t> (frames);
                }
                break;
            }

            if (length >= 8)
            {
                const std::uint32_t offset = readU32Be (bytes + payload);
                if (static_cast<std::uint64_t> (8) + offset <= static_cast<std::uint64_t> (length))
                {
                    dataOffset = payload + 8 + static_cast<std::size_t> (offset);
                    hasSsnd = true;
                    if (hasComm)
                    {
                        const std::uint64_t frameBytes = static_cast<std::uint64_t> (channels) * (bits / 8u);
                        if (frameBytes > 0)
                        {
                            const std::uint64_t dataBytes = static_cast<std::uint64_t> (length) - 8u - offset;
                            const std::uint64_t available = dataBytes / frameBytes;
                            lengthInSamples = static_cast<std::int64_t> (
                                available < frames ? available : frames);
                        }
                    }
                }
            }
        }

        std::size_t advance = static_cast<std::size_t> (length);
        pos = payload + advance;
        if ((length & 1u) != 0 && pos < end)
            ++pos;
    }

    if (! hasComm || commInvalid || channels == 0 || rateInt <= 0)
        return nullptr;

    const bool bitsOk = isFloat ? (bits == 32 || bits == 64)
                                : (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    if (! bitsOk)
        return nullptr;

    const std::uint64_t bytesPerFrame = static_cast<std::uint64_t> (channels) * (bits / 8u);
    if (bytesPerFrame == 0 || bytesPerFrame > 0xFFFFFFFFull)
        return nullptr;

    if (! hasSsnd)
        lengthInSamples = 0;

    auto reader = std::make_unique<AiffReader> (bytes, size, dataOffset, channels,
                                                static_cast<double> (rateInt), bits,
                                                static_cast<unsigned int> (bytesPerFrame),
                                                isFloat, littleEndian);
    reader->lengthInSamples = lengthInSamples;
    return reader;
}
} // namespace gc
