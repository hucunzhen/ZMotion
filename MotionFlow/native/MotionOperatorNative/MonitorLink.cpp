#include "MonitorLink.h"

#include "FlowRunScope.h"
#include "MotionAppConfig.h"
#include "NativeAppLog.h"
#include "TcpOffsetKinematics.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

namespace {

bool gAttached = false;
std::mutex g_attachMu;

template <typename Fn>
int InvokeWhileAbortable(Fn&& fn)
{
    std::atomic<bool> done{false};
    std::thread watch([&] {
        while (!done.load(std::memory_order_acquire)) {
            if (FlowRunScope::ShouldAbort()) {
                if (FlowRunScope::ShouldStopMotion())
                    PMON_Client_Stop(0);
                else
                    PMON_Client_ReleaseDispatch();
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
    });
    const int rc = fn();
    done.store(true, std::memory_order_release);
    if (watch.joinable())
        watch.join();
    return rc;
}

std::vector<double> FlattenPathPoints(const std::vector<std::vector<double>>& points, int axisCount)
{
    std::vector<double> flat;
    if (axisCount <= 0)
        return flat;
    flat.reserve(points.size() * static_cast<size_t>(axisCount));
    for (const auto& row : points) {
        for (int a = 0; a < axisCount; ++a)
            flat.push_back(a < static_cast<int>(row.size()) ? row[static_cast<size_t>(a)] : 0.0);
    }
    return flat;
}

std::string MotionLeaseHint(int rc)
{
    if (rc == 30)
        return "运动独占租约无效：须先「连接控制器」(monitor)；或监视器「强制释放独占」后「断开连接」再连。"
               " 另有进程占用时快照可见 exclusiveHolder。";
    if (rc == 31)
        return "运动独占已被其它客户端占用，可在 PlatformMonitor 监视器「强制释放独占」。";
    if (rc == 16)
        return "段运动超时（Monitor 等轴 idle 失败）：检查轴告警/使能/限位、实际是否在动；TCP/螺旋段过慢时升级 PlatformMonitor 或改用路径 Buffer。";
    return {};
}

void AppendMonitorSnapshotMessage(std::string& err)
{
    PmonSnapshotView snap{};
    memset(&snap, 0, sizeof snap);
    if (PMON_Client_ReadSnapshot(&snap) != 0)
        return;
    if (snap.lastMessage[0] != '\0')
        err += " | " + std::string(snap.lastMessage);
}

void AppendMotionLeaseHint(std::string& err, int rc)
{
    const auto hint = MotionLeaseHint(rc);
    if (!hint.empty())
        err += " — " + hint;
}

} // namespace

namespace MonitorLink {

int Attach(std::string& err)
{
    return AttachWithWait(0, err);
}

int AttachWithWait(int timeoutMs, std::string& err)
{
    std::lock_guard<std::mutex> lock(g_attachMu);
    if (gAttached)
        return 0;
    if (timeoutMs < 0)
        timeoutMs = MotionAppConfig::Instance().MonitorAttachTimeoutMs();
    NativeAppLogInfo("Connect",
        "PMON_Client_AttachWait timeoutMs=" + std::to_string(timeoutMs) +
            " (需 PlatformMonitor.exe 已启动且与 appsettings 一致)");
    const int rc = PMON_Client_AttachWait(timeoutMs);
    if (rc != 0) {
        err = "PlatformMonitor unavailable after " + std::to_string(timeoutMs) +
              "ms — 先运行 PlatformMonitor，或将 motion.backend=direct 且 Connect.link=simulator/local";
        NativeAppLogWarn("Connect", err);
        return rc;
    }
    gAttached = true;
    return 0;
}

void Detach()
{
    std::lock_guard<std::mutex> lock(g_attachMu);
    if (!gAttached)
        return;
    if (PMON_Client_GetLeaseToken() != 0)
        PMON_Client_ReleaseExclusive();
    PMON_Client_Detach();
    gAttached = false;
}

bool IsAttached()
{
    std::lock_guard<std::mutex> lock(g_attachMu);
    return gAttached;
}

int ReadSnapshot(PmonSnapshotView& out, std::string& err)
{
    std::lock_guard<std::mutex> lock(g_attachMu);
    memset(&out, 0, sizeof out);
    const int rc = PMON_Client_ReadSnapshot(&out);
    if (rc != 0)
        err = "PMON_Client_ReadSnapshot rc=" + std::to_string(rc);
    return rc;
}

int Ping(std::string& err)
{
    char buf[256]{};
    const int rc = PMON_Client_Ping(buf, sizeof buf);
    if (rc != 0) {
        err = "PMON ping failed rc=" + std::to_string(rc);
        if (buf[0])
            err += std::string(": ") + buf;
        return rc;
    }
    err = buf;
    return 0;
}

int Stop(bool emergency, std::string& err)
{
    const int rc = PMON_Client_Stop(emergency ? 1 : 0);
    if (rc != 0)
        err = "PMON_Client_Stop rc=" + std::to_string(rc);
    return rc;
}

int AcquireExclusive(const std::string& label, std::string& err)
{
    if (int rc = EnsureAttached(err))
        return rc;
    uint64_t token = 0;
    const int arc = PMON_Client_AcquireExclusive(label.c_str(), &token);
    if (arc == 31) {
        err = "运动独占已被其它客户端占用（可在监视器「强制释放独占」）";
        return arc;
    }
    if (arc != 0)
        err = "PMON_Client_AcquireExclusive rc=" + std::to_string(arc);
    return arc;
}

int EnsureExclusiveForMotion(std::string& err)
{
    return AcquireExclusive("MotionFlow", err);
}

int ReleaseExclusive(std::string& err)
{
    const int rc = PMON_Client_ReleaseExclusive();
    if (rc != 0)
        err = "PMON_Client_ReleaseExclusive rc=" + std::to_string(rc);
    return rc;
}

int ForceReleaseExclusive(std::string& err)
{
    if (int rc = EnsureAttached(err))
        return rc;
    const int frc = PMON_Client_ForceReleaseExclusive();
    if (frc != 0)
        err = "PMON_Client_ForceReleaseExclusive rc=" + std::to_string(frc);
    return frc;
}

int MoveAbs(int axisCount, const float* positions, float speed, std::string& err)
{
    const int rc = PMON_Client_MoveAbs(axisCount, positions, speed);
    if (rc != 0)
        err = "PMON_Client_MoveAbs rc=" + std::to_string(rc);
    return rc;
}

int SetAxisParams(int axis, float speed, float accel, float decel, float units, std::string& err)
{
    if (int rc = EnsureAttached(err))
        return rc;
    const int pipeRc = PMON_Client_SetAxisParams(axis, speed, accel, decel, units);
    if (pipeRc != 0) {
        err = "PMON_Client_SetAxisParams rc=" + std::to_string(pipeRc);
        AppendMotionLeaseHint(err, pipeRc);
        AppendMonitorSnapshotMessage(err);
    }
    return pipeRc;
}

int DispatchPath(int axisCount, double speed, const std::vector<std::vector<double>>& points,
    const std::string& interpMode, int speedAxisCount, const TcpOffsetKinematics4* tcpKin,
    int rotaryUnwrapAxis, int logCommands, bool rotSeparateSp, float pvtTickMs, std::string& err)
{
    if (int rc = EnsureAttached(err))
        return rc;
    const auto flat = FlattenPathPoints(points, axisCount);
    if (flat.empty()) {
        err = "empty path";
        return 3;
    }
    double off[3]{};
    if (tcpKin) {
        off[0] = tcpKin->offsetX;
        off[1] = tcpKin->offsetY;
        off[2] = tcpKin->offsetZ;
    }
    const int useTcp = tcpKin ? 1 : 0;
    const int rotAbout = tcpKin ? static_cast<int>(tcpKin->rotAbout) : static_cast<int>('Z');
    const int rotAxis = tcpKin ? tcpKin->rotAxis : 3;
    NativeAppLogInfo("DispatchPath", "PMON_Client_DispatchPath points=" + std::to_string(points.size()) +
                                         " axes=" + std::to_string(axisCount));
    const float tickMs = pvtTickMs > 1e-4f ? pvtTickMs : 1.f;
    const int rc = InvokeWhileAbortable([&] {
        return PMON_Client_DispatchPath(axisCount, speed, speedAxisCount, flat.data(),
            static_cast<int32_t>(points.size()), interpMode.c_str(), rotaryUnwrapAxis, useTcp,
            useTcp ? off : nullptr, rotAxis, rotAbout, logCommands, rotSeparateSp ? 1 : 0, tickMs);
    });
    if (rc != 0) {
        err = "PMON_Client_DispatchPath rc=" + std::to_string(rc);
        AppendMotionLeaseHint(err, rc);
        AppendMonitorSnapshotMessage(err);
    }
    return rc;
}

int DispatchPathBuffer(int bufferId, int axisCount, double speed, const std::vector<std::vector<double>>& points,
    bool append, const std::string& interpMode, bool waitComplete, int speedAxisCount,
    const TcpOffsetKinematics4* tcpKin, int rotaryUnwrapAxis, int logCommands, bool rotSeparateSp,
    float pvtTickMs, std::string& err)
{
    if (int rc = EnsureAttached(err))
        return rc;
    const auto flat = FlattenPathPoints(points, axisCount);
    if (flat.empty()) {
        err = "empty path";
        return 3;
    }
    double off[3]{};
    if (tcpKin) {
        off[0] = tcpKin->offsetX;
        off[1] = tcpKin->offsetY;
        off[2] = tcpKin->offsetZ;
    }
    const int useTcp = tcpKin ? 1 : 0;
    const int rotAbout = tcpKin ? static_cast<int>(tcpKin->rotAbout) : static_cast<int>('Z');
    const int rotAxis = tcpKin ? tcpKin->rotAxis : 3;
    const float tickMs = pvtTickMs > 1e-4f ? pvtTickMs : 1.f;
    NativeAppLogInfo("DispatchBuffer",
        "PMON_Client_DispatchPathBuffer buffer#" + std::to_string(bufferId) + " points=" +
            std::to_string(points.size()));
    const int rc = InvokeWhileAbortable([&] {
        return PMON_Client_DispatchPathBuffer(bufferId, axisCount, speed, speedAxisCount, flat.data(),
            static_cast<int32_t>(points.size()), interpMode.c_str(), append ? 1 : 0, waitComplete ? 1 : 0,
            rotaryUnwrapAxis, useTcp, useTcp ? off : nullptr, rotAxis, rotAbout, logCommands,
            rotSeparateSp ? 1 : 0, tickMs);
    });
    if (rc != 0) {
        err = "PMON_Client_DispatchPathBuffer rc=" + std::to_string(rc);
        AppendMotionLeaseHint(err, rc);
        AppendMonitorSnapshotMessage(err);
    }
    return rc;
}

int SetOp(int bit, int value, std::string& err)
{
    const int rc = PMON_Client_SetOp(bit, value);
    if (rc != 0)
        err = "PMON_Client_SetOp rc=" + std::to_string(rc);
    return rc;
}

int EnsureAttached(std::string& err)
{
    return AttachWithWait(-1, err);
}

int WaitEvent(const std::string& name, const std::string& mode, int timeoutMs, std::string& err,
    uint64_t* fireUs)
{
    err.clear();
    if (int rc = EnsureAttached(err))
        return rc;
    uint64_t ts = 0;
    const int rc = PMON_Client_WaitEvent(name.c_str(), mode.c_str(), timeoutMs, fireUs ? fireUs : &ts);
    if (rc == 10) {
        err = "wait event timeout: " + name;
        return rc;
    }
    if (rc == 20) {
        err = "Monitor has no events configured (monitor.eventCount)";
        return rc;
    }
    if (rc == 21) {
        err = "event name not in config: " + name;
        return rc;
    }
    if (rc != 0) {
        err = "PMON_Client_WaitEvent rc=" + std::to_string(rc);
        return rc;
    }
    return 0;
}

int AckEvent(int eventIndex, std::string& err)
{
    if (int rc = EnsureAttached(err))
        return rc;
    const int arc = PMON_Client_AckEvent(eventIndex);
    if (arc != 0)
        err = "PMON_Client_AckEvent rc=" + std::to_string(arc);
    return arc;
}

int PollEstopActive(bool& active, std::string& err)
{
    active = false;
    err.clear();
    // 急停轮询不得阻塞 Connect（勿用 EnsureAttached 的 60s 等待）；快照未就绪则本轮跳过。
    if (!IsAttached()) {
        if (int rc = AttachWithWait(0, err))
            return rc;
    }
    PmonSnapshotView snap{};
    if (int rc = ReadSnapshot(snap, err))
        return rc;
    if (snap.estopActive != 0)
        active = true;
    std::string estopName;
    MotionAppConfig::Instance().EstopEventName(estopName);
    for (uint32_t i = 0; i < snap.eventCount; ++i) {
        if (_stricmp(snap.events[i].name, estopName.c_str()) != 0)
            continue;
        if (snap.events[i].latched != 0 || snap.events[i].level != 0)
            active = true;
    }
    return 0;
}

} // namespace MonitorLink