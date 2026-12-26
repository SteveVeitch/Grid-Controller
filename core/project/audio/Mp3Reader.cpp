#include "project/audio/Mp3Reader.h"

#include <algorithm>
#include <cstdint>
#include <vector>

#define MINIMP3_IMPLEMENTATION
#include <minimp3.h>

namespace gc
{
namespace
{
class Mp3Reader final : public AudioReader
{
public:
    struct Frame
    {
        std::size_t offset = 0;
        int length = 0;
        int samples = 0;
    };

    Mp3Reader (const std::uint8_t* bytes, std::size_t size, std::vector<Frame> frames,
               std::vector<std::int64_t> starts, int channels, int rate)
        : bytes_ (bytes), size_ (size), frames_ (std::move (frames)),
          starts_ (std::move (starts)), framePcm_ (MINIMP3_MAX_SAMPLES_PER_FRAME, 0.0f)
    {
        (void) size_;
        numChannels = static_cast<unsigned int> (channels);
        sampleRate = static_cast<double> (rate);
        bitsPerSample = 32;
        lengthInSamples = starts_.empty() ? 0 : starts_.back() + frames_.back().samples;
        mp3dec_init (&decoder_);
    }

    bool read (float* const* destChannels, int numDestChannels,
               std::int64_t startSample, int numSamples) override
    {
        if (destChannels == nullptr || numDestChannels <= 0 || numSamples <= 0)
            return true;

        for (int i = 0; i < numSamples; ++i)
        {
            const std::int64_t global = startSample + i;

            if (global < 0 || global >= lengthInSamples)
            {
                for (int ch = 0; ch < numDestChannels; ++ch)
                    if (destChannels[ch] != nullptr)
                        destChannels[ch][i] = 0.0f;
                continue;
            }

            int frameIndex = cachedFrame_;
            if (frameIndex < 0 || global < starts_[static_cast<std::size_t> (frameIndex)]
                || global >= starts_[static_cast<std::size_t> (frameIndex)] + cachedSamples_)
            {
                const auto it = std::upper_bound (starts_.begin(), starts_.end(), global);
                frameIndex = static_cast<int> (it - starts_.begin()) - 1;
                if (frameIndex < 0 || ! decodeFrame (frameIndex))
                    return false;
            }

            const int offset = static_cast<int> (global - starts_[static_cast<std::size_t> (frameIndex)]);
            const int sourceChannels = cachedChannels_ > 0 ? cachedChannels_ : 1;
            for (int ch = 0; ch < numDestChannels; ++ch)
            {
                float* out = destChannels[ch];
                if (out == nullptr)
                    continue;
                const int sourceCh = std::min (ch, sourceChannels - 1);
                out[i] = framePcm_[static_cast<std::size_t> (offset) * static_cast<std::size_t> (sourceChannels)
                                   + static_cast<std::size_t> (sourceCh)];
            }
        }
        return true;
    }

private:
    bool decodeFrame (int targetIndex)
    {
        if (frames_.empty())
            return false;

        int start = nextFrame_;
        if (targetIndex < nextFrame_)
        {
            start = targetIndex > 9 ? targetIndex - 9 : 0;
            mp3dec_init (&decoder_);
            nextFrame_ = start;
        }

        for (int index = start; index <= targetIndex; ++index)
        {
            const Frame& frame = frames_[static_cast<std::size_t> (index)];
            mp3dec_frame_info_t info {};
            const int got = mp3dec_decode_frame (&decoder_, bytes_ + frame.offset, frame.length,
                                                 framePcm_.data(), &info);
            nextFrame_ = index + 1;
            if (got <= 0 || got != frame.samples)
                return false;

            if (index == targetIndex)
            {
                cachedFrame_ = index;
                cachedSamples_ = got;
                cachedChannels_ = info.channels > 0 ? info.channels : static_cast<int> (numChannels);
            }
        }
        return true;
    }

    const std::uint8_t* bytes_ = nullptr;
    std::size_t size_ = 0;
    std::vector<Frame> frames_;
    std::vector<std::int64_t> starts_;
    std::vector<float> framePcm_;
    mp3dec_t decoder_ {};
    int nextFrame_ = 0;
    int cachedFrame_ = -1;
    int cachedSamples_ = 0;
    int cachedChannels_ = 0;
};
} // namespace

std::unique_ptr<AudioReader> makeMp3Reader (const char* data, std::size_t size)
{
    if (data == nullptr || size == 0)
        return nullptr;

    const auto* bytes = reinterpret_cast<const std::uint8_t*> (data);
    std::vector<Mp3Reader::Frame> frames;
    std::vector<std::int64_t> starts;
    std::int64_t totalSamples = 0;
    int channels = 0;
    int rate = 0;

    mp3dec_t scan {};
    mp3dec_init (&scan);

    std::size_t pos = 0;
    while (pos < size)
    {
        const std::size_t remaining = size - pos;
        const int available = static_cast<int> (
            remaining > 0x7FFFFFFFull ? 0x7FFFFFFFu : remaining);
        mp3dec_frame_info_t info {};
        const int samples = mp3dec_decode_frame (&scan, bytes + pos, available, nullptr, &info);

        if (info.frame_bytes <= 0)
            break;

        if (samples > 0)
        {
            const std::size_t frameOffset = pos + static_cast<std::size_t> (info.frame_offset);
            const int frameLength = info.frame_bytes - info.frame_offset;
            if (frameLength <= 0
                || frameOffset + static_cast<std::size_t> (frameLength) > size)
                break;

            if (channels == 0)
            {
                channels = info.channels;
                rate = info.hz;
            }
            if (channels <= 0 || rate <= 0)
                return nullptr;

            starts.push_back (totalSamples);
            frames.push_back (Mp3Reader::Frame { frameOffset, frameLength, samples });
            totalSamples += samples;
        }

        pos += static_cast<std::size_t> (info.frame_bytes);
    }

    if (frames.empty() || channels <= 0 || rate <= 0)
        return nullptr;

    return std::make_unique<Mp3Reader> (bytes, size, std::move (frames), std::move (starts),
                                        channels, rate);
}
} // namespace gc
