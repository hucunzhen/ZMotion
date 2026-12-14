#pragma once

#include <string>

/** 与 PlatformFoundation.Logging 同目录规范（%LocalAppData%\\PlatformFoundation\\logs）。 */
namespace PlatformLog {

void Init(const char* applicationName);
void Shutdown();

void AppInfo(const char* category, const char* message);
void AppWarn(const char* category, const char* message);
void AppError(const char* category, const char* message);

void Audit(const char* category, const char* action, const char* target, const char* result);

} // namespace PlatformLog