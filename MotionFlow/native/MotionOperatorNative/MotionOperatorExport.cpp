#include "MotionOperatorExport.h"

#include "FlowEngine.h"
#include "FlowRunControl.h"
#include "FlowRunScope.h"
#include "MotionOperators.h"
#include "MotionRuntime.h"
#include "MotionBoard.h"
#include "MotionAppConfig.h"
#include "MonitorLink.h"
#include "NativeAppLog.h"
#include "ReadAxesHistory.h"
#include "SimpleFlowJson.h"
#include "Version.h"

#include <cstring>
#include <new>
#include <string>

namespace {

thread_local std::string g_tlsError;
thread_local std::string g_tlsReport;
thread_local std::string g_tlsRuntimeAxisJson;
thread_local std::string g_tlsRuntimeMessage;
thread_local std::string g_tlsRuntimeDataJson;
thread_local std::string g_tlsVerifyHelical;
thread_local std::string g_tlsReadAxesHistorySync;

struct EngineHolder {
    FlowEngine engine;
    FlowRunControl runControl;
    MotionFlowStepLogFn stepLogFn = nullptr;
    void* stepLogUser = nullptr;
};

} // namespace

extern "C" {

MOTION_API const char* MOTION_GetVersion(void)
{
    return "MotionOperatorNative " MOTION_VERSION_STRING;
}

MOTION_API int MOTION_App_LoadConfig(const char* configPathUtf8)
{
    return MotionAppConfig::Instance().Load(configPathUtf8);
}

MOTION_API int MOTION_App_ReloadConfig(void)
{
    return MotionAppConfig::Instance().Reload();
}

MOTION_API const char* MOTION_GetOperatorCatalogJson(void)
{
    return GetMotionOperatorCatalogJson();
}

MOTION_API MotionFlowEngineHandle MOTION_FlowEngine_Create(void)
{
    try {
        return new EngineHolder();
    } catch (...) {
        return nullptr;
    }
}

MOTION_API void MOTION_FlowEngine_Free(MotionFlowEngineHandle handle)
{
    delete static_cast<EngineHolder*>(handle);
}

MOTION_API int MOTION_FlowEngine_LoadFromJson(MotionFlowEngineHandle handle, const char* flowJsonUtf8)
{
    if (!handle || !flowJsonUtf8)
        return -1;
    auto* h = static_cast<EngineHolder*>(handle);
    h->runControl.Reset();
    g_tlsError.clear();
    int rc = h->engine.LoadFromJson(flowJsonUtf8);
    if (rc != 0)
        g_tlsError = h->engine.LastError();
    return rc;
}

MOTION_API void MOTION_FlowEngine_SetStepLogCallback(MotionFlowEngineHandle handle, MotionFlowStepLogFn fn, void* userData)
{
    if (!handle)
        return;
    auto* h = static_cast<EngineHolder*>(handle);
    h->stepLogFn = fn;
    h->stepLogUser = userData;
    if (fn) {
        h->engine.SetStepLogCallback([h](const std::string& stepJson) {
            h->stepLogFn(stepJson.c_str(), h->stepLogUser);
        });
    } else {
        h->engine.SetStepLogCallback(nullptr);
    }
}

MOTION_API MotionFlowRunResult MOTION_FlowEngine_Run(MotionFlowEngineHandle handle)
{
    MotionFlowRunResult r{};
    if (!handle)
        return r;
    auto* h = static_cast<EngineHolder*>(handle);
    h->runControl.Reset();
    try {
        auto rr = h->engine.Run(&h->runControl);
        r.success = rr.success ? 1 : 0;
        r.executedNodes = rr.executedNodes;
        r.totalNodes = rr.totalNodes;
        r.stoppedByUser = rr.stoppedByUser ? 1 : 0;
        g_tlsError = rr.lastError.empty() ? h->engine.LastError() : rr.lastError;
        g_tlsReport = rr.reportJson.empty() ? h->engine.ReportJson() : rr.reportJson;
    } catch (const std::exception& ex) {
        NativeAppLogError("FlowEngine", std::string("MOTION_FlowEngine_Run std::exception: ") + ex.what());
        g_tlsError = ex.what();
    } catch (...) {
        NativeAppLogError("FlowEngine", "MOTION_FlowEngine_Run unknown exception");
        g_tlsError = "native flow run exception";
    }
    return r;
}

MOTION_API void MOTION_FlowEngine_RequestPause(MotionFlowEngineHandle handle)
{
    if (!handle)
        return;
    static_cast<EngineHolder*>(handle)->runControl.RequestPause();
}

MOTION_API void MOTION_FlowEngine_Resume(MotionFlowEngineHandle handle)
{
    if (!handle)
        return;
    static_cast<EngineHolder*>(handle)->runControl.Resume();
}

MOTION_API void MOTION_FlowEngine_RequestStop(MotionFlowEngineHandle handle, int32_t stopMotion)
{
    if (!handle)
        return;
    static_cast<EngineHolder*>(handle)->runControl.RequestStop(stopMotion != 0);
    FlowRunScope::NotifyUserStop();
}

MOTION_API int32_t MOTION_FlowEngine_GetRunState(MotionFlowEngineHandle handle)
{
    if (!handle)
        return MOTION_FLOW_RUN_IDLE;
    return static_cast<int32_t>(static_cast<EngineHolder*>(handle)->runControl.GetState());
}

MOTION_API const char* MOTION_FlowEngine_GetLastError(MotionFlowEngineHandle handle)
{
    (void)handle;
    return g_tlsError.c_str();
}

MOTION_API const char* MOTION_FlowEngine_GetLastReportJson(MotionFlowEngineHandle handle)
{
    (void)handle;
    return g_tlsReport.c_str();
}

MOTION_API int MOTION_Runtime_IsBoardConnected(void)
{
    return SharedMotionBoard().IsConnected() ? 1 : 0;
}

MOTION_API int MOTION_Runtime_ReadAxes(int axisCount, int includeVelocity)
{
    g_tlsError.clear();
    std::string axisJson;
    int rc = SharedMotionBoard().ReadAxes(axisCount, includeVelocity != 0, axisJson, "mpos");
    if (rc != 0) {
        g_tlsError = SharedMotionBoard().LastMessage();
        g_tlsRuntimeAxisJson.clear();
        return rc;
    }
    g_tlsRuntimeAxisJson = std::move(axisJson);
    return 0;
}

MOTION_API const char* MOTION_Runtime_GetLastAxisDataJson(void)
{
    return g_tlsRuntimeAxisJson.c_str();
}

MOTION_API const char* MOTION_Runtime_GetLastError(void)
{
    return g_tlsError.c_str();
}

MOTION_API int MOTION_Runtime_InvokeOperator(const char* operatorTypeUtf8, const char* paramsJsonUtf8)
{
    g_tlsError.clear();
    g_tlsRuntimeMessage.clear();
    g_tlsRuntimeDataJson.clear();
    g_tlsRuntimeAxisJson.clear();
    if (!operatorTypeUtf8 || !operatorTypeUtf8[0]) {
        g_tlsError = "operator type required";
        return -1;
    }
    FlowNode node;
    node.id = "studio-direct";
    node.type = operatorTypeUtf8;
    if (paramsJsonUtf8 && paramsJsonUtf8[0]) {
        std::string perr;
        if (!ParseParamsJsonObject(paramsJsonUtf8, node.params, perr)) {
            g_tlsError = perr;
            return 10;
        }
    }
    if (IsReadAxesStreamingMonitor(node)) {
        g_tlsError = "direct console cannot start ReadAxes streaming; omit refreshMs or use polling";
        return 5;
    }
    std::string opErr;
    auto& board = SharedMotionBoard();
    const int rc = ExecuteMotionOperator(node.type, node, board, opErr);
    g_tlsRuntimeMessage = board.LastMessage();
    g_tlsRuntimeDataJson = board.LastDataJson();
    if (!board.LastAxisDataJson().empty())
        g_tlsRuntimeAxisJson = board.LastAxisDataJson();
    if (rc != 0)
        g_tlsError = opErr.empty() ? g_tlsRuntimeMessage : opErr;
    return rc;
}

MOTION_API const char* MOTION_Runtime_GetLastMessage(void)
{
    return g_tlsRuntimeMessage.c_str();
}

MOTION_API const char* MOTION_Runtime_GetLastDataJson(void)
{
    return g_tlsRuntimeDataJson.c_str();
}

MOTION_API void MOTION_ReadAxesHistory_ClearAll(void)
{
    ReadAxesHistory_ClearAll();
}

MOTION_API const char* MOTION_ReadAxesHistory_Sync(const char* nodeIdUtf8, size_t cursor)
{
    try {
        g_tlsReadAxesHistorySync =
            ReadAxesHistory_BuildSyncJson(nodeIdUtf8 ? nodeIdUtf8 : "", cursor);
    } catch (const std::exception& ex) {
        NativeAppLogError("ReadAxesHistory",
            std::string("sync exception node=") + (nodeIdUtf8 ? nodeIdUtf8 : "") + " cursor=" +
                std::to_string(cursor) + " what=" + ex.what());
        g_tlsReadAxesHistorySync = "{\"total\":0,\"trailWindow\":0,\"ackTotal\":0,\"version\":0,\"samplePeriodMs\":0,\"poses\":[],"
                                   "\"latestAxes\":[]}";
    } catch (...) {
        NativeAppLogError("ReadAxesHistory",
            std::string("sync unknown exception node=") + (nodeIdUtf8 ? nodeIdUtf8 : ""));
        g_tlsReadAxesHistorySync = "{\"total\":0,\"trailWindow\":0,\"ackTotal\":0,\"version\":0,\"samplePeriodMs\":0,\"poses\":[],"
                                   "\"latestAxes\":[]}";
    }
    return g_tlsReadAxesHistorySync.c_str();
}

MOTION_API int MOTION_Monitor_ShouldWatchEstopInFlow(void)
{
    return MotionAppConfig::Instance().WatchEstopInFlow() ? 1 : 0;
}

MOTION_API int MOTION_Monitor_PollEstop(int32_t* outActive)
{
    if (!outActive)
        return -1;
    *outActive = 0;
    if (!MotionAppConfig::Instance().WatchEstopInFlow())
        return 0;
    bool active = false;
    std::string err;
    const int rc = MonitorLink::PollEstopActive(active, err);
    if (rc != 0)
        return 1;
    *outActive = active ? 1 : 0;
    return 0;
}

MOTION_API const char* MOTION_VerifyHelicalSpTest(void)
{
    g_tlsVerifyHelical = SharedMotionBoard().RunHelicalVerificationExperiment();
    NativeAppLogInfo("HelicalVerify", g_tlsVerifyHelical);
    return g_tlsVerifyHelical.c_str();
}

} // extern "C"