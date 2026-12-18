#pragma once

#include "PvtTrajectoryPlan.h"

#include <cstddef>
#include <cstdint>

/** 与算子 logCommands 一致：0关 1摘要 2全量(大路径仍抽样)。 */
struct PvtDispatchLogConfig {
    int logCommands = 1;
    const char* category = "DispatchPath";
};

void PvtLogDispatchPlan(const PvtDispatchLogConfig& log, int axisCount, double cmdSpeed, double tickMs,
    int batchSize, size_t segmentCount, bool tcpPathLength, int speedAxisCount,
    const PvtPlanStats* stats = nullptr);

void PvtLogTrigger(const PvtDispatchLogConfig& log);

void PvtLogMultiMoveBatch(const PvtDispatchLogConfig& log, size_t batchIndex1, size_t batchTotal, size_t segOffset,
    size_t chunkLen, int axisCount, int moveLen);

void PvtLogSegment(const PvtDispatchLogConfig& log, size_t segIndex1, size_t segTotal, int axisCount,
    const PvtAbsSegment& seg, double tickMs);

void PvtLogWaitComplete(const PvtDispatchLogConfig& log, int timeoutMs, bool starting);

void PvtLogTruncation(const PvtDispatchLogConfig& log, size_t segmentTotal, size_t loggedApprox);