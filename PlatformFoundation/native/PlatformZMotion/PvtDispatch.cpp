#include "PvtDispatch.h"
#include "PvtDispatchLog.h"
#include "../PlatformLog/PlatformLog.h"

#ifdef MOTIONOPERATOR_EXPORTS
#include "../../../MotionFlow/native/MotionOperatorNative/ZMotionBridge.h"
#else
#include "ZMotionBridge.h"
#endif

#include <algorithm>
#include <cmath>
#include <sstream>

namespace {

bool FiniteF(float v) { return std::isfinite(static_cast<double>(v)); }

bool ValidatePvtChunk(size_t chunk, int axisCount, const uint32_t* ticks, const float* pos, const float* spd,
    std::string& detail)
{
    if (!ticks || !pos || !spd || chunk == 0 || axisCount <= 0) {
        detail = "empty PVT chunk";
        return false;
    }
    for (size_t i = 0; i < chunk; ++i) {
        if (ticks[i] < 1 || ticks[i] > 86400000u) {
            detail = "bad ticks[" + std::to_string(i) + "]=" + std::to_string(ticks[i]);
            return false;
        }
        for (int a = 0; a < axisCount; ++a) {
            const size_t idx = i * static_cast<size_t>(axisCount) + static_cast<size_t>(a);
            if (!FiniteF(pos[idx])) {
                detail = "non-finite absPos seg=" + std::to_string(i) + " ax=" + std::to_string(a);
                return false;
            }
            if (!FiniteF(spd[idx])) {
                detail = "non-finite axisSpd seg=" + std::to_string(i) + " ax=" + std::to_string(a);
                return false;
            }
        }
    }
    return true;
}

void AppendPvtChunkDiag(std::string& err, size_t chunk, int axisCount, const uint32_t* ticks, const float* pos,
    const float* spd)
{
    if (chunk == 0 || !ticks)
        return;
    std::ostringstream os;
    os << " | firstSeg ticks=" << ticks[0];
    if (axisCount > 0 && pos && spd)
        os << " pos0=" << pos[0] << " spd0=" << spd[0];
    err += os.str();
}

PvtDispatchLogConfig LogCfg(const PvtDispatchConfig& cfg)
{
    PvtDispatchLogConfig log;
    log.logCommands = cfg.logCommands;
    log.category = cfg.logCategory ? cfg.logCategory : "DispatchPath";
    return log;
}

struct PvtMergeGuard {
    ZMotionBridge& z;
    ZmcHandle handle = nullptr;
    int axisCount = 0;
    bool active = false;
    ~PvtMergeGuard()
    {
        if (!active || !handle || axisCount <= 0)
            return;
        std::string e;
        z.RestoreMergeForBufferedSp(handle, axisCount, e);
    }
};

int EffectivePvtBatchSize(int requested, int axisCount)
{
    int cap = std::max(1, std::min(requested, 512));
    if (axisCount <= 1)
        return std::min(cap, 25);
    // rc=30006 单次发送数据超限：手册 Pvt 例程为 25 段×单轴，多轴需缩小每批段数。
    const int maxSeg = std::max(1, 25 / axisCount);
    return std::min(cap, maxSeg);
}

} // namespace

int DispatchPvtAbsSegments(ZMotionBridge& z, ZmcHandle handle, int axisCount,
    const std::vector<PvtAbsSegment>& segments, const PvtDispatchConfig& cfg, PvtCancelFn cancel,
    std::string& err)
{
    err.clear();
    if (!z.HasMultiMovePvtAbs()) {
        err = "ZAux_Direct_MultiMovePvtAbs missing; update zauxdll";
        return 19;
    }
    if (axisCount <= 0 || segments.empty())
        return 3;

    int axes[32]{};
    for (int a = 0; a < axisCount; ++a)
        axes[a] = a;

    const int batchCap = EffectivePvtBatchSize(cfg.batchSize, axisCount);
    const PvtDispatchLogConfig log = LogCfg(cfg);
    const size_t batchTotal =
        (segments.size() + static_cast<size_t>(batchCap) - 1) / static_cast<size_t>(batchCap);
    size_t loggedSegs = 0;
    size_t batchIdx = 0;

    PvtMergeGuard mergeGuard{z, handle, axisCount};
    if (!z.PrepareAxesForPvtAbs(handle, axisCount, err))
        return 15;
    mergeGuard.active = true;
    if (log.logCommands > 0) {
        PlatformLog::AppInfo(log.category,
            ("PVT batchCap=" + std::to_string(batchCap) + " segments=" + std::to_string(segments.size()) +
                " axes=" + std::to_string(axisCount) + " (avoid rc=30006)")
                .c_str());
        PlatformLog::AppInfo(log.category, "ZAux_Direct_Base + SetMerge(all,1) before MultiMovePvtAbs");
    }

    bool motionTriggered = false;

    for (size_t off = 0; off < segments.size();) {
        if (cancel && cancel())
            return 901;
        if (off > 0) {
            if (!z.WaitBufferSpace(handle, 0, cfg.waitTimeoutMs, err, 1))
                return 15;
        }
        const size_t chunk = std::min(static_cast<size_t>(batchCap), segments.size() - off);
        std::vector<uint32_t> ticks(chunk);
        std::vector<float> pos(chunk * static_cast<size_t>(axisCount));
        std::vector<float> spd(chunk * static_cast<size_t>(axisCount));
        for (size_t i = 0; i < chunk; ++i) {
            const PvtAbsSegment& s = segments[off + i];
            ticks[i] = s.ticks;
            const size_t segIndex1 = off + i + 1;
            if (log.logCommands > 0) {
                PvtLogSegment(log, segIndex1, segments.size(), axisCount, s, cfg.plan.tickMs);
                ++loggedSegs;
            }
            for (int a = 0; a < axisCount; ++a) {
                const size_t idx = i * static_cast<size_t>(axisCount) + static_cast<size_t>(a);
                pos[idx] =
                    a < static_cast<int>(s.absPos.size()) ? s.absPos[static_cast<size_t>(a)] : 0.f;
                spd[idx] = a < static_cast<int>(s.axisSpeed.size()) ? s.axisSpeed[static_cast<size_t>(a)] : 0.f;
            }
        }
        std::string vErr;
        if (!ValidatePvtChunk(chunk, axisCount, ticks.data(), pos.data(), spd.data(), vErr)) {
            err = vErr;
            AppendPvtChunkDiag(err, chunk, axisCount, ticks.data(), pos.data(), spd.data());
            return 15;
        }
        ++batchIdx;
        PvtLogMultiMoveBatch(log, batchIdx, batchTotal, off, chunk, axisCount, static_cast<int>(chunk));
        if (!z.MultiMovePvtAbs(handle, static_cast<int>(chunk), axisCount, axes, ticks.data(),
                pos.data(), spd.data(), err)) {
            AppendPvtChunkDiag(err, chunk, axisCount, ticks.data(), pos.data(), spd.data());
            return 15;
        }
        off += chunk;
        if (cfg.triggerBeforeQueue && z.HasTrigger() && !motionTriggered) {
            PvtLogTrigger(log);
            if (!z.Trigger(handle, err))
                return 15;
            motionTriggered = true;
        }
    }

    PvtLogTruncation(log, segments.size(), loggedSegs);

    if (cfg.waitComplete) {
        if (cancel && cancel())
            return 901;
        PvtLogWaitComplete(log, cfg.waitTimeoutMs, true);
        if (!z.WaitAxesIdle(handle, axisCount, cfg.waitTimeoutMs, err, 0))
            return cancel && cancel() ? 901 : 16;
        PvtLogWaitComplete(log, cfg.waitTimeoutMs, false);
    }
    return 0;
}

int DispatchPvtAbsPath(ZMotionBridge& z, ZmcHandle handle, int axisCount,
    const std::vector<double>& startPos, const std::vector<std::vector<double>>& points,
    const PvtDispatchConfig& cfg, PvtCancelFn cancel, std::string& err)
{
    std::vector<PvtAbsSegment> segments;
    PvtPlanStats planStats;
    if (!BuildPvtAbsSegments(startPos, points, cfg.plan, segments, err, &planStats))
        return 4;
    const PvtDispatchLogConfig log = LogCfg(cfg);
    const int batchCap = EffectivePvtBatchSize(cfg.batchSize, axisCount);
    PvtLogDispatchPlan(log, axisCount, cfg.plan.cmdSpeed, cfg.plan.tickMs, batchCap, segments.size(),
        cfg.plan.tcp.useTcpPathLength, cfg.plan.speedAxisCount, &planStats);
    return DispatchPvtAbsSegments(z, handle, axisCount, segments, cfg, cancel, err);
}