#include "project/audio/WavReader.h"

#include <cstdint>
#include <cstring>

namespace gc
{
namespace
{
std::uint16_t readU16 (const std::uint8_t* p) noexcept
{
    return static_cast<std::uint16_t> (static_cast<unsigned> (p[0])
                                       | (static_cast<unsigned> (p[1]) << 8));
}

std::uint32_t readU32 (const std::uint8_t* p) noexcept
{
    return static_cast<std::uint32_t> (p[0])
         | (static_cast<std::uint32_t> (p[1]) << 8)
         | (static_cast<std::uint32_t> (p[2]) << 16)
         | (static_cast<std::uint32_t> (p[3]) << 24);
}

bool tagEquals (const std::uint8_t* p, const char* tag) noexcept
{
    return std::memcmp (p, tag, 4) == 0;
}

const std::uint8_t kPcmGuid[16] {
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
};
const std::uint8_t kFloatGuid[16] {
    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
};

class WavReader final : public AudioReader
{
public:
    WavReader (const std::uint8_t* bytes, std::size_t size, std::size_t dataOffset,
               unsigned int channels, double rate, unsigned int bits,
               unsigned int bytesPerFrame, bool isFloat)
        : bytes_ (bytes), size_ (size), dataOffset_ (dataOffset),
          bytesPerFrame_ (bytesPerFrame), bytesPerSample_ (bits / 8), isFloat_ (isFloat)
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
            const std::uint32_t raw = readU32 (p);
            float value = 0.0f;
            std::memcpy (&value, &raw, sizeof value);
            return value;
        }

        if (bitsPerSample == 8)
        {
            const int value = static_cast<int> (p[0]) - 128;
            return static_cast<float> (static_cast<double> (value) / 128.0);
        }
        if (bitsPerSample == 16)
        {
            const std::int16_t value = static_cast<std::int16_t> (readU16 (p));
            return static_cast<float> (static_cast<double> (value) / 32768.0);
        }
        if (bitsPerSample == 24)
        {
            std::int32_t value = static_cast<std::int32_t> (p[0])
                               | (static_cast<std::int32_t> (p[1]) << 8)
                               | (static_cast<std::int32_t> (p[2]) << 16);
            if ((value & 0x800000) != 0)
                value |= ~0xFFFFFF;
            return static_cast<float> (static_cast<double> (value) / 8388608.0);
        }

        // 32-bit PCM
        const std::uint32_t raw = readU32 (p);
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
};
} // namespace

std::unique_ptr<AudioReader> makeWavReader (const char* data, std::size_t size)
{
    if (data == nullptr || size < 12)
        return nullptr;

    const auto* bytes = reinterpret_cast<const std::uint8_t*> (data);
    if (! tagEquals (bytes, "RIFF") || ! tagEquals (bytes + 8, "WAVE"))
        return nullptr;

    const std::uint32_t riffLength = readU32 (bytes + 4);
    if (riffLength < 4)
        return nullptr;

    // Chunk bounds follow the real end of the bytes. Some writers patch the
    // RIFF size before appending metadata chunks (the F9 pack blobs carry
    // 'atem'/'smpl'/'meta' after an under-reported RIFF size); trusting the
    // declared size there would stop the scan before the 'data' chunk. A
    // genuinely short payload is still refused by GuardedDecode's truncation
    // guard against the real byte count.
    const std::size_t end = size;

    bool hasFormat = false;
    bool hasData = false;
    unsigned int channels = 0;
    std::uint32_t sampleRate = 0;
    std::uint16_t bits = 0;
    std::uint16_t blockAlign = 0;
    std::uint16_t formatTag = 0;
    std::uint32_t byteRate = 0;
    std::size_t dataOffset = 0;
    std::uint32_t dataLength = 0;

    std::size_t pos = 12;
    while (pos + 8 <= end)
    {
        const std::uint8_t* tag = bytes + pos;
        const std::uint32_t length = readU32 (bytes + pos + 4);
        const std::size_t payload = pos + 8;

        if (static_cast<std::uint64_t> (payload) + static_cast<std::uint64_t> (length)
            > static_cast<std::uint64_t> (end))
            break;

        if (tagEquals (tag, "fmt "))
        {
            if (length >= 16)
            {
                const std::uint8_t* fmt = bytes + payload;
                formatTag = readU16 (fmt);
                channels = readU16 (fmt + 2);
                sampleRate = readU32 (fmt + 4);
                byteRate = readU32 (fmt + 8);
                blockAlign = readU16 (fmt + 12);
                bits = readU16 (fmt + 14);
                (void) blockAlign;

                if (formatTag == 0xFFFE)
                {
                    bool extensible = false;
                    if (length >= 40)
                    {
                        const std::uint8_t* guid = fmt + 24;
                        if (std::memcmp (guid, kPcmGuid, 16) == 0)
                        {
                            formatTag = 1;
                            extensible = true;
                        }
                        else if (std::memcmp (guid, kFloatGuid, 16) == 0)
                        {
                            formatTag = 3;
                            extensible = true;
                        }
                    }
                    if (! extensible)
                        formatTag = 0xFFFF;
                }
                hasFormat = true;
            }
            else
            {
                break;
            }
        }
        else if (tagEquals (tag, "data"))
        {
            dataOffset = payload;
            dataLength = length;
            hasData = true;
        }

        std::size_t advance = static_cast<std::size_t> (length);
        pos = payload + advance;
        if ((length & 1u) != 0 && pos < end)
            ++pos;
    }

    if (! hasFormat || channels == 0 || sampleRate == 0)
        return nullptr;
    if (formatTag != 1 && formatTag != 3)
        return nullptr;

    unsigned int effectiveBits = bits;
    unsigned int bytesPerFrame = 0;
    if (bits > 64 && sampleRate > 0 && channels > 0)
    {
        const unsigned int computed = byteRate / sampleRate;
        if (computed > 0)
        {
            bytesPerFrame = computed;
            effectiveBits = (8u * computed) / channels;
        }
    }
    else
    {
        const std::uint64_t computed = static_cast<std::uint64_t> (channels) * bits / 8u;
        if (computed > 0xFFFFFFFFull)
            return nullptr;
        bytesPerFrame = static_cast<unsigned int> (computed);
    }

    if (effectiveBits != 8 && effectiveBits != 16 && effectiveBits != 24 && effectiveBits != 32)
        return nullptr;
    if (formatTag == 3 && effectiveBits != 32)
        return nullptr;

    const unsigned int expectedFrameBytes = channels * (effectiveBits / 8u);
    if (bytesPerFrame != expectedFrameBytes)
        return nullptr;

    const std::int64_t lengthInSamples = (hasData && bytesPerFrame > 0)
                                             ? static_cast<std::int64_t> (dataLength / bytesPerFrame)
                                             : 0;

    auto reader = std::make_unique<WavReader> (bytes, size, dataOffset, channels,
                                               static_cast<double> (sampleRate),
                                               effectiveBits, bytesPerFrame, formatTag == 3);
    reader->lengthInSamples = lengthInSamples;
    return reader;
}
} // namespace gc
