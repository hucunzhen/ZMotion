#include "MotionRuntime.h"

#include "FlowRunScope.h"
#include "../../../PlatformFoundation/native/PlatformZMotion/ZMotionBridge.h"

MotionBoard& SharedMotionBoard()
{
    static MotionBoard board;
    ZMotionBridge::Instance().SetAbortProbe([] { return FlowRunScope::ShouldAbort(); });
    return board;
}