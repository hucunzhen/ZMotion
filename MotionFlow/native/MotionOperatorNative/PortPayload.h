#pragma once

#include "SimpleFlowJson.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct PointSeriesData {
    std::vector<std::vector<double>> rows;
};

struct PortPayload {
    enum class Kind { Empty, JsonText, PointSeries };
    Kind kind = Kind::Empty;
    std::string jsonText;
    std::shared_ptr<const PointSeriesData> points;

    static PortPayload Empty();
    static PortPayload FromJson(std::string text);
    static PortPayload FromPoints(std::shared_ptr<const PointSeriesData> series);
    static PortPayload FromPointsCopy(const std::vector<std::vector<double>>& rows);

    bool IsPointSeries() const { return kind == Kind::PointSeries && points && !points->rows.empty(); }
    const PointSeriesData* PointSeries() const { return IsPointSeries() ? points.get() : nullptr; }
    const std::string& JsonText() const { return jsonText; }
};

using PortOutputStore = std::map<std::string, std::map<std::string, PortPayload>>;

struct FlowOperatorContext;
class MotionBoard;

bool ParsePointsJson(const std::string& json, std::vector<std::vector<double>>& out, std::string& err);
std::string SerializePoints(const std::vector<std::vector<double>>& rows);

/** 数据线或 node.params 解析点列；有连线时不再解析字符串。 */
bool ResolvePointsInput(const FlowNode& node, const FlowOperatorContext* ctx,
    std::vector<std::vector<double>>& out, std::string& err);

void PublishPointSeriesOutput(MotionBoard& board, std::vector<std::vector<double>> rows);