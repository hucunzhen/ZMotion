#pragma once

#include <stdint.h>

#ifdef PLATFORMMONITORCLIENT_EXPORTS
#define PMON_API __declspec(dllexport)
#else
#define PMON_API __declspec(dllimport)
#endif

#pragma pack(push, 1)
struct PmonAxisView {
    float mpos;
    float dpos;
    float mspeed;
    uint8_t idle;
    uint8_t reserved[3];
    int32_t alarm;
};

struct PmonSampleView {
    char name[48];
    float value;
    int32_t ok;
    uint8_t kind;
    uint8_t reserved[3];
};

struct PmonSparseSampleView {
    uint16_t catalogId;
    uint16_t reserved;
    float value;
    int32_t ok;
    uint8_t kind;
    uint8_t stale;
    uint16_t reserved2;
    uint64_t lastUpdateUs;
    char name[48];
};

struct PmonEventView {
    char name[48];
    uint8_t level;
    uint8_t latched;
    uint8_t reserved[2];
    uint32_t fireCount;
    uint64_t lastFireUs;
};

struct PmonSnapshotView {
    uint32_t sequence;
    uint32_t snapshotVersion;
    uint32_t axisCount;
    uint32_t sampleCount;
    uint64_t timestampUs;
    uint32_t connected;
    uint32_t estopActive;
    uint32_t digitalInBits;
    int32_t lastCmdRc;
    char lastMessage[160];
    uint32_t eventCount;
    uint32_t eventQueueSeq;
    uint32_t sparseSampleCount;
    uint32_t catalogCount;
    uint32_t exclusiveActive;
    uint32_t exclusiveHolderPid;
    uint64_t exclusiveAcquiredUs;
    char exclusiveHolderLabel[96];
    char exclusiveHolderProcess[64];
    PmonAxisView axes[32];
    PmonSampleView samples[24];
    PmonSparseSampleView sparseSamples[128];
    PmonEventView events[16];
};
#pragma pack(pop)

#ifdef __cplusplus
extern "C" {
#endif

/** 映射共享快照（Monitor 进程须已启动）。 */
PMON_API int32_t PMON_Client_Attach(void);
/** 在 timeoutMs 内重试 Attach；timeoutMs&lt;0 视为 60000。 */
PMON_API int32_t PMON_Client_AttachWait(int32_t timeoutMs);
PMON_API void PMON_Client_Detach(void);

/** 双读 sequence 一致则填充 out。 */
PMON_API int32_t PMON_Client_ReadSnapshot(PmonSnapshotView* out);

PMON_API int32_t PMON_Client_Ping(char* msgBuf, int32_t msgCap);
PMON_API int32_t PMON_Client_Stop(int32_t emergency);
/** axis<0 表示全部轴。 */
PMON_API int32_t PMON_Client_StopEx(int32_t emergency, int32_t axis);
/** 结束 Monitor 里正在阻塞的轨迹等待，不 Cancel 轴。 */
PMON_API int32_t PMON_Client_ReleaseDispatch(void);
PMON_API int32_t PMON_Client_MoveAbs(int32_t axisCount, const float* positions, float speed);

/** 申请运动独占；成功时写出 leaseToken 并缓存在客户端（后续管道命令自动附带）。rc=31 表示已被他人占用。 */
PMON_API int32_t PMON_Client_AcquireExclusive(const char* labelUtf8, uint64_t* outLeaseToken);
PMON_API int32_t PMON_Client_ReleaseExclusive(void);
/** 监视器/管理员强制释放当前独占（不要求持有 token）。 */
PMON_API int32_t PMON_Client_ForceReleaseExclusive(void);
PMON_API uint64_t PMON_Client_GetLeaseToken(void);
PMON_API void PMON_Client_SetLeaseToken(uint64_t token);

/** 行优先 pointCount×axisCount；经共享内存 + PmonCmd::DispatchPath 在 Monitor 进程执行。 */
PMON_API int32_t PMON_Client_DispatchPath(int32_t axisCount, double speed, int32_t speedAxisCount,
    const double* pointsRowMajor, int32_t pointCount, const char* interpModeUtf8, int32_t rotaryUnwrapAxis,
    int32_t useTcpPathLength, const double* tcpOffset3, int32_t tcpRotAxis, int32_t tcpRotAboutChar,
    int32_t logCommands, int32_t rotSeparateSp, float pvtTickMs);

PMON_API int32_t PMON_Client_DispatchPathBuffer(int32_t bufferId, int32_t axisCount, double speed,
    int32_t speedAxisCount, const double* pointsRowMajor, int32_t pointCount, const char* interpModeUtf8,
    int32_t append, int32_t waitComplete, int32_t rotaryUnwrapAxis, int32_t useTcpPathLength,
    const double* tcpOffset3, int32_t tcpRotAxis, int32_t tcpRotAboutChar, int32_t logCommands,
    int32_t rotSeparateSp, float pvtTickMs);
PMON_API int32_t PMON_Client_Jog(int32_t axis, int32_t direction, float speed);
PMON_API int32_t PMON_Client_Datum(int32_t axis, int32_t mode);
PMON_API int32_t PMON_Client_MoveRel(int32_t axis, float delta, float speed);
PMON_API int32_t PMON_Client_SetAxisParams(int32_t axis, float speed, float accel, float decel, float units);
PMON_API int32_t PMON_Client_SetTable(int32_t index, float value);
PMON_API int32_t PMON_Client_SetVr(int32_t index, float value);

#define PMON_LIMIT_OMIT_I ((int32_t)0x7FFFFFFF)
#define PMON_LIMIT_OMIT_F (-1.0e30f)

/** 成功时 message 为 JSON：fwdIn, revIn, datumIn, fsLimit, rsLimit */
PMON_API int32_t PMON_Client_ReadLimits(int32_t axis, char* msgBuf, int32_t msgCap);
PMON_API int32_t PMON_Client_SetLimits(int32_t axis, int32_t fwdIn, int32_t revIn, int32_t datumIn,
    float fsLimit, float rsLimit);
PMON_API int32_t PMON_Client_Reconnect(void);
PMON_API int32_t PMON_Client_SetOp(int32_t bit, int32_t value);

/** 清除 latch 事件（delivery=latch）；eventIndex 为配置顺序下标。 */
PMON_API int32_t PMON_Client_AckEvent(int32_t eventIndex);

/** 重新读取 appsettings 并重建采集目录/活跃槽（路径与环境变量同 PCFG_ApplyConfigPath）。 */
PMON_API int32_t PMON_Client_ReloadConfig(void);

/** 指定 appsettings.json 完整路径（UTF-8）；null/空串则重解析当前路径。 */
PMON_API int32_t PMON_Client_ReloadConfigPath(const char* configPathUtf8);

/** 同 ReloadConfig；rc!=0 时把 Monitor 返回说明写入 msgBuf（UTF-8）。 */
PMON_API int32_t PMON_Client_ReloadConfigMsg(char* msgBuf, int32_t msgCap);

/** 同 ReloadConfigPath + 错误说明。 */
PMON_API int32_t PMON_Client_ReloadConfigPathMsg(const char* configPathUtf8, char* msgBuf, int32_t msgCap);

/** 动态启用/禁用 catalog 中 monitor.samples.N（N=catalogIndex）。 */
PMON_API int32_t PMON_Client_SetSampleCatalogEnabled(int32_t catalogIndex, int32_t enabled);

/** 对 catalog 点读卡一次（手动档 / pollPeriodMs=-1）。 */
PMON_API int32_t PMON_Client_PollSample(int32_t catalogIndex);

/** 对限位等非 catalog 点读一次（name 与快照 sparse.name 一致）。 */
PMON_API int32_t PMON_Client_PollSampleByName(const char* nameUtf8);

/** 一次读完所有手动档（pollPeriodMs=-1）catalog 点与限位表；仅递增一次 sequence。 */
PMON_API int32_t PMON_Client_PollAllManual(void);

/**
 * 等待配置事件。mode: \"pulse\"（队列新触发）| \"latch\"（latched!=0）。
 * timeoutMs<=0 无限等待。成功返回 0 并可选写出 fire 时间戳。
 */
PMON_API int32_t PMON_Client_WaitEvent(const char* eventNameUtf8, const char* modeUtf8, int32_t timeoutMs,
    uint64_t* outFireUs);

/** 上次 WaitEvent/Pulse 消费后队列 seq 游标（线程局部近似；单线程 Flow 足够）。 */
PMON_API uint32_t PMON_Client_GetLastConsumedQueueSeq(void);

PMON_API const char* PMON_Client_Version(void);

#ifdef __cplusplus
}
#endif