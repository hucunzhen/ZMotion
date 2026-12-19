#include "ZMotionBridge.h"

#include "../PlatformLog/PlatformLog.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <algorithm>
#include <cstdint>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <thread>
#include <vector>

namespace {

constexpr int32_t kErrSuccess = 0;

std::string ToLower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool LooksLikeIp(const std::string& s)
{
    int dots = 0;
    for (char c : s) {
        if (c == '.')
            ++dots;
        else if (!std::isdigit(static_cast<unsigned char>(c)))
            return false;
    }
    return dots == 3;
}

void TryAddDllDirectory(const std::wstring& dir)
{
    if (dir.empty())
        return;
    if (!std::filesystem::is_directory(dir))
        return;
    SetDllDirectoryW(dir.c_str());
    if (HMODULE self = GetModuleHandleW(nullptr)) {
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(self, exePath, MAX_PATH)) {
            const auto parent = std::filesystem::path(exePath).parent_path().wstring();
            if (parent != dir)
                AddDllDirectory(dir.c_str());
        }
    }
}

std::wstring EnvDir(const wchar_t* name)
{
    wchar_t buf[32768]{};
    const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (n == 0 || n >= std::size(buf))
        return {};
    return buf;
}

void CollectDllSearchDirs(std::vector<std::wstring>& dirs)
{
    auto pushUnique = [&](std::wstring d) {
        if (d.empty())
            return;
        for (wchar_t& c : d) {
            if (c == L'/')
                c = L'\\';
        }
        while (d.size() > 1 && d.back() == L'\\')
            d.pop_back();
        if (!std::filesystem::is_directory(d))
            return;
        if (std::find(dirs.begin(), dirs.end(), d) == dirs.end())
            dirs.push_back(std::move(d));
    };
    if (auto zmotion = EnvDir(L"MOTION_ZMOTION_BIN"); !zmotion.empty())
        pushUnique(zmotion);
    if (auto rtsys = EnvDir(L"MOTION_RTSYS_HOME"); !rtsys.empty())
        pushUnique(rtsys);
    pushUnique(L"D:\\Zmotion\\RTSys");
    if (wchar_t exePath[MAX_PATH]{}; GetModuleFileNameW(nullptr, exePath, MAX_PATH))
        pushUnique(std::filesystem::path(exePath).parent_path().wstring());
}

bool CheckRc(const char* api, int32_t rc, std::string& err)
{
    if (rc == kErrSuccess)
        return true;
    std::ostringstream os;
    os << api << " failed, rc=" << rc;
    if (rc == 1004)
        os << " (从轴运动中：检查 MSpherical 是否误把旋转轴列入轴表，或上一段 SP 未完成)";
    else if (rc == 1006)
        os << " (圆弧三点共线或几何无效)";
    else if (rc == 1002)
        os << " (运动缓冲满)";
    else if (rc == 30006)
        os << " (单次发送数据超限；多轴 PVT 请减小每批段数，四轴约≤6段/批)";
    else if (rc == 30001)
        os << " (应答错误：检查 PVT ticks/段末速度/位置是否非法，如 ticks 过大或速度过高)";
    err = os.str();
    return false;
}

template <typename Fn>
Fn LoadFn(void* mod, const char* name)
{
    return reinterpret_cast<Fn>(GetProcAddress(static_cast<HMODULE>(mod), name));
}

} // namespace

ZMotionBridge& ZMotionBridge::Instance()
{
    static ZMotionBridge inst;
    return inst;
}

bool ZMotionBridge::EnsureLoaded(std::string& err)
{
    if (loaded_)
        return true;

    std::vector<std::wstring> dirs;
    CollectDllSearchDirs(dirs);
    for (const auto& d : dirs) {
        const std::filesystem::path full = std::filesystem::path(d) / L"zauxdll.dll";
        if (!std::filesystem::is_regular_file(full))
            continue;
        SetDllDirectoryW(d.c_str());
        module_ = LoadLibraryW(full.c_str());
        if (module_)
            break;
    }
    SetDllDirectoryW(nullptr);
    if (!module_)
        module_ = LoadLibraryW(L"zauxdll.dll");
    if (!module_) {
        const DWORD gle = GetLastError();
        std::ostringstream os;
        os << "LoadLibrary(zauxdll.dll) failed, GetLastError=" << gle
           << " (paths.zauxDllDir / paths.rtsysHome in appsettings, or MOTION_ZMOTION_BIN / MOTION_RTSYS_HOME, or copy x64 zauxdll.dll+zmotion.dll beside PlatformMonitor.exe)";
        err = os.str();
        return false;
    }

    ZAux_OpenEth_ = LoadFn<OpenEthFn>(module_, "ZAux_OpenEth");
    ZAux_Close_ = LoadFn<CloseFn>(module_, "ZAux_Close");
    ZAux_Direct_SetAtype_ = LoadFn<SetAtypeFn>(module_, "ZAux_Direct_SetAtype");
    ZAux_Direct_SetSpeed_ = LoadFn<SetSpeedFn>(module_, "ZAux_Direct_SetSpeed");
    ZAux_Direct_SetAccel_ = LoadFn<SetAccelFn>(module_, "ZAux_Direct_SetAccel");
    ZAux_Direct_SetDecel_ = LoadFn<SetDecelFn>(module_, "ZAux_Direct_SetDecel");
    ZAux_Direct_SetUnits_ = LoadFn<SetUnitsFn>(module_, "ZAux_Direct_SetUnits");
    ZAux_Direct_SetMerge_ = LoadFn<SetMergeFn>(module_, "ZAux_Direct_SetMerge");
    ZAux_Direct_Base_ = LoadFn<DirectBaseFn>(module_, "ZAux_Direct_Base");
    ZAux_Direct_SetForceSpeed_ = LoadFn<SetForceSpeedFn>(module_, "ZAux_Direct_SetForceSpeed");
    ZAux_Direct_GetForceSpeed_ = LoadFn<GetForceSpeedFn>(module_, "ZAux_Direct_GetForceSpeed");
    ZAux_Direct_SetStartMoveSpeed_ = LoadFn<SetStartMoveSpeedFn>(module_, "ZAux_Direct_SetStartMoveSpeed");
    ZAux_Direct_SetEndMoveSpeed_ = LoadFn<SetEndMoveSpeedFn>(module_, "ZAux_Direct_SetEndMoveSpeed");
    ZAux_Direct_MoveAbs_ = LoadFn<MoveAbsFn>(module_, "ZAux_Direct_MoveAbs");
    ZAux_Direct_MoveAbsSp_ = LoadFn<MoveAbsSpFn>(module_, "ZAux_Direct_MoveAbsSp");
    ZAux_Direct_MSphericalSp_ = LoadFn<MSphericalSpFn>(module_, "ZAux_Direct_MSphericalSp");
    ZAux_Direct_GetRemain_Buffer_ = LoadFn<GetRemainBufferFn>(module_, "ZAux_Direct_GetRemain_Buffer");
    ZAux_Direct_GetIfIdle_ = LoadFn<GetIfIdleFn>(module_, "ZAux_Direct_GetIfIdle");
    ZAux_Direct_GetDpos_ = LoadFn<GetDposFn>(module_, "ZAux_Direct_GetDpos");
    ZAux_Direct_GetMpos_ = LoadFn<GetMposFn>(module_, "ZAux_Direct_GetMpos");
    ZAux_Direct_GetMspeed_ = LoadFn<GetMspeedFn>(module_, "ZAux_Direct_GetMspeed");
    ZAux_Direct_GetParam_ = LoadFn<GetParamFn>(module_, "ZAux_Direct_GetParam");
    ZAux_Direct_Single_Cancel_ = LoadFn<SingleCancelFn>(module_, "ZAux_Direct_Single_Cancel");
    ZAux_Direct_MSpherical_ = LoadFn<MSphericalFn>(module_, "ZAux_Direct_MSpherical");
    ZAux_Direct_GetAxisStatus_ = LoadFn<GetAxisStatusFn>(module_, "ZAux_Direct_GetAxisStatus");
    ZAux_Direct_GetFwdIn_ = LoadFn<GetFwdInFn>(module_, "ZAux_Direct_GetFwdIn");
    ZAux_Direct_GetRevIn_ = LoadFn<GetRevInFn>(module_, "ZAux_Direct_GetRevIn");
    ZAux_Direct_GetDatumIn_ = LoadFn<GetDatumInFn>(module_, "ZAux_Direct_GetDatumIn");
    ZAux_Direct_GetFsLimit_ = LoadFn<GetFsLimitFn>(module_, "ZAux_Direct_GetFsLimit");
    ZAux_Direct_GetRsLimit_ = LoadFn<GetRsLimitFn>(module_, "ZAux_Direct_GetRsLimit");
    ZAux_Direct_SetFwdIn_ = LoadFn<SetFwdInFn>(module_, "ZAux_Direct_SetFwdIn");
    ZAux_Direct_SetRevIn_ = LoadFn<SetRevInFn>(module_, "ZAux_Direct_SetRevIn");
    ZAux_Direct_SetDatumIn_ = LoadFn<SetDatumInFn>(module_, "ZAux_Direct_SetDatumIn");
    ZAux_Direct_SetFsLimit_ = LoadFn<SetFsLimitFn>(module_, "ZAux_Direct_SetFsLimit");
    ZAux_Direct_SetRsLimit_ = LoadFn<SetRsLimitFn>(module_, "ZAux_Direct_SetRsLimit");
    ZAux_Direct_GetIn_ = LoadFn<GetInFn>(module_, "ZAux_Direct_GetIn");
    ZAux_Direct_SetOp_ = LoadFn<SetOpFn>(module_, "ZAux_Direct_SetOp");
    ZAux_Direct_GetOp_ = LoadFn<GetOpFn>(module_, "ZAux_Direct_GetOp");
    ZAux_Direct_GetTable_ = LoadFn<GetTableFn>(module_, "ZAux_Direct_GetTable");
    ZAux_Direct_GetVrf_ = LoadFn<GetVrfFn>(module_, "ZAux_Direct_GetVrf");
    ZAux_Direct_SetTable_ = LoadFn<SetTableFn>(module_, "ZAux_Direct_SetTable");
    ZAux_Direct_SetVrf_ = LoadFn<SetVrfFn>(module_, "ZAux_Direct_SetVrf");
    ZAux_Direct_Single_Vmove_ = LoadFn<SingleVmoveFn>(module_, "ZAux_Direct_Single_Vmove");
    ZAux_Direct_Single_Datum_ = LoadFn<SingleDatumFn>(module_, "ZAux_Direct_Single_Datum");
    ZAux_Direct_MultiMovePvtAbs_ =
        LoadFn<MultiMovePvtAbsFn>(module_, "ZAux_Direct_MultiMovePvtAbs");
    ZAux_Direct_SetFastDec_ = LoadFn<SetFastDecFn>(module_, "ZAux_Direct_SetFastDec");
    ZAux_Trigger_ = LoadFn<TriggerFn>(module_, "ZAux_Trigger");

    if (!ZAux_OpenEth_ || !ZAux_Close_ || !ZAux_Direct_SetAtype_ || !ZAux_Direct_SetSpeed_ ||
        !ZAux_Direct_SetAccel_ || !ZAux_Direct_SetDecel_ || !ZAux_Direct_SetUnits_ ||
        !ZAux_Direct_SetMerge_ || !ZAux_Direct_MoveAbs_ ||
        !ZAux_Direct_GetIfIdle_ || !ZAux_Direct_GetDpos_ || !ZAux_Direct_GetMspeed_ ||
        !ZAux_Direct_GetParam_ || !ZAux_Direct_Single_Cancel_) {
        err = "zauxdll.dll missing required exports";
        FreeLibrary(static_cast<HMODULE>(module_));
        module_ = nullptr;
        return false;
    }

    loaded_ = true;
    return true;
}

bool ZMotionBridge::OpenEth(const std::string& ip, int timeoutMs, ZmcHandle& out, std::string& err)
{
    if (!EnsureLoaded(err))
        return false;
    if (timeoutMs <= 0)
        timeoutMs = 3000;
    std::string addr = ip;
    if (addr.empty())
        addr = "127.0.0.1";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    std::string lastErr = "ZAux_OpenEth timeout (zsimu/RTSys 未启动或未就绪?)";
    int attempts = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        if (AbortRequested()) {
            err = "connect aborted";
            return false;
        }
        ZmcHandle h = nullptr;
        {
            std::lock_guard<std::mutex> api(apiMu_);
            const int32_t rc = ZAux_OpenEth_(addr.data(), &h);
            if (rc == kErrSuccess && h) {
                out = h;
                return true;
            }
            std::ostringstream os;
            os << "ZAux_OpenEth failed, rc=" << rc;
            if (rc == 20008)
                os << " (仿真/网口未就绪)";
            lastErr = os.str();
        }
        ++attempts;
        if (attempts == 1 || attempts % 5 == 0) {
            PlatformLog::AppInfo("Connect",
                ("OpenEth retry ip=" + addr + " attempt=" + std::to_string(attempts) + " " + lastErr).c_str());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    err = lastErr + " after " + std::to_string(timeoutMs) + "ms";
    return false;
}

void ZMotionBridge::Close(ZmcHandle handle)
{
    std::lock_guard<std::mutex> api(apiMu_);
    if (handle && ZAux_Close_)
        ZAux_Close_(handle);
}

bool ZMotionBridge::SetupAxis(ZmcHandle handle, int axis, float speed, float accel, float decel,
    float units, std::string& err)
{
    std::lock_guard<std::mutex> api(apiMu_);
    if (!CheckRc("ZAux_Direct_SetAtype", ZAux_Direct_SetAtype_(handle, axis, 1), err))
        return false;
    if (!CheckRc("ZAux_Direct_SetUnits", ZAux_Direct_SetUnits_(handle, axis, units), err))
        return false;
    if (speed >= 0.f) {
        if (!CheckRc("ZAux_Direct_SetSpeed", ZAux_Direct_SetSpeed_(handle, axis, speed), err))
            return false;
    }
    if (!CheckRc("ZAux_Direct_SetAccel", ZAux_Direct_SetAccel_(handle, axis, accel), err))
        return false;
    if (!CheckRc("ZAux_Direct_SetDecel", ZAux_Direct_SetDecel_(handle, axis, decel), err))
        return false;
    return true;
}

bool ZMotionBridge::SetMerge(ZmcHandle handle, int masterAxis, bool on, std::string& err)
{
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_SetMerge", ZAux_Direct_SetMerge_(handle, masterAxis, on ? 1 : 0), err);
}

bool ZMotionBridge::DirectBase(ZmcHandle handle, int axisCount, const int* axisList, std::string& err)
{
    if (!ZAux_Direct_Base_) {
        err.clear();
        return true;
    }
    if (axisCount <= 0 || axisCount > 32 || !axisList) {
        err = "invalid DirectBase args";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_Base",
        ZAux_Direct_Base_(handle, axisCount, const_cast<int*>(axisList)), err);
}

bool ZMotionBridge::PrepareAxesForPvtAbs(ZmcHandle handle, int axisCount, std::string& err)
{
    if (axisCount <= 0 || axisCount > 32) {
        err = "invalid axisCount for PVT";
        return false;
    }
    int axes[32]{};
    for (int a = 0; a < axisCount; ++a)
        axes[a] = a;
    if (!DirectBase(handle, axisCount, axes, err))
        return false;
    for (int a = 0; a < axisCount; ++a) {
        if (!SetMerge(handle, a, true, err))
            return false;
        if (ZAux_Direct_SetFastDec_) {
            std::lock_guard<std::mutex> api(apiMu_);
            CheckRc("ZAux_Direct_SetFastDec", ZAux_Direct_SetFastDec_(handle, a, 100000.f), err);
        }
    }
    return true;
}

bool ZMotionBridge::RestoreMergeForBufferedSp(ZmcHandle handle, int axisCount, std::string& err)
{
    if (axisCount <= 1)
        return true;
    if (!SetMerge(handle, 0, false, err))
        return false;
    for (int a = 1; a < axisCount; ++a) {
        if (!SetMerge(handle, a, true, err))
            return false;
    }
    return true;
}

bool ZMotionBridge::GetForceSpeed(ZmcHandle handle, int axis, float& forceSpeed, std::string& err)
{
    forceSpeed = 0.f;
    if (!ZAux_Direct_GetForceSpeed_) {
        err = "ZAux_Direct_GetForceSpeed missing";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_GetForceSpeed", ZAux_Direct_GetForceSpeed_(handle, axis, &forceSpeed), err);
}

bool ZMotionBridge::WriteSpSegmentSpeed(ZmcHandle handle, int masterAxis, float pathSpeed, std::string& err)
{
    if (pathSpeed <= 0.f)
        return true;
    if (!ZAux_Direct_SetForceSpeed_) {
        err = "ZAux_Direct_SetForceSpeed missing; SP buffer ignores SetSpeed — update zauxdll";
        return false;
    }
    const float sp = pathSpeed < 1.f ? 1.f : pathSpeed;
    const float loose = sp * 50.f;
    if (!CheckRc("ZAux_Direct_SetForceSpeed", ZAux_Direct_SetForceSpeed_(handle, masterAxis, sp), err))
        return false;
    if (ZAux_Direct_SetStartMoveSpeed_) {
        if (!CheckRc("ZAux_Direct_SetStartMoveSpeed", ZAux_Direct_SetStartMoveSpeed_(handle, masterAxis, loose), err))
            return false;
    }
    if (ZAux_Direct_SetEndMoveSpeed_) {
        if (!CheckRc("ZAux_Direct_SetEndMoveSpeed", ZAux_Direct_SetEndMoveSpeed_(handle, masterAxis, loose), err))
            return false;
    }
    if (ZAux_Direct_GetForceSpeed_) {
        float readback = 0.f;
        if (CheckRc("ZAux_Direct_GetForceSpeed", ZAux_Direct_GetForceSpeed_(handle, masterAxis, &readback), err)) {
            const float tol = (std::max)(1.f, sp * 0.02f);
            if (std::abs(readback - sp) > tol) {
                std::ostringstream os;
                os << "SetForceSpeed axis=" << masterAxis << " wrote=" << sp << " readback=" << readback
                   << " (zauxdll 与写入不一致，SP 段速可能未生效)";
                PlatformLog::AppWarn("ZMotion", os.str().c_str());
            }
        }
    }
    return true;
}

bool ZMotionBridge::MoveAbsMulti(ZmcHandle handle, int axisCount, const float* positions, std::string& err,
    float pathSpeed)
{
    if (axisCount <= 0 || axisCount > 32) {
        err = "invalid axisCount for MoveAbs";
        return false;
    }
    int axes[32]{};
    float pos[32]{};
    for (int i = 0; i < axisCount; ++i) {
        axes[i] = i;
        pos[i] = positions[i];
    }
    std::lock_guard<std::mutex> api(apiMu_);
    if (pathSpeed > 0.f) {
        if (!WriteSpSegmentSpeed(handle, 0, pathSpeed, err))
            return false;
    }
    return CheckRc("ZAux_Direct_MoveAbs", ZAux_Direct_MoveAbs_(handle, axisCount, axes, pos), err);
}

bool ZMotionBridge::MoveAbsOne(ZmcHandle handle, int axis, float position, std::string& err)
{
    if (axis < 0 || axis > 31) {
        err = "invalid axis for MoveAbsOne";
        return false;
    }
    int axes[1] = {axis};
    float pos[1] = {position};
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_MoveAbs", ZAux_Direct_MoveAbs_(handle, 1, axes, pos), err);
}

bool ZMotionBridge::MoveAbsLineWithAux(ZmcHandle handle, int axisCount, int speedAxisCount, const float* positions,
    std::string& err)
{
    if (axisCount <= 0 || axisCount > 32 || !positions)
        return false;
    int lin = speedAxisCount < axisCount ? speedAxisCount : axisCount;
    if (lin < 1)
        lin = 1;
    if (!MoveAbsMulti(handle, lin, positions, err))
        return false;
    for (int a = lin; a < axisCount; ++a) {
        if (!MoveAbsOne(handle, a, positions[a], err))
            return false;
    }
    return true;
}

bool ZMotionBridge::MoveAbsSpMulti(ZmcHandle handle, int axisCount, const float* positions, float pathSpeed,
    std::string& err)
{
    if (!ZAux_Direct_MoveAbsSp_) {
        err = "ZAux_Direct_MoveAbsSp missing";
        return false;
    }
    if (axisCount <= 0 || axisCount > 32) {
        err = "invalid axisCount for MoveAbsSp";
        return false;
    }
    int axes[32]{};
    float pos[32]{};
    for (int i = 0; i < axisCount; ++i) {
        axes[i] = i;
        pos[i] = positions[i];
    }
    for (int attempt = 0; attempt < 512; ++attempt) {
        int32_t rc = 0;
        {
            std::lock_guard<std::mutex> api(apiMu_);
            if (!WriteSpSegmentSpeed(handle, 0, pathSpeed, err))
                return false;
            rc = ZAux_Direct_MoveAbsSp_(handle, axisCount, axes, pos);
        }
        if (rc == kErrSuccess)
            return true;
        if (rc != 1002)
            return CheckRc("ZAux_Direct_MoveAbsSp", rc, err);
        std::this_thread::sleep_for(std::chrono::milliseconds(5 + (attempt % 8)));
        if (!WaitBufferSpace(handle, 0, 60000, err, 1))
            return false;
    }
    err = "ZAux_Direct_MoveAbsSp buffer full (retries exhausted)";
    return false;
}

bool ZMotionBridge::MoveAbsSpOne(ZmcHandle handle, int axis, float position, std::string& err)
{
    if (!ZAux_Direct_MoveAbsSp_) {
        err = "ZAux_Direct_MoveAbsSp missing";
        return false;
    }
    if (axis < 0 || axis > 31) {
        err = "invalid axis for MoveAbsSpOne";
        return false;
    }
    int axes[1] = {axis};
    float pos[1] = {position};
    for (int attempt = 0; attempt < 512; ++attempt) {
        int32_t rc = 0;
        {
            std::lock_guard<std::mutex> api(apiMu_);
            rc = ZAux_Direct_MoveAbsSp_(handle, 1, axes, pos);
        }
        if (rc == kErrSuccess)
            return true;
        if (rc != 1002)
            return CheckRc("ZAux_Direct_MoveAbsSp", rc, err);
        std::this_thread::sleep_for(std::chrono::milliseconds(5 + (attempt % 8)));
        if (!WaitBufferSpace(handle, 0, 60000, err, 1))
            return false;
    }
    err = "ZAux_Direct_MoveAbsSp buffer full (retries exhausted)";
    return false;
}

bool ZMotionBridge::MoveAbsSpLineWithAux(ZmcHandle handle, int axisCount, int speedAxisCount,
    const float* positions, float pathSpeed, std::string& err)
{
    if (axisCount <= 0 || axisCount > 32 || !positions) {
        err = "invalid args for MoveAbsSpLineWithAux";
        return false;
    }
    int lin = speedAxisCount < axisCount ? speedAxisCount : axisCount;
    if (lin < 1)
        lin = 1;
    if (!MoveAbsSpMulti(handle, lin, positions, pathSpeed, err))
        return false;
    for (int a = lin; a < axisCount; ++a) {
        if (!MoveAbsSpOne(handle, a, positions[a], err))
            return false;
    }
    return true;
}

bool ZMotionBridge::Trigger(ZmcHandle handle, std::string& err)
{
    if (!ZAux_Trigger_) {
        err.clear();
        return true;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Trigger", ZAux_Trigger_(handle), err);
}

bool ZMotionBridge::MultiMovePvtAbs(ZmcHandle handle, int moveLen, int axisCount, const int* axisList,
    const uint32_t* ticks, const float* absPos, const float* speeds, std::string& err)
{
    if (!ZAux_Direct_MultiMovePvtAbs_) {
        err = "ZAux_Direct_MultiMovePvtAbs missing";
        return false;
    }
    if (moveLen <= 0 || axisCount <= 0 || !axisList || !ticks || !absPos || !speeds) {
        err = "invalid MultiMovePvtAbs args";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_MultiMovePvtAbs",
        ZAux_Direct_MultiMovePvtAbs_(handle, moveLen, axisCount, const_cast<int*>(axisList),
            const_cast<uint32_t*>(ticks), const_cast<float*>(absPos), const_cast<float*>(speeds)),
        err);
}

bool ZMotionBridge::GetRemainBuffer(ZmcHandle handle, int masterAxis, int& remain, std::string& err)
{
    if (!ZAux_Direct_GetRemain_Buffer_) {
        remain = 1;
        err.clear();
        return true;
    }
    int val = 0;
    std::lock_guard<std::mutex> api(apiMu_);
    if (!CheckRc("ZAux_Direct_GetRemain_Buffer", ZAux_Direct_GetRemain_Buffer_(handle, masterAxis, &val), err))
        return false;
    remain = val;
    return true;
}

void ZMotionBridge::SetAbortProbe(AbortProbe fn)
{
    abortProbe_ = fn;
}

bool ZMotionBridge::AbortRequested() const
{
    return abortProbe_ != nullptr && abortProbe_();
}

bool ZMotionBridge::WaitBufferSpace(ZmcHandle handle, int masterAxis, int timeoutMs, std::string& err,
    int minRemain)
{
    if (minRemain < 1)
        minRemain = 1;
    const int waitMs = timeoutMs > 0 ? timeoutMs : 1;
    const auto started = std::chrono::steady_clock::now();
    const auto deadline = started + std::chrono::milliseconds(waitMs);
    auto lastDiag = started;
    for (;;) {
        if (AbortRequested()) {
            err = "aborted";
            return false;
        }
        int remain = 0;
        if (!GetRemainBuffer(handle, masterAxis, remain, err))
            return false;
        if (remain >= minRemain) {
            const auto elapsedMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started)
                    .count();
            if (elapsedMs >= 2000) {
                PlatformLog::AppInfo("ZMotion",
                    ("WaitBufferSpace ok master=" + std::to_string(masterAxis) + " need>=" +
                        std::to_string(minRemain) + " remain=" + std::to_string(remain) +
                        " waitedMs=" + std::to_string(elapsedMs))
                        .c_str());
            }
            return true;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            std::ostringstream os;
            os << "controller motion buffer full (need>=" << minRemain << " remain=" << remain << ")";
            err = os.str();
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count();
            PlatformLog::AppWarn("ZMotion",
                ("WaitBufferSpace TIMEOUT master=" + std::to_string(masterAxis) + " " + err +
                    " waitedMs=" + std::to_string(elapsedMs))
                    .c_str());
            return false;
        }
        if (now - lastDiag >= std::chrono::seconds(5)) {
            lastDiag = now;
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count();
            PlatformLog::AppInfo("ZMotion",
                ("WaitBufferSpace waiting master=" + std::to_string(masterAxis) + " need>=" +
                    std::to_string(minRemain) + " remain=" + std::to_string(remain) +
                    " elapsedMs=" + std::to_string(elapsedMs))
                    .c_str());
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

bool ZMotionBridge::CancelClearBuffer(ZmcHandle handle, int axis, std::string& err)
{
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_Single_Cancel", ZAux_Direct_Single_Cancel_(handle, axis, 0), err);
}

bool ZMotionBridge::MSphericalRel(ZmcHandle handle, int axisCount, const int* axes, float endX, float endY,
    float endZ, float midX, float midY, float midZ, int mode, float helical4, float helical5,
    std::string& err, float pathSpeed)
{
    if (!ZAux_Direct_MSpherical_) {
        err = "zauxdll.dll missing ZAux_Direct_MSpherical";
        return false;
    }
    if (axisCount < 3 || axisCount > 32) {
        err = "MSpherical requires axisCount 3..32";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    if (pathSpeed > 0.f) {
        if (!WriteSpSegmentSpeed(handle, axes[0], pathSpeed, err))
            return false;
    }
    const int32_t rc = ZAux_Direct_MSpherical_(handle, axisCount, const_cast<int*>(axes), endX, endY, endZ,
        midX, midY, midZ, mode, helical4, helical5);
    return CheckRc("ZAux_Direct_MSpherical", rc, err);
}

bool ZMotionBridge::MSphericalSpRel(ZmcHandle handle, int axisCount, const int* axes, float endX, float endY,
    float endZ, float midX, float midY, float midZ, int mode, float helical4, float helical5, float pathSpeed,
    std::string& err)
{
    if (!ZAux_Direct_MSphericalSp_) {
        err = "ZAux_Direct_MSphericalSp missing";
        return false;
    }
    if (axisCount < 3 || axisCount > 32) {
        err = "MSphericalSp requires axisCount 3..32";
        return false;
    }
    for (int attempt = 0; attempt < 512; ++attempt) {
        int32_t rc = 0;
        {
            std::lock_guard<std::mutex> api(apiMu_);
            if (!WriteSpSegmentSpeed(handle, axes[0], pathSpeed, err))
                return false;
            rc = ZAux_Direct_MSphericalSp_(handle, axisCount, const_cast<int*>(axes), endX, endY, endZ, midX,
                midY, midZ, mode, helical4, helical5);
        }
        if (rc == kErrSuccess)
            return true;
        if (rc != 1002)
            return CheckRc("ZAux_Direct_MSphericalSp", rc, err);
        std::this_thread::sleep_for(std::chrono::milliseconds(5 + (attempt % 8)));
        if (!WaitBufferSpace(handle, axes[0], 60000, err, 1))
            return false;
    }
    err = "ZAux_Direct_MSphericalSp buffer full (retries exhausted)";
    return false;
}

bool ZMotionBridge::IsAxisIdle(ZmcHandle handle, int axis, bool& idle, std::string& err)
{
    bool complete = false;
    if (!IsAxisMotionComplete(handle, axis, complete, err))
        return false;
    idle = complete;
    return true;
}

bool ZMotionBridge::IsAxisMotionComplete(ZmcHandle handle, int axis, bool& complete, std::string& err)
{
    int v = 0;
    std::lock_guard<std::mutex> api(apiMu_);
    if (CheckRc("ZAux_Direct_GetIfIdle", ZAux_Direct_GetIfIdle_(handle, axis, &v), err)) {
        if (v == 1) {
            complete = true;
            return true;
        }
    } else {
        err.clear();
    }
    float idleParam = 0.f;
    if (CheckRc("ZAux_Direct_GetParam", ZAux_Direct_GetParam_(handle, "IDLE", axis, &idleParam), err)) {
        if (idleParam < 0.f) {
            complete = true;
            return true;
        }
    } else {
        err.clear();
    }
    complete = false;
    return true;
}

bool ZMotionBridge::WaitAxesIdle(ZmcHandle handle, int axisCount, int timeoutMs, std::string& err,
    int onlyAxis)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    int stuckAxis = -1;
    while (std::chrono::steady_clock::now() < deadline) {
        if (AbortRequested()) {
            err = "aborted";
            return false;
        }
        bool allIdle = true;
        for (int a = 0; a < axisCount; ++a) {
            if (onlyAxis >= 0 && a != onlyAxis)
                continue;
            bool complete = false;
            std::string aerr;
            if (!IsAxisMotionComplete(handle, a, complete, aerr)) {
                err = aerr;
                return false;
            }
            if (!complete) {
                allIdle = false;
                stuckAxis = a;
            }
        }
        if (allIdle)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (stuckAxis >= 0) {
        err = "wait axes idle timeout axis=" + std::to_string(stuckAxis) +
              (onlyAxis >= 0 ? " (master-only wait)" : "") +
              " — GetIfIdle!=1 and IDLE param not complete";
    } else {
        err = "wait axes idle timeout";
    }
    return false;
}

bool ZMotionBridge::CancelAll(ZmcHandle handle, int axisCount, std::string& err)
{
    for (int a = 0; a < axisCount; ++a) {
        if (!CancelAxis(handle, a, err))
            return false;
    }
    return true;
}

bool ZMotionBridge::CancelAxis(ZmcHandle handle, int axis, std::string& err)
{
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_Single_Cancel", ZAux_Direct_Single_Cancel_(handle, axis, 2), err);
}

bool ZMotionBridge::JogVmove(ZmcHandle handle, int axis, int direction, float speed, std::string& err)
{
    if (!ZAux_Direct_Single_Vmove_) {
        err = "ZAux_Direct_Single_Vmove missing";
        return false;
    }
    if (axis < 0 || axis > 31) {
        err = "invalid axis";
        return false;
    }
    const float spd = speed > 0.f ? speed : 10.f;
    const int32_t idir = direction >= 0 ? 1 : -1;
    std::lock_guard<std::mutex> api(apiMu_);
    if (!CheckRc("ZAux_Direct_SetSpeed", ZAux_Direct_SetSpeed_(handle, axis, spd), err))
        return false;
    return CheckRc("ZAux_Direct_Single_Vmove", ZAux_Direct_Single_Vmove_(handle, axis, idir), err);
}

bool ZMotionBridge::DatumHome(ZmcHandle handle, int axis, int mode, std::string& err)
{
    if (!ZAux_Direct_Single_Datum_) {
        err = "ZAux_Direct_Single_Datum missing";
        return false;
    }
    if (axis < 0 || axis > 31) {
        err = "invalid axis";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_Single_Datum", ZAux_Direct_Single_Datum_(handle, axis, mode), err);
}

bool ZMotionBridge::MoveRel(ZmcHandle handle, int axis, float delta, float speed, std::string& err)
{
    if (axis < 0 || axis > 31) {
        err = "invalid axis";
        return false;
    }
    const float spd = speed > 0.f ? speed : 100.f;
    std::lock_guard<std::mutex> api(apiMu_);
    float pos = 0.f;
    if (!ZAux_Direct_GetMpos_) {
        err = "ZAux_Direct_GetMpos missing";
        return false;
    }
    if (!CheckRc("ZAux_Direct_GetMpos", ZAux_Direct_GetMpos_(handle, axis, &pos), err))
        return false;
    if (!CheckRc("ZAux_Direct_SetSpeed", ZAux_Direct_SetSpeed_(handle, axis, spd), err))
        return false;
    int axes[1] = {axis};
    float target[1] = {pos + delta};
    return CheckRc("ZAux_Direct_MoveAbs", ZAux_Direct_MoveAbs_(handle, 1, axes, target), err);
}

bool ZMotionBridge::ApplyAxisParams(ZmcHandle handle, int axis, float speed, float accel, float decel,
    float units, std::string& err)
{
    if (axis < 0 || axis > 31) {
        err = "invalid axis";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    if (speed >= 0.f) {
        if (!CheckRc("ZAux_Direct_SetSpeed", ZAux_Direct_SetSpeed_(handle, axis, speed), err))
            return false;
    }
    if (accel >= 0.f) {
        if (!CheckRc("ZAux_Direct_SetAccel", ZAux_Direct_SetAccel_(handle, axis, accel), err))
            return false;
    }
    if (decel >= 0.f) {
        if (!CheckRc("ZAux_Direct_SetDecel", ZAux_Direct_SetDecel_(handle, axis, decel), err))
            return false;
    }
    if (units >= 0.f) {
        if (!CheckRc("ZAux_Direct_SetUnits", ZAux_Direct_SetUnits_(handle, axis, units), err))
            return false;
    }
    return true;
}

bool ZMotionBridge::WriteTable(ZmcHandle handle, int index, float value, std::string& err)
{
    if (!ZAux_Direct_SetTable_) {
        err = "ZAux_Direct_SetTable missing";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_SetTable", ZAux_Direct_SetTable_(handle, index, value), err);
}

bool ZMotionBridge::WriteVr(ZmcHandle handle, int index, float value, std::string& err)
{
    if (!ZAux_Direct_SetVrf_) {
        err = "ZAux_Direct_SetVrf missing";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_SetVrf", ZAux_Direct_SetVrf_(handle, index, value), err);
}

bool ZMotionBridge::ReadIn(ZmcHandle handle, int ionum, int& activeHigh, std::string& err)
{
    if (!ZAux_Direct_GetIn_) {
        err = "ZAux_Direct_GetIn missing";
        return false;
    }
    if (ionum < 0) {
        err = "invalid ionum for GetIn";
        return false;
    }
    uint32_t v = 0;
    std::lock_guard<std::mutex> api(apiMu_);
    if (!CheckRc("ZAux_Direct_GetIn", ZAux_Direct_GetIn_(handle, ionum, &v), err))
        return false;
    activeHigh = v != 0 ? 1 : 0;
    return true;
}

bool ZMotionBridge::SetOut(ZmcHandle handle, int ionum, int value, std::string& err)
{
    if (!ZAux_Direct_SetOp_) {
        err = "ZAux_Direct_SetOp missing";
        return false;
    }
    if (ionum < 0) {
        err = "invalid ionum for SetOp";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_SetOp", ZAux_Direct_SetOp_(handle, ionum, value ? 1u : 0u), err);
}

bool ZMotionBridge::ReadTable(ZmcHandle handle, int index, float& value, std::string& err)
{
    if (!ZAux_Direct_GetTable_) {
        err = "ZAux_Direct_GetTable missing";
        return false;
    }
    if (index < 0) {
        err = "invalid table index";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_GetTable", ZAux_Direct_GetTable_(handle, index, 1, &value), err);
}

bool ZMotionBridge::ReadVr(ZmcHandle handle, int index, float& value, std::string& err)
{
    if (!ZAux_Direct_GetVrf_) {
        err = "ZAux_Direct_GetVrf missing";
        return false;
    }
    if (index < 0) {
        err = "invalid vr index";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_GetVrf", ZAux_Direct_GetVrf_(handle, index, 1, &value), err);
}

bool ZMotionBridge::ReadOp(ZmcHandle handle, int ionum, int& activeHigh, std::string& err)
{
    if (!ZAux_Direct_GetOp_) {
        err = "ZAux_Direct_GetOp missing";
        return false;
    }
    if (ionum < 0) {
        err = "invalid ionum for GetOp";
        return false;
    }
    uint32_t v = 0;
    std::lock_guard<std::mutex> api(apiMu_);
    if (!CheckRc("ZAux_Direct_GetOp", ZAux_Direct_GetOp_(handle, ionum, &v), err))
        return false;
    activeHigh = v != 0 ? 1 : 0;
    return true;
}

bool ZMotionBridge::ReadAxisStatus(ZmcHandle handle, int axis, int& status, std::string& err)
{
    if (!ZAux_Direct_GetAxisStatus_) {
        err = "ZAux_Direct_GetAxisStatus missing";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_GetAxisStatus", ZAux_Direct_GetAxisStatus_(handle, axis, &status), err);
}

bool ZMotionBridge::ReadParam(ZmcHandle handle, const char* paramName, int axis, float& value, std::string& err)
{
    if (!ZAux_Direct_GetParam_) {
        err = "ZAux_Direct_GetParam missing";
        return false;
    }
    if (!paramName || !paramName[0]) {
        err = "param name required";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    return CheckRc("ZAux_Direct_GetParam", ZAux_Direct_GetParam_(handle, paramName, axis, &value), err);
}

bool ZMotionBridge::ReadAxis(ZmcHandle handle, int axis, bool useMpos, float& position, float& mspeed,
    std::string& err, bool readMspeed)
{
    std::lock_guard<std::mutex> api(apiMu_);
    if (useMpos) {
        if (!ZAux_Direct_GetMpos_) {
            err = "ZAux_Direct_GetMpos missing";
            return false;
        }
        if (!CheckRc("ZAux_Direct_GetMpos", ZAux_Direct_GetMpos_(handle, axis, &position), err))
            return false;
    } else {
        if (!ZAux_Direct_GetDpos_) {
            err = "ZAux_Direct_GetDpos missing";
            return false;
        }
        if (!CheckRc("ZAux_Direct_GetDpos", ZAux_Direct_GetDpos_(handle, axis, &position), err))
            return false;
    }
    if (readMspeed) {
        if (!CheckRc("ZAux_Direct_GetMspeed", ZAux_Direct_GetMspeed_(handle, axis, &mspeed), err))
            return false;
    }
    // readMspeed=false：不读 MSPEED，也不改调用方传入的 mspeed（供 MPOS/DPOS 分两次读时保留速度）。
    return true;
}

bool ZMotionBridge::HasLimitsReadApi() const
{
    return ZAux_Direct_GetFwdIn_ && ZAux_Direct_GetRevIn_ && ZAux_Direct_GetFsLimit_ &&
           ZAux_Direct_GetRsLimit_ && ZAux_Direct_GetAxisStatus_;
}

bool ZMotionBridge::HasLimitsWriteApi() const
{
    return ZAux_Direct_SetFwdIn_ && ZAux_Direct_SetRevIn_ && ZAux_Direct_SetFsLimit_ &&
           ZAux_Direct_SetRsLimit_;
}

bool ZMotionBridge::HasLimitsApi() const
{
    return HasLimitsReadApi() && HasLimitsWriteApi();
}

namespace {
constexpr int kAxisStFwdHard = 16;
constexpr int kAxisStRevHard = 32;
constexpr int kAxisStFsExceeded = 512;
constexpr int kAxisStRsExceeded = 1024;
} // namespace

bool ZMotionBridge::ReadLimitField(ZmcHandle handle, int axis, const char* fieldKeyLower, float& value,
    std::string& err)
{
    value = 0.f;
    if (!fieldKeyLower || !fieldKeyLower[0]) {
        err = "limit field key required";
        return false;
    }
    if (!HasLimitsReadApi()) {
        err = "zauxdll limit read APIs missing (GetFwdIn/GetFsLimit/GetAxisStatus...)";
        return false;
    }
    std::string f = fieldKeyLower;
    for (auto& c : f)
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    std::lock_guard<std::mutex> api(apiMu_);
    int iVal = 0;
    float fVal = 0.f;
    if (f == "fwdin") {
        if (!CheckRc("ZAux_Direct_GetFwdIn", ZAux_Direct_GetFwdIn_(handle, axis, &iVal), err))
            return false;
        value = static_cast<float>(iVal);
        return true;
    }
    if (f == "revin") {
        if (!CheckRc("ZAux_Direct_GetRevIn", ZAux_Direct_GetRevIn_(handle, axis, &iVal), err))
            return false;
        value = static_cast<float>(iVal);
        return true;
    }
    if (f == "datumin") {
        if (!ZAux_Direct_GetDatumIn_) {
            err = "ZAux_Direct_GetDatumIn missing";
            return false;
        }
        if (!CheckRc("ZAux_Direct_GetDatumIn", ZAux_Direct_GetDatumIn_(handle, axis, &iVal), err))
            return false;
        value = static_cast<float>(iVal);
        return true;
    }
    if (f == "fslimit") {
        if (!CheckRc("ZAux_Direct_GetFsLimit", ZAux_Direct_GetFsLimit_(handle, axis, &fVal), err))
            return false;
        value = fVal;
        return true;
    }
    if (f == "rslimit") {
        if (!CheckRc("ZAux_Direct_GetRsLimit", ZAux_Direct_GetRsLimit_(handle, axis, &fVal), err))
            return false;
        value = fVal;
        return true;
    }
    if (f == "fwdhard" || f == "revhard" || f == "fsexceeded" || f == "rsexceeded") {
        if (!CheckRc("ZAux_Direct_GetAxisStatus", ZAux_Direct_GetAxisStatus_(handle, axis, &iVal), err))
            return false;
        int mask = 0;
        if (f == "fwdhard")
            mask = kAxisStFwdHard;
        else if (f == "revhard")
            mask = kAxisStRevHard;
        else if (f == "fsexceeded")
            mask = kAxisStFsExceeded;
        else
            mask = kAxisStRsExceeded;
        value = (iVal & mask) != 0 ? 1.f : 0.f;
        return true;
    }
    err = "unknown limit field: " + f;
    return false;
}

bool ZMotionBridge::ReadLimits(ZmcHandle handle, int axis, ZAxisLimits& out, std::string& err)
{
    if (!HasLimitsReadApi()) {
        err = "zauxdll limit read APIs missing (GetFwdIn/GetFsLimit/GetAxisStatus...)";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    int iVal = 0;
    float fVal = 0.f;
    if (!CheckRc("ZAux_Direct_GetFwdIn", ZAux_Direct_GetFwdIn_(handle, axis, &iVal), err))
        return false;
    out.fwdIn = iVal;
    if (!CheckRc("ZAux_Direct_GetRevIn", ZAux_Direct_GetRevIn_(handle, axis, &iVal), err))
        return false;
    out.revIn = iVal;
    out.datumIn = -1;
    if (ZAux_Direct_GetDatumIn_) {
        if (CheckRc("ZAux_Direct_GetDatumIn", ZAux_Direct_GetDatumIn_(handle, axis, &iVal), err))
            out.datumIn = iVal;
    }
    if (!CheckRc("ZAux_Direct_GetFsLimit", ZAux_Direct_GetFsLimit_(handle, axis, &fVal), err))
        return false;
    out.fsLimit = fVal;
    if (!CheckRc("ZAux_Direct_GetRsLimit", ZAux_Direct_GetRsLimit_(handle, axis, &fVal), err))
        return false;
    out.rsLimit = fVal;
    iVal = 0;
    if (!CheckRc("ZAux_Direct_GetAxisStatus", ZAux_Direct_GetAxisStatus_(handle, axis, &iVal), err))
        return false;
    out.axisStatus = iVal;
    return true;
}

bool ZMotionBridge::WriteLimits(ZmcHandle handle, int axis, const std::optional<int>& fwdIn,
    const std::optional<int>& revIn, const std::optional<int>& datumIn, const std::optional<float>& fsLimit,
    const std::optional<float>& rsLimit, std::string& err)
{
    if (!HasLimitsWriteApi()) {
        err = "zauxdll limit write APIs missing (SetFwdIn/SetFsLimit...)";
        return false;
    }
    std::lock_guard<std::mutex> api(apiMu_);
    if (fwdIn) {
        if (!CheckRc("ZAux_Direct_SetFwdIn", ZAux_Direct_SetFwdIn_(handle, axis, *fwdIn), err))
            return false;
    }
    if (revIn) {
        if (!CheckRc("ZAux_Direct_SetRevIn", ZAux_Direct_SetRevIn_(handle, axis, *revIn), err))
            return false;
    }
    if (datumIn) {
        if (!ZAux_Direct_SetDatumIn_) {
            err = "ZAux_Direct_SetDatumIn missing";
            return false;
        }
        if (!CheckRc("ZAux_Direct_SetDatumIn", ZAux_Direct_SetDatumIn_(handle, axis, *datumIn), err))
            return false;
    }
    if (fsLimit) {
        if (!CheckRc("ZAux_Direct_SetFsLimit", ZAux_Direct_SetFsLimit_(handle, axis, *fsLimit), err))
            return false;
    }
    if (rsLimit) {
        if (!CheckRc("ZAux_Direct_SetRsLimit", ZAux_Direct_SetRsLimit_(handle, axis, *rsLimit), err))
            return false;
    }
    return true;
}

bool UseZMotionLink(const std::string& linkKind)
{
    const std::string k = ToLower(linkKind.empty() ? "simulator" : linkKind);
    return k == "simulator" || k == "rtsys" || k == "ethernet";
}

std::string ResolveZMotionIp(const std::string& endpoint)
{
    const std::string e = ToLower(endpoint);
    if (endpoint.empty() || e == "sim0" || e == "rtsys" || e == "sim" || e == "local1")
        return "127.0.0.1";
    if (LooksLikeIp(endpoint))
        return endpoint;
    return endpoint;
}