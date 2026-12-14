#pragma once

#include "SimpleFlowJson.h"

#include <string>

class MotionBoard;

struct FlowOperatorContext;

bool ExecuteTrajOperator(const std::string& type, const FlowNode& node, MotionBoard& board, std::string& err,
    FlowOperatorContext* ctx = nullptr);