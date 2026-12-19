#pragma once

#include <cstddef>
#include <string>

/** C++ 后台 ReadAxes 采样轨迹（与 UI 刷新解耦）。 */
void ReadAxesHistory_ClearAll();
/** maxTrailPoses=0 表示不裁剪轨迹；>0 为滑动窗上限。samplePeriodMs 为后台采样间隔（仅用于采样调度）。 */
void ReadAxesHistory_Reset(const std::string& nodeId, std::size_t maxTrailPoses = 0, int samplePeriodMs = 0);
void ReadAxesHistory_AppendAxisJson(const std::string& nodeId, const std::string& axisDataJson);
/** 用板卡内存中的全精度位置写轨迹，axisDataJson 仅作 latestAxes 展示/端口镜像。 */
void ReadAxesHistory_AppendSample(const std::string& nodeId, int axisCount, const double* positions,
    const std::string& axisDataJson, const double* velocities = nullptr);

/** 返回 UTF-8 JSON：total=累计点数游标、trailWindow=滑动窗长度、poses=自 cursor 起新增点、latestAxes。 */
std::string ReadAxesHistory_BuildSyncJson(const std::string& nodeId, std::size_t cursor);