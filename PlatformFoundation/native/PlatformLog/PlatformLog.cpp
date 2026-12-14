#include "PlatformLog.h"

#include "../PlatformConfig/PlatformConfigExport.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <ShlObj.h>

#pragma comment(lib, "Shell32.lib")

#include <cstdio>
#include <cstring>
#include <mutex>
#include <share.h>
#include <string>
#include <vector>

namespace {

std::mutex g_mutex;
std::string g_appName = "PlatformMonitor";
std::string g_logRoot;
bool g_appEnabled = true;
bool g_auditEnabled = true;
int g_appMaxMb = 32;
int g_auditMaxMb = 64;
int g_appMaxDays = 14;
int g_auditMaxDays = 90;
FILE* g_appFile = nullptr;
FILE* g_auditFile = nullptr;
std::string g_appDate;
std::string g_auditDate;

std::string WideToUtf8(const wchar_t* w)
{
    if (!w || !w[0])
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::string DefaultLogRoot()
{
    wchar_t buf[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf)))
        return WideToUtf8(buf) + "\\PlatformFoundation\\logs";
    return ".\\logs";
}

std::string SanitizeName(std::string name)
{
    for (char& c : name) {
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
            c == '|')
            c = '_';
    }
    return name;
}

std::string TodayYmd()
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[16];
    sprintf_s(buf, "%04u-%02u-%02u", st.wYear, st.wMonth, st.wDay);
    return buf;
}

std::string NowIso()
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[64];
    sprintf_s(buf, "%04u-%02u-%02uT%02u:%02u:%02u.%03u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
        st.wSecond, st.wMilliseconds);
    return buf;
}

std::string CurrentUserUtf8()
{
    wchar_t user[256]{};
    DWORD len = 256;
    if (!GetUserNameW(user, &len))
        return "unknown";
    return WideToUtf8(user);
}

void JsonEscape(const char* in, std::string& out)
{
    out.clear();
    if (!in)
        return;
    for (const char* p = in; *p; ++p) {
        const char c = *p;
        if (c == '\\' || c == '"')
            out.push_back('\\');
        if (c == '\n' || c == '\r')
            continue;
        out.push_back(c);
    }
}

void EnsureFolder(const std::string& path)
{
    CreateDirectoryA(path.c_str(), nullptr);
}

std::string SubFolder(const char* kind)
{
    return g_logRoot + "\\" + SanitizeName(g_appName) + "\\" + kind;
}

void OpenDailyFile(FILE*& file, std::string& dateStamp, const char* kind, const char* ext)
{
    const std::string today = TodayYmd();
    if (file && dateStamp == today)
        return;
    if (file) {
        fclose(file);
        file = nullptr;
    }
    dateStamp = today;
    const std::string dir = SubFolder(kind);
    EnsureFolder(g_logRoot);
    EnsureFolder(g_logRoot + "\\" + SanitizeName(g_appName));
    EnsureFolder(dir);
    const std::string path = dir + "\\" + today + ext;
    file = _fsopen(path.c_str(), "a", _SH_DENYNO);
}

void PruneOld(const char* kind, const char* ext, int maxDays)
{
    if (maxDays <= 0)
        return;
    const std::string dir = SubFolder(kind);
    WIN32_FIND_DATAA fd{};
    const std::string pattern = dir + "\\*" + ext;
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    const std::string today = TodayYmd();
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        const std::string name = fd.cFileName;
        const size_t extLen = strlen(ext);
        if (name.size() < extLen + 1)
            continue;
        const std::string datePart = name.substr(0, name.find('.'));
        if (datePart >= today)
            continue;
        // yyyy-mm-dd lexicographic works for compare with offset
        if (datePart.size() == 10) {
            SYSTEMTIME now{};
            GetLocalTime(&now);
            FILETIME ftNow{};
            SystemTimeToFileTime(&now, &ftNow);
            ULARGE_INTEGER uNow{};
            uNow.LowPart = ftNow.dwLowDateTime;
            uNow.HighPart = ftNow.dwHighDateTime;
            const ULONGLONG cutoff = uNow.QuadPart - static_cast<ULONGLONG>(maxDays) * 24ULL * 3600ULL * 10000000ULL;
            ULARGE_INTEGER uFile{};
            uFile.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            uFile.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            if (uFile.QuadPart < cutoff) {
                const std::string full = dir + "\\" + name;
                DeleteFileA(full.c_str());
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

void LoadOptionsFromConfig()
{
    char buf[512];
    buf[0] = '\0';
    if (PCFG_GetString("logging.directory", buf, sizeof buf) == 0 && buf[0])
        g_logRoot = buf;
    else
        g_logRoot = DefaultLogRoot();

    buf[0] = '\0';
    if (PCFG_GetString("logging.app.level", buf, sizeof buf) == 0) {
        // level only affects future filtering if we add it; always write for now
    }
    buf[0] = '\0';
    if (PCFG_GetString("logging.app.maxFileMb", buf, sizeof buf) == 0 && buf[0])
        g_appMaxMb = atoi(buf);
    buf[0] = '\0';
    if (PCFG_GetString("logging.app.maxDays", buf, sizeof buf) == 0 && buf[0])
        g_appMaxDays = atoi(buf);
    buf[0] = '\0';
    if (PCFG_GetString("logging.audit.maxFileMb", buf, sizeof buf) == 0 && buf[0])
        g_auditMaxMb = atoi(buf);
    buf[0] = '\0';
    if (PCFG_GetString("logging.audit.maxDays", buf, sizeof buf) == 0 && buf[0])
        g_auditMaxDays = atoi(buf);

    buf[0] = '\0';
    if (PCFG_GetString("logging.app.enabled", buf, sizeof buf) == 0 && buf[0] &&
        (_stricmp(buf, "false") == 0 || strcmp(buf, "0") == 0))
        g_appEnabled = false;
    buf[0] = '\0';
    if (PCFG_GetString("logging.audit.enabled", buf, sizeof buf) == 0 && buf[0] &&
        (_stricmp(buf, "false") == 0 || strcmp(buf, "0") == 0))
        g_auditEnabled = false;

    // legacy flat keys
    buf[0] = '\0';
    if (PCFG_GetString("logging.maxFileMb", buf, sizeof buf) == 0 && buf[0])
        g_appMaxMb = atoi(buf);
}

void WriteAppUnlocked(const char* level, const char* category, const char* message)
{
    if (!g_appEnabled || !level || !category || !message)
        return;
    OpenDailyFile(g_appFile, g_appDate, "app", ".log");
    if (!g_appFile)
        return;
    fprintf(g_appFile, "%s [%s] [%s] %s\n", NowIso().c_str(), level, category, message);
    fflush(g_appFile);
}

void WriteAuditUnlocked(const char* category, const char* action, const char* target, const char* result)
{
    if (!g_auditEnabled || !category || !action)
        return;
    OpenDailyFile(g_auditFile, g_auditDate, "audit", ".oplog");
    if (!g_auditFile)
        return;
    std::string ec, ea, et, er;
    JsonEscape(category, ec);
    JsonEscape(action, ea);
    JsonEscape(target ? target : "", et);
    JsonEscape(result ? result : "ok", er);
    const std::string user = CurrentUserUtf8();
    fprintf(g_auditFile,
        "{\"ts\":\"%s\",\"app\":\"%s\",\"user\":\"%s\",\"cat\":\"%s\",\"action\":\"%s\",\"target\":\"%s\","
        "\"result\":\"%s\"}\n",
        NowIso().c_str(), g_appName.c_str(), user.c_str(), ec.c_str(), ea.c_str(), et.c_str(), er.c_str());
    fflush(g_auditFile);
}

} // namespace

namespace PlatformLog {

void Init(const char* applicationName)
{
    std::lock_guard lock(g_mutex);
    if (applicationName && applicationName[0])
        g_appName = applicationName;
    LoadOptionsFromConfig();
    PruneOld("app", ".log", g_appMaxDays);
    PruneOld("audit", ".oplog", g_auditMaxDays);
    WriteAppUnlocked("INFO", "Monitor", "日志模块已初始化");
}

void Shutdown()
{
    std::lock_guard lock(g_mutex);
    if (g_appFile) {
        fclose(g_appFile);
        g_appFile = nullptr;
    }
    if (g_auditFile) {
        fclose(g_auditFile);
        g_auditFile = nullptr;
    }
}

void AppInfo(const char* category, const char* message)
{
    std::lock_guard lock(g_mutex);
    WriteAppUnlocked("INFO", category, message);
}

void AppWarn(const char* category, const char* message)
{
    std::lock_guard lock(g_mutex);
    WriteAppUnlocked("WARN", category, message);
}

void AppError(const char* category, const char* message)
{
    std::lock_guard lock(g_mutex);
    WriteAppUnlocked("ERROR", category, message);
}

void Audit(const char* category, const char* action, const char* target, const char* result)
{
    std::lock_guard lock(g_mutex);
    WriteAuditUnlocked(category, action, target, result);
}

} // namespace PlatformLog