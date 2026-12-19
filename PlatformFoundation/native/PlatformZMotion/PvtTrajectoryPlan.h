#pragma once

#include <cstdint>
#include <string>
#include <vector>

/** 与下发头/算子 TCP 字段一致，用于 PVT 段时长与段速规划。 */
struct PvtTcpKinematics {
    double offsetX = 0.;
    double offsetY = 0.;
    double offsetZ = 0.;
    int rotAxis = 3;
    char rotAbout = 'Z';
    bool useTcpPathLength = false;
};

struct PvtLimits {
    double accel=100., decel=100., jerk=2000.;
    double normalAccel=100.;
    // Positive per-axis limits, expressed in the corresponding joint units.
    std::vector<double> axisSpeed, axisAccel, axisDecel;
};

struct PvtPlanOptions {
    double cmdSpeed = 100.;
    int speedAxisCount = 0;
    int axisCount = 4;
    /** 控制器 1 tick 时长（ms），须与 SERVO_PERIOD 一致（常见 1）；用于 T_act=ticks×tickMs。 */
    double tickMs = 1.;
    PvtTcpKinematics tcp;
    bool smooth=false;
    PvtLimits limits;
};

/** 单段 PVT-Abs：四轴绝对目标、tick、各轴段速（用户单位 mm/s 或 °/s）。 */
struct PvtAbsSegment {
    uint32_t ticks = 1;
    std::vector<float> absPos;
    std::vector<float> axisSpeed;
};

/** 规划自检指标（日志与排错：actOverPlan≈1 为正常；显著大于 1 多为段数过多或旧 DLL）。 */
struct PvtPlanStats {
    size_t inputPoints = 0;
    size_t segmentCount = 0;
    double sumPlanMs = 0;
    double sumActMs = 0;
    double actOverPlan = 1.;
    int targetTicks = 0;
};

/**
 * 路点折线 → PVT 绝对段列（关节 absPos=路点；与 line 一致）。
 * useTcpPathLength：T_plan=|Δ_tcp|/V_tcp；ticks 按 ΣT_plan 分配（过密路点先合并，避免「每点 1 tick」极慢）。
 * 段末 PvT 速度：各轴关节 Δ / 本段 T_act（与 absPos、ticks 一致），旋转轴单独限速。
 * rotSeparateSp 在 PVT 下不适用（四轴同批）。
 */
bool BuildPvtAbsSegments(const std::vector<double>& startPos,
    const std::vector<std::vector<double>>& points, const PvtPlanOptions& opt,
    std::vector<PvtAbsSegment>& outSegments, std::string& err,
    PvtPlanStats* statsOut = nullptr);