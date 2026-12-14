#include "FlowEngine.h"
#include "FlowRunScope.h"
#include "MotionOperators.h"
#include "MotionRuntime.h"
#include "NativeAppLog.h"
#include "PortPayload.h"

#include <unordered_map>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <map>
#include <future>
#include <memory>
#include <mutex>
#include <deque>
#include <queue>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

bool IsDataEdge(const FlowEdge& e)
{
    return e.kind == "data";
}

bool IsExecEdge(const FlowEdge& e)
{
    if (e.kind == "data")
        return false;
    if (e.kind == "exec")
        return true;
    if (e.fromPort.empty() && e.toPort.empty())
        return true;
    if (e.fromPort.rfind("exec", 0) == 0)
        return true;
    if (e.toPort.rfind("exec", 0) == 0)
        return true;
    return false;
}

const PortPayload* ResolvePortPayload(const PortOutputStore& portOutputs, const std::string& nodeId,
    const std::string& portName)
{
    const auto it = portOutputs.find(nodeId);
    if (it == portOutputs.end())
        return nullptr;
    const auto& m = it->second;
    if (!portName.empty()) {
        const auto vit = m.find(portName);
        if (vit != m.end())
            return &vit->second;
    }
    static const char* kFallback[] = {"pointsJson", "result", "metricsJson", "axisDataJson", "bitsJson",
        "value",         "branch",     "session"};
    for (const char* key : kFallback) {
        const auto vit = m.find(key);
        if (vit != m.end())
            return &vit->second;
    }
    return nullptr;
}

std::string PointSeriesRef(const std::string& nodeId, const std::string& portName)
{
    return nodeId + ":" + portName;
}

void ApplyDataInputs(const FlowDocument& doc, const std::string& nodeId, PortOutputStore& portOutputs,
    std::map<std::string, PortPayload>& wiredForNode)
{
    wiredForNode.clear();
    for (const auto& e : doc.edges) {
        if (e.to != nodeId || !IsDataEdge(e))
            continue;
        const std::string fromKey = e.fromPort.empty() ? "pointsJson" : e.fromPort;
        const std::string toKey = e.toPort.empty() ? "pointsJson" : e.toPort;
        const PortPayload* src = ResolvePortPayload(portOutputs, e.from, fromKey);
        if (!src || (src->kind == PortPayload::Kind::Empty))
            continue;
        wiredForNode[toKey] = *src;
    }
}

using Clock = std::chrono::steady_clock;

constexpr std::uint64_t kFileTimeEpochOffset = 116444736000000000ULL; // 1601→1970, 100 ns ticks

#ifdef _WIN32
std::uint64_t FileTimeToUnixUsUtc(const FILETIME& ft)
{
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (u.QuadPart - kFileTimeEpochOffset) / 10ULL;
}

std::uint64_t NowUnixUsUtc()
{
    FILETIME ft{};
    GetSystemTimePreciseAsFileTime(&ft);
    return FileTimeToUnixUsUtc(ft);
}

#ifdef _WIN32
/** 用 QPC 在运行起点锚定墙钟，弥补 GetSystemTimePreciseAsFileTime 仅 ms 更新的情况。 */
struct QpcWallClock {
    LARGE_INTEGER freq{};
    LARGE_INTEGER qpcOrigin{};
    std::uint64_t unixUsOrigin{};
    bool ok{false};

    void reset()
    {
        ok = QueryPerformanceFrequency(&freq) != 0 && freq.QuadPart > 0;
        if (!ok)
            return;
        QueryPerformanceCounter(&qpcOrigin);
        unixUsOrigin = NowUnixUsUtc();
    }

    std::uint64_t nowUnixUs() const
    {
        if (!ok)
            return NowUnixUsUtc();
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const auto deltaQpc = now.QuadPart - qpcOrigin.QuadPart;
        const auto deltaUs = (deltaQpc * 1'000'000LL) / freq.QuadPart;
        return unixUsOrigin + static_cast<std::uint64_t>(deltaUs);
    }

    static std::int64_t elapsedNs(const LARGE_INTEGER& from, const LARGE_INTEGER& to,
        const LARGE_INTEGER& freq)
    {
        if (freq.QuadPart <= 0)
            return 0;
        const auto deltaQpc = to.QuadPart - from.QuadPart;
        return (deltaQpc * 1'000'000'000LL) / freq.QuadPart;
    }
};
#endif

std::string FormatUnixUsLocal(std::uint64_t unixUsUtc)
{
    ULARGE_INTEGER u{};
    u.QuadPart = unixUsUtc * 10ULL + kFileTimeEpochOffset;
    FILETIME ftUtc{};
    ftUtc.dwLowDateTime = u.LowPart;
    ftUtc.dwHighDateTime = u.HighPart;
    FILETIME ftLocal{};
    SYSTEMTIME st{};
    if (!FileTimeToLocalFileTime(&ftUtc, &ftLocal) || !FileTimeToSystemTime(&ftLocal, &st))
        return "?";
    u.LowPart = ftLocal.dwLowDateTime;
    u.HighPart = ftLocal.dwHighDateTime;
    const auto usInSec = static_cast<unsigned>(u.QuadPart % 10'000'000ULL / 10ULL);
    std::ostringstream os;
    os << std::setfill('0') << st.wYear << '-' << std::setw(2) << st.wMonth << '-' << std::setw(2)
       << st.wDay << ' ' << std::setw(2) << st.wHour << ':' << std::setw(2) << st.wMinute << ':'
       << std::setw(2) << st.wSecond << '.' << std::setw(6) << usInSec;
    return os.str();
}
#else
struct QpcWallClock {
    Clock::time_point origin{};
    std::uint64_t unixUsOrigin{};

    void reset()
    {
        origin = Clock::now();
        unixUsOrigin = NowUnixUsUtc();
    }

    std::uint64_t nowUnixUs() const
    {
        const auto deltaUs =
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - origin).count();
        return unixUsOrigin + static_cast<std::uint64_t>(deltaUs);
    }
};

std::uint64_t NowUnixUsUtc()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

std::string FormatUnixUsLocal(std::uint64_t unixUsUtc)
{
    const auto sec = static_cast<std::time_t>(unixUsUtc / 1'000'000ULL);
    const auto frac = static_cast<unsigned>(unixUsUtc % 1'000'000ULL);
    std::tm tm{};
    localtime_r(&sec, &tm);
    std::ostringstream os;
    os << std::put_time(&tm, "%Y-%m-%d %H:%M:%S") << '.' << std::setfill('0') << std::setw(6) << frac;
    return os.str();
}
#endif

void AppendJsonEscaped(std::ostringstream& out, const std::string& s)
{
    for (unsigned char c : s) {
        if (c == 0)
            continue;
        switch (c) {
        case '"':
            out << "\\\"";
            break;
        case '\\':
            out << "\\\\";
            break;
        case '\n':
            out << "\\n";
            break;
        case '\r':
            out << "\\r";
            break;
        case '\t':
            out << "\\t";
            break;
        case '\b':
            out << "\\b";
            break;
        case '\f':
            out << "\\f";
            break;
        default:
            if (c < 0x20) {
                out << "\\u" << std::hex << std::uppercase << std::setw(4) << std::setfill('0')
                    << static_cast<int>(c) << std::dec;
            } else {
                out << static_cast<char>(c);
            }
            break;
        }
    }
}

void AppendDataWiresReport(std::ostringstream& report, const FlowDocument& doc, const PortOutputStore& portOutputs)
{
    report << ",\"dataWires\":[";
    bool first = true;
    for (const auto& e : doc.edges) {
        if (!IsDataEdge(e))
            continue;
        const std::string fromKey = e.fromPort.empty() ? "pointsJson" : e.fromPort;
        const PortPayload* payload = ResolvePortPayload(portOutputs, e.from, fromKey);
        if (!first)
            report << ",";
        first = false;
        report << "{\"from\":\"" << e.from << "\",\"to\":\"" << e.to << "\",\"fromPort\":\""
               << e.fromPort << "\",\"toPort\":\"" << e.toPort << "\"";
        if (payload && payload->IsPointSeries()) {
            report << ",\"pointRef\":\"" << PointSeriesRef(e.from, fromKey) << "\"";
        } else if (payload && payload->kind == PortPayload::Kind::JsonText && !payload->jsonText.empty()) {
            report << ",\"value\":\"";
            AppendJsonEscaped(report, payload->jsonText);
            report << "\"";
        } else {
            report << ",\"value\":\"\"";
        }
        report << "}";
    }
    report << "]";
}

void AppendStepOutputs(std::ostringstream& stepObj, const PortOutputStore& portOutputs, const std::string& nodeId)
{
    const auto it = portOutputs.find(nodeId);
    if (it == portOutputs.end() || it->second.empty())
        return;
    stepObj << ",\"outputs\":{";
    bool firstOut = true;
    for (const auto& p : it->second) {
        if (!firstOut)
            stepObj << ",";
        firstOut = false;
        if (p.second.IsPointSeries()) {
            stepObj << "\"pointRef\":\"" << PointSeriesRef(nodeId, p.first) << "\"";
            continue;
        }
        if (p.second.kind == PortPayload::Kind::JsonText) {
            stepObj << "\"" << p.first << "\":\"";
            AppendJsonEscaped(stepObj, p.second.jsonText);
            stepObj << "\"";
        }
    }
    stepObj << "}";
}

void AppendNodePortOutputs(std::ostringstream& report, const PortOutputStore& portOutputs)
{
    report << ",\"nodePortOutputs\":[";
    bool firstNode = true;
    for (const auto& nodeEntry : portOutputs) {
        if (nodeEntry.second.empty())
            continue;
        if (!firstNode)
            report << ",";
        firstNode = false;
        report << "{\"id\":\"" << nodeEntry.first << "\",\"ports\":{";
        bool firstPort = true;
        for (const auto& port : nodeEntry.second) {
            if (!firstPort)
                report << ",";
            firstPort = false;
            if (port.second.IsPointSeries()) {
                report << "\"" << port.first << "\":{\"pointRef\":\"" << PointSeriesRef(nodeEntry.first, port.first)
                       << "\"}";
                continue;
            }
            if (port.second.kind == PortPayload::Kind::JsonText) {
                report << "\"" << port.first << "\":\"";
                AppendJsonEscaped(report, port.second.jsonText);
                report << "\"";
            }
        }
        report << "}}";
    }
    report << "]";
}

void AppendPointSeriesCatalog(std::ostringstream& report, const PortOutputStore& portOutputs)
{
    report << ",\"pointSeries\":[";
    bool first = true;
    for (const auto& nodeEntry : portOutputs) {
        for (const auto& port : nodeEntry.second) {
            if (!port.second.IsPointSeries())
                continue;
            if (!first)
                report << ",";
            first = false;
            const auto ref = PointSeriesRef(nodeEntry.first, port.first);
            report << "{\"id\":\"" << ref << "\",\"rows\":"
                   << SerializePoints(port.second.PointSeries()->rows) << "}";
        }
    }
    report << "]";
}

void FinishRunReport(std::ostringstream& report, const FlowDocument& doc, const PortOutputStore& portOutputs,
    std::string& dest)
{
    report << "]";
    AppendDataWiresReport(report, doc, portOutputs);
    AppendPointSeriesCatalog(report, portOutputs);
    AppendNodePortOutputs(report, portOutputs);
    report << "}";
    dest = report.str();
}

void RecordOutputs(const FlowNode& node, int rc, PortOutputStore& portOutputs, const MotionBoard& board,
    const std::map<std::string, std::string>* flowVars)
{
    if (rc != 0)
        return;
    auto& outs = portOutputs[node.id];
    if (node.type == "Motion.Connect")
        outs["session"] = PortPayload::FromJson(board.LastMessage());
    else if (node.type == "Motion.DispatchPath" || node.type == "Motion.DispatchPathBuffer")
        outs["result"] = PortPayload::FromJson(board.LastMessage());
    else if (node.type == "Motion.ReadAxes")
        outs["axisDataJson"] = PortPayload::FromJson(board.LastAxisDataJson());
    else if (node.type == "Motion.ReadDigitalIn")
        outs["bitsJson"] = PortPayload::FromJson(board.LastDataJson());
    else if (node.type == "Motion.ReadAlarm")
        outs["alarmJson"] = PortPayload::FromJson(board.LastDataJson());
    else if (node.type == "Motion.ReadLimits" || node.type == "Motion.SetLimits")
        outs["limitsJson"] = PortPayload::FromJson(board.LastDataJson());
    else if (node.type == "Traj.PathMetrics")
        outs["metricsJson"] = PortPayload::FromJson(board.LastDataJson());
    else if (node.type.rfind("Data.", 0) == 0 || node.type.rfind("Traj.", 0) == 0) {
        if (auto ps = board.LastPointSeries())
            outs["pointsJson"] = PortPayload::FromPoints(ps);
        else if (!board.LastDataJson().empty()) {
        std::vector<std::vector<double>> rows;
        std::string perr;
        if (ParsePointsJson(board.LastDataJson(), rows, perr))
            outs["pointsJson"] = PortPayload::FromPointsCopy(rows);
        else
            outs["pointsJson"] = PortPayload::FromJson(board.LastDataJson());
        }
    } else if (node.type == "Flow.SetVariable" && flowVars) {
        auto name = node.params.find("name");
        if (name != node.params.end()) {
            auto v = flowVars->find(name->second);
            if (v != flowVars->end())
                outs["value"] = PortPayload::FromJson(v->second);
        }
    } else if (node.type == "Flow.Branch")
        outs["branch"] = PortPayload::FromJson(board.LastMessage());
}

bool ExecSuccessorActive(const FlowEdge& e, const std::map<std::string, FlowNode>& nodeMap,
    const std::unordered_map<std::string, bool>& branchTaken)
{
    auto fromIt = nodeMap.find(e.from);
    if (fromIt == nodeMap.end() || fromIt->second.type != "Flow.Branch")
        return true;
    auto bt = branchTaken.find(e.from);
    if (bt == branchTaken.end())
        return true;
    const bool taken = bt->second;
    const std::string port = e.fromPort.empty() ? "execOut" : e.fromPort;
    if (port == "execOutTrue" || port == "execTrue")
        return taken;
    if (port == "execOutFalse" || port == "execFalse")
        return !taken;
    return taken;
}

} // namespace

int FlowEngine::LoadFromJson(const std::string& jsonUtf8)
{
    lastError_.clear();
    reportJson_.clear();
    std::string err;
    if (!ParseFlowJson(jsonUtf8, doc_, err)) {
        lastError_ = err;
        return 1;
    }
    if (doc_.nodes.empty()) {
        lastError_ = "flow has no nodes";
        return 2;
    }
    return 0;
}

std::vector<std::string> FlowEngine::ExecutionOrder(std::string& err) const
{
    std::unordered_map<std::string, const FlowNode*> byId;
    for (const auto& n : doc_.nodes)
        byId[n.id] = &n;

    std::unordered_map<std::string, int> indeg;
    std::unordered_map<std::string, std::vector<std::string>> adj;
    for (const auto& n : doc_.nodes)
        indeg[n.id] = 0;

    for (const auto& e : doc_.edges) {
        if (!IsExecEdge(e))
            continue;
        if (!byId.count(e.from) || !byId.count(e.to)) {
            err = "edge references unknown node";
            return {};
        }
        adj[e.from].push_back(e.to);
        indeg[e.to]++;
    }

    std::queue<std::string> q;
    for (const auto& n : doc_.nodes) {
        if (indeg[n.id] == 0)
            q.push(n.id);
    }

    std::vector<std::string> order;
    while (!q.empty()) {
        auto id = q.front();
        q.pop();
        order.push_back(id);
        for (const auto& to : adj[id]) {
            if (--indeg[to] == 0)
                q.push(to);
        }
    }

    if (order.size() != doc_.nodes.size()) {
        err = "flow graph has a cycle or disconnected nodes; use a linear edge chain";
        for (const auto& n : doc_.nodes) {
            bool found = false;
            for (const auto& id : order) {
                if (id == n.id) {
                    found = true;
                    break;
                }
            }
            if (!found)
                order.push_back(n.id);
        }
    }
    return order;
}

namespace {

std::string TruncForLog(const std::string& s, const std::size_t maxLen = 240)
{
    if (s.size() <= maxLen)
        return s;
    return s.substr(0, maxLen) + "…";
}

} // namespace

MotionFlowRunReport FlowEngine::Run(FlowRunControl* control)
{
    MotionFlowRunReport rr{};
    rr.totalNodes = static_cast<int>(doc_.nodes.size());
    NativeAppLogInfo("FlowEngine",
        "run begin nodes=" + std::to_string(doc_.nodes.size()) + " execEdges=" +
            std::to_string(std::count_if(doc_.edges.begin(), doc_.edges.end(),
                [](const FlowEdge& e) { return IsExecEdge(e); })));
    if (control)
        control->BeginRun();

    std::unordered_map<std::string, int> execIndeg;
    for (const auto& n : doc_.nodes)
        execIndeg[n.id] = 0;

    for (const auto& e : doc_.edges) {
        if (!IsExecEdge(e))
            continue;
        execIndeg[e.to]++;
    }

    std::map<std::string, FlowNode> nodeMap;
    for (const auto& n : doc_.nodes)
        nodeMap[n.id] = n;

    std::map<std::string, std::string> flowVars;
    std::unordered_map<std::string, bool> branchTaken;
    FlowOperatorContext opCtx{};
    opCtx.flowVars = &flowVars;
    opCtx.branchTaken = &branchTaken;
    opCtx.flowGlobals = &doc_.globals;

    std::ostringstream report;
    report << "{\"steps\":[";
    bool first = true;
    PortOutputStore portOutputs;
    std::unordered_set<std::string> done;
    const int total = static_cast<int>(doc_.nodes.size());

    QpcWallClock wallClock;
    wallClock.reset();
    std::mutex runMu;
    std::atomic<bool> flowActive{true};
    FlowRunScope runScope(control, &flowActive);

    /** refreshMs&gt;0 的 ReadAxes 在整条流程开始时即后台采样，避免排在 Dispatch 之后只能采到终点。 */
    std::map<std::string, std::shared_ptr<ReadAxesStreamingSession>> readAxesMonitors;
    for (const auto& n : doc_.nodes) {
        if (IsReadAxesStreamingMonitor(n)) {
            auto session = std::make_shared<ReadAxesStreamingSession>();
            StartReadAxesStreamingMonitor(n, SharedMotionBoard(), flowActive, *session);
            readAxesMonitors[n.id] = session;
        }
    }

    struct PendingReadAxesStep {
        std::string id;
        FlowNode node;
        std::uint64_t startEpochUs = 0;
        std::string startStr;
#ifdef _WIN32
        LARGE_INTEGER qpcStart{};
#endif
#ifndef _WIN32
        std::chrono::steady_clock::time_point tickStart{};
#endif
        std::shared_ptr<ReadAxesStreamingSession> session;
    };
    std::vector<PendingReadAxesStep> pendingReadAxes;
    std::mutex pendingReadAxesMu;

    auto finalizeReadAxesStreaming = [&]() {
        flowActive.store(false, std::memory_order_release);
        for (auto& kv : readAxesMonitors) {
            if (kv.second)
                kv.second->Join();
        }
        readAxesMonitors.clear();
        std::vector<PendingReadAxesStep> pending;
        {
            std::lock_guard<std::mutex> lock(pendingReadAxesMu);
            pending = std::move(pendingReadAxes);
            pendingReadAxes.clear();
        }
        for (auto& item : pending) {
            const int rc = item.session ? item.session->rc : 0;
            const std::string opErr = item.session ? item.session->err : std::string{};
#ifdef _WIN32
            LARGE_INTEGER qpcEnd{};
            QueryPerformanceCounter(&qpcEnd);
            const std::int64_t durationNs =
                QpcWallClock::elapsedNs(item.qpcStart, qpcEnd, wallClock.freq);
#else
            const auto tickEnd = std::chrono::steady_clock::now();
            const std::int64_t durationNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                              tickEnd - item.tickStart)
                                              .count();
#endif
            const std::uint64_t endEpochUs = wallClock.nowUnixUs();
            const auto durationUs = durationNs / 1000;
            const auto durationMs = durationUs / 1000;
            const std::string endStr = FormatUnixUsLocal(endEpochUs);
            const std::string stepMsg =
                rc == 0
                    ? (item.session && !item.session->stepMessage.empty()
                          ? item.session->stepMessage
                          : SharedMotionBoard().LastMessage())
                    : opErr;
            std::lock_guard<std::mutex> guard(runMu);
            RecordOutputs(item.node, rc, portOutputs, SharedMotionBoard(), &flowVars);
            rr.executedNodes++;
            if (!first)
                report << ",";
            first = false;
            std::ostringstream stepObj;
            stepObj << "{\"id\":\"" << item.id << "\",\"type\":\"" << item.node.type << "\",\"rc\":" << rc;
            stepObj << ",\"startEpochUs\":" << item.startEpochUs << ",\"endEpochUs\":" << endEpochUs
                    << ",\"startTime\":\"" << item.startStr << "\",\"endTime\":\"" << endStr << "\""
                    << ",\"durationNs\":" << durationNs << ",\"durationUs\":" << durationUs
                    << ",\"durationMs\":" << durationMs << ",\"message\":\"";
            AppendJsonEscaped(stepObj, stepMsg);
            stepObj << "\"}";
            const std::string stepJson = stepObj.str();
            report << stepJson;
            if (stepLog_)
                stepLog_(stepJson);
            if (rc != 0 && rr.lastError.empty())
                rr.lastError = opErr.empty() ? SharedMotionBoard().LastMessage() : opErr;
        }
    };

    auto userStopped = [&]() -> bool { return FlowRunScope::ShouldAbort(); };

    /** 分支未选中的执行支路：标记完成并向下释放 indeg，避免 unsatisfied join。 */
    auto skipExecSubtree = [&](const std::string& start) {
        std::deque<std::string> q;
        q.push_back(start);
        while (!q.empty()) {
            const std::string id = q.front();
            q.pop_front();
            if (done.count(id))
                continue;
            done.insert(id);
            execIndeg[id] = 0;
            for (const auto& e : doc_.edges) {
                if (!IsExecEdge(e) || e.from != id)
                    continue;
                if (--execIndeg[e.to] == 0)
                    q.push_back(e.to);
            }
        }
    };

    auto isUserStopRc = [](int rc) -> bool {
        return rc == FlowRunScope::kUserStoppedRc || rc == -901;
    };

    auto executeOne = [&](const std::string& id) -> int {
        if (userStopped())
            return FlowRunScope::kUserStoppedRc;
        auto& node = nodeMap[id];
        std::map<std::string, PortPayload> wiredForNode;
        {
            std::lock_guard<std::mutex> guard(runMu);
            ApplyDataInputs(doc_, id, portOutputs, wiredForNode);
        }
        opCtx.wiredInputs = wiredForNode.empty() ? nullptr : &wiredForNode;
        if (userStopped())
            return FlowRunScope::kUserStoppedRc;
        std::string opErr;
#ifdef _WIN32
        LARGE_INTEGER qpcStart{}, qpcEnd{};
        QueryPerformanceCounter(&qpcStart);
#endif
        const std::uint64_t startEpochUs = wallClock.nowUnixUs();
        const std::string startStr = FormatUnixUsLocal(startEpochUs);
        if (stepLog_) {
            std::ostringstream pre;
            pre << "{\"event\":\"start\",\"id\":\"" << id << "\",\"type\":\"" << node.type
                << "\",\"startEpochUs\":" << startEpochUs << ",\"startTime\":\"" << startStr
                << "\"}";
            stepLog_(pre.str());
        }
#ifndef _WIN32
        const auto tickStart = Clock::now();
#endif
        SharedMotionBoard().SetLastPointSeries(nullptr);
        SharedMotionBoard().SetLastDataJson({});
        NativeAppLogInfo("FlowEngine", "step begin id=" + id + " type=" + node.type);
        if (IsReadAxesStreamingMonitor(node)) {
            NativeAppLogInfo("FlowEngine", "step defer streaming ReadAxes id=" + id);
            std::shared_ptr<ReadAxesStreamingSession> session;
            auto monIt = readAxesMonitors.find(id);
            if (monIt != readAxesMonitors.end())
                session = monIt->second;
            if (!session) {
                session = std::make_shared<ReadAxesStreamingSession>();
                StartReadAxesStreamingMonitor(node, SharedMotionBoard(), flowActive, *session);
                readAxesMonitors[id] = session;
            }
            PendingReadAxesStep pending;
            pending.id = id;
            pending.node = node;
            pending.startEpochUs = startEpochUs;
            pending.startStr = startStr;
#ifdef _WIN32
            pending.qpcStart = qpcStart;
#else
            pending.tickStart = tickStart;
#endif
            pending.session = std::move(session);
            {
                std::lock_guard<std::mutex> lock(pendingReadAxesMu);
                pendingReadAxes.push_back(std::move(pending));
            }
            return 0;
        }
        int rc = ExecuteMotionOperator(node.type, node, SharedMotionBoard(), opErr, &opCtx);
#ifdef _WIN32
        QueryPerformanceCounter(&qpcEnd);
        const std::int64_t durationNs =
            QpcWallClock::elapsedNs(qpcStart, qpcEnd, wallClock.freq);
#else
        const auto tickEnd = Clock::now();
        const std::int64_t durationNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                              tickEnd - tickStart)
                                              .count();
#endif
        const std::uint64_t endEpochUs = wallClock.nowUnixUs();
        const auto durationUs = durationNs / 1000;
        const auto durationMs = durationUs / 1000;
        {
            std::ostringstream stepDiag;
            stepDiag << "step end id=" << id << " type=" << node.type << " rc=" << rc
                     << " durationMs=" << durationMs << " msg=" << TruncForLog(
                            rc == 0 ? SharedMotionBoard().LastMessage() : opErr);
            NativeAppLogInfo("FlowEngine", stepDiag.str());
        }
        const std::string endStr = FormatUnixUsLocal(endEpochUs);
        std::string stepMsg = rc == 0 ? SharedMotionBoard().LastMessage() : opErr;
        if (isUserStopRc(rc))
            stepMsg = "flow stopped by user";
        {
            std::lock_guard<std::mutex> guard(runMu);
            RecordOutputs(node, rc, portOutputs, SharedMotionBoard(), &flowVars);
            rr.executedNodes++;
            if (!first)
                report << ",";
            first = false;
            std::ostringstream stepObj;
            stepObj << "{\"id\":\"" << id << "\",\"type\":\"" << node.type << "\",\"rc\":" << rc;
            stepObj << ",\"startEpochUs\":" << startEpochUs << ",\"endEpochUs\":" << endEpochUs
                    << ",\"startTime\":\"" << startStr << "\",\"endTime\":\"" << endStr << "\""
                    << ",\"durationNs\":" << durationNs << ",\"durationUs\":" << durationUs
                    << ",\"durationMs\":" << durationMs << ",\"message\":\"";
            AppendJsonEscaped(stepObj, stepMsg);
            stepObj << "\"}";
            const std::string stepJson = stepObj.str();
            report << stepJson;
            if (stepLog_)
                stepLog_(stepJson);
            if (rc != 0)
                rr.lastError = opErr.empty() ? SharedMotionBoard().LastMessage() : opErr;
        }
        return rc;
    };

    while (static_cast<int>(done.size()) < total) {
        if (control && !control->WaitWhilePausedOrUntilStopped()) {
            rr.stoppedByUser = true;
            rr.lastError = "flow stopped by user";
            break;
        }
        std::vector<std::string> wave;
        for (const auto& n : doc_.nodes) {
            if (done.count(n.id))
                continue;
            if (execIndeg[n.id] == 0)
                wave.push_back(n.id);
        }
        if (wave.empty()) {
            std::ostringstream diag;
            diag << "exec graph has a cycle or unsatisfied join; stuck:";
            for (const auto& n : doc_.nodes) {
                if (done.count(n.id))
                    continue;
                diag << " [" << n.id << " " << n.type << " execIndeg=" << execIndeg[n.id]
                     << " waitOn={";
                bool firstWait = true;
                for (const auto& e : doc_.edges) {
                    if (!IsExecEdge(e) || e.to != n.id)
                        continue;
                    if (done.count(e.from))
                        continue;
                    if (!firstWait)
                        diag << ",";
                    firstWait = false;
                    diag << e.from;
                    auto fit = nodeMap.find(e.from);
                    if (fit != nodeMap.end() && fit->second.type == "Flow.Branch" &&
                        !ExecSuccessorActive(e, nodeMap, branchTaken))
                        diag << "(branch-off)";
                }
                diag << "}]";
            }
            diag << " hint: merge needs every exec predecessor; unused Branch arm must have no nodes; "
                    "data wires (stopIn/pointsJson) must be kind=data not exec";
            rr.lastError = diag.str();
            lastError_ = rr.lastError;
            finalizeReadAxesStreaming();
            FinishRunReport(report, doc_, portOutputs, reportJson_);
            rr.reportJson = reportJson_;
            return rr;
        }

        std::vector<std::future<int>> futures;
        futures.reserve(wave.size());
        for (const auto& id : wave)
            futures.push_back(std::async(std::launch::async, [&, id]() { return executeOne(id); }));

        int waveRc = 0;
        bool stoppedWave = false;
        for (size_t i = 0; i < wave.size(); ++i) {
            const int rc = futures[i].get();
            done.insert(wave[i]);
            if (isUserStopRc(rc)) {
                stoppedWave = true;
                if (waveRc == 0)
                    waveRc = rc;
            } else if (rc != 0 && waveRc == 0)
                waveRc = rc;
            for (const auto& e : doc_.edges) {
                if (!IsExecEdge(e) || e.from != wave[i])
                    continue;
                if (!ExecSuccessorActive(e, nodeMap, branchTaken)) {
                    skipExecSubtree(e.to);
                    continue;
                }
                execIndeg[e.to]--;
            }
        }
        if (stoppedWave || userStopped()) {
            rr.stoppedByUser = true;
            if (rr.lastError.empty())
                rr.lastError = "flow stopped by user";
            break;
        }
        if (waveRc != 0) {
            lastError_ = rr.lastError;
            finalizeReadAxesStreaming();
            FinishRunReport(report, doc_, portOutputs, reportJson_);
            rr.reportJson = reportJson_;
            NativeAppLogWarn("FlowEngine",
                "run failed waveRc=" + std::to_string(waveRc) + " err=" + TruncForLog(rr.lastError) +
                    " reportChars=" + std::to_string(rr.reportJson.size()));
            return rr;
        }
    }

    finalizeReadAxesStreaming();
    if (rr.stoppedByUser) {
        if (control && control->ShouldStopMotion())
            SharedMotionBoard().Stop(-1, false);
        lastError_ = rr.lastError;
        FinishRunReport(report, doc_, portOutputs, reportJson_);
        rr.reportJson = reportJson_;
        return rr;
    }
    rr.success = true;
    FinishRunReport(report, doc_, portOutputs, reportJson_);
    rr.reportJson = reportJson_;
    lastError_.clear();
    NativeAppLogInfo("FlowEngine",
        "run success executed=" + std::to_string(rr.executedNodes) + "/" + std::to_string(rr.totalNodes) +
            " reportChars=" + std::to_string(rr.reportJson.size()));
    return rr;
}

MotionBoard& FlowEngine::Board()
{
    return SharedMotionBoard();
}