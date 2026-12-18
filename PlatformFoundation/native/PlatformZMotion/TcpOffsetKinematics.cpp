#include "TcpOffsetKinematics.h"

#include <cmath>
#include <cctype>

namespace {

constexpr double kPi = 3.14159265358979323846;

double Row(const std::vector<double>& q, int i)
{
    return i >= 0 && i < static_cast<int>(q.size()) ? q[static_cast<size_t>(i)] : 0.0;
}

void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

} // namespace

bool ParseFlatArray(const std::string& json, std::vector<double>& out)
{
    out.clear();
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '[')
        return false;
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
        if (start == i)
            return false;
        try {
            out.push_back(std::stod(json.substr(start, i - start)));
        } catch (...) {
            return false;
        }
        SkipWs(json, i);
        if (i < json.size() && json[i] == ',')
            ++i;
    }
    return false;
}

void TcpOffsetKinematics4::RotatedOffset(double thetaDeg, double& ox, double& oy, double& oz) const
{
    const double r = thetaDeg * kPi / 180.0;
    const double c = std::cos(r);
    const double s = std::sin(r);
    const double lx = offsetX;
    const double ly = offsetY;
    const double lz = offsetZ;
    const char a = static_cast<char>(std::toupper(static_cast<unsigned char>(rotAbout)));
    if (a == 'Y') {
        ox = lx * c + lz * s;
        oy = ly;
        oz = -lx * s + lz * c;
        return;
    }
    if (a == 'X') {
        ox = lx;
        oy = ly * c - lz * s;
        oz = ly * s + lz * c;
        return;
    }
    ox = lx * c - ly * s;
    oy = lx * s + ly * c;
    oz = lz;
}

void TcpOffsetKinematics4::ForwardTcp(const std::vector<double>& joint, double& tx, double& ty, double& tz) const
{
    double ox = 0., oy = 0., oz = 0.;
    RotatedOffset(Row(joint, rotAxis), ox, oy, oz);
    tx = Row(joint, 0) + ox;
    ty = Row(joint, 1) + oy;
    tz = Row(joint, 2) + oz;
}

void TcpOffsetKinematics4::InverseLinear(const std::vector<double>& jointIn, double tx, double ty, double tz,
    double thetaDeg, std::vector<double>& jointOut) const
{
    jointOut = jointIn;
    if (jointOut.size() < static_cast<size_t>(rotAxis) + 1)
        jointOut.resize(static_cast<size_t>(rotAxis) + 1, 0.0);
    double ox = 0., oy = 0., oz = 0.;
    RotatedOffset(thetaDeg, ox, oy, oz);
    jointOut[0] = tx - ox;
    jointOut[1] = ty - oy;
    jointOut[2] = tz - oz;
    jointOut[static_cast<size_t>(rotAxis)] = thetaDeg;
}

double TcpOffsetKinematics4::TcpDistance(const std::vector<double>& a, const std::vector<double>& b) const
{
    double ax = 0., ay = 0., az = 0., bx = 0., by = 0., bz = 0.;
    ForwardTcp(a, ax, ay, az);
    ForwardTcp(b, bx, by, bz);
    const double dx = bx - ax;
    const double dy = by - ay;
    const double dz = bz - az;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

double TcpOffsetKinematics4::TcpSynthesisLengthMm(const std::vector<double>& from, const std::vector<double>& to,
    int axisCount) const
{
    if (axisCount <= 0)
        return 0.;
    double sumSq = 0.;
    for (int i = 0; i < axisCount; ++i) {
        if (i == rotAxis) {
            std::vector<double> rotTo = from;
            if (rotTo.size() < to.size())
                rotTo.resize(to.size(), 0.);
            if (static_cast<int>(rotTo.size()) <= i)
                rotTo.resize(static_cast<size_t>(i) + 1, 0.);
            rotTo[static_cast<size_t>(i)] = Row(to, i);
            const double dTcp = TcpDistance(from, rotTo);
            sumSq += dTcp * dTcp;
        } else {
            const double d = Row(to, i) - Row(from, i);
            sumSq += d * d;
        }
    }
    return std::sqrt(sumSq);
}

bool ParseOffsetJson(const std::string& json, double& ox, double& oy, double& oz)
{
    std::vector<double> v;
    if (!ParseFlatArray(json, v) || v.empty())
        return false;
    ox = v[0];
    oy = v.size() > 1 ? v[1] : 0.;
    oz = v.size() > 2 ? v[2] : 0.;
    return true;
}