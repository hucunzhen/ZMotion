#pragma once

#include <cstdint>

#pragma pack(push, 1)

inline constexpr uint32_t kPmonMagic = 0x4E4F4D50u; // PMON
inline constexpr uint32_t kPmonSnapshotVersion = 5;
inline constexpr uint32_t kPmonExclusiveLabelBytes = 96;
inline constexpr uint32_t kPmonExclusiveProcessBytes = 64;
inline constexpr uint32_t kPmonMaxAxes = 32;
/** 热区固定槽（事件 / Flow 按槽下标引用）。 */
inline constexpr uint32_t kPmonMaxSamples = 24;
/** 稀疏区：全部启用点位（含慢通道），按 catalogId 查找。 */
inline constexpr uint32_t kPmonMaxSparseSamples = 128;
/** catalogId==0xFFFF 表示限位等非 catalog 条目，用 sparseName 区分。 */
inline constexpr uint16_t kPmonSparseCatalogNone = 0xFFFFu;
inline constexpr uint32_t kPmonMaxEvents = 16;
inline constexpr uint32_t kPmonEventQueueSize = 64;
inline constexpr uint32_t kPmonSampleNameBytes = 48;
inline constexpr wchar_t kPmonSnapshotMappingName[] = L"Local\\PlatformFoundation.Monitor.Snapshot.v1";
inline constexpr wchar_t kPmonPipeName[] = L"\\\\.\\pipe\\PlatformFoundation.Monitor";
/** Client 写入轨迹点列，Monitor 在 DispatchPath 命令时读取。单次下发独占。 */
inline constexpr wchar_t kPmonDispatchMappingName[] = L"Local\\PlatformFoundation.Monitor.DispatchPath.v1";
inline constexpr uint32_t kPmonDispatchMappingVersion = 1;
inline constexpr uint32_t kPmonMaxDispatchPoints = 65536;
inline constexpr uint32_t kPmonMaxDispatchAxes = kPmonMaxAxes;

struct MonitorAxisState {
    float mpos = 0.f;
    float dpos = 0.f;
    float mspeed = 0.f;
    uint8_t idle = 1;
    uint8_t reserved[3]{};
    int32_t alarm = 0;
};

struct MonitorSampleState {
    char name[kPmonSampleNameBytes]{};
    float value = 0.f;
    int32_t ok = 0;
    uint8_t kind = 0;
    uint8_t reserved[3]{};
};

struct MonitorSparseSampleEntry {
    uint16_t catalogId = kPmonSparseCatalogNone;
    uint16_t reserved = 0;
    float value = 0.f;
    int32_t ok = 0;
    uint8_t kind = 0;
    /** 1=本周期未刷新（分频慢通道）。 */
    uint8_t stale = 0;
    uint16_t reserved2 = 0;
    uint64_t lastUpdateUs = 0;
    char name[kPmonSampleNameBytes]{};
};

/** 当前状态 + latch（delivery=latch 时由 AckEvent 清除 latched）。 */
struct MonitorEventState {
    char name[kPmonSampleNameBytes]{};
    uint8_t level = 0;
    uint8_t latched = 0;
    uint8_t reserved[2]{};
    uint32_t fireCount = 0;
    uint64_t lastFireUs = 0;
};

struct MonitorEventQueueItem {
    uint32_t queueSeq = 0;
    uint16_t eventIndex = 0;
    uint16_t reserved = 0;
    uint64_t timestampUs = 0;
};

struct MonitorSnapshotHeader {
    uint32_t magic = kPmonMagic;
    uint32_t version = kPmonSnapshotVersion;
    uint32_t sequence = 0;
    uint32_t axisCount = 0;
    uint32_t sampleCount = 0;
    uint64_t timestampUs = 0;
    uint32_t connected = 0;
    uint32_t estopActive = 0;
    uint32_t digitalInBits = 0;
    int32_t lastCmdRc = 0;
    char lastMessage[160]{};
    uint32_t eventCount = 0;
    uint32_t eventQueueSeq = 0;
    /** v4：稀疏区有效条数（≤ kPmonMaxSparseSamples）。 */
    uint32_t sparseSampleCount = 0;
    /** v4：monitor.samples 目录条数（配置 catalog 大小）。 */
    uint32_t catalogCount = 0;
    /** v5：运动独占租约（无租约时任意客户端可发运动令；有租约时须匹配管道头 leaseToken）。 */
    uint32_t exclusiveActive = 0;
    uint32_t exclusiveHolderPid = 0;
    uint64_t exclusiveAcquiredUs = 0;
    char exclusiveHolderLabel[kPmonExclusiveLabelBytes]{};
    char exclusiveHolderProcess[kPmonExclusiveProcessBytes]{};
};

struct MonitorSnapshotBlock {
    MonitorSnapshotHeader hdr;
    MonitorAxisState axes[kPmonMaxAxes];
    MonitorSampleState samples[kPmonMaxSamples];
    MonitorSparseSampleEntry sparseSamples[kPmonMaxSparseSamples];
    MonitorEventState events[kPmonMaxEvents];
    MonitorEventQueueItem eventQueue[kPmonEventQueueSize];
};

enum class PmonCmd : uint32_t {
    Ping = 1,
    Stop = 2,
    MoveAbs = 3,
    Reconnect = 4,
    SetOp = 5,
    AckEvent = 6,
    ReloadConfig = 7,
    SetSampleCatalogEnabled = 8,
    /** 对 catalog 点强制读卡一次（pollPeriodMs=-1 / 手动档）。 */
    PollSample = 9,
    /** 一次读完所有手动档 catalog + 限位（单次递增 sequence，避免 Viewer 读快照撕裂）。 */
    PollAllManual = 10,
    Jog = 11,
    Datum = 12,
    MoveRel = 13,
    SetAxisParams = 14,
    SetTable = 15,
    SetVr = 16,
    ReadLimits = 17,
    SetLimits = 18,
    /** 从 kPmonDispatchMappingName 读取点列并执行轨迹（见 PmonDispatchMappingHeader）。 */
    DispatchPath = 19,
    AcquireExclusive = 20,
    ReleaseExclusive = 21,
    ForceReleaseExclusive = 22,
};

enum class PmonDispatchKind : uint32_t {
    PathSync = 0,
    PathBuffer = 1,
};

struct PmonDispatchMappingHeader {
    uint32_t magic = kPmonMagic;
    uint32_t version = kPmonDispatchMappingVersion;
    uint32_t ready = 0;
    PmonDispatchKind kind = PmonDispatchKind::PathSync;
    int32_t axisCount = 4;
    int32_t speedAxisCount = 0;
    double speed = 100.0;
    uint32_t pointCount = 0;
    int32_t bufferId = 0;
    uint32_t append = 0;
    uint32_t waitComplete = 1;
    uint32_t useTcpPathLength = 0;
    int32_t rotaryUnwrapAxis = -1;
    int32_t logCommands = 0;
    double tcpOffsetX = 0.;
    double tcpOffsetY = 0.;
    double tcpOffsetZ = 0.;
    int32_t tcpRotAxis = 3;
    char tcpRotAbout = 'Z';
    char interpMode[16]{"line"};
    /** 1：前 speedAxisCount 轴 FORCE_SPEED，其余轴单独 MoveAbs(Sp) 跟动（不占合成限速）。 */
    uint32_t rotSeparateSp = 0;
    /** interpMode=pvt 时 PT/PVT tick 毫秒（默认 1）。 */
    float pvtTickMs = 1.f;
    char reserved[7]{};
};

struct PmonDispatchPathExecutePayload {
    uint32_t mappingBytes = 0;
};

/** catalogIndex 为 monitor.samples.N 中的 N。 */
struct PmonSetSampleCatalogEnabledPayload {
    uint16_t catalogIndex = 0;
    uint8_t enabled = 0;
    uint8_t reserved = 0;
};

struct PmonPollSamplePayload {
    uint16_t catalogIndex = 0;
    uint16_t reserved = 0;
    /** catalogIndex==kPmonSparseCatalogNone 时按 name 匹配限位等非 catalog 点。 */
    char name[kPmonSampleNameBytes]{};
};

struct PmonRequestHeader {
    uint32_t magic = kPmonMagic;
    uint32_t cmd = 0;
    uint32_t payloadBytes = 0;
    /** 持有 AcquireExclusive 返回的 token；无租约或未持有时为 0。 */
    uint64_t leaseToken = 0;
};

struct PmonAcquireExclusivePayload {
    uint32_t pid = 0;
    char label[kPmonExclusiveLabelBytes]{};
    char processName[kPmonExclusiveProcessBytes]{};
};

struct PmonReleaseExclusivePayload {
    uint64_t leaseToken = 0;
};

struct PmonMoveAbsPayload {
    int32_t axisCount = 0;
    float speed = 100.f;
    float positions[kPmonMaxAxes]{};
};

struct PmonStopPayload {
    int32_t emergency = 0;
    /** >=0 停单轴；<0 停全部轴。 */
    int32_t axis = -1;
    /** 1：结束正在执行的轨迹等待，不清控制器缓冲。0：减速停轴。 */
    int32_t releaseOnly = 0;
};

struct PmonJogPayload {
    int32_t axis = 0;
    /** +1 正向 / -1 反向。 */
    int32_t direction = 1;
    float speed = 50.f;
};

struct PmonDatumPayload {
    int32_t axis = 0;
    int32_t mode = 0;
};

struct PmonMoveRelPayload {
    int32_t axis = 0;
    float delta = 0.f;
    float speed = 100.f;
};

struct PmonSetAxisParamsPayload {
    int32_t axis = 0;
    float speed = -1.f;
    float accel = -1.f;
    float decel = -1.f;
    float units = -1.f;
};

struct PmonSetTablePayload {
    int32_t index = 0;
    float value = 0.f;
};

struct PmonSetVrPayload {
    int32_t index = 0;
    float value = 0.f;
};

/** 与 PMON_LIMIT_OMIT_* 一致：不修改该字段。 */
struct PmonReadLimitsPayload {
    int32_t axis = 0;
};

struct PmonSetLimitsPayload {
    int32_t axis = 0;
    int32_t fwdIn = 0x7FFFFFFF;
    int32_t revIn = 0x7FFFFFFF;
    int32_t datumIn = 0x7FFFFFFF;
    float fsLimit = -1.0e30f;
    float rsLimit = -1.0e30f;
};

struct PmonSetOpPayload {
    int32_t bit = 0;
    int32_t value = 0;
};

struct PmonAckEventPayload {
    int32_t eventIndex = -1;
    /** 1 清除 latch；0 仅确认已消费队列项（保留兼容）。 */
    int32_t clearLatch = 1;
};

/** ReloadConfig 可选载荷：非空则 PCFG_ApplyConfigPath；空则按当前/环境变量重解析。 */
struct PmonReloadConfigPayload {
    char configPathUtf8[512]{};
};

struct PmonResponse {
    int32_t rc = 0;
    char message[192]{};
    /** AcquireExclusive 成功时返回；其它命令一般为 0。 */
    uint64_t leaseToken = 0;
};

#pragma pack(pop)

static_assert(sizeof(MonitorSnapshotBlock) < 65536, "snapshot fits typical mmap");