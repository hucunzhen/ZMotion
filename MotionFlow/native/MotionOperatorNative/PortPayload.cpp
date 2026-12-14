#include "PortPayload.h"

#include "MotionBoard.h"
#include "MotionOperators.h"

#include <cctype>
#include <sstream>

namespace {

void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

} // namespace

PortPayload PortPayload::Empty() { return {}; }

PortPayload PortPayload::FromJson(std::string text)
{
    PortPayload p;
    p.kind = Kind::JsonText;
    p.jsonText = std::move(text);
    return p;
}

PortPayload PortPayload::FromPoints(std::shared_ptr<const PointSeriesData> series)
{
    PortPayload p;
    if (!series || series->rows.empty())
        return p;
    p.kind = Kind::PointSeries;
    p.points = std::move(series);
    return p;
}

PortPayload PortPayload::FromPointsCopy(const std::vector<std::vector<double>>& rows)
{
    if (rows.empty())
        return {};
    auto ps = std::make_shared<PointSeriesData>();
    ps->rows = rows;
    return FromPoints(ps);
}

bool ParsePointsJson(const std::string& json, std::vector<std::vector<double>>& out, std::string& err)
{
    out.clear();
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '[') {
        err = "pointsJson must be array";
        return false;
    }
    ++i;
    while (i < json.size()) {
        SkipWs(json, i);
        if (i < json.size() && json[i] == ']') {
            ++i;
            return true;
        }
        if (json[i] != '[') {
            err = "expected point row [";
            return false;
        }
        ++i;
        std::vector<double> row;
        while (i < json.size()) {
            SkipWs(json, i);
            if (i < json.size() && json[i] == ']') {
                ++i;
                break;
            }
            const size_t start = i;
            while (i < json.size() && json[i] != ',' && json[i] != ']')
                ++i;
            try {
                row.push_back(std::stod(json.substr(start, i - start)));
            } catch (...) {
                err = "invalid number in pointsJson";
                return false;
            }
            SkipWs(json, i);
            if (i < json.size() && json[i] == ',')
                ++i;
        }
        out.push_back(std::move(row));
        SkipWs(json, i);
        if (i < json.size() && json[i] == ',')
            ++i;
    }
    err = "unterminated pointsJson";
    return false;
}

std::string SerializePoints(const std::vector<std::vector<double>>& points)
{
    std::ostringstream os;
    os << '[';
    for (size_t i = 0; i < points.size(); ++i) {
        if (i > 0)
            os << ',';
        os << '[';
        for (size_t a = 0; a < points[i].size(); ++a) {
            if (a > 0)
                os << ',';
            os << points[i][a];
        }
        os << ']';
    }
    os << ']';
    return os.str();
}

bool ResolvePointsInput(const FlowNode& node, const FlowOperatorContext* ctx,
    std::vector<std::vector<double>>& out, std::string& err)
{
    out.clear();
    static const char* kKeys[] = {"pointsJson", "pointsIn"};
    if (ctx && ctx->wiredInputs) {
        for (const char* key : kKeys) {
            const auto it = ctx->wiredInputs->find(key);
            if (it == ctx->wiredInputs->end())
                continue;
            const auto* series = it->second.PointSeries();
            if (series) {
                out = series->rows;
                return true;
            }
            if (it->second.kind == PortPayload::Kind::JsonText && !it->second.jsonText.empty()) {
                return ParsePointsJson(it->second.jsonText, out, err);
            }
        }
    }

    for (const char* key : kKeys) {
        const auto it = node.params.find(key);
        if (it == node.params.end() || it->second.empty())
            continue;
        return ParsePointsJson(it->second, out, err);
    }
    err = "points input missing";
    return false;
}

void PublishPointSeriesOutput(MotionBoard& board, std::vector<std::vector<double>> rows)
{
    auto ps = std::make_shared<PointSeriesData>();
    ps->rows = std::move(rows);
    board.SetLastPointSeries(ps);
    board.SetLastDataJson({});
}