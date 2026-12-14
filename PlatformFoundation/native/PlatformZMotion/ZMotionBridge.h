#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

using ZmcHandle = void*;

/** 单轴限位配置与 AXISSTATUS（正运动）。 */
struct ZAxisLimits {
    int fwdIn = -1;
    int revIn = -1;
    int datumIn = -1;
    float fsLimit = 0.f;
    float rsLimit = 0.f;
    int axisStatus = 0;
};

/** 动态加载 zauxdll.dll，连接正运动控制器 / RTSys 网口仿真（127.0.0.1）。 */
class ZMotionBridge {
public:
    static ZMotionBridge& Instance();

    bool EnsureLoaded(std::string& err);
    bool IsLoaded() const { return loaded_; }

    bool OpenEth(const std::string& ip, int timeoutMs, ZmcHandle& out, std::string& err);
    void Close(ZmcHandle handle);

    bool SetupAxis(ZmcHandle handle, int axis, float speed, float accel, float decel, float units,
        std::string& err);
    bool SetMerge(ZmcHandle handle, int masterAxis, bool on, std::string& err);
    bool MoveAbsMulti(ZmcHandle handle, int axisCount, const float* positions, std::string& err);
    bool MoveAbsOne(ZmcHandle handle, int axis, float position, std::string& err);
    bool MoveAbsLineWithAux(ZmcHandle handle, int axisCount, int speedAxisCount, const float* positions,
        std::string& err);
    /** 绝对多轴直线 SP：写入控制器运动缓冲（需 MERGE + 连续插补）。 */
    /** pathSpeed>0 时在 MoveAbsSp 前写 FORCE_SPEED（SP 不用 SetSpeed）。 */
    bool MoveAbsSpMulti(ZmcHandle handle, int axisCount, const float* positions, float pathSpeed,
        std::string& err);
    /** 单轴 SP（不写 FORCE_SPEED，用于旋转/附加轴跟动）。 */
    bool MoveAbsSpOne(ZmcHandle handle, int axis, float position, std::string& err);
    /** 前 speedAxisCount 轴用 pathSpeed；其余轴单独 SP 跟动。 */
    bool MoveAbsSpLineWithAux(ZmcHandle handle, int axisCount, int speedAxisCount, const float* positions,
        float pathSpeed, std::string& err);
    /** 空间三点圆弧（相对坐标），imode=0：当前点 + 中间点 + 终点。axisCount 为参与插补轴数（≥3）。 */
    bool MSphericalRel(ZmcHandle handle, int axisCount, const int* axes, float endX, float endY, float endZ,
        float midX, float midY, float midZ, int mode, float helical4, float helical5, std::string& err);
    bool MSphericalSpRel(ZmcHandle handle, int axisCount, const int* axes, float endX, float endY, float endZ,
        float midX, float midY, float midZ, int mode, float helical4, float helical5, float pathSpeed,
        std::string& err);
    bool HasMSpherical() const { return ZAux_Direct_MSpherical_ != nullptr; }
    bool HasMSphericalSp() const { return ZAux_Direct_MSphericalSp_ != nullptr; }
    bool HasBufferedMove() const { return ZAux_Direct_MoveAbsSp_ != nullptr; }
    bool HasGetRemainBuffer() const { return ZAux_Direct_GetRemain_Buffer_ != nullptr; }
    bool GetRemainBuffer(ZmcHandle handle, int masterAxis, int& remain, std::string& err);
    /** 等待主轴剩余缓冲位 ≥ minRemain（控制器内部队列，默认 1）。 */
    bool WaitBufferSpace(ZmcHandle handle, int masterAxis, int timeoutMs, std::string& err, int minRemain = 1);
    /** imode=0：取消并清空该轴运动缓冲。 */
    bool CancelClearBuffer(ZmcHandle handle, int axis, std::string& err);
    bool WaitAxesIdle(ZmcHandle handle, int axisCount, int timeoutMs, std::string& err);
    bool CancelAll(ZmcHandle handle, int axisCount, std::string& err);
    bool CancelAxis(ZmcHandle handle, int axis, std::string& err);
    /** 连续速度点动（Single_Vmove）；先 SetSpeed。 */
    bool JogVmove(ZmcHandle handle, int axis, int direction, float speed, std::string& err);
    bool DatumHome(ZmcHandle handle, int axis, int mode, std::string& err);
    bool MoveRel(ZmcHandle handle, int axis, float delta, float speed, std::string& err);
    bool ApplyAxisParams(ZmcHandle handle, int axis, float speed, float accel, float decel, float units,
        std::string& err);
    bool WriteTable(ZmcHandle handle, int index, float value, std::string& err);
    bool WriteVr(ZmcHandle handle, int index, float value, std::string& err);
    /** useMpos=true 读反馈 MPOS，false 读指令 DPOS。readMspeed=false 可省一次网口往返。 */
    bool ReadAxis(ZmcHandle handle, int axis, bool useMpos, float& position, float& mspeed, std::string& err,
        bool readMspeed = true);
    bool HasGetMpos() const { return ZAux_Direct_GetMpos_ != nullptr; }
    bool HasDigitalIo() const { return ZAux_Direct_GetIn_ != nullptr && ZAux_Direct_SetOp_ != nullptr; }
    /** 读数字输入 ionum；activeHigh 为 1 表示 ON。 */
    bool ReadIn(ZmcHandle handle, int ionum, int& activeHigh, std::string& err);
    bool SetOut(ZmcHandle handle, int ionum, int value, std::string& err);
    bool IsAxisIdle(ZmcHandle handle, int axis, bool& idle, std::string& err);
    bool ReadTable(ZmcHandle handle, int index, float& value, std::string& err);
    bool ReadVr(ZmcHandle handle, int index, float& value, std::string& err);
    bool ReadOp(ZmcHandle handle, int ionum, int& activeHigh, std::string& err);
    bool ReadAxisStatus(ZmcHandle handle, int axis, int& status, std::string& err);
    bool ReadParam(ZmcHandle handle, const char* paramName, int axis, float& value, std::string& err);
    /** GetIfIdle 或 BAS 参数 IDLE（负值表示完成）综合判断。 */
    bool IsAxisMotionComplete(ZmcHandle handle, int axis, bool& complete, std::string& err);

    /** 限位读（GetFwdIn/GetFsLimit/GetAxisStatus 等），不要求 Set* 导出。 */
    bool HasLimitsReadApi() const;
    /** 限位写（SetFwdIn/SetFsLimit 等）。 */
    bool HasLimitsWriteApi() const;
    /** @deprecated 读写均需时用这个；读限位请用 HasLimitsReadApi。 */
    bool HasLimitsApi() const;
    bool ReadLimits(ZmcHandle handle, int axis, ZAxisLimits& out, std::string& err);
    /** fieldKey 为小写限位字段名（与 monitor pollKey 后缀一致，如 fwdin、fslimit、fwdhard）。 */
    bool ReadLimitField(ZmcHandle handle, int axis, const char* fieldKeyLower, float& value, std::string& err);
    bool WriteLimits(ZmcHandle handle, int axis, const std::optional<int>& fwdIn, const std::optional<int>& revIn,
        const std::optional<int>& datumIn, const std::optional<float>& fsLimit, const std::optional<float>& rsLimit,
        std::string& err);

private:
    ZMotionBridge() = default;

    bool loaded_ = false;
    void* module_ = nullptr;

    using OpenEthFn = int32_t(__stdcall*)(char*, ZmcHandle*);
    using CloseFn = int32_t(__stdcall*)(ZmcHandle);
    using SetAtypeFn = int32_t(__stdcall*)(ZmcHandle, int, int);
    using SetSpeedFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using SetAccelFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using SetDecelFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using SetUnitsFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using SetMergeFn = int32_t(__stdcall*)(ZmcHandle, int, int);
    using SetForceSpeedFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using SetStartMoveSpeedFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using SetEndMoveSpeedFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using MoveAbsFn = int32_t(__stdcall*)(ZmcHandle, int, int*, float*);
    using MoveAbsSpFn = int32_t(__stdcall*)(ZmcHandle, int, int*, float*);
    using MSphericalFn = int32_t(__stdcall*)(ZmcHandle, int, int*, float, float, float, float, float, float,
        int, float, float);
    using MSphericalSpFn = int32_t(__stdcall*)(ZmcHandle, int, int*, float, float, float, float, float, float,
        int, float, float);
    using GetRemainBufferFn = int32_t(__stdcall*)(ZmcHandle, int, int*);
    using GetIfIdleFn = int32_t(__stdcall*)(ZmcHandle, int, int*);
    using GetDposFn = int32_t(__stdcall*)(ZmcHandle, int, float*);
    using GetMposFn = int32_t(__stdcall*)(ZmcHandle, int, float*);
    using GetMspeedFn = int32_t(__stdcall*)(ZmcHandle, int, float*);
    using GetParamFn = int32_t(__stdcall*)(ZmcHandle, const char*, int, float*);
    using SingleCancelFn = int32_t(__stdcall*)(ZmcHandle, int, int);
    using SingleVmoveFn = int32_t(__stdcall*)(ZmcHandle, int, int32_t);
    using SingleDatumFn = int32_t(__stdcall*)(ZmcHandle, int, int);
    using SetTableFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using SetVrfFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using GetAxisStatusFn = int32_t(__stdcall*)(ZmcHandle, int, int*);
    using GetFwdInFn = int32_t(__stdcall*)(ZmcHandle, int, int*);
    using GetRevInFn = int32_t(__stdcall*)(ZmcHandle, int, int*);
    using GetDatumInFn = int32_t(__stdcall*)(ZmcHandle, int, int*);
    using GetFsLimitFn = int32_t(__stdcall*)(ZmcHandle, int, float*);
    using GetRsLimitFn = int32_t(__stdcall*)(ZmcHandle, int, float*);
    using SetFwdInFn = int32_t(__stdcall*)(ZmcHandle, int, int32_t);
    using SetRevInFn = int32_t(__stdcall*)(ZmcHandle, int, int32_t);
    using SetDatumInFn = int32_t(__stdcall*)(ZmcHandle, int, int32_t);
    using SetFsLimitFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using SetRsLimitFn = int32_t(__stdcall*)(ZmcHandle, int, float);
    using GetInFn = int32_t(__stdcall*)(ZmcHandle, int, uint32_t*);
    using SetOpFn = int32_t(__stdcall*)(ZmcHandle, int, uint32_t);
    using GetOpFn = int32_t(__stdcall*)(ZmcHandle, int, uint32_t*);
    using GetTableFn = int32_t(__stdcall*)(ZmcHandle, int, int, float*);
    using GetVrfFn = int32_t(__stdcall*)(ZmcHandle, int, int, float*);

    OpenEthFn ZAux_OpenEth_ = nullptr;
    CloseFn ZAux_Close_ = nullptr;
    SetAtypeFn ZAux_Direct_SetAtype_ = nullptr;
    SetSpeedFn ZAux_Direct_SetSpeed_ = nullptr;
    SetAccelFn ZAux_Direct_SetAccel_ = nullptr;
    SetDecelFn ZAux_Direct_SetDecel_ = nullptr;
    SetUnitsFn ZAux_Direct_SetUnits_ = nullptr;
    SetMergeFn ZAux_Direct_SetMerge_ = nullptr;
    SetForceSpeedFn ZAux_Direct_SetForceSpeed_ = nullptr;
    SetStartMoveSpeedFn ZAux_Direct_SetStartMoveSpeed_ = nullptr;
    SetEndMoveSpeedFn ZAux_Direct_SetEndMoveSpeed_ = nullptr;
    bool WriteSpSegmentSpeed(ZmcHandle handle, int masterAxis, float pathSpeed, std::string& err);
    MoveAbsFn ZAux_Direct_MoveAbs_ = nullptr;
    MoveAbsSpFn ZAux_Direct_MoveAbsSp_ = nullptr;
    MSphericalFn ZAux_Direct_MSpherical_ = nullptr;
    MSphericalSpFn ZAux_Direct_MSphericalSp_ = nullptr;
    GetRemainBufferFn ZAux_Direct_GetRemain_Buffer_ = nullptr;
    GetIfIdleFn ZAux_Direct_GetIfIdle_ = nullptr;
    GetDposFn ZAux_Direct_GetDpos_ = nullptr;
    GetMposFn ZAux_Direct_GetMpos_ = nullptr;
    GetMspeedFn ZAux_Direct_GetMspeed_ = nullptr;
    GetParamFn ZAux_Direct_GetParam_ = nullptr;
    SingleCancelFn ZAux_Direct_Single_Cancel_ = nullptr;
    SingleVmoveFn ZAux_Direct_Single_Vmove_ = nullptr;
    SingleDatumFn ZAux_Direct_Single_Datum_ = nullptr;
    SetTableFn ZAux_Direct_SetTable_ = nullptr;
    SetVrfFn ZAux_Direct_SetVrf_ = nullptr;
    GetAxisStatusFn ZAux_Direct_GetAxisStatus_ = nullptr;
    GetFwdInFn ZAux_Direct_GetFwdIn_ = nullptr;
    GetRevInFn ZAux_Direct_GetRevIn_ = nullptr;
    GetDatumInFn ZAux_Direct_GetDatumIn_ = nullptr;
    GetFsLimitFn ZAux_Direct_GetFsLimit_ = nullptr;
    GetRsLimitFn ZAux_Direct_GetRsLimit_ = nullptr;
    SetFwdInFn ZAux_Direct_SetFwdIn_ = nullptr;
    SetRevInFn ZAux_Direct_SetRevIn_ = nullptr;
    SetDatumInFn ZAux_Direct_SetDatumIn_ = nullptr;
    SetFsLimitFn ZAux_Direct_SetFsLimit_ = nullptr;
    SetRsLimitFn ZAux_Direct_SetRsLimit_ = nullptr;
    GetInFn ZAux_Direct_GetIn_ = nullptr;
    SetOpFn ZAux_Direct_SetOp_ = nullptr;
    GetOpFn ZAux_Direct_GetOp_ = nullptr;
    GetTableFn ZAux_Direct_GetTable_ = nullptr;
    GetVrfFn ZAux_Direct_GetVrf_ = nullptr;

    std::mutex apiMu_;
};

bool UseZMotionLink(const std::string& linkKind);
std::string ResolveZMotionIp(const std::string& endpoint);