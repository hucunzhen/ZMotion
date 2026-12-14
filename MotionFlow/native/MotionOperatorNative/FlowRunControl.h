#pragma once

#include <atomic>
#include <chrono>
#include <thread>

/** 单条流程运行期的暂停 / 继续 / 停止（可从 UI 线程设置，引擎线程轮询）。 */
class FlowRunControl {
public:
    enum class State : int { Idle = 0, Running = 1, Paused = 2, Stopped = 3 };

    void Reset()
    {
        stopMotion_.store(false, std::memory_order_release);
        state_.store(State::Idle, std::memory_order_release);
    }

    void BeginRun() { state_.store(State::Running, std::memory_order_release); }

    void RequestPause()
    {
        State expected = State::Running;
        state_.compare_exchange_strong(expected, State::Paused, std::memory_order_acq_rel);
    }

    void Resume()
    {
        State expected = State::Paused;
        state_.compare_exchange_strong(expected, State::Running, std::memory_order_acq_rel);
    }

    /** stopMotion：为 true 时在停止流程后调用板卡减速/取消。 */
    void RequestStop(bool stopMotion = false)
    {
        stopMotion_.store(stopMotion, std::memory_order_release);
        state_.store(State::Stopped, std::memory_order_release);
    }

    State GetState() const { return state_.load(std::memory_order_acquire); }

    bool IsStopped() const { return GetState() == State::Stopped; }

    bool ShouldStopMotion() const { return stopMotion_.load(std::memory_order_acquire); }

    /** 暂停时阻塞；若已停止返回 false。运行中返回 true。 */
    bool WaitWhilePausedOrUntilStopped()
    {
        for (;;) {
            const State s = GetState();
            if (s == State::Stopped)
                return false;
            if (s != State::Paused)
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

private:
    std::atomic<State> state_{State::Idle};
    std::atomic<bool> stopMotion_{false};
};