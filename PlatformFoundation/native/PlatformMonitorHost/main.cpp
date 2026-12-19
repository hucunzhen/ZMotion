#include "../PlatformMonitor/MonitorService.h"

#include <cstring>
#include <stdio.h>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

static std::wstring ArgToWide(const char* arg)
{
    if (!arg || !arg[0])
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, arg, -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, arg, -1, w.data(), n);
    return w;
}

int main(int argc, char** argv)
{
    std::wstring configPath;
    bool background = false;
    for (int i = 1; i < argc; ++i) {
        if ((strcmp(argv[i], "--config") == 0 || strcmp(argv[i], "-c") == 0) && i + 1 < argc) {
            configPath = ArgToWide(argv[++i]);
        } else if (strcmp(argv[i], "--background") == 0 || strcmp(argv[i], "-b") == 0) {
            background = true;
        }
    }
    if (background)
        FreeConsole();
    MonitorService svc;
    return svc.Run(configPath);
}