#include "PvtDispatchLog.h"

#include "../PlatformLog/PlatformLog.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace {

bool LogEnabled(const PvtDispatchLogConfig& log) { return log.logCommands > 0 && log.category; }

int LogMode(const PvtDispatchLogConfig& log) { return std::clamp(log.logCommands, 0, 2); }

bool ShouldLogSegment(size_t index1Based, size_t total, int mode)
{
    if (mode <= 0)
        return false;
    if (mode >= 2 && total <= 128)
        return true;
    if (mode == 1 && total <= 32)
        return true;
    if (index1Based <= 5 || index1Based + 4 >= total)
        return true;
    if (index1Based % 100 == 0)
        return true;
    if (mode >= 2 && index1Based % 20 == 0)
        return true;
    return false;
}

std::string AxisList(int axisCount)
{
    std::ostringstream os;
    os << '[';
    for (int a = 0; a < axisCount; ++a) {
        if (a)
            os << ',';
        os << a;
    }
    os << ']';
    return os.str();
}

std::string FormatFloats(const std::vector<float>& v, int axisCount, int maxAxes = 8)
{
    const int n = std::max(0, std::min(axisCount, maxAxes));
    std::ostringstream os;
    os << std::fixed << std::setprecision(4) << '[';
    for (int a = 0; a < n; ++a) {
        if (a)
            os << ',';
        const float x = a < static_cast<int>(v.size()) ? v[static_cast<size_t>(a)] : 0.f;
        os << x;
    }
    if (axisCount > n)
        os << ",…+" << (axisCount - n);
    os << ']';
    return os.str();
}

void Line(const PvtDispatchLogConfig& log, const std::string& text)
{
    if (!LogEnabled(log))
        return;
    PlatformLog::AppInfo(log.category, text.c_str());
}

} // namespace

void PvtLogDispatchPlan(const PvtDispatchLogConfig& log, int axisCount, double cmdSpeed, double tickMs,
    int batchSize, size_t segmentCount, bool tcpPathLength, int speedAxisCount, const PvtPlanStats* stats)
{
    if (!LogEnabled(log))
        return;
    std::ostringstream os;
    os << "PVT plan log=" << (LogMode(log) >= 2 ? "all" : "summary") << " segments=" << segmentCount
       << " axes=" << axisCount << " axisList=" << AxisList(axisCount) << " tickMs=" << std::fixed
       << std::setprecision(4) << tickMs << " batchSize=" << batchSize << " speed=" << cmdSpeed
       << (tcpPathLength ? " (speed=TCP刀尖→段时长/轴速)" : " (speed=关节合成)")
       << " speedAxisCount=" << speedAxisCount;
    if (stats) {
        os << " inPts=" << stats->inputPoints << " sumPlanMs=" << std::setprecision(1) << stats->sumPlanMs
           << " sumActMs=" << stats->sumActMs << " act/plan=" << std::setprecision(3) << stats->actOverPlan
           << " tgtTicks=" << stats->targetTicks;
        if (stats->actOverPlan > 1.2)
            os << " WARN_SLOW";
        if (stats->segmentCount > static_cast<size_t>(stats->targetTicks))
            os << " WARN_SEG_GT_TICKS";
    }
    os << " => ZAux_Direct_MultiMovePvtAbs (+可选 ZAux_Trigger)";
    Line(log, os.str());
}

void PvtLogTrigger(const PvtDispatchLogConfig& log)
{
    if (!LogEnabled(log))
        return;
    Line(log, "ZAux_Trigger() before PVT queue");
}

void PvtLogMultiMoveBatch(const PvtDispatchLogConfig& log, size_t batchIndex1, size_t batchTotal, size_t segOffset,
    size_t chunkLen, int axisCount, int moveLen)
{
    if (!LogEnabled(log))
        return;
    const int mode = LogMode(log);
    if (mode == 1 && batchTotal > 20 && batchIndex1 > 3 && batchIndex1 + 2 < batchTotal && batchIndex1 % 5 != 0)
        return;
    std::ostringstream os;
    os << "PVT batch " << batchIndex1 << '/' << batchTotal << " segOff=" << segOffset << " len=" << chunkLen
       << " ZAux_Direct_MultiMovePvtAbs(moveLen=" << moveLen << ",axisCount=" << axisCount
       << ",axes=" << AxisList(axisCount) << ')';
    Line(log, os.str());
}

void PvtLogSegment(const PvtDispatchLogConfig& log, size_t segIndex1, size_t segTotal, int axisCount,
    const PvtAbsSegment& seg, double tickMs)
{
    if (!ShouldLogSegment(segIndex1, segTotal, LogMode(log)))
        return;
    const double tMs = seg.ticks * tickMs;
    std::ostringstream os;
    os << "PVT seg " << segIndex1 << '/' << segTotal << " ticks=" << seg.ticks << " T=" << std::fixed
       << std::setprecision(2) << tMs << "ms absPos=" << FormatFloats(seg.absPos, axisCount) << " axisSpd="
       << FormatFloats(seg.axisSpeed, axisCount);
    Line(log, os.str());
}

void PvtLogWaitComplete(const PvtDispatchLogConfig& log, int timeoutMs, bool starting)
{
    if (!LogEnabled(log))
        return;
    if (starting)
        Line(log, "WaitAxesIdle(master=0) after PVT queue timeoutMs=" + std::to_string(timeoutMs));
    else
        Line(log, "WaitAxesIdle completed (PVT motion done)");
}

void PvtLogTruncation(const PvtDispatchLogConfig& log, size_t segmentTotal, size_t loggedApprox)
{
    if (!LogEnabled(log) || LogMode(log) <= 0)
        return;
    if (segmentTotal <= 32 || (LogMode(log) >= 2 && segmentTotal <= 128))
        return;
    std::ostringstream os;
    os << "PVT 下发指令日志已抽样：共 " << segmentTotal << " 段，约写入 " << loggedApprox
       << " 条；logCommands=all 且段数≤128 可逐段全打";
    Line(log, os.str());
}