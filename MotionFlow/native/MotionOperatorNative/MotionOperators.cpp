#include "MotionOperators.h"

#include <cctype>
#include "FlowRunScope.h"
#include "NativeAppLog.h"
#include "ReadAxesHistory.h"

#include "MonitorLink.h"
#include "RtsysSimulator.h"
#include "TrajOperators.h"
#include "PortPayload.h"
#include "DispatchSegmentLog.h"
#include "TcpOffsetKinematics.h"
#include "MotionAppConfig.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <optional>
#include <sstream>
#include <thread>

namespace {

void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

std::string Param(const FlowNode& n, const char* key, const std::string& def = {})
{
    auto it = n.params.find(key);
    return it == n.params.end() ? def : it->second;
}

int ParseInt(const std::string& s, int def)
{
    if (s.empty())
        return def;
    try {
        return std::stoi(s);
    } catch (...) {
        return def;
    }
}

double ParseDouble(const std::string& s, double def)
{
    if (s.empty())
        return def;
    try {
        return std::stod(s);
    } catch (...) {
        return def;
    }
}

std::optional<int> ParseOptionalInt(const std::string& s)
{
    if (s.empty())
        return std::nullopt;
    return ParseInt(s, -1);
}

std::optional<double> ParseOptionalDouble(const std::string& s)
{
    if (s.empty())
        return std::nullopt;
    return ParseDouble(s, 0.0);
}

/** 空参数 → -1（ZAux/Monitor 省略）；否则写入 float 值。 */
float AxisParamOmitOr(const std::string& s)
{
    const auto v = ParseOptionalDouble(s);
    return v ? static_cast<float>(*v) : -1.f;
}

bool ParseBool(const std::string& s, bool def)
{
    if (s == "true" || s == "1")
        return true;
    if (s == "false" || s == "0")
        return false;
    return def;
}

bool IsDefaultToolOffsetJson(const std::string& s);

bool TryLoadTcpPathKin(const FlowOperatorContext* ctx, const FlowNode& node, bool& useTcp,
    TcpOffsetKinematics4& kin, std::string& err)
{
    const std::string upl = Param(node, "useTcpPathLength");
    const std::string speedSpace = Param(node, "speedSpace");
    useTcp = false;
    if (!upl.empty()) {
        useTcp = ParseBool(upl, false);
    } else if (!speedSpace.empty()) {
        std::string ss = speedSpace;
        for (char& c : ss)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ss == "tcp" || ss == "tip" || ss == "endeffector")
            useTcp = true;
        else if (ss == "joint" || ss == "axis" || ss == "synth")
            useTcp = false;
        else {
            err = "speedSpace must be tcp|joint (or use useTcpPathLength true/false)";
            return false;
        }
    } else {
        const std::string tj = FlowGlobalOrNodeParam(ctx, node, "toolOffsetJson", "[0,0,0]");
        useTcp = !IsDefaultToolOffsetJson(tj);
    }
    if (!useTcp)
        return true;
    return LoadTcpKinFromFlow(ctx, node, kin, err);
}

std::string ResolveValue(const std::string& raw, const std::map<std::string, std::string>* flowVars)
{
    if (raw.size() > 1 && raw[0] == '$' && flowVars) {
        auto it = flowVars->find(raw.substr(1));
        if (it != flowVars->end())
            return it->second;
    }
    return raw;
}

bool CompareValues(const std::string& left, const std::string& op, const std::string& right)
{
    const double a = ParseDouble(left, 0);
    const double b = ParseDouble(right, 0);
    const bool numeric = left.find_first_not_of("0123456789.-") == std::string::npos &&
                         right.find_first_not_of("0123456789.-") == std::string::npos;
    if (op == "eq")
        return numeric ? std::abs(a - b) < 1e-9 : left == right;
    if (op == "ne")
        return numeric ? std::abs(a - b) >= 1e-9 : left != right;
    if (op == "gt")
        return a > b;
    if (op == "lt")
        return a < b;
    if (op == "ge")
        return a >= b;
    if (op == "le")
        return a <= b;
    return false;
}

int Fail(MotionBoard& board, std::string& err, const std::string& msg, int rc)
{
    err = msg;
    return rc;
}

bool IsDefaultToolOffsetJson(const std::string& s)
{
    std::string t = s;
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    t.erase(t.begin(), std::find_if(t.begin(), t.end(), notSpace));
    t.erase(std::find_if(t.rbegin(), t.rend(), notSpace).base(), t.end());
    return t.empty() || t == "[0,0,0]";
}

bool FlowParamOverridesApp(const char* key, const std::string& value)
{
    if (strcmp(key, "toolOffsetJson") == 0)
        return !IsDefaultToolOffsetJson(value);
    return !value.empty();
}

} // namespace

bool FindParamIgnoreCase(const std::map<std::string, std::string>& m, const char* key, std::string& out)
{
    if (!key)
        return false;
    auto it = m.find(key);
    if (it != m.end()) {
        out = it->second;
        return true;
    }
    for (const auto& kv : m) {
        if (_stricmp(kv.first.c_str(), key) == 0) {
            out = kv.second;
            return true;
        }
    }
    return false;
}

std::string FlowGlobalOrNodeParam(const FlowOperatorContext* ctx, const FlowNode& node, const char* key,
    const std::string& def)
{
    const auto& app = MotionAppConfig::Instance();
    std::string fromApp = def;
    // 刀尖偏置、旋转轴、旋转方向只认 PlatformConfig（motion.toolOffsetJson / rotAxis / rotAbout）。
    if (strcmp(key, "toolOffsetJson") == 0) {
        app.ToolOffsetJson(fromApp);
        return fromApp;
    }
    if (strcmp(key, "rotAxis") == 0)
        return std::to_string(app.ToolRotAxis());
    if (strcmp(key, "rotAbout") == 0) {
        app.ToolRotAbout(fromApp);
        return fromApp;
    }

    std::string found;
    if (ctx && ctx->flowGlobals && FindParamIgnoreCase(*ctx->flowGlobals, key, found) &&
        FlowParamOverridesApp(key, found))
        return found;
    if (FindParamIgnoreCase(node.params, key, found) && FlowParamOverridesApp(key, found))
        return found;
    return fromApp;
}

bool LoadTcpKinFromFlow(const FlowOperatorContext* ctx, const FlowNode& node, TcpOffsetKinematics4& kin,
    std::string& err)
{
    kin.rotAxis = ParseInt(FlowGlobalOrNodeParam(ctx, node, "rotAxis", "3"), 3);
    const std::string ra = FlowGlobalOrNodeParam(ctx, node, "rotAbout", "Z");
    kin.rotAbout = ra.empty() ? 'Z' : static_cast<char>(std::toupper(static_cast<unsigned char>(ra[0])));
    if (!ParseOffsetJson(FlowGlobalOrNodeParam(ctx, node, "toolOffsetJson", "[0,0,0]"), kin.offsetX, kin.offsetY,
            kin.offsetZ)) {
        err = "invalid toolOffsetJson (motion config)";
        return false;
    }
    return true;
}

bool IsReadAxesStreamingMonitor(const FlowNode& node)
{
    if (node.type != "Motion.ReadAxes")
        return false;
    return ParseInt(Param(node, "refreshMs"), 0) > 0;
}

void ReadAxesStreamingSession::Join()
{
    if (worker.joinable())
        worker.join();
}

void StartReadAxesStreamingMonitor(const FlowNode& node, MotionBoard& board, std::atomic<bool>& flowActive,
    ReadAxesStreamingSession& session)
{
    session.rc = 0;
    session.err.clear();
    session.stepMessage.clear();
    int maxTrailParam = ParseInt(Param(node, "maxTrailPoses"), 20000);
    if (maxTrailParam < 0)
        maxTrailParam = 0;
    const std::size_t maxTrailPoses = static_cast<std::size_t>(maxTrailParam);
    int refreshForReset = ParseInt(Param(node, "refreshMs"), 0);
    if (refreshForReset < 1)
        refreshForReset = 1;
    ReadAxesHistory_Reset(node.id, maxTrailPoses, refreshForReset);
    const std::string nodeId = node.id;
    session.worker = std::thread([&board, &flowActive, node, nodeId, &session]() {
        NativeAppLogInfo("ReadAxes",
            "monitor thread begin id=" + nodeId + " refreshMs=" + Param(node, "refreshMs", "0") +
                " maxTrailPoses=" + Param(node, "maxTrailPoses", "20000"));
        const int axisCount = ParseInt(Param(node, "axisCount"), 4);
        const bool includeVelocity = ParseBool(Param(node, "includeVelocity"), false);
        const std::string positionSource = Param(node, "positionSource", "mpos");
        int refreshMs = ParseInt(Param(node, "refreshMs"), 0);
        if (refreshMs < 1)
            refreshMs = 1;
        const int maxMonitorMs = ParseInt(Param(node, "maxMonitorMs"), 600000);
        const int stopInBit = ParseInt(Param(node, "stopInBit"), -1);
        const int stopInExpected = ParseBool(Param(node, "stopInExpected"), true) ? 1 : 0;
        unsigned previousSequence = 0;
        int samples = 0;
        int consecutiveErrors = 0;
        bool stoppedByDi = false;
        const auto t0 = std::chrono::steady_clock::now();
        const auto period = std::chrono::milliseconds(refreshMs);
        auto nextTick = std::chrono::steady_clock::now();
        while (flowActive.load(std::memory_order_acquire)) {
            nextTick += period;
            std::string axisJson;
            std::vector<double> pos(static_cast<size_t>(axisCount), 0.0);
            double velocity[32]{};
            unsigned sequence = 0;
            const int rc = board.ReadAxesMonitorPoll(axisCount, includeVelocity, positionSource, axisJson,
                pos.data(), includeVelocity ? velocity : nullptr, &sequence);
            if (rc != 0) {
                // 流程刚开始时 Connect 尚未执行，不得因未连接永久退出（FlowEngine 会提前启动采集）。
                const bool retry = rc == 1 || rc == 14;
                if (retry && consecutiveErrors < 120000) {
                    ++consecutiveErrors;
                    std::this_thread::sleep_until(nextTick);
                    continue;
                }
                session.rc = rc;
                session.err = board.LastMessage();
                break;
            }
            consecutiveErrors = 0;
            // Repeated reads of one monitor snapshot are not new speed observations.
            if (!includeVelocity || sequence == 0 || sequence != previousSequence) {
                ReadAxesHistory_AppendSample(nodeId, axisCount, pos.data(), axisJson, includeVelocity ? velocity : nullptr);
                previousSequence = sequence;
                ++samples;
            }
            if (stopInBit >= 0) {
                int di = 0;
                const int diRc = board.ReadDigitalInBit(stopInBit, di);
                if (diRc == 0 && di == stopInExpected) {
                    stoppedByDi = true;
                    break;
                }
                if (diRc != 0 && diRc != 1) {
                    session.rc = diRc;
                    session.err = board.LastMessage();
                    break;
                }
            }
            const auto now = std::chrono::steady_clock::now();
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - t0).count();
            if (elapsed >= maxMonitorMs) {
                session.rc = 18;
                session.err = "axis monitor timeout";
                board.SetLastMessage("monitor timeout after " + std::to_string(samples) + " samples");
                break;
            }
            std::this_thread::sleep_until(nextTick);
        }
        if (session.rc == 0) {
            const auto elapsedMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
                    .count();
            const double hz = elapsedMs > 0 ? samples * 1000.0 / static_cast<double>(elapsedMs) : 0.0;
            std::ostringstream msg;
            msg << "monitor " << samples << " samples (~" << std::fixed << std::setprecision(1) << hz
                << " Hz avg, refreshMs=" << refreshMs << "; ZMotion/sim 网口逐轴读 MPOS，1ms 为间隔上限非保证)";
            if (stoppedByDi)
                msg << " stopped by DI IN" << stopInBit << "==" << stopInExpected;
            else
                msg << " until flow end";
            session.stepMessage = msg.str();
            board.SetLastMessage(session.stepMessage);
        }
        std::ostringstream endDiag;
        endDiag << "monitor thread end id=" << nodeId << " rc=" << session.rc << " samples=" << samples
                << " err=" << session.err;
        if (session.rc == 0)
            NativeAppLogInfo("ReadAxes", endDiag.str());
        else
            NativeAppLogWarn("ReadAxes", endDiag.str());
    });
}

int ExecuteMotionOperator(const std::string& type, const FlowNode& node, MotionBoard& board, std::string& err,
    FlowOperatorContext* ctx)
{
    auto* flowVars = ctx ? ctx->flowVars : nullptr;

    if (type == "Motion.Simulator.Start") {
        std::string msg;
        int rc = RtsysSimulator::Instance().Start(Param(node, "rtsysHome"), Param(node, "mode", "zsimu"),
            ParseInt(Param(node, "waitReadyMs"), 20000), Param(node, "endpoint", "127.0.0.1"), msg);
        board.SetLastMessage(msg);
        if (rc != 0)
            return Fail(board, err, msg, rc);
        return 0;
    }
    if (type == "Motion.Simulator.Stop") {
        std::string msg;
        int rc = RtsysSimulator::Instance().Stop(ParseBool(Param(node, "onlyIfStarted"), true), msg);
        board.SetLastMessage(msg);
        if (rc != 0)
            return Fail(board, err, msg, rc);
        return 0;
    }
    if (type == "Motion.Connect") {
        int rc = board.Connect(Param(node, "link", "simulator"), Param(node, "endpoint", "127.0.0.1"),
            ParseInt(Param(node, "timeoutMs"), 2000), ParseDouble(Param(node, "units"), 1000.0));
        if (rc != 0)
            return Fail(board, err, board.LastMessage(), rc);
        return 0;
    }
    if (type == "Motion.Disconnect") {
        int rc = board.Disconnect();
        if (rc != 0)
            return Fail(board, err, board.LastMessage(), rc);
        return 0;
    }
    if (type == "Motion.DispatchPath" || type == "Motion.DispatchPathSync" || type == "Motion.DispatchPathBuffer") {
        int axisCount = ParseInt(Param(node, "axisCount"), 4);
        double speed = ParseDouble(Param(node, "speed"), 100.0);
        const int speedAxisCount = ParseInt(Param(node, "speedAxisCount"), 0);
        const bool rotSeparateSp = ParseBool(Param(node, "rotSeparateSp"), false);
        const double pvtTickMs = ParseDouble(Param(node, "pvtTickMs"), 1.0);
        const std::string interpMode = Param(node, "interpMode", "line");
        std::vector<std::vector<double>> points;
        if (!ResolvePointsInput(node, ctx, points, err))
            return 10;
        bool useTcpPath = false;
        TcpOffsetKinematics4 tcpKin;
        if (!TryLoadTcpPathKin(ctx, node, useTcpPath, tcpKin, err))
            return 10;
        const TcpOffsetKinematics4* tcpPtr = useTcpPath ? &tcpKin : nullptr;
        const int rotAxis = ParseInt(FlowGlobalOrNodeParam(ctx, node, "rotAxis", "3"), 3);
        const bool unwrapRot = ParseBool(Param(node, "unwrapRotAxis"), true);
        const int rotaryUnwrapAxis = unwrapRot && rotAxis >= 0 && rotAxis < axisCount ? rotAxis : -1;
        const int logCmd = static_cast<int>(ParseDispatchLogMode(Param(node, "logCommands")));
        int rc = 0;
        if (type == "Motion.DispatchPathBuffer") {
            const bool append = ParseBool(Param(node, "append"), false);
            const std::string waitParam = Param(node, "waitComplete");
            const bool waitComplete = waitParam.empty() ? !append : ParseBool(waitParam, true);
            const int bufferId = ParseInt(Param(node, "bufferId"), 0);
            {
                std::ostringstream op;
                op << "operator node=" << node.id << " bufferId=" << bufferId << " points=" << points.size()
                   << " axes=" << axisCount << " speed=" << speed << " interp=" << interpMode
                   << " append=" << (append ? "true" : "false")
                   << " waitComplete=" << (waitComplete ? "true" : "false")
                   << " tcpPath=" << (useTcpPath ? "true" : "false");
                NativeAppLogInfo("DispatchBuffer", op.str());
            }
            rc = board.DispatchPathBuffer(bufferId, axisCount, speed, points, append, interpMode, waitComplete,
                speedAxisCount, tcpPtr, rotaryUnwrapAxis, logCmd, rotSeparateSp, pvtTickMs);
            if (rc != 0)
                NativeAppLogWarn("DispatchBuffer",
                    "operator node=" + node.id + " rc=" + std::to_string(rc) + " msg=" + board.LastMessage());
            else
                NativeAppLogInfo("DispatchBuffer",
                    "operator done node=" + node.id + " msg=" + board.LastMessage());
        } else {
            rc = board.DispatchPath(axisCount, speed, points, interpMode, speedAxisCount, tcpPtr, rotaryUnwrapAxis,
                logCmd, rotSeparateSp, pvtTickMs);
        }
        if (rc != 0)
            return Fail(board, err, board.LastMessage(), rc);
        return 0;
    }
    if (type == "Motion.ReadAxes") {
        const int axisCount = ParseInt(Param(node, "axisCount"), 4);
        const bool includeVelocity = ParseBool(Param(node, "includeVelocity"), false);
        const std::string positionSource = Param(node, "positionSource", "mpos");
        int refreshMs = ParseInt(Param(node, "refreshMs"), 0);
        if (refreshMs <= 0) {
            std::string axisJson;
            double velocity[32]{};
            int rc = board.ReadAxes(axisCount, includeVelocity, axisJson, positionSource, includeVelocity ? velocity : nullptr);
            if (rc != 0)
                return Fail(board, err, board.LastMessage(), rc);
            int maxTrailOneParam = ParseInt(Param(node, "maxTrailPoses"), 20000);
            if (maxTrailOneParam < 0)
                maxTrailOneParam = 0;
            const std::size_t maxTrailOne = static_cast<std::size_t>(maxTrailOneParam);
            ReadAxesHistory_Reset(node.id, maxTrailOne);
            std::vector<double> pos(static_cast<size_t>(axisCount), 0.0);
            board.CopyAxisPositions(axisCount, pos.data());
            ReadAxesHistory_AppendSample(node.id, axisCount, pos.data(), axisJson, includeVelocity ? velocity : nullptr);
            return 0;
        }
        err = "ReadAxes streaming is started by FlowEngine";
        return 2;
    }
    if (type == "Motion.MoveAbs") {
        int rc = board.MoveAbs(ParseInt(Param(node, "axis"), 0), ParseDouble(Param(node, "position"), 0),
            ParseDouble(Param(node, "speed"), 100));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.MoveRel") {
        int rc = board.MoveRel(ParseInt(Param(node, "axis"), 0), ParseDouble(Param(node, "delta"), 0),
            ParseDouble(Param(node, "speed"), 100));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.Jog") {
        int rc = board.Jog(ParseInt(Param(node, "axis"), 0), ParseInt(Param(node, "direction"), 1),
            ParseDouble(Param(node, "speed"), 50), ParseInt(Param(node, "maxMs"), 200));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.Stop") {
        int rc = board.Stop(ParseInt(Param(node, "axis"), -1), ParseBool(Param(node, "emergency"), false));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.Home") {
        int rc = board.Home(ParseInt(Param(node, "axis"), 0), ParseInt(Param(node, "mode"), 0),
            ParseDouble(Param(node, "speed"), 50));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.WaitDone") {
        int rc = board.WaitDone(ParseInt(Param(node, "axis"), -1), ParseInt(Param(node, "timeoutMs"), 30000));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.SetSpeed") {
        int rc = board.SetSpeed(ParseInt(Param(node, "axis"), 0), ParseDouble(Param(node, "speed"), 100),
            ParseDouble(Param(node, "accel"), 500));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.SetAxisParams") {
        const int axis = ParseInt(Param(node, "axis"), 0);
        const float speed = AxisParamOmitOr(Param(node, "speed"));
        const float accel = AxisParamOmitOr(Param(node, "accel"));
        const float decel = AxisParamOmitOr(Param(node, "decel"));
        const float units = AxisParamOmitOr(Param(node, "units"));
        int rc = board.SetAxisParams(axis, speed, accel, decel, units);
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.EnableAxis") {
        int rc = board.EnableAxis(ParseInt(Param(node, "axis"), 0), ParseBool(Param(node, "enable"), true));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.ReadDigitalIn") {
        std::string bits;
        int rc = board.ReadDigitalIn(ParseInt(Param(node, "bit"), 0), ParseInt(Param(node, "count"), 1), bits);
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.WriteDigitalOut") {
        int rc = board.WriteDigitalOut(ParseInt(Param(node, "bit"), 0), ParseInt(Param(node, "value"), 1));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.WaitEvent") {
        const std::string name = Param(node, "name");
        if (name.empty()) {
            err = "event name required";
            return 5;
        }
        const int timeoutMs = ParseInt(Param(node, "timeoutMs"), 5000);
        const std::string mode = Param(node, "mode", "pulse");
        const bool ackLatch = ParseBool(Param(node, "ackLatch"), false);
        std::string monErr;
        uint64_t fireUs = 0;
        const int rc = MonitorLink::WaitEvent(name, mode, timeoutMs, monErr, &fireUs);
        if (rc != 0)
            return Fail(board, err, monErr.empty() ? board.LastMessage() : monErr, rc);
        if (ackLatch) {
            PmonSnapshotView snap{};
            if (MonitorLink::ReadSnapshot(snap, monErr) == 0) {
                for (uint32_t i = 0; i < snap.eventCount; ++i) {
                    if (_stricmp(snap.events[i].name, name.c_str()) == 0) {
                        MonitorLink::AckEvent(static_cast<int>(i), monErr);
                        break;
                    }
                }
            }
        }
        board.SetLastMessage("event " + name + " ok @ " + std::to_string(fireUs) + "us");
        return 0;
    }
    if (type == "Motion.WaitDigitalIn") {
        const int timeoutMs = ParseInt(Param(node, "timeoutMs"), 5000);
        const std::string conditionsJson = Param(node, "conditionsJson");
        std::vector<std::pair<int, int>> conditions;
        if (!conditionsJson.empty() && conditionsJson != "[]") {
            std::vector<std::vector<double>> rows;
            if (!ParsePointsJson(conditionsJson, rows, err))
                return 10;
            for (const auto& row : rows) {
                if (row.size() < 2) {
                    err = "conditionsJson rows must be [bit, expected]";
                    return 10;
                }
                conditions.push_back({static_cast<int>(row[0]), row[1] != 0. ? 1 : 0});
            }
        } else {
            conditions.push_back({ParseInt(Param(node, "bit"), 0),
                ParseInt(Param(node, "expected"), 1) ? 1 : 0});
        }
        const int rc = board.WaitDigitalInConditions(conditions, Param(node, "match", "all"), timeoutMs);
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.PulseOut") {
        int rc = board.PulseOut(ParseInt(Param(node, "bit"), 0), ParseInt(Param(node, "pulseMs"), 100));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.ReadAlarm") {
        std::string alarm;
        int rc = board.ReadAlarm(ParseInt(Param(node, "axis"), -1), alarm);
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.ClearAlarm") {
        int rc = board.ClearAlarm(ParseInt(Param(node, "axis"), -1));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.ReadLimits") {
        std::string lim;
        int rc = board.ReadLimits(ParseInt(Param(node, "axis"), 0), lim);
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.SetLimits") {
        int rc = board.SetLimits(ParseInt(Param(node, "axis"), 0), ParseOptionalInt(Param(node, "fwdIn")),
            ParseOptionalInt(Param(node, "revIn")), ParseOptionalInt(Param(node, "datumIn")),
            ParseOptionalDouble(Param(node, "fsLimit")), ParseOptionalDouble(Param(node, "rsLimit")));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.CompareOut") {
        int rc = board.CompareOut(ParseInt(Param(node, "axis"), 0), ParseDouble(Param(node, "position"), 0),
            ParseInt(Param(node, "outBit"), 0));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.CamTable") {
        int rc = board.CamTable(ParseInt(Param(node, "masterAxis"), 0), ParseInt(Param(node, "slaveAxis"), 1),
            Param(node, "tableJson", "[]"));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }
    if (type == "Motion.Handwheel") {
        int rc = board.Handwheel(ParseInt(Param(node, "axis"), 0), ParseDouble(Param(node, "ratio"), 1));
        return rc != 0 ? Fail(board, err, board.LastMessage(), rc) : 0;
    }

    if (type == "Flow.Delay") {
        const int ms = ParseInt(Param(node, "ms"), 100);
        int left = std::max(ms, 0);
        while (left > 0) {
            if (FlowRunScope::ShouldAbort()) {
                board.SetLastMessage("flow stopped by user");
                return FlowRunScope::kUserStoppedRc;
            }
            const int slice = std::min(50, left);
            std::this_thread::sleep_for(std::chrono::milliseconds(slice));
            left -= slice;
        }
        board.SetLastMessage("delay " + std::to_string(ms) + " ms");
        return 0;
    }
    if (type == "Flow.Log") {
        board.SetLastMessage(Param(node, "message", ""));
        return 0;
    }
    if (type == "Flow.SetVariable") {
        if (!flowVars) {
            err = "flow variables unavailable";
            return 1;
        }
        const auto name = Param(node, "name", "var1");
        const auto value = Param(node, "value");
        (*flowVars)[name] = value;
        board.SetLastMessage("set $" + name + "=" + value);
        return 0;
    }
    if (type == "Flow.Assert" || type == "Flow.Branch") {
        const auto left = ResolveValue(Param(node, "left"), flowVars);
        const auto op = Param(node, "op", "eq");
        const auto right = ResolveValue(Param(node, "right"), flowVars);
        const bool ok = CompareValues(left, op, right);
        if (type == "Flow.Branch") {
            if (ctx && ctx->branchTaken)
                (*ctx->branchTaken)[node.id] = ok;
            board.SetLastMessage(ok ? "branch true" : "branch false");
            return 0;
        }
        if (!ok) {
            err = "assert failed: " + left + " " + op + " " + right;
            return 1;
        }
        return 0;
    }

    if (type == "Data.LoadPoints") {
        std::vector<std::vector<double>> points;
        if (!ResolvePointsInput(node, ctx, points, err)) {
            if (!ParsePointsJson(Param(node, "pointsJson", "[]"), points, err))
                return 10;
        }
        PublishPointSeriesOutput(board, std::move(points));
        board.SetLastMessage("load points");
        return 0;
    }
    if (type == "Data.TransformPoints") {
        std::vector<std::vector<double>> points;
        if (!ResolvePointsInput(node, ctx, points, err))
            return 10;
        std::vector<std::vector<double>> offsets;
        if (!ParsePointsJson(Param(node, "offsetJson", "[0]"), offsets, err))
            return 11;
        std::vector<double> off = offsets.empty() ? std::vector<double>{} : offsets[0];
        for (auto& row : points) {
            for (size_t i = 0; i < row.size() && i < off.size(); ++i)
                row[i] += off[i];
        }
        PublishPointSeriesOutput(board, std::move(points));
        board.SetLastMessage("transform points");
        return 0;
    }
    if (type == "Data.MergeAxes") {
        board.SetLastDataJson(Param(node, "firstJson", "[]"));
        board.SetLastMessage("merge axes json");
        return 0;
    }

    if (type.rfind("Traj.", 0) == 0) {
        if (!ExecuteTrajOperator(type, node, board, err, ctx))
            return err.empty() ? 10 : 10;
        return 0;
    }

    err = "unknown operator type: " + type;
    return -1;
}