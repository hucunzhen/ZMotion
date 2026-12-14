#pragma once

#include "../../../PlatformFoundation/native/PlatformMonitorClient/MonitorClientExport.h"

#include <string>
#include <vector>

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
int SetOp(int bit, int value, std::string& err);

/** 用于 Motion.WaitEvent；不依赖 Motion.Connect。 */
int EnsureAttached(std::string& err);
int WaitEvent(const std::string& name, const std::string& mode, int timeoutMs, std::string& err,
    uint64_t* fireUs = nullptr);
int AckEvent(int eventIndex, std::string& err);

/** 读快照 estopActive 或配置的急停事件 level/latch。 */
int PollEstopActive(bool& active, std::string& err);

} // namespace MonitorLink