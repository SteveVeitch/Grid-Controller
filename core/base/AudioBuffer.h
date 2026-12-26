// Story 42 (Epic 3): the core's planar audio block, replacing
// gc::AudioBuffer<float>.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>
#include "base/Math.h"

namespace gc
{
template <typename Type>
class AudioBuffer
{
public:
    AudioBuffer() = default;

    AudioBuffer (int numChannels, int numSamples)
    {
        setSize (numChannels, numSamples);
    }

    // Non-owning view over caller memory (planar channel pointers).
    AudioBuffer (Type* const* dataChannels, int numChannels, int numSamples)
    {
        setView (dataChannels, numChannels, numSamples);
    }

    AudioBuffer (const AudioBuffer& other) { copyFromOther (other); }

    AudioBuffer (AudioBuffer&& other) noexcept
    {
        moveFromOther (std::move (other));
    }

    AudioBuffer& operator= (const AudioBuffer& other)
    {
        if (this != &other)
        {
            copyFromOther (other);
        }
        return *this;
    }

    AudioBuffer& operator= (AudioBuffer&& other) noexcept
    {
        if (this != &other)
        {
            moveFromOther (std::move (other));
        }
        return *this;
    }

    void setSize (int newNumChannels, int newNumSamples, bool keepExistingContent = false,
                  bool clearExtraSpace = false, bool /*avoidReallocating*/ = false)
    {
        const int nc = newNumChannels < 0 ? 0 : newNumChannels;
        const int ns = newNumSamples < 0 ? 0 : newNumSamples;

        if (isView_)
        {
            // Setting a size on a view switches to owned storage; there is no
            // caller memory to resize.
            isView_ = false;
            viewPointers_.clear();
        }

        const int oldChannels = channels_;
        const int oldSamples = samples_;
        std::vector<Type> next (static_cast<std::size_t> (nc) * static_cast<std::size_t> (ns), Type {});

        if (keepExistingContent && oldChannels > 0 && oldSamples > 0 && nc > 0 && ns > 0)
        {
            const int copyChannels = gc::minOf (oldChannels, nc);
            const int copySamples = gc::minOf (oldSamples, ns);
            for (int ch = 0; ch < copyChannels; ++ch)
            {
                const Type* src = storage_.data() + static_cast<std::size_t> (ch) * static_cast<std::size_t> (oldSamples);
                Type* dst = next.data() + static_cast<std::size_t> (ch) * static_cast<std::size_t> (ns);
                std::copy_n (src, copySamples, dst);
                if (clearExtraSpace && copySamples < ns)
                {
                    std::fill (dst + copySamples, dst + ns, Type {});
                }
            }
        }

        storage_ = std::move (next);
        channels_ = nc;
        samples_ = ns;
        rebuildPointers();
    }

    void clear()
    {
        if (isView_)
        {
            for (int ch = 0; ch < channels_; ++ch)
            {
                Type* p = viewPointers_[static_cast<std::size_t> (ch)];
                if (p != nullptr && samples_ > 0)
                {
                    std::fill (p, p + samples_, Type {});
                }
            }
            return;
        }
        std::fill (storage_.begin(), storage_.end(), Type {});
    }

    void clear (int channel, int startSample, int numSamples)
    {
        if (channel < 0 || channel >= channels_ || numSamples <= 0)
        {
            return;
        }
        const int start = clampIndex (startSample, samples_);
        const int count = gc::minOf (numSamples, samples_ - start);
        if (count <= 0)
        {
            return;
        }
        Type* p = getWritePointer (channel);
        if (p != nullptr)
        {
            std::fill (p + start, p + start + count, Type {});
        }
    }

    Type* getWritePointer (int channel)
    {
        return getWritePointer (channel, 0);
    }

    Type* getWritePointer (int channel, int startSample)
    {
        if (channel < 0 || channel >= channels_)
        {
            return nullptr;
        }
        Type* p = channelBase (channel);
        if (p == nullptr)
        {
            return nullptr;
        }
        const int start = clampIndex (startSample, samples_);
        return p + start;
    }

    const Type* getReadPointer (int channel) const
    {
        return getReadPointer (channel, 0);
    }

    const Type* getReadPointer (int channel, int startSample) const
    {
        if (channel < 0 || channel >= channels_)
        {
            return nullptr;
        }
        const Type* p = channelBase (channel);
        if (p == nullptr)
        {
            return nullptr;
        }
        const int start = clampIndex (startSample, samples_);
        return p + start;
    }

    Type* const* getArrayOfWritePointers()
    {
        return pointers_.empty() ? nullptr : pointers_.data();
    }

    const Type* const* getArrayOfReadPointers() const
    {
        return pointers_.empty() ? nullptr : pointers_.data();
    }

    Type getSample (int channel, int sample) const
    {
        if (channel < 0 || channel >= channels_ || sample < 0 || sample >= samples_)
        {
            return Type {};
        }
        const Type* p = channelBase (channel);
        return p != nullptr ? p[sample] : Type {};
    }

    void setSample (int channel, int sample, Type value)
    {
        if (channel < 0 || channel >= channels_ || sample < 0 || sample >= samples_)
        {
            return;
        }
        Type* p = channelBase (channel);
        if (p != nullptr)
        {
            p[sample] = value;
        }
    }

    void copyFrom (int destChannel, int destStartSample, const Type* source, int numSamples)
    {
        if (destChannel < 0 || destChannel >= channels_ || source == nullptr || numSamples <= 0)
        {
            return;
        }
        const int start = clampIndex (destStartSample, samples_);
        const int count = gc::minOf (numSamples, samples_ - start);
        if (count <= 0)
        {
            return;
        }
        Type* dst = getWritePointer (destChannel);
        if (dst != nullptr)
        {
            std::copy_n (source, count, dst + start);
        }
    }

    void copyFrom (int destChannel, int destStartSample, const AudioBuffer& source, int sourceChannel,
                   int sourceStartSample, int numSamples)
    {
        if (sourceChannel < 0 || sourceChannel >= source.channels_ || numSamples <= 0)
        {
            return;
        }
        const int sourceStart = clampIndex (sourceStartSample, source.samples_);
        const int available = source.samples_ - sourceStart;
        const int count = gc::minOf (numSamples, available);
        if (count <= 0)
        {
            return;
        }
        copyFrom (destChannel, destStartSample, source.getReadPointer (sourceChannel, sourceStart), count);
    }

    template <typename TargetType>
    void copyFrom (int destChannel, int destStartSample, const AudioBuffer<TargetType>& source,
                   int sourceChannel, int sourceStartSample, int numSamples)
    {
        if (sourceChannel < 0 || sourceChannel >= source.getNumChannels() || numSamples <= 0)
        {
            return;
        }
        const int sourceSamples = source.getNumSamples();
        const int sourceStart = clampIndex (sourceStartSample, sourceSamples);
        const int count = gc::minOf (numSamples, sourceSamples - sourceStart);
        if (count <= 0)
        {
            return;
        }
        const TargetType* src = source.getReadPointer (sourceChannel, sourceStart);
        if (src == nullptr)
        {
            return;
        }
        for (int i = 0; i < count; ++i)
        {
            setSample (destChannel, destStartSample + i, static_cast<Type> (src[i]));
        }
    }

    Type getMagnitude (int channel, int startSample, int numSamples) const
    {
        if (channel < 0 || channel >= channels_ || numSamples <= 0)
        {
            return Type {};
        }
        const int start = clampIndex (startSample, samples_);
        const int count = gc::minOf (numSamples, samples_ - start);
        if (count <= 0)
        {
            return Type {};
        }
        const Type* p = channelBase (channel);
        if (p == nullptr)
        {
            return Type {};
        }
        Type magnitude {};
        for (int i = 0; i < count; ++i)
        {
            const Type v = p[start + i] < Type {} ? -p[start + i] : p[start + i];
            if (v > magnitude)
            {
                magnitude = v;
            }
        }
        return magnitude;
    }

    int getNumChannels() const noexcept { return channels_; }
    int getNumSamples() const noexcept { return samples_; }

private:
    static int clampIndex (int index, int limit)
    {
        if (index < 0)
        {
            return 0;
        }
        if (index > limit)
        {
            return limit;
        }
        return index;
    }

    Type* channelBase (int channel)
    {
        if (isView_)
        {
            return viewPointers_[static_cast<std::size_t> (channel)];
        }
        if (storage_.empty() || samples_ <= 0)
        {
            return storage_.empty() ? nullptr : storage_.data();
        }
        return storage_.data() + static_cast<std::size_t> (channel) * static_cast<std::size_t> (samples_);
    }

    const Type* channelBase (int channel) const
    {
        if (isView_)
        {
            return viewPointers_[static_cast<std::size_t> (channel)];
        }
        if (storage_.empty() || samples_ <= 0)
        {
            return storage_.empty() ? nullptr : storage_.data();
        }
        return storage_.data() + static_cast<std::size_t> (channel) * static_cast<std::size_t> (samples_);
    }

    void rebuildPointers()
    {
        pointers_.assign (static_cast<std::size_t> (channels_), nullptr);
        for (int ch = 0; ch < channels_; ++ch)
        {
            pointers_[static_cast<std::size_t> (ch)] = channelBase (ch);
        }
    }

    void setView (Type* const* dataChannels, int numChannels, int numSamples)
    {
        storage_.clear();
        isView_ = true;
        channels_ = numChannels < 0 ? 0 : numChannels;
        samples_ = numSamples < 0 ? 0 : numSamples;
        viewPointers_.assign (static_cast<std::size_t> (channels_), nullptr);
        for (int ch = 0; ch < channels_; ++ch)
        {
            viewPointers_[static_cast<std::size_t> (ch)] = dataChannels != nullptr ? dataChannels[ch] : nullptr;
        }
        rebuildPointers();
    }

    void copyFromOther (const AudioBuffer& other)
    {
        isView_ = other.isView_;
        channels_ = other.channels_;
        samples_ = other.samples_;
        storage_ = other.storage_;
        viewPointers_ = other.viewPointers_;
        rebuildPointers();
    }

    void moveFromOther (AudioBuffer&& other) noexcept
    {
        isView_ = other.isView_;
        channels_ = other.channels_;
        samples_ = other.samples_;
        storage_ = std::move (other.storage_);
        viewPointers_ = std::move (other.viewPointers_);
        other.isView_ = false;
        other.channels_ = 0;
        other.samples_ = 0;
        other.viewPointers_.clear();
        other.pointers_.clear();
        rebuildPointers();
    }

    int channels_ = 0;
    int samples_ = 0;
    bool isView_ = false;
    std::vector<Type> storage_;
    std::vector<Type*> viewPointers_;
    std::vector<Type*> pointers_;
};
} // namespace gc
