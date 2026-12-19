#include "PlatformConfigExport.h"

#include "ConfigStore.h"
#include "PlatformConfigPath.h"

#include <cstring>
#include <mutex>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

namespace {

std::mutex gBufMu;
std::string gBuf;
std::string gLastErr;

const char* StoreBuf(std::string s)
{
    std::lock_guard lock(gBufMu);
    gBuf = std::move(s);
    return gBuf.c_str();
}

std::wstring ModuleDir()
{
    wchar_t path[MAX_PATH]{};
    HMODULE mod = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&StoreBuf), &mod))
        return {};
    GetModuleFileNameW(mod, path, MAX_PATH);
    std::wstring w(path);
    const auto pos = w.find_last_of(L"\\/");
    if (pos != std::wstring::npos)
        w.resize(pos);
    return w;
}

std::string WideToUtf8(const std::wstring& w)
{
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::string DefaultConfigPath()
{
    const std::wstring dir = ModuleDir();
    if (dir.empty())
        return "config\\appsettings.json";
    return WideToUtf8(dir) + "\\..\\..\\config\\appsettings.json";
}

} // namespace

PCFG_API const char* PCFG_GetVersion(void)
{
    return "PlatformConfig 0.1.0";
}

PCFG_API int32_t PCFG_SetConfigPath(const char* pathUtf8)
{
    return PCFG_ApplyConfigPath(pathUtf8);
}

PCFG_API int32_t PCFG_ApplyConfigPath(const char* overridePathUtf8)
{
    const std::string resolved = PlatformConfigPath::Resolve(overridePathUtf8);
    ConfigStore::Instance().SetConfigPath(resolved);
    return 0;
}

PCFG_API int32_t PCFG_GetConfigPath(char* outBuf, int32_t outCap)
{
    if (!outBuf || outCap <= 0)
        return 1;
    outBuf[0] = '\0';
    const std::string& p = ConfigStore::Instance().ConfigPath();
    if (p.empty())
        return 0;
    strncpy_s(outBuf, static_cast<size_t>(outCap), p.c_str(), _TRUNCATE);
    return 0;
}

PCFG_API int32_t PCFG_Load(void)
{
    auto& s = ConfigStore::Instance();
    if (s.ConfigPath().empty())
        PCFG_ApplyConfigPath(nullptr);
    std::string err;
    const int rc = s.Load(err);
    gLastErr = rc != 0 ? err : s.LastMessage();
    return rc;
}

PCFG_API int32_t PCFG_Save(void)
{
    std::string err;
    const int rc = ConfigStore::Instance().Save(err);
    gLastErr = rc != 0 ? err : ConfigStore::Instance().LastMessage();
    return rc;
}

PCFG_API const char* PCFG_GetJson(void)
{
    return StoreBuf(ConfigStore::Instance().GetJsonUtf8());
}

PCFG_API int32_t PCFG_SetJson(const char* jsonUtf8)
{
    if (!jsonUtf8) {
        gLastErr = "null json";
        return 1;
    }
    std::string err;
    const int rc = ConfigStore::Instance().SetJsonUtf8(jsonUtf8, err);
    gLastErr = rc != 0 ? err : ConfigStore::Instance().LastMessage();
    return rc;
}

PCFG_API int32_t PCFG_GetString(const char* dottedPathUtf8, char* outBuf, int32_t outCap)
{
    if (!dottedPathUtf8 || !outBuf || outCap <= 0)
        return -1;
    const auto v = ConfigStore::Instance().GetString(dottedPathUtf8);
    if (!v)
        return 1;
    if (static_cast<int32_t>(v->size()) + 1 > outCap)
        return 2;
    memcpy(outBuf, v->c_str(), v->size() + 1);
    return 0;
}

PCFG_API int32_t PCFG_SetString(const char* dottedPathUtf8, const char* valueUtf8)
{
    if (!dottedPathUtf8 || !valueUtf8)
        return -1;
    std::string err;
    return ConfigStore::Instance().SetString(dottedPathUtf8, valueUtf8, err);
}

PCFG_API const char* PCFG_GetLastError(void)
{
    return StoreBuf(gLastErr.empty() ? ConfigStore::Instance().LastMessage() : gLastErr);
}