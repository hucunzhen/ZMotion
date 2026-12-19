#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

/** 写独占、读共享。持有写锁的线程可以降成读锁，期间其它写进不来，读可以并行。 */
class BoardRwLock {
public:
    BoardRwLock() = default;
    BoardRwLock(const BoardRwLock&) = delete;
    BoardRwLock& operator=(const BoardRwLock&) = delete;

    void lock()
    {
        std::unique_lock<std::mutex> gate(gate_);
        cv_.wait(gate, [&] { return !writerPending_ && writers_ == 0 && readers_ == 0; });
        writers_ = 1;
    }

    void unlock()
    {
        std::lock_guard<std::mutex> gate(gate_);
        writers_ = 0;
        cv_.notify_all();
    }

    bool try_lock()
    {
        std::lock_guard<std::mutex> gate(gate_);
        if (writerPending_ || writers_ != 0 || readers_ != 0)
            return false;
        writers_ = 1;
        return true;
    }

    void lock_shared()
    {
        std::unique_lock<std::mutex> gate(gate_);
        cv_.wait(gate, [&] { return !writerPending_ && writers_ == 0; });
        ++readers_;
    }

    void unlock_shared()
    {
        std::lock_guard<std::mutex> gate(gate_);
        if (--readers_ == 0)
            cv_.notify_all();
    }

    bool try_lock_shared()
    {
        std::lock_guard<std::mutex> gate(gate_);
        if (writerPending_ || writers_ != 0)
            return false;
        ++readers_;
        return true;
    }

    /** 当前线程必须已持有写锁。降级后本线程算一个读者，其它写者继续等待。 */
    void downgrade()
    {
        std::lock_guard<std::mutex> gate(gate_);
        writers_ = 0;
        ++readers_;
        cv_.notify_all();
    }

    /** 当前线程必须是 downgrade 留下的那个读者。等其它读者离开后恢复写锁。 */
    void upgrade()
    {
        std::unique_lock<std::mutex> gate(gate_);
        --readers_;
        writerPending_ = true;
        cv_.wait(gate, [&] { return writers_ == 0 && readers_ == 0; });
        writers_ = 1;
        writerPending_ = false;
        cv_.notify_all();
    }

private:
    std::mutex gate_;
    std::condition_variable cv_;
    int readers_ = 0;
    int writers_ = 0;
    bool writerPending_ = false;
};

/** 把 unique_lock 持有的写锁降成读锁；restore 再升回写锁。析构时若尚未升回，则释放读锁。 */
class BoardSharedSection {
public:
    explicit BoardSharedSection(std::unique_lock<BoardRwLock>& exclusive)
    {
        exclusive.mutex()->downgrade();
        mu_ = exclusive.release();
    }

    BoardSharedSection(const BoardSharedSection&) = delete;
    BoardSharedSection& operator=(const BoardSharedSection&) = delete;

    void restore(std::unique_lock<BoardRwLock>& exclusive)
    {
        if (!mu_)
            return;
        mu_->upgrade();
        exclusive = std::unique_lock<BoardRwLock>(*mu_, std::adopt_lock);
        mu_ = nullptr;
    }

    ~BoardSharedSection()
    {
        if (mu_)
            mu_->unlock_shared();
    }

private:
    BoardRwLock* mu_ = nullptr;
};

struct TcpOffsetKinematics4;
struct PointSeriesData;

/** 运动板卡抽象：内存仿真，或经 zauxdll 连接 RTSys / 网口控制器。 */
class MotionBoard {
public:
    bool IsConnected() const { return connected_; }

    const std::string& Endpoint() const { return endpoint_; }
    const std::string& LinkKind() const { return linkKind_; }

    int Connect(const std::string& linkKind, const std::string& endpoint, int timeoutMs,
        double zmotionUnits = 1000.0);
    int Disconnect();

    int DispatchPath(int axisCount, double speed, const std::vector<std::vector<double>>& points,
        const std::string& interpMode = "line", int speedAxisCount = 0,
        const TcpOffsetKinematics4* tcpPathLengthKin = nullptr, int rotaryUnwrapAxis = -1, int logCommands = 1,
        bool rotSeparateSp = false, double pvtTickMs = 1.0);
    int DispatchPathBuffer(int bufferId, int axisCount, double speed,
        const std::vector<std::vector<double>>& points, bool append, const std::string& interpMode = "line",
        bool waitComplete = true, int speedAxisCount = 0,
        const TcpOffsetKinematics4* tcpPathLengthKin = nullptr, int rotaryUnwrapAxis = -1, int logCommands = 1,
        bool rotSeparateSp = false, double pvtTickMs = 1.0);

    /** positionSource: mpos（反馈，默认）| dpos（指令）。 */
    int ReadAxes(int axisCount, bool includeVelocity, std::string& axisDataJson,
        const std::string& positionSource = "mpos", double* velocities = nullptr);
    /**
     * 流式 ReadAxes 后台线程专用：缩短 MotionBoard 持锁；ZMotion 读位置在锁外，且可按需跳过 MSPEED。
     * outPositions 至少 axisCount 个 double；可 nullptr 表示不写。
     */
    int ReadAxesMonitorPoll(int axisCount, bool includeVelocity, const std::string& positionSource,
        std::string& axisDataJson, double* outPositions, double* velocities = nullptr, unsigned* sequence = nullptr);
    /** 复制最近一次 ReadAxes 采样位置（与 positionSource 一致）。 */
    void CopyAxisPositions(int axisCount, double* outPositions) const;

    int MoveAbs(int axis, double position, double speed);
    int MoveRel(int axis, double delta, double speed);
    int Jog(int axis, int direction, double speed, int maxMs);
    int Stop(int axis, bool emergency);
    int Home(int axis, int mode, double speed);
    int WaitDone(int axis, int timeoutMs);
    int SetSpeed(int axis, double speed, double accel);
    /** speed/accel/decel/units 为负表示不写该项（ZAux/Monitor 省略字段）。 */
    int SetAxisParams(int axis, float speed, float accel, float decel, float units);
    int EnableAxis(int axis, bool enable);

    int ReadDigitalIn(int bit, int count, std::string& bitsJson);
    /** 读单路 DI；Monitor / ZMotion / local 与 ReadDigitalIn 一致。 */
    int ReadDigitalInBit(int bit, int& value);
    int WriteDigitalOut(int bit, int value);
    int WaitDigitalIn(int bit, int expected, int timeoutMs);
    /** matchMode: all=全部满足, any=任一满足。conditions: (bit, expected 0/1)。 */
    int WaitDigitalInConditions(const std::vector<std::pair<int, int>>& conditions, const std::string& matchMode,
        int timeoutMs);
    int PulseOut(int bit, int pulseMs);

    int ReadAlarm(int axis, std::string& alarmJson);
    int ClearAlarm(int axis);
    int ReadLimits(int axis, std::string& limitsJson);
    /** 空 optional 表示不修改该字段；IN 口传 -1 表示取消映射。 */
    int SetLimits(int axis, const std::optional<int>& fwdIn, const std::optional<int>& revIn,
        const std::optional<int>& datumIn, const std::optional<double>& fsLimit, const std::optional<double>& rsLimit);

    int CompareOut(int axis, double position, int outBit);
    int CamTable(int masterAxis, int slaveAxis, const std::string& tableJson);
    int Handwheel(int axis, double ratio);

    bool IsAxisIdle(int axis) const;
    bool AllAxesIdle(int axisCount) const;
    /** 在等待期间不长期占锁，便于并行 ReadAxes 采样。 */
    /** onlyAxis>=0 时仅判断该轴 idle（ZMotion 多轴插补建议用主轴 0）。 */
    int WaitAllAxesIdle(int axisCount, int timeoutMs, int onlyAxis = -1, const char* diagTag = nullptr);
    bool AxesNearTargets(int axisCount, const float* targets, float tol) const;
    bool MotionQuiescent(int axisCount) const;

    /** 连接 ZMotion 后：对比 MSphericalSp helical4 与四轴 MoveAbsSp；返回 UTF-8 JSON 报告。 */
    std::string RunHelicalVerificationExperiment();

    std::string LastMessage() const { return lastMessage_; }
    void SetLastMessage(const std::string& msg) { lastMessage_ = msg; }
    const std::string& LastAxisDataJson() const { return lastAxisDataJson_; }
    const std::string& LastDataJson() const { return lastDataJson_; }
    void SetLastDataJson(const std::string& json) { lastDataJson_ = json; }
    std::shared_ptr<const PointSeriesData> LastPointSeries() const { return lastPointSeries_; }
    void SetLastPointSeries(std::shared_ptr<const PointSeriesData> series) { lastPointSeries_ = std::move(series); }

private:
    void EnsureAxisState(int axisCount);
    int RequireConnected();
    bool UsingZMotion() const { return useZMotion_ && zmcHandle_ != nullptr; }
    bool UsingMonitor() const { return useMonitor_ && connected_; }
    /** setSpeedUpToAxis≥0 时仅对 [0,setSpeedUpToAxis) 写 SetSpeed，其余轴保留当前 SetSpeed（rotSeparateSp 用）。 */
    int InitZMotionAxes(int axisCount, double speed, int setSpeedUpToAxis = -1);
    int SyncAxisStateFromZmc(int axisCount);
    bool IsAxisIdleUnlocked(int axis) const;

    mutable BoardRwLock mu_;
    bool connected_ = false;
    bool useZMotion_ = false;
    bool useMonitor_ = false;
    unsigned long long dispatchLease_ = 0;
    void* zmcHandle_ = nullptr;
    std::string linkKind_;
    std::string endpoint_;
    std::string lastMessage_;
    std::string lastAxisDataJson_;
    std::string lastDataJson_;
    std::shared_ptr<const PointSeriesData> lastPointSeries_;
    int axisCount_ = 4;
    /** ZAux_Direct_SetUnits：脉冲当量，越大 MPOS 小数分辨率越高（1 时多为整数）。 */
    float zmotionUnits_ = 1000.f;
    std::vector<double> axisPos_;
    std::vector<double> lastAxesSamplePos_;
    std::vector<double> axisVel_;
    std::vector<bool> axisEnabled_;
    std::vector<bool> axisMoving_;
    std::vector<int> axisAlarm_;
    std::vector<int> digitalIn_;
    std::vector<int> digitalOut_;
    std::vector<int> simFwdIn_;
    std::vector<int> simRevIn_;
    std::vector<int> simDatumIn_;
    std::vector<double> simFsLimit_;
    std::vector<double> simRsLimit_;

    struct PathBufferSlot {
        bool chainOpen = false;
        int axisCount = 0;
        std::vector<double> plannedPos;
    };
    std::unordered_map<int, PathBufferSlot> pathBufferSlots_;
};