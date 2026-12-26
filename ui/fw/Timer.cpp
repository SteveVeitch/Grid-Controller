// Story 46 (Epic 3 P3): Timer and TimerRegistry implementation.
#include "ui/fw/Timer.h"

#include "base/Time.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gc
{
Timer::~Timer()
{
    stopTimer();
}

void Timer::startTimer (int intervalInMilliseconds)
{
    if (intervalInMilliseconds <= 0)
    {
        stopTimer();
        return;
    }
    TimerRegistry::instance().add (*this, intervalInMilliseconds);
}

void Timer::startTimerHz (int frequencyInHz)
{
    if (frequencyInHz <= 0)
    {
        stopTimer();
        return;
    }
    int interval = static_cast<int> (std::lround (1000.0 / static_cast<double> (frequencyInHz)));
    if (interval < 1)
    {
        interval = 1;
    }
    startTimer (interval);
}

void Timer::stopTimer() noexcept
{
    if (registered || intervalMs > 0)
    {
        TimerRegistry::instance().remove (*this);
    }
    intervalMs = 0;
}

TimerRegistry& TimerRegistry::instance() noexcept
{
    static TimerRegistry registry;
    return registry;
}

void TimerRegistry::setClock (std::function<std::int64_t()> newClock)
{
    clock = std::move (newClock);
}

std::int64_t TimerRegistry::nowMs() const
{
    if (clock)
    {
        return clock();
    }
    return Time::getCurrentTime().toMilliseconds();
}

void TimerRegistry::add (Timer& timer, int intervalInMilliseconds)
{
    if (! timer.registered)
    {
        timers.push_back (&timer);
        timer.registered = true;
    }
    timer.intervalMs = intervalInMilliseconds;
    timer.nextDueMs = nowMs() + intervalInMilliseconds;
    timer.seq = nextSeq++;
}

void TimerRegistry::remove (Timer& timer) noexcept
{
    if (! timer.registered)
    {
        return;
    }
    const auto it = std::find (timers.begin(), timers.end(), &timer);
    if (it != timers.end())
    {
        timers.erase (it);
    }
    timer.registered = false;
    timer.intervalMs = 0;
}

int TimerRegistry::runDue (std::int64_t now)
{
    if (running)
    {
        return 0;
    }

    running = true;
    int count = 0;

    for (;;)
    {
        Timer* best = nullptr;
        for (Timer* timer : timers)
        {
            if (timer == nullptr || timer->intervalMs <= 0 || timer->nextDueMs > now)
            {
                continue;
            }
            if (best == nullptr
                || timer->nextDueMs < best->nextDueMs
                || (timer->nextDueMs == best->nextDueMs && timer->seq < best->seq))
            {
                best = timer;
            }
        }

        if (best == nullptr)
        {
            break;
        }

        // Re-arm before the callback so a restart inside it gets a fresh
        // period and cannot fire again in this pass.
        best->nextDueMs = now + best->intervalMs;
        best->timerCallback();
        ++count;

        if (count > 1000000)
        {
            break;
        }
    }

    running = false;
    return count;
}

std::int64_t TimerRegistry::nextDueMs() const noexcept
{
    std::int64_t earliest = -1;
    for (const Timer* timer : timers)
    {
        if (timer == nullptr || timer->intervalMs <= 0)
        {
            continue;
        }
        if (earliest < 0 || timer->nextDueMs < earliest)
        {
            earliest = timer->nextDueMs;
        }
    }
    return earliest;
}
} // namespace gc
