#include "MotionBoard.h"

#include "DispatchSegmentLog.h"
#include "NativeAppLog.h"
#include "TcpOffsetKinematics.h"
#include "FlowRunScope.h"
#include "MonitorLink.h"
#include "MotionAppConfig.h"
#include "../../../PlatformFoundation/native/PlatformZMotion/ZMotionBridge.h"
#include "../../../PlatformFoundation/native/PlatformZMotion/PvtDispatch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <thread>

int MotionBoard::RequireConnected()
{
    if (!connected_) {
        lastMessage_ = "not connected";
        return 1;
    }
    return 0;
}

namespace {

std::string NormLink(const std::string& linkKind)
{
    std::string s = linkKind.empty() ? "simulator" : linkKind;
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool SameConnectTarget(const std::string& aLink, const std::string& aEp, const std::string& bLink,
    const std::string& bEp)
{
    if (_stricmp(aEp.c_str(), bEp.c_str()) != 0)
        return false;
    if (NormLink(aLink) == NormLink(bLink))
        return true;
  // simulator / rtsys / ethernet 均走 ZMotion 网口，同 IP 视为同一会话
    return UseZMotionLink(aLink) && UseZMotionLink(bLink);
}

} // namespace

int MotionBoard::Connect(const std::string& linkKind, const std::string& endpoint, int timeoutMs,
    double zmotionUnits)
{
    std::string reqLink = linkKind.empty() ? "simulator" : linkKind;
    std::string reqEp = endpoint;
    int reqTimeout = timeoutMs;
    double reqUnits = zmotionUnits;
    MotionAppConfig::Instance().ApplyConnectParams(reqLink, reqEp, reqTimeout, reqUnits);
    if (reqTimeout <= 0)
        reqTimeout = 3000;

    const std::string norm = NormLink(reqLink);
    const bool linkDirect = norm == "local" || UseZMotionLink(reqLink);
    const bool useMonCfg = MotionAppConfig::Instance().UseMonitorBackend();
    const bool reqMonitor = norm == "monitor" || (useMonCfg && !linkDirect);
    NativeAppLogInfo("Connect",
        "begin link=" + reqLink + " endpoint=" + reqEp + " timeoutMs=" + std::to_string(reqTimeout) +
            " backend=" + (reqMonitor ? "monitor" : "direct") +
            " motion.backend=" + (useMonCfg ? "monitor" : "direct"));
    if (useMonCfg && !reqMonitor) {
        NativeAppLogInfo("Connect",
            "motion.backend=monitor 但 Connect 仍 ZMotion 直连（link=" + reqLink +
                "）；Studio 轨迹下发需要第二条网口连接，与 PlatformMonitor 并行，可能 OpenEth 阻塞");
    }
    if (reqMonitor) {
        std::string err;
        if (connected_) {
            if (useMonitor_ && endpoint_ == reqEp) {
                if (int xrc = MonitorLink::AcquireExclusive("MotionFlow", err)) {
                    lastMessage_ = err;
                    return xrc;
                }
                lastMessage_ = "already connected via PlatformMonitor";
                return 0;
            }
            lastMessage_ = "already connected to " + endpoint_ + "; run Motion.Disconnect first";
            return 2;
        }
        if (int rc = MonitorLink::AttachWithWait(reqTimeout, err)) {
            lastMessage_ = err;
            return 11;
        }
        if (int prc = MonitorLink::Ping(err)) {
            MonitorLink::Detach();
            lastMessage_ = err;
            return 12;
        }
        if (int xrc = MonitorLink::AcquireExclusive("MotionFlow", err)) {
            MonitorLink::Detach();
            lastMessage_ = err;
            return xrc;
        }
        useMonitor_ = true;
        useZMotion_ = false;
        zmcHandle_ = nullptr;
        linkKind_ = "monitor";
        endpoint_ = reqEp;
        connected_ = true;
        zmotionUnits_ = static_cast<float>(std::max(reqUnits, 1.0));
        axisCount_ = MotionAppConfig::Instance().DefaultAxisCount();
        EnsureAxisState(axisCount_);
        lastMessage_ = "connected via PlatformMonitor (config " +
                       MotionAppConfig::Instance().ConfigPath() + ", endpoint=" + endpoint_ + ")";
        return 0;
    }

    const bool reqZmotion = UseZMotionLink(reqLink);
    reqEp = reqZmotion ? ResolveZMotionIp(reqEp) : reqEp;
    if (!reqZmotion && reqEp.empty() && connected_)
        reqEp = endpoint_;

    if (connected_) {
        if (reqZmotion == useZMotion_ && SameConnectTarget(reqLink, reqEp, linkKind_, endpoint_)) {
            linkKind_ = reqLink;
            zmotionUnits_ = static_cast<float>(std::max(zmotionUnits, 1.0));
            if (useZMotion_ && zmcHandle_) {
                if (int rc = InitZMotionAxes(axisCount_, 100.0))
                    return rc;
            }
            lastMessage_ = "already connected to " + endpoint_ + " (session reused)";
            return 0;
        }
        lastMessage_ = "already connected to " + endpoint_ + "; run Motion.Disconnect first";
        return 2;
    }

    linkKind_ = reqLink;
    useZMotion_ = reqZmotion;
    const std::string targetEp = reqEp;

    if (useZMotion_) {
        auto& z = ZMotionBridge::Instance();
        z.SetAbortProbe([] { return FlowRunScope::ShouldAbort(); });
        std::string zerr;
        if (!z.EnsureLoaded(zerr)) {
            lastMessage_ = zerr;
            useZMotion_ = false;
            return 11;
        }
        const std::string ip = targetEp;
        ZmcHandle h = nullptr;
        if (!z.OpenEth(ip, reqTimeout, h, zerr)) {
            lastMessage_ = zerr +
                           " (先运行「启动仿真器」算子，或手动打开 zsimu；rc=20008 多为未启动/未就绪)";
            useZMotion_ = false;
            return 12;
        }
        zmcHandle_ = h;
        endpoint_ = ip;
        connected_ = true;
        zmotionUnits_ = static_cast<float>(std::max(zmotionUnits, 1.0));
        EnsureAxisState(axisCount_);
        if (int rc = InitZMotionAxes(axisCount_, 100.0))
            return rc;
        std::ostringstream os;
        os << "connected RTSys/ZMotion (" << linkKind_ << " -> " << endpoint_ << ", units="
           << zmotionUnits_ << ")";
        lastMessage_ = os.str();
        return 0;
    }
    if (targetEp.empty()) {
        lastMessage_ = "endpoint is empty";
        return 1;
    }
    endpoint_ = targetEp;
    connected_ = true;
    EnsureAxisState(axisCount_);
    std::ostringstream os;
    os << "connected (" << linkKind_ << " -> " << endpoint_ << ", internal sim)";
    lastMessage_ = os.str();
    return 0;
}

int MotionBoard::Disconnect()
{
    if (!connected_) {
        lastMessage_ = "not connected";
        return 1;
    }
    // A direct MPOS connection can still dispatch via the monitor backend.
    // Release only the lease acquired for this board, leaving shared telemetry attached.
    if (!useMonitor_ && dispatchLease_ != 0 && dispatchLease_ == PMON_Client_GetLeaseToken()) {
        std::string err;
        if (int rc = MonitorLink::ReleaseExclusive(err)) {
            lastMessage_ = err;
            return rc;
        }
    }
    dispatchLease_ = 0;
    if (useMonitor_) {
        MonitorLink::Detach();
        useMonitor_ = false;
    }
    if (UsingZMotion()) {
        ZMotionBridge::Instance().Close(zmcHandle_);
        zmcHandle_ = nullptr;
    }
    lastMessage_ = "disconnected from " + endpoint_;
    endpoint_.clear();
    linkKind_.clear();
    useZMotion_ = false;
    connected_ = false;
    axisPos_.clear();
    axisVel_.clear();
    axisEnabled_.clear();
    axisMoving_.clear();
    axisAlarm_.clear();
    lastAxisDataJson_.clear();
    lastDataJson_.clear();
    pathBufferSlots_.clear();
    return 0;
}

void MotionBoard::EnsureAxisState(int axisCount)
{
    if (axisCount <= 0)
        axisCount = 4;
    if (axisCount > 32)
        axisCount = 32;
    axisCount_ = axisCount;
    const size_t n = static_cast<size_t>(axisCount);
    if (axisPos_.size() != n) {
        axisPos_.assign(n, 0.0);
        axisVel_.assign(n, 0.0);
        axisEnabled_.assign(n, true);
        axisMoving_.assign(n, false);
        axisAlarm_.assign(n, 0);
        simFwdIn_.assign(n, -1);
        simRevIn_.assign(n, -1);
        simDatumIn_.assign(n, -1);
        simFsLimit_.assign(n, 1e30);
        simRsLimit_.assign(n, -1e30);
    }
    if (digitalIn_.size() < 32)
        digitalIn_.assign(32, 0);
    if (digitalOut_.size() < 32)
        digitalOut_.assign(32, 0);
}

bool MotionBoard::IsAxisIdleUnlocked(int axis) const
{
    if (axis < 0 || axis >= axisCount_)
        return true;
    if (useMonitor_) {
        PmonSnapshotView snap{};
        std::string err;
        if (MonitorLink::ReadSnapshot(snap, err) != 0)
            return !axisMoving_[static_cast<size_t>(axis)];
        if (axis >= static_cast<int>(snap.axisCount))
            return true;
        return snap.axes[axis].idle != 0;
    }
    if (useZMotion_ && zmcHandle_) {
        bool complete = false;
        std::string err;
        if (ZMotionBridge::Instance().IsAxisMotionComplete(zmcHandle_, axis, complete, err))
            return complete;
    }
    return !axisMoving_[static_cast<size_t>(axis)];
}

bool MotionBoard::IsAxisIdle(int axis) const
{
    std::shared_lock<BoardRwLock> lock(mu_);
    return IsAxisIdleUnlocked(axis);
}

bool MotionBoard::AllAxesIdle(int axisCount) const
{
    std::shared_lock<BoardRwLock> lock(mu_);
    for (int a = 0; a < axisCount; ++a) {
        if (!IsAxisIdleUnlocked(a))
            return false;
    }
    return true;
}

int MotionBoard::WaitAllAxesIdle(int axisCount, int timeoutMs, int onlyAxis, const char* diagTag)
{
    if (axisCount <= 0 || axisCount > 32) {
        return 2;
    }
    const auto started = std::chrono::steady_clock::now();
    const auto deadline = started + std::chrono::milliseconds(timeoutMs);
    auto lastDiag = started;
    while (std::chrono::steady_clock::now() < deadline) {
        if (FlowRunScope::ShouldAbort()) {
            lastMessage_ = "flow stopped by user";
            if (FlowRunScope::ShouldStopMotion())
                Stop(-1, false);
            return FlowRunScope::kUserStoppedRc;
        }
        bool allIdle = false;
        {
            std::shared_lock<BoardRwLock> lock(mu_);
            allIdle = true;
            for (int a = 0; a < axisCount; ++a) {
                if (onlyAxis >= 0 && a != onlyAxis)
                    continue;
                if (!IsAxisIdleUnlocked(a)) {
                    allIdle = false;
                    break;
                }
            }
        }
        if (allIdle) {
            if (diagTag) {
                const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started);
                NativeAppLogInfo("DispatchBuffer",
                    std::string(diagTag) + " wait idle done ms=" + std::to_string(elapsedMs.count()));
            }
            return 0;
        }
        const auto now = std::chrono::steady_clock::now();
        if (diagTag && now - lastDiag >= std::chrono::seconds(5)) {
            lastDiag = now;
            const auto elapsedMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count();
            NativeAppLogInfo("DispatchBuffer",
                std::string(diagTag) + " wait idle… elapsedMs=" + std::to_string(elapsedMs) +
                    " timeoutMs=" + std::to_string(timeoutMs));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    if (diagTag) {
        NativeAppLogWarn("DispatchBuffer",
            std::string(diagTag) + " wait idle TIMEOUT timeoutMs=" + std::to_string(timeoutMs));
    }
    return 10;
}

bool MotionBoard::AxesNearTargets(int axisCount, const float* targets, float tol) const
{
    if (!targets || axisCount <= 0)
        return false;
    std::shared_lock<BoardRwLock> lock(mu_);
    if (UsingZMotion() && zmcHandle_) {
        auto& z = ZMotionBridge::Instance();
        std::string err;
        for (int a = 0; a < axisCount; ++a) {
            float dpos = 0.f;
            float mspeed = 0.f;
            if (!z.ReadAxis(zmcHandle_, a, false, dpos, mspeed, err))
                return false;
            if (std::abs(dpos - targets[a]) > tol)
                return false;
        }
        return true;
    }
    for (int a = 0; a < axisCount; ++a) {
        if (std::abs(static_cast<float>(axisPos_[static_cast<size_t>(a)]) - targets[a]) > tol)
            return false;
    }
    return true;
}

bool MotionBoard::MotionQuiescent(int axisCount) const
{
    std::shared_lock<BoardRwLock> lock(mu_);
    if (axisCount <= 0)
        axisCount = axisCount_;
    if (axisCount > axisCount_)
        axisCount = axisCount_;
    for (int a = 0; a < axisCount; ++a) {
        if (!IsAxisIdleUnlocked(a))
            return false;
    }
    return true;
}

int MotionBoard::InitZMotionAxes(int axisCount, double speed, int setSpeedUpToAxis)
{
    if (!UsingZMotion())
        return 0;
    auto& z = ZMotionBridge::Instance();
    std::string err;
    const float sp = static_cast<float>(std::max(speed, 1.0));
    const float units = zmotionUnits_ > 0.f ? zmotionUnits_ : 1000.f;
    for (int a = 0; a < axisCount; ++a) {
        float accel = 0.f;
        float decel = 0.f;
        MotionAppConfig::Instance().AxisAccelDecel(a, accel, decel);
        if (accel <= 0.f)
            accel = std::max(sp * 10.f, 100.f);
        if (decel <= 0.f)
            decel = accel;
        const float axisSp =
            setSpeedUpToAxis < 0 || a < setSpeedUpToAxis ? sp : -1.f;
        if (!z.SetupAxis(zmcHandle_, a, axisSp, accel, decel, units, err)) {
            lastMessage_ = err;
            return 13;
        }
        if (axisSp < 0.f && setSpeedUpToAxis >= 0) {
            NativeAppLogInfo("DispatchPath",
                "InitZMotionAxes keep SetSpeed axis#" + std::to_string(a) + " (rotSeparateSp)");
        }
    }
    // 连续插补/SP：主轴 0，从轴 1..N-1 开启 merge，避免旋转轴单独攒 SP 队列滞后停不下来。
    if (axisCount > 1) {
        if (!z.SetMerge(zmcHandle_, 0, false, err)) {
            lastMessage_ = err;
            return 13;
        }
        for (int a = 1; a < axisCount; ++a) {
            if (!z.SetMerge(zmcHandle_, a, true, err)) {
                lastMessage_ = err;
                return 13;
            }
        }
    }
    return 0;
}

int MotionBoard::SyncAxisStateFromZmc(int axisCount)
{
    if (UsingMonitor()) {
        PmonSnapshotView snap{};
        std::string err;
        if (MonitorLink::ReadSnapshot(snap, err) != 0) {
            lastMessage_ = err;
            return 14;
        }
        EnsureAxisState(axisCount);
        const int n = std::min(axisCount, static_cast<int>(snap.axisCount));
        for (int a = 0; a < n; ++a) {
            axisPos_[static_cast<size_t>(a)] = snap.axes[a].mpos;
            axisVel_[static_cast<size_t>(a)] = snap.axes[a].mspeed;
            axisMoving_[static_cast<size_t>(a)] = snap.axes[a].idle == 0;
            axisAlarm_[static_cast<size_t>(a)] = snap.axes[a].alarm;
        }
        return 0;
    }
    if (!UsingZMotion())
        return 0;
    auto& z = ZMotionBridge::Instance();
    std::string err;
    EnsureAxisState(axisCount);
    for (int a = 0; a < axisCount; ++a) {
        float dpos = 0.f;
        float mspeed = 0.f;
        if (!z.ReadAxis(zmcHandle_, a, false, dpos, mspeed, err)) {
            lastMessage_ = err;
            return 14;
        }
        axisPos_[static_cast<size_t>(a)] = dpos;
        axisVel_[static_cast<size_t>(a)] = mspeed;
        axisMoving_[static_cast<size_t>(a)] = std::abs(mspeed) > 1e-6;
    }
    return 0;
}

namespace {

constexpr double kPi = 3.14159265358979323846;

double RowValue(const std::vector<double>& row, int axis)
{
    return axis >= 0 && axis < static_cast<int>(row.size()) ? row[static_cast<size_t>(axis)] : 0.0;
}

/** pathLen/超时用的计速轴数。显式 speedAxisCount>0 时尊重之；否则用全部参与插补轴（与 MoveAbsSp 轴列表一致）。 */
int ResolveSpeedAxisCount(int axisCount, int speedAxisCount)
{
    if (axisCount <= 0)
        return 0;
    if (speedAxisCount > 0)
        return std::min(speedAxisCount, axisCount);
    return axisCount;
}

bool UseRotSeparateSp(int axisCount, int speedAxes, bool rotSeparateSp)
{
    return rotSeparateSp && speedAxes > 0 && speedAxes < axisCount;
}

bool QueueLineMoveAbs(ZMotionBridge& z, ZmcHandle handle, int axisCount, int speedAxes, const float* pos,
    float segSp, bool useForceSp, bool rotSeparateSp, std::string& err)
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
    float segSp, bool rotSeparateSp, std::string& err)
{
    if (UseRotSeparateSp(axisCount, speedAxes, rotSeparateSp))
        return z.MoveAbsSpLineWithAux(handle, axisCount, speedAxes, pos, segSp, err);
    return z.MoveAbsSpMulti(handle, axisCount, pos, segSp, err);
}

/** MSpherical(MSphericalSp) 平面插补轴数：仅 XYZ；第 4/5 轴用 helical4/5，不能放进 piAxislist。 */
int SpatialArcInterpAxisCount(int axisCount)
{
    if (axisCount <= 0)
        return 0;
    return axisCount < 3 ? axisCount : 3;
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

double PolylineLength(const std::vector<std::vector<double>>& points, int axisCount)
{
    double total = 0.0;
    for (size_t i = 1; i < points.size(); ++i)
        total += SegmentLength(points[i - 1], points[i], axisCount);
    return total;
}

double PolylineLengthForSpeed(const std::vector<std::vector<double>>& points, int axisCount,
    const TcpOffsetKinematics4* tcpKin)
{
    if (!tcpKin)
        return PolylineLength(points, axisCount);
    double total = 0.0;
    for (size_t i = 1; i < points.size(); ++i)
        total += tcpKin->TcpDistance(points[i - 1], points[i]);
    return total;
}

double SegmentLengthForSpeed(const std::vector<double>& from, const std::vector<double>& to, int axisCount,
    const TcpOffsetKinematics4* tcpKin)
{
    if (tcpKin)
        return tcpKin->TcpDistance(from, to);
    return SegmentLength(from, to, axisCount);
}

/**
 * TCP V_tcp → SetForceSpeed。约定段时长 T=L_tcp/V_tcp（刀尖定义），合成路程 L_eff 用 TcpSynthesisLengthMm
 * （旋转轴贡献换算成刀尖 mm）。F=L_eff/T=V_tcp·L_eff/L_tcp；实测刀尖 V≈L_tcp/T_meas 应与 V_tcp 接近。
 */
float SegmentForceSpeed(double tcpSpeed, const std::vector<double>& from, const std::vector<double>& to,
    int jointLengthAxes, const TcpOffsetKinematics4* tcpKin, double* outLTcp = nullptr, double* outLJoint = nullptr)
{
    const float fallback = static_cast<float>(tcpSpeed > 0. ? tcpSpeed : 100.);
    if (outLTcp)
        *outLTcp = 0.;
    if (outLJoint)
        *outLJoint = 0.;
    if (!tcpKin)
        return fallback;
    const double lTcp = tcpKin->TcpDistance(from, to);
    const int lenAxes = std::max(1, jointLengthAxes);
    const double lEff = tcpKin->TcpSynthesisLengthMm(from, to, lenAxes);
    if (outLTcp)
        *outLTcp = lTcp;
    if (outLJoint)
        *outLJoint = lEff;
    if (lTcp < 1e-9)
        return fallback;
    const double vTcp = tcpSpeed > 0. ? tcpSpeed : 100.;
    const double t = lTcp / vTcp;
    const double scaled = (t > 1e-12) ? (lEff / t) : vTcp;
    const float sp = static_cast<float>(scaled);
    return sp < 1.f ? 1.f : sp;
}

namespace {
constexpr int SetSpeedCapForDispatch(bool rotSeparateSp, int speedAxes, int axisCount)
{
    if (rotSeparateSp && speedAxes > 0 && speedAxes < axisCount)
        return speedAxes;
    return -1;
}

/** PVT 段速在 MultiMovePvtAbs 中给出；轴 SPEED 必须高于各轴段末速，不能等于刀尖 mm/s。 */
double PvtAxisSpeedCeiling(double cmdSpeed)
{
    const double v = cmdSpeed > 1.0 ? cmdSpeed : 100.0;
    return std::max(v * 50.0, 1000.0);
}
} // namespace

std::vector<double> RowAsVector(const std::vector<double>& row, int axisCount)
{
    std::vector<double> v(static_cast<size_t>(axisCount), 0.0);
    for (int a = 0; a < axisCount; ++a)
        v[static_cast<size_t>(a)] = RowValue(row, a);
    return v;
}

/** 从 fromDeg 到 toDeg 的最短角度差（度），落在 (-180, 180]。 */
double ShortestAngleDeltaDeg(double fromDeg, double toDeg)
{
    double d = toDeg - fromDeg;
    d = std::fmod(d + 180.0, 360.0);
    if (d < 0.0)
        d += 360.0;
    d -= 180.0;
    return d;
}

/** 将路径上旋转轴平移到与当前 MPOS 同圈进站，段间相对转角不变（Helix 多圈仍保留）。 */
bool RebaseRotaryAxisNearMpos(std::vector<std::vector<double>>& points, int axis, double mposOnAxis, double& shiftApplied)
{
    shiftApplied = 0.0;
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
    shiftApplied = shift;
    return true;
}

/** 本段 line 模式 SP 入队条数（XYZ 一线 + 各辅轴各一条）。 */
int SpSlotsForLineRow(int axisCount, int speedAxes)
{
    if (speedAxes >= axisCount)
        return 1;
    return 1 + (axisCount - speedAxes);
}

int SpSlotsForArcSegment(int axisCount, int speedAxes)
{
    int slots = 1;
    if (axisCount > speedAxes)
        slots += (axisCount - speedAxes);
    return slots;
}

int SegmentTimeoutMs(const std::vector<double>& from, const std::vector<double>& to, int axisCount,
    double speed, const TcpOffsetKinematics4* tcpKin = nullptr)
{
    const double len = SegmentLengthForSpeed(from, to, axisCount, tcpKin);
    const double eff = std::max(speed, 1e-3);
    int ms = static_cast<int>(std::lround(len / eff * 1000.0 * 2.5)) + 5000;
    if (ms < 15000)
        ms = 15000;
    if (ms > 180000)
        ms = 180000;
    return ms;
}

float PositionTolerance(const float* targets, int axisCount)
{
    float tol = 1.0f;
    for (int a = 0; a < axisCount; ++a)
        tol = std::max(tol, std::abs(targets[a]) * 0.002f + 0.5f);
    return tol;
}

std::string FormatAxisDiag(ZmcHandle h, int axisCount, const float* targets)
{
    auto& z = ZMotionBridge::Instance();
    std::ostringstream os;
    os << std::fixed << std::setprecision(2);
    for (int a = 0; a < axisCount; ++a) {
        if (a > 0)
            os << " ";
        float dpos = 0.f;
        float ms = 0.f;
        std::string err;
        z.ReadAxis(h, a, false, dpos, ms, err);
        os << "A" << a << ": dpos=" << dpos << " tgt=" << (targets ? targets[a] : 0.f)
           << " spd=" << ms;
    }
    return os.str();
}

std::string ToLowerAscii(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string NormalizeInterpMode(std::string mode)
{
    const std::string m = ToLowerAscii(mode.empty() ? "line" : mode);
    if (m == "spacearc" || m == "space_arc" || m == "arc3d" || m == "sphere" || m == "m_spherical")
        return "spaceArc";
    if (m == "pvt" || m == "pvtabs" || m == "multimovepvtabs")
        return "pvt";
    if (mode.find("立体") != std::string::npos || mode.find("圆弧") != std::string::npos)
        return "spaceArc";
    return "line";
}

PvtDispatchConfig MakeBoardPvtConfig(int axisCount, double speed, int speedAxisCount, double pvtTickMs,
    const TcpOffsetKinematics4* tcpKin, bool waitComplete, int logCommands, const char* logCategory)
{
    PvtDispatchConfig cfg;
    cfg.plan.axisCount = axisCount;
    cfg.plan.smooth = waitComplete;
    for(int a=0;a<axisCount;++a) {
        float acc=0, dec=0;
        MotionAppConfig::Instance().AxisAccelDecel(a,acc,dec);
        cfg.plan.limits.axisSpeed.push_back(PvtAxisSpeedCeiling(speed));
        cfg.plan.limits.axisAccel.push_back(acc);
        cfg.plan.limits.axisDecel.push_back(dec);
    }
    cfg.plan.cmdSpeed = speed > 0. ? speed : 100.;
    cfg.plan.speedAxisCount = speedAxisCount;
    cfg.plan.tickMs = pvtTickMs > 1e-4 ? pvtTickMs : 1.;
    if (tcpKin) {
        cfg.plan.tcp.useTcpPathLength = true;
        cfg.plan.tcp.offsetX = tcpKin->offsetX;
        cfg.plan.tcp.offsetY = tcpKin->offsetY;
        cfg.plan.tcp.offsetZ = tcpKin->offsetZ;
        cfg.plan.tcp.rotAxis = tcpKin->rotAxis;
        cfg.plan.tcp.rotAbout = tcpKin->rotAbout;
    }
    cfg.waitComplete = waitComplete;
    cfg.triggerBeforeQueue = true;
    cfg.logCommands = std::clamp(logCommands, 0, 2);
    cfg.logCategory = logCategory ? logCategory : "DispatchPath";
    return cfg;
}

struct Vec3d {
    double x = 0;
    double y = 0;
    double z = 0;
};

Vec3d VecFromRow(const std::vector<double>& row)
{
    return {RowValue(row, 0), RowValue(row, 1), RowValue(row, 2)};
}

Vec3d operator-(const Vec3d& a, const Vec3d& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3d operator+(const Vec3d& a, const Vec3d& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3d operator*(const Vec3d& a, double s) { return {a.x * s, a.y * s, a.z * s}; }

double Dot(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3d Cross(const Vec3d& a, const Vec3d& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

double Length(const Vec3d& v) { return std::sqrt(Dot(v, v)); }

Vec3d Normalize(const Vec3d& v)
{
    const double len = Length(v);
    if (len <= 1e-12)
        return {};
    return v * (1.0 / len);
}

bool Circumcenter3(const Vec3d& A, const Vec3d& B, const Vec3d& C, Vec3d& center)
{
    const Vec3d a = B - A;
    const Vec3d b = C - A;
    const Vec3d cross_ab = Cross(a, b);
    const double n2 = Dot(cross_ab, cross_ab);
    if (n2 <= 1e-18)
        return false;
    const double da = Dot(a, a);
    const double db = Dot(b, b);
    center = A + (Cross(cross_ab, a) * db + Cross(b, cross_ab) * da) * (0.5 / n2);
    return true;
}

void AppendSpaceArcSamples(const std::vector<double>& startRow, const std::vector<double>& midRow,
    const std::vector<double>& endRow, int axisCount, int samplesPerArc,
    std::vector<std::vector<double>>& out, bool skipFirstSample)
{
    const Vec3d A = VecFromRow(startRow);
    const Vec3d B = VecFromRow(midRow);
    const Vec3d C = VecFromRow(endRow);
    Vec3d O{};
  if (!Circumcenter3(A, B, C, O)) {
      if (!skipFirstSample)
          out.push_back(startRow);
      out.push_back(endRow);
      return;
  }
    const Vec3d n = Normalize(Cross(B - A, C - A));
    Vec3d e1 = Normalize(A - O);
    Vec3d e2 = Normalize(Cross(n, e1));
    auto ang = [&](const Vec3d& P) {
        const Vec3d r = P - O;
        return std::atan2(Dot(r, e2), Dot(r, e1));
    };
    double ta = ang(A);
    double tb = ang(B);
    double tc = ang(C);
    while (tc - ta > kPi) {
        tc -= 2.0 * kPi;
        tb -= 2.0 * kPi;
    }
    while (tc - ta < -kPi) {
        tc += 2.0 * kPi;
        tb += 2.0 * kPi;
    }
    if ((ta < tb && tb < tc) || (tc < tb && tb < ta)) {
        // tb between ta and tc on chosen sweep
    } else {
        if (tc > ta)
            tc -= 2.0 * kPi;
        else
            tc += 2.0 * kPi;
    }
    const int nSamp = std::max(4, samplesPerArc);
    for (int i = skipFirstSample ? 1 : 0; i <= nSamp; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(nSamp);
        const double angT = ta + (tc - ta) * t;
        const Vec3d p = O + e1 * (std::cos(angT) * Length(A - O)) + e2 * (std::sin(angT) * Length(A - O));
        std::vector<double> row(static_cast<size_t>(axisCount), 0.0);
        row[0] = p.x;
        row[1] = p.y;
        row[2] = p.z;
        for (int ax = 3; ax < axisCount; ++ax) {
            const double v0 = RowValue(startRow, ax);
            const double v1 = RowValue(endRow, ax);
            row[static_cast<size_t>(ax)] = v0 + (v1 - v0) * t;
        }
        out.push_back(std::move(row));
    }
}

void AnimateLocalPolyline(std::unique_lock<BoardRwLock>& lock, BoardRwLock& mu,
    const std::vector<std::vector<double>>& simPoints, int axisCount, int speedAxisCount, double speed,
    std::vector<double>& axisPos, std::vector<double>& axisVel, std::vector<bool>& axisMoving,
    const TcpOffsetKinematics4* tcpKin = nullptr)
{
    const double effSpeed = std::max(speed, 1e-6);
    const int speedAxes = ResolveSpeedAxisCount(axisCount, speedAxisCount);
    const double pathLen = PolylineLengthForSpeed(simPoints, speedAxes, tcpKin);
    if (pathLen <= 1e-9 || simPoints.empty())
        return;
    int simMs = static_cast<int>(std::lround(pathLen / effSpeed * 1000.0));
    simMs = std::clamp(simMs, 1, 120000);
    for (int a = 0; a < axisCount; ++a) {
        axisMoving[static_cast<size_t>(a)] = true;
        axisVel[static_cast<size_t>(a)] = effSpeed;
    }
    lock.unlock();
    int waited = 0;
    while (waited < simMs) {
        if (FlowRunScope::ShouldAbort()) {
            lock.lock();
            for (int a = 0; a < axisCount; ++a) {
                axisMoving[static_cast<size_t>(a)] = false;
                axisVel[static_cast<size_t>(a)] = 0;
            }
            return;
        }
        const int slice = std::min(10, simMs - waited);
        std::this_thread::sleep_for(std::chrono::milliseconds(slice));
        waited += slice;
        if (simPoints.size() >= 2) {
            const double t = static_cast<double>(waited) / static_cast<double>(simMs);
            size_t seg = 1;
            double accLen = 0.0;
            double segLen = 0.0;
            for (; seg < simPoints.size(); ++seg) {
                segLen = SegmentLength(simPoints[seg - 1], simPoints[seg], speedAxes);
                if (accLen + segLen >= t * pathLen)
                    break;
                accLen += segLen;
            }
            if (seg >= simPoints.size())
                seg = simPoints.size() - 1;
            const double localT = segLen <= 1e-9
                ? 1.0
                : std::clamp((t * pathLen - accLen) / segLen, 0.0, 1.0);
            const auto& p0 = simPoints[seg - 1];
            const auto& p1 = simPoints[seg];
            std::lock_guard<BoardRwLock> again(mu);
            for (int a = 0; a < axisCount; ++a) {
                const double v0 = RowValue(p0, a);
                const double v1 = RowValue(p1, a);
                axisPos[static_cast<size_t>(a)] = v0 + (v1 - v0) * localT;
            }
        }
    }
    lock.lock();
}

std::vector<std::vector<double>> DensifySpaceArcPath(const std::vector<std::vector<double>>& points,
    int axisCount, int samplesPerArc = 24)
{
    if (points.size() < 3)
        return points;
    std::vector<std::vector<double>> out;
    for (size_t base = 0; base + 2 < points.size(); base += 2)
        AppendSpaceArcSamples(points[base], points[base + 1], points[base + 2], axisCount, samplesPerArc,
            out, !out.empty());
    size_t lastArcEnd = 2;
    for (size_t base = 0; base + 2 < points.size(); base += 2)
        lastArcEnd = base + 2;
    if (out.empty())
        out.push_back(points[0]);
    for (size_t j = lastArcEnd + 1; j < points.size(); ++j)
        out.push_back(points[j]);
    return out;
}

} // namespace

int MotionBoard::DispatchPath(int axisCount, double speed,
    const std::vector<std::vector<double>>& points, const std::string& interpMode, int speedAxisCount,
    const TcpOffsetKinematics4* tcpPathLengthKin, int rotaryUnwrapAxis, int logCommands, bool rotSeparateSp,
    double pvtTickMs)
{
    const DispatchLogMode logMode = static_cast<DispatchLogMode>(std::clamp(logCommands, 0, 2));
    std::unique_lock<BoardRwLock> lock(mu_);
    if (int rc = RequireConnected())
        return rc;
    if (axisCount <= 0 || axisCount > 32) {
        lastMessage_ = "invalid axisCount";
        return 2;
    }
    if (points.empty()) {
        lastMessage_ = "dispatch failed: no points";
        return 3;
    }
    for (const auto& row : points) {
        if (static_cast<int>(row.size()) < axisCount) {
            lastMessage_ = "point row has fewer axes than axisCount";
            return 4;
        }
    }
    EnsureAxisState(axisCount);
    const int speedAxes = ResolveSpeedAxisCount(axisCount, speedAxisCount);
    const std::string mode = NormalizeInterpMode(interpMode);
    if (mode == "spaceArc" && axisCount < 3) {
        lastMessage_ = "spaceArc interp requires axisCount >= 3";
        return 5;
    }
    if (mode == "spaceArc" && points.size() < 3) {
        lastMessage_ = "spaceArc interp requires at least 3 points";
        return 5;
    }

    if (MotionAppConfig::Instance().UseMonitorBackend()) {
        std::string monErr;
        if (!MonitorLink::IsAttached()) {
            if (int arc = MonitorLink::AttachWithWait(0, monErr)) {
                lastMessage_ = monErr;
                return 11;
            }
        }
        const auto previousLease = PMON_Client_GetLeaseToken();
        if (int lrc = MonitorLink::EnsureExclusiveForMotion(monErr)) {
            lastMessage_ = monErr;
            return lrc;
        }
        if (!useMonitor_ && previousLease != PMON_Client_GetLeaseToken())
            dispatchLease_ = PMON_Client_GetLeaseToken();
        // 写锁降成读锁：下发仍占着锁，其它写进不来，ReadAxes 可以共享读。
        BoardSharedSection shared(lock);
        const int mrc = MonitorLink::DispatchPath(axisCount, speed, points, interpMode, speedAxisCount,
            tcpPathLengthKin, rotaryUnwrapAxis, logCommands, rotSeparateSp,
            static_cast<float>(pvtTickMs), monErr);
        shared.restore(lock);
        if (mrc != 0) {
            lastMessage_ = monErr.empty() ? "PMON DispatchPath failed" : monErr;
            return mrc;
        }
        EnsureAxisState(axisCount);
        PmonSnapshotView snap{};
        if (MonitorLink::ReadSnapshot(snap, monErr) == 0) {
            const int n = std::min(axisCount, static_cast<int>(snap.axisCount));
            for (int a = 0; a < n; ++a) {
                axisPos_[static_cast<size_t>(a)] = snap.axes[a].mpos;
                axisMoving_[static_cast<size_t>(a)] = snap.axes[a].idle == 0;
            }
        }
        lastMessage_ = "dispatched " + std::to_string(points.size()) + " points via PlatformMonitor (" + mode +
                       ")";
        return 0;
    }

    std::vector<std::vector<double>> pathPoints =
        mode == "spaceArc" ? DensifySpaceArcPath(points, axisCount) : points;

    if (mode == "pvt" && UsingZMotion()) {
        if (rotSeparateSp)
            NativeAppLogInfo("DispatchPath", "interpMode=pvt ignores rotSeparateSp");
        if (int rc = InitZMotionAxes(axisCount, PvtAxisSpeedCeiling(speed), -1))
            return rc;
        auto& z = ZMotionBridge::Instance();
        if (!z.HasMultiMovePvtAbs()) {
            lastMessage_ = "ZAux_Direct_MultiMovePvtAbs unavailable; update zauxdll.dll";
            return 19;
        }
        if (int rc = SyncAxisStateFromZmc(axisCount))
            return rc;
        std::vector<double> startPos(static_cast<size_t>(axisCount));
        for (int a = 0; a < axisCount; ++a)
            startPos[static_cast<size_t>(a)] = axisPos_[static_cast<size_t>(a)];
        std::vector<std::vector<double>> pvtPoints = points;
        if (rotaryUnwrapAxis >= 0 && rotaryUnwrapAxis < axisCount) {
            double shift = 0.0;
            const double mpos = axisPos_[static_cast<size_t>(rotaryUnwrapAxis)];
            if (RebaseRotaryAxisNearMpos(pvtPoints, rotaryUnwrapAxis, mpos, shift)) {
                NativeAppLogInfo("DispatchPath",
                    "rotAxis#" + std::to_string(rotaryUnwrapAxis) + " rebase shift=" + std::to_string(shift) +
                        "deg mpos=" + std::to_string(mpos));
            }
        }
        PvtDispatchConfig cfg = MakeBoardPvtConfig(axisCount, speed, speedAxisCount, pvtTickMs, tcpPathLengthKin, true,
            static_cast<int>(logMode), "DispatchPath");
        LogDispatchBegin("DispatchPath", "DispatchPath(pvt)", logMode, axisCount, speed, mode, pvtPoints.size(), -1,
            tcpPathLengthKin != nullptr);
        std::string err;
        lock.unlock();
        const int qrc = DispatchPvtAbsPath(z, zmcHandle_, axisCount, startPos, pvtPoints, cfg,
            [] { return FlowRunScope::ShouldAbort(); }, err);
        lock.lock();
        if (qrc != 0) {
            lastMessage_ = err.empty() ? "pvt dispatch failed" : err;
            if (qrc == 901)
                return FlowRunScope::kUserStoppedRc;
            return qrc;
        }
        const auto& last = pvtPoints.back();
        for (int a = 0; a < axisCount; ++a) {
            axisPos_[static_cast<size_t>(a)] = RowValue(last, a);
            axisVel_[static_cast<size_t>(a)] = 0.0;
            axisMoving_[static_cast<size_t>(a)] = false;
        }
        lastMessage_ = "dispatched " + std::to_string(points.size()) + " points via ZMotion (pvt), axes=" +
                       std::to_string(axisCount) + ", tickMs=" + std::to_string(cfg.plan.tickMs);
        return 0;
    }
    LogDispatchBegin("DispatchPath", "DispatchPath", logMode, axisCount, speed, mode, pathPoints.size(), -1,
        tcpPathLengthKin != nullptr);

    std::vector<double> prevPosForWait_;

    auto waitAfterMoveAbs = [&](const std::vector<double>& toPos, size_t segIndex, size_t segTotal) -> int {
        std::vector<float> pos(static_cast<size_t>(axisCount));
        for (int a = 0; a < axisCount; ++a)
            pos[static_cast<size_t>(a)] = static_cast<float>(toPos[static_cast<size_t>(a)]);
        lastMessage_ = "dispatch segment " + std::to_string(segIndex) + "/" + std::to_string(segTotal);
        lock.unlock();
        const int segTimeoutMs = SegmentTimeoutMs(prevPosForWait_, toPos, speedAxes, speed, tcpPathLengthKin);
        const int waitAxis = -1;
        const float tol = PositionTolerance(pos.data(), axisCount);
        int waitRc = WaitAllAxesIdle(axisCount, segTimeoutMs, waitAxis);
        const bool atTarget = AxesNearTargets(axisCount, pos.data(), tol);
        if (waitRc != 0 && !atTarget) {
            std::lock_guard<BoardRwLock> again(mu_);
            lastMessage_ = "wait segment " + std::to_string(segIndex) + "/" + std::to_string(segTotal) +
                           " timeout " + std::to_string(segTimeoutMs) + "ms; " +
                           FormatAxisDiag(zmcHandle_, axisCount, pos.data());
            return waitRc == 10 ? 16 : waitRc;
        }
        lock.lock();
        prevPosForWait_ = toPos;
        for (int a = 0; a < axisCount; ++a)
            axisPos_[static_cast<size_t>(a)] = toPos[static_cast<size_t>(a)];
        return 0;
    };

    if (UsingZMotion()) {
        if (int rc = InitZMotionAxes(axisCount, speed, SetSpeedCapForDispatch(rotSeparateSp, speedAxes, axisCount)))
            return rc;
        auto& z = ZMotionBridge::Instance();
        std::string err;
        if (mode == "spaceArc" && !z.HasMSpherical()) {
            lastMessage_ = "ZAux_Direct_MSpherical not found; use interpMode=line or update zauxdll.dll";
            return 17;
        }
        for (int a = 0; a < axisCount; ++a)
            axisMoving_[static_cast<size_t>(a)] = true;

        if (int rc = SyncAxisStateFromZmc(axisCount))
            return rc;
        prevPosForWait_.resize(static_cast<size_t>(axisCount));
        for (int a = 0; a < axisCount; ++a)
            prevPosForWait_[static_cast<size_t>(a)] = axisPos_[static_cast<size_t>(a)];

        if (rotaryUnwrapAxis >= 0 && rotaryUnwrapAxis < axisCount) {
            double shift = 0.0;
            const double mpos = axisPos_[static_cast<size_t>(rotaryUnwrapAxis)];
            if (RebaseRotaryAxisNearMpos(pathPoints, rotaryUnwrapAxis, mpos, shift)) {
                NativeAppLogInfo("DispatchPath",
                    "rotAxis#" + std::to_string(rotaryUnwrapAxis) + " rebase shift=" + std::to_string(shift) +
                        "deg mpos=" + std::to_string(mpos));
            }
        }

        int axesList[32]{};
        for (int a = 0; a < axisCount; ++a)
            axesList[a] = a;

        size_t segIndex = 0;
        const size_t segTotal = mode == "spaceArc"
            ? 1 + (pathPoints.size() - 1) / 2 + (pathPoints.size() % 2 == 0 ? 1 : 0)
            : pathPoints.size();

        auto moveAbsToRow = [&](const std::vector<double>& row, bool waitAfter) -> int {
            ++segIndex;
            std::vector<float> pos(static_cast<size_t>(axisCount));
            const std::vector<double> toPos = RowAsVector(row, axisCount);
            for (int a = 0; a < axisCount; ++a)
                pos[static_cast<size_t>(a)] = static_cast<float>(toPos[static_cast<size_t>(a)]);
            const std::vector<double> segFrom = prevPosForWait_;
            double lTcp = 0.0;
            double lJoint = 0.0;
            const float segSp = tcpPathLengthKin
                ? SegmentForceSpeed(speed, segFrom, toPos, speedAxes, tcpPathLengthKin, &lTcp, &lJoint)
                : static_cast<float>(speed > 0. ? speed : 100.);
            LogDispatchMoveAbs("DispatchPath", logMode, segIndex, segTotal, axisCount, segFrom, toPos,
                tcpPathLengthKin ? segSp : 0.f, false, speed, tcpPathLengthKin != nullptr, lTcp, lJoint);
            if (!QueueLineMoveAbs(z, zmcHandle_, axisCount, speedAxes, pos.data(), segSp, tcpPathLengthKin != nullptr,
                    rotSeparateSp, err)) {
                lastMessage_ = err;
                return 15;
            }
            prevPosForWait_ = toPos;
            for (int a = 0; a < axisCount; ++a)
                axisPos_[static_cast<size_t>(a)] = toPos[static_cast<size_t>(a)];
            if (waitAfter)
                return waitAfterMoveAbs(toPos, segIndex, segTotal);
            return 0;
        };

        bool spaceArcContinuous = false;
        if (mode == "line") {
            for (const auto& row : pathPoints) {
                if (int rc = moveAbsToRow(row, true))
                    return rc;
            }
        } else {
            spaceArcContinuous = true;
            if (int rc = moveAbsToRow(pathPoints[0], true))
                return rc;
            size_t lastArcEnd = 0;
            for (size_t base = 0; base + 2 < pathPoints.size(); base += 2) {
                ++segIndex;
                lastArcEnd = base + 2;
                const std::vector<double> cur = RowAsVector(prevPosForWait_, axisCount);
                const std::vector<double>& midRow = pathPoints[base + 1];
                const std::vector<double>& endRow = pathPoints[base + 2];
                const float endX = static_cast<float>(RowValue(endRow, 0) - RowValue(cur, 0));
                const float endY = static_cast<float>(RowValue(endRow, 1) - RowValue(cur, 1));
                const float endZ = static_cast<float>(RowValue(endRow, 2) - RowValue(cur, 2));
                const float midX = static_cast<float>(RowValue(midRow, 0) - RowValue(cur, 0));
                const float midY = static_cast<float>(RowValue(midRow, 1) - RowValue(cur, 1));
                const float midZ = static_cast<float>(RowValue(midRow, 2) - RowValue(cur, 2));
                const int arcAxes = SpatialArcInterpAxisCount(axisCount);
                float helical4 = 0.f;
                float helical5 = 0.f;
                if (axisCount >= 4)
                    helical4 = static_cast<float>(RowValue(endRow, 3) - RowValue(cur, 3));
                if (axisCount >= 5)
                    helical5 = static_cast<float>(RowValue(endRow, 4) - RowValue(cur, 4));
                const std::vector<double> endAbs = RowAsVector(endRow, axisCount);
                const float segSp = SegmentForceSpeed(speed, cur, endAbs, speedAxes, tcpPathLengthKin);
                LogDispatchMSpherical("DispatchPath", logMode, segIndex, segTotal, axisCount, cur, midRow, endAbs,
                    endX, endY, endZ, midX, midY, midZ, helical4, helical5, tcpPathLengthKin ? segSp : 0.f, false);
                if (!z.MSphericalRel(zmcHandle_, arcAxes, axesList, endX, endY, endZ, midX, midY, midZ, 0, helical4,
                        helical5, err, tcpPathLengthKin ? segSp : 0.f)) {
                    lastMessage_ = err;
                    return 15;
                }
                prevPosForWait_ = endAbs;
                for (int a = 0; a < axisCount; ++a)
                    axisPos_[static_cast<size_t>(a)] = prevPosForWait_[static_cast<size_t>(a)];
            }
            for (size_t j = lastArcEnd + 1; j < pathPoints.size(); ++j) {
                if (int rc = moveAbsToRow(pathPoints[j], false))
                    return rc;
            }
            if (int rc = waitAfterMoveAbs(prevPosForWait_, segIndex, segTotal))
                return rc;
        }
        if (int rc = SyncAxisStateFromZmc(axisCount))
            return rc;
        std::ostringstream os;
        os << "dispatched " << points.size() << " points via ZMotion (" << mode;
        if (spaceArcContinuous)
            os << ", MERGE continuous";
        os << "), axes=" << axisCount << ", speed=" << speed << ", speedAxes=" << speedAxes;
        if (tcpPathLengthKin)
            os << ", tcpPathLen,tcpForceSpeed";
        lastMessage_ = os.str();
        if (logMode != DispatchLogMode::Off && pathPoints.size() > 32)
            LogDispatchTruncationNotice("DispatchPath", pathPoints.size(), 0);
        return 0;
    }
    const double effSpeed = std::max(speed, 1e-6);
    const double pathLen = PolylineLengthForSpeed(pathPoints, speedAxes, tcpPathLengthKin);
    const bool sim = linkKind_ == "local";
    int simMs = 0;
    if (sim && pathLen > 1e-9) {
        simMs = static_cast<int>(std::lround(pathLen / effSpeed * 1000.0));
        simMs = std::clamp(simMs, 1, 120000);
        if (logMode != DispatchLogMode::Off) {
            for (size_t i = 0; i < pathPoints.size(); ++i) {
                const auto to = RowAsVector(pathPoints[i], axisCount);
                LogDispatchLocalSegment("DispatchPath", logMode, i + 1, pathPoints.size(), axisCount, to, speed);
            }
        }
        AnimateLocalPolyline(lock, mu_, pathPoints, axisCount, speedAxisCount, speed, axisPos_, axisVel_,
            axisMoving_, tcpPathLengthKin);
    } else {
        const auto& last = pathPoints.back();
        for (int a = 0; a < axisCount; ++a)
            axisPos_[static_cast<size_t>(a)] = RowValue(last, a);
    }
    const auto& last = pathPoints.back();
    for (int a = 0; a < axisCount; ++a) {
        axisPos_[static_cast<size_t>(a)] = RowValue(last, a);
        axisVel_[static_cast<size_t>(a)] = 0.0;
        axisMoving_[static_cast<size_t>(a)] = false;
    }
    std::ostringstream os;
    os << "dispatched " << points.size() << " points (" << mode << "), axes=" << axisCount << ", speedAxes="
       << speedAxes << ", speed=" << speed << ", pathLen=" << pathLen;
    if (simMs > 0)
        os << ", simMs=" << simMs;
    lastMessage_ = os.str();
    return 0;
}

int MotionBoard::DispatchPathBuffer(int bufferId, int axisCount, double speed,
    const std::vector<std::vector<double>>& points, bool append, const std::string& interpMode,
    bool waitComplete, int speedAxisCount, const TcpOffsetKinematics4* tcpPathLengthKin, int rotaryUnwrapAxis,
    int logCommands, bool rotSeparateSp, double pvtTickMs)
{
    const DispatchLogMode logMode = static_cast<DispatchLogMode>(std::clamp(logCommands, 0, 2));
    {
        std::ostringstream enter;
        enter << "begin buffer#" << bufferId << " points=" << points.size() << " axes=" << axisCount
              << " mode=" << NormalizeInterpMode(interpMode) << " append=" << (append ? "true" : "false")
              << " waitComplete=" << (waitComplete ? "true" : "false") << " speed=" << speed
              << " zmotion=" << (UsingZMotion() ? "true" : "false");
        NativeAppLogInfo("DispatchBuffer", enter.str());
    }
    std::unique_lock<BoardRwLock> lock(mu_);
    if (int rc = RequireConnected()) {
        NativeAppLogWarn("DispatchBuffer", "RequireConnected rc=" + std::to_string(rc));
        return rc;
    }
    if (bufferId < 0 || bufferId > 31) {
        lastMessage_ = "invalid bufferId";
        return 2;
    }
    if (axisCount <= 0 || axisCount > 32) {
        lastMessage_ = "invalid axisCount";
        return 2;
    }
    if (points.empty()) {
        lastMessage_ = "buffer dispatch: no points";
        return 3;
    }
    for (const auto& row : points) {
        if (static_cast<int>(row.size()) < axisCount) {
            lastMessage_ = "point row has fewer axes than axisCount";
            return 4;
        }
    }
    EnsureAxisState(axisCount);
    const int speedAxes = ResolveSpeedAxisCount(axisCount, speedAxisCount);
    const std::string mode = NormalizeInterpMode(interpMode);
    if (mode == "spaceArc" && axisCount < 3) {
        lastMessage_ = "spaceArc interp requires axisCount >= 3";
        return 5;
    }
    if (mode == "spaceArc" && points.size() < 3) {
        lastMessage_ = "spaceArc interp requires at least 3 points";
        return 5;
    }

    if (MotionAppConfig::Instance().UseMonitorBackend()) {
        std::string monErr;
        if (!MonitorLink::IsAttached()) {
            if (int arc = MonitorLink::AttachWithWait(0, monErr)) {
                lastMessage_ = monErr;
                return 11;
            }
        }
        const auto previousLease = PMON_Client_GetLeaseToken();
        if (int lrc = MonitorLink::EnsureExclusiveForMotion(monErr)) {
            lastMessage_ = monErr;
            return lrc;
        }
        if (!useMonitor_ && previousLease != PMON_Client_GetLeaseToken())
            dispatchLease_ = PMON_Client_GetLeaseToken();
        // 写锁降成读锁：下发仍占着锁，其它写进不来，ReadAxes 可以共享读。
        BoardSharedSection shared(lock);
        const int mrc = MonitorLink::DispatchPathBuffer(bufferId, axisCount, speed, points, append, interpMode,
            waitComplete, speedAxisCount, tcpPathLengthKin, rotaryUnwrapAxis, logCommands, rotSeparateSp,
            static_cast<float>(pvtTickMs), monErr);
        shared.restore(lock);
        if (mrc != 0) {
            lastMessage_ = monErr.empty() ? "PMON DispatchPathBuffer failed" : monErr;
            return mrc;
        }
        PathBufferSlot& slot = pathBufferSlots_[bufferId];
        if (!append) {
            slot.chainOpen = true;
            slot.axisCount = axisCount;
        }
        if (!waitComplete)
            slot.chainOpen = true;
        else
            slot.chainOpen = false;
        lastMessage_ = "buffer#" + std::to_string(bufferId) + " via PlatformMonitor, points=" +
                       std::to_string(points.size()) + ", mode=" + mode;
        return 0;
    }

    PathBufferSlot& slot = pathBufferSlots_[bufferId];
    if (append) {
        if (!slot.chainOpen || slot.axisCount != axisCount) {
            lastMessage_ = "buffer append requires open chain (prior append=false on same bufferId/axisCount)";
            return 6;
        }
    } else {
        slot.chainOpen = true;
        slot.axisCount = axisCount;
    }

    if (UsingZMotion()) {
        auto& z = ZMotionBridge::Instance();
        if (mode == "pvt") {
            if (!z.HasMultiMovePvtAbs()) {
                lastMessage_ = "ZAux_Direct_MultiMovePvtAbs unavailable; update zauxdll.dll";
                return 19;
            }
            if (int rc = InitZMotionAxes(axisCount, PvtAxisSpeedCeiling(speed), -1))
                return rc;
            std::string err;
            std::vector<std::vector<double>> pathPoints = points;
            if (!append) {
                NativeAppLogInfo("DispatchBuffer", "pvt CancelClearBuffer master=0");
                if (!z.CancelClearBuffer(zmcHandle_, 0, err)) {
                    lastMessage_ = err;
                    return 15;
                }
                if (int rc = SyncAxisStateFromZmc(axisCount))
                    return rc;
                slot.plannedPos.resize(static_cast<size_t>(axisCount));
                for (int a = 0; a < axisCount; ++a)
                    slot.plannedPos[static_cast<size_t>(a)] = axisPos_[static_cast<size_t>(a)];
                if (rotaryUnwrapAxis >= 0 && rotaryUnwrapAxis < axisCount) {
                    double shift = 0.0;
                    const double mpos = axisPos_[static_cast<size_t>(rotaryUnwrapAxis)];
                    if (RebaseRotaryAxisNearMpos(pathPoints, rotaryUnwrapAxis, mpos, shift)) {
                        NativeAppLogInfo("DispatchBuffer",
                            "rotAxis#" + std::to_string(rotaryUnwrapAxis) + " rebase shift=" +
                                std::to_string(shift) + "deg mpos=" + std::to_string(mpos));
                    }
                }
            } else if (slot.plannedPos.size() != static_cast<size_t>(axisCount)) {
                slot.plannedPos.resize(static_cast<size_t>(axisCount));
                for (int a = 0; a < axisCount; ++a)
                    slot.plannedPos[static_cast<size_t>(a)] = axisPos_[static_cast<size_t>(a)];
            }
            std::vector<double> plannedPos = slot.plannedPos;
            if (plannedPos.size() != static_cast<size_t>(axisCount))
                plannedPos = RowAsVector(pathPoints[0], axisCount);
            if (rotSeparateSp)
                NativeAppLogInfo("DispatchBuffer", "interpMode=pvt ignores rotSeparateSp");
            PvtDispatchConfig cfg = MakeBoardPvtConfig(axisCount, speed, speedAxisCount, pvtTickMs, tcpPathLengthKin,
                waitComplete, static_cast<int>(logMode), "DispatchBuffer");
            if (append) cfg.plan.smooth = false;
            LogDispatchBegin("DispatchBuffer", "DispatchPathBuffer(pvt)", logMode, axisCount, speed, mode,
                pathPoints.size(), bufferId, tcpPathLengthKin != nullptr);
            lock.unlock();
            const int qrc = DispatchPvtAbsPath(z, zmcHandle_, axisCount, plannedPos, pathPoints, cfg,
                [] { return FlowRunScope::ShouldAbort(); }, err);
            lock.lock();
            if (qrc != 0) {
                lastMessage_ = err.empty() ? "pvt buffer failed" : err;
                if (qrc == 901)
                    return FlowRunScope::kUserStoppedRc;
                return qrc;
            }
            const auto& last = pathPoints.back();
            slot.plannedPos.resize(static_cast<size_t>(axisCount));
            for (int a = 0; a < axisCount; ++a)
                slot.plannedPos[static_cast<size_t>(a)] = RowValue(last, a);
            if (!waitComplete)
                slot.chainOpen = true;
            else
                slot.chainOpen = false;
            lastMessage_ = "buffer#" + std::to_string(bufferId) + " pvt, points=" + std::to_string(points.size()) +
                           ", wait=" + (waitComplete ? "1" : "0");
            return 0;
        }
        if (!z.HasBufferedMove()) {
            lastMessage_ = "ZAux_Direct_MoveAbsSp unavailable; update zauxdll or use Motion.DispatchPath";
            return 19;
        }
        if (mode == "spaceArc" && !z.HasMSphericalSp()) {
            lastMessage_ = "ZAux_Direct_MSphericalSp missing; use interpMode=line or update zauxdll";
            return 17;
        }
        if (int rc = InitZMotionAxes(axisCount, speed, SetSpeedCapForDispatch(rotSeparateSp, speedAxes, axisCount)))
            return rc;
        std::string err;
        constexpr int kMaster = 0;
        constexpr int kBufWaitMs = 60000;

        std::vector<std::vector<double>> pathPoints = points;
        if (!append) {
            NativeAppLogInfo("DispatchBuffer", "CancelClearBuffer axes=" + std::to_string(axisCount));
            for (int a = 0; a < axisCount; ++a) {
                if (!z.CancelClearBuffer(zmcHandle_, a, err)) {
                    lastMessage_ = err;
                    NativeAppLogWarn("DispatchBuffer", "CancelClearBuffer fail axis=" + std::to_string(a) + " " + err);
                    return 15;
                }
            }
            if (int rc = SyncAxisStateFromZmc(axisCount))
                return rc;
            slot.plannedPos.resize(static_cast<size_t>(axisCount));
            for (int a = 0; a < axisCount; ++a)
                slot.plannedPos[static_cast<size_t>(a)] = axisPos_[static_cast<size_t>(a)];
            if (rotaryUnwrapAxis >= 0 && rotaryUnwrapAxis < axisCount) {
                double shift = 0.0;
                const double mpos = axisPos_[static_cast<size_t>(rotaryUnwrapAxis)];
                if (RebaseRotaryAxisNearMpos(pathPoints, rotaryUnwrapAxis, mpos, shift)) {
                    NativeAppLogInfo("DispatchBuffer",
                        "rotAxis#" + std::to_string(rotaryUnwrapAxis) + " rebase shift=" +
                            std::to_string(shift) + "deg mpos=" + std::to_string(mpos));
                }
            }
        } else if (slot.plannedPos.size() != static_cast<size_t>(axisCount)) {
            slot.plannedPos.resize(static_cast<size_t>(axisCount));
            for (int a = 0; a < axisCount; ++a)
                slot.plannedPos[static_cast<size_t>(a)] = axisPos_[static_cast<size_t>(a)];
        }

        const ZmcHandle zHandle = zmcHandle_;
        const float defaultPathSpeed = static_cast<float>(speed > 0. ? speed : 100.);
        int axesList[32]{};
        for (int a = 0; a < axisCount; ++a)
            axesList[a] = a;

        std::vector<double> plannedPos = slot.plannedPos;
        if (plannedPos.size() != static_cast<size_t>(axisCount))
            plannedPos = RowAsVector(pathPoints[0], axisCount);

        // 入队可能很久（WaitBufferSpace）；不得占 mu_，否则 ReadAxes 后台线程无法采样。
        lock.unlock();
        NativeAppLogInfo("DispatchBuffer",
            "queue phase begin buffer#" + std::to_string(bufferId) + " pointCount=" +
                std::to_string(pathPoints.size()) + " mode=" + mode);
        LogDispatchBegin("DispatchBuffer", "DispatchPathBuffer", logMode, axisCount, speed, mode, pathPoints.size(),
            bufferId, tcpPathLengthKin != nullptr);

        const size_t progressTotal = pathPoints.size();
        size_t cmdSegIndex = 0;
        auto logQueueProgress = [&](const size_t queuedCount, const char* phase) {
            if (queuedCount != 1 && queuedCount % 500 != 0 && queuedCount != progressTotal)
                return;
            int remain = -1;
            std::string remErr;
            if (z.HasGetRemainBuffer())
                z.GetRemainBuffer(zHandle, kMaster, remain, remErr);
            std::ostringstream p;
            p << phase << " buffer#" << bufferId << " queued=" << queuedCount << "/" << progressTotal
              << " remainBuf=" << remain;
            NativeAppLogInfo("DispatchBuffer", p.str());
        };

        auto queueMoveAbsRow = [&](const std::vector<double>& row) -> int {
            if (FlowRunScope::ShouldAbort()) {
                lastMessage_ = "flow stopped by user";
                return FlowRunScope::kUserStoppedRc;
            }
            const int needBuf = UseRotSeparateSp(axisCount, speedAxes, rotSeparateSp) ? 2 : 1;
            if (!z.WaitBufferSpace(zHandle, kMaster, kBufWaitMs, err, needBuf)) {
                lastMessage_ = err;
                NativeAppLogWarn("DispatchBuffer",
                    "WaitBufferSpace fail need>=" + std::to_string(needBuf) + " queuedSeg=? err=" + err);
                if (FlowRunScope::ShouldAbort())
                    return FlowRunScope::kUserStoppedRc;
                return 18;
            }
            std::vector<float> pos(static_cast<size_t>(axisCount));
            const std::vector<double> toPos = RowAsVector(row, axisCount);
            const std::vector<double> segFrom = plannedPos;
            double lTcp = 0.0;
            double lJoint = 0.0;
            const float segSp =
                tcpPathLengthKin ? SegmentForceSpeed(speed, segFrom, toPos, speedAxes, tcpPathLengthKin, &lTcp, &lJoint)
                                 : defaultPathSpeed;
            for (int a = 0; a < axisCount; ++a)
                pos[static_cast<size_t>(a)] = static_cast<float>(toPos[static_cast<size_t>(a)]);
            ++cmdSegIndex;
            LogDispatchMoveAbs("DispatchBuffer", logMode, cmdSegIndex, progressTotal, axisCount, segFrom, toPos, segSp,
                true, speed, tcpPathLengthKin != nullptr, lTcp, lJoint);
            if (mode == "line") {
                if (!QueueLineMoveAbsSp(z, zHandle, axisCount, speedAxes, pos.data(), segSp, rotSeparateSp, err)) {
                    lastMessage_ = err;
                    NativeAppLogWarn("DispatchBuffer", "line MoveAbsSp fail err=" + err);
                    return 15;
                }
                if (!z.HasGetRemainBuffer()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(3));
                } else {
                    int remainAfter = 0;
                    std::string remErr;
                    if (z.GetRemainBuffer(zHandle, kMaster, remainAfter, remErr) && remainAfter <= 1) {
                        if (!z.WaitBufferSpace(zHandle, kMaster, kBufWaitMs, err, 2)) {
                            lastMessage_ = err;
                            if (FlowRunScope::ShouldAbort())
                                return FlowRunScope::kUserStoppedRc;
                            return 18;
                        }
                    }
                }
            } else if (!z.MoveAbsSpMulti(zHandle, axisCount, pos.data(), segSp, err)) {
                lastMessage_ = err;
                return 15;
            }
            plannedPos = toPos;
            return 0;
        };

        auto queueArc = [&](const std::vector<double>& cur, const std::vector<double>& midRow,
                              const std::vector<double>& endRow) -> int {
            if (FlowRunScope::ShouldAbort()) {
                lastMessage_ = "flow stopped by user";
                return FlowRunScope::kUserStoppedRc;
            }
            if (!z.WaitBufferSpace(zHandle, kMaster, kBufWaitMs, err, 1)) {
                lastMessage_ = err;
                if (FlowRunScope::ShouldAbort())
                    return FlowRunScope::kUserStoppedRc;
                return 18;
            }
            const float endX = static_cast<float>(RowValue(endRow, 0) - RowValue(cur, 0));
            const float endY = static_cast<float>(RowValue(endRow, 1) - RowValue(cur, 1));
            const float endZ = static_cast<float>(RowValue(endRow, 2) - RowValue(cur, 2));
            const float midX = static_cast<float>(RowValue(midRow, 0) - RowValue(cur, 0));
            const float midY = static_cast<float>(RowValue(midRow, 1) - RowValue(cur, 1));
            const float midZ = static_cast<float>(RowValue(midRow, 2) - RowValue(cur, 2));
            float helical4 = 0.f;
            float helical5 = 0.f;
            if (axisCount >= 4)
                helical4 = static_cast<float>(RowValue(endRow, 3) - RowValue(cur, 3));
            if (axisCount >= 5)
                helical5 = static_cast<float>(RowValue(endRow, 4) - RowValue(cur, 4));
            const std::vector<double> endAbs = RowAsVector(endRow, axisCount);
            const float segSp =
                tcpPathLengthKin ? SegmentForceSpeed(speed, cur, endAbs, speedAxes, tcpPathLengthKin)
                                 : defaultPathSpeed;
            const int arcAxes = SpatialArcInterpAxisCount(axisCount);
            ++cmdSegIndex;
            LogDispatchMSpherical("DispatchBuffer", logMode, cmdSegIndex, progressTotal, axisCount, cur, midRow,
                endAbs, endX, endY, endZ, midX, midY, midZ, helical4, helical5, segSp, true);
            if (!z.MSphericalSpRel(zHandle, arcAxes, axesList, endX, endY, endZ, midX, midY, midZ, 0, helical4,
                    helical5, segSp, err)) {
                lastMessage_ = err;
                return 15;
            }
            plannedPos = RowAsVector(endRow, axisCount);
            return 0;
        };

        constexpr int kSpBackpressureSlots = 4;
        auto pumpBufferDrain = [&]() -> int {
            if (FlowRunScope::ShouldAbort()) {
                lastMessage_ = "flow stopped by user";
                return FlowRunScope::kUserStoppedRc;
            }
            if (!z.WaitBufferSpace(zHandle, kMaster, kBufWaitMs, err, kSpBackpressureSlots)) {
                lastMessage_ = err;
                if (FlowRunScope::ShouldAbort())
                    return FlowRunScope::kUserStoppedRc;
                return 18;
            }
            return 0;
        };
        size_t queued = 0;
        int queueRc = 0;
        if (mode == "line") {
            for (const auto& row : pathPoints) {
                if ((queueRc = queueMoveAbsRow(row)) != 0)
                    break;
                ++queued;
                logQueueProgress(queued, "line");
                if (queued % 12 == 0) {
                    if (const int pumpRc = pumpBufferDrain())
                        return pumpRc;
                }
            }
        } else if (!append) {
            if ((queueRc = queueMoveAbsRow(pathPoints[0])) != 0) {
                // fall through
            } else {
                ++queued;
                size_t lastArcEnd = 0;
                for (size_t base = 0; queueRc == 0 && base + 2 < pathPoints.size(); base += 2) {
                    lastArcEnd = base + 2;
                    const std::vector<double> cur = plannedPos;
                    if ((queueRc = queueArc(cur, pathPoints[base + 1], pathPoints[base + 2])) != 0)
                        break;
                    ++queued;
                    if (queued % 8 == 0) {
                        if (const int pumpRc = pumpBufferDrain())
                            return pumpRc;
                    }
                }
                for (size_t j = lastArcEnd + 1; queueRc == 0 && j < pathPoints.size(); ++j) {
                    if ((queueRc = queueMoveAbsRow(pathPoints[j])) != 0)
                        break;
                    ++queued;
                    if (queued % 12 == 0) {
                        if (const int pumpRc = pumpBufferDrain())
                            return pumpRc;
                    }
                }
            }
        } else {
            for (size_t i = 0; queueRc == 0 && i + 1 < pathPoints.size(); i += 2) {
                const std::vector<double> cur = plannedPos;
                if ((queueRc = queueArc(cur, pathPoints[i], pathPoints[i + 1])) != 0)
                    break;
                ++queued;
                if (queued % 8 == 0) {
                    if (const int pumpRc = pumpBufferDrain())
                        return pumpRc;
                }
            }
            if (queueRc == 0 && pathPoints.size() % 2 == 1) {
                if ((queueRc = queueMoveAbsRow(pathPoints.back())) != 0) {
                    // fall through
                } else {
                    ++queued;
                }
            }
        }

        lock.lock();
        if (queueRc != 0) {
            NativeAppLogWarn("DispatchBuffer",
                "queue phase failed rc=" + std::to_string(queueRc) + " queued=" + std::to_string(queued) +
                    " msg=" + lastMessage_);
            return queueRc;
        }
        NativeAppLogInfo("DispatchBuffer",
            "queue phase end buffer#" + std::to_string(bufferId) + " queued=" + std::to_string(queued) +
                " waitComplete=" + (waitComplete ? "true" : "false"));
        if (logMode != DispatchLogMode::Off && queued > 32)
            LogDispatchTruncationNotice("DispatchBuffer", queued, cmdSegIndex);
        slot.plannedPos = plannedPos;
        for (int a = 0; a < axisCount; ++a)
            axisMoving_[static_cast<size_t>(a)] = true;

        if (waitComplete) {
            lastMessage_ = "buffer queued " + std::to_string(queued) + " segments, waiting motion complete";
            lock.unlock();
            const int waitMs = SegmentTimeoutMs(slot.plannedPos, slot.plannedPos, axisCount, speed) +
                               static_cast<int>(queued) * 120000;
            const int capped = std::min(waitMs, 3600000);
            NativeAppLogInfo("DispatchBuffer",
                "wait motion begin buffer#" + std::to_string(bufferId) + " waitMs=" + std::to_string(capped) +
                    " queuedSeg=" + std::to_string(queued));
            const int waitIdleAxis = -1;
            std::string waitTag = "buffer#" + std::to_string(bufferId);
            int waitRc = WaitAllAxesIdle(axisCount, capped, waitIdleAxis, waitTag.c_str());
            NativeAppLogInfo("DispatchBuffer",
                "post-wait after-waitIdle buffer#" + std::to_string(bufferId) + " waitRc=" +
                    std::to_string(waitRc));
            std::vector<float> targets(static_cast<size_t>(axisCount));
            for (int a = 0; a < axisCount; ++a)
                targets[static_cast<size_t>(a)] = static_cast<float>(slot.plannedPos[static_cast<size_t>(a)]);
            if (waitRc == FlowRunScope::kUserStoppedRc) {
                NativeAppLogInfo("DispatchBuffer", "post-wait user-stop buffer#" + std::to_string(bufferId));
                lock.lock();
                return waitRc;
            }
            const float tol = PositionTolerance(targets.data(), axisCount);
            NativeAppLogInfo("DispatchBuffer",
                "post-wait before-near-target buffer#" + std::to_string(bufferId) + " tol=" +
                    std::to_string(tol));
            // AxesNearTargets 内部已持 mu_，不可再包一层 lock（会死锁）。
            const bool atTarget = AxesNearTargets(axisCount, targets.data(), tol);
            NativeAppLogInfo("DispatchBuffer",
                "post-wait after-near-target buffer#" + std::to_string(bufferId) + " atTarget=" +
                    (atTarget ? "true" : "false"));
            if (waitRc != 0 && !atTarget) {
                NativeAppLogInfo("DispatchBuffer",
                    "post-wait before-format-diag buffer#" + std::to_string(bufferId));
                lastMessage_ = "buffer wait timeout; aux axis may still move; " +
                               FormatAxisDiag(zmcHandle_, axisCount, targets.data());
                NativeAppLogWarn("DispatchBuffer",
                    "wait motion timeout buffer#" + std::to_string(bufferId) + " " + lastMessage_);
                return waitRc == 10 ? 16 : waitRc;
            }
            if (speedAxes < axisCount) {
                NativeAppLogInfo("DispatchBuffer",
                    "wait aux axes speedAxes=" + std::to_string(speedAxes) + "< axisCount=" +
                        std::to_string(axisCount));
                const auto auxStarted = std::chrono::steady_clock::now();
                const auto auxDeadline =
                    std::chrono::steady_clock::now() + std::chrono::milliseconds(std::min(capped, 120000));
                auto auxLastDiag = auxStarted;
                int auxIters = 0;
                while (std::chrono::steady_clock::now() < auxDeadline) {
                    ++auxIters;
                    if (FlowRunScope::ShouldAbort()) {
                        lock.lock();
                        lastMessage_ = "flow stopped by user";
                        return FlowRunScope::kUserStoppedRc;
                    }
                    if (int rc = SyncAxisStateFromZmc(axisCount)) {
                        NativeAppLogWarn("DispatchBuffer",
                            "post-wait aux SyncAxisState rc=" + std::to_string(rc) + " msg=" + lastMessage_);
                        lock.lock();
                        return rc;
                    }
                    bool auxIdle = true;
                    {
                        std::shared_lock<BoardRwLock> g(mu_);
                        for (int a = speedAxes; a < axisCount; ++a) {
                            if (!IsAxisIdleUnlocked(a) || std::abs(axisVel_[static_cast<size_t>(a)]) > 1.5)
                                auxIdle = false;
                        }
                    }
                    if (auxIdle) {
                        const auto auxMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - auxStarted);
                        NativeAppLogInfo("DispatchBuffer",
                            "post-wait aux idle ok buffer#" + std::to_string(bufferId) + " iters=" +
                                std::to_string(auxIters) + " ms=" + std::to_string(auxMs.count()));
                        break;
                    }
                    const auto auxNow = std::chrono::steady_clock::now();
                    if (auxNow - auxLastDiag >= std::chrono::seconds(5)) {
                        auxLastDiag = auxNow;
                        NativeAppLogInfo("DispatchBuffer",
                            "post-wait aux waiting buffer#" + std::to_string(bufferId) + " iters=" +
                                std::to_string(auxIters));
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
            } else {
                NativeAppLogInfo("DispatchBuffer",
                    "post-wait skip aux (speedAxes=" + std::to_string(speedAxes) +
                        " axisCount=" + std::to_string(axisCount) + ")");
            }
            NativeAppLogInfo("DispatchBuffer",
                "post-wait before-relock buffer#" + std::to_string(bufferId));
            lock.lock();
            NativeAppLogInfo("DispatchBuffer",
                "post-wait before-final-sync buffer#" + std::to_string(bufferId));
            if (int rc = SyncAxisStateFromZmc(axisCount)) {
                NativeAppLogWarn("DispatchBuffer",
                    "post-wait final SyncAxisState rc=" + std::to_string(rc) + " msg=" + lastMessage_);
                return rc;
            }
            NativeAppLogInfo("DispatchBuffer",
                "post-wait chain-close buffer#" + std::to_string(bufferId));
            slot.chainOpen = false;
        } else {
            slot.chainOpen = true;
            for (int a = 0; a < axisCount; ++a)
                axisPos_[static_cast<size_t>(a)] = slot.plannedPos[static_cast<size_t>(a)];
        }

        std::ostringstream os;
        os << "buffer#" << bufferId << " queued " << queued << " segments (ZMotion " << mode
           << ", append=" << (append ? "true" : "false") << ", wait=" << (waitComplete ? "true" : "false")
           << "), axes=" << axisCount << ", speedAxes=" << speedAxes << ", speed=" << speed;
        if (tcpPathLengthKin)
            os << ", tcpForceSpeed";
        lastMessage_ = os.str();
        NativeAppLogInfo("DispatchBuffer", "end ok " + lastMessage_);
        NativeAppLogInfo("DispatchBuffer", "return 0 buffer#" + std::to_string(bufferId));
        return 0;
    }

    // local / non-ZMotion：模拟缓冲链（连续时间轴，段间不逐点等待）
    NativeAppLogInfo("DispatchBuffer",
        "local/sim path buffer#" + std::to_string(bufferId) + " points=" + std::to_string(points.size()));
    const std::vector<std::vector<double>> simPoints =
        mode == "spaceArc" ? DensifySpaceArcPath(points, axisCount) : points;
    std::vector<std::vector<double>> merged;
    if (append && !slot.plannedPos.empty()) {
        merged.push_back(slot.plannedPos);
        for (const auto& row : simPoints)
            merged.push_back(row);
    } else {
        merged = simPoints;
    }
    const double effSpeed = std::max(speed, 1e-6);
    const double pathLen = PolylineLengthForSpeed(merged, speedAxes, tcpPathLengthKin);
    slot.plannedPos = RowAsVector(merged.back(), axisCount);
    if (waitComplete && linkKind_ == "local" && pathLen > 1e-9) {
        AnimateLocalPolyline(lock, mu_, merged, axisCount, speedAxisCount, speed, axisPos_, axisVel_,
            axisMoving_, tcpPathLengthKin);
        for (int a = 0; a < axisCount; ++a) {
            axisPos_[static_cast<size_t>(a)] = slot.plannedPos[static_cast<size_t>(a)];
            axisVel_[static_cast<size_t>(a)] = 0;
            axisMoving_[static_cast<size_t>(a)] = false;
        }
        slot.chainOpen = false;
    } else {
        slot.chainOpen = true;
        for (int a = 0; a < axisCount; ++a)
            axisPos_[static_cast<size_t>(a)] = slot.plannedPos[static_cast<size_t>(a)];
    }

    std::ostringstream os;
    os << "buffer#" << bufferId << " sim " << merged.size() << " points (" << mode << ", append="
       << (append ? "true" : "false") << ", wait=" << (waitComplete ? "true" : "false") << ")";
    lastMessage_ = os.str();
    return 0;
}

namespace HelicalVerify {

bool WaitMasterIdle(ZmcHandle h, int timeoutMs)
{
    auto& z = ZMotionBridge::Instance();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    std::string err;
    while (std::chrono::steady_clock::now() < deadline) {
        bool idle = false;
        if (z.IsAxisIdle(h, 0, idle, err) && idle)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

void AppendAxesJson(std::ostringstream& os, ZmcHandle h, int axisCount)
{
    auto& z = ZMotionBridge::Instance();
    std::string err;
    os << "[";
    for (int a = 0; a < axisCount; ++a) {
        float d = 0.f;
        float m = 0.f;
        float scratch = 0.f;
        if (!z.ReadAxis(h, a, false, d, scratch, err, false))
            d = 0.f;
        if (!z.ReadAxis(h, a, true, m, scratch, err, false))
            m = 0.f;
        if (a > 0)
            os << ",";
        os << "{\"axis\":" << a << ",\"dpos\":" << d << ",\"mpos\":" << m << "}";
    }
    os << "]";
}

} // namespace HelicalVerify

std::string MotionBoard::RunHelicalVerificationExperiment()
{
    std::ostringstream os;
    os << std::fixed << std::setprecision(4);
    if (!UsingZMotion() || !zmcHandle_) {
        os << "{\"ok\":false,\"error\":\"not connected to ZMotion\"}";
        return os.str();
    }
    auto& z = ZMotionBridge::Instance();
    std::string err;
    const ZmcHandle h = zmcHandle_;
    const int axisCount = 4;
    const float speed = 50.f;
    if (int rc = InitZMotionAxes(axisCount, speed)) {
        os << "{\"ok\":false,\"error\":\"InitZMotionAxes rc=" << rc << "\"}";
        return os.str();
    }
    for (int a = 0; a < axisCount; ++a) {
        if (!z.CancelClearBuffer(h, a, err)) {
            os << "{\"ok\":false,\"error\":\"" << err << "\"}";
            return os.str();
        }
    }

    const float zero[4] = {0.f, 0.f, 0.f, 0.f};
    if (!z.MoveAbsSpMulti(h, axisCount, zero, speed, err) || !HelicalVerify::WaitMasterIdle(h, 120000)) {
        os << "{\"ok\":false,\"error\":\"MoveAbsSp zero failed\"}";
        return os.str();
    }

    int arcAxes[3] = {0, 1, 2};
    const float helical4 = 90.f;
    const bool arcOk =
        z.MSphericalSpRel(h, 3, arcAxes, 10.f, 0.f, 0.f, 5.f, 0.f, 0.f, 0, helical4, 0.f, speed, err);
    const bool arcIdle = arcOk && HelicalVerify::WaitMasterIdle(h, 120000);

    float helicalDpos3 = 0.f;
    float helicalMpos3 = 0.f;
    std::string axesAfterHelicalJson = "[]";
    if (arcOk && arcIdle) {
        float scratch = 0.f;
        z.ReadAxis(h, 3, false, helicalDpos3, scratch, err, false);
        z.ReadAxis(h, 3, true, helicalMpos3, scratch, err, false);
        std::ostringstream snap;
        HelicalVerify::AppendAxesJson(snap, h, axisCount);
        axesAfterHelicalJson = snap.str();
    }

    for (int a = 0; a < axisCount; ++a)
        z.CancelClearBuffer(h, a, err);
    const float pos90[4] = {0.f, 0.f, 0.f, 90.f};
    const bool directOk =
        z.MoveAbsSpMulti(h, axisCount, pos90, speed, err) && HelicalVerify::WaitMasterIdle(h, 120000);
    float directDpos3 = 0.f;
    if (directOk) {
        float scratch = 0.f;
        z.ReadAxis(h, 3, false, directDpos3, scratch, err, false);
    }

    const bool helicalEffective =
        arcOk && arcIdle && (std::abs(helicalDpos3) > 1.f || std::abs(helicalMpos3) > 1.f);
    const bool directEffective = directOk && std::abs(directDpos3 - 90.f) < 2.f;

    os << "{\"ok\":true";
    os << ",\"helical4Sent\":" << helical4;
    os << ",\"msphericalSpAccepted\":" << (arcOk ? "true" : "false");
    if (!arcOk)
        os << ",\"msphericalSpError\":\"" << err << "\"";
    os << ",\"afterHelical_dpos3\":" << helicalDpos3 << ",\"afterHelical_mpos3\":" << helicalMpos3;
    os << ",\"afterDirectMoveAbsSp_dpos3\":" << directDpos3;
    os << ",\"helicalEffective\":" << (helicalEffective ? "true" : "false");
    os << ",\"directSpEffective\":" << (directEffective ? "true" : "false");
    os << ",\"axesAfterHelical\":" << axesAfterHelicalJson;
    if (helicalEffective)
        os << ",\"verdict\":\"helical4 drives axis 3\"";
    else if (directEffective)
        os << ",\"verdict\":\"helical4 did not move axis 3; four-axis MoveAbsSp OK\"";
    else
        os << ",\"verdict\":\"cannot verify (axis 3 or SP failed)\"";
    os << "}";
    return os.str();
}

namespace {

bool ReadAxesUseMpos(const std::string& positionSource)
{
    std::string s = positionSource;
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s.empty() || s == "mpos" || s == "feedback" || s == "measure" || s == "测量" || s == "反馈")
        return true;
    return false;
}

} // namespace

int MotionBoard::ReadAxesMonitorPoll(int axisCount, bool includeVelocity, const std::string& positionSource,
    std::string& axisDataJson, double* outPositions, double* velocities, unsigned* sequence)
{
    if (axisCount <= 0 || axisCount > 32) {
        axisDataJson.clear();
        return 2;
    }
    bool useMpos = ReadAxesUseMpos(positionSource);
    ZmcHandle h = nullptr;
    bool zm = false;
    bool mon = false;
    std::vector<double> localPos;
    std::vector<double> localMpos;
    std::vector<double> localDpos;
    std::vector<double> localVel;
    bool observed = false;
    {
        std::shared_lock<BoardRwLock> lock(mu_);
        if (connected_ && axisCount_ >= axisCount &&
            axisPos_.size() >= static_cast<size_t>(axisCount) &&
            axisVel_.size() >= static_cast<size_t>(axisCount)) {
            mon = useMonitor_;
            zm = useZMotion_ && zmcHandle_ != nullptr;
            h = zmcHandle_;
            if (!(zm && useMpos && !ZMotionBridge::Instance().HasGetMpos())) {
                if (!zm && !mon) {
                    localPos.resize(static_cast<size_t>(axisCount));
                    localMpos.resize(static_cast<size_t>(axisCount));
                    localDpos.resize(static_cast<size_t>(axisCount));
                    localVel.resize(static_cast<size_t>(axisCount));
                    for (int a = 0; a < axisCount; ++a) {
                        const double p = axisPos_[static_cast<size_t>(a)];
                        localPos[static_cast<size_t>(a)] = p;
                        localMpos[static_cast<size_t>(a)] = p;
                        localDpos[static_cast<size_t>(a)] = p;
                        localVel[static_cast<size_t>(a)] = axisVel_[static_cast<size_t>(a)];
                    }
                }
                observed = true;
            }
        }
    }
    if (!observed) {
        std::lock_guard<BoardRwLock> lock(mu_);
        if (int rc = RequireConnected())
            return rc;
        EnsureAxisState(axisCount);
        mon = UsingMonitor();
        zm = UsingZMotion();
        h = zmcHandle_;
        if (!zm && !mon) {
            localPos.resize(static_cast<size_t>(axisCount));
            localMpos.resize(static_cast<size_t>(axisCount));
            localDpos.resize(static_cast<size_t>(axisCount));
            localVel.resize(static_cast<size_t>(axisCount));
            for (int a = 0; a < axisCount; ++a) {
                const double p = axisPos_[static_cast<size_t>(a)];
                localPos[static_cast<size_t>(a)] = p;
                localMpos[static_cast<size_t>(a)] = p;
                localDpos[static_cast<size_t>(a)] = p;
                localVel[static_cast<size_t>(a)] = axisVel_[static_cast<size_t>(a)];
            }
        } else if (zm && useMpos && !ZMotionBridge::Instance().HasGetMpos()) {
            lastMessage_ = "ZAux_Direct_GetMpos unavailable; use positionSource=dpos or update zauxdll";
            axisDataJson.clear();
            return 19;
        }
    }
    if (mon) {
        PmonSnapshotView snap{};
        std::string err;
        if (MonitorLink::ReadSnapshot(snap, err) != 0) {
            std::lock_guard<BoardRwLock> lock(mu_);
            lastMessage_ = err;
            axisDataJson.clear();
            return 14;
        }
        if (sequence) *sequence = snap.sequence;
        if (velocities && (!snap.connected || snap.axisCount < static_cast<unsigned>(axisCount)))
            return 14;
        localPos.resize(static_cast<size_t>(axisCount));
        localMpos.resize(static_cast<size_t>(axisCount));
        localDpos.resize(static_cast<size_t>(axisCount));
        localVel.resize(static_cast<size_t>(axisCount));
        const int n = std::min(axisCount, static_cast<int>(snap.axisCount));
        for (int a = 0; a < axisCount; ++a) {
            const float mpos = a < n ? snap.axes[a].mpos : 0.f;
            const float dpos = a < n ? snap.axes[a].dpos : 0.f;
            localMpos[static_cast<size_t>(a)] = mpos;
            localDpos[static_cast<size_t>(a)] = dpos;
            localPos[static_cast<size_t>(a)] = useMpos ? mpos : dpos;
            localVel[static_cast<size_t>(a)] = a < n ? snap.axes[a].mspeed : 0.0;
        }
    } else if (zm) {
        auto& z = ZMotionBridge::Instance();
        std::string err;
        localPos.resize(static_cast<size_t>(axisCount));
        localMpos.resize(static_cast<size_t>(axisCount));
        localDpos.resize(static_cast<size_t>(axisCount));
        localVel.assign(static_cast<size_t>(axisCount), 0.0);
        for (int a = 0; a < axisCount; ++a) {
            float mpos = 0.f;
            float dpos = 0.f;
            float mspeed = 0.f;
            float scratch = 0.f;
            if (useMpos) {
                if (!z.ReadAxis(h, a, true, mpos, mspeed, err, includeVelocity)) {
                    std::lock_guard<BoardRwLock> lock(mu_);
                    lastMessage_ = err;
                    axisDataJson.clear();
                    return 14;
                }
                if (!z.ReadAxis(h, a, false, dpos, scratch, err, false)) {
                    std::lock_guard<BoardRwLock> lock(mu_);
                    lastMessage_ = err;
                    axisDataJson.clear();
                    return 14;
                }
            } else {
                if (!z.ReadAxis(h, a, false, dpos, mspeed, err, includeVelocity)) {
                    std::lock_guard<BoardRwLock> lock(mu_);
                    lastMessage_ = err;
                    axisDataJson.clear();
                    return 14;
                }
                if (!z.ReadAxis(h, a, true, mpos, scratch, err, false)) {
                    std::lock_guard<BoardRwLock> lock(mu_);
                    lastMessage_ = err;
                    axisDataJson.clear();
                    return 14;
                }
            }
            localMpos[static_cast<size_t>(a)] = mpos;
            localDpos[static_cast<size_t>(a)] = dpos;
            localPos[static_cast<size_t>(a)] = useMpos ? mpos : dpos;
            localVel[static_cast<size_t>(a)] = mspeed;
        }
    }
    if (outPositions) {
        for (int a = 0; a < axisCount; ++a)
            outPositions[a] = localPos[static_cast<size_t>(a)];
    }
    if (velocities && includeVelocity)
        std::copy(localVel.begin(), localVel.end(), velocities);
    constexpr int kAxisJsonPrecision = 6;
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << std::fixed << std::setprecision(kAxisJsonPrecision);
    json << "[";
    for (int a = 0; a < axisCount; ++a) {
        if (a > 0)
            json << ",";
        const double pos = localPos[static_cast<size_t>(a)];
        const double vel = localVel[static_cast<size_t>(a)];
        json << "{\"axis\":" << a << ",\"position\":" << pos;
        json << (useMpos ? ",\"positionKind\":\"mpos\"" : ",\"positionKind\":\"dpos\"");
        if (localMpos.size() == static_cast<size_t>(axisCount) &&
            localDpos.size() == static_cast<size_t>(axisCount)) {
            json << ",\"mpos\":" << localMpos[static_cast<size_t>(a)];
            json << ",\"dpos\":" << localDpos[static_cast<size_t>(a)];
        }
        if (includeVelocity)
            json << ",\"velocity\":" << vel;
        json << "}";
    }
    json << "]";
    axisDataJson = json.str();
    // 下发线程可能正以读锁占着 mu_。写缓存用 try_lock，拿不到就跳过，采样结果已经在返回值里。
    if (std::unique_lock<BoardRwLock> publish(mu_, std::try_to_lock); publish.owns_lock()) {
        lastAxesSamplePos_ = localPos;
        for (int a = 0; a < axisCount; ++a)
            axisVel_[static_cast<size_t>(a)] = localVel[static_cast<size_t>(a)];
        lastAxisDataJson_ = axisDataJson;
    }
    return 0;
}

int MotionBoard::ReadAxes(int axisCount, bool includeVelocity, std::string& axisDataJson,
    const std::string& positionSource, double* velocities)
{
    std::vector<double> scratch(static_cast<size_t>(axisCount > 0 ? axisCount : 0));
    const int rc = ReadAxesMonitorPoll(axisCount, includeVelocity, positionSource, axisDataJson,
        axisCount > 0 ? scratch.data() : nullptr, velocities);
    if (rc != 0)
        return rc;
    const bool useMpos = ReadAxesUseMpos(positionSource);
    std::lock_guard<BoardRwLock> lock(mu_);
    std::ostringstream display;
    display << std::fixed << std::setprecision(6);
    display << "Axis snapshot (" << axisCount << " axes @ " << endpoint_ << ", "
            << (useMpos ? "MPOS" : "DPOS") << ")\n";
    for (int a = 0; a < axisCount; ++a) {
        display << "  Axis" << a << "  pos=" << lastAxesSamplePos_[static_cast<size_t>(a)];
        if (includeVelocity)
            display << "  vel=" << axisVel_[static_cast<size_t>(a)];
        display << "\n";
    }
    lastMessage_ = display.str();
    if (!lastMessage_.empty() && lastMessage_.back() == '\n')
        lastMessage_.pop_back();
    return 0;
}

void MotionBoard::CopyAxisPositions(int axisCount, double* outPositions) const
{
    if (!outPositions || axisCount <= 0)
        return;
    std::shared_lock<BoardRwLock> lock(mu_);
    const bool useSample =
        lastAxesSamplePos_.size() >= static_cast<size_t>(axisCount) && !lastAxesSamplePos_.empty();
    const int n = std::min(axisCount, axisCount_);
    for (int a = 0; a < n; ++a) {
        outPositions[a] = useSample ? lastAxesSamplePos_[static_cast<size_t>(a)]
                                  : axisPos_[static_cast<size_t>(a)];
    }
    for (int a = n; a < axisCount; ++a)
        outPositions[a] = 0.0;
}

int MotionBoard::MoveAbs(int axis, double position, double speed)
{
    std::unique_lock<BoardRwLock> lock(mu_);
    if (int rc = RequireConnected())
        return rc;
    EnsureAxisState(axisCount_);
    if (axis < 0 || axis >= axisCount_) {
        lastMessage_ = "invalid axis";
        return 2;
    }
    if (!axisEnabled_[static_cast<size_t>(axis)]) {
        lastMessage_ = "axis disabled";
        return 3;
    }
    if (UsingMonitor()) {
        if (int rc = SyncAxisStateFromZmc(axisCount_))
            return rc;
        std::vector<float> pos(static_cast<size_t>(axisCount_), 0.f);
        for (int a = 0; a < axisCount_; ++a)
            pos[static_cast<size_t>(a)] = static_cast<float>(axisPos_[static_cast<size_t>(a)]);
        pos[static_cast<size_t>(axis)] = static_cast<float>(position);
        std::string err;
        if (int mrc = MonitorLink::MoveAbs(axisCount_, pos.data(), static_cast<float>(speed), err)) {
            lastMessage_ = err;
            return mrc;
        }
        lock.unlock();
        if (int waitRc = WaitAllAxesIdle(axisCount_, 120000, 0)) {
            std::lock_guard<BoardRwLock> again(mu_);
            if (waitRc == 10) {
                lastMessage_ = "wait axes idle timeout (monitor)";
                return 16;
            }
            return waitRc;
        }
        lock.lock();
        return SyncAxisStateFromZmc(axisCount_);
    }
    if (UsingZMotion()) {
        if (int rc = InitZMotionAxes(axisCount_, speed))
            return rc;
        std::vector<float> pos(static_cast<size_t>(axisCount_), 0.f);
        for (int a = 0; a < axisCount_; ++a)
            pos[static_cast<size_t>(a)] = static_cast<float>(axisPos_[static_cast<size_t>(a)]);
        pos[static_cast<size_t>(axis)] = static_cast<float>(position);
        std::string err;
        if (!ZMotionBridge::Instance().MoveAbsMulti(zmcHandle_, axisCount_, pos.data(), err)) {
            lastMessage_ = err;
            return 15;
        }
        lock.unlock();
        if (int waitRc = WaitAllAxesIdle(axisCount_, 120000, 0)) {
            std::lock_guard<BoardRwLock> again(mu_);
            if (waitRc == 10) {
                lastMessage_ = "wait axes idle timeout (master axis 0)";
                return 16;
            }
            return waitRc;
        }
        lock.lock();
        return SyncAxisStateFromZmc(axisCount_);
    }
    axisPos_[static_cast<size_t>(axis)] = position;
    axisVel_[static_cast<size_t>(axis)] = 0;
    axisMoving_[static_cast<size_t>(axis)] = false;
    lastMessage_ = "move abs axis " + std::to_string(axis) + " -> " + std::to_string(position);
    return 0;
}

int MotionBoard::MoveRel(int axis, double delta, double speed)
{
    double target = 0;
    {
        std::lock_guard<BoardRwLock> lock(mu_);
        if (int rc = RequireConnected())
            return rc;
        EnsureAxisState(axisCount_);
        if (axis < 0 || axis >= axisCount_) {
            lastMessage_ = "invalid axis";
            return 2;
        }
        target = axisPos_[static_cast<size_t>(axis)] + delta;
    }
    return MoveAbs(axis, target, speed);
}

int MotionBoard::Jog(int axis, int direction, double speed, int maxMs)
{
    (void)speed;
    if (int rc = RequireConnected())
        return rc;
    EnsureAxisState(axisCount_);
    if (axis < 0 || axis >= axisCount_) {
        lastMessage_ = "invalid axis";
        return 2;
    }
    const double step = (direction >= 0 ? 1.0 : -1.0) * std::max(0.001, speed * maxMs / 1000.0);
    axisPos_[static_cast<size_t>(axis)] += step;
    axisMoving_[static_cast<size_t>(axis)] = false;
    lastMessage_ = "jog axis " + std::to_string(axis) + " dir=" + std::to_string(direction);
    return 0;
}

int MotionBoard::Stop(int axis, bool emergency)
{
    if (int rc = RequireConnected())
        return rc;
    if (UsingMonitor()) {
        std::string err;
        (void)axis;
        if (int src = MonitorLink::Stop(emergency, err)) {
            lastMessage_ = err;
            return src;
        }
        lastMessage_ = emergency ? "emergency stop (Monitor)" : "stop (Monitor)";
        return SyncAxisStateFromZmc(axisCount_);
    }
    if (UsingZMotion()) {
        std::string err;
        if (axis >= 0 && axis < axisCount_) {
            if (!ZMotionBridge::Instance().CancelAxis(zmcHandle_, axis, err)) {
                lastMessage_ = err;
                return 17;
            }
        } else if (!ZMotionBridge::Instance().CancelAll(zmcHandle_, axisCount_, err)) {
            lastMessage_ = err;
            return 17;
        }
        lastMessage_ = emergency ? "emergency stop (ZMotion)" : "stop (ZMotion)";
        return SyncAxisStateFromZmc(axisCount_);
    }
    EnsureAxisState(axisCount_);
    if (axis < 0) {
        for (int a = 0; a < axisCount_; ++a) {
            axisVel_[static_cast<size_t>(a)] = 0;
            axisMoving_[static_cast<size_t>(a)] = false;
        }
    } else if (axis < axisCount_) {
        axisVel_[static_cast<size_t>(axis)] = 0;
        axisMoving_[static_cast<size_t>(axis)] = false;
    }
    lastMessage_ = emergency ? "emergency stop" : "stop";
    return 0;
}

int MotionBoard::Home(int axis, int mode, double speed)
{
    (void)mode;
    (void)speed;
    return MoveAbs(axis, 0.0, speed);
}

int MotionBoard::WaitDone(int axis, int timeoutMs)
{
    if (int rc = RequireConnected())
        return rc;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!IsAxisIdle(axis)) {
        if (std::chrono::steady_clock::now() > deadline) {
            lastMessage_ = "wait done timeout";
            return 10;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    lastMessage_ = "axis idle";
    return 0;
}

int MotionBoard::SetAxisParams(int axis, float speed, float accel, float decel, float units)
{
    std::lock_guard<BoardRwLock> lock(mu_);
    if (int rc = RequireConnected())
        return rc;
    EnsureAxisState(std::max(axisCount_, axis + 1));
    if (axis < 0 || axis >= 32) {
        lastMessage_ = "invalid axis";
        return 2;
    }
    if (speed < 0.f && accel < 0.f && decel < 0.f && units < 0.f) {
        lastMessage_ = "SetAxisParams: no fields to apply";
        return 4;
    }
    if (UsingMonitor()) {
        std::string err;
        if (!MonitorLink::IsAttached()) {
            if (int arc = MonitorLink::AttachWithWait(0, err)) {
                lastMessage_ = err;
                return 11;
            }
        }
        if (int lrc = MonitorLink::EnsureExclusiveForMotion(err)) {
            lastMessage_ = err;
            return lrc;
        }
        if (int mrc = MonitorLink::SetAxisParams(axis, speed, accel, decel, units, err)) {
            lastMessage_ = err;
            return mrc;
        }
        std::ostringstream os;
        os << "SetAxisParams axis " << axis;
        if (speed >= 0.f)
            os << " speed=" << speed;
        if (accel >= 0.f)
            os << " accel=" << accel;
        if (decel >= 0.f)
            os << " decel=" << decel;
        if (units >= 0.f)
            os << " units=" << units;
        os << " (via PlatformMonitor)";
        lastMessage_ = os.str();
        return 0;
    }
    if (UsingZMotion()) {
        std::string err;
        if (!ZMotionBridge::Instance().ApplyAxisParams(zmcHandle_, axis, speed, accel, decel, units, err)) {
            lastMessage_ = err;
            return 15;
        }
        std::ostringstream os;
        os << "SetAxisParams axis " << axis;
        if (speed >= 0.f)
            os << " speed=" << speed;
        if (accel >= 0.f)
            os << " accel=" << accel;
        if (decel >= 0.f)
            os << " decel=" << decel;
        if (units >= 0.f)
            os << " units=" << units;
        lastMessage_ = os.str();
        return 0;
    }
    lastMessage_ = "SetAxisParams axis " + std::to_string(axis) + " (sim)";
    return 0;
}

int MotionBoard::SetSpeed(int axis, double speed, double accel)
{
    return SetAxisParams(axis, static_cast<float>(speed), static_cast<float>(accel), -1.f, -1.f);
}

int MotionBoard::EnableAxis(int axis, bool enable)
{
    if (int rc = RequireConnected())
        return rc;
    EnsureAxisState(axisCount_);
    if (axis < 0 || axis >= axisCount_) {
        lastMessage_ = "invalid axis";
        return 2;
    }
    axisEnabled_[static_cast<size_t>(axis)] = enable;
    lastMessage_ = enable ? "axis enabled" : "axis disabled";
    return 0;
}

int MotionBoard::ReadDigitalIn(int bit, int count, std::string& bitsJson)
{
    if (int rc = RequireConnected())
        return rc;
    if (bit < 0 || count <= 0 || bit + count > 32) {
        lastMessage_ = "invalid DI range";
        return 2;
    }
    EnsureAxisState(axisCount_);
    if (UsingMonitor()) {
        PmonSnapshotView snap{};
        std::string err;
        if (MonitorLink::ReadSnapshot(snap, err) != 0) {
            lastMessage_ = err;
            return 14;
        }
        const uint32_t di = snap.digitalInBits;
        std::ostringstream os;
        os << "[";
        for (int i = 0; i < count; ++i) {
            const int ionum = bit + i;
            const int v = (di >> ionum) & 1u;
            digitalIn_[static_cast<size_t>(ionum)] = v;
            if (i)
                os << ",";
            os << v;
        }
        os << "]";
        bitsJson = os.str();
        lastDataJson_ = bitsJson;
        lastMessage_ = "read DI (Monitor snapshot)";
        return 0;
    }
    if (UsingZMotion()) {
        auto& z = ZMotionBridge::Instance();
        if (!z.HasDigitalIo()) {
            lastMessage_ = "zauxdll IO APIs unavailable (ZAux_Direct_GetIn / SetOp)";
            return 19;
        }
        std::string err;
        std::ostringstream os;
        os << "[";
        for (int i = 0; i < count; ++i) {
            const int ionum = bit + i;
            int v = 0;
            if (!z.ReadIn(zmcHandle_, ionum, v, err)) {
                lastMessage_ = err;
                return 14;
            }
            digitalIn_[static_cast<size_t>(ionum)] = v;
            if (i)
                os << ",";
            os << v;
        }
        os << "]";
        bitsJson = os.str();
        lastDataJson_ = bitsJson;
        lastMessage_ = "read DI (ZMotion)";
        return 0;
    }
    std::ostringstream os;
    os << "[";
    for (int i = 0; i < count; ++i) {
        if (i)
            os << ",";
        os << digitalIn_[static_cast<size_t>(bit + i)];
    }
    os << "]";
    bitsJson = os.str();
    lastDataJson_ = bitsJson;
    lastMessage_ = "read DI (sim)";
    return 0;
}

int MotionBoard::ReadDigitalInBit(int bit, int& value)
{
    if (int rc = RequireConnected())
        return rc;
    if (bit < 0 || bit >= 32) {
        lastMessage_ = "invalid DI bit";
        return 2;
    }
    EnsureAxisState(axisCount_);
    std::string bitsJson;
    if (int rc = ReadDigitalIn(bit, 1, bitsJson))
        return rc;
    value = digitalIn_[static_cast<size_t>(bit)];
    return 0;
}

int MotionBoard::WriteDigitalOut(int bit, int value)
{
    if (int rc = RequireConnected())
        return rc;
    if (bit < 0 || bit >= 32) {
        lastMessage_ = "invalid DO bit";
        return 2;
    }
    if (UsingMonitor()) {
        std::string err;
        if (int rc = MonitorLink::SetOp(bit, value ? 1 : 0, err)) {
            lastMessage_ = err;
            return rc;
        }
        digitalOut_[static_cast<size_t>(bit)] = value ? 1 : 0;
        lastMessage_ = "write DO " + std::to_string(bit) + "=" + std::to_string(value) + " (Monitor)";
        return 0;
    }
    if (UsingZMotion()) {
        auto& z = ZMotionBridge::Instance();
        if (!z.HasDigitalIo()) {
            lastMessage_ = "zauxdll IO APIs unavailable (ZAux_Direct_SetOp)";
            return 19;
        }
        std::string err;
        if (!z.SetOut(zmcHandle_, bit, value ? 1 : 0, err)) {
            lastMessage_ = err;
            return 14;
        }
        digitalOut_[static_cast<size_t>(bit)] = value ? 1 : 0;
        lastMessage_ = "write DO " + std::to_string(bit) + "=" + std::to_string(value) + " (ZMotion)";
        return 0;
    }
    digitalOut_[static_cast<size_t>(bit)] = value ? 1 : 0;
    lastMessage_ = "write DO " + std::to_string(bit) + "=" + std::to_string(value) + " (sim)";
    return 0;
}

int MotionBoard::WaitDigitalIn(int bit, int expected, int timeoutMs)
{
    return WaitDigitalInConditions({{bit, expected ? 1 : 0}}, "all", timeoutMs);
}

int MotionBoard::WaitDigitalInConditions(const std::vector<std::pair<int, int>>& conditions,
    const std::string& matchMode, int timeoutMs)
{
    if (int rc = RequireConnected())
        return rc;
    if (conditions.empty()) {
        lastMessage_ = "no DI conditions";
        return 5;
    }
    const bool matchAny = ToLowerAscii(matchMode) == "any";
    for (const auto& c : conditions) {
        if (c.first < 0 || c.first >= 32) {
            lastMessage_ = "invalid DI bit in conditions";
            return 2;
        }
    }
    EnsureAxisState(axisCount_);
    const bool infinite = timeoutMs <= 0;
    const auto deadline =
        infinite ? std::chrono::steady_clock::time_point::max()
                 : std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    const bool useMon = UsingMonitor();
    const bool useZ = UsingZMotion();
    ZMotionBridge* zPtr = useZ ? &ZMotionBridge::Instance() : nullptr;
    if (useZ && !zPtr->HasDigitalIo()) {
        lastMessage_ = "zauxdll IO APIs unavailable (ZAux_Direct_GetIn)";
        return 19;
    }

    std::vector<int> uniqueBits;
    uniqueBits.reserve(conditions.size());
    for (const auto& c : conditions) {
        if (std::find(uniqueBits.begin(), uniqueBits.end(), c.first) == uniqueBits.end())
            uniqueBits.push_back(c.first);
    }

    auto readBit = [&](int bit, int& outVal) -> int {
        if (useMon) {
            PmonSnapshotView snap{};
            std::string err;
            if (MonitorLink::ReadSnapshot(snap, err) != 0) {
                lastMessage_ = err;
                return 14;
            }
            outVal = static_cast<int>((snap.digitalInBits >> bit) & 1u);
            digitalIn_[static_cast<size_t>(bit)] = outVal;
            return 0;
        }
        outVal = digitalIn_[static_cast<size_t>(bit)];
        if (!useZ)
            return 0;
        std::string err;
        if (!zPtr->ReadIn(zmcHandle_, bit, outVal, err)) {
            lastMessage_ = err;
            return 14;
        }
        digitalIn_[static_cast<size_t>(bit)] = outVal;
        return 0;
    };

    while (true) {
        if (FlowRunScope::ShouldAbort()) {
            lastMessage_ = "flow stopped by user";
            return FlowRunScope::kUserStoppedRc;
        }
        for (int bit : uniqueBits) {
            int v = 0;
            if (int rr = readBit(bit, v))
                return rr;
        }
        int matched = 0;
        for (const auto& c : conditions) {
            const int v = digitalIn_[static_cast<size_t>(c.first)];
            if (v == (c.second ? 1 : 0))
                ++matched;
        }
        const bool ok = matchAny ? matched > 0 : matched == static_cast<int>(conditions.size());
        if (ok) {
            lastMessage_ = useMon ? "DI conditions matched (Monitor)"
                                : (useZ ? "DI conditions matched (ZMotion)" : "DI conditions matched (sim)");
            if (matchAny)
                lastMessage_ += " any";
            else
                lastMessage_ += " all";
            return 0;
        }
        if (!infinite && std::chrono::steady_clock::now() > deadline) {
            lastMessage_ = "wait DI timeout";
            return 10;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

int MotionBoard::PulseOut(int bit, int pulseMs)
{
    if (int rc = WriteDigitalOut(bit, 1))
        return rc;
    std::this_thread::sleep_for(std::chrono::milliseconds(pulseMs));
    return WriteDigitalOut(bit, 0);
}

int MotionBoard::ReadAlarm(int axis, std::string& alarmJson)
{
    if (int rc = RequireConnected())
        return rc;
    EnsureAxisState(axisCount_);
    std::ostringstream os;
    os << "{\"axis\":" << axis << ",\"code\":";
    if (axis >= 0 && axis < axisCount_)
        os << axisAlarm_[static_cast<size_t>(axis)];
    else
        os << 0;
    os << "}";
    alarmJson = os.str();
    lastDataJson_ = alarmJson;
    lastMessage_ = "read alarm";
    return 0;
}

int MotionBoard::ClearAlarm(int axis)
{
    if (int rc = RequireConnected())
        return rc;
    EnsureAxisState(axisCount_);
    if (axis < 0) {
        for (int a = 0; a < axisCount_; ++a)
            axisAlarm_[static_cast<size_t>(a)] = 0;
    } else if (axis < axisCount_) {
        axisAlarm_[static_cast<size_t>(axis)] = 0;
    }
    lastMessage_ = "clear alarm";
    return 0;
}

namespace {

constexpr int kAxisStatusFwdHard = 16;
constexpr int kAxisStatusRevHard = 32;
constexpr int kAxisStatusHoming = 64;
constexpr int kAxisStatusFsExceeded = 512;
constexpr int kAxisStatusRsExceeded = 1024;

bool DiActive(const std::vector<int>& di, int inNum)
{
    return inNum >= 0 && inNum < static_cast<int>(di.size()) && di[static_cast<size_t>(inNum)] != 0;
}

std::string BuildLimitsJson(int axis, int fwdIn, int revIn, int datumIn, double fsLimit, double rsLimit,
    int axisStatus, const std::vector<int>& di)
{
    const bool fwdHard = (axisStatus & kAxisStatusFwdHard) != 0;
    const bool revHard = (axisStatus & kAxisStatusRevHard) != 0;
    const bool homing = (axisStatus & kAxisStatusHoming) != 0;
    const bool fsEx = (axisStatus & kAxisStatusFsExceeded) != 0;
    const bool rsEx = (axisStatus & kAxisStatusRsExceeded) != 0;
    const bool datumDi = DiActive(di, datumIn);
    std::ostringstream os;
    os << "{\"axis\":" << axis << ",\"fwdIn\":" << fwdIn << ",\"revIn\":" << revIn << ",\"datumIn\":" << datumIn
       << ",\"fsLimit\":" << fsLimit << ",\"rsLimit\":" << rsLimit << ",\"axisStatus\":" << axisStatus
       << ",\"fwdHardActive\":" << (fwdHard ? "true" : "false") << ",\"revHardActive\":"
       << (revHard ? "true" : "false") << ",\"fsExceeded\":" << (fsEx ? "true" : "false") << ",\"rsExceeded\":"
       << (rsEx ? "true" : "false") << ",\"homing\":" << (homing ? "true" : "false") << ",\"datumActive\":"
       << (datumDi ? "true" : "false") << ",\"pos\":" << (fwdHard ? "true" : "false") << ",\"neg\":"
       << (revHard ? "true" : "false") << ",\"home\":" << (datumDi || homing ? "true" : "false") << "}";
    return os.str();
}

} // namespace

int MotionBoard::ReadLimits(int axis, std::string& limitsJson)
{
    if (int rc = RequireConnected())
        return rc;
    EnsureAxisState(axisCount_);
    if (axis < 0 || axis >= axisCount_) {
        lastMessage_ = "invalid axis";
        return 2;
    }
    const size_t ai = static_cast<size_t>(axis);
    if (UsingZMotion()) {
        auto& z = ZMotionBridge::Instance();
        if (!z.HasLimitsApi()) {
            lastMessage_ = "zauxdll limit APIs unavailable; update zauxdll";
            return 19;
        }
        ZAxisLimits lim{};
        std::string err;
        if (!z.ReadLimits(zmcHandle_, axis, lim, err)) {
            lastMessage_ = err;
            return 14;
        }
        limitsJson = BuildLimitsJson(axis, lim.fwdIn, lim.revIn, lim.datumIn, lim.fsLimit, lim.rsLimit,
            lim.axisStatus, digitalIn_);
        lastDataJson_ = limitsJson;
        lastMessage_ = "read limits";
        return 0;
    }
    int axisStatus = 0;
    const double pos = axisPos_[ai];
    if (DiActive(digitalIn_, simFwdIn_[ai]))
        axisStatus |= kAxisStatusFwdHard;
    if (DiActive(digitalIn_, simRevIn_[ai]))
        axisStatus |= kAxisStatusRevHard;
    if (pos > simFsLimit_[ai])
        axisStatus |= kAxisStatusFsExceeded;
    if (pos < simRsLimit_[ai])
        axisStatus |= kAxisStatusRsExceeded;
    limitsJson = BuildLimitsJson(axis, simFwdIn_[ai], simRevIn_[ai], simDatumIn_[ai], simFsLimit_[ai],
        simRsLimit_[ai], axisStatus, digitalIn_);
    lastDataJson_ = limitsJson;
    lastMessage_ = "read limits (sim)";
    return 0;
}

int MotionBoard::SetLimits(int axis, const std::optional<int>& fwdIn, const std::optional<int>& revIn,
    const std::optional<int>& datumIn, const std::optional<double>& fsLimit, const std::optional<double>& rsLimit)
{
    if (int rc = RequireConnected())
        return rc;
    EnsureAxisState(axisCount_);
    if (axis < 0 || axis >= axisCount_) {
        lastMessage_ = "invalid axis";
        return 2;
    }
    if (!fwdIn && !revIn && !datumIn && !fsLimit && !rsLimit) {
        lastMessage_ = "no limit fields to set";
        return 5;
    }
    const size_t ai = static_cast<size_t>(axis);
    if (UsingZMotion()) {
        auto& z = ZMotionBridge::Instance();
        std::string err;
        std::optional<float> fs;
        std::optional<float> rs;
        if (fsLimit)
            fs = static_cast<float>(*fsLimit);
        if (rsLimit)
            rs = static_cast<float>(*rsLimit);
        if (!z.WriteLimits(zmcHandle_, axis, fwdIn, revIn, datumIn, fs, rs, err)) {
            lastMessage_ = err;
            return 14;
        }
    } else {
        if (fwdIn)
            simFwdIn_[ai] = *fwdIn;
        if (revIn)
            simRevIn_[ai] = *revIn;
        if (datumIn)
            simDatumIn_[ai] = *datumIn;
        if (fsLimit)
            simFsLimit_[ai] = *fsLimit;
        if (rsLimit)
            simRsLimit_[ai] = *rsLimit;
    }
    std::string limJson;
    if (int rr = ReadLimits(axis, limJson))
        return rr;
    lastMessage_ = "set limits axis " + std::to_string(axis);
    return 0;
}

int MotionBoard::CompareOut(int axis, double position, int outBit)
{
    (void)axis;
    (void)position;
    return PulseOut(outBit, 10);
}

int MotionBoard::CamTable(int masterAxis, int slaveAxis, const std::string& tableJson)
{
    (void)tableJson;
    if (int rc = RequireConnected())
        return rc;
    lastMessage_ = "cam table (sim) master=" + std::to_string(masterAxis) + " slave=" +
                   std::to_string(slaveAxis);
    return 0;
}

int MotionBoard::Handwheel(int axis, double ratio)
{
    if (int rc = RequireConnected())
        return rc;
    lastMessage_ = "handwheel (sim) axis=" + std::to_string(axis) + " ratio=" + std::to_string(ratio);
    return 0;
}