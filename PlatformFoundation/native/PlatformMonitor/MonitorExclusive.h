#pragma once

#include "MonitorProtocol.h"

#include <cstdint>
#include <mutex>
#include <string>

/** 运动指令独占租约（单持有者；快照 v5 对外可见持有者信息）。 */
class MonitorExclusive {
public:
    void SyncToSnapshot(MonitorSnapshotHeader& hdr) const;
    bool HandleCommand(PmonCmd op, const uint8_t* payload, uint32_t payloadBytes, PmonResponse& resp);
    /** 有租约时校验 token；无租约返回 true。 */
    bool AllowMotion(uint64_t requestToken, PmonResponse& resp) const;
    static bool IsMotionGated(PmonCmd op);

private:
    uint64_t NewToken();
    void ClearLocked();
    bool TryAcquire(const PmonAcquireExclusivePayload& pl, PmonResponse& resp);
    bool TryRelease(uint64_t token, PmonResponse& resp);
    bool ForceRelease(PmonResponse& resp);

    mutable std::mutex mu_;
    bool active_ = false;
    uint64_t token_ = 0;
    uint32_t pid_ = 0;
    std::string label_;
    std::string process_;
    uint64_t acquiredUs_ = 0;
};