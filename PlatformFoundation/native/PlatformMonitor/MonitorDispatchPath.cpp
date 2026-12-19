#include "MonitorDispatchPath.h"

#include "../PlatformLog/PlatformLog.h"
#include "../PlatformZMotion/PvtDispatch.h"
#include "../PlatformZMotion/TcpOffsetKinematics.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <sstream>

namespace {

std::atomic<int> g_dispatchCancel{0};

} // namespace

void MonitorDispatch_RequestCancel(int mode)
{
    if (mode <= 0)
        return;
    int cur = g_dispatchCancel.load(std::memory_order_acquire);
    while (cur < mode &&
           !g_dispatchCancel.compare_exchange_weak(cur, mode, std::memory_order_acq_rel)) {
    }
}

bool MonitorDispatch_IsCancelRequested()
{
    return g_dispatchCancel.load(std::memory_order_acquire) != 0;
}

void MonitorDispatch_ClearCancel()
{
    g_dispatchCancel.store(0, std::memory_order_release);
}

namespace {

double RowValue(const std::vector<double>& row, int axis)
{
    return axis >= 0 && axis < static_cast<int>(row.size()) ? row[static_cast<size_t>(axis)] : 0.0;
}

bool UseRotSeparateSp(int axisCount, int speedAxes, uint32_t rotSeparateSp)
{
    return rotSeparateSp != 0 && speedAxes > 0 && speedAxes < axisCount;
}

bool QueueLineMoveAbs(ZMotionBridge& z, ZmcHandle handle, int axisCount, int speedAxes, const float* pos, float segSp,
    bool useForceSp, uint32_t rotSeparateSp, std::string& err)
{
    if (UseRotSeparateSp(axisCount, speedAxes, rotSeparateSp)) {
        if (!z.MoveAbsMulti(handle, speedAxes, pos, err, useForceSp ? segSp : 0.f))
            return false;
        for (int a = speedAxes; a < axisCount; ++a) {
            if (!z.MoveAbsOne(handle, a, pos[a], err))
                return false;
        }
        return true;
    }
    return z.MoveAbsMulti(handle, axisCount, pos, err, useForceSp ? segSp : 0.f);
}

bool QueueLineMoveAbsSp(ZMotionBridge& z, ZmcHandle handle, int axisCount, int speedAxes, const float* pos,
    float segSp, uint32_t rotSeparateSp, std::string& err)
{
    if (UseRotSeparateSp(axisCount, speedAxes, rotSeparateSp))
        return z.MoveAbsSpLineWithAux(handle, axisCount, speedAxes, pos, segSp, err);
    return z.MoveAbsSpMulti(handle, axisCount, pos, segSp, err);
}

int ResolveSpeedAxisCount(int axisCount, int speedAxisCount)
{
    if (axisCount <= 0)
        return 0;
    if (speedAxisCount > 0)
        return std::min(speedAxisCount, axisCount);
    return axisCount;
}

int SpatialArcInterpAxisCount(int axisCount)
{
    return axisCount < 3 ? std::max(axisCount, 0) : 3;
}

double SegmentLength(const std::vector<double>& a, const std::vector<double>& b, int axisCount)
{
    double sum = 0.0;
    for (int i = 0; i < axisCount; ++i) {
        const double d = RowValue(a, i) - RowValue(b, i);
        sum += d * d;
    }
    return std::sqrt(sum);
}

float SegmentForceSpeed(double tcpSpeed, const std::vector<double>& from, const std::vector<double>& to,
    int jointLengthAxes, const TcpOffsetKinematics4* tcpKin)
{
    const float fallback = static_cast<float>(tcpSpeed > 0. ? tcpSpeed : 100.);
    if (!tcpKin)
        return fallback;
    const double lTcp = tcpKin->TcpDistance(from, to);
    const int lenAxes = std::max(1, jointLengthAxes);
    const double lEff = tcpKin->TcpSynthesisLengthMm(from, to, lenAxes);
    if (lTcp < 1e-9)
        return fallback;
    const double vTcp = tcpSpeed > 0. ? tcpSpeed : 100.;
    const double t = lTcp / vTcp;
    const float sp = static_cast<float>((t > 1e-12) ? (lEff / t) : vTcp);
    return sp < 1.f ? 1.f : sp;
}

std::vector<double> RowAsVector(const std::vector<double>& row, int axisCount)
{
    std::vector<double> v(static_cast<size_t>(axisCount), 0.0);
    for (int a = 0; a < axisCount; ++a)
        v[static_cast<size_t>(a)] = RowValue(row, a);
    return v;
}

std::string NormalizeInterpMode(const char* mode)
{
    std::string m = mode ? mode : "line";
    for (char& c : m)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (m == "spacearc" || m == "space_arc" || m == "arc3d" || m == "sphere" || m == "m_spherical")
        return "spaceArc";
    if (m == "pvt" || m == "pvtabs" || m == "multimovepvtabs")
        return "pvt";
    return "line";
}

PvtDispatchConfig MakePvtDispatchConfig(const PmonDispatchMappingHeader& hdr, const TcpOffsetKinematics4* tcpKin,
    int axisCount, bool waitComplete, const char* logCategory)
{
    PvtDispatchConfig cfg;
    cfg.plan.axisCount = axisCount;
    cfg.plan.cmdSpeed = hdr.speed > 0. ? hdr.speed : 100.;
    cfg.plan.speedAxisCount = hdr.speedAxisCount;
    cfg.plan.tickMs = hdr.pvtTickMs > 1e-4f ? static_cast<double>(hdr.pvtTickMs) : 1.;
    if (tcpKin && hdr.useTcpPathLength != 0) {
        cfg.plan.tcp.useTcpPathLength = true;
        cfg.plan.tcp.offsetX = tcpKin->offsetX;
        cfg.plan.tcp.offsetY = tcpKin->offsetY;
        cfg.plan.tcp.offsetZ = tcpKin->offsetZ;
        cfg.plan.tcp.rotAxis = tcpKin->rotAxis;
        cfg.plan.tcp.rotAbout = tcpKin->rotAbout;
    }
    cfg.waitComplete = waitComplete;
    cfg.triggerBeforeQueue = true;
    cfg.logCommands = hdr.logCommands;
    cfg.logCategory = logCategory ? logCategory : "DispatchPath";
    return cfg;
}

double ShortestAngleDeltaDeg(double fromDeg, double toDeg)
{
    double d = toDeg - fromDeg;
    d = std::fmod(d + 180.0, 360.0);
    if (d < 0.0)
        d += 360.0;
    d -= 180.0;
    return d;
}

bool RebaseRotaryAxisNearMpos(std::vector<std::vector<double>>& points, int axis, double mposOnAxis)
{
    if (points.empty() || axis < 0)
        return false;
    const double raw0 = RowValue(points[0], axis);
    const double adj0 = mposOnAxis + ShortestAngleDeltaDeg(mposOnAxis, raw0);
    const double shift = adj0 - raw0;
    if (std::abs(shift) < 1e-9)
        return false;
    for (auto& row : points) {
        if (static_cast<int>(row.size()) <= axis)
            row.resize(static_cast<size_t>(axis) + 1, 0.0);
        row[static_cast<size_t>(axis)] = RowValue(row, axis) + shift;
    }
    return true;
}

int SegmentTimeoutMs(const std::vector<double>& from, const std::vector<double>& to, int axisCount,
    double speed, const TcpOffsetKinematics4* tcpKin)
{
    const double vCmd = std::max(speed, 1e-3);
    double tSec = SegmentLength(from, to, axisCount) / vCmd;
    if (tcpKin) {
        const double lTcp = tcpKin->TcpDistance(from, to);
        const double lEff = tcpKin->TcpSynthesisLengthMm(from, to, axisCount);
        const int speedAxes = std::max(axisCount, 1);
        const float segSp = SegmentForceSpeed(speed, from, to, speedAxes, tcpKin);
        const double tTcp = lTcp > 1e-9 ? lTcp / vCmd : 0.;
        const double tJoint = (segSp > 1e-3f && lEff > 1e-9) ? lEff / static_cast<double>(segSp)
                                                             : (lEff > 1e-9 ? lEff / vCmd : 0.);
        tSec = std::max({tSec, tTcp, tJoint});
    }
    int ms = static_cast<int>(std::lround(tSec * 1000.0 * 2.5)) + 5000;
    ms = std::clamp(ms, 15000, 600000);
    return ms;
}

/** PVT 段速写在 MultiMovePvtAbs 里；轴 SPEED 只是上限。不能把刀尖 mm/s 设到旋转轴（否则段速>SPEED → rc=30001）。 */
float PvtAxisSpeedCeiling(double cmdSpeed)
{
    const double v = cmdSpeed > 1. ? cmdSpeed : 100.;
    return static_cast<float>(std::max(v * 50.0, 1000.0));
}

bool ApplyAxisSpeeds(ZMotionBridge& z, ZmcHandle h, int axisCount, float speed, const float* axisAccel,
    const float* axisDecel, int speedAxes, uint32_t rotSeparateSp, std::string& err)
{
    const float sp = speed > 0.f ? speed : 100.f;
    const float fallback = std::max(sp * 10.f, 100.f);
    const bool auxOwnSp = UseRotSeparateSp(axisCount, speedAxes, rotSeparateSp);
    std::ostringstream diag;
    diag << "dispatch SetSpeed/Accel axes=" << axisCount << " speed=" << sp;
    if (auxOwnSp)
        diag << " rotSeparateSp=1 setSpeedAxes=[0," << speedAxes << ")";
    PlatformLog::AppInfo("Monitor", diag.str().c_str());
    for (int a = 0; a < axisCount; ++a) {
        float acc = axisAccel ? axisAccel[a] : 0.f;
        float dec = axisDecel ? axisDecel[a] : 0.f;
        if (acc <= 0.f)
            acc = fallback;
        if (dec <= 0.f)
            dec = acc;
        const float axisSp = auxOwnSp && a >= speedAxes ? -1.f : sp;
        if (!z.ApplyAxisParams(h, a, axisSp, acc, dec, -1.f, err))
            return false;
    }
    return true;
}

std::vector<std::vector<double>> UnpackPoints(const PmonDispatchMappingHeader& hdr, const double* flat)
{
    std::vector<std::vector<double>> out;
    if (!flat || hdr.pointCount == 0 || hdr.axisCount <= 0)
        return out;
    out.reserve(hdr.pointCount);
    const size_t stride = static_cast<size_t>(hdr.axisCount);
    for (uint32_t i = 0; i < hdr.pointCount; ++i) {
        std::vector<double> row(stride);
        for (int a = 0; a < hdr.axisCount; ++a)
            row[static_cast<size_t>(a)] = flat[i * stride + static_cast<size_t>(a)];
        out.push_back(std::move(row));
    }
    return out;
}

MonitorDispatchResult Fail(int rc, const std::string& msg)
{
    MonitorDispatchResult r;
    r.rc = rc;
    r.message = msg;
    return r;
}

int CallCancelAll(ZmcHandle handle, int axisCount)
{
    std::string err;
    ZMotionBridge::Instance().CancelAll(handle, axisCount, err);
    return 0;
}

int CallCancelAllSehs(ZmcHandle handle, int axisCount)
{
    __try {
        return CallCancelAll(handle, axisCount);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

MonitorDispatchResult UserStopResult(ZMotionBridge& z, ZmcHandle handle, int axisCount)
{
    (void)z;
    const int mode = g_dispatchCancel.exchange(0, std::memory_order_acq_rel);
    if (mode <= 0)
        return {0, {}};
    if (mode >= 2) {
        PlatformLog::AppInfo("Monitor", "DispatchPath cancel: stop motion");
        if (CallCancelAllSehs(handle, axisCount) != 0)
            PlatformLog::AppWarn("Monitor", "CancelAll raised an exception");
        return {901, "stopped by user"};
    }
    PlatformLog::AppInfo("Monitor", "DispatchPath cancel: release wait");
    return {901, "dispatch released by user"};
}

MonitorDispatchResult FailOrUserStop(ZMotionBridge& z, ZmcHandle handle, int axisCount, int rc,
    const std::string& err, const char* fallback)
{
    if (rc == 901 || MonitorDispatch_IsCancelRequested()) {
        if (auto stopped = UserStopResult(z, handle, axisCount); stopped.rc != 0)
            return stopped;
    }
    return Fail(rc, err.empty() ? fallback : err);
}

MonitorDispatchResult RunPathSync(ZmcHandle handle, int serviceAxisCount, float defaultSpeed,
    const float* axisAccelPerAxis, const float* axisDecelPerAxis, const PmonDispatchMappingHeader& hdr,
    std::vector<std::vector<double>> points, const TcpOffsetKinematics4* tcpKin)
{
    const int axisCount = std::min(hdr.axisCount, serviceAxisCount);
    if (axisCount <= 0 || axisCount > static_cast<int>(kPmonMaxDispatchAxes))
        return Fail(2, "invalid axisCount");
    if (points.empty())
        return Fail(3, "no points");
    const std::string mode = NormalizeInterpMode(hdr.interpMode);
    if (mode == "spaceArc" && (axisCount < 3 || points.size() < 3))
        return Fail(5, "spaceArc needs axisCount>=3 and >=3 points");

    auto& z = ZMotionBridge::Instance();
    std::string err;
    const float pathSpeed = static_cast<float>(hdr.speed > 0. ? hdr.speed : defaultSpeed);
    const float applySpeed = mode == "pvt" ? PvtAxisSpeedCeiling(pathSpeed) : pathSpeed;
    const int speedAxesForApply = ResolveSpeedAxisCount(axisCount, hdr.speedAxisCount);
    if (!ApplyAxisSpeeds(z, handle, axisCount, applySpeed, axisAccelPerAxis, axisDecelPerAxis, speedAxesForApply,
            hdr.rotSeparateSp, err))
        return Fail(12, err);
    if (mode == "spaceArc" && !z.HasMSpherical())
        return Fail(17, "MSpherical missing in zauxdll");

    if (hdr.rotaryUnwrapAxis >= 0 && hdr.rotaryUnwrapAxis < axisCount) {
        float mpos = 0.f;
        float ms = 0.f;
        if (z.ReadAxis(handle, hdr.rotaryUnwrapAxis, true, mpos, ms, err))
            RebaseRotaryAxisNearMpos(points, hdr.rotaryUnwrapAxis, mpos);
    }

    const int speedAxes = ResolveSpeedAxisCount(axisCount, hdr.speedAxisCount);
    int axesList[32]{};
    for (int a = 0; a < axisCount; ++a)
        axesList[a] = a;

    std::vector<double> curPos(static_cast<size_t>(axisCount), 0.0);
    for (int a = 0; a < axisCount; ++a) {
        float mpos = 0.f;
        float ms = 0.f;
        if (!z.ReadAxis(handle, a, true, mpos, ms, err))
            return Fail(14, err);
        curPos[static_cast<size_t>(a)] = mpos;
    }

    if (mode == "pvt") {
        if (!z.HasMultiMovePvtAbs())
            return Fail(19, "MultiMovePvtAbs unavailable");
        if (hdr.rotSeparateSp != 0)
            PlatformLog::AppInfo("Monitor", "interpMode=pvt ignores rotSeparateSp");
        PvtDispatchConfig cfg = MakePvtDispatchConfig(hdr, tcpKin, axisCount, true, "DispatchPath");
        cfg.plan.smooth = true;
        cfg.plan.limits.axisSpeed.assign(axisCount,applySpeed);
        if(axisAccelPerAxis) cfg.plan.limits.axisAccel.assign(axisAccelPerAxis,axisAccelPerAxis+axisCount);
        if(axisDecelPerAxis) cfg.plan.limits.axisDecel.assign(axisDecelPerAxis,axisDecelPerAxis+axisCount);
        auto cancel = [] { return MonitorDispatch_IsCancelRequested(); };
        const int qrc = DispatchPvtAbsPath(z, handle, axisCount, curPos, points, cfg, cancel, err);
        if (qrc != 0)
            return FailOrUserStop(z, handle, axisCount, qrc, err, "pvt dispatch failed");
        std::ostringstream os;
        os << "DispatchPath(sync) pvt points=" << points.size() << " axes=" << axisCount;
        return {0, os.str()};
    }

    auto waitSegment = [&](const std::vector<double>& toPos) -> int {
        if (MonitorDispatch_IsCancelRequested())
            return 901;
        const int ms = SegmentTimeoutMs(curPos, toPos, axisCount, hdr.speed, tcpKin);
        // 多轴 line MoveAbs 为插补主轴队列：从轴 merge，仅主轴 0 idle 表示本段结束（从轴 GetIfIdle 常误报）。
        if (!z.WaitAxesIdle(handle, axisCount, ms, err, 0))
            return MonitorDispatch_IsCancelRequested() ? 901 : 16;
        curPos = toPos;
        return 0;
    };

    if (mode == "line") {
        for (const auto& row : points) {
            if (MonitorDispatch_IsCancelRequested())
                return UserStopResult(z, handle, axisCount);
            const auto toPos = RowAsVector(row, axisCount);
            std::vector<float> pos(static_cast<size_t>(axisCount));
            for (int a = 0; a < axisCount; ++a)
                pos[static_cast<size_t>(a)] = static_cast<float>(toPos[static_cast<size_t>(a)]);
            const float segSp =
                tcpKin ? SegmentForceSpeed(hdr.speed, curPos, toPos, speedAxes, tcpKin) : pathSpeed;
            if (!QueueLineMoveAbs(z, handle, axisCount, speedAxes, pos.data(), segSp, tcpKin != nullptr,
                    hdr.rotSeparateSp, err))
                return FailOrUserStop(z, handle, axisCount, 15, err, "move failed");
            if (int wrc = waitSegment(toPos))
                return FailOrUserStop(z, handle, axisCount, wrc, err, "segment wait timeout");
        }
    } else {
        if (MonitorDispatch_IsCancelRequested())
            return UserStopResult(z, handle, axisCount);
        const auto first = RowAsVector(points[0], axisCount);
        {
            std::vector<float> pos(static_cast<size_t>(axisCount));
            for (int a = 0; a < axisCount; ++a)
                pos[static_cast<size_t>(a)] = static_cast<float>(first[static_cast<size_t>(a)]);
            if (!z.MoveAbsMulti(handle, axisCount, pos.data(), err))
                return FailOrUserStop(z, handle, axisCount, 15, err, "move failed");
            if (int wrc = waitSegment(first))
                return FailOrUserStop(z, handle, axisCount, wrc, err, "segment wait timeout");
        }
        const int arcAxes = SpatialArcInterpAxisCount(axisCount);
        for (size_t base = 0; base + 2 < points.size(); base += 2) {
            if (MonitorDispatch_IsCancelRequested())
                return UserStopResult(z, handle, axisCount);
            const std::vector<double> endAbs = RowAsVector(points[base + 2], axisCount);
            const float endX = static_cast<float>(RowValue(endAbs, 0) - RowValue(curPos, 0));
            const float endY = static_cast<float>(RowValue(endAbs, 1) - RowValue(curPos, 1));
            const float endZ = static_cast<float>(RowValue(endAbs, 2) - RowValue(curPos, 2));
            const float midX =
                static_cast<float>(RowValue(points[base + 1], 0) - RowValue(curPos, 0));
            const float midY =
                static_cast<float>(RowValue(points[base + 1], 1) - RowValue(curPos, 1));
            const float midZ =
                static_cast<float>(RowValue(points[base + 1], 2) - RowValue(curPos, 2));
            float h4 = 0.f;
            float h5 = 0.f;
            if (axisCount >= 4)
                h4 = static_cast<float>(RowValue(endAbs, 3) - RowValue(curPos, 3));
            if (axisCount >= 5)
                h5 = static_cast<float>(RowValue(endAbs, 4) - RowValue(curPos, 4));
            const float segSp =
                tcpKin ? SegmentForceSpeed(hdr.speed, curPos, endAbs, speedAxes, tcpKin) : pathSpeed;
            if (!z.MSphericalRel(handle, arcAxes, axesList, endX, endY, endZ, midX, midY, midZ, 0, h4, h5, err,
                    tcpKin ? segSp : 0.f))
                return FailOrUserStop(z, handle, axisCount, 15, err, "arc failed");
            if (int wrc = waitSegment(endAbs))
                return FailOrUserStop(z, handle, axisCount, wrc, err, "arc wait timeout");
        }
        for (size_t j = 3; j < points.size(); ++j) {
            if (MonitorDispatch_IsCancelRequested())
                return UserStopResult(z, handle, axisCount);
            const auto toPos = RowAsVector(points[j], axisCount);
            std::vector<float> pos(static_cast<size_t>(axisCount));
            for (int a = 0; a < axisCount; ++a)
                pos[static_cast<size_t>(a)] = static_cast<float>(toPos[static_cast<size_t>(a)]);
            if (!z.MoveAbsMulti(handle, axisCount, pos.data(), err))
                return FailOrUserStop(z, handle, axisCount, 15, err, "move failed");
            if (int wrc = waitSegment(toPos))
                return FailOrUserStop(z, handle, axisCount, wrc, err, "tail wait timeout");
        }
    }
    std::ostringstream os;
    os << "DispatchPath(sync) points=" << points.size() << " mode=" << mode << " axes=" << axisCount;
    return {0, os.str()};
}

MonitorDispatchResult RunPathBuffer(ZmcHandle handle, int serviceAxisCount, float defaultSpeed,
    const float* axisAccelPerAxis, const float* axisDecelPerAxis,
    std::unordered_map<int, MonitorPathBufferSlot>& buffers, const PmonDispatchMappingHeader& hdr,
    std::vector<std::vector<double>> points, const TcpOffsetKinematics4* tcpKin)
{
    const int axisCount = std::min(hdr.axisCount, serviceAxisCount);
    const int bufferId = hdr.bufferId;
    if (bufferId < 0 || bufferId > 31)
        return Fail(2, "invalid bufferId");
    if (axisCount <= 0)
        return Fail(2, "invalid axisCount");
    if (points.empty())
        return Fail(3, "no points");
    const std::string mode = NormalizeInterpMode(hdr.interpMode);
    auto& z = ZMotionBridge::Instance();
    if (mode == "pvt") {
        if (!z.HasMultiMovePvtAbs())
            return Fail(19, "MultiMovePvtAbs unavailable");
    } else {
        if (!z.HasBufferedMove())
            return Fail(19, "MoveAbsSp unavailable");
        if (mode == "spaceArc" && !z.HasMSphericalSp())
            return Fail(17, "MSphericalSp missing");
    }

    MonitorPathBufferSlot& slot = buffers[bufferId];
    const bool append = hdr.append != 0;
    if (append) {
        if (!slot.chainOpen || slot.axisCount != axisCount)
            return Fail(6, "buffer append requires open chain");
    } else {
        slot.chainOpen = true;
        slot.axisCount = axisCount;
    }

    std::string err;
    const float defaultSp = static_cast<float>(hdr.speed > 0. ? hdr.speed : defaultSpeed);
    const float applySpeed = mode == "pvt" ? PvtAxisSpeedCeiling(defaultSp) : defaultSp;
    const int speedAxes = ResolveSpeedAxisCount(axisCount, hdr.speedAxisCount);
    if (!ApplyAxisSpeeds(z, handle, axisCount, applySpeed, axisAccelPerAxis, axisDecelPerAxis, speedAxes,
            hdr.rotSeparateSp, err))
        return Fail(12, err);

    constexpr int kMaster = 0;
    constexpr int kBufWaitMs = 60000;
    int axesList[32]{};
    for (int a = 0; a < axisCount; ++a)
        axesList[a] = a;

    if (!append) {
        if (mode == "pvt") {
            if (!z.CancelClearBuffer(handle, 0, err))
                return Fail(15, err);
        } else {
            for (int a = 0; a < axisCount; ++a) {
                if (!z.CancelClearBuffer(handle, a, err))
                    return Fail(15, err);
            }
        }
        slot.plannedPos.resize(static_cast<size_t>(axisCount));
        for (int a = 0; a < axisCount; ++a) {
            float mpos = 0.f;
            float ms = 0.f;
            if (!z.ReadAxis(handle, a, true, mpos, ms, err))
                return Fail(14, err);
            slot.plannedPos[static_cast<size_t>(a)] = mpos;
        }
        if (hdr.rotaryUnwrapAxis >= 0 && hdr.rotaryUnwrapAxis < axisCount) {
            RebaseRotaryAxisNearMpos(points, hdr.rotaryUnwrapAxis,
                slot.plannedPos[static_cast<size_t>(hdr.rotaryUnwrapAxis)]);
        }
    } else if (slot.plannedPos.size() != static_cast<size_t>(axisCount)) {
        slot.plannedPos.resize(static_cast<size_t>(axisCount), 0.0);
    }

    std::vector<double> plannedPos = slot.plannedPos;

    if (mode == "pvt") {
        if (hdr.rotSeparateSp != 0)
            PlatformLog::AppInfo("Monitor", "interpMode=pvt ignores rotSeparateSp");
        PvtDispatchConfig cfg =
            MakePvtDispatchConfig(hdr, tcpKin, axisCount, hdr.waitComplete != 0, "DispatchBuffer");
        cfg.plan.smooth = !append && hdr.waitComplete != 0;
        cfg.plan.limits.axisSpeed.assign(axisCount,applySpeed);
        if(axisAccelPerAxis) cfg.plan.limits.axisAccel.assign(axisAccelPerAxis,axisAccelPerAxis+axisCount);
        if(axisDecelPerAxis) cfg.plan.limits.axisDecel.assign(axisDecelPerAxis,axisDecelPerAxis+axisCount);
        auto cancel = [] { return MonitorDispatch_IsCancelRequested(); };
        const int qrc = DispatchPvtAbsPath(z, handle, axisCount, plannedPos, points, cfg, cancel, err);
        if (qrc != 0)
            return FailOrUserStop(z, handle, axisCount, qrc, err, "pvt buffer failed");
        plannedPos = points.empty() ? plannedPos : RowAsVector(points.back(), axisCount);
        slot.plannedPos = plannedPos;
        std::ostringstream os;
        os << "DispatchPathBuffer pvt id=" << bufferId << " points=" << points.size() << " axes=" << axisCount;
        return {0, os.str()};
    }

    auto queueLine = [&](const std::vector<double>& row) -> int {
        if (MonitorDispatch_IsCancelRequested())
            return 901;
        const int needBuf = UseRotSeparateSp(axisCount, speedAxes, hdr.rotSeparateSp) ? 2 : 1;
        if (!z.WaitBufferSpace(handle, kMaster, kBufWaitMs, err, needBuf))
            return MonitorDispatch_IsCancelRequested() ? 901 : 18;
        const auto toPos = RowAsVector(row, axisCount);
        std::vector<float> pos(static_cast<size_t>(axisCount));
        for (int a = 0; a < axisCount; ++a)
            pos[static_cast<size_t>(a)] = static_cast<float>(toPos[static_cast<size_t>(a)]);
        const float segSp =
            tcpKin ? SegmentForceSpeed(hdr.speed, plannedPos, toPos, speedAxes, tcpKin) : defaultSp;
        if (!QueueLineMoveAbsSp(z, handle, axisCount, speedAxes, pos.data(), segSp, hdr.rotSeparateSp, err))
            return 15;
        plannedPos = toPos;
        return 0;
    };

    auto queueArc = [&](const std::vector<double>& cur, const std::vector<double>& midRow,
                          const std::vector<double>& endRow) -> int {
        if (MonitorDispatch_IsCancelRequested())
            return 901;
        if (!z.WaitBufferSpace(handle, kMaster, kBufWaitMs, err, 1))
            return MonitorDispatch_IsCancelRequested() ? 901 : 18;
        const auto endAbs = RowAsVector(endRow, axisCount);
        const float segSp =
            tcpKin ? SegmentForceSpeed(hdr.speed, cur, endAbs, speedAxes, tcpKin) : defaultSp;
        const int arcAxes = SpatialArcInterpAxisCount(axisCount);
        const float endX = static_cast<float>(RowValue(endAbs, 0) - RowValue(cur, 0));
        const float endY = static_cast<float>(RowValue(endAbs, 1) - RowValue(cur, 1));
        const float endZ = static_cast<float>(RowValue(endAbs, 2) - RowValue(cur, 2));
        const float midX = static_cast<float>(RowValue(midRow, 0) - RowValue(cur, 0));
        const float midY = static_cast<float>(RowValue(midRow, 1) - RowValue(cur, 1));
        const float midZ = static_cast<float>(RowValue(midRow, 2) - RowValue(cur, 2));
        float h4 = 0.f;
        float h5 = 0.f;
        if (axisCount >= 4)
            h4 = static_cast<float>(RowValue(endAbs, 3) - RowValue(cur, 3));
        if (axisCount >= 5)
            h5 = static_cast<float>(RowValue(endAbs, 4) - RowValue(cur, 4));
        if (!z.MSphericalSpRel(handle, arcAxes, axesList, endX, endY, endZ, midX, midY, midZ, 0, h4, h5, segSp, err))
            return 15;
        plannedPos = endAbs;
        return 0;
    };

    int qrc = 0;
    if (mode == "line") {
        for (const auto& row : points) {
            if ((qrc = queueLine(row)) != 0)
                break;
        }
    } else if (!append) {
        if ((qrc = queueLine(points[0])) == 0) {
            size_t lastArcEnd = 0;
            for (size_t base = 0; qrc == 0 && base + 2 < points.size(); base += 2) {
                lastArcEnd = base + 2;
                qrc = queueArc(plannedPos, points[base + 1], points[base + 2]);
            }
            for (size_t j = lastArcEnd + 1; qrc == 0 && j < points.size(); ++j)
                qrc = queueLine(points[j]);
        }
    } else {
        for (size_t i = 0; qrc == 0 && i + 1 < points.size(); i += 2)
            qrc = queueArc(plannedPos, points[i], points[i + 1]);
    }

    if (qrc != 0)
        return FailOrUserStop(z, handle, axisCount, qrc, err, "buffer queue failed");

    slot.plannedPos = plannedPos;
    if (hdr.waitComplete != 0) {
        if (MonitorDispatch_IsCancelRequested())
            return UserStopResult(z, handle, axisCount);
        if (!z.WaitAxesIdle(handle, axisCount, 600000, err, 0))
            return FailOrUserStop(z, handle, axisCount, 16, err, "wait buffer complete timeout");
        slot.chainOpen = false;
    }

    std::ostringstream os;
    os << "DispatchPathBuffer id=" << bufferId << " points=" << points.size() << " mode=" << mode
       << " wait=" << (hdr.waitComplete != 0 ? "1" : "0");
    return {0, os.str()};
}

} // namespace

MonitorDispatchResult MonitorExecuteDispatchMapping(ZmcHandle handle, int serviceAxisCount, float defaultSpeed,
    const float* axisAccelPerAxis, const float* axisDecelPerAxis,
    std::unordered_map<int, MonitorPathBufferSlot>& pathBuffers, const PmonDispatchMappingHeader& hdr,
    const double* pointsRowMajor)
{
    if (hdr.magic != kPmonMagic || hdr.version != kPmonDispatchMappingVersion)
        return Fail(10, "bad dispatch mapping header");
    if (hdr.ready != 1)
        return Fail(10, "dispatch mapping not ready");
    if (hdr.pointCount == 0 || hdr.pointCount > kPmonMaxDispatchPoints)
        return Fail(11, "invalid pointCount");
    if (hdr.axisCount <= 0 || hdr.axisCount > static_cast<int>(kPmonMaxDispatchAxes))
        return Fail(11, "invalid axisCount");

    TcpOffsetKinematics4 tcp;
    const TcpOffsetKinematics4* tcpPtr = nullptr;
    if (hdr.useTcpPathLength != 0) {
        tcp.offsetX = hdr.tcpOffsetX;
        tcp.offsetY = hdr.tcpOffsetY;
        tcp.offsetZ = hdr.tcpOffsetZ;
        tcp.rotAxis = hdr.tcpRotAxis;
        tcp.rotAbout = hdr.tcpRotAbout ? hdr.tcpRotAbout : 'Z';
        tcpPtr = &tcp;
    }

    ZMotionBridge::Instance().SetAbortProbe([] { return MonitorDispatch_IsCancelRequested(); });
    auto points = UnpackPoints(hdr, pointsRowMajor);
    PlatformLog::AppInfo("Monitor",
        ("DispatchPath begin kind=" + std::to_string(static_cast<uint32_t>(hdr.kind)) + " points=" +
            std::to_string(hdr.pointCount) + " axes=" + std::to_string(hdr.axisCount))
            .c_str());

    if (hdr.kind == PmonDispatchKind::PathBuffer)
        return RunPathBuffer(handle, serviceAxisCount, defaultSpeed, axisAccelPerAxis, axisDecelPerAxis, pathBuffers,
            hdr, std::move(points), tcpPtr);
    return RunPathSync(handle, serviceAxisCount, defaultSpeed, axisAccelPerAxis, axisDecelPerAxis, hdr,
        std::move(points), tcpPtr);
}