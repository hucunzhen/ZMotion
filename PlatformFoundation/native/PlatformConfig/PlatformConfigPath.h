#pragma once

#include <string>

/** 与 MotionFlow MotionAppConfig / Studio AppsettingsPathResolver 一致的 appsettings.json 定位。 */
namespace PlatformConfigPath {

/** overrideUtf8 非空时优先使用；否则按环境变量与宿主 exe 旁 config 解析。 */
std::string Resolve(const char* overrideUtf8 = nullptr);

} // namespace PlatformConfigPath