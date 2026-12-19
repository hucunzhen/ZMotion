#include "MonitorClientExport.h"

#include "../PlatformMonitor/MonitorProtocol.h"
#include "../PlatformMonitor/SharedSnapshot.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

uint64_t g_leaseToken = 0;
std::mutex g_leaseMu;

uint64_t CurrentLeaseToken()
{
    std::lock_guard<std::mutex> lock(g_leaseMu);
    return g_leaseToken;
}

void StoreLeaseToken(uint64_t token)
{
    std::lock_guard<std::mutex> lock(g_leaseMu);
    g_leaseToken = token;
}

void FillClientIdentity(PmonAcquireExclusivePayload& pl, const char* labelUtf8)
{
    pl.pid = GetCurrentProcessId();
    if (labelUtf8 && labelUtf8[0])
        strncpy_s(pl.label, labelUtf8, _TRUNCATE);
    char path[MAX_PATH]{};
    if (GetModuleFileNameA(nullptr, path, MAX_PATH)) {
        const char* base = strrchr(path, '\\');
        strncpy_s(pl.processName, base ? base + 1 : path, _TRUNCATE);
    }
}

int32_t SendCommand(PmonCmd cmd, const void* payload, uint32_t payloadBytes, PmonResponse& resp)
{
    HANDLE pipe = CreateFileW(kPmonPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
        nullptr);
    if (pipe == INVALID_HANDLE_VALUE)
        return -1;
    DWORD mode = PIPE_READMODE_BYTE;
    SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);

    // 与安装目录 PlatformMonitor.exe 一致：请求头固定 20 字节（含 leaseToken），应答固定含尾部 leaseToken。
    PmonRequestHeader hdr{};
    hdr.magic = kPmonMagic;
    hdr.cmd = static_cast<uint32_t>(cmd);
    hdr.payloadBytes = payloadBytes;
    hdr.leaseToken = CurrentLeaseToken();
    DWORD written = 0;
    if (!WriteFile(pipe, &hdr, sizeof hdr, &written, nullptr) || written != sizeof hdr) {
        CloseHandle(pipe);
        return -2;
    }
    if (payloadBytes > 0 && payload) {
        if (!WriteFile(pipe, payload, payloadBytes, &written, nullptr)) {
            CloseHandle(pipe);
            return -2;
        }
    }
    DWORD read = 0;
    if (!ReadFile(pipe, &resp, sizeof resp, &read, nullptr) || read != sizeof resp) {
        CloseHandle(pipe);
        return -3;
    }
    CloseHandle(pipe);
    return resp.rc;
}

void FillView(const MonitorSnapshotBlock& b, PmonSnapshotView& out)
{
    memset(&out, 0, sizeof out);
    out.sequence = b.hdr.sequence;
    out.snapshotVersion = b.hdr.version;
    out.axisCount = std::min(b.hdr.axisCount, kPmonMaxAxes);
    out.sampleCount = std::min(b.hdr.sampleCount, kPmonMaxSamples);
    out.timestampUs = b.hdr.timestampUs;
    out.connected = b.hdr.connected;
    out.estopActive = b.hdr.estopActive;
    out.digitalInBits = b.hdr.digitalInBits;
    out.lastCmdRc = b.hdr.lastCmdRc;
    strncpy_s(out.lastMessage, b.hdr.lastMessage, _TRUNCATE);
    for (uint32_t a = 0; a < out.axisCount; ++a) {
        out.axes[a].mpos = b.axes[a].mpos;
        out.axes[a].dpos = b.axes[a].dpos;
        out.axes[a].mspeed = b.axes[a].mspeed;
        out.axes[a].idle = b.axes[a].idle;
        out.axes[a].alarm = b.axes[a].alarm;
    }
    for (uint32_t s = 0; s < out.sampleCount; ++s) {
        strncpy_s(out.samples[s].name, b.samples[s].name, _TRUNCATE);
        out.samples[s].value = b.samples[s].value;
        out.samples[s].ok = b.samples[s].ok;
        out.samples[s].kind = b.samples[s].kind;
    }
    out.eventCount = std::min(b.hdr.eventCount, kPmonMaxEvents);
    out.eventQueueSeq = b.hdr.eventQueueSeq;
    out.sparseSampleCount = 0;
    out.catalogCount = 0;
    if (b.hdr.version >= 5) {
        out.exclusiveActive = b.hdr.exclusiveActive;
        out.exclusiveHolderPid = b.hdr.exclusiveHolderPid;
        out.exclusiveAcquiredUs = b.hdr.exclusiveAcquiredUs;
        strncpy_s(out.exclusiveHolderLabel, b.hdr.exclusiveHolderLabel, _TRUNCATE);
        strncpy_s(out.exclusiveHolderProcess, b.hdr.exclusiveHolderProcess, _TRUNCATE);
    }
    if (b.hdr.version >= 4) {
        out.sparseSampleCount = std::min(b.hdr.sparseSampleCount, kPmonMaxSparseSamples);
        out.catalogCount = b.hdr.catalogCount;
        for (uint32_t s = 0; s < out.sparseSampleCount; ++s) {
            const auto& sp = b.sparseSamples[s];
            out.sparseSamples[s].catalogId = sp.catalogId;
            out.sparseSamples[s].value = sp.value;
            out.sparseSamples[s].ok = sp.ok;
            out.sparseSamples[s].kind = sp.kind;
            out.sparseSamples[s].stale = sp.stale;
            out.sparseSamples[s].lastUpdateUs = sp.lastUpdateUs;
            strncpy_s(out.sparseSamples[s].name, sp.name, _TRUNCATE);
        }
    }
    for (uint32_t e = 0; e < kPmonMaxEvents; ++e) {
        if (e < out.eventCount) {
            strncpy_s(out.events[e].name, b.events[e].name, _TRUNCATE);
            out.events[e].level = b.events[e].level;
            out.events[e].latched = b.events[e].latched;
            out.events[e].fireCount = b.events[e].fireCount;
            out.events[e].lastFireUs = b.events[e].lastFireUs;
        } else {
            memset(&out.events[e], 0, sizeof out.events[e]);
        }
    }
}

uint32_t g_lastConsumedQueueSeq = 0;
std::mutex g_dispatchMu;

int32_t ExecuteDispatchMapping(PmonDispatchKind kind, PmonDispatchMappingHeader& hdr, const double* pointsRowMajor)
{
    if (!pointsRowMajor || hdr.pointCount == 0 || hdr.axisCount <= 0)
        return -1;
    if (hdr.pointCount > kPmonMaxDispatchPoints ||
        hdr.axisCount > static_cast<int32_t>(kPmonMaxDispatchAxes))
        return -1;
    const size_t mappingBytes = sizeof(PmonDispatchMappingHeader) +
                                static_cast<size_t>(hdr.pointCount) *
                                    static_cast<size_t>(hdr.axisCount) * sizeof(double);
    HANDLE map =
        CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, static_cast<DWORD>(mappingBytes),
            kPmonDispatchMappingName);
    if (!map)
        return -4;
    void* view = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, mappingBytes);
    if (!view) {
        CloseHandle(map);
        return -4;
    }
    hdr.magic = kPmonMagic;
    hdr.version = kPmonDispatchMappingVersion;
    hdr.kind = kind;
    hdr.ready = 1;
    memcpy(view, &hdr, sizeof hdr);
    memcpy(static_cast<uint8_t*>(view) + sizeof hdr, pointsRowMajor,
        mappingBytes - sizeof(PmonDispatchMappingHeader));
    FlushViewOfFile(view, mappingBytes);

    PmonDispatchPathExecutePayload pl{};
    pl.mappingBytes = static_cast<uint32_t>(mappingBytes);
    PmonResponse resp{};
    const int32_t pipeRc = SendCommand(PmonCmd::DispatchPath, &pl, sizeof pl, resp);
    UnmapViewOfFile(view);
    CloseHandle(map);
    if (pipeRc < 0)
        return pipeRc;
    return resp.rc;
}

void FillTcpFields(PmonDispatchMappingHeader& hdr, int32_t useTcp, const double* tcpOffset3,
    int32_t tcpRotAxis, int32_t tcpRotAboutChar)
{
    hdr.useTcpPathLength = useTcp != 0 ? 1u : 0u;
    if (useTcp && tcpOffset3) {
        hdr.tcpOffsetX = tcpOffset3[0];
        hdr.tcpOffsetY = tcpOffset3[1];
        hdr.tcpOffsetZ = tcpOffset3[2];
    }
    hdr.tcpRotAxis = tcpRotAxis;
    hdr.tcpRotAbout = static_cast<char>(tcpRotAboutChar ? tcpRotAboutChar : 'Z');
}

int32_t DispatchPathCommon(PmonDispatchKind kind, int32_t bufferId, int32_t axisCount, double speed,
    int32_t speedAxisCount, const double* pointsRowMajor, int32_t pointCount, const char* interpModeUtf8,
    int32_t append, int32_t waitComplete, int32_t rotaryUnwrapAxis, int32_t useTcpPathLength,
    const double* tcpOffset3, int32_t tcpRotAxis, int32_t tcpRotAboutChar, int32_t logCommands,
    int32_t rotSeparateSp, float pvtTickMs)
{
    std::lock_guard<std::mutex> lock(g_dispatchMu);
    PmonDispatchMappingHeader hdr{};
    hdr.axisCount = axisCount;
    hdr.speedAxisCount = speedAxisCount;
    hdr.speed = speed;
    hdr.rotSeparateSp = rotSeparateSp != 0 ? 1u : 0u;
    hdr.pvtTickMs = pvtTickMs > 1e-4f ? pvtTickMs : 1.f;
    hdr.pointCount = static_cast<uint32_t>(pointCount);
    hdr.bufferId = bufferId;
    hdr.append = append != 0 ? 1u : 0u;
    hdr.waitComplete = waitComplete != 0 ? 1u : 0u;
    hdr.rotaryUnwrapAxis = rotaryUnwrapAxis;
    hdr.logCommands = logCommands;
    if (interpModeUtf8)
        strncpy_s(hdr.interpMode, interpModeUtf8, _TRUNCATE);
    FillTcpFields(hdr, useTcpPathLength, tcpOffset3, tcpRotAxis, tcpRotAboutChar);
    return ExecuteDispatchMapping(kind, hdr, pointsRowMajor);
}

int FindEventIndexByName(const MonitorSnapshotBlock& b, const char* nameUtf8)
{
    if (!nameUtf8 || !nameUtf8[0])
        return -1;
    const uint32_t n = std::min(b.hdr.eventCount, kPmonMaxEvents);
    for (uint32_t i = 0; i < n; ++i) {
        if (_stricmp(b.events[i].name, nameUtf8) == 0)
            return static_cast<int>(i);
    }
    return -1;
}

bool FindPulseInQueue(const MonitorSnapshotBlock& b, int eventIndex, uint32_t afterSeq, uint64_t& tsOut,
    uint32_t& matchedSeq)
{
    uint32_t best = afterSeq;
    uint64_t bestTs = 0;
    for (uint32_t i = 0; i < kPmonEventQueueSize; ++i) {
        const auto& q = b.eventQueue[i];
        if (q.queueSeq > afterSeq && q.eventIndex == static_cast<uint16_t>(eventIndex) && q.queueSeq >= best) {
            best = q.queueSeq;
            bestTs = q.timestampUs;
        }
    }
    if (best > afterSeq) {
        matchedSeq = best;
        tsOut = bestTs;
        return true;
    }
    return false;
}

std::string LowerMode(const char* modeUtf8)
{
    std::string s = modeUtf8 ? modeUtf8 : "pulse";
    for (char& c : s)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

int32_t ReloadConfigWithPath(const char* pathUtf8, PmonResponse& resp)
{
    PmonReloadConfigPayload pl{};
    if (pathUtf8 && pathUtf8[0])
        strncpy_s(pl.configPathUtf8, pathUtf8, _TRUNCATE);
    return SendCommand(PmonCmd::ReloadConfig, &pl, sizeof pl, resp);
}

} // namespace

PMON_API int32_t PMON_Client_Attach(void)
{
    return PMON_Client_AttachWait(0);
}

PMON_API int32_t PMON_Client_AttachWait(int32_t timeoutMs)
{
    if (timeoutMs < 0)
        timeoutMs = 60000;
    const auto deadline = timeoutMs <= 0
        ? std::chrono::steady_clock::now()
        : std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        if (SharedSnapshot::Instance().OpenReadOnly()) {
            const MonitorSnapshotBlock* b = SharedSnapshot::Instance().block();
            if (b && b->hdr.magic == kPmonMagic)
                return 0;
            SharedSnapshot::Instance().Close();
        }
        if (timeoutMs <= 0)
            return 1;
        if (std::chrono::steady_clock::now() >= deadline)
            return 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

PMON_API void PMON_Client_Detach(void)
{
    SharedSnapshot::Instance().Close();
}

PMON_API int32_t PMON_Client_ReadSnapshot(PmonSnapshotView* out)
{
    if (!out)
        return -1;
    const auto* b = SharedSnapshot::Instance().block();
    if (!b || b->hdr.magic != kPmonMagic)
        return 2;
    const uint32_t s1 = b->hdr.sequence;
    FillView(*b, *out);
    const uint32_t s2 = b->hdr.sequence;
    if (s1 != s2)
        return 3;
    return 0;
}

PMON_API int32_t PMON_Client_Ping(char* msgBuf, int32_t msgCap)
{
    PmonResponse resp{};
    const int32_t rc = SendCommand(PmonCmd::Ping, nullptr, 0, resp);
    if (rc < 0)
        return rc;
    if (msgBuf && msgCap > 0)
        strncpy_s(msgBuf, static_cast<size_t>(msgCap), resp.message, _TRUNCATE);
    return resp.rc;
}

PMON_API int32_t PMON_Client_Stop(int32_t emergency)
{
    return PMON_Client_StopEx(emergency, -1);
}

PMON_API int32_t PMON_Client_StopEx(int32_t emergency, int32_t axis)
{
    PmonStopPayload pl{};
    pl.emergency = emergency;
    pl.axis = axis;
    PmonResponse resp{};
    return SendCommand(PmonCmd::Stop, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_ReleaseDispatch(void)
{
    PmonStopPayload pl{};
    pl.axis = -1;
    pl.releaseOnly = 1;
    PmonResponse resp{};
    return SendCommand(PmonCmd::Stop, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_Jog(int32_t axis, int32_t direction, float speed)
{
    PmonJogPayload pl{};
    pl.axis = axis;
    pl.direction = direction;
    pl.speed = speed;
    PmonResponse resp{};
    return SendCommand(PmonCmd::Jog, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_Datum(int32_t axis, int32_t mode)
{
    PmonDatumPayload pl{};
    pl.axis = axis;
    pl.mode = mode;
    PmonResponse resp{};
    return SendCommand(PmonCmd::Datum, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_MoveRel(int32_t axis, float delta, float speed)
{
    PmonMoveRelPayload pl{};
    pl.axis = axis;
    pl.delta = delta;
    pl.speed = speed;
    PmonResponse resp{};
    return SendCommand(PmonCmd::MoveRel, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_SetAxisParams(int32_t axis, float speed, float accel, float decel, float units)
{
    PmonSetAxisParamsPayload pl{};
    pl.axis = axis;
    pl.speed = speed;
    pl.accel = accel;
    pl.decel = decel;
    pl.units = units;
    PmonResponse resp{};
    return SendCommand(PmonCmd::SetAxisParams, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_SetTable(int32_t index, float value)
{
    PmonSetTablePayload pl{};
    pl.index = index;
    pl.value = value;
    PmonResponse resp{};
    return SendCommand(PmonCmd::SetTable, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_SetVr(int32_t index, float value)
{
    PmonSetVrPayload pl{};
    pl.index = index;
    pl.value = value;
    PmonResponse resp{};
    return SendCommand(PmonCmd::SetVr, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_ReadLimits(int32_t axis, char* msgBuf, int32_t msgCap)
{
    PmonReadLimitsPayload pl{};
    pl.axis = axis;
    PmonResponse resp{};
    const int32_t pipeRc = SendCommand(PmonCmd::ReadLimits, &pl, sizeof pl, resp);
    if (msgBuf && msgCap > 0)
        strncpy_s(msgBuf, static_cast<size_t>(msgCap), resp.message, _TRUNCATE);
    if (pipeRc < 0)
        return pipeRc;
    return resp.rc;
}

PMON_API int32_t PMON_Client_SetLimits(int32_t axis, int32_t fwdIn, int32_t revIn, int32_t datumIn,
    float fsLimit, float rsLimit)
{
    PmonSetLimitsPayload pl{};
    pl.axis = axis;
    pl.fwdIn = fwdIn;
    pl.revIn = revIn;
    pl.datumIn = datumIn;
    pl.fsLimit = fsLimit;
    pl.rsLimit = rsLimit;
    PmonResponse resp{};
    return SendCommand(PmonCmd::SetLimits, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_MoveAbs(int32_t axisCount, const float* positions, float speed)
{
    if (!positions || axisCount <= 0 || axisCount > static_cast<int32_t>(kPmonMaxAxes))
        return -1;
    PmonMoveAbsPayload pl{};
    pl.axisCount = axisCount;
    pl.speed = speed;
    memcpy(pl.positions, positions, static_cast<size_t>(axisCount) * sizeof(float));
    PmonResponse resp{};
    return SendCommand(PmonCmd::MoveAbs, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_Reconnect(void)
{
    PmonResponse resp{};
    return SendCommand(PmonCmd::Reconnect, nullptr, 0, resp);
}

PMON_API int32_t PMON_Client_SetOp(int32_t bit, int32_t value)
{
    PmonSetOpPayload pl{};
    pl.bit = bit;
    pl.value = value;
    PmonResponse resp{};
    return SendCommand(PmonCmd::SetOp, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_AckEvent(int32_t eventIndex)
{
    PmonAckEventPayload pl{};
    pl.eventIndex = eventIndex;
    pl.clearLatch = 1;
    PmonResponse resp{};
    return SendCommand(PmonCmd::AckEvent, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_ReloadConfig(void)
{
    PmonResponse resp{};
    return ReloadConfigWithPath(nullptr, resp);
}

PMON_API int32_t PMON_Client_ReloadConfigPath(const char* configPathUtf8)
{
    PmonResponse resp{};
    return ReloadConfigWithPath(configPathUtf8, resp);
}

PMON_API int32_t PMON_Client_ReloadConfigMsg(char* msgBuf, int32_t msgCap)
{
    return PMON_Client_ReloadConfigPathMsg(nullptr, msgBuf, msgCap);
}

PMON_API int32_t PMON_Client_ReloadConfigPathMsg(const char* configPathUtf8, char* msgBuf, int32_t msgCap)
{
    PmonResponse resp{};
    const int32_t pipeRc = ReloadConfigWithPath(configPathUtf8, resp);
    if (msgBuf && msgCap > 0)
        strncpy_s(msgBuf, static_cast<size_t>(msgCap), resp.message, _TRUNCATE);
    if (pipeRc < 0)
        return pipeRc;
    return resp.rc;
}

PMON_API int32_t PMON_Client_SetSampleCatalogEnabled(int32_t catalogIndex, int32_t enabled)
{
    PmonSetSampleCatalogEnabledPayload pl{};
    pl.catalogIndex = static_cast<uint16_t>(catalogIndex);
    pl.enabled = enabled ? 1 : 0;
    PmonResponse resp{};
    return SendCommand(PmonCmd::SetSampleCatalogEnabled, &pl, sizeof pl, resp);
}

PMON_API int32_t PMON_Client_PollSample(int32_t catalogIndex)
{
    if (catalogIndex < 0 || catalogIndex > 0xFFFF)
        return -1;
    PmonPollSamplePayload pl{};
    pl.catalogIndex = static_cast<uint16_t>(catalogIndex);
    PmonResponse resp{};
    const int32_t pipeRc = SendCommand(PmonCmd::PollSample, &pl, sizeof pl, resp);
    if (pipeRc < 0)
        return pipeRc;
    return resp.rc;
}

PMON_API int32_t PMON_Client_PollSampleByName(const char* nameUtf8)
{
    if (!nameUtf8 || !nameUtf8[0])
        return -1;
    PmonPollSamplePayload pl{};
    pl.catalogIndex = kPmonSparseCatalogNone;
    strncpy_s(pl.name, nameUtf8, _TRUNCATE);
    PmonResponse resp{};
    const int32_t pipeRc = SendCommand(PmonCmd::PollSample, &pl, sizeof pl, resp);
    if (pipeRc < 0)
        return pipeRc;
    return resp.rc;
}

PMON_API int32_t PMON_Client_PollAllManual(void)
{
    PmonResponse resp{};
    const int32_t pipeRc = SendCommand(PmonCmd::PollAllManual, nullptr, 0, resp);
    if (pipeRc < 0)
        return pipeRc;
    return resp.rc;
}

PMON_API uint32_t PMON_Client_GetLastConsumedQueueSeq(void)
{
    return g_lastConsumedQueueSeq;
}

PMON_API int32_t PMON_Client_WaitEvent(const char* eventNameUtf8, const char* modeUtf8, int32_t timeoutMs,
    uint64_t* outFireUs)
{
    if (!eventNameUtf8 || !eventNameUtf8[0])
        return -1;
    if (!SharedSnapshot::Instance().block())
        return 1;
    const std::string mode = LowerMode(modeUtf8);
    const bool latchMode = mode == "latch" || mode == "hold";
    const auto deadline =
        timeoutMs <= 0 ? std::chrono::steady_clock::time_point::max()
                       : std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    uint32_t localAfter = g_lastConsumedQueueSeq;
    while (true) {
        const auto* b = SharedSnapshot::Instance().block();
        if (!b || b->hdr.magic != kPmonMagic)
            return 2;
        const uint32_t s1 = b->hdr.sequence;
        const int idx = FindEventIndexByName(*b, eventNameUtf8);
        if (idx < 0) {
            if (b->hdr.eventCount == 0)
                return 20;
            return 21;
        }
        if (latchMode) {
            if (b->events[idx].latched != 0) {
                if (outFireUs)
                    *outFireUs = b->events[idx].lastFireUs;
                return 0;
            }
        } else {
            uint64_t ts = 0;
            uint32_t matched = 0;
            if (FindPulseInQueue(*b, idx, localAfter, ts, matched)) {
                g_lastConsumedQueueSeq = matched;
                if (outFireUs)
                    *outFireUs = ts;
                return 0;
            }
        }
        if (timeoutMs > 0 && std::chrono::steady_clock::now() > deadline)
            return 10;
        const uint32_t s2 = b->hdr.sequence;
        if (s1 != s2) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

PMON_API const char* PMON_Client_Version(void)
{
    return "PlatformMonitorClient 0.5.0 (exclusive lease)";
}

PMON_API int32_t PMON_Client_AcquireExclusive(const char* labelUtf8, uint64_t* outLeaseToken)
{
    PmonAcquireExclusivePayload pl{};
    FillClientIdentity(pl, labelUtf8);
    PmonResponse resp{};
    const int32_t pipeRc = SendCommand(PmonCmd::AcquireExclusive, &pl, sizeof pl, resp);
    if (pipeRc < 0)
        return pipeRc;
    if (resp.rc == 0 && resp.leaseToken != 0)
        StoreLeaseToken(resp.leaseToken);
    if (outLeaseToken)
        *outLeaseToken = resp.leaseToken;
    return resp.rc;
}

PMON_API int32_t PMON_Client_ReleaseExclusive(void)
{
    PmonReleaseExclusivePayload pl{};
    pl.leaseToken = CurrentLeaseToken();
    PmonResponse resp{};
    const int32_t pipeRc = SendCommand(PmonCmd::ReleaseExclusive, &pl, sizeof pl, resp);
    if (pipeRc < 0)
        return pipeRc;
    if (resp.rc == 0)
        StoreLeaseToken(0);
    return resp.rc;
}

PMON_API int32_t PMON_Client_ForceReleaseExclusive(void)
{
    PmonResponse resp{};
    const int32_t pipeRc = SendCommand(PmonCmd::ForceReleaseExclusive, nullptr, 0, resp);
    if (pipeRc < 0)
        return pipeRc;
    if (resp.rc == 0)
        StoreLeaseToken(0);
    return resp.rc;
}

PMON_API uint64_t PMON_Client_GetLeaseToken(void)
{
    return CurrentLeaseToken();
}

PMON_API void PMON_Client_SetLeaseToken(uint64_t token)
{
    StoreLeaseToken(token);
}

PMON_API int32_t PMON_Client_DispatchPath(int32_t axisCount, double speed, int32_t speedAxisCount,
    const double* pointsRowMajor, int32_t pointCount, const char* interpModeUtf8, int32_t rotaryUnwrapAxis,
    int32_t useTcpPathLength, const double* tcpOffset3, int32_t tcpRotAxis, int32_t tcpRotAboutChar,
    int32_t logCommands, int32_t rotSeparateSp, float pvtTickMs)
{
    return DispatchPathCommon(PmonDispatchKind::PathSync, 0, axisCount, speed, speedAxisCount, pointsRowMajor,
        pointCount, interpModeUtf8, 0, 1, rotaryUnwrapAxis, useTcpPathLength, tcpOffset3, tcpRotAxis,
        tcpRotAboutChar, logCommands, rotSeparateSp, pvtTickMs);
}

PMON_API int32_t PMON_Client_DispatchPathBuffer(int32_t bufferId, int32_t axisCount, double speed,
    int32_t speedAxisCount, const double* pointsRowMajor, int32_t pointCount, const char* interpModeUtf8,
    int32_t append, int32_t waitComplete, int32_t rotaryUnwrapAxis, int32_t useTcpPathLength,
    const double* tcpOffset3, int32_t tcpRotAxis, int32_t tcpRotAboutChar, int32_t logCommands,
    int32_t rotSeparateSp, float pvtTickMs)
{
    return DispatchPathCommon(PmonDispatchKind::PathBuffer, bufferId, axisCount, speed, speedAxisCount,
        pointsRowMajor, pointCount, interpModeUtf8, append, waitComplete, rotaryUnwrapAxis, useTcpPathLength,
        tcpOffset3, tcpRotAxis, tcpRotAboutChar, logCommands, rotSeparateSp, pvtTickMs);
}