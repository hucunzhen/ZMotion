#pragma once

#include <cstddef>
#include <string>
#include <vector>

/** 0=关 1=摘要(短线全打/长线首末+抽样) 2=全量(大路径仍抽样，见 ShouldLogSegment) */
enum class DispatchLogMode : int { Off = 0, Summary = 1, All = 2 };

DispatchLogMode ParseDispatchLogMode(const std::string& s);

std::string FormatAxisValues(const std::vector<double>& pos, int axisCount, int maxAxes = 8);

bool ShouldLogSegment(size_t index1Based, size_t total, DispatchLogMode mode);

void LogDispatchBegin(const char* category, const char* op, DispatchLogMode mode, int axisCount, double speed,
    const std::string& interpMode, size_t pointCount, int bufferId = -1, bool tcpSpeedMode = false);

void LogDispatchMoveAbs(const char* category, DispatchLogMode mode, size_t segIndex, size_t segTotal, int axisCount,
    const std::vector<double>& from, const std::vector<double>& to, float forceSpeed, bool bufferedSp,
    double tcpSpeedNominal = 0., bool tcpSpeedMode = false, double lTcp = 0., double lJoint = 0.);

void LogDispatchMSpherical(const char* category, DispatchLogMode mode, size_t segIndex, size_t segTotal, int axisCount,
    const std::vector<double>& from, const std::vector<double>& mid, const std::vector<double>& endAbs, float endX,
    float endY, float endZ, float midX, float midY, float midZ, float helical4, float helical5, float forceSpeed,
    bool bufferedSp);

void LogDispatchLocalSegment(const char* category, DispatchLogMode mode, size_t segIndex, size_t segTotal,
    int axisCount, const std::vector<double>& to, double speed);

void LogDispatchTruncationNotice(const char* category, size_t total, size_t logged);