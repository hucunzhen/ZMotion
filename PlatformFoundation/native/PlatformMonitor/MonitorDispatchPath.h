#pragma once

#include "MonitorProtocol.h"

#include "../PlatformZMotion/ZMotionBridge.h"

#include <string>
#include <unordered_map>
#include <vector>

struct MonitorPathBufferSlot {
    bool chainOpen = false;
    int axisCount = 0;
    std::vector<double> plannedPos;
};

struct MonitorDispatchResult {
    int32_t rc = 0;
    std::string message;
};

/** 1=只结束下发等待，2=减速停轴。进行中的 Dispatch 会在等待循环里看到。 */
void MonitorDispatch_RequestCancel(int mode);
bool MonitorDispatch_IsCancelRequested();
void MonitorDispatch_ClearCancel();

/** 读共享映射中的点列（行优先 doubles）并在 Monitor 进程内下发 ZMotion。 */
MonitorDispatchResult MonitorExecuteDispatchMapping(ZmcHandle handle, int serviceAxisCount, float defaultSpeed,
    const float* axisAccelPerAxis, const float* axisDecelPerAxis,
    std::unordered_map<int, MonitorPathBufferSlot>& pathBuffers, const PmonDispatchMappingHeader& hdr,
    const double* pointsRowMajor);