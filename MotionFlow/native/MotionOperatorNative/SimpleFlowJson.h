#pragma once

#include <map>
#include <string>
#include <vector>

struct FlowNode {
    std::string id;
    std::string type;
    std::map<std::string, std::string> params;
    double x = 0;
    double y = 0;
};

struct FlowEdge {
    std::string from;
    std::string to;
    std::string fromPort;
    std::string toPort;
    std::string kind;  // exec | data | empty(legacy exec)
};

struct FlowDocument {
    int version = 1;
    std::string name;
    /** 流程级工具偏置（toolOffsetJson / rotAxis / rotAbout）。 */
    std::map<std::string, std::string> globals;
    std::vector<FlowNode> nodes;
    std::vector<FlowEdge> edges;
};

bool ParseFlowJson(const std::string& json, FlowDocument& out, std::string& err);

/** 解析算子参数字典 JSON 对象，如 {"axis":"0","link":"simulator"}。 */
bool ParseParamsJsonObject(const std::string& json, std::map<std::string, std::string>& out, std::string& err);