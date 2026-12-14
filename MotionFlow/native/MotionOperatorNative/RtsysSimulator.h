#pragma once

#include <string>

/** 启动 / 停止 RTSys 目录下的 zsimu 或 RTSys 进程，并探测网口是否可连。 */
class RtsysSimulator {
public:
    static RtsysSimulator& Instance();

    int Start(const std::string& rtsysHome, const std::string& mode, int waitReadyMs,
        const std::string& endpoint, std::string& message);
    int Stop(bool onlyIfStarted, std::string& message);

    bool WeStartedProcess() const { return weStarted_; }

private:
    bool ProbeEndpoint(const std::string& ip, int timeoutMs, std::string& err);
    bool IsImageRunning(const wchar_t* imageName) const;
    std::wstring ResolveHome(const std::string& rtsysHome) const;

    void* processHandle_ = nullptr;
    unsigned long processId_ = 0;
    bool weStarted_ = false;
};