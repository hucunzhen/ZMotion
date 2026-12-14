# 版本与 Git 标签

## 单一版本源

仓库根目录 [`VERSION`](../VERSION) 为**唯一**对外版本号（SemVer：`主.次.修订`）。

| 同步目标 | 说明 |
|----------|------|
| `Directory.Build.props` | 所有 C# 程序集 `Version` / `InformationalVersion` |
| `native/.../Version.h` | `MOTION_GetVersion()` |
| `MotionFlow.Studio` | `ApplicationDisplayVersion` |
| `package.ps1` 输出 | `VERSION.txt` |

修改版本后执行：

```powershell
D:\work\MotionFlow\scripts\sync-version.ps1
```

## 发版流程

```powershell
# 1. 升版本（示例：修订号 +1）
D:\work\MotionFlow\scripts\bump-version.ps1 -Patch

# 2. 更新 CHANGELOG.md，提交
git add VERSION CHANGELOG.md native/MotionOperatorNative/Version.h
git commit -m "chore: release v0.1.1"

# 3. 打标签并推送（见 scripts/git-push.ps1 绕过本机代理）
D:\work\MotionFlow\scripts\tag-release.ps1 -Push
```

## Inno Setup 安装程序

```powershell
scripts/build-installer.ps1
```

输出：`dist/setup/MotionFlow-Setup-<VERSION>.exe`（自包含依赖，版本来自 `VERSION`）。

## 打包 RID（.NET SDK 10+）

`package.ps1` 使用 **`-r win-x64`**。若出现 `NETSDK1083: win10-x64`，勿再使用 `win10-x64`（该 RID 在 SDK 10 中已不可用）。

## Git 约定

- 主分支：`main`
- 发布标签：`v` + `VERSION` 内容（如 `v0.1.0`）
- 构建产物不入库（见 `.gitignore`）