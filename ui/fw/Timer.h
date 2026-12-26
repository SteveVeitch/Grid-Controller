// Story 46 (Epic 3 P3): Timer and the process-wide timer registry
// (D46-d, D46-c). Timers run on the UI thread only, in due order, in start
// order on ties; a timer stopped or deleted inside its callback is not called
// again. Root drives the registry from onPoll() with its own clock.
#pragma once

#include "ui/fw/FwMacros.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace gc
{
class Timer
{
public:
    Timer() = default;
    virtual ~Timer();
    GC_DECLARE_NON_COPYABLE (Timer)

    virtual void timerCallback() = 0;

    void startTimer (int intervalInMilliseconds);
    void startTimerHz (int frequencyInHz);
    void stopTimer() noexcept;
    bool isTimerRunning() const noexcept { return intervalMs > 0; }

    int getTimerInterval() const noexcept { return intervalMs; }

private:
    friend class TimerRegistry;

    int intervalMs = 0;
    std::int64_t nextDueMs = 0;
    std::uint64_t seq = 0;
    bool registered = false;
};

class TimerRegistry
{
public:
    static TimerRegistry& instance() noexcept;

    void setClock (std::function<std::int64_t()> clock);
    std::int64_t nowMs() const;

    void add (Timer& timer, int intervalInMilliseconds);
    void remove (Timer& timer) noexcept;

    // Runs every timer due at nowMs in (nextDueMs, seq) order. Returns the
    // number of callbacks run; returns 0 when called re-entrantly.
    int runDue (std::int64_t nowMs);

    std::int64_t nextDueMs() const noexcept; // -1 when no timer is running
    bool empty() const noexcept { return timers.empty(); }
    std::size_t size() const noexcept { return timers.size(); }

private:
    std::vector<Timer*> timers;
    std::uint64_t nextSeq = 1;
    bool running = false;
    std::function<std::int64_t()> clock;
};
} // namespace gc
