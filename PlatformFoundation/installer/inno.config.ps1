# 本机 Inno Setup 路径（build-installer.ps1 / bundle-zmotion-dlls.ps1 自动加载）
# 可设置环境变量 PLATFORM_ISCC 覆盖

$PlatformInnoDir = "D:\Program Files\Inno Setup 7"
$PlatformIscc = Join-Path $PlatformInnoDir "ISCC.exe"
if ($env:PLATFORM_ISCC -and (Test-Path $env:PLATFORM_ISCC)) {
    $PlatformIscc = $env:PLATFORM_ISCC
}

# 正运动 PC SDK x64（打包时复制 zauxdll.dll / zmotion.dll 到安装目录）
$PlatformZMotionSdkZip = "D:\work\ZMotion开发资料\SDK\Windows_C++_64位.zip"
# 若已解压 64DLL，可填此项优先于 zip（勿把 .zip 当文件夹路径）
$PlatformZMotionSdk64DllDir = ""