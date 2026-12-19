#include "ReadAxesHistory.h"

#include "NativeAppLog.h"
#include "MotionAppConfig.h"

#include <cstdlib>
#include <cmath>

#include <iomanip>
#include <locale>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Pose4 {
    double x = 0;
    double y = 0;
    double z = 0;
    double r = 0;
    double vx{}, vy{}, vz{}, vr{};
    bool hasMspeed = false;
};

struct NodeHistory {
    int rotAxis = MotionAppConfig::Instance().ToolRotAxis();
    std::vector<Pose4> trail;
    std::string latestAxesJson = "[]";
    int samplePeriodMs = 0;
    std::uint64_t version = 0;
    /** 累计写入次数（只增不减）；trail 为滑动窗，同步游标应用本字段。 */
    std::uint64_t appendedTotal = 0;
    /** 0 = Native 不裁剪（仍建议 Studio 设滑动窗）；>0 时 trail 仅保留最近 N 点。 */
    std::size_t maxTrailPoses = 20000;
};

std::mutex g_mu;
std::map<std::string, NodeHistory> g_byNode;

/** 单次 Sync JSON 最多携带的点数，避免 UI 卡顿 / OOM。 */
constexpr std::size_t kMaxPosesPerSync = 2048;

void TrimTrailIfNeeded(NodeHistory& h)
{
    if (h.maxTrailPoses == 0 || h.trail.size() <= h.maxTrailPoses)
        return;
    const auto drop = h.trail.size() - h.maxTrailPoses;
    h.trail.erase(h.trail.begin(), h.trail.begin() + static_cast<std::ptrdiff_t>(drop));
}

bool ParseAxisPosition(const std::string& json, int axis, double& outPos)
{
    const std::string needle = "\"axis\":" + std::to_string(axis);
    std::size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos) {
        const std::size_t after = pos + needle.size();
        if (after < json.size() && std::isdigit(static_cast<unsigned char>(json[after]))) {
            pos = after;
            continue;
        }
        const std::size_t objStart = json.rfind('{', pos);
        const std::size_t objEnd = json.find('}', after);
        if (objStart == std::string::npos || objEnd == std::string::npos)
            return false;
        const std::string obj = json.substr(objStart, objEnd - objStart + 1);
        const std::size_t ppos = obj.find("\"position\":");
        if (ppos == std::string::npos)
            return false;
        char* end = nullptr;
        outPos = std::strtod(obj.c_str() + ppos + 11, &end);
        return end != obj.c_str() + ppos + 11;
    }
    return false;
}

Pose4 PoseFromAxisJson(const std::string& axisJson)
{
    Pose4 p{};
    double v = 0;
    if (ParseAxisPosition(axisJson, 0, v))
        p.x = v;
    if (ParseAxisPosition(axisJson, 1, v))
        p.y = v;
    if (ParseAxisPosition(axisJson, 2, v))
        p.z = v;
    if (ParseAxisPosition(axisJson, 3, v))
        p.r = v;
    return p;
}

} // namespace

void ReadAxesHistory_ClearAll()
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_byNode.clear();
}

void ReadAxesHistory_Reset(const std::string& nodeId, const std::size_t maxTrailPoses, const int samplePeriodMs)
{
    if (nodeId.empty())
        return;
    std::lock_guard<std::mutex> lock(g_mu);
    g_byNode.erase(nodeId);
    NodeHistory h{};
    h.maxTrailPoses = maxTrailPoses;
    h.samplePeriodMs = samplePeriodMs > 0 ? samplePeriodMs : 0;
    g_byNode[nodeId] = std::move(h);
}

void ReadAxesHistory_AppendAxisJson(const std::string& nodeId, const std::string& axisDataJson)
{
    if (nodeId.empty() || axisDataJson.empty())
        return;
    std::lock_guard<std::mutex> lock(g_mu);
    auto& h = g_byNode[nodeId];
    h.trail.push_back(PoseFromAxisJson(axisDataJson));
    ++h.appendedTotal;
    TrimTrailIfNeeded(h);
    h.latestAxesJson = axisDataJson;
    ++h.version;
}

void ReadAxesHistory_AppendSample(const std::string& nodeId, int axisCount, const double* positions,
    const std::string& axisDataJson, const double* velocities)
{
    if (nodeId.empty() || axisCount <= 0 || !positions)
        return;
    std::lock_guard<std::mutex> lock(g_mu);
    auto& h = g_byNode[nodeId];
    Pose4 p{};
    if (axisCount > 0)
        p.x = positions[0];
    if (axisCount > 1)
        p.y = positions[1];
    if (axisCount > 2)
        p.z = positions[2];
    if (h.rotAxis >= 0 && h.rotAxis < axisCount)
        p.r = positions[h.rotAxis];
    if (velocities && h.rotAxis >= 3 && h.rotAxis < axisCount) {
        p.vx = velocities[0];
        p.vy = velocities[1];
        p.vz = velocities[2];
        p.vr = velocities[h.rotAxis];
        p.hasMspeed = std::isfinite(p.vx) && std::isfinite(p.vy) && std::isfinite(p.vz) && std::isfinite(p.vr);
    }
    h.trail.push_back(p);
    ++h.appendedTotal;
    TrimTrailIfNeeded(h);
    if (!axisDataJson.empty())
        h.latestAxesJson = axisDataJson;
    ++h.version;
}

std::string ReadAxesHistory_BuildSyncJson(const std::string& nodeId, std::size_t cursor)
{
    std::lock_guard<std::mutex> lock(g_mu);
    auto it = g_byNode.find(nodeId);
    if (it == g_byNode.end()) {
        return "{\"total\":0,\"trailWindow\":0,\"ackTotal\":0,\"version\":0,\"samplePeriodMs\":0,\"poses\":[],"
               "\"latestAxes\":[]}";
    }
    const auto& h = it->second;
    const std::uint64_t consumed = static_cast<std::uint64_t>(cursor);
    const std::uint64_t total = h.appendedTotal;
    const std::size_t window = h.trail.size();
    const std::uint64_t base = total > window ? total - window : 0;
    const std::uint64_t effective = std::max(consumed, base);
    const std::uint64_t pending = total > effective ? total - effective : 0;
    const std::size_t pendingInWindow =
        static_cast<std::size_t>(std::min<std::uint64_t>(pending, window));
    const std::size_t sendCount = std::min(pendingInWindow, kMaxPosesPerSync);
    const std::size_t skipInWindow = pendingInWindow > sendCount ? pendingInWindow - sendCount : 0;
    const std::size_t startIdx =
        window > pendingInWindow ? window - pendingInWindow + skipInWindow : skipInWindow;
    const std::uint64_t ackTotal = sendCount > 0 ? effective + sendCount : std::max(consumed, effective);

    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::fixed << std::setprecision(6);
    os << "{\"total\":" << total << ",\"trailWindow\":" << window << ",\"ackTotal\":" << ackTotal
       << ",\"version\":" << h.version << ",\"samplePeriodMs\":" << h.samplePeriodMs << ",\"poses\":[";
    bool first = true;
    for (std::size_t i = startIdx; i < h.trail.size(); ++i) {
        if (!first)
            os << ",";
        first = false;
        const auto& p = h.trail[i];
        os << "[" << p.x << "," << p.y << "," << p.z << "," << p.r << "]";
    }
    os << "],\"mspeed\":[";
    for (std::size_t i = startIdx; i < h.trail.size(); ++i) {
        if (i != startIdx)
            os << ",";
        const auto& p = h.trail[i];
        if (p.hasMspeed)
            os << "[" << p.vx << "," << p.vy << "," << p.vz << "," << p.vr << "]";
        else
            os << "null";
    }
    os << "],\"latestAxes\":";
    os << (h.latestAxesJson.empty() ? "[]" : h.latestAxesJson);
    os << "}";
    const std::string json = os.str();
    if (sendCount >= 256 || total >= 50'000 || json.size() >= 512'000) {
        std::ostringstream diag;
        diag << "sync node=" << nodeId << " cursor=" << consumed << " total=" << total << " window=" << window
             << " pending=" << pending << " send=" << sendCount << " ack=" << ackTotal
             << " jsonChars=" << json.size();
        NativeAppLogInfo("ReadAxesHistory", diag.str());
    }
    return json;
}