#pragma once

#include "PvtTrajectoryPlan.h"

#include <functional>
#include <string>
#include <vector>

using ZmcHandle = void*;

class ZMotionBridge;

using PvtCancelFn = std::function<bool()>;

struct PvtDispatchConfig {
    PvtPlanOptions plan;
    int batchSize = 25;
    bool triggerBeforeQueue = true;
    bool waitComplete = true;
    int waitTimeoutMs = 600000;
    /** 算子 logCommands：0 关 1 摘要 2 全量。 */
    int logCommands = 1;
    /** 程序日志 category（DispatchPath / DispatchBuffer / Monitor 等）。 */
    const char* logCategory = "DispatchPath";
};

/** 将已规划段列分批 MultiMovePvtAbs 下发；waitComplete 时等待主轴 idle。 */
int DispatchPvtAbsSegments(ZMotionBridge& z, ZmcHandle handle, int axisCount,
    const std::vector<PvtAbsSegment>& segments, const PvtDispatchConfig& cfg, PvtCancelFn cancel,
    std::string& err);

/** 路点 + 当前 MPOS → 规划并下发（轨迹下发算子语义）。 */
int DispatchPvtAbsPath(ZMotionBridge& z, ZmcHandle handle, int axisCount,
    const std::vector<double>& startPos, const std::vector<std::vector<double>>& points,
    const PvtDispatchConfig& cfg, PvtCancelFn cancel, std::string& err);