#include "../PvtTrajectoryPlan.h"
#include "../SCurveProfile.h"
#include "../PvtSegmentValidator.h"
#include "../TcpOffsetKinematics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

int gFail = 0;

void ExpectTrue(bool cond, const char* msg)
{
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++gFail;
    }
}

void ExpectNear(double a, double b, double eps, const char* msg)
{
    if (!(std::isfinite(a) && std::isfinite(b)) || std::abs(a - b) > eps) {
        std::fprintf(stderr, "FAIL: %s (got %.6f expected %.6f eps %.6f)\n", msg, a, b, eps);
        ++gFail;
    }
}

std::vector<std::vector<double>> JointLinePoints(int count, double stepX, int axisCount = 4)
{
    std::vector<std::vector<double>> pts;
    pts.reserve(static_cast<size_t>(count));
    for (int i = 1; i <= count; ++i) {
        std::vector<double> row(static_cast<size_t>(axisCount), 0.);
        row[0] = static_cast<double>(i) * stepX;
        pts.push_back(std::move(row));
    }
    return pts;
}

double SumTicksMs(const std::vector<PvtAbsSegment>& segs, double tickMs)
{
    double s = 0.;
    for (const auto& seg : segs)
        s += static_cast<double>(seg.ticks) * tickMs;
    return s;
}

uint64_t SumTicks(const std::vector<PvtAbsSegment>& segs)
{
    uint64_t s = 0;
    for (const auto& seg : segs)
        s += seg.ticks;
    return s;
}

bool PlanOk(const std::vector<double>& start, const std::vector<std::vector<double>>& points,
    const PvtPlanOptions& opt, std::vector<PvtAbsSegment>& out, PvtPlanStats& stats, std::string& err)
{
    out.clear();
    err.clear();
    return BuildPvtAbsSegments(start, points, opt, out, err, &stats);
}

TcpOffsetKinematics4 KinFromOpt(const PvtPlanOptions& opt)
{
    TcpOffsetKinematics4 kin;
    kin.offsetX = opt.tcp.offsetX;
    kin.offsetY = opt.tcp.offsetY;
    kin.offsetZ = opt.tcp.offsetZ;
    kin.rotAxis = opt.tcp.rotAxis;
    kin.rotAbout = opt.tcp.rotAbout;
    return kin;
}

double TcpPathLengthSum(const TcpOffsetKinematics4& kin, const std::vector<double>& start,
    const std::vector<std::vector<double>>& points)
{
    double l = 0.;
    std::vector<double> from = start;
    for (const auto& row : points) {
        l += kin.TcpDistance(from, row);
        from = row;
    }
    return l;
}

/** 旧版「每段 round 至少 1 tick、且不合并」下的总时长（用于对比曾出现的 ~8.7mm/s）。 */
double LegacyNoCoalesceActMs(const std::vector<std::vector<double>>& points, const std::vector<double>& start,
    bool useTcp, const TcpOffsetKinematics4& kin, int axisCount, double vCmd, double tickMs)
{
    const double ms = tickMs > 1e-6 ? tickMs : 1.;
    std::vector<double> from = start;
    double sumAct = 0.;
    for (const auto& row : points) {
        double tSec = 0.001;
        if (useTcp) {
            const double l = kin.TcpDistance(from, row);
            tSec = l > 1e-12 ? l / vCmd : 0.001;
        } else {
            double d2 = 0.;
            for (int a = 0; a < axisCount; ++a) {
                const double d = (a < static_cast<int>(row.size()) ? row[static_cast<size_t>(a)] : 0.) -
                                 (a < static_cast<int>(from.size()) ? from[static_cast<size_t>(a)] : 0.);
                d2 += d * d;
            }
            const double len = std::sqrt(d2);
            tSec = len > 1e-12 ? len / vCmd : 0.001;
        }
        const double planMs = std::max(tSec * 1000.0, 1e-6);
        const uint32_t ticks = std::max(1u, static_cast<uint32_t>(std::lround(planMs / ms)));
        sumAct += static_cast<double>(ticks) * ms;
        from = row;
    }
    return sumAct;
}

void ReportTcpSpeed(const char* scenario, double vCmd, double lTcpMm, const PvtPlanStats& stats,
    const std::vector<PvtAbsSegment>& segs, double tickMs)
{
    const double sumActMs = SumTicksMs(segs, tickMs);
    const double vPlan = (stats.sumPlanMs > 1e-9) ? (lTcpMm / (stats.sumPlanMs / 1000.0)) : 0.;
    const double vAct = (sumActMs > 1e-9) ? (lTcpMm / (sumActMs / 1000.0)) : 0.;
    const double errPct = (vCmd > 1e-9) ? ((vAct / vCmd) - 1.0) * 100.0 : 0.;
    std::fprintf(stdout,
        "  [%s] vCmd=%.2f mm/s  L_tcp=%.3f mm  vPlan=%.3f  vAct=%.3f mm/s  err=%.2f%%  "
        "(sumPlan=%.0fms sumAct=%.0fms segs=%zu inPts=%zu)\n",
        scenario, vCmd, lTcpMm, vPlan, vAct, errPct, stats.sumPlanMs, sumActMs, stats.segmentCount,
        stats.inputPoints);
}

double RowV(const std::vector<double>& row, int i)
{
    return i >= 0 && i < static_cast<int>(row.size()) ? row[static_cast<size_t>(i)] : 0.;
}

/** 模拟 Traj.TcpSpeed4Axis 在 inputMode=tcp 下把枢轴路点当刀尖 XYZ 逆解（Arc3Point→tcp 误配）。 */
std::vector<std::vector<double>> JointPathIfMislabelTcpInput(
    const std::vector<std::vector<double>>& pivotWaypoints, const TcpOffsetKinematics4& kin,
    int axisCount)
{
    std::vector<std::vector<double>> out;
    out.reserve(pivotWaypoints.size());
    for (const auto& p : pivotWaypoints) {
        std::vector<double> j;
        kin.InverseLinear(p, RowV(p, 0), RowV(p, 1), RowV(p, 2), RowV(p, kin.rotAxis), j);
        while (static_cast<int>(j.size()) < axisCount)
            j.push_back(0.);
        out.push_back(std::move(j));
    }
    return out;
}

/** 半圆折线（枢轴 XY，stepAngleDeg），近似 test.flow 密弧 + TCP 偏置。 */
std::vector<std::vector<double>> PivotSemicirclePoints(int count, double radiusMm, int axisCount = 4)
{
    std::vector<std::vector<double>> pts;
    pts.reserve(static_cast<size_t>(count));
    for (int i = 1; i <= count; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(count);
        const double ang = kPi * t;
        std::vector<double> row(static_cast<size_t>(axisCount), 0.);
        row[0] = radiusMm * std::cos(ang);
        row[1] = radiusMm * std::sin(ang);
        pts.push_back(std::move(row));
    }
    return pts;
}

void TestCommandedVsActualTcpSpeed()
{
    std::fprintf(stdout, "TestCommandedVsActualTcpSpeed (vCmd vs L_tcp/T_act)\n");
    const double vCmd = 10.;
    const double tickMs = 1.;

    auto runCase = [&](const char* name, const std::vector<double>& start,
                       const std::vector<std::vector<double>>& points, const PvtPlanOptions& opt) {
        std::vector<PvtAbsSegment> segs;
        PvtPlanStats stats;
        std::string err;
        ExpectTrue(PlanOk(start, points, opt, segs, stats, err), err.c_str());
        const TcpOffsetKinematics4 kin = KinFromOpt(opt);
        const double lTcp = TcpPathLengthSum(kin, start, points);
        ReportTcpSpeed(name, vCmd, lTcp, stats, segs, tickMs);
        ExpectNear(lTcp / (stats.sumPlanMs / 1000.0), vCmd, vCmd * 0.02, "vPlan ~= vCmd");
        ExpectNear(lTcp / (SumTicksMs(segs, tickMs) / 1000.0), vCmd, vCmd * 0.06,
            "vAct within 6% of vCmd");
    };

    PvtPlanOptions flowLike;
    flowLike.axisCount = 4;
    flowLike.cmdSpeed = vCmd;
    flowLike.tickMs = tickMs;
    flowLike.tcp.useTcpPathLength = true;
    flowLike.tcp.offsetX = 10.;
    flowLike.tcp.offsetY = 10.;
    flowLike.tcp.offsetZ = 10.;
    flowLike.tcp.rotAxis = 3;
    std::vector<double> startFlow{10., 0., 0., 0.};
    runCase("test.flow TcpSpeed~32x1mm", startFlow, JointLinePoints(32, 1.0), flowLike);

    PvtPlanOptions denseArc = flowLike;
    const int nArc = 1800;
    std::vector<double> startArc{10., 0., 0., 0.};
    auto arcPts = PivotSemicirclePoints(nArc, 10.);
    runCase("dense arc 1800x0.1deg equiv", startArc, arcPts, denseArc);

    const TcpOffsetKinematics4 kin = KinFromOpt(denseArc);
    const double lArc = TcpPathLengthSum(kin, startArc, arcPts);
    const double legacyMs = LegacyNoCoalesceActMs(arcPts, startArc, true, kin, 4, vCmd, tickMs);
    const double vLegacy = (legacyMs > 1e-9) ? (lArc / (legacyMs / 1000.0)) : 0.;
    const double legacyErrPct = ((vLegacy / vCmd) - 1.0) * 100.0;
    std::fprintf(stdout,
        "  [legacy no-coalesce 1800] vAct=%.3f mm/s  err=%.2f%%  (sumAct=%.0fms — 曾接近 8.7mm/s 现象)\n",
        vLegacy, legacyErrPct, legacyMs);
    ExpectTrue(vLegacy < vCmd * 0.92, "legacy baseline should be materially slower than vCmd");
}

/** Arc3Point(枢轴) + TcpSpeed inputMode=tcp：几何错误或 PVT 不可行（密弧典型 stepAngleDeg=0.1）。 */
void TestArcPivotMislabeledTcpInputCripplesSpeed()
{
    std::fprintf(stdout, "TestArcPivotMislabeledTcpInputCripplesSpeed\n");
    const double vCmd = 10.;
    const double tickMs = 1.;
    PvtPlanOptions opt;
    opt.axisCount = 4;
    opt.cmdSpeed = vCmd;
    opt.tickMs = tickMs;
    opt.tcp.useTcpPathLength = true;
    opt.tcp.offsetX = 10.;
    opt.tcp.offsetY = 10.;
    opt.tcp.offsetZ = 10.;
    opt.tcp.rotAxis = 3;
    const TcpOffsetKinematics4 kin = KinFromOpt(opt);
    std::vector<double> start{10., 0., 0., 0.};

    const auto pivotArc = PivotSemicirclePoints(32, 10.);
    const auto mislabelArc = JointPathIfMislabelTcpInput(pivotArc, kin, 4);
    double tx0 = 0., ty0 = 0., tz0 = 0.;
    kin.ForwardTcp(start, tx0, ty0, tz0);
    double tx1 = 0., ty1 = 0., tz1 = 0.;
    const auto& endPivot = pivotArc.back();
    kin.ForwardTcp(endPivot, tx1, ty1, tz1);
    const double pivotTcpSpan =
        std::sqrt((tx1 - tx0) * (tx1 - tx0) + (ty1 - ty0) * (ty1 - ty0) + (tz1 - tz0) * (tz1 - tz0));
    double txw = 0., tyw = 0., tzw = 0.;
    kin.ForwardTcp(mislabelArc.back(), txw, tyw, tzw);
    const double wrongTcpSpan =
        std::sqrt((txw - tx0) * (txw - tx0) + (tyw - ty0) * (tyw - ty0) + (tzw - tz0) * (tzw - tz0));
    std::fprintf(stdout,
        "  pivot TCP span end=%.3f mm  mislabel TCP span end=%.3f mm  (inputMode=tcp on pivot corrupts geometry)\n",
        pivotTcpSpan, wrongTcpSpan);
    ExpectTrue(std::abs(wrongTcpSpan - pivotTcpSpan) > 2.0,
        "mislabel tcp should change intended TCP geometry (Studio 全程均速会失真)");

    const int nDense = 1800;
    const auto pivotDense = PivotSemicirclePoints(nDense, 10.);
    const auto mislabelDense = JointPathIfMislabelTcpInput(pivotDense, kin, 4);
    const double lArcTcp = TcpPathLengthSum(kin, start, pivotDense);
    const double lMisTcp = TcpPathLengthSum(kin, start, mislabelDense);
    const double legacyMisMs =
        LegacyNoCoalesceActMs(mislabelDense, start, true, kin, 4, vCmd, tickMs);
    const double vLegacyMis =
        (legacyMisMs > 1e-9) ? (lMisTcp / (legacyMisMs / 1000.0)) : 0.;
    std::fprintf(stdout,
        "  [mislabel 1800 coalesced plan may still show vAct~vCmd; no-coalesce vAct=%.3f mm/s L_tcp=%.3f]\n",
        vLegacyMis, lMisTcp);
    ExpectTrue(std::abs(lMisTcp - lArcTcp) > 1.0, "mislabel dense path TCP length should differ from pivot arc");
    ExpectTrue(vLegacyMis < vCmd * 0.92,
        "without segment coalesce mislabel path is materially slower (why E2E must measure MPOS)");
}

/** 段速应与关节位移 / T_act 一致（在轴速上限内）。 */
void ExpectSegmentSpeedsConsistent(const std::vector<PvtAbsSegment>& segs, const std::vector<double>& start,
    double tickMs, int rotAxis, double vCmd)
{
    const double linCap = std::max(vCmd * 6.0, 100.0);
    const double rotCap = std::max(vCmd * 36.0, 360.0);
    std::vector<double> from = start;
    for (size_t i = 0; i < segs.size(); ++i) {
        const PvtAbsSegment& seg = segs[i];
        const double tSec = static_cast<double>(seg.ticks) * (tickMs > 1e-6 ? tickMs : 1.) / 1000.0;
        ExpectTrue(tSec > 0., "segment T_act>0");
        const int n = static_cast<int>(seg.absPos.size());
        for (int a = 0; a < n; ++a) {
            const double toA = static_cast<double>(seg.absPos[static_cast<size_t>(a)]);
            const double d = toA - (a < static_cast<int>(from.size()) ? from[static_cast<size_t>(a)] : 0.);
            const double need = (tSec > 1e-12) ? (d / tSec) : 0.;
            const double spd = a < static_cast<int>(seg.axisSpeed.size()) ? seg.axisSpeed[static_cast<size_t>(a)] : 0.;
            const double cap = (a == rotAxis) ? rotCap : linCap;
            if (std::abs(need) <= cap * 1.01)
                ExpectNear(spd, need, std::max(1e-3, std::abs(need) * 0.02),
                    ("seg " + std::to_string(i + 1) + " ax" + std::to_string(a) + " speed").c_str());
            else
                ExpectNear(std::abs(spd), cap, cap * 0.02, "clamped axis speed");
        }
        from.resize(static_cast<size_t>(n));
        for (int a = 0; a < n; ++a)
            from[static_cast<size_t>(a)] = static_cast<double>(seg.absPos[static_cast<size_t>(a)]);
    }
}

void TestDenseJointPathCoalesces()
{
    std::fprintf(stdout, "TestDenseJointPathCoalesces\n");
    const int nIn = 1800;
    const double stepMm = 0.005;
    PvtPlanOptions opt;
    opt.axisCount = 4;
    opt.cmdSpeed = 10.;
    opt.tickMs = 1.;
    opt.tcp.useTcpPathLength = false;

    std::vector<double> start{0., 0., 0., 0.};
    auto points = JointLinePoints(nIn, stepMm);
    std::vector<PvtAbsSegment> segs;
    PvtPlanStats stats;
    std::string err;
    ExpectTrue(PlanOk(start, points, opt, segs, stats, err), err.c_str());

    ExpectTrue(stats.inputPoints == static_cast<size_t>(nIn), "input point count");
    ExpectTrue(segs.size() < static_cast<size_t>(nIn), "segments merged below input count");
    ExpectTrue(segs.size() <= static_cast<size_t>(stats.targetTicks + 2), "segments <= targetTicks (+tol)");
    ExpectNear(stats.actOverPlan, 1.0, 0.06, "act/plan near 1 after coalesce");

    const double pathLen = stepMm * static_cast<double>(nIn);
    const double planMs = pathLen / opt.cmdSpeed * 1000.0;
    ExpectNear(stats.sumPlanMs, planMs, planMs * 0.05, "sumPlanMs vs L/v");
    ExpectNear(SumTicksMs(segs, opt.tickMs), planMs, planMs * 0.08, "sumActMs vs L/v");

    ExpectSegmentSpeedsConsistent(segs, start, opt.tickMs, 3, opt.cmdSpeed);
}

void TestTcpPathLengthMatchesDistanceOverSpeed()
{
    std::fprintf(stdout, "TestTcpPathLengthMatchesDistanceOverSpeed\n");
    const int nIn = 32;
    const double stepMm = 1.0;
    PvtPlanOptions opt;
    opt.axisCount = 4;
    opt.cmdSpeed = 10.;
    opt.tickMs = 1.;
    opt.tcp.useTcpPathLength = true;
    opt.tcp.offsetX = 10.;
    opt.tcp.offsetY = 10.;
    opt.tcp.offsetZ = 10.;
    opt.tcp.rotAxis = 3;

    std::vector<double> start{10., 0., 0., 0.};
    auto points = JointLinePoints(nIn, stepMm);
    std::vector<PvtAbsSegment> segs;
    PvtPlanStats stats;
    std::string err;
    ExpectTrue(PlanOk(start, points, opt, segs, stats, err), err.c_str());

    TcpOffsetKinematics4 kin;
    kin.offsetX = opt.tcp.offsetX;
    kin.offsetY = opt.tcp.offsetY;
    kin.offsetZ = opt.tcp.offsetZ;
    kin.rotAxis = opt.tcp.rotAxis;

    double lTcp = 0.;
    std::vector<double> from = start;
    for (const auto& row : points) {
        lTcp += kin.TcpDistance(from, row);
        from = row;
    }
    const double planMs = lTcp / opt.cmdSpeed * 1000.0;
    ExpectNear(stats.sumPlanMs, planMs, planMs * 0.05, "TCP sumPlanMs");
    ExpectNear(stats.actOverPlan, 1.0, 0.06, "TCP act/plan");
    ExpectTrue(segs.size() <= static_cast<size_t>(stats.targetTicks + 2), "TCP segments vs ticks budget");
    ExpectSegmentSpeedsConsistent(segs, start, opt.tickMs, opt.tcp.rotAxis, opt.cmdSpeed);
}

void TestExtremeMicroSegmentsLikeArcSampling()
{
    std::fprintf(stdout, "TestExtremeMicroSegmentsLikeArcSampling\n");
    const int nIn = 18000;
    const double stepMm = 0.0005;
    PvtPlanOptions opt;
    opt.axisCount = 4;
    opt.cmdSpeed = 10.;
    opt.tickMs = 1.;
    opt.tcp.useTcpPathLength = true;
    opt.tcp.offsetX = 10.;
    opt.tcp.offsetY = 10.;
    opt.tcp.offsetZ = 10.;

    std::vector<double> start{0., 0., 0., 0.};
    auto points = JointLinePoints(nIn, stepMm);
    std::vector<PvtAbsSegment> segs;
    PvtPlanStats stats;
    std::string err;
    ExpectTrue(PlanOk(start, points, opt, segs, stats, err), err.c_str());

    ExpectTrue(segs.size() < static_cast<size_t>(nIn / 5), "heavy coalesce on 18k points");
    ExpectNear(stats.actOverPlan, 1.0, 0.08, "18k micro act/plan");
    ExpectTrue(stats.segmentCount <= static_cast<size_t>(stats.targetTicks + 2), "18k seg<=tgtTicks");
}

void TestRejectsStructuralOverslowWithoutCoalesce()
{
    std::fprintf(stdout, "TestOldBehaviorWouldBeSlow (sanity: current plan stays healthy)\n");
    const int nIn = 500;
    PvtPlanOptions opt;
    opt.axisCount = 1;
    opt.cmdSpeed = 100.;
    opt.tickMs = 1.;
    opt.tcp.useTcpPathLength = false;

    std::vector<double> start{0.};
    std::vector<std::vector<double>> points;
    for (int i = 1; i <= nIn; ++i)
        points.push_back({static_cast<double>(i) * 0.001});
    std::vector<PvtAbsSegment> segs;
    PvtPlanStats stats;
    std::string err;
    ExpectTrue(PlanOk(start, points, opt, segs, stats, err), err.c_str());
    ExpectNear(stats.actOverPlan, 1.0, 0.1, "500x1mm/ms segments act/plan");
    ExpectTrue(SumTicks(segs) <= static_cast<uint64_t>(stats.targetTicks) + 5, "total ticks near target");
}

double DistToChord(double x, double y, double z, double ax, double ay, double az, double bx, double by, double bz)
{
    const double vx = bx - ax, vy = by - ay, vz = bz - az;
    const double wx = x - ax, wy = y - ay, wz = z - az;
    const double vv = vx * vx + vy * vy + vz * vz;
    double t = vv > 1e-12 ? (wx * vx + wy * vy + wz * vz) / vv : 0.;
    t = std::clamp(t, 0., 1.);
    const double dx = x - (ax + t * vx);
    const double dy = y - (ay + t * vy);
    const double dz = z - (az + t * vz);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void TestApproachFollowsTcpChord()
{
    std::fprintf(stdout, "TestApproachFollowsTcpChord\n");
    PvtPlanOptions opt;
    opt.axisCount = 4;
    opt.cmdSpeed = 10.;
    opt.speedAxisCount = 3;
    opt.tickMs = 1.;
    opt.tcp.useTcpPathLength = true;
    opt.tcp.offsetX = 10.;
    opt.tcp.offsetY = 10.;
    opt.tcp.offsetZ = 10.;
    opt.tcp.rotAxis = 3;
    opt.tcp.rotAbout = 'Z';
    const std::vector<double> start = {-11., 0., 0., 180.};
    const std::vector<std::vector<double>> points = {{11., 0., 0., 0.}};
    std::vector<PvtAbsSegment> segs;
    PvtPlanStats stats;
    std::string err;
    ExpectTrue(PlanOk(start, points, opt, segs, stats, err), err.c_str());
    ExpectTrue(segs.size() > 10, "far start is split along TCP, not one joint chord");
    const auto kin = KinFromOpt(opt);
    double ax = 0., ay = 0., az = 0., bx = 0., by = 0., bz = 0.;
    kin.ForwardTcp(start, ax, ay, az);
    kin.ForwardTcp(points[0], bx, by, bz);
    std::vector<double> prev = start;
    double maxDev = 0.;
    for (const auto& seg : segs) {
        std::vector<double> mid(4), end(4);
        for (int a = 0; a < 4; ++a) {
            end[static_cast<size_t>(a)] = seg.absPos[static_cast<size_t>(a)];
            mid[static_cast<size_t>(a)] = 0.5 * (prev[static_cast<size_t>(a)] + end[static_cast<size_t>(a)]);
        }
        double mx = 0., my = 0., mz = 0.;
        kin.ForwardTcp(mid, mx, my, mz);
        maxDev = std::max(maxDev, DistToChord(mx, my, mz, ax, ay, az, bx, by, bz));
        prev = end;
    }
    std::fprintf(stdout, "  bridge segs=%zu joint-mid TCP deviation from chord=%.3f mm\n", segs.size(), maxDev);
    ExpectTrue(maxDev < 1.5, "joint chords stay near the TCP straight line");
}

} // namespace

static void TestSCurve()
{
    for (double length : {0.00001, 0.1, 25., 200.}) {
        smooth_pvt::Profile curve(length,0,0,5,100,80,2000);
        auto last=curve.at(curve.duration);
        ExpectNear(last.s,length,1e-8,"arc length");
        ExpectNear(last.v,0,1e-8,"end velocity");
        ExpectNear(last.a,0,1e-8,"end acceleration");
        ExpectNear(curve.at(0).v,0,1e-8,"start velocity");
        for(int i=0;i<=1000;++i) {
            auto x=curve.at(curve.duration*i/1000.);
            ExpectTrue(x.v>=-1e-8 && x.v<=5.000001 && x.a<=100.00001 && x.a>=-80.00001,"S limits");
        }
    }
}

int main()
{
    TestSCurve();
    {
        PvtPlanOptions o; o.smooth=true; o.cmdSpeed=5;
        std::vector<PvtAbsSegment> bad={{100,{0.5f,0,0,0},{5,0,0,0}}};
        ExpectTrue(smooth_pvt::stretchRequired({0,0,0,0},bad,o,{})>1.32,"detect hidden cubic overspeed");
        for(char about : {'X','Y','Z'}) {
            o.tcp.useTcpPathLength=true; o.tcp.rotAbout=about;
            o.tcp.offsetX=10; o.tcp.offsetY=4; o.tcp.offsetZ=3;
            auto kin=KinFromOpt(o);
            std::vector<double> start,end;
            kin.InverseLinear({0,0,0,0},0,0,0,0,start);
            kin.InverseLinear({0,0,0,0},10,0,0,90,end);
            std::vector<PvtAbsSegment> v; std::string e;
            bool ok=BuildPvtAbsSegments(start,{end},o,v,e);
            ExpectTrue(ok,"rotating TCP path");
            if(!ok) {std::fprintf(stderr,"%s\n",e.c_str()); continue;}
            ExpectTrue(smooth_pvt::stretchRequired(start,v,o,kin)<=1.000001,"TCP peaks");
            for(const auto& seg:v) {
                std::vector<double> q(seg.absPos.begin(),seg.absPos.end());
                double x,y,z; kin.ForwardTcp(q,x,y,z);
                ExpectTrue(std::hypot(y,z)<0.0001,"rotating TCP remains on chord");
                double w[3]={seg.axisSpeed[0],seg.axisSpeed[1],seg.axisSpeed[2]};
                smooth_pvt::addRotation(kin,q[3],seg.axisSpeed[3],w);
                ExpectTrue(std::hypot(w[1],w[2])<0.0001,"inverse TCP velocity");
            }
            ExpectNear(v.back().axisSpeed[3],0,1e-7,"final rotary speed");
        }
    }
    {
        PvtPlanOptions o; o.smooth=true; o.cmdSpeed=5;
        o.limits.axisSpeed={2,5,5,90};
        std::vector<PvtAbsSegment> v; std::string e;
        bool ok=BuildPvtAbsSegments({0,0,0,0},{{4,0,0,0},{0,0,0,0}},o,v,e);
        ExpectTrue(ok,"reversal");
        bool stop=false;
        for(const auto& a:v) {
            ExpectTrue(std::abs(a.axisSpeed[0])<=2.0001,"joint speed limited");
            if(a.absPos[0]==4 && a.axisSpeed[0]==0) stop=true;
        }
        ExpectTrue(stop,"sharp reversal stops");
        o.limits.axisSpeed.clear();
        o.limits.normalAccel=1;
        std::vector<std::vector<double>> circle;
        for(int i=1;i<=72;++i) circle.push_back({std::cos(i*kPi/36),std::sin(i*kPi/36),0,0});
        ok=BuildPvtAbsSegments({1,0,0,0},circle,o,v,e);
        ExpectTrue(ok && SumTicksMs(v,1)>6200,"unit radius normal acceleration cap");
        o.limits.axisAccel={0};
        ExpectTrue(!BuildPvtAbsSegments({1,0,0,0},circle,o,v,e) && v.empty(),"invalid axis limits");
    }
    {
        PvtPlanOptions o; o.smooth=true; o.cmdSpeed=5;
        std::string e; std::vector<PvtAbsSegment> v;
        for(int count : {1,72,720,7200}) {
            bool ok=BuildPvtAbsSegments({0,0,0,0},JointLinePoints(count,25./count),o,v,e);
            ExpectTrue(ok,"S line");
            if (!ok) continue;
            ExpectTrue(std::abs(SumTicksMs(v,1)-5100)<=1,"density independent duration");
            ExpectNear(v.back().axisSpeed[0],0,1e-8,"stop");
            ExpectNear(v.back().absPos[0],25,1e-6,"end");
            ExpectTrue(v.front().axisSpeed[0]<1,"ramp from rest");
            for(auto& seg:v) ExpectTrue(seg.ticks>0 && seg.axisSpeed[0]<=5.00001,"positive ticks and bounded velocity");
        }
    }
    TestCommandedVsActualTcpSpeed();
    TestArcPivotMislabeledTcpInputCripplesSpeed();
    TestDenseJointPathCoalesces();
    TestTcpPathLengthMatchesDistanceOverSpeed();
    TestExtremeMicroSegmentsLikeArcSampling();
    TestRejectsStructuralOverslowWithoutCoalesce();
    TestApproachFollowsTcpChord();

    if (gFail == 0) {
        std::fprintf(stdout, "All PvtTrajectoryPlan tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "%d test assertion(s) failed.\n", gFail);
    return 1;
}