#include "MonitorLink.h"

#include "MotionAppConfig.h"
#include "NativeAppLog.h"

#include <cstring>
#include <mutex>

namespace {

bool gAttached = false;
std::mutex g_attachMu;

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
        err = std::string("PMON ping failed: ") + buf;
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

int MoveAbs(int axisCount, const float* positions, float speed, std::string& err)
{
    const int rc = PMON_Client_MoveAbs(axisCount, positions, speed);
    if (rc != 0)
        err = "PMON_Client_MoveAbs rc=" + std::to_string(rc);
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