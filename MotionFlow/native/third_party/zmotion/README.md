# ZMotion PC 库（x64）

`zauxdll.dll` 与 `zmotion.dll` 来自正运动官方 SDK：

`D:\work\ZMotion开发资料\SDK\Windows_C++_64位.zip` → 解压项 `Windows C++（64位）\64DLL\`

（资源管理器里若显示为 zip 内路径，需先解压；或用脚本直接从 zip 同步。）

更新本目录 DLL：

```powershell
D:\work\MotionFlow\native\sync-zmotion-sdk.ps1
```

该 x64 库导出 `ZAux_Direct_GetMpos`、`ZAux_Direct_MSpherical` 等，供 `positionSource=mpos` 与立体圆弧插补。

运行 RTSys/zsimu 前请启动 **D:\Zmotion\RTSys**（或设置 `MOTION_RTSYS_HOME`），连接端点 **127.0.0.1**。

环境变量：

- `MOTION_RTSYS_HOME`：RTSys 目录（默认 `D:\Zmotion\RTSys`）
- `MOTION_ZMOTION_BIN`：优先从此目录加载 `zauxdll.dll`（在 exe 目录之后仍会参与搜索）

Studio / `build-native.ps1` 会把本目录 DLL 复制到与 `MotionOperatorNative.dll` 相同的输出目录。