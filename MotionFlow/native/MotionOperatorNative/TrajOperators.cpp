#include "TrajOperators.h"
#include "MotionOperators.h"

#include "MotionBoard.h"
#include "MotionOperators.h"
#include "PortPayload.h"
#include "TcpOffsetKinematics.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
const FlowOperatorContext* gTrajOperatorCtx = nullptr;

bool ResolvePointsForTraj(const FlowNode& node, std::vector<std::vector<double>>& out, std::string& err)
{
    return ResolvePointsInput(node, gTrajOperatorCtx, out, err);
}

std::string Param(const FlowNode& n, const char* key, const std::string& def = {})
{
    auto it = n.params.find(key);
    return it == n.params.end() ? def : it->second;
}

std::string PointsInput(const FlowNode& n, const std::string& def = "[]")
{
    auto wired = n.params.find("pointsIn");
    if (wired != n.params.end() && !wired->second.empty())
        return wired->second;
    return Param(n, "pointsJson", def);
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

bool ParseBool(const std::string& s, bool def)
{
    if (s == "true" || s == "1")
        return true;
    if (s == "false" || s == "0")
        return false;
    return def;
}

void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

bool ParseFlatVectorJson(const std::string& json, std::vector<double>& out, std::string& err)
{
    out.clear();
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '[') {
        err = "expected [ for point vector";
        return false;
    }
    ++i;
    while (i < json.size()) {
        SkipWs(json, i);
        if (i < json.size() && json[i] == ']') {
            ++i;
            return true;
        }
        size_t start = i;
        while (i < json.size() && json[i] != ',' && json[i] != ']')
            ++i;
        try {
            out.push_back(std::stod(json.substr(start, i - start)));
        } catch (...) {
            err = "invalid number in point vector";
            return false;
        }
        SkipWs(json, i);
        if (i < json.size() && json[i] == ',')
            ++i;
    }
    err = "unterminated point vector";
    return false;
}

bool ParsePointJson(const std::string& json, std::vector<double>& out, std::string& err)
{
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '[') {
        err = "expected point row [";
        return false;
    }
    size_t j = i + 1;
    SkipWs(json, j);
    if (j < json.size() && json[j] == '[') {
        std::vector<std::vector<double>> rows;
        if (!ParsePointsJson(json, rows, err))
            return false;
        if (rows.size() != 1) {
            err = "expected single point row";
            return false;
        }
        out = std::move(rows[0]);
        return true;
    }
    return ParseFlatVectorJson(json, out, err);
}

void PadRow(std::vector<double>& row, int axisCount)
{
    if (axisCount <= 0)
        return;
    if (static_cast<int>(row.size()) < axisCount)
        row.resize(static_cast<size_t>(axisCount), 0.0);
}

void PadPoints(std::vector<std::vector<double>>& pts, int axisCount)
{
    for (auto& r : pts)
        PadRow(r, axisCount);
}

std::string SerializePoints(const std::vector<std::vector<double>>& points)
{
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::fixed << std::setprecision(6);
    os << "[";
    for (size_t r = 0; r < points.size(); ++r) {
        if (r)
            os << ",";
        os << "[";
        for (size_t c = 0; c < points[r].size(); ++c) {
            if (c)
                os << ",";
            os << points[r][c];
        }
        os << "]";
    }
    os << "]";
    return os.str();
}

double Dist(const std::vector<double>& a, const std::vector<double>& b)
{
    const size_t n = std::min(a.size(), b.size());
    double s = 0;
    for (size_t i = 0; i < n; ++i) {
        const double d = a[i] - b[i];
        s += d * d;
    }
    return std::sqrt(s);
}

std::vector<double> Lerp(const std::vector<double>& a, const std::vector<double>& b, double t)
{
    const size_t n = std::max(a.size(), b.size());
    std::vector<double> o(n, 0.0);
    for (size_t i = 0; i < n; ++i) {
        const double va = i < a.size() ? a[i] : 0.0;
        const double vb = i < b.size() ? b[i] : 0.0;
        o[i] = va + (vb - va) * t;
    }
    return o;
}

void GetPlaneAxes(const std::string& plane, int& ax, int& ay)
{
    if (plane == "YZ") {
        ax = 1;
        ay = 2;
        return;
    }
    if (plane == "ZX" || plane == "XZ") {
        ax = 2;
        ay = 0;
        return;
    }
    ax = 0;
    ay = 1;
}

bool EmitSuccess(MotionBoard& board, std::vector<std::vector<double>> pts, const char* msg)
{
    PublishPointSeriesOutput(board, std::move(pts));
    board.SetLastMessage(msg);
    return true;
}

bool TrajLine(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<double> start, endRow;
    if (!ParsePointJson(Param(node, "startJson", "[0,0,0,0]"), start, err))
        return false;
    if (!ParsePointJson(Param(node, "endJson", "[10,0,0,0]"), endRow, err))
        return false;
    PadRow(start, axisCount);
    PadRow(endRow, axisCount);
    const std::string mode = Param(node, "mode", "spacing");
    const double stepLength = ParseDouble(Param(node, "stepLength"), 1.0);
    const int pointCount = std::max(2, ParseInt(Param(node, "pointCount"), 2));
    std::vector<std::vector<double>> out;
    if (mode == "count") {
        for (int i = 0; i < pointCount; ++i) {
            const double t = pointCount <= 1 ? 0.0 : static_cast<double>(i) / (pointCount - 1);
            out.push_back(Lerp(start, endRow, t));
        }
    } else {
        const double len = Dist(start, endRow);
        int n = len <= 1e-9 ? 1 : static_cast<int>(std::ceil(len / std::max(stepLength, 1e-9))) + 1;
        n = std::max(2, n);
        for (int i = 0; i < n; ++i) {
            const double t = n <= 1 ? 0.0 : static_cast<double>(i) / (n - 1);
            out.push_back(Lerp(start, endRow, t));
        }
    }
    return EmitSuccess(board, out, "Traj.Line");
}

bool TrajPolylineDensify(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    if (pts.size() < 2)
        return EmitSuccess(board, pts, "Traj.PolylineDensify");
    PadPoints(pts, axisCount);
    const double maxChord = ParseDouble(Param(node, "maxChord"), ParseDouble(Param(node, "spacing"), 1.0));
    std::vector<std::vector<double>> out;
    out.push_back(pts[0]);
    for (size_t s = 0; s + 1 < pts.size(); ++s) {
        const auto& a = pts[s];
        const auto& b = pts[s + 1];
        const double len = Dist(a, b);
        const int steps = len <= 1e-9 ? 0 : static_cast<int>(std::ceil(len / std::max(maxChord, 1e-9)));
        for (int i = 1; i <= steps; ++i) {
            const double t = static_cast<double>(i) / (steps + 1);
            out.push_back(Lerp(a, b, t));
        }
        out.push_back(b);
    }
    return EmitSuccess(board, out, "Traj.PolylineDensify");
}

bool TrajRectangle(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<double> center;
    if (!ParsePointJson(Param(node, "centerJson", "[0,0,0,0]"), center, err))
        return false;
    PadRow(center, axisCount);
    const double w = ParseDouble(Param(node, "width"), 10.0);
    const double h = ParseDouble(Param(node, "height"), 10.0);
    int ax, ay;
    GetPlaneAxes(Param(node, "plane", "XY"), ax, ay);
    const bool cw = ParseBool(Param(node, "clockwise"), true);
    const bool closed = ParseBool(Param(node, "closed"), true);
    const double hw = w * 0.5;
    const double hh = h * 0.5;
    const double cx = ax < static_cast<int>(center.size()) ? center[static_cast<size_t>(ax)] : 0.0;
    const double cy = ay < static_cast<int>(center.size()) ? center[static_cast<size_t>(ay)] : 0.0;
    const double corners[4][2] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
    std::vector<std::vector<double>> out;
    for (int i = 0; i < 4; ++i) {
        int idx = cw ? i : (3 - i);
        std::vector<double> p = center;
        PadRow(p, axisCount);
        p[static_cast<size_t>(ax)] = cx + corners[idx][0];
        p[static_cast<size_t>(ay)] = cy + corners[idx][1];
        out.push_back(std::move(p));
    }
    if (closed)
        out.push_back(out[0]);
    return EmitSuccess(board, out, "Traj.Rectangle");
}

void SampleArc(std::vector<std::vector<double>>& out, const std::vector<double>& center, int axisCount, int ax,
    int ay, double cx, double cy, double radius, double a0, double a1, double stepDeg)
{
    const double step = std::max(stepDeg, 0.1) * kPi / 180.0;
    const double dir = a1 >= a0 ? 1.0 : -1.0;
    double a = a0;
    const int guard = static_cast<int>(std::ceil(std::abs(a1 - a0) / step)) + 2;
    for (int i = 0; i < guard; ++i) {
        if ((dir > 0 && a > a1 + 1e-9) || (dir < 0 && a < a1 - 1e-9))
            break;
        std::vector<double> p = center;
        PadRow(p, axisCount);
        p[static_cast<size_t>(ax)] = cx + radius * std::cos(a);
        p[static_cast<size_t>(ay)] = cy + radius * std::sin(a);
        out.push_back(std::move(p));
        a += dir * step;
    }
    std::vector<double> pEnd = center;
    PadRow(pEnd, axisCount);
    pEnd[static_cast<size_t>(ax)] = cx + radius * std::cos(a1);
    pEnd[static_cast<size_t>(ay)] = cy + radius * std::sin(a1);
    out.push_back(std::move(pEnd));
}

bool TrajCircle(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<double> center;
    if (!ParsePointJson(Param(node, "centerJson", "[0,0,0,0]"), center, err))
        return false;
    PadRow(center, axisCount);
    int ax, ay;
    GetPlaneAxes(Param(node, "plane", "XY"), ax, ay);
    const double cx = ax < static_cast<int>(center.size()) ? center[static_cast<size_t>(ax)] : 0.0;
    const double cy = ay < static_cast<int>(center.size()) ? center[static_cast<size_t>(ay)] : 0.0;
    const double radius = ParseDouble(Param(node, "radius"), 5.0);
    const double startDeg = ParseDouble(Param(node, "startAngleDeg"), 0.0);
    const double sweepDeg = ParseDouble(Param(node, "sweepAngleDeg"), 360.0);
    const double stepDeg = ParseDouble(Param(node, "stepAngleDeg"), 5.0);
    const double a0 = startDeg * kPi / 180.0;
    const double a1 = (startDeg + sweepDeg) * kPi / 180.0;
    std::vector<std::vector<double>> out;
    SampleArc(out, center, axisCount, ax, ay, cx, cy, radius, a0, a1, stepDeg);
    return EmitSuccess(board, out, "Traj.Circle");
}

bool CircleFrom3Points(double x1, double y1, double x2, double y2, double x3, double y3, double& cx, double& cy,
    double& r)
{
    const double a = x1 - x2;
    const double b = y1 - y2;
    const double c = x1 - x3;
    const double d = y1 - y3;
    const double e = ((x1 * x1 - x2 * x2) + (y1 * y1 - y2 * y2)) * 0.5;
    const double f = ((x1 * x1 - x3 * x3) + (y1 * y1 - y3 * y3)) * 0.5;
    const double det = a * d - b * c;
    if (std::abs(det) < 1e-12)
        return false;
    cx = (e * d - b * f) / det;
    cy = (a * f - e * c) / det;
    r = std::hypot(x1 - cx, y1 - cy);
    return r > 1e-9;
}

bool TrajArc3Point(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<double> p1, p2, p3;
    if (!ParsePointJson(Param(node, "p1Json", "[0,0,0,0]"), p1, err))
        return false;
    if (!ParsePointJson(Param(node, "p2Json", "[5,5,0,0]"), p2, err))
        return false;
    if (!ParsePointJson(Param(node, "p3Json", "[10,0,0,0]"), p3, err))
        return false;
    PadRow(p1, axisCount);
    PadRow(p2, axisCount);
    PadRow(p3, axisCount);
    int ax, ay;
    GetPlaneAxes(Param(node, "plane", "XY"), ax, ay);
    const double x1 = p1[static_cast<size_t>(ax)], y1 = p1[static_cast<size_t>(ay)];
    const double x2 = p2[static_cast<size_t>(ax)], y2 = p2[static_cast<size_t>(ay)];
    const double x3 = p3[static_cast<size_t>(ax)], y3 = p3[static_cast<size_t>(ay)];
    double cx, cy, r;
    if (!CircleFrom3Points(x1, y1, x2, y2, x3, y3, cx, cy, r)) {
        err = "three points are collinear";
        return false;
    }
    const double a1 = std::atan2(y1 - cy, x1 - cx);
    const double am = std::atan2(y2 - cy, x2 - cx);
    const double a3 = std::atan2(y3 - cy, x3 - cx);
    auto angleBetween = [](double from, double to) {
        double d = to - from;
        while (d <= -kPi)
            d += 2 * kPi;
        while (d > kPi)
            d -= 2 * kPi;
        return d;
    };
    const double dCCW = angleBetween(a1, a3);
    const double midCCW = angleBetween(a1, am);
    const bool useCCW = (dCCW > 0 && midCCW > 0 && midCCW <= dCCW)
                        || (dCCW < 0 && (midCCW < 0 || midCCW > dCCW));
    const double aEnd = useCCW ? a3 : a3;
    const double sweep = useCCW ? dCCW : angleBetween(a1, a3);
    (void)sweep;
    std::vector<double> center = p1;
    std::vector<std::vector<double>> out;
    SampleArc(out, center, axisCount, ax, ay, cx, cy, r, a1, aEnd,
        ParseDouble(Param(node, "stepAngleDeg"), 5.0));
    return EmitSuccess(board, out, "Traj.Arc3Point");
}

std::vector<double> CatmullRom(const std::vector<double>& p0, const std::vector<double>& p1,
    const std::vector<double>& p2, const std::vector<double>& p3, double t, double tension)
{
    const double t2 = t * t;
    const double t3 = t2 * t;
    const size_t n = std::max({p0.size(), p1.size(), p2.size(), p3.size()});
    std::vector<double> o(n, 0.0);
    for (size_t i = 0; i < n; ++i) {
        const double v0 = i < p0.size() ? p0[i] : 0.0;
        const double v1 = i < p1.size() ? p1[i] : 0.0;
        const double v2 = i < p2.size() ? p2[i] : 0.0;
        const double v3 = i < p3.size() ? p3[i] : 0.0;
        const double s = (1.0 - tension) * 0.5;
        o[i] = 0.5
            * ((2.0 * v1) + (-v0 + v2) * s * t + (2.0 * v0 - 5.0 * v1 + 4.0 * v2 - v3) * s * t2
                + (-v0 + 3.0 * v1 - 3.0 * v2 + v3) * s * t3);
    }
    return o;
}

bool TrajSpline(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    if (pts.size() < 2) {
        err = "spline needs at least 2 points";
        return false;
    }
    PadPoints(pts, axisCount);
    const int samples = std::max(1, ParseInt(Param(node, "samplesPerSegment"), 8));
    const double tension = ParseDouble(Param(node, "tension"), 0.0);
    std::vector<std::vector<double>> out;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const auto& p0 = i > 0 ? pts[i - 1] : pts[i];
        const auto& p1 = pts[i];
        const auto& p2 = pts[i + 1];
        const auto& p3 = i + 2 < pts.size() ? pts[i + 2] : pts[i + 1];
        for (int s = 0; s < samples; ++s) {
            const double t = static_cast<double>(s) / samples;
            out.push_back(CatmullRom(p0, p1, p2, p3, t, tension));
        }
    }
    out.push_back(pts.back());
    return EmitSuccess(board, out, "Traj.Spline");
}

bool TrajBlendCorner(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    if (pts.size() < 3)
        return EmitSuccess(board, pts, "Traj.BlendCorner");
    PadPoints(pts, axisCount);
    int ax, ay;
    GetPlaneAxes(Param(node, "plane", "XY"), ax, ay);
    const double radius = ParseDouble(Param(node, "blendRadius"), 1.0);
    std::vector<std::vector<double>> out;
    out.push_back(pts.front());
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        const auto& A = pts[i - 1];
        const auto& B = pts[i];
        const auto& C = pts[i + 1];
        const double bax = (ax < static_cast<int>(A.size()) ? A[static_cast<size_t>(ax)] : 0)
            - (ax < static_cast<int>(B.size()) ? B[static_cast<size_t>(ax)] : 0);
        const double bay = (ay < static_cast<int>(A.size()) ? A[static_cast<size_t>(ay)] : 0)
            - (ay < static_cast<int>(B.size()) ? B[static_cast<size_t>(ay)] : 0);
        const double bcx = (ax < static_cast<int>(C.size()) ? C[static_cast<size_t>(ax)] : 0)
            - (ax < static_cast<int>(B.size()) ? B[static_cast<size_t>(ax)] : 0);
        const double bcy = (ay < static_cast<int>(C.size()) ? C[static_cast<size_t>(ay)] : 0)
            - (ay < static_cast<int>(B.size()) ? B[static_cast<size_t>(ay)] : 0);
        const double len1 = std::hypot(bax, bay);
        const double len2 = std::hypot(bcx, bcy);
        const double trim = std::min(radius, std::min(len1, len2) * 0.49);
        if (trim <= 1e-6 || len1 <= 1e-9 || len2 <= 1e-9) {
            out.push_back(B);
            continue;
        }
        std::vector<double> enter = B, exit = B;
        PadRow(enter, axisCount);
        PadRow(exit, axisCount);
        enter[static_cast<size_t>(ax)] += (bax / len1) * trim;
        enter[static_cast<size_t>(ay)] += (bay / len1) * trim;
        exit[static_cast<size_t>(ax)] += (bcx / len2) * trim;
        exit[static_cast<size_t>(ay)] += (bcy / len2) * trim;
        out.push_back(enter);
        const int arcSteps = std::max(4, static_cast<int>(std::ceil(trim * 8)));
        for (int s = 1; s < arcSteps; ++s) {
            const double t = static_cast<double>(s) / arcSteps;
            out.push_back(Lerp(enter, exit, t));
        }
        out.push_back(exit);
    }
    out.push_back(pts.back());
    return EmitSuccess(board, out, "Traj.BlendCorner");
}

bool TrajResample(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    if (pts.size() < 2)
        return EmitSuccess(board, pts, "Traj.Resample");
    PadPoints(pts, axisCount);
    const double spacing = std::max(ParseDouble(Param(node, "spacing"), 1.0), 1e-9);
    const bool includeEndpoints = ParseBool(Param(node, "includeEndpoints"), true);
    std::vector<double> cum = {0};
    for (size_t i = 1; i < pts.size(); ++i)
        cum.push_back(cum.back() + Dist(pts[i - 1], pts[i]));
    const double total = cum.back();
    std::vector<std::vector<double>> out;
    if (includeEndpoints)
        out.push_back(pts[0]);
    for (double d = spacing; d < total; d += spacing) {
        size_t seg = 1;
        while (seg < cum.size() && cum[seg] < d)
            ++seg;
        if (seg >= cum.size())
            break;
        const double segLen = cum[seg] - cum[seg - 1];
        const double t = segLen <= 1e-9 ? 0.0 : (d - cum[seg - 1]) / segLen;
        out.push_back(Lerp(pts[seg - 1], pts[seg], t));
    }
    if (includeEndpoints)
        out.push_back(pts.back());
    return EmitSuccess(board, out, "Traj.Resample");
}

bool TrajRotate(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    std::vector<double> center;
    if (!ParsePointJson(Param(node, "centerJson", "[0,0,0,0]"), center, err))
        return false;
    PadPoints(pts, axisCount);
    PadRow(center, axisCount);
    int ax, ay;
    GetPlaneAxes(Param(node, "plane", "XY"), ax, ay);
    const double ang = ParseDouble(Param(node, "angleDeg"), 0.0) * kPi / 180.0;
    const double c = std::cos(ang), s = std::sin(ang);
    const double cx = ax < static_cast<int>(center.size()) ? center[static_cast<size_t>(ax)] : 0.0;
    const double cy = ay < static_cast<int>(center.size()) ? center[static_cast<size_t>(ay)] : 0.0;
    for (auto& p : pts) {
        PadRow(p, axisCount);
        double x = p[static_cast<size_t>(ax)] - cx;
        double y = p[static_cast<size_t>(ay)] - cy;
        p[static_cast<size_t>(ax)] = cx + x * c - y * s;
        p[static_cast<size_t>(ay)] = cy + x * s + y * c;
    }
    return EmitSuccess(board, pts, "Traj.Rotate");
}

bool TrajScale(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    std::vector<double> center;
    if (!ParsePointJson(Param(node, "centerJson", "[0,0,0,0]"), center, err))
        return false;
    std::vector<double> scale;
    if (!ParsePointJson(Param(node, "scaleJson", "[1,1,1,1]"), scale, err))
        return false;
    PadPoints(pts, axisCount);
    PadRow(center, axisCount);
    PadRow(scale, axisCount);
    for (auto& p : pts) {
        PadRow(p, axisCount);
        for (size_t i = 0; i < p.size(); ++i) {
            const double c = i < center.size() ? center[i] : 0.0;
            const double sc = i < scale.size() ? scale[i] : 1.0;
            p[i] = c + (p[i] - c) * sc;
        }
    }
    return EmitSuccess(board, pts, "Traj.Scale");
}

bool TrajReverse(const FlowNode& node, MotionBoard& board, std::string& err)
{
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    std::reverse(pts.begin(), pts.end());
    return EmitSuccess(board, pts, "Traj.Reverse");
}

bool TrajConcatenate(const FlowNode& node, MotionBoard& board, std::string& err)
{
    std::vector<std::vector<double>> a, b;
    if (!ParsePointsJson(Param(node, "firstJson", "[]"), a, err))
        return false;
    if (!ParsePointsJson(Param(node, "secondJson", "[]"), b, err))
        return false;
    const bool skipDup = ParseBool(Param(node, "skipDuplicateJoin"), true);
    if (skipDup && !a.empty() && !b.empty() && Dist(a.back(), b.front()) < 1e-6)
        b.erase(b.begin());
    a.insert(a.end(), b.begin(), b.end());
    return EmitSuccess(board, a, "Traj.Concatenate");
}

bool TrajSpiral(const FlowNode& node, MotionBoard& board, std::string& err)
{
    (void)err;
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<double> center;
    if (!ParsePointJson(Param(node, "centerJson", "[0,0,0,0]"), center, err))
        return false;
    PadRow(center, axisCount);
    int ax, ay;
    GetPlaneAxes(Param(node, "plane", "XY"), ax, ay);
    const double cx = center[static_cast<size_t>(ax)];
    const double cy = center[static_cast<size_t>(ay)];
    const double r0 = ParseDouble(Param(node, "startRadius"), 0.0);
    const double r1 = ParseDouble(Param(node, "endRadius"), 10.0);
    const double turns = std::max(ParseDouble(Param(node, "turns"), 2.0), 0.01);
    const double stepDeg = std::max(ParseDouble(Param(node, "stepAngleDeg"), 5.0), 0.1);
    const double thetaEnd = turns * 2.0 * kPi;
    const double step = stepDeg * kPi / 180.0;
    std::vector<std::vector<double>> out;
    for (double th = 0.0; th <= thetaEnd + 1e-9; th += step) {
        const double u = thetaEnd <= 1e-9 ? 0.0 : th / thetaEnd;
        const double r = r0 + (r1 - r0) * u;
        std::vector<double> p = center;
        p[static_cast<size_t>(ax)] = cx + r * std::cos(th);
        p[static_cast<size_t>(ay)] = cy + r * std::sin(th);
        out.push_back(std::move(p));
    }
    return EmitSuccess(board, out, "Traj.Spiral");
}

bool TrajHelix(const FlowNode& node, MotionBoard& board, std::string& err)
{
    (void)err;
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<double> center;
    if (!ParsePointJson(Param(node, "centerJson", "[0,0,0,0]"), center, err))
        return false;
    PadRow(center, axisCount);
    int ax, ay;
    GetPlaneAxes(Param(node, "plane", "XY"), ax, ay);
    const int helixAxis = ParseInt(Param(node, "helixAxis"), 2);
    const double cx = center[static_cast<size_t>(ax)];
    const double cy = center[static_cast<size_t>(ay)];
    const double z0 = helixAxis >= 0 && helixAxis < axisCount ? center[static_cast<size_t>(helixAxis)] : 0.0;
    const double radius = ParseDouble(Param(node, "radius"), 5.0);
    const double pitch = ParseDouble(Param(node, "pitch"), 2.0);
    const double turns = std::max(ParseDouble(Param(node, "turns"), 1.0), 0.01);
    const double stepDeg = std::max(ParseDouble(Param(node, "stepAngleDeg"), 5.0), 0.1);
    const double thetaEnd = turns * 2.0 * kPi;
    const double step = stepDeg * kPi / 180.0;
    std::vector<std::vector<double>> out;
    for (double th = 0.0; th <= thetaEnd + 1e-9; th += step) {
        std::vector<double> p = center;
        PadRow(p, axisCount);
        p[static_cast<size_t>(ax)] = cx + radius * std::cos(th);
        p[static_cast<size_t>(ay)] = cy + radius * std::sin(th);
        if (helixAxis >= 0 && helixAxis < axisCount)
            p[static_cast<size_t>(helixAxis)] = z0 + pitch * th / (2.0 * kPi);
        out.push_back(std::move(p));
    }
    return EmitSuccess(board, out, "Traj.Helix");
}

bool TrajOutwardNormalAxis(const FlowNode& node, MotionBoard& board, std::string& err)
{
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    if (pts.empty()) {
        const bool hasWire = gTrajOperatorCtx && gTrajOperatorCtx->wiredInputs &&
            (gTrajOperatorCtx->wiredInputs->count("pointsIn") ||
                gTrajOperatorCtx->wiredInputs->count("pointsJson"));
        err = hasWire ? "upstream points empty (Arc/Helix output missing; parallel exec race if Native not updated)"
                      : "pointsJson empty; wire pointsIn from Traj output or fill pointsJson";
        return false;
    }

    const int axisCount = std::max(ParseInt(Param(node, "axisCount"), 4), static_cast<int>(pts[0].size()));
    const int normalAxis = ParseInt(Param(node, "normalAxis"), 3);
    const double normalOffsetDeg = ParseDouble(Param(node, "normalOffsetDeg"), 0.0);
    constexpr int kAx = 0;
    constexpr int kAy = 1;

    const size_t n = pts.size();
    std::vector<double> rawRad(n, 0.0);
    for (size_t i = 0; i < n; ++i) {
        PadRow(pts[i], axisCount);
        double tx = 0.0;
        double ty = 0.0;
        if (n == 1) {
            tx = 1.0;
            ty = 0.0;
        } else if (i == 0) {
            tx = pts[1][kAx] - pts[0][kAx];
            ty = pts[1][kAy] - pts[0][kAy];
        } else if (i + 1 == n) {
            tx = pts[i][kAx] - pts[i - 1][kAx];
            ty = pts[i][kAy] - pts[i - 1][kAy];
        } else {
            tx = pts[i + 1][kAx] - pts[i - 1][kAx];
            ty = pts[i + 1][kAy] - pts[i - 1][kAy];
        }
        const double len = std::hypot(tx, ty);
        if (len < 1e-12) {
            if (i > 0)
                rawRad[i] = rawRad[i - 1];
            else if (n > 1)
                rawRad[i] = std::atan2(pts[i][kAy], pts[i][kAx]);
            else
                rawRad[i] = 0.0;
            continue;
        }
        tx /= len;
        ty /= len;
        // 平面内曲线外法向（相对切向逆时针 90°），与圆柱螺旋线 CCW 外法向一致
        rawRad[i] = std::atan2(-tx, ty);
    }

    double thAccum = rawRad[0];
    double prevRaw = rawRad[0];
    for (size_t i = 0; i < n; ++i) {
        if (i > 0) {
            double raw = rawRad[i];
            double d = raw - prevRaw;
            if (d > kPi)
                d -= 2.0 * kPi;
            if (d < -kPi)
                d += 2.0 * kPi;
            thAccum += d;
            prevRaw = raw;
        }
        if (normalAxis >= 0 && normalAxis < axisCount)
            pts[i][static_cast<size_t>(normalAxis)] = thAccum * 180.0 / kPi + normalOffsetDeg;
    }
    return EmitSuccess(board, pts, "Traj.OutwardNormalAxis");
}


bool TrajPlanarCurve(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const auto plane = Param(node, "plane", "XY");
    int ax, ay;
    GetPlaneAxes(plane, ax, ay);
    int axes, segments, count = 1;
    double width, height;
    auto read = [&](const char* name, const char* fallback, auto& value) {
        std::istringstream input(Param(node, name, fallback));
        input.imbue(std::locale::classic());
        return (input >> value) && (input >> std::ws).eof();
    };
    const bool wave = node.type == "Traj.SineWave";
    const bool rose = node.type == "Traj.Rose";
    if ((plane != "XY" && plane != "YZ" && plane != "ZX" && plane != "XZ") ||
        !read("axisCount", "4", axes) || axes < 2 || axes > 32 || ax >= axes || ay >= axes ||
        !read("width", "40", width) || !read("height", "24", height) ||
        !std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 ||
        (wave && !read("cycles", "3", count)) || (rose && !read("order", "5", count)) ||
        count < 1 || count > 100 || !read("segments", "360", segments) ||
        segments < 12 * count || segments > 10000) {
        err = "Invalid plane, axes (2..32), dimensions (>0), frequency (1..100) or segments (12 per cycle/order minimum, 10000 maximum)";
        return false;
    }
    std::vector<double> center;
    if (!ParsePointJson(Param(node, "centerJson", "[0,0,0,0]"), center, err))
        return false;
    center.resize(axes, 0.0);
    std::vector<std::vector<double>> out;
    out.reserve(segments + 1);
    // Odd-order roses close after pi. Avoid traversing the same petals twice.
    const double period = rose && count % 2 ? kPi : 2 * kPi;
    for (int i = 0; i <= segments; ++i) {
        const double u = static_cast<double>(i) / segments;
        const double t = period * u;
        double x = std::cos(t), y = std::sin(t);
        if (wave) {
            x = 2 * u - 1;
            y = i == segments ? 0 : std::sin(count * t);
        } else if (rose) {
            const double r = std::cos(count * t);
            x *= r;
            y *= r;
        } else if (node.type == "Traj.FigureEight") {
            x = std::sin(t);
            y = std::sin(2 * t);
        }
        auto point = center;
        point[ax] += width * 0.5 * x;
        point[ay] += height * 0.5 * y;
        if (!std::isfinite(point[ax]) || !std::isfinite(point[ay])) {
            err = "Curve coordinate overflow";
            return false;
        }
        out.push_back(std::move(point));
    }
    if (!wave)
        out.back() = out.front();
    return EmitSuccess(board, std::move(out), node.type.c_str());
}

bool TrajZigzag(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    std::vector<double> center;
    if (!ParsePointJson(Param(node, "centerJson", "[0,0,0,0]"), center, err))
        return false;
    PadRow(center, axisCount);
    int ax, ay;
    GetPlaneAxes(Param(node, "plane", "XY"), ax, ay);
    const double cx = center[static_cast<size_t>(ax)];
    const double cy = center[static_cast<size_t>(ay)];
    const double w = ParseDouble(Param(node, "width"), 20.0);
    const double h = ParseDouble(Param(node, "height"), 10.0);
    const double spacing = std::max(ParseDouble(Param(node, "lineSpacing"), 1.0), 1e-6);
    const double xmin = cx - w * 0.5;
    const double xmax = cx + w * 0.5;
    const double ymin = cy - h * 0.5;
    const double ymax = cy + h * 0.5;
    std::vector<std::vector<double>> out;
    int lineIdx = 0;
    for (double y = ymin; y <= ymax + 1e-9; y += spacing, ++lineIdx) {
        std::vector<double> p0 = center, p1 = center;
        PadRow(p0, axisCount);
        PadRow(p1, axisCount);
        p0[static_cast<size_t>(ax)] = lineIdx % 2 == 0 ? xmin : xmax;
        p1[static_cast<size_t>(ax)] = lineIdx % 2 == 0 ? xmax : xmin;
        p0[static_cast<size_t>(ay)] = y;
        p1[static_cast<size_t>(ay)] = y;
        out.push_back(std::move(p0));
        out.push_back(std::move(p1));
    }
    return EmitSuccess(board, out, "Traj.Zigzag");
}

double PathLength(const std::vector<std::vector<double>>& pts)
{
    double len = 0;
    for (size_t i = 1; i < pts.size(); ++i)
        len += Dist(pts[i - 1], pts[i]);
    return len;
}

double RowAt(const std::vector<double>& q, int i)
{
    return i >= 0 && i < static_cast<int>(q.size()) ? q[static_cast<size_t>(i)] : 0.0;
}

double LerpAngleDeg(double a, double b, double t)
{
    double d = b - a;
    while (d > 180.0)
        d -= 360.0;
    while (d < -180.0)
        d += 360.0;
    return a + d * t;
}

bool KinFromNode(const FlowNode& node, TcpOffsetKinematics4& kin, std::string& err)
{
    return LoadTcpKinFromFlow(gTrajOperatorCtx, node, kin, err);
}

void WaypointTcp(const TcpOffsetKinematics4& kin, const std::string& inputMode, const std::vector<double>& j,
    double& tx, double& ty, double& tz, double& th)
{
    th = RowAt(j, kin.rotAxis);
    if (inputMode == "tcp") {
        tx = RowAt(j, 0);
        ty = RowAt(j, 1);
        tz = RowAt(j, 2);
        return;
    }
    kin.ForwardTcp(j, tx, ty, tz);
}

/** 将一路点规范为关节坐标（tcp 模式时 0-2 为刀尖，需逆解为枢轴）。 */
void JointFromWaypoint(const TcpOffsetKinematics4& kin, const std::string& inputMode,
    const std::vector<double>& waypoint, int axisCount, std::vector<double>& out)
{
    double tx = 0., ty = 0., tz = 0., th = 0.;
    WaypointTcp(kin, inputMode, waypoint, tx, ty, tz, th);
    kin.InverseLinear(waypoint, tx, ty, tz, th, out);
    PadRow(out, axisCount);
}

void JointAlongTcpSegment(const TcpOffsetKinematics4& kin, const std::vector<double>& ja,
    const std::vector<double>& jb, double tx, double ty, double tz, double th, double t, int axisCount,
    std::vector<double>& out)
{
    kin.InverseLinear(ja, tx, ty, tz, th, out);
    PadRow(out, axisCount);
    for (int i = 0; i < axisCount; ++i) {
        if (i == 0 || i == 1 || i == 2 || i == kin.rotAxis)
            continue;
        const double va = RowAt(ja, i);
        const double vb = RowAt(jb, i);
        out[static_cast<size_t>(i)] = va + (vb - va) * t;
    }
}

/** 沿输入折线按 TCP 弧长等距 stepMm 重采样（与输入路点密度无关，避免 0.1° 弧 × stepMm=1 → 数千点）。 */
bool ResamplePolylineUniformTcpStep(const TcpOffsetKinematics4& kin, const std::string& inputMode,
    const std::vector<std::vector<double>>& pts, double stepMm, int axisCount,
    std::vector<std::vector<double>>& out, double& tcpLenOut)
{
    out.clear();
    tcpLenOut = 0.;
    if (pts.empty())
        return true;
  const double step = std::max(stepMm, 1e-9);
    std::vector<std::vector<double>> joints;
    joints.reserve(pts.size());
    std::vector<double> cum;
    cum.reserve(pts.size());
    cum.push_back(0.);
    for (const auto& wp : pts) {
        std::vector<double> j;
        JointFromWaypoint(kin, inputMode, wp, axisCount, j);
        if (!joints.empty())
            cum.push_back(cum.back() + kin.TcpDistance(joints.back(), j));
        joints.push_back(std::move(j));
    }
    tcpLenOut = cum.back();
    if (joints.size() == 1) {
        out.push_back(joints[0]);
        return true;
    }

    auto sampleAt = [&](double s, std::vector<double>& row) {
        s = std::clamp(s, 0., tcpLenOut);
        if (s <= 1e-12) {
            row = joints.front();
            return;
        }
        if (s >= tcpLenOut - 1e-12) {
            row = joints.back();
            return;
        }
        size_t seg = 0;
        for (; seg + 1 < cum.size(); ++seg) {
            if (cum[seg + 1] >= s - 1e-12)
                break;
        }
        const double s0 = cum[seg];
        const double s1 = cum[seg + 1];
        const double t = s1 > s0 + 1e-12 ? (s - s0) / (s1 - s0) : 0.;
        const auto& ja = joints[seg];
        const auto& jb = joints[seg + 1];
        double tx0 = 0., ty0 = 0., tz0 = 0., th0 = 0.;
        double tx1 = 0., ty1 = 0., tz1 = 0., th1 = 0.;
        kin.ForwardTcp(ja, tx0, ty0, tz0);
        th0 = RowAt(ja, kin.rotAxis);
        kin.ForwardTcp(jb, tx1, ty1, tz1);
        th1 = RowAt(jb, kin.rotAxis);
        const double tx = tx0 + (tx1 - tx0) * t;
        const double ty = ty0 + (ty1 - ty0) * t;
        const double tz = tz0 + (tz1 - tz0) * t;
        const double th = LerpAngleDeg(th0, th1, t);
        JointAlongTcpSegment(kin, ja, jb, tx, ty, tz, th, t, axisCount, row);
    };

    out.reserve(static_cast<size_t>(std::ceil(tcpLenOut / step)) + 2);
    for (double s = 0.; s < tcpLenOut - 1e-9; s += step) {
        std::vector<double> row;
        sampleAt(s, row);
        out.push_back(std::move(row));
    }
    std::vector<double> rowEnd;
    sampleAt(tcpLenOut, rowEnd);
    out.push_back(std::move(rowEnd));
    return true;
}

void AppendTcpDensifiedSegment(const TcpOffsetKinematics4& kin, const std::string& inputMode,
    const std::vector<double>& ja, const std::vector<double>& jb, double stepMm, int axisCount,
    std::vector<std::vector<double>>& out, bool skipFirstPoint)
{
    double tx0 = 0., ty0 = 0., tz0 = 0., th0 = 0.;
    double tx1 = 0., ty1 = 0., tz1 = 0., th1 = 0.;
    WaypointTcp(kin, inputMode, ja, tx0, ty0, tz0, th0);
    WaypointTcp(kin, inputMode, jb, tx1, ty1, tz1, th1);
    std::vector<double> j0 = ja;
    std::vector<double> j1 = jb;
    PadRow(j0, axisCount);
    PadRow(j1, axisCount);
    const double tcpLen = kin.TcpDistance(j0, j1);
    const int steps = tcpLen <= 1e-9 ? 0
                                             : static_cast<int>(
                                                   std::ceil(tcpLen / std::max(stepMm, 1e-9)));
    if (!skipFirstPoint) {
        std::vector<double> row;
        JointAlongTcpSegment(kin, ja, jb, tx0, ty0, tz0, th0, 0.0, axisCount, row);
        out.push_back(std::move(row));
    }
    for (int k = 1; k <= steps; ++k) {
        const double t = static_cast<double>(k) / static_cast<double>(steps + 1);
        const double tx = tx0 + (tx1 - tx0) * t;
        const double ty = ty0 + (ty1 - ty0) * t;
        const double tz = tz0 + (tz1 - tz0) * t;
        const double th = LerpAngleDeg(th0, th1, t);
        std::vector<double> row;
        JointAlongTcpSegment(kin, ja, jb, tx, ty, tz, th, t, axisCount, row);
        out.push_back(std::move(row));
    }
    std::vector<double> rowEnd;
    JointAlongTcpSegment(kin, ja, jb, tx1, ty1, tz1, th1, 1.0, axisCount, rowEnd);
    out.push_back(std::move(rowEnd));
}

bool TrajTcpSpeed4Axis(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = std::max(4, ParseInt(Param(node, "axisCount"), 4));
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    if (pts.empty()) {
        err = "pointsJson empty";
        return false;
    }
    PadPoints(pts, axisCount);
    TcpOffsetKinematics4 kin;
    if (!KinFromNode(node, kin, err))
        return false;
    const std::string inputMode = Param(node, "inputMode", "joint");
    if (pts.size() == 1) {
        std::vector<double> row;
        JointFromWaypoint(kin, inputMode, pts[0], axisCount, row);
        return EmitSuccess(board, {std::move(row)}, "Traj.TcpSpeed4Axis");
    }
    const double stepMm = ParseDouble(Param(node, "stepMm"), ParseDouble(Param(node, "stepLength"), 1.0));
    std::vector<std::vector<double>> out;
    double tcpLen = 0.;
    if (!ResamplePolylineUniformTcpStep(kin, inputMode, pts, stepMm, axisCount, out, tcpLen)) {
        err = "TcpSpeed resample failed";
        return false;
    }
    const size_t outCount = out.size();
    PublishPointSeriesOutput(board, std::move(out));
    board.SetLastMessage("Traj.TcpSpeed4Axis tcpLen=" + std::to_string(tcpLen) + " points=" +
                         std::to_string(outCount));
    return true;
}

bool TrajPathMetrics(const FlowNode& node, MotionBoard& board, std::string& err)
{
    std::vector<std::vector<double>> pts;
    if (!ResolvePointsForTraj(node, pts, err))
        return false;
    const int axisCount = std::max(1, ParseInt(Param(node, "axisCount"), 4));
    PadPoints(pts, axisCount);
    std::vector<double> vmin(static_cast<size_t>(axisCount), 0), vmax(static_cast<size_t>(axisCount), 0);
    if (!pts.empty()) {
        vmin = pts[0];
        vmax = pts[0];
        PadRow(vmin, axisCount);
        PadRow(vmax, axisCount);
        for (const auto& p : pts) {
            for (int i = 0; i < axisCount; ++i) {
                const double v = i < static_cast<int>(p.size()) ? p[static_cast<size_t>(i)] : 0.0;
                vmin[static_cast<size_t>(i)] = std::min(vmin[static_cast<size_t>(i)], v);
                vmax[static_cast<size_t>(i)] = std::max(vmax[static_cast<size_t>(i)], v);
            }
        }
    }
    std::ostringstream os;
    os << "{\"pointCount\":" << pts.size() << ",\"pathLength\":" << PathLength(pts) << ",\"bboxMin\":[";
    for (int i = 0; i < axisCount; ++i) {
        if (i)
            os << ",";
        os << vmin[static_cast<size_t>(i)];
    }
    os << "],\"bboxMax\":[";
    for (int i = 0; i < axisCount; ++i) {
        if (i)
            os << ",";
        os << vmax[static_cast<size_t>(i)];
    }
    os << "]}";
    board.SetLastDataJson(os.str());
    board.SetLastMessage("Traj.PathMetrics");
    return true;
}

bool ReadTextFile(const std::string& path, std::string& out, std::string& err)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open file: " + path;
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

std::vector<std::vector<double>> ParseCsvPoints(const std::string& text, char delim, int skipRows, int axisCount,
    std::string& err)
{
    std::vector<std::vector<double>> out;
    std::istringstream stream(text);
    std::string line;
    int row = 0;
    while (std::getline(stream, line)) {
        if (line.empty())
            continue;
        if (row++ < skipRows)
            continue;
        std::vector<double> rowVals;
        std::string cell;
        std::istringstream ls(line);
        while (std::getline(ls, cell, delim)) {
            if (cell.empty())
                continue;
            try {
                rowVals.push_back(std::stod(cell));
            } catch (...) {
                err = "invalid CSV number: " + cell;
                return {};
            }
        }
        if (rowVals.empty())
            continue;
        PadRow(rowVals, axisCount);
        out.push_back(std::move(rowVals));
    }
    if (out.empty())
        err = "CSV produced no points";
    return out;
}

bool TrajFromCsv(const FlowNode& node, MotionBoard& board, std::string& err)
{
    const int axisCount = ParseInt(Param(node, "axisCount"), 4);
    const int skipRows = ParseInt(Param(node, "skipHeaderRows"), 0);
    std::string delim = Param(node, "delimiter", ",");
    const char d = delim.empty() ? ',' : delim[0];
    std::string text = Param(node, "csvText");
    const auto path = Param(node, "filePath");
    if (!path.empty()) {
        if (!ReadTextFile(path, text, err))
            return false;
    }
    if (text.empty()) {
        err = "csvText or filePath required";
        return false;
    }
    auto pts = ParseCsvPoints(text, d, skipRows, axisCount, err);
    if (pts.empty())
        return false;
    return EmitSuccess(board, pts, "Traj.FromCsv");
}

} // namespace

bool ExecuteTrajOperator(const std::string& type, const FlowNode& node, MotionBoard& board, std::string& err,
    FlowOperatorContext* ctx)
{
    struct CtxGuard {
        explicit CtxGuard(FlowOperatorContext* c) { gTrajOperatorCtx = c; }
        ~CtxGuard() { gTrajOperatorCtx = nullptr; }
    } ctxGuard(ctx);
    if (type == "Traj.Line")
        return TrajLine(node, board, err);
    if (type == "Traj.PolylineDensify")
        return TrajPolylineDensify(node, board, err);
    if (type == "Traj.Rectangle")
        return TrajRectangle(node, board, err);
    if (type == "Traj.Circle")
        return TrajCircle(node, board, err);
    if (type == "Traj.Arc3Point")
        return TrajArc3Point(node, board, err);
    if (type == "Traj.Spline")
        return TrajSpline(node, board, err);
    if (type == "Traj.BlendCorner")
        return TrajBlendCorner(node, board, err);
    if (type == "Traj.Resample")
        return TrajResample(node, board, err);
    if (type == "Traj.Rotate")
        return TrajRotate(node, board, err);
    if (type == "Traj.Scale")
        return TrajScale(node, board, err);
    if (type == "Traj.Reverse")
        return TrajReverse(node, board, err);
    if (type == "Traj.Concatenate")
        return TrajConcatenate(node, board, err);
    if (type == "Traj.Spiral")
        return TrajSpiral(node, board, err);
    if (type == "Traj.Helix")
        return TrajHelix(node, board, err);
    if (type == "Traj.OutwardNormalAxis" || type == "Traj.HelixFourthAxis")
        return TrajOutwardNormalAxis(node, board, err);
    if (type == "Traj.TcpSpeed4Axis")
        return TrajTcpSpeed4Axis(node, board, err);
    if (type == "Traj.Ellipse" || type == "Traj.SineWave" || type == "Traj.FigureEight" || type == "Traj.Rose")
        return TrajPlanarCurve(node, board, err);
    if (type == "Traj.Zigzag")
        return TrajZigzag(node, board, err);
    if (type == "Traj.PathMetrics")
        return TrajPathMetrics(node, board, err);
    if (type == "Traj.FromCsv")
        return TrajFromCsv(node, board, err);
    err = "unknown traj operator: " + type;
    return false;
}