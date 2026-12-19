#include "RtsysSimulator.h"

#include "FlowRunScope.h"
#include "../../../PlatformFoundation/native/PlatformZMotion/ZMotionBridge.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <tlhelp32.h>

#include <chrono>
#include <cctype>
#include <filesystem>
#include <sstream>
#include <thread>

namespace {

std::wstring ToLowerW(std::wstring s)
{
    for (wchar_t& c : s) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

std::string Narrow(const std::wstring& ws)
{
    if (ws.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, out.data(), n, nullptr, nullptr);
    return out;
}

} // namespace

RtsysSimulator& RtsysSimulator::Instance()
{
    static RtsysSimulator inst;
    return inst;
}

std::wstring RtsysSimulator::ResolveHome(const std::string& rtsysHome) const
{
    if (!rtsysHome.empty())
        return std::filesystem::path(rtsysHome).wstring();
    wchar_t buf[32768]{};
    if (GetEnvironmentVariableW(L"MOTION_RTSYS_HOME", buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]))))
        return buf;
    return L"D:\\Zmotion\\RTSys";
}

bool RtsysSimulator::IsImageRunning(const wchar_t* imageName) const
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    const std::wstring want = ToLowerW(imageName);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (ToLowerW(pe.szExeFile) == want) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool RtsysSimulator::ProbeEndpoint(const std::string& ip, int timeoutMs, std::string& err)
{
    auto& z = ZMotionBridge::Instance();
    z.SetAbortProbe([] { return FlowRunScope::ShouldAbort(); });
    if (!z.EnsureLoaded(err))
        return false;
    ZmcHandle h = nullptr;
    if (!z.OpenEth(ip, timeoutMs, h, err))
        return false;
    z.Close(h);
    return true;
}

int RtsysSimulator::Start(const std::string& rtsysHome, const std::string& mode, int waitReadyMs,
    const std::string& endpoint, std::string& message)
{
    const std::wstring home = ResolveHome(rtsysHome);
    if (!std::filesystem::is_directory(home)) {
        message = "RTSys home not found: " + Narrow(home);
        return 1;
    }

    std::wstring modeW = ToLowerW(std::wstring(mode.begin(), mode.end()));
    const bool useRtsys = modeW == L"rtsys";
    const wchar_t* image = useRtsys ? L"RTSys.exe" : L"zsimu.exe";
    const std::filesystem::path homePath(home);
    const std::filesystem::path exe =
        useRtsys ? homePath / L"RTSys.exe" : homePath / L"zsimu" / L"zsimu.exe";
    const std::filesystem::path cwd = useRtsys ? homePath : homePath / L"zsimu";

    if (!std::filesystem::is_regular_file(exe)) {
        message = "simulator exe not found: " + Narrow(exe.wstring());
        return 2;
    }

    const std::string ip = ResolveZMotionIp(endpoint);
    std::string probeErr;
    if (ProbeEndpoint(ip, 800, probeErr)) {
        message = "simulator endpoint already reachable at " + ip;
        return 0;
    }

    if (!IsImageRunning(image)) {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.wstring().c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr,
                cwd.wstring().c_str(), &si, &pi)) {
            std::ostringstream os;
            os << "CreateProcess failed, GetLastError=" << GetLastError();
            message = os.str();
            return 3;
        }
        CloseHandle(pi.hThread);
        if (processHandle_)
            CloseHandle(processHandle_);
        processHandle_ = pi.hProcess;
        processId_ = pi.dwProcessId;
        weStarted_ = true;
        message = "started " + Narrow(exe.filename().wstring());
    } else {
        weStarted_ = false;
        message = std::string("process already running: ") + Narrow(image);
    }

    if (waitReadyMs < 500)
        waitReadyMs = 500;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitReadyMs);
    while (std::chrono::steady_clock::now() < deadline) {
        probeErr.clear();
        if (ProbeEndpoint(ip, 1500, probeErr)) {
            message += "; ready at " + ip;
            return 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }

    std::ostringstream os;
    os << message << "; wait ready timeout (" << waitReadyMs << "ms): " << probeErr
       << " [rc=20008 多为仿真未就绪，可增大 waitReadyMs 或先手动打开 zsimu]";
    message = os.str();
    return 4;
}

int RtsysSimulator::Stop(bool onlyIfStarted, std::string& message)
{
    if (onlyIfStarted && !weStarted_) {
        message = "simulator was not started by MotionFlow (skip stop)";
        return 0;
    }

    if (processHandle_) {
        TerminateProcess(processHandle_, 0);
        WaitForSingleObject(processHandle_, 5000);
        CloseHandle(processHandle_);
        processHandle_ = nullptr;
        weStarted_ = false;
        message = "stopped simulator process";
        return 0;
    }

    if (onlyIfStarted) {
        message = "no owned simulator process";
        return 0;
    }

    message = "no owned process; use onlyIfStarted=true or start via Motion.Simulator.Start";
    return 0;
}