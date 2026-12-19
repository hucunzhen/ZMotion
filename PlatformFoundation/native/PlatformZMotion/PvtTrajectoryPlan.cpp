#include "PvtTrajectoryPlan.h"
#include "SmoothPvt.h"
#include "TcpOffsetKinematics.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>

namespace {

double Row(const std::vector<double>& row, int i)
{
    return i >= 0 && i < static_cast<int>(row.size()) ? row[static_cast<size_t>(i)] : 0.0;
}

TcpOffsetKinematics4 ToTcpKin(const PvtTcpKinematics& p)
{
    TcpOffsetKinematics4 k;
    k.offsetX = p.offsetX;
    k.offsetY = p.offsetY;
    k.offsetZ = p.offsetZ;
    k.rotAxis = p.rotAxis;
    k.rotAbout = p.rotAbout;
    return k;
}

/** |Δ_tcp| 与段末姿态下逆解得到的枢轴 XYZ 位移（与正运动互逆）。 */
void JointXyzDeltaFromTcpSegment(const TcpOffsetKinematics4& kin, const std::vector<double>& from,
    const std::vector<double>& to, double& dx, double& dy, double& dz, double& lTcp)
{
    lTcp = kin.TcpDistance(from, to);
    double tx1 = 0., ty1 = 0., tz1 = 0.;
    kin.ForwardTcp(to, tx1, ty1, tz1);
    std::vector<double> pivotAtTarget;
    kin.InverseLinear(from, tx1, ty1, tz1, Row(to, kin.rotAxis), pivotAtTarget);
    dx = pivotAtTarget[0] - Row(from, 0);
    dy = pivotAtTarget[1] - Row(from, 1);
    dz = pivotAtTarget[2] - Row(from, 2);
}

double SegmentPathLength(const std::vector<double>& from, const std::vector<double>& to, int axisCount,
    bool useTcp, const TcpOffsetKinematics4* kin)
{
    if (useTcp && kin)
        return kin->TcpDistance(from, to);
    double sum = 0.;
    const int n = std::min(axisCount, std::max(static_cast<int>(from.size()), static_cast<int>(to.size())));
    for (int i = 0; i < n; ++i) {
        const double d = Row(to, i) - Row(from, i);
        sum += d * d;
    }
    return std::sqrt(sum);
}

void PlanPvtSegmentKinematics(bool useTcp, const TcpOffsetKinematics4* kin, const std::vector<double>& from,
    const std::vector<double>& to, int axisCount, int speedAxes, double vCmd, double& tSec,
    std::vector<double>& jointDelta, double& dJointX, double& dJointY, double& dJointZ)
{
    dJointX = dJointY = dJointZ = 0.;
    jointDelta.assign(static_cast<size_t>(axisCount), 0.);
    for (int a = 0; a < axisCount; ++a)
        jointDelta[static_cast<size_t>(a)] = Row(to, a) - Row(from, a);

    if (useTcp && kin) {
        double lTcp = 0.;
        JointXyzDeltaFromTcpSegment(*kin, from, to, dJointX, dJointY, dJointZ, lTcp);
        const double vTcp = vCmd > 1e-9 ? vCmd : 100.;
        tSec = lTcp > 1e-12 ? (lTcp / vTcp) : 0.001;
        return;
    }

    const int lenAxes = speedAxes > 0 ? speedAxes : axisCount;
    const double pathLen = SegmentPathLength(from, to, lenAxes, false, nullptr);
    const double v = vCmd > 1e-9 ? vCmd : 100.;
    tSec = pathLen > 1e-12 ? (pathLen / v) : 0.001;
}

struct PvtSegmentWork {
    uint32_t ticks = 1;
    double planMs = 1.;
    std::vector<float> absPos;
    std::vector<double> jointDelta;
    double dJointX = 0.;
    double dJointY = 0.;
    double dJointZ = 0.;
};

/** 合并过密路点：每段至少 1 tick 时，段数×tickMs 会远大于 ΣT_plan；先合并再分配 ticks。 */
void CoalescePvtSegmentWork(std::vector<PvtSegmentWork>& work, const std::vector<double>& pathStart,
    bool useTcp, const TcpOffsetKinematics4* kin, int axisCount, int speedAxes, double vCmd,
    double tickMs)
{
    if (work.size() <= 1)
        return;
    const double ms = tickMs > 1e-6 ? tickMs : 1.;

    auto sumPlanMs = [&]() {
        double s = 0.;
        for (const auto& w : work)
            s += w.planMs > 0. ? w.planMs : 0.;
        return s;
    };

    auto refillOne = [&](size_t fromIdx, size_t toIdx, PvtSegmentWork& out) {
        std::vector<double> from(static_cast<size_t>(axisCount), 0.);
        if (fromIdx == 0) {
            for (int a = 0; a < axisCount; ++a)
                from[static_cast<size_t>(a)] = Row(pathStart, a);
        } else
            for (int a = 0; a < axisCount; ++a)
                from[static_cast<size_t>(a)] =
                    static_cast<double>(work[fromIdx - 1].absPos[static_cast<size_t>(a)]);

        std::vector<double> to(static_cast<size_t>(axisCount), 0.);
        for (int a = 0; a < axisCount; ++a)
            to[static_cast<size_t>(a)] = static_cast<double>(work[toIdx].absPos[static_cast<size_t>(a)]);

        double tSec = 0.001;
        PlanPvtSegmentKinematics(useTcp, kin, from, to, axisCount, speedAxes, vCmd, tSec, out.jointDelta,
            out.dJointX, out.dJointY, out.dJointZ);
        double accMs = 0.;
        for (size_t k = fromIdx; k <= toIdx; ++k)
            accMs += work[k].planMs > 0. ? work[k].planMs : 0.;
        out.planMs = std::max(accMs, 1e-6);
        out.absPos = work[toIdx].absPos;
        out.ticks = 1;
    };

    bool changed = true;
    while (changed) {
        changed = false;
        const double totalMs = sumPlanMs();
        const int targetTicks =
            totalMs > 1e-9 ? std::max(1, static_cast<int>(std::lround(totalMs / ms))) : 1;
        if (work.size() <= static_cast<size_t>(targetTicks))
            break;

        std::vector<PvtSegmentWork> next;
        next.reserve(work.size());

        size_t i = 0;
        while (i < work.size()) {
            size_t j = i;
            double accMs = work[i].planMs > 0. ? work[i].planMs : 0.;
            while (j + 1 < work.size()) {
                if (next.size() + (work.size() - j) <= static_cast<size_t>(targetTicks))
                    break;
                if (accMs >= ms - 1e-9)
                    break;
                ++j;
                accMs += work[j].planMs > 0. ? work[j].planMs : 0.;
            }
            if (j > i)
                changed = true;
            PvtSegmentWork merged;
            refillOne(i, j, merged);
            next.push_back(std::move(merged));
            i = j + 1;
        }
        work = std::move(next);
    }

    for (;;) {
        const double totalMs = sumPlanMs();
        const int targetTicks =
            totalMs > 1e-9 ? std::max(1, static_cast<int>(std::lround(totalMs / ms))) : 1;
        if (work.size() <= static_cast<size_t>(targetTicks) || work.size() <= 1)
            break;
        size_t mergeAt = 0;
        double bestPair = work[0].planMs + work[1].planMs;
        for (size_t i = 1; i + 1 < work.size(); ++i) {
            const double s = work[i].planMs + work[i + 1].planMs;
            if (s < bestPair) {
                bestPair = s;
                mergeAt = i;
            }
        }
        PvtSegmentWork merged;
        refillOne(mergeAt, mergeAt + 1, merged);
        work[mergeAt] = std::move(merged);
        work.erase(work.begin() + static_cast<std::ptrdiff_t>(mergeAt + 1));
    }
}

/** 按 T_plan 占比分配总 tick 数，使 Σ ticks×tickMs ≈ Σ T_plan，且每段至少 1 tick。 */
void DistributePvtTicks(const std::vector<double>& planMs, double tickMs, std::vector<uint32_t>& ticksOut)
{
    ticksOut.clear();
    const size_t n = planMs.size();
    if (n == 0)
        return;
    const double ms = tickMs > 1e-6 ? tickMs : 1.;
    double sumPlanMs = 0.;
    for (double m : planMs)
        sumPlanMs += m > 0. ? m : 0.;

    ticksOut.assign(n, 1);
    if (sumPlanMs <= 1e-9)
        return;

    const int targetTicks = std::max(1, static_cast<int>(std::lround(sumPlanMs / ms)));

    std::vector<double> ideal(n);
    for (size_t i = 0; i < n; ++i)
        ideal[i] = (planMs[i] > 0. ? planMs[i] : 0.) / sumPlanMs * static_cast<double>(targetTicks);

    int assigned = static_cast<int>(n);
    std::vector<double> rema(n);
    for (size_t i = 0; i < n; ++i) {
        const int base = std::max(1, static_cast<int>(std::floor(ideal[i])));
        ticksOut[i] = static_cast<uint32_t>(base);
        assigned += base - 1;
        rema[i] = ideal[i] - static_cast<double>(base);
    }
    while (assigned < targetTicks) {
        size_t best = 0;
        for (size_t i = 1; i < n; ++i) {
            if (rema[i] > rema[best])
                best = i;
        }
        ++ticksOut[best];
        ++assigned;
        rema[best] -= 1.0;
    }
    while (assigned > targetTicks) {
        size_t best = 0;
        for (size_t i = 0; i < n; ++i) {
            if (ticksOut[i] > 1 && rema[i] < rema[best])
                best = i;
        }
        if (ticksOut[best] <= 1)
            break;
        --ticksOut[best];
        --assigned;
        rema[best] += 1.0;
    }
}

double ShortestDeltaDeg(double fromDeg, double toDeg)
{
    double d = toDeg - fromDeg;
    d = std::fmod(d + 180.0, 360.0);
    if (d < 0.0)
        d += 360.0;
    return d - 180.0;
}

/** 当前关节位到路径起点若只留一段，关节直线 + 大转角会让刀尖偏离 TCP 直线（偏置一转就鼓出一圈）。 */
void AppendTcpBridge(const TcpOffsetKinematics4& kin, const std::vector<double>& from,
    const std::vector<double>& to, int axisCount, std::vector<std::vector<double>>& out)
{
    constexpr double kStepMm = 1.0;
    constexpr double kStepDeg = 5.0;
    const double tcp = kin.TcpDistance(from, to);
    const double dth = ShortestDeltaDeg(Row(from, kin.rotAxis), Row(to, kin.rotAxis));
    const int nLen = static_cast<int>(std::ceil(tcp / kStepMm - 1e-9));
    const int nAng = static_cast<int>(std::ceil(std::abs(dth) / kStepDeg - 1e-9));
    const int n = std::max(nLen, nAng);
    if (n <= 1)
        return;
    double tx0 = 0., ty0 = 0., tz0 = 0., tx1 = 0., ty1 = 0., tz1 = 0.;
    kin.ForwardTcp(from, tx0, ty0, tz0);
    kin.ForwardTcp(to, tx1, ty1, tz1);
    const double th0 = Row(from, kin.rotAxis);
    for (int k = 1; k < n; ++k) {
        const double t = static_cast<double>(k) / static_cast<double>(n);
        std::vector<double> joint;
        kin.InverseLinear(from, tx0 + (tx1 - tx0) * t, ty0 + (ty1 - ty0) * t, tz0 + (tz1 - tz0) * t,
            th0 + dth * t, joint);
        if (static_cast<int>(joint.size()) < axisCount)
            joint.resize(static_cast<size_t>(axisCount), 0.);
        for (int a = 0; a < axisCount; ++a) {
            if (a == 0 || a == 1 || a == 2 || a == kin.rotAxis)
                continue;
            joint[static_cast<size_t>(a)] = Row(from, a) + (Row(to, a) - Row(from, a)) * t;
        }
        out.push_back(std::move(joint));
    }
}

double PvtDurationSec(uint32_t ticks, double tickMs)
{
    const double ms = tickMs > 1e-6 ? tickMs : 1.;
    return static_cast<double>(ticks) * ms / 1000.0;
}

/** 段末 PvT 速度：与本段 ticks、本段关节位移一致（Δ/T_act），避免与邻段时间不匹配触发控制器拒收。 */
void AssignPvtEndSpeeds(const PvtSegmentWork& segWork, double tickMs, bool useTcp, int rotAxis,
    double vCmd, PvtAbsSegment& seg)
{
    const double tAct = PvtDurationSec(segWork.ticks, tickMs);
    const double linCap = std::max(vCmd * 6.0, 100.0);
    const double rotCap = std::max(vCmd * 36.0, 359.0);

    (void)useTcp;
    const int axisCount = static_cast<int>(seg.absPos.size());
    seg.axisSpeed.resize(static_cast<size_t>(axisCount));
    for (int a = 0; a < axisCount; ++a) {
        double d = 0.;
        if (a < static_cast<int>(segWork.jointDelta.size()))
            d = segWork.jointDelta[static_cast<size_t>(a)];
        double v = (tAct > 1e-9) ? (d / tAct) : 0.;
        const double cap = (a == rotAxis) ? rotCap : linCap;
        v = std::clamp(v, -cap, cap);
        if (!std::isfinite(v))
            v = 0.;
        seg.axisSpeed[static_cast<size_t>(a)] = static_cast<float>(v);
    }
}

void EnforceFeasiblePvtTicks(std::vector<PvtSegmentWork>& work, double tickMs, int rotAxis, double vCmd)
{
    const double ms = tickMs > 1e-6 ? tickMs : 1.;
    const double linCap = std::max(vCmd * 6.0, 100.0);
    const double rotCap = std::max(vCmd * 36.0, 359.0);
    for (auto& w : work) {
        double tMinMs = ms;
        for (int a = 0; a < static_cast<int>(w.jointDelta.size()); ++a) {
            const double cap = (a == rotAxis) ? rotCap : linCap;
            const double ad = std::abs(w.jointDelta[static_cast<size_t>(a)]);
            if (cap > 1e-9 && ad > 1e-12)
                tMinMs = std::max(tMinMs, (ad / cap) * 1000.0);
        }
        const uint32_t minTicks =
            std::max(1u, static_cast<uint32_t>(std::ceil(tMinMs / ms - 1e-9)));
        if (w.ticks < minTicks)
            w.ticks = minTicks;
    }
}

void FillPvtPlanStats(const std::vector<PvtSegmentWork>& work, double tickMs, size_t inputPoints,
    PvtPlanStats& stats)
{
    stats.inputPoints = inputPoints;
    stats.segmentCount = work.size();
    stats.sumPlanMs = 0.;
    stats.sumActMs = 0.;
    const double ms = tickMs > 1e-6 ? tickMs : 1.;
    for (const auto& w : work) {
        stats.sumPlanMs += w.planMs > 0. ? w.planMs : 0.;
        stats.sumActMs += static_cast<double>(w.ticks) * ms;
    }
    stats.targetTicks = stats.sumPlanMs > 1e-9 ? std::max(1, static_cast<int>(std::lround(stats.sumPlanMs / ms)))
                                               : 1;
    stats.actOverPlan =
        stats.sumPlanMs > 1e-9 ? (stats.sumActMs / stats.sumPlanMs) : 1.;
}

bool ValidatePvtPlanFeasibility(const std::vector<PvtSegmentWork>& work, double tickMs, int rotAxis,
    double vCmd, std::string& err)
{
    const double ms = tickMs > 1e-6 ? tickMs : 1.;
    const double linCap = std::max(vCmd * 6.0, 100.0);
    const double rotCap = std::max(vCmd * 36.0, 359.0);
    for (size_t i = 0; i < work.size(); ++i) {
        const auto& w = work[i];
        const double tSec = PvtDurationSec(w.ticks, tickMs);
        if (tSec <= 1e-9)
            continue;
        for (int a = 0; a < static_cast<int>(w.jointDelta.size()); ++a) {
            const double need = std::abs(w.jointDelta[static_cast<size_t>(a)]) / tSec;
            const double cap = (a == rotAxis) ? rotCap : linCap;
            if (need > cap * 1.05) {
                err = "PVT seg " + std::to_string(i + 1) + " ax" + std::to_string(a) + " needSpd=" +
                      std::to_string(need) + " cap=" + std::to_string(cap) + " ticks=" +
                      std::to_string(w.ticks);
                return false;
            }
        }
    }
    return true;
}

} // namespace

bool BuildPvtAbsSegments(const std::vector<double>& startPos,
    const std::vector<std::vector<double>>& points, const PvtPlanOptions& opt,
    std::vector<PvtAbsSegment>& outSegments, std::string& err,
    PvtPlanStats* statsOut)
{
    outSegments.clear();
    if (opt.axisCount <= 0 || opt.axisCount > 32) {
        err = "invalid axisCount for PVT";
        return false;
    }
    if (points.empty()) {
        err = "no points for PVT";
        return false;
    }
    if (opt.smooth) return smooth_pvt::build(startPos,points,opt,outSegments,err,statsOut);
    const int axisCount = opt.axisCount;
    const int speedAxes = opt.speedAxisCount > 0 ? std::min(opt.speedAxisCount, axisCount) : axisCount;
    const double tickMs = opt.tickMs > 1e-6 ? opt.tickMs : 1.;
    const double vCmd = opt.cmdSpeed > 1e-9 ? opt.cmdSpeed : 100.;

    const TcpOffsetKinematics4 tcpKin = ToTcpKin(opt.tcp);
    const TcpOffsetKinematics4* kinPtr = opt.tcp.useTcpPathLength ? &tcpKin : nullptr;

    std::vector<double> from(static_cast<size_t>(axisCount), 0.);
    if (startPos.size() >= static_cast<size_t>(axisCount)) {
        for (int a = 0; a < axisCount; ++a)
            from[static_cast<size_t>(a)] = startPos[static_cast<size_t>(a)];
    }

    const bool useTcp = opt.tcp.useTcpPathLength && kinPtr != nullptr;
    std::vector<std::vector<double>> path = points;
    if (useTcp) {
        std::vector<std::vector<double>> bridge;
        AppendTcpBridge(*kinPtr, from, points.front(), axisCount, bridge);
        if (!bridge.empty()) {
            bridge.insert(bridge.end(), path.begin(), path.end());
            path.swap(bridge);
        }
    }
    std::vector<PvtSegmentWork> work;
    work.reserve(path.size());
    std::vector<double> planMs;
    planMs.reserve(path.size());

    for (const auto& row : path) {
        std::vector<double> to(static_cast<size_t>(axisCount), 0.);
        for (int a = 0; a < axisCount; ++a)
            to[static_cast<size_t>(a)] = Row(row, a);

        double tSec = 0.001;
        PvtSegmentWork w;
        PlanPvtSegmentKinematics(useTcp, kinPtr, from, to, axisCount, speedAxes, vCmd, tSec, w.jointDelta,
            w.dJointX, w.dJointY, w.dJointZ);

        w.planMs = std::max(tSec * 1000.0, 1e-6);
        planMs.push_back(w.planMs);
        w.absPos.resize(static_cast<size_t>(axisCount));
        for (int a = 0; a < axisCount; ++a)
            w.absPos[static_cast<size_t>(a)] = static_cast<float>(to[static_cast<size_t>(a)]);
        work.push_back(std::move(w));
        from = to;
    }

    std::vector<double> pathStart(static_cast<size_t>(axisCount), 0.);
    if (startPos.size() >= static_cast<size_t>(axisCount)) {
        for (int a = 0; a < axisCount; ++a)
            pathStart[static_cast<size_t>(a)] = startPos[static_cast<size_t>(a)];
    }
    CoalescePvtSegmentWork(work, pathStart, useTcp, kinPtr, axisCount, speedAxes, vCmd, tickMs);

    planMs.clear();
    planMs.reserve(work.size());
    for (const auto& w : work)
        planMs.push_back(w.planMs);

    std::vector<uint32_t> tickDistrib;
    DistributePvtTicks(planMs, tickMs, tickDistrib);
    if (tickDistrib.size() != work.size())
        tickDistrib.assign(work.size(), 1);

    for (size_t i = 0; i < work.size(); ++i)
        work[i].ticks = i < tickDistrib.size() ? tickDistrib[i] : 1;

    PvtPlanStats preFeas;
    FillPvtPlanStats(work, tickMs, path.size(), preFeas);
    if (preFeas.segmentCount > static_cast<size_t>(preFeas.targetTicks) && preFeas.actOverPlan > 1.35) {
        err = "PVT act/plan=" + std::to_string(preFeas.actOverPlan) + " segments=" +
              std::to_string(preFeas.segmentCount) + " targetTicks=" + std::to_string(preFeas.targetTicks) +
              " (过密路点未合并？请重编 PlatformZMotion+PlatformMonitor)";
        outSegments.clear();
        return false;
    }

    EnforceFeasiblePvtTicks(work, tickMs, tcpKin.rotAxis, vCmd);

    if (!ValidatePvtPlanFeasibility(work, tickMs, tcpKin.rotAxis, vCmd, err)) {
        outSegments.clear();
        return false;
    }

    outSegments.resize(work.size());
    for (size_t i = 0; i < work.size(); ++i) {
        PvtAbsSegment& seg = outSegments[i];
        const PvtSegmentWork& w = work[i];
        seg.ticks = w.ticks;
        seg.absPos = w.absPos;
        AssignPvtEndSpeeds(w, tickMs, useTcp, tcpKin.rotAxis, vCmd, seg);
    }
    if (statsOut)
        FillPvtPlanStats(work, tickMs, path.size(), *statsOut);
    return !work.empty();
}