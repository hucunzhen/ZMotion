#pragma once

#include "MonitorDispatchPath.h"
#include "MonitorExclusive.h"
#include "MonitorProtocol.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

enum class MonitorSampleKind : uint8_t {
    Unknown = 0,
    Table = 1,
    Vr = 2,
    AxisMpos = 3,
    AxisDpos = 4,
    AxisMspeed = 5,
    AxisStatus = 6,
    DigitalIn = 7,
    DigitalOut = 8,
    RemainBuffer = 9,
    Param = 10,
    LimitFwdIn = 11,
    LimitRevIn = 12,
    LimitDatumIn = 13,
    FsLimit = 14,
    RsLimit = 15,
    LimitFwdHard = 16,
    LimitRevHard = 17,
    FsExceeded = 18,
    RsExceeded = 19,
};

enum class MonitorEventTrigger : uint8_t {
    Rising = 0,
    Falling = 1,
    Level = 2,
    Below = 3,
    Above = 4,
};

enum class MonitorEventDelivery : uint8_t {
    Pulse = 0,
    Latch = 1,
};

struct MonitorSampleDef {
    std::string name;
    MonitorSampleKind kind = MonitorSampleKind::Unknown;
    int index = 0;
    std::string paramName;
    bool enabled = true;
    int catalogIndex = -1;
    bool fromLimits = false;
    /** 0=快通道（每 pollMs）；>0 为最小采样间隔（毫秒）。 */
    int pollPeriodMs = 0;
    bool hotSnapshot = false;
    bool hotConfigured = false;
    /** 限位等：ASCII 轮询键 axis:field，如 0:fwdin */
    std::string pollKey;
};

struct MonitorSampleRuntime {
    float value = 0.f;
    int32_t ok = 0;
    uint64_t lastPollUs = 0;
    uint64_t lastUpdateUs = 0;
};

struct MonitorEventDef {
    std::string name;
    bool estopSource = false;
    MonitorSampleKind sourceKind = MonitorSampleKind::Unknown;
    int index = 0;
    std::string paramName;
    std::string sampleName;
    int sampleIndex = -1;
    float threshold = 0.f;
    MonitorEventTrigger trigger = MonitorEventTrigger::Rising;
    MonitorEventDelivery delivery = MonitorEventDelivery::Pulse;
    int debounceMs = 0;
};

struct MonitorEventRuntime {
    bool debouncedLevel = false;
    bool prevDebouncedLevel = false;
    std::chrono::steady_clock::time_point lastFlip{};
};

class MonitorService {
public:
    int Run(const std::wstring& configPath);
    void RequestStop();

private:
    bool LoadSettings(std::string& err);
    void LoadAxisKinematicsFromConfig();
    bool ConnectBoard(std::string& err);
    void DisconnectBoard();
    void MarkBoardDisconnected(const std::string& reason);
    void TryAutoReconnect();
    void LoadAutoReconnectSettings();
    void PollOnce();
    void SetStatusMessage(const std::string& msg, int cmdRc = 0);
    void PublishSnapshot(uint32_t axisCount, bool estop, uint32_t diBits);
    void PollConfiguredSamples();
    bool PollOneSampleValue(const MonitorSampleDef& def, MonitorSnapshotBlock* block, float& fv, int32_t& ok,
        std::string& err);
    void PublishSparseSamples(uint64_t nowUs);
    bool SampleDueForPoll(const MonitorSampleDef& def, size_t activeIndex, uint64_t nowUs,
        bool forceOnce = false) const;
    bool IsPollOnceSample(const MonitorSampleDef& def) const;
    int EffectivePollPeriodMs(const MonitorSampleDef& def) const;
    bool PollActiveSample(int catalogIndex, const char* nameUtf8, std::string& err);
    bool PollAllManualSamples(std::string& err);
    bool ShouldHotSample(const MonitorSampleDef& def) const;
    bool LoadSampleDefinitions(std::string& err);
    bool LoadSampleCatalog(std::string& err);
    bool RebuildActiveSamples(std::string& err);
    bool AppendLimitSamplesFromConfig(std::string& err);
    bool LoadEventDefinitions(std::string& err);
    bool RemapEventSampleIndices(std::string& err);
    bool ReloadFromConfigFile(std::string& err);
    std::string SampleEnabledStatePathUtf8() const;
    bool LoadSampleEnabledOverlay(std::string& err);
    bool SaveSampleEnabledOverlay(std::string& err);
    void EvaluateEvents(bool estop, uint32_t diBits);
    void PushEventQueue(uint16_t eventIndex, uint64_t timestampUs);
    bool ResolveEventCondition(const MonitorEventDef& def, bool estop, uint32_t diBits,
        const MonitorSnapshotBlock& block, bool& outBool, float& outValue) const;

    void PollThread();
    void PipeThread();
    void ServePipeClient(void* pipe);

    bool HandleRequest(const uint8_t* payload, uint32_t payloadBytes, uint32_t cmd, uint64_t leaseToken,
        PmonResponse& resp);

    std::atomic<bool> stop_{false};
    void* zHandle_ = nullptr;
    int axisCount_ = 4;
    int pollMs_ = 2;
    int defaultMediumPollMs_ = 100;
    int defaultSlowPollMs_ = 500;
    int estopInBit_ = 0;
    bool useMpos_ = true;
    float connectSpeed_ = 100.f;
    float units_ = 1000.f;
    /** motion.axisAccelJson / axisDecelJson，0 表示用 speed 推导默认。 */
    float axisAccel_[32]{};
    float axisDecel_[32]{};
    std::string endpoint_ = "127.0.0.1";
    std::string linkKind_ = "simulator";
    int timeoutMs_ = 3000;
    int masterAxis_ = 0;
    bool autoReconnectEnabled_ = true;
    int autoReconnectIntervalMs_ = 5000;
    int autoReconnectFailureThreshold_ = 3;
    int consecutivePollFailures_ = 0;
    std::chrono::steady_clock::time_point lastReconnectAttempt_{};
    std::vector<MonitorSampleDef> sampleCatalog_;
    /** 热区槽（≤24），事件 sampleIndex 指向此列表。 */
    std::vector<MonitorSampleDef> samples_;
    /** 全部启用点位 + 限位（≤128）。 */
    std::vector<MonitorSampleDef> allActive_;
    std::vector<MonitorSampleRuntime> activeRuntime_;
    bool limitsEnabled_ = true;
    std::string configPathUtf8_;
    std::vector<MonitorEventDef> events_;
    std::vector<MonitorEventRuntime> eventRuntime_;
    uint32_t eventQueueWrite_ = 0;

    std::thread pollThread_;
    std::thread pipeThread_;
    std::mutex snapshotMu_;
    /** 运动类命令串行；Ping/读快照类不占这把锁，避免长轨迹堵死监视器。 */
    std::mutex motionMu_;
    std::unordered_map<int, MonitorPathBufferSlot> pathBufferSlots_;
    MonitorExclusive exclusive_;
};