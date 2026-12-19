# MotionFlow 测试

在 ZMotion 根目录双击下列文件。无需 PowerShell，也无需手动输入参数。

| 文件 | 用途 |
| --- | --- |
| TCP-Studio.bat | 启动 Studio，按所选列表运行仿真并在主界面查看 TCP 轨迹和误差 |
| TCP-Test.bat | 运行全套自动化测试，结束后保留结果窗口 |
| Show-Curves.bat | 运行离线测试并打开四种曲线的交互预览，无需仿真器 |

两个 TCP 入口均先显示多选列表，默认勾选椭圆。可全选、清空或单独勾选椭圆、正弦波、八字形和玫瑰线。点击“开始测试”才会检查环境和连接。取消或关闭窗口不会执行。验收未通过时继续下一条，执行异常或用户中断时停止。TCP-Test 的其他离线回归用例不受选择影响。

需要 Windows x64、.NET 9 SDK、Python 3（含 tkinter） 和已编译的 Studio Release x64。前两项需安装 Python 的 psutil 包并先启动空闲的本机 zsimu，请分开运行。缺少依赖或配置不符时窗口会保留错误信息。

启动器通过平台接口校验仓库 PlatformFoundation/config 的 simulator 和 127.0.0.1。monitor 模式需 dist/app/PlatformMonitor.exe，缺少实例时自动启动并保留。已有实例必须使用同一配置。两种 TCP 入口的全部轨迹统一使用 Motion.DispatchPathBuffer 的 PVT 插补（interpMode=pvt，pvtTickMs=1，规划时间单位 1 ms），每条独立下发（append=false），等待完成（waitComplete=true）后再结束采集。每条轨迹从当前仿真位置开始，保持 Z 和 R 不变。正弦波终点沿 X 前移 10 mm，其他三条轨迹闭合。启动器不修改全局配置文件。

测试使用四轴 XYZ + R，在静止位置起步，采集 MPOS 并转换为 TCP。通过条件为至少 50 点，起终点误差各不超过 0.1 mm，最大偏差不超过 0.25 mm，覆盖间隙不超过 0.5 mm，依次经过所有参考点，总长与各自计划折线长度相差不超过 10%。以上为测试阈值。

## 轨迹与过程速度报告

双击 TCP-Test.bat 或 TCP-Studio.bat。两种入口从 bin/Batch、bin 和 bin/x64 的 Release 输出中选择最新编译的 Studio 和配套原生库。每次 TCP 验收完成后自动打开 TestReports/时间戳-进程号/report.html，点击汇总中的轨迹名称查看详情。各轨迹子目录的 samples.csv 保存各样本的 MPOS、TCP、三维偏差、四轴 MSPEED、合成速度和判定，plan.csv 保存计划 TCP 点列。测试流程异常时生成未完成说明。启动前环境检查不通过时请查看命令窗口。

目标速度来自下发节点，默认 5 mm/s。实际 TCP 速度取 XYZ 轴 MSPEED 加上旋转角速度与旋转后工具偏置的叉积，再取向量模。旋转轴 MSPEED 从度/s 转为弧度/s。Studio 与测试报告使用同一换算函数。普通 ReadAxes 节点需开启采集轴速度，仿真测试自动开启。缺少有效 MSPEED 时不回退到位置差分。

报告使用采样序号。Monitor 同一非零序列号只计一次，行程 5%–95% 内至少 90% 的样本须在目标 ±10% 内，全程采样峰值不超过目标的 120%。没有控制器时间戳，不作时间加权或主机采样间隔验收。不同轴的反馈可能不完全同步，短暂峰值也可能落在相邻样本之间。
