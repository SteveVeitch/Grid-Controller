#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>

#include "Constants.h"
#include "IAudioIoPort.h"
#include "IFileAccessPort.h"
#include "PortStatus.h"

namespace gc::core::io
{
// Story 4 one-shot audition (CAP-2): the shell decodes a library blob off-RT
// into preallocated PCM held here, then plays this source through its existing
// audio adapter (the same AudioClientCallback seam TestToneSource uses — this is
// the only other client of that pattern).
//
// AD-3: load() does all decoding, file I/O and any rate conversion off-RT; the
// RT callback performs no allocation, no locking, no file I/O and no blocking
// wait — it copies samples out of the preallocated buffer and advances an
// atomic read position. Completion is an atomic flag the shell polls from its
// own timer (never a lock, never a core→shell callback on the RT thread).
//
// One audition voice (the story matrix): a new load while playing is refused
// visibly — the shell stops first (close/reopen its stream), which makes the
// restart deterministic: previous stops, new starts from the top.
class AuditionSource final : public AudioClientCallback
{
public:
    // Off-RT. Decodes the blob at `blobLogicalPath` (a library store blob —
    // raw source bytes) into preallocated PCM at `streamRate`, converting
    // linearly once when the decoded rate differs (audition-grade; the engine
    // pool owns AD-6's decode-to-project-rate from story 5+). Refuses visibly
    // when the blob is missing or unreadable, not decodable, over the decode
    // budget, or while this source is still playing.
    [[nodiscard]] PortStatus load (IFileAccessPort& fs, const juce::String& blobLogicalPath, double streamRate);

    // Off-RT (or any thread — it is one atomic store): the callback outputs
    // silence from the next block. The shell closes its stream before loading
    // the next audition, so the buffer swap never races a live callback.
    void stop();

    [[nodiscard]] bool isPlaying() const noexcept { return playing_.load (std::memory_order_acquire); }

    // True once the source played to its end; the shell closes the stream then.
    // Reset by load().
    [[nodiscard]] bool isFinished() const noexcept { return finished_.load (std::memory_order_acquire); }

    // RT (AudioClientCallback): fills every channel of every frame. Mono blobs
    // play into both output channels; output channels beyond the blob's channel
    // count duplicate the last PCM channel.
    void processAudio (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition) override;

private:
    [[nodiscard]] PortStatus decodeInto (IFileAccessPort& fs, const juce::String& blobLogicalPath, double streamRate);

    juce::AudioBuffer<float> pcm_;                 // preallocated at load(); read-only on the RT side
    std::atomic<std::int64_t> readPosition_ { 0 }; // RT-side only, atomic so stop() needs no lock
    std::atomic<bool> playing_ { false };
    std::atomic<bool> finished_ { false };
};
} // namespace gc::core::io
