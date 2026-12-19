#pragma once

#include "MonitorProtocol.h"

#include <cstddef>

/** 服务进程创建并写入；客户端只读映射。 */
class SharedSnapshot {
public:
    bool Create();
    bool OpenReadOnly();
    void Close();

    MonitorSnapshotBlock* block() { return block_; }
    const MonitorSnapshotBlock* block() const { return block_; }

    static SharedSnapshot& Instance();

private:
    void* mapping_ = nullptr;
    MonitorSnapshotBlock* block_ = nullptr;
};