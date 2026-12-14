# 已弃用：MotionFlow 本地 appsettings

**全局配置统一在 Platform Foundation：**

`ZMotion/PlatformFoundation/config/appsettings.json`

（或安装目录下 `config\appsettings.json`，由 `ZMOTION_CONFIG_ROOT` / `PLATFORM_FOUNDATION_HOME` 定位。）

Studio、Native 引擎、Monitor、配置编辑器共用这一份文件。请勿在 Studio 安装目录再放第二份 `motion.*` 配置。

开发机可用环境变量指向 PF 的 `config` 目录；未设置时 Studio 会向上搜索仓库中的 `PlatformFoundation/config`。