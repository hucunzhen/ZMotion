"""Windows launch helper. No PowerShell or shell interpolation."""
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CFG = ROOT / "PlatformFoundation/config/appsettings.json"
OUTPUT = ROOT / "MotionFlow/src/MotionFlow.Studio/bin"
CANDIDATES = [OUTPUT / sub / "Release/net9.0-windows10.0.19041.0/win-x64"
              for sub in ("Batch", "", "x64")]
BIN = max(CANDIDATES, key=lambda d: (d / "MotionFlow.Studio.dll").stat().st_mtime
          if (d / "MotionFlow.Studio.dll").exists() else 0)


def prepare_simulator():
    import psutil

    def processes(name):
        return [p for p in psutil.process_iter(["name"]) if (p.info["name"] or "").lower() == name]

    if not processes("zsimu.exe"):
        raise RuntimeError("请先启动本机 zsimu 仿真器。")
    os.environ["ZMOTION_CONFIG_ROOT"] = str(CFG.parent)
    api = ctypes.CDLL(str(BIN / "PlatformConfig.dll"))
    if api.PCFG_SetConfigPath(str(CFG).encode()) or api.PCFG_Load():
        raise RuntimeError(f"无法加载配置 {CFG}")

    def setting(key):
        buf = ctypes.create_string_buffer(512)
        if api.PCFG_GetString(("motion." + key).encode(), buf, len(buf)):
            raise RuntimeError(f"缺少配置 motion.{key}")
        return buf.value.decode()

    if setting("link") != "simulator" or setting("endpoint") != "127.0.0.1":
        raise RuntimeError("仅允许本机 zsimu，已取消测试。")
    if setting("backend") == "monitor":
        monitors = processes("platformmonitor.exe")
        if not monitors:
            exe = ROOT / "dist/app/PlatformMonitor.exe"
            subprocess.Popen([exe, "--config", CFG], cwd=exe.parent,
                             creationflags=subprocess.CREATE_NO_WINDOW)
            time.sleep(2)
            monitors = processes("platformmonitor.exe")
        args = monitors[0].cmdline() if len(monitors) == 1 else []
        paths = [Path(v).resolve() for k, v in zip(args, args[1:]) if k in ("--config", "-c")]
        if paths != [CFG]:
            raise RuntimeError(f"无法确认 Monitor 使用同一份仿真配置 {CFG}")


def run(mode):
    if mode in ("studio", "test"):
        from selector import choose
        selected = choose(mode)
        if not selected:
            return 20
        os.environ["MOTION_TCP_CURVES"] = ",".join(selected)
    if not (BIN / "MotionOperatorNative.dll").exists():
        raise RuntimeError(f"请先编译 Studio Release x64，缺少原生库 {BIN}")
    for key in ("MOTION_TEST_ZSIMU", "MOTION_TEST_TCP_PATH"):
        os.environ.pop(key, None)
    if mode in ("studio", "test"):
        os.environ["MOTION_TCP_REPORT_ROOT"] = str(ROOT / "TestReports")
        os.environ["MOTION_TCP_OPEN_REPORT"] = "1"
        prepare_simulator()
    if mode == "studio":
        subprocess.Popen([BIN / "MotionFlow.Studio.exe", "--tcp-integration"], cwd=BIN)
        return 0
    if mode == "test":
        os.environ.update(MOTION_TEST_ZSIMU="1", MOTION_TEST_TCP_PATH="1")
    rc = subprocess.call(["dotnet", "test", str(HERE / "MotionFlow.Tests.csproj"),
                          f"-p:NativeDir={BIN}", "-p:NuGetAudit=false",
                          "--logger", "console;verbosity=detailed"], cwd=ROOT)
    if not rc and mode == "curves":
        os.startfile(HERE / "bin/Debug/net9.0/preview.html")
    return rc


if __name__ == "__main__":
    try:
        if sys.argv[1:] not in (["studio"], ["test"], ["curves"]):
            raise ValueError("请选择 studio、test 或 curves")
        sys.exit(run(sys.argv[1]))
    except ImportError as exc:
        sys.exit(f"缺少 Python 组件：{exc.name}")
    except Exception as exc:
        sys.exit(f"启动失败：{exc}")
