#pragma once

#include "../../../PlatformFoundation/native/PlatformMonitorClient/MonitorClientExport.h"

#include <string>
#include <vector>

struct TcpOffsetKinematics4;

/** MotionFlow 经 PlatformMonitorClient 访问控制器（不直接 OpenEth）。 */
namespace MonitorLink {

int Attach(std::string& err);
/** timeoutMs&lt;0 读 config monitor.attachTimeoutMs，否则默认 60000。 */
int AttachWithWait(int timeoutMs, std::string& err);
void Detach();
bool IsAttached();

int ReadSnapshot(PmonSnapshotView& out, std::string& err);
int Ping(std::string& err);
int Stop(bool emergency, std::string& err);
int MoveAbs(int axisCount, const float* positions, float speed, std::string& err);
/** speed/accel/decel/units 为负表示 Monitor 侧不修改该项。 */
int SetAxisParams(int axis, float speed, float accel, float decel, float units, std::string& err);
int AcquireExclusive(const std::string& label, std::string& err);
/** monitor 下发前：Attach 后补齐/刷新独占租约（避免 rc=30 token 不符）。 */
int EnsureExclusiveForMotion(std::string& err);
int ReleaseExclusive(std::string& err);
int ForceReleaseExclusive(std::string& err);
int DispatchPath(int axisCount, double speed, const std::vector<std::vector<double>>& points,
    const std::string& interpMode, int speedAxisCount, const TcpOffsetKinematics4* tcpKin,
    int rotaryUnwrapAxis, int logCommands, bool rotSeparateSp, float pvtTickMs, std::string& err);
int DispatchPathBuffer(int bufferId, int axisCount, double speed, const std::vector<std::vector<double>>& points,
    bool append, const std::string& interpMode, bool waitComplete, int speedAxisCount,
    const TcpOffsetKinematics4* tcpKin, int rotaryUnwrapAxis, int logCommands, bool rotSeparateSp,
    float pvtTickMs, std::string& err);
int SetOp(int bit, int value, std::string& err);

/** 用于 Motion.WaitEvent；不依赖 Motion.Connect。 */
int EnsureAttached(std::string& err);
int WaitEvent(const std::string& name, const std::string& mode, int timeoutMs, std::string& err,
    uint64_t* fireUs = nullptr);
int AckEvent(int eventIndex, std::string& err);

/** 读快照 estopActive 或配置的急停事件 level/latch。 */
int PollEstopActive(bool& active, std::string& err);

} // namespace MonitorLink