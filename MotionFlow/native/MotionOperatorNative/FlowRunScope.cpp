#include "FlowRunScope.h"

std::atomic<FlowRunControl*> FlowRunScope::control_{nullptr};
std::atomic<uintptr_t> FlowRunScope::flowActiveAddr_{0};

FlowRunScope::FlowRunScope(FlowRunControl* ctrl, std::atomic<bool>* flowActiveFlag)
{
    control_.store(ctrl, std::memory_order_release);
    flowActiveAddr_.store(reinterpret_cast<uintptr_t>(flowActiveFlag), std::memory_order_release);
}

FlowRunScope::~FlowRunScope()
{
    flowActiveAddr_.store(0, std::memory_order_release);
    control_.store(nullptr, std::memory_order_release);
}

bool FlowRunScope::ShouldAbort()
{
    auto* c = control_.load(std::memory_order_acquire);
    return c != nullptr && c->IsStopped();
}

bool FlowRunScope::ShouldStopMotion()
{
    auto* c = control_.load(std::memory_order_acquire);
    return c != nullptr && c->ShouldStopMotion();
}

void FlowRunScope::NotifyUserStop()
{
    const uintptr_t addr = flowActiveAddr_.load(std::memory_order_acquire);
    if (addr == 0)
        return;
    auto* flag = reinterpret_cast<std::atomic<bool>*>(addr);
    flag->store(false, std::memory_order_release);
}