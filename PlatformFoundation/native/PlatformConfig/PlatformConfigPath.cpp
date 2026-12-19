#include "PlatformConfigPath.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <cstring>
#include <filesystem>
#include <fstream>

namespace {

std::string Utf8FromWide(const std::wstring& w)
{
    if (w.empty())
        return {};
    const int m = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (m <= 0)
        return {};
    std::string out(static_cast<size_t>(m - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), m, nullptr, nullptr);
    return out;
}

std::wstring WideFromUtf8(const std::string& u8)
{
    if (u8.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, nullptr, 0);
    if (n <= 0)
        return {};
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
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

std::string TryStringFieldAfterKey(const std::string& text, const char* key)
{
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
    return text.substr(q1 + 1, q2 - q1 - 1);
}

std::string TryConfigRootFromAppsettings(const std::filesystem::path& appsettings)
{
    if (!std::filesystem::is_regular_file(appsettings))
        return {};
    try {
        std::ifstream in(appsettings);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string root = TryStringFieldAfterKey(text, "\"configRoot\"");
        if (root.empty()) {
            const auto pathsPos = text.find("\"paths\"");
            if (pathsPos != std::string::npos)
                root = TryStringFieldAfterKey(text.substr(pathsPos), "\"configRoot\"");
        }
        if (root.empty())
            return {};
        const auto merged = std::filesystem::path(WideFromUtf8(root)) / L"appsettings.json";
        if (std::filesystem::is_regular_file(merged))
            return Utf8FromWide(merged.wstring());
    } catch (...) {
    }
    return {};
}

std::string ResolveFromHostExe()
{
    wchar_t exePath[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, exePath, MAX_PATH))
        return {};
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
    return {};
}

} // namespace

namespace PlatformConfigPath {

std::string Resolve(const char* overrideUtf8)
{
    if (overrideUtf8 && overrideUtf8[0]) {
        const std::filesystem::path p(WideFromUtf8(overrideUtf8));
        if (std::filesystem::is_regular_file(p))
            return overrideUtf8;
    }

    for (const wchar_t* env :
        {L"ZMOTION_CONFIG_ROOT", L"PLATFORM_FOUNDATION_HOME", L"PLATFORM_CONFIG_EDITOR_HOME", L"MOTIONFLOW_STUDIO_HOME"}) {
        const std::string fromEnv = EnvConfigFile(env);
        if (!fromEnv.empty() && std::filesystem::is_regular_file(std::filesystem::path(WideFromUtf8(fromEnv))))
            return fromEnv;
    }

    const std::string fromExe = ResolveFromHostExe();
    if (!fromExe.empty())
        return fromExe;

    return "config\\appsettings.json";
}

} // namespace PlatformConfigPath