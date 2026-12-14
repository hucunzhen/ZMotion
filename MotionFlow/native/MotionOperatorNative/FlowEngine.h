#pragma once

#include "FlowRunControl.h"
#include "MotionBoard.h"
#include "SimpleFlowJson.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

struct MotionFlowRunReport {
    bool success = false;
    bool stoppedByUser = false;
    int executedNodes = 0;
    int totalNodes = 0;
    std::string lastError;
    std::string reportJson;
};

class FlowEngine {
public:
    using StepLogCallback = std::function<void(const std::string& stepJsonObject)>;

    int LoadFromJson(const std::string& jsonUtf8);
    MotionFlowRunReport Run(FlowRunControl* control = nullptr);
    void SetStepLogCallback(StepLogCallback cb) { stepLog_ = std::move(cb); }

    const std::string& LastError() const { return lastError_; }
    const std::string& ReportJson() const { return reportJson_; }
    MotionBoard& Board();

private:
    FlowDocument doc_;
    std::string lastError_;
    std::string reportJson_;
    StepLogCallback stepLog_;

    std::vector<std::string> ExecutionOrder(std::string& err) const;
};