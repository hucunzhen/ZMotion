#include "NativeAppLog.h"

#include <mutex>
#include <sstream>

#include "PlatformLog.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace {

std::once_flag g_once;

void EnsureOnce()
{
    std::call_once(g_once, [] { PlatformLog::Init("MotionOperatorNative"); });
}

#ifdef _WIN32
LONG WINAPI NativeCrashVectored(EXCEPTION_POINTERS* info)
{
    if (!info || !info->ExceptionRecord)
        return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_BREAKPOINT || code == DBG_PRINTEXCEPTION_C || code == DBG_PRINTEXCEPTION_WIDE_C)
        return EXCEPTION_CONTINUE_SEARCH;
    PlatformLog::Init("MotionOperatorNative");
    std::ostringstream os;
    os << "vectored SEH code=0x" << std::hex << code;
    PlatformLog::AppError("NativeCrash", os.str().c_str());
    return EXCEPTION_CONTINUE_SEARCH;
}

void EnsureCrashHandler()
{
    static std::once_flag crashOnce;
    std::call_once(crashOnce, [] { AddVectoredExceptionHandler(1, NativeCrashVectored); });
}
#endif

} // namespace

void NativeAppLogEnsure()
{
    EnsureOnce();
#ifdef _WIN32
    EnsureCrashHandler();
#endif
}

void NativeAppLogInfo(const char* category, const std::string& message)
{
    EnsureOnce();
#ifdef _WIN32
    EnsureCrashHandler();
#endif
    PlatformLog::AppInfo(category, message.c_str());
}

void NativeAppLogWarn(const char* category, const std::string& message)
{
    EnsureOnce();
#ifdef _WIN32
    EnsureCrashHandler();
#endif
    PlatformLog::AppWarn(category, message.c_str());
}

void NativeAppLogError(const char* category, const std::string& message)
{
    EnsureOnce();
#ifdef _WIN32
    EnsureCrashHandler();
#endif
    PlatformLog::AppError(category, message.c_str());
}