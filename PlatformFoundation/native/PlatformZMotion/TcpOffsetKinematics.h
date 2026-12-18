#pragma once

#include <string>
#include <vector>

/**
 * 四轴 TCP 偏置运动学（与 MotionFlow / Studio ReadAxes 刀尖轨迹一致）。
 *
 * 机型约定（Z 滑台 + 绕机床 Z 的安装旋转轴 R）：
 * - 关节 0–2（MPOS）= **回转中心**在机床直角系下的 X/Y/Z，不是刀尖。
 * - rotAxis（常为 3）= R 轴角度（度）；rotAbout='Z' 表示 R 绕机床 Z 转，与「旋转中心在 Z 轴线上」一致。
 * - toolOffsetJson = R=0 时，刀尖相对回转中心在 **随 R 一起转** 的局部系下的 (dx,dy,dz)；
 *   R≠0 时偏置先绕 rotAbout 旋到机床系，再加到枢轴位置。
 *
 * 正运动：P_tcp = P_pivot + R_rotAbout(θ)·offset_local
 * 逆运动（给定 TCP 与 θ）：P_pivot_xyz = P_tcp − R_rotAbout(θ)·offset_local
 *
 * 轨迹路点仍为关节坐标；useTcpPathLength / PVT 用本结构只算 |Δ_tcp|、T 与各轴段速。
 */
struct TcpOffsetKinematics4 {
    double offsetX = 0.;
    double offsetY = 0.;
    double offsetZ = 0.;
    int rotAxis = 3;
    char rotAbout = 'Z';

    void RotatedOffset(double thetaDeg, double& ox, double& oy, double& oz) const;
    void ForwardTcp(const std::vector<double>& joint, double& tx, double& ty, double& tz) const;
    void InverseLinear(const std::vector<double>& jointIn, double tx, double ty, double tz, double thetaDeg,
        std::vector<double>& jointOut) const;
    double TcpDistance(const std::vector<double>& a, const std::vector<double>& b) const;
    /**
     * 插补合成路程（mm 等价）：平移轴用 Δmm；旋转轴用「仅该轴转动」带来的刀尖位移 TcpDistance(from, to_i)。
     * 与段时长 T=L_tcp/V_tcp 配合时 FORCE_SPEED=L_eff/T（line/SP 模式）。
     */
    double TcpSynthesisLengthMm(const std::vector<double>& from, const std::vector<double>& to, int axisCount) const;
};

bool ParseFlatArray(const std::string& json, std::vector<double>& out);
bool ParseOffsetJson(const std::string& json, double& ox, double& oy, double& oz);