#pragma once

#include <string>
#include <vector>

/** 四轴：0–2 直线 + rotAxis 旋转（度）；工具偏置在旋转坐标系下，绕 rotAbout 轴。 */
struct TcpOffsetKinematics4 {
    double offsetX = 0.;
    double offsetY = 0.;
    double offsetZ = 0.;
    int rotAxis = 3;
    char rotAbout = 'Z';

    void RotatedOffset(double thetaDeg, double& ox, double& oy, double& oz) const;
    void ForwardTcp(const std::vector<double>& joint, double& tx, double& ty, double& tz) const;
    /** 给定 TCP 与旋转角，反算直线轴 0–2；joint[rotAxis] 设为 thetaDeg。 */
    void InverseLinear(const std::vector<double>& jointIn, double tx, double ty, double tz, double thetaDeg,
        std::vector<double>& jointOut) const;
    double TcpDistance(const std::vector<double>& a, const std::vector<double>& b) const;
};

bool ParseOffsetJson(const std::string& json, double& ox, double& oy, double& oz);