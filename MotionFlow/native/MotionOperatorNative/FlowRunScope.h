#pragma once

#include "FlowRunControl.h"

#include <atomic>
#include <cstdint>

/** 当前正在执行的 FlowEngine::Run 作用域（UI 线程 RequestStop 与运动等待循环共用）。 */
class FlowRunScope {
public:
    static constexpr int kUserStoppedRc = 901;

    FlowRunScope(FlowRunControl* control, std::atomic<bool>* flowActive);
    ~FlowRunScope();

    static bool ShouldAbort();
    static bool ShouldStopMotion();
    /** MOTION_FlowEngine_RequestStop 调用：结束 ReadAxes 后台采样。 */
    static void NotifyUserStop();

private:
    static std::atomic<FlowRunControl*> control_;
    static std::atomic<uintptr_t> flowActiveAddr_;
};