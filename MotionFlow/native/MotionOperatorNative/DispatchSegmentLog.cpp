#include "DispatchSegmentLog.h"

#include "NativeAppLog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>

DispatchLogMode ParseDispatchLogMode(const std::string& s)
{
    std::string t;
    t.reserve(s.size());
    for (char c : s) {
        if (!std::isspace(static_cast<unsigned char>(c)))
            t.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (t.empty() || t == "summary" || t == "brief")
        return DispatchLogMode::Summary;
    if (t == "off" || t == "false" || t == "0" || t == "no")
        return DispatchLogMode::Off;
    return DispatchLogMode::All;
}

std::string FormatAxisValues(const std::vector<double>& pos, int axisCount, int maxAxes)
{
    const int n = std::max(0, std::min(axisCount, maxAxes));
    std::ostringstream os;
    os << std::fixed << std::setprecision(4);
    os << '[';
    for (int a = 0; a < n; ++a) {
        if (a)
            os << ',';
        const double v = a < static_cast<int>(pos.size()) ? pos[static_cast<size_t>(a)] : 0.0;
        os << v;
    }
    if (axisCount > n)
        os << ",…+" << (axisCount - n);
    os << ']';
    return os.str();
}

bool ShouldLogSegment(size_t index1Based, size_t total, DispatchLogMode mode)
{
    if (mode == DispatchLogMode::Off)
        return false;
    if (mode == DispatchLogMode::All && total <= 128)
        return true;
    if (mode == DispatchLogMode::Summary && total <= 32)
        return true;
    if (index1Based <= 5 || index1Based + 4 >= total)
        return true;
    if (index1Based % 100 == 0)
        return true;
    if (mode == DispatchLogMode::All && index1Based % 20 == 0)
        return true;
    return false;
}

namespace {

void LogLine(const char* category, const std::string& line)
{
    NativeAppLogInfo(category, line);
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

} // namespace

void LogDispatchBegin(const char* category, const char* op, DispatchLogMode mode, int axisCount, double speed,
    const std::string& interpMode, size_t pointCount, int bufferId, bool tcpSpeedMode)
{
    if (mode == DispatchLogMode::Off)
        return;
    std::ostringstream os;
    os << op << " log=" << (mode == DispatchLogMode::All ? "all" : "summary") << " points=" << pointCount
       << " axes=" << axisCount << " axisList=" << AxisList(axisCount) << " speed=" << speed
       << (tcpSpeedMode ? " (speed=TCP刀尖,→每段SetForceSpeed)" : " (speed=合成/关节,直写SetForceSpeed)")
       << " interpMode=" << interpMode;
    if (bufferId >= 0)
        os << " bufferId=" << bufferId;
    os << " (指令写入程序日志 category=" << category << ")";
    LogLine(category, os.str());
}

void LogDispatchMoveAbs(const char* category, DispatchLogMode mode, size_t segIndex, size_t segTotal, int axisCount,
    const std::vector<double>& from, const std::vector<double>& to, float forceSpeed, bool bufferedSp,
    double tcpSpeedNominal, bool tcpSpeedMode, double lTcp, double lJoint)
{
    if (!ShouldLogSegment(segIndex, segTotal, mode))
        return;
    const char* api = bufferedSp ? "ZAux_Direct_MoveAbsSp" : "ZAux_Direct_MoveAbs";
    std::ostringstream os;
    os << "seg " << segIndex << '/' << segTotal << ' ';
    if (tcpSpeedMode && tcpSpeedNominal > 0.) {
        os << "tcpV=" << std::fixed << std::setprecision(3) << tcpSpeedNominal << " lTcp=" << std::setprecision(4)
           << lTcp << " lEff=" << lJoint << " T=" << std::setprecision(4) << (lTcp / tcpSpeedNominal) << "s => ";
    }
    if (forceSpeed > 0.f) {
        os << "ZAux_Direct_SetForceSpeed(0," << std::fixed << std::setprecision(3) << forceSpeed << ") ";
        os << "ZAux_Direct_SetStartMoveSpeed/SetEndMoveSpeed(…) ";
    }
    os << api << '(' << axisCount << ",axes=" << AxisList(axisCount) << ",pos=" << FormatAxisValues(to, axisCount)
       << ')';
    if (!from.empty())
        os << " from=" << FormatAxisValues(from, axisCount);
    LogLine(category, os.str());
}

void LogDispatchMSpherical(const char* category, DispatchLogMode mode, size_t segIndex, size_t segTotal, int axisCount,
    const std::vector<double>& from, const std::vector<double>& mid, const std::vector<double>& endAbs, float endX,
    float endY, float endZ, float midX, float midY, float midZ, float helical4, float helical5, float forceSpeed,
    bool bufferedSp)
{
    if (!ShouldLogSegment(segIndex, segTotal, mode))
        return;
    const char* api = bufferedSp ? "ZAux_Direct_MSphericalSp" : "ZAux_Direct_MSpherical";
    std::ostringstream os;
    os << "seg " << segIndex << '/' << segTotal << ' ';
    if (forceSpeed > 0.f)
        os << "ZAux_Direct_SetForceSpeed(0," << forceSpeed << ") ";
    const int arcAxes = axisCount >= 3 ? 3 : axisCount;
    os << api << "(arcAxes=" << arcAxes << ",axes=" << AxisList(arcAxes) << ",relEnd=(" << endX << ',' << endY << ','
       << endZ << "),relMid=(" << midX << ',' << midY << ',' << midZ << "),helical4=" << helical4
       << ",helical5=" << helical5 << ')';
    os << " absEnd=" << FormatAxisValues(endAbs, axisCount);
    if (!from.empty())
        os << " from=" << FormatAxisValues(from, axisCount);
    if (!mid.empty())
        os << " mid=" << FormatAxisValues(mid, axisCount);
    LogLine(category, os.str());
}

void LogDispatchLocalSegment(const char* category, DispatchLogMode mode, size_t segIndex, size_t segTotal,
    int axisCount, const std::vector<double>& to, double speed)
{
    if (!ShouldLogSegment(segIndex, segTotal, mode))
        return;
    std::ostringstream os;
    os << "seg " << segIndex << '/' << segTotal << " LOCAL_SIM segment to=" << FormatAxisValues(to, axisCount)
       << " speed=" << speed;
    LogLine(category, os.str());
}

void LogDispatchTruncationNotice(const char* category, size_t total, size_t logged)
{
    NativeAppLogInfo(category,
        "下发指令日志已抽样：共 " + std::to_string(total) + " 段，约写入 " + std::to_string(logged) +
            " 条；算子参数 logCommands=all 且点数≤128 可逐段全打");
}