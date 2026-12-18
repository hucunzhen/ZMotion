#pragma once

#include <string>
#include <vector>

/** 读取 PlatformFoundation appsettings（PlatformConfig.dll）。 */
class MotionAppConfig {
public:
    static MotionAppConfig& Instance();

    /** UTF-8 路径；空则自动探测。返回 0 成功。 */
    int Load(const char* configPathUtf8 = nullptr);
    /** 已 SetConfigPath 后从磁盘 PCFG_Load（配置编辑器保存后调用）。 */
    int Reload();
    bool IsLoaded() const { return loaded_; }

    /** monitor | direct；缺省 direct。 */
    bool UseMonitorBackend() const;
    void DefaultLink(std::string& link) const;
    void DefaultEndpoint(std::string& endpoint) const;
    int DefaultTimeoutMs() const;
    double DefaultUnits() const;
    int DefaultAxisCount() const;

    void ApplyConnectParams(std::string& link, std::string& endpoint, int& timeoutMs, double& units) const;

    /** TCP / 弧长计速：在配置编辑器 motion.* 中维护。 */
    void ToolOffsetJson(std::string& jsonArray) const;
    int ToolRotAxis() const;
    void ToolRotAbout(std::string& axisLetter) const;

    /** motion.axisAccelJson / axisDecelJson；未配置或该轴为 0 时由调用方用 speed 推导默认值。 */
    void AxisAccelDecel(int axisIndex, float& accel, float& decel) const;

    /** Flow 运行时由 Studio 轮询 Monitor 急停（默认 true）。 */
    bool WatchEstopInFlow() const;
    /** monitor.events 里急停事件名，默认 EStop。 */
    void EstopEventName(std::string& name) const;
    /** 等待 PlatformMonitor 快照就绪（ms），默认 60000。 */
    int MonitorAttachTimeoutMs() const;

    const std::string& ConfigPath() const { return configPath_; }
    const char* LastError() const { return lastError_.c_str(); }

private:
    void ApplyLoadedEnvOverrides();
    void LoadAxisKinematicsFromConfig();

    bool loaded_ = false;
    std::vector<float> axisAccel_;
    std::vector<float> axisDecel_;
    std::string configPath_;
    std::string lastError_;
};