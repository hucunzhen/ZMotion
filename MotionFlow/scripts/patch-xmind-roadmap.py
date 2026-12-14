"""Patch 上位机软件设计.xmind: 实施路线 + 现场避坑 branches."""
import json
import uuid
import zipfile
from pathlib import Path

XMIND = Path(__file__).resolve().parents[1] / "上位机软件设计.xmind"

STEPS = [
    "① 先跑厂商 Demo：电机动起来、回零成功（证明硬件与接线）",
    "② 定义 HAL 接口（抽象层代码骨架）",
    "③ 适配器 + P/Invoke：Connect / Jog / GetAxisState（最小闭环）",
    "④ 监控线程 + AxisState 回传（UI 实时位置）",
    "⑤ 状态机 + 指令队列（Jog / 回零 / 停止跑顺）",
    "⑥ 自动流程（点位序列、插补）",
    "⑦ 急停、软限位、跟随误差、日志与异常恢复",
]

PITFALLS = [
    "限位/原点极性：常开常闭接反会回零撞机；第一次上电先手动慢速验证信号",
    "异常后不复位：报警锁存时再发指令通常无效，必须先清报警再使能",
    "勿把轮询当实时：Windows 定时器抖动大，50ms 轮询只够显示，不够闭环",
    "多轴插补坐标系：起终点须同一坐标系，勿混绝对/相对",
    "急停须硬件回路：软件急停只能兜底，不能作为唯一安全手段",
]

ROADMAP_TITLE = "实施路线（推荐顺序）"
PITFALLS_TITLE = "现场避坑（务必遵守）"


def topic_id():
    return str(uuid.uuid4())


def make_topic(title: str, children=None):
    t = {"id": topic_id(), "class": "topic", "title": title}
    if children:
        t["children"] = {"attached": children}
    return t


def upsert_branch(attached, title: str, leaf_titles: list[str], title_prefix: str) -> None:
    children = [make_topic(s) for s in leaf_titles]
    for branch in attached:
        bt = branch.get("title") or ""
        if bt == title or bt.startswith(title_prefix):
            branch["title"] = title
            branch["children"] = {"attached": children}
            print(f"Updated branch: {title}")
            return
    attached.append(make_topic(title, children))
    print(f"Added branch: {title}")


def main():
    if not XMIND.is_file():
        raise SystemExit(f"not found: {XMIND}")

    with zipfile.ZipFile(XMIND, "r") as zin:
        names = zin.namelist()
        blobs = {n: zin.read(n) for n in names}

    data = json.loads(blobs["content.json"].decode("utf-8"))
    sheet = data[0]
    root = sheet["rootTopic"]
    attached = root.setdefault("children", {}).setdefault("attached", [])

    upsert_branch(attached, ROADMAP_TITLE, STEPS, "实施路线")
    upsert_branch(attached, PITFALLS_TITLE, PITFALLS, "现场避坑")

    sheet["revisionId"] = topic_id()
    blobs["content.json"] = json.dumps(data, ensure_ascii=False, separators=(",", ":")).encode(
        "utf-8"
    )

    tmp = XMIND.with_suffix(".xmind.tmp")
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as zout:
        for n in names:
            zout.writestr(n, blobs[n])
    tmp.replace(XMIND)
    print(f"Updated {XMIND}")


if __name__ == "__main__":
    main()