#pragma once

#include <string>

/** 与 PlatformFoundation.Logging 同目录；懒加载初始化。 */
void NativeAppLogEnsure();
void NativeAppLogInfo(const char* category, const std::string& message);
void NativeAppLogWarn(const char* category, const std::string& message);
void NativeAppLogError(const char* category, const std::string& message);