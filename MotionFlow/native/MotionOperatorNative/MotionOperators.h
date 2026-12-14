#pragma once

// Rule 1: operators live in C++; C# exceptions: docs/OPERATOR_EXCEPTIONS.md

#include "MotionBoard.h"
#include "PortPayload.h"
#include "SimpleFlowJson.h"
#include "TcpOffsetKinematics.h"

#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>

const char* GetMotionOperatorCatalogJson();

struct FlowOperatorContext {
    std::map<std::string, std::string>* flowVars = nullptr;
    std::unordered_map<std::string, bool>* branchTaken = nullptr;
    /** 流程级 globals（工具偏置等）。 */
    const std::map<std::string, std::string>* flowGlobals = nullptr;
    /** 当前节点数据入端口（来自数据线，点列等为共享内存）。 */
    const std::map<std::string, PortPayload>* wiredInputs = nullptr;
};

/** 从 flowGlobals 读取；缺失时回退节点 params（旧流程）。 */
std::string FlowGlobalOrNodeParam(const FlowOperatorContext* ctx, const FlowNode& node, const char* key,
    const std::string& def = {});
bool LoadTcpKinFromFlow(const FlowOperatorContext* ctx, const FlowNode& node, TcpOffsetKinematics4& kin,
    std::string& err);

bool IsReadAxesStreamingMonitor(const FlowNode& node);

/** refreshMs&gt;0：后台采样直至流程结束、stopInBit 触发或 maxMonitorMs 超时。 */
struct ReadAxesStreamingSession {
    std::thread worker;
    int rc = 0;
    std::string err;
    std::string stepMessage;

    void Join();
};

void StartReadAxesStreamingMonitor(const FlowNode& node, MotionBoard& board, std::atomic<bool>& flowActive,
    ReadAxesStreamingSession& session);

int ExecuteMotionOperator(const std::string& type, const FlowNode& node, MotionBoard& board, std::string& err,
    FlowOperatorContext* ctx = nullptr);