#pragma once

#include <juce_core/juce_core.h>

#include "io/IOutputRouteSource.h"
#include "base/String.h"

namespace gc::shell::android
{
class AaudioAudioPort;

// Story 18 (AD-12/AD-21): the Fold7's output-route classifier — the live
// AAudio stream's device id through MainActivity's Java AudioManager glue
// (the established static-JNI pattern; the call runs on the JUCE message
// thread so juce::getEnv() is valid). A missing class/method reports unknown
// with a reason — never a crash, never a silent "Bluetooth".
class AaudioOutputRouteSource final : public gc::core::io::IOutputRouteSource
{
public:
    explicit AaudioOutputRouteSource (const AaudioAudioPort& portIn);

    [[nodiscard]] gc::core::io::OutputRouteChange pollOutputRoute() override;

private:
    const AaudioAudioPort& port;
    gc::String lastRouteKey_;
    bool firstPoll_ = true;
};
} // namespace gc::shell::android
