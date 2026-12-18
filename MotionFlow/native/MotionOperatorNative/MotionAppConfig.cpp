#include "MotionAppConfig.h"

#include "TcpOffsetKinematics.h"

#include "../../../PlatformFoundation/native/PlatformConfig/PlatformConfigExport.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {

std::string Utf8FromWide(const std::wstring& w)
{
    if (w.empty())
        return {};
    const int m = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(m > 0 ? m - 1 : 0), '\0');
    if (m > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), m, nullptr, nullptr);
    return out;
}

std::wstring WideFromUtf8(const std::string& u8)
{
    if (u8.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, w.data(), n);
    return w;
}

std::string EnvConfigFile(const wchar_t* envName)
{
    wchar_t buf[4096]{};
    if (GetEnvironmentVariableW(envName, buf, static_cast<DWORD>(std::size(buf))) == 0 || !buf[0])
        return {};
    std::filesystem::path p(buf);
    if (p.has_filename() && p.extension() == L".json")
        return Utf8FromWide(p.wstring());
    return Utf8FromWide((p / L"config" / L"appsettings.json").wstring());
}

std::string TryConfigRootFromAppsettings(const std::filesystem::path& motionFlowAppsettings)
{
    if (!std::filesystem::is_regular_file(motionFlowAppsettings))
        return {};
    try {
        std::ifstream in(motionFlowAppsettings);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto key = "\"configRoot\"";
        const auto pos = text.find(key);
        if (pos == std::string::npos)
            return {};
        const auto colon = text.find(':', pos + std::strlen(key));
        if (colon == std::string::npos)
            return {};
        const auto q1 = text.find('"', colon + 1);
        if (q1 == std::string::npos)
            return {};
        const auto q2 = text.find('"', q1 + 1);
        if (q2 == std::string::npos || q2 <= q1)
            return {};
        const std::string root = text.substr(q1 + 1, q2 - q1 - 1);
        if (root.empty())
            return {};
        const auto merged = std::filesystem::path(WideFromUtf8(root)) / L"appsettings.json";
        if (std::filesystem::is_regular_file(merged))
            return Utf8FromWide(merged.wstring());
    } catch (...) {
    }
    return {};
}

std::string DefaultConfigPath()
{
    for (const wchar_t* env : {L"ZMOTION_CONFIG_ROOT", L"PLATFORM_FOUNDATION_HOME", L"PLATFORM_CONFIG_EDITOR_HOME",
             L"MOTIONFLOW_STUDIO_HOME"}) {
        const std::string fromEnv = EnvConfigFile(env);
        if (!fromEnv.empty() && std::filesystem::is_regular_file(std::filesystem::path(WideFromUtf8(fromEnv))))
            return fromEnv;
    }

    wchar_t exePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH)) {
        auto dir = std::filesystem::path(exePath).parent_path();
        const auto c1 = dir / L"config" / L"appsettings.json";
        if (std::filesystem::is_regular_file(c1)) {
            const std::string fromRoot = TryConfigRootFromAppsettings(c1);
            if (!fromRoot.empty())
                return fromRoot;
            return Utf8FromWide(c1.wstring());
        }
        for (auto p = dir; !p.empty(); p = p.parent_path()) {
            const auto cand = p / L"config" / L"appsettings.json";
            if (std::filesystem::is_regular_file(cand)) {
                const std::string fromRoot = TryConfigRootFromAppsettings(cand);
                if (!fromRoot.empty())
                    return fromRoot;
                return Utf8FromWide(cand.wstring());
            }
        }
    }
    const auto sibling = std::filesystem::path(L"D:\\work\\ZMotion\\PlatformFoundation\\config\\appsettings.json");
    if (std::filesystem::is_regular_file(sibling))
        return Utf8FromWide(sibling.wstring());
    return Utf8FromWide((std::filesystem::path(L"config") / L"appsettings.json").wstring());
}

std::string Lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

void ApplyEnvIfSet(const char* cfgKey, const wchar_t* envName)
{
    char buf[512]{};
    if (PCFG_GetString(cfgKey, buf, sizeof buf) != 0 || !buf[0])
        return;
    SetEnvironmentVariableW(envName, WideFromUtf8(buf).c_str());
}

} // namespace

MotionAppConfig& MotionAppConfig::Instance()
{
    static MotionAppConfig inst;
    return inst;
}

int MotionAppConfig::Load(const char* configPathUtf8)
{
    std::string path = configPathUtf8 && configPathUtf8[0] ? configPathUtf8 : DefaultConfigPath();
    configPath_ = path;
    PCFG_SetConfigPath(path.c_str());
    if (PCFG_Load() != 0) {
        lastError_ = PCFG_GetLastError();
        loaded_ = false;
        return 1;
    }
    loaded_ = true;
    lastError_.clear();
    LoadAxisKinematicsFromConfig();
    ApplyLoadedEnvOverrides();
    return 0;
}

void MotionAppConfig::LoadAxisKinematicsFromConfig()
{
    axisAccel_.clear();
    axisDecel_.clear();
    if (!loaded_)
        return;
    char buf[1024]{};
    if (PCFG_GetString("motion.axisAccelJson", buf, sizeof buf) == 0 && buf[0]) {
        std::vector<double> v;
        if (ParseFlatArray(buf, v)) {
            axisAccel_.reserve(v.size());
            for (double d : v)
                axisAccel_.push_back(static_cast<float>(d));
        }
    }
    buf[0] = '\0';
    if (PCFG_GetString("motion.axisDecelJson", buf, sizeof buf) == 0 && buf[0]) {
        std::vector<double> v;
        if (ParseFlatArray(buf, v)) {
            axisDecel_.reserve(v.size());
            for (double d : v)
                axisDecel_.push_back(static_cast<float>(d));
        }
    }
}

void MotionAppConfig::AxisAccelDecel(int axisIndex, float& accel, float& decel) const
{
    accel = 0.f;
    decel = 0.f;
    if (axisIndex < 0)
        return;
    if (axisIndex < static_cast<int>(axisAccel_.size()) && axisAccel_[static_cast<size_t>(axisIndex)] > 0.f)
        accel = axisAccel_[static_cast<size_t>(axisIndex)];
    if (axisIndex < static_cast<int>(axisDecel_.size()) && axisDecel_[static_cast<size_t>(axisIndex)] > 0.f)
        decel = axisDecel_[static_cast<size_t>(axisIndex)];
}

void MotionAppConfig::ApplyLoadedEnvOverrides()
{
    ApplyEnvIfSet("paths.rtsysHome", L"MOTION_RTSYS_HOME");
    ApplyEnvIfSet("paths.zauxDllDir", L"MOTION_ZMOTION_BIN");
    char zauxBuf[512]{};
    if (PCFG_GetString("paths.zauxDllDir", zauxBuf, sizeof zauxBuf) != 0 || !zauxBuf[0])
        ApplyEnvIfSet("paths.rtsysHome", L"MOTION_ZMOTION_BIN");
}

int MotionAppConfig::Reload()
{
    if (configPath_.empty())
        return Load(nullptr);
    PCFG_SetConfigPath(configPath_.c_str());
    if (PCFG_Load() != 0) {
        lastError_ = PCFG_GetLastError();
        loaded_ = false;
        return 1;
    }
    loaded_ = true;
    lastError_.clear();
    LoadAxisKinematicsFromConfig();
    ApplyLoadedEnvOverrides();
    return 0;
}

bool MotionAppConfig::UseMonitorBackend() const
{
    if (!loaded_)
        return false;
    char buf[64]{};
    if (PCFG_GetString("motion.backend", buf, sizeof buf) != 0)
        return false;
    return Lower(buf) == "monitor";
}

void MotionAppConfig::DefaultLink(std::string& link) const
{
    char buf[128]{};
    if (loaded_ && PCFG_GetString("motion.link", buf, sizeof buf) == 0)
        link = buf;
}

void MotionAppConfig::DefaultEndpoint(std::string& endpoint) const
{
    char buf[256]{};
    if (loaded_ && PCFG_GetString("motion.endpoint", buf, sizeof buf) == 0)
        endpoint = buf;
}

int MotionAppConfig::DefaultTimeoutMs() const
{
    char buf[64]{};
    if (loaded_ && PCFG_GetString("motion.timeoutMs", buf, sizeof buf) == 0)
        return atoi(buf);
    return 3000;
}

double MotionAppConfig::DefaultUnits() const
{
    char buf[64]{};
    if (loaded_ && PCFG_GetString("motion.units", buf, sizeof buf) == 0)
        return atof(buf);
    return 1000.0;
}

int MotionAppConfig::DefaultAxisCount() const
{
    char buf[64]{};
    if (loaded_ && PCFG_GetString("motion.axisCount", buf, sizeof buf) == 0)
        return atoi(buf);
    return 4;
}

bool MotionAppConfig::WatchEstopInFlow() const
{
    if (!loaded_)
        return true;
    char buf[16]{};
    if (PCFG_GetString("monitor.watchEstopInFlow", buf, sizeof buf) != 0)
        return true;
    std::string v = Lower(buf);
    return !(v == "0" || v == "false" || v == "no" || v == "off");
}

void MotionAppConfig::EstopEventName(std::string& name) const
{
    name = "EStop";
    char buf[64]{};
    if (loaded_ && PCFG_GetString("monitor.estopEventName", buf, sizeof buf) == 0 && buf[0])
        name = buf;
}

int MotionAppConfig::MonitorAttachTimeoutMs() const
{
    char buf[64]{};
    if (loaded_ && PCFG_GetString("monitor.attachTimeoutMs", buf, sizeof buf) == 0 && buf[0]) {
        const int attachMs = atoi(buf);
        return attachMs < 0 ? 0 : attachMs;
    }
    return 60000;
}

void MotionAppConfig::ToolOffsetJson(std::string& jsonArray) const
{
    jsonArray = "[0,0,0]";
    char buf[256]{};
    if (loaded_ && PCFG_GetString("motion.toolOffsetJson", buf, sizeof buf) == 0 && buf[0])
        jsonArray = buf;
}

int MotionAppConfig::ToolRotAxis() const
{
    char buf[64]{};
    if (loaded_ && PCFG_GetString("motion.rotAxis", buf, sizeof buf) == 0 && buf[0])
        return atoi(buf);
    return 3;
}

void MotionAppConfig::ToolRotAbout(std::string& axisLetter) const
{
    axisLetter = "Z";
    char buf[16]{};
    if (loaded_ && PCFG_GetString("motion.rotAbout", buf, sizeof buf) == 0 && buf[0])
        axisLetter = buf;
}

void MotionAppConfig::ApplyConnectParams(std::string& link, std::string& endpoint, int& timeoutMs, double& units) const
{
    if (link.empty() || link == "simulator" || link == "default")
        DefaultLink(link);
    if (link.empty())
        link = UseMonitorBackend() ? "monitor" : "simulator";
    if (endpoint.empty() || endpoint == "127.0.0.1")
        DefaultEndpoint(endpoint);
    if (endpoint.empty())
        endpoint = "127.0.0.1";
    if (timeoutMs <= 0)
        timeoutMs = DefaultTimeoutMs();
    if (units <= 0)
        units = DefaultUnits();
}