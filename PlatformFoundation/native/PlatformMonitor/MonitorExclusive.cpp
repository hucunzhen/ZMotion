#include "MonitorExclusive.h"

#include "../PlatformLog/PlatformLog.h"

#include <chrono>
#include <cstring>
#include <random>
#include <sstream>

namespace {

uint64_t NowUs()
{
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

std::string HolderSummary(uint32_t pid, const std::string& label, const std::string& proc)
{
    std::ostringstream os;
    os << "pid=" << pid;
    if (!label.empty())
        os << " \"" << label << "\"";
    if (!proc.empty())
        os << " (" << proc << ")";
    return os.str();
}

} // namespace

bool MonitorExclusive::IsMotionGated(PmonCmd op)
{
    switch (op) {
    case PmonCmd::Stop:
    case PmonCmd::MoveAbs:
    case PmonCmd::Reconnect:
    case PmonCmd::SetOp:
    case PmonCmd::Jog:
    case PmonCmd::Datum:
    case PmonCmd::MoveRel:
    case PmonCmd::SetAxisParams:
    case PmonCmd::SetTable:
    case PmonCmd::SetVr:
    case PmonCmd::SetLimits:
    case PmonCmd::DispatchPath:
        return true;
    default:
        return false;
    }
}

uint64_t MonitorExclusive::NewToken()
{
    std::random_device rd;
    uint64_t t = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    if (t == 0)
        t = 0xA5A5A5A5A5A5A5A5ull;
    return t;
}

void MonitorExclusive::SyncToSnapshot(MonitorSnapshotHeader& hdr) const
{
    std::lock_guard<std::mutex> lock(mu_);
    hdr.exclusiveActive = active_ ? 1u : 0u;
    hdr.exclusiveHolderPid = pid_;
    hdr.exclusiveAcquiredUs = acquiredUs_;
    if (active_) {
        strncpy_s(hdr.exclusiveHolderLabel, label_.c_str(), _TRUNCATE);
        strncpy_s(hdr.exclusiveHolderProcess, process_.c_str(), _TRUNCATE);
    } else {
        hdr.exclusiveHolderLabel[0] = '\0';
        hdr.exclusiveHolderProcess[0] = '\0';
        hdr.exclusiveHolderPid = 0;
        hdr.exclusiveAcquiredUs = 0;
    }
}

void MonitorExclusive::ClearLocked()
{
    active_ = false;
    token_ = 0;
    pid_ = 0;
    label_.clear();
    process_.clear();
    acquiredUs_ = 0;
}

bool MonitorExclusive::TryAcquire(const PmonAcquireExclusivePayload& pl, PmonResponse& resp)
{
    std::lock_guard<std::mutex> lock(mu_);
    if (active_) {
        if (pl.pid != 0 && pl.pid == pid_) {
            resp.rc = 0;
            resp.leaseToken = token_;
            strncpy_s(resp.message,
                ("exclusive already held by this pid; token reused " + HolderSummary(pid_, label_, process_))
                    .c_str(),
                _TRUNCATE);
            return true;
        }
        resp.rc = 31;
        resp.leaseToken = 0;
        strncpy_s(resp.message,
            ("exclusive held by " + HolderSummary(pid_, label_, process_)).c_str(), _TRUNCATE);
        return true;
    }
    token_ = NewToken();
    active_ = true;
    pid_ = pl.pid;
    label_ = pl.label[0] ? pl.label : "client";
    process_ = pl.processName;
    acquiredUs_ = NowUs();
    resp.rc = 0;
    resp.leaseToken = token_;
    strncpy_s(resp.message, ("exclusive acquired " + HolderSummary(pid_, label_, process_)).c_str(), _TRUNCATE);
    PlatformLog::Audit("Monitor", "AcquireExclusive", label_.c_str(), "ok");
    return true;
}

bool MonitorExclusive::TryRelease(uint64_t token, PmonResponse& resp)
{
    std::lock_guard<std::mutex> lock(mu_);
    if (!active_) {
        resp.rc = 0;
        strncpy_s(resp.message, "exclusive not active", _TRUNCATE);
        return true;
    }
    if (token != token_) {
        resp.rc = 30;
        strncpy_s(resp.message,
            ("release token mismatch; holder " + HolderSummary(pid_, label_, process_)).c_str(), _TRUNCATE);
        return true;
    }
    const std::string who = HolderSummary(pid_, label_, process_);
    ClearLocked();
    resp.rc = 0;
    resp.leaseToken = 0;
    strncpy_s(resp.message, ("exclusive released " + who).c_str(), _TRUNCATE);
    PlatformLog::Audit("Monitor", "ReleaseExclusive", who.c_str(), "ok");
    return true;
}

bool MonitorExclusive::ForceRelease(PmonResponse& resp)
{
    std::lock_guard<std::mutex> lock(mu_);
    if (!active_) {
        resp.rc = 0;
        strncpy_s(resp.message, "exclusive not active", _TRUNCATE);
        return true;
    }
    const std::string who = HolderSummary(pid_, label_, process_);
    ClearLocked();
    resp.rc = 0;
    resp.leaseToken = 0;
    strncpy_s(resp.message, ("exclusive force-released " + who).c_str(), _TRUNCATE);
    PlatformLog::Audit("Monitor", "ForceReleaseExclusive", who.c_str(), "ok");
    return true;
}

bool MonitorExclusive::HandleCommand(PmonCmd op, const uint8_t* payload, uint32_t payloadBytes,
    PmonResponse& resp)
{
    memset(&resp, 0, sizeof resp);
    if (op == PmonCmd::AcquireExclusive) {
        PmonAcquireExclusivePayload pl{};
        if (payloadBytes >= sizeof(uint32_t))
            memcpy(&pl, payload, std::min(payloadBytes, static_cast<uint32_t>(sizeof pl)));
        return TryAcquire(pl, resp);
    }
    if (op == PmonCmd::ReleaseExclusive) {
        uint64_t token = 0;
        if (payloadBytes >= sizeof(PmonReleaseExclusivePayload)) {
            PmonReleaseExclusivePayload pl{};
            memcpy(&pl, payload, sizeof pl);
            token = pl.leaseToken;
        }
        return TryRelease(token, resp);
    }
    if (op == PmonCmd::ForceReleaseExclusive)
        return ForceRelease(resp);
    return false;
}

bool MonitorExclusive::AllowMotion(uint64_t requestToken, PmonResponse& resp) const
{
    std::lock_guard<std::mutex> lock(mu_);
    if (!active_)
        return true;
    if (requestToken == token_)
        return true;
    resp.rc = 30;
    resp.leaseToken = 0;
    if (requestToken == 0) {
        strncpy_s(resp.message,
            ("motion requires exclusive lease; holder " + HolderSummary(pid_, label_, process_)).c_str(),
            _TRUNCATE);
    } else {
        strncpy_s(resp.message,
            ("exclusive token mismatch; holder " + HolderSummary(pid_, label_, process_)).c_str(), _TRUNCATE);
    }
    return false;
}