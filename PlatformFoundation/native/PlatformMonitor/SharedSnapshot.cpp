#include "SharedSnapshot.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

SharedSnapshot& SharedSnapshot::Instance()
{
    static SharedSnapshot inst;
    return inst;
}

bool SharedSnapshot::Create()
{
    Close();
    mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
        static_cast<DWORD>(sizeof(MonitorSnapshotBlock)), kPmonSnapshotMappingName);
    if (!mapping_)
        return false;
    block_ = static_cast<MonitorSnapshotBlock*>(MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0,
        sizeof(MonitorSnapshotBlock)));
    if (!block_) {
        CloseHandle(static_cast<HANDLE>(mapping_));
        mapping_ = nullptr;
        return false;
    }
    ZeroMemory(block_, sizeof(MonitorSnapshotBlock));
    block_->hdr.magic = kPmonMagic;
    block_->hdr.version = kPmonSnapshotVersion;
    return true;
}

bool SharedSnapshot::OpenReadOnly()
{
    Close();
    mapping_ = OpenFileMappingW(FILE_MAP_READ, FALSE, kPmonSnapshotMappingName);
    if (!mapping_)
        return false;
    block_ = static_cast<MonitorSnapshotBlock*>(MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0,
        sizeof(MonitorSnapshotBlock)));
    if (!block_) {
        CloseHandle(static_cast<HANDLE>(mapping_));
        mapping_ = nullptr;
        return false;
    }
    if (block_->hdr.magic != kPmonMagic)
        return false;
    return true;
}

void SharedSnapshot::Close()
{
    if (block_) {
        UnmapViewOfFile(block_);
        block_ = nullptr;
    }
    if (mapping_) {
        CloseHandle(static_cast<HANDLE>(mapping_));
        mapping_ = nullptr;
    }
}