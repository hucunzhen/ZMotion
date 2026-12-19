#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef PLATFORMCONFIG_EXPORTS
#define PCFG_API __declspec(dllexport)
#else
#define PCFG_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

PCFG_API const char* PCFG_GetVersion(void);

/** UTF-8 路径；空则用 PlatformConfigPath 解析（ZMOTION_CONFIG_ROOT / 安装目录 config 等）。 */
PCFG_API int32_t PCFG_SetConfigPath(const char* pathUtf8);
/** 非空 override 优先；否则与 Studio/Monitor 统一解析。写入 ConfigStore 路径（不 Load）。 */
PCFG_API int32_t PCFG_ApplyConfigPath(const char* overridePathUtf8);
/** 当前 appsettings.json 完整路径（UTF-8）；失败返回空串。 */
PCFG_API int32_t PCFG_GetConfigPath(char* outBuf, int32_t outCap);
PCFG_API int32_t PCFG_Load(void);
PCFG_API int32_t PCFG_Save(void);

/** 返回内部缓冲区指针；下次调用可失效。 */
PCFG_API const char* PCFG_GetJson(void);
PCFG_API int32_t PCFG_SetJson(const char* jsonUtf8);

PCFG_API int32_t PCFG_GetString(const char* dottedPathUtf8, char* outBuf, int32_t outCap);
PCFG_API int32_t PCFG_SetString(const char* dottedPathUtf8, const char* valueUtf8);

PCFG_API const char* PCFG_GetLastError(void);

#ifdef __cplusplus
}
#endif