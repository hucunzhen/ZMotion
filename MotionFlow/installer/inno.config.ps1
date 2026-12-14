# 本机 Inno Setup 路径（build-installer.ps1 自动加载）
# 其他机器请改此文件或使用环境变量 MOTIONFLOW_ISCC

$MotionFlowInnoDir = "D:\Program Files\Inno Setup 7"
$MotionFlowIscc = Join-Path $MotionFlowInnoDir "ISCC.exe"