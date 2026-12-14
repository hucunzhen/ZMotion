#pragma once

#include <stdint.h>

#ifdef MOTIONOPERATOR_EXPORTS
#define MOTION_API __declspec(dllexport)
#else
#define MOTION_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MotionFlowRunResult {
    int32_t success;
    int32_t executedNodes;
    int32_t totalNodes;
    int32_t stoppedByUser;
} MotionFlowRunResult;

/** FlowRunControl::State — Idle=0 Running=1 Paused=2 Stopped=3 */
enum MotionFlowRunState {
    MOTION_FLOW_RUN_IDLE = 0,
    MOTION_FLOW_RUN_RUNNING = 1,
    MOTION_FLOW_RUN_PAUSED = 2,
    MOTION_FLOW_RUN_STOPPED = 3
};

typedef void* MotionFlowEngineHandle;

/** 每个算子执行完成后回调一次，参数为单步 JSON 对象（UTF-8）。可在非 UI 线程调用。 */
typedef void (*MotionFlowStepLogFn)(const char* stepJsonUtf8, void* userData);

MOTION_API const char* MOTION_GetVersion(void);

/** 加载 appsettings.json（PlatformConfig）；启动时调用一次。返回 0 成功。 */
MOTION_API int MOTION_App_LoadConfig(const char* configPathUtf8);

/** 已 Load 后从磁盘 PCFG_Load（与 C# PlatformConfigService.Reload 配套）。 */
MOTION_API int MOTION_App_ReloadConfig(void);

/** 算子目录 JSON（类型、显示名、参数 schema）。 */
MOTION_API const char* MOTION_GetOperatorCatalogJson(void);

MOTION_API MotionFlowEngineHandle MOTION_FlowEngine_Create(void);
MOTION_API void MOTION_FlowEngine_Free(MotionFlowEngineHandle handle);
MOTION_API int MOTION_FlowEngine_LoadFromJson(MotionFlowEngineHandle handle, const char* flowJsonUtf8);
MOTION_API void MOTION_FlowEngine_SetStepLogCallback(MotionFlowEngineHandle handle, MotionFlowStepLogFn fn, void* userData);
MOTION_API MotionFlowRunResult MOTION_FlowEngine_Run(MotionFlowEngineHandle handle);
MOTION_API void MOTION_FlowEngine_RequestPause(MotionFlowEngineHandle handle);
MOTION_API void MOTION_FlowEngine_Resume(MotionFlowEngineHandle handle);
/** stopMotion≠0 时停止流程后减速停轴。 */
MOTION_API void MOTION_FlowEngine_RequestStop(MotionFlowEngineHandle handle, int32_t stopMotion);
MOTION_API int32_t MOTION_FlowEngine_GetRunState(MotionFlowEngineHandle handle);
MOTION_API const char* MOTION_FlowEngine_GetLastError(MotionFlowEngineHandle handle);
MOTION_API const char* MOTION_FlowEngine_GetLastReportJson(MotionFlowEngineHandle handle);

/** UI 轮询：从 SharedMotionBoard 读取轴数据；需已连接。返回 0 成功。 */
MOTION_API int MOTION_Runtime_ReadAxes(int axisCount, int includeVelocity);
MOTION_API const char* MOTION_Runtime_GetLastAxisDataJson(void);
MOTION_API const char* MOTION_Runtime_GetLastError(void);
MOTION_API int MOTION_Runtime_IsBoardConnected(void);

/** 直接调用单个算子（SharedMotionBoard）；paramsJson 为参数字典对象。禁止 ReadAxes refreshMs 流式监控。 */
MOTION_API int MOTION_Runtime_InvokeOperator(const char* operatorTypeUtf8, const char* paramsJsonUtf8);
MOTION_API const char* MOTION_Runtime_GetLastMessage(void);
MOTION_API const char* MOTION_Runtime_GetLastDataJson(void);

/** ReadAxes 后台轨迹缓冲（流程 C++ 线程写入，Studio 低频 Sync）。 */
MOTION_API void MOTION_ReadAxesHistory_ClearAll(void);
MOTION_API const char* MOTION_ReadAxesHistory_Sync(const char* nodeIdUtf8, size_t cursor);

/** 是否启用 Studio/Runner 运行期 Monitor 急停监视。 */
MOTION_API int MOTION_Monitor_ShouldWatchEstopInFlow(void);

/**
 * 读 PlatformMonitor 急停（快照 estopActive + monitor.estopEventName 事件）。
 * 返回 0 且 *outActive=1 表示急停有效；返回 1 Monitor 未 attach；返回 2 读快照失败。
 */
MOTION_API int MOTION_Monitor_PollEstop(int32_t* outActive);

/** 已 Motion.Connect ZMotion 后：MSphericalSp helical4=90 对比四轴 MoveAbsSp。返回 UTF-8 JSON。 */
MOTION_API const char* MOTION_VerifyHelicalSpTest(void);

#ifdef __cplusplus
}
#endif