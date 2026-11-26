#pragma once

namespace gc::core
{
// AD-3: the process thread inventory is fixed at exactly these roles. No other
// thread may call into the core. Story 1 instantiates only uiThread and
// rtAudioCallback (the shell adapter's WASAPI pump thread fills the
// rtAudioCallback role; WASAPI's own audio-engine threads belong to the OS);
// the engine thread arrives with story 5 and bounded analysis workers later.
enum class ThreadRole
{
    uiThread,        // drives the UI and all non-RT port calls
    engineThread,    // non-RT engine owner (story 5)
    rtAudioCallback, // the one RT audio callback thread
    analysisWorker   // bounded background workers (later stories, AD-27)
};

[[nodiscard]] constexpr const char* threadRoleName (ThreadRole role) noexcept
{
    switch (role)
    {
        case ThreadRole::uiThread:        return "uiThread";
        case ThreadRole::engineThread:    return "engineThread";
        case ThreadRole::rtAudioCallback: return "rtAudioCallback";
        case ThreadRole::analysisWorker:  return "analysisWorker";
    }
    return "unknown";
}
} // namespace gc::core
