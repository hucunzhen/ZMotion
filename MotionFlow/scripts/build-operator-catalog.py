#!/usr/bin/env python3
"""Single-source operator catalog builder.

Reads/writes native/MotionOperatorNative/MotionOperatorCatalog.json, enriches with
ports / choices / param descriptions, regenerates MotionOperatorCatalog.inc, and
copies the JSON into MotionFlow.Core as an embedded fallback resource.
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
JSON_PATH = ROOT / "native" / "MotionOperatorNative" / "MotionOperatorCatalog.json"
INC_PATH = ROOT / "native" / "MotionOperatorNative" / "MotionOperatorCatalog.inc"
CORE_EMBED_PATH = ROOT / "src" / "MotionFlow.Core" / "OperatorCatalog.embedded.json"

CATEGORIES = {
    "Motion": "运动控制",
    "IO": "数字 IO",
    "Safety": "安全监控",
    "Flow": "流程控制",
    "Traj": "轨迹生成",
    "Data": "数据处理",
}

EXEC = [
    {"name": "execIn", "displayName": "执行入", "direction": "in", "kind": "exec"},
    {"name": "execOut", "displayName": "执行出", "direction": "out", "kind": "exec"},
]


def P(name: str, display: str, direction: str, kind: str) -> dict:
    return {"name": name, "displayName": display, "direction": direction, "kind": kind}


def TrajOut() -> list:
    return EXEC + [P("pointsJson", "点列", "out", "data")]


def TrajInOut() -> list:
    return EXEC + [
        P("pointsIn", "点列入", "in", "data"),
        P("pointsJson", "点列出", "out", "data"),
    ]


def TrajMetrics() -> list:
    return EXEC + [
        P("pointsIn", "点列入", "in", "data"),
        P("metricsJson", "度量", "out", "data"),
    ]


def DispatchPorts() -> list:
    return EXEC + [
        P("pointsJson", "点列", "in", "data"),
        P("result", "结果", "out", "data"),
    ]


PORTS: dict[str, list] = {
    "Motion.Connect": EXEC + [P("session", "会话", "out", "data")],
    "Motion.DispatchPathSync": DispatchPorts(),
    "Motion.DispatchPath": DispatchPorts(),
    "Motion.DispatchPathBuffer": DispatchPorts(),
    "Motion.ReadAxes": EXEC
    + [
        P("stopInBit", "停止IN", "in", "data"),
        P("axisDataJson", "轴数据", "out", "data"),
    ],
    "Motion.ReadDigitalIn": EXEC + [P("bitsJson", "DI", "out", "data")],
    "Motion.ReadLimits": EXEC + [P("limitsJson", "限位", "out", "data")],
    "Motion.SetLimits": EXEC + [P("limitsJson", "限位", "out", "data")],
    "Data.LoadPoints": EXEC + [P("pointsJson", "点列", "out", "data")],
    "Data.TransformPoints": EXEC + [P("pointsJson", "点列", "out", "data")],
    "Flow.SetVariable": EXEC + [P("value", "值", "out", "data")],
    "Flow.Branch": [
        P("execIn", "执行入", "in", "exec"),
        P("execOutTrue", "真", "out", "exec"),
        P("execOutFalse", "假", "out", "exec"),
        P("branch", "分支", "out", "data"),
    ],
    "Traj.Line": TrajOut(),
    "Traj.PolylineDensify": TrajInOut(),
    "Traj.Rectangle": TrajOut(),
    "Traj.Circle": TrajOut(),
    "Traj.Arc3Point": TrajOut(),
    "Traj.Spline": TrajInOut(),
    "Traj.BlendCorner": TrajInOut(),
    "Traj.Resample": TrajInOut(),
    "Traj.Rotate": TrajInOut(),
    "Traj.Scale": TrajInOut(),
    "Traj.Reverse": TrajInOut(),
    "Traj.Concatenate": TrajOut(),
    "Traj.Spiral": TrajOut(),
    "Traj.Helix": TrajOut(),
    "Traj.OutwardNormalAxis": TrajInOut(),
    "Traj.TcpSpeed4Axis": TrajInOut(),
    "Traj.Zigzag": TrajOut(),
    "Traj.PathMetrics": TrajMetrics(),
    "Traj.FromCsv": TrajOut(),
}

C = lambda v, label=None: {"value": v, "label": label or v}

CHOICES_BY_NAME: dict[str, list] = {
    "link": [
        C("monitor", "monitor（经 Monitor）"),
        C("simulator", "simulator（仿真器网口）"),
        C("rtsys", "rtsys（RTSys 网口）"),
        C("ethernet", "ethernet（网口）"),
        C("local", "local（内存仿真）"),
    ],
    "interpMode": [
        C("line", "line（直线）"),
        C("spaceArc", "spaceArc（立体圆弧）"),
        C("pvt", "pvt（PVT）"),
    ],
    "logCommands": [
        C("off", "off（关）"),
        C("summary", "summary（摘要）"),
        C("all", "all（逐段）"),
    ],
    "positionSource": [
        C("mpos", "mpos（反馈位置）"),
        C("dpos", "dpos（指令位置）"),
    ],
    "trailSpace": [C("joint", "joint（关节）"), C("tcp", "tcp（刀尖）")],
    "inputMode": [C("joint", "joint（枢轴）"), C("tcp", "tcp（刀尖）")],
    "speedSpace": [C("tcp", "tcp（刀尖速度）"), C("joint", "joint（合成速度）")],
    "plane": [C("XY"), C("YZ"), C("ZX"), C("XZ")],
    "rotAbout": [C("X"), C("Y"), C("Z")],
    "match": [C("all", "all（全部满足）"), C("any", "any（任一满足）")],
    "op": [
        C("eq", "eq（等于）"),
        C("ne", "ne（不等于）"),
        C("gt", "gt（大于）"),
        C("lt", "lt（小于）"),
        C("ge", "ge（大于等于）"),
        C("le", "le（小于等于）"),
    ],
    "direction": [C("1", "1（正向）"), C("-1", "-1（反向）")],
    "expected": [C("0", "0（低）"), C("1", "1（高）")],
    "stopInExpected": [C("0", "0（低）"), C("1", "1（高）")],
    "level": [C("debug"), C("info"), C("warn"), C("error")],
    "delimiter": [
        C(",", "逗号 ,"),
        C(";", "分号 ;"),
        C("\t", "Tab"),
        C("|", "竖线 |"),
    ],
    "waitComplete": [
        C("", "自动（随追加开关）"),
        C("true", "true（等到完成）"),
        C("false", "false（下发后返回）"),
    ],
}

CHOICES_BY_OP: dict[tuple[str, str], list] = {
    ("Motion.Simulator.Start", "mode"): [C("zsimu"), C("rtsys")],
    ("Traj.Line", "mode"): [
        C("spacing", "spacing（按步长）"),
        C("count", "count（按点数）"),
    ],
    ("Motion.WaitEvent", "mode"): [
        C("pulse", "pulse（脉冲）"),
        C("latch", "latch（锁存）"),
    ],
    ("Motion.WriteDigitalOut", "value"): [C("0", "0（低）"), C("1", "1（高）")],
}

INTERP = (
    "line：各轴直线段插补。\nspaceArc：正运动 MSpherical 立体圆弧（Helix 等连续点列可三段一组）。\n"
    "pvt：MultiMovePvtAbs 主机规划 PVT 批量下载；全轴同窗，rotSeparateSp 无效。"
)
USE_TCP = (
    "true：算子 speed=刀尖 TCP 线速度(mm/s)；每段 T=L_tcp/speed、L_eff=TcpSynthesisLengthMm、FORCE_SPEED=L_eff/T（与 ReadAxes 刀尖几何一致，便于往返校验）。\n"
    "false：speed 为合成 FORCE_SPEED(mm/s)。\n未写时：若 toolOffsetJson 非零则按 TCP 换算；也可用 speedSpace=tcp|joint。"
)
SPEED_SPACE = "tcp：speed 为刀尖线速度(mm/s)。\njoint：speed 为合成 FORCE_SPEED(mm/s)。"
ROT_ABOUT = (
    "旋转轴几何：R 绕哪根机床轴转（四轴 Z 滑台+法兰 R 填 Z）。toolOffsetJson 为 R=0 时刀尖在随 R 转的局部系下相对回转中心的 mm 偏置；"
    "MPOS 0–2 为回转中心非刀尖。"
)
UNWRAP = (
    "true：下发前按当前 MPOS 平移整条轨迹的旋转角，进站走最短圈，段间相对转角不变（Helix 多圈仍保留）。\n"
    "false：轨迹角度原样 MoveAbs，可能套圈。"
)
ROT_SEP = (
    "true：interpMode=line 时前 speedAxisCount 轴用段 FORCE_SPEED，其余轴单独 MoveAbs(Sp) 按轴 SetSpeed 跟动（不占 XYZ 合成限速）。\n"
    "false：全轴共一条 MoveAbs(Sp)（默认，zsimu 小缓冲更省槽位）。\n需 speedAxisCount 小于轴数且大于 0。\n"
    "interpMode=pvt 时本参数无效（四轴同窗 PVT）。"
)
LOG_CMD = (
    "将下发过程写入程序日志（%LocalAppData%\\PlatformFoundation\\logs\\…\\app）。\n"
    "line/spaceArc：每段 MoveAbs(Sp)/MSpherical。\n"
    "pvt：规划摘要、ZAux_Trigger、MultiMovePvtAbs 分批与各 PVT 段 ticks/pos/axisSpd。\n"
    "off=关；summary=默认（≤32段全打，更长首末+抽样）；all=更密（≤128段逐段）。"
)
PVT_TICK = (
    "interpMode=pvt 时控制器 1 tick 的时长（ms），默认 1，应与 SERVO_PERIOD 一致（常见 1000µs→1ms）。\n"
    "T_plan=L/V 量化为 ticks 后，段末速度按 T_act=ticks×本参数重算。speed/useTcpPathLength/speedAxisCount 与 line 段计速一致。"
)
MOTION_SPEED = (
    "单位 mm/s（线性平移轴）。旋转轴为度/s。数值直接写入 ZAux SetSpeed/段速，与 MPOS 同为 Connect units 下的用户单位。"
)
MOTION_POS = "线性轴为 mm；旋转轴为度。"

DESC_BY_OP: dict[tuple[str, str], str] = {
    ("Motion.Simulator.Start", "mode"): "zsimu：启动 RTSys 目录下的 zsimu.exe。\nrtsys：启动 RTSys.exe 主程序。",
    ("Motion.Connect", "link"): (
        "monitor：经 PlatformMonitor 管道（先运行 PlatformMonitor.exe；本流程不 OpenEth）。\n"
        "simulator / rtsys / ethernet：本进程 zauxdll 网口连 RTSys 或 zsimu（需先启动仿真）。\n"
        "local：纯内存仿真，不连网口。"
    ),
    ("Motion.DispatchPathSync", "interpMode"): INTERP,
    ("Motion.DispatchPathSync", "useTcpPathLength"): USE_TCP,
    ("Motion.DispatchPathSync", "speedSpace"): SPEED_SPACE,
    ("Motion.DispatchPathSync", "speed"): (
        "单位 mm/s，对应连续段 FORCE_SPEED 目标；轴上加减速为固定设定（SetSpeed 或连接时 SetAccel），全程不变。\n"
        "密点轨迹的全程平均刀尖速度可远低于本参数。\nTCP 模式：刀尖线速度；关节模式：合成 FORCE_SPEED。"
    ),
    ("Motion.DispatchPathSync", "rotAbout"): ROT_ABOUT,
    ("Motion.DispatchPathSync", "unwrapRotAxis"): UNWRAP,
    ("Motion.DispatchPathSync", "speedAxisCount"): (
        "路径长、段超时与每段 FORCE_SPEED 的 Lplan 只计前 N 轴；0 表示全部插补轴。四轴刀尖限速常用 3（仅 XYZ）。"
    ),
    ("Motion.DispatchPathSync", "rotSeparateSp"): ROT_SEP,
    ("Motion.DispatchPathSync", "logCommands"): LOG_CMD,
    ("Motion.DispatchPathSync", "pvtTickMs"): PVT_TICK,
    ("Motion.DispatchPath", "interpMode"): INTERP,
    ("Motion.DispatchPath", "useTcpPathLength"): USE_TCP,
    ("Motion.DispatchPath", "speedSpace"): SPEED_SPACE,
    ("Motion.DispatchPath", "speed"): "（旧类型名，同轨迹下发·同步）单位 mm/s；TCP 为刀尖线速度，关节为合成 FORCE_SPEED。",
    ("Motion.DispatchPath", "rotAbout"): ROT_ABOUT,
    ("Motion.DispatchPath", "unwrapRotAxis"): UNWRAP,
    ("Motion.DispatchPath", "speedAxisCount"): "含义同轨迹下发·同步。",
    ("Motion.DispatchPath", "rotSeparateSp"): ROT_SEP,
    ("Motion.DispatchPath", "logCommands"): LOG_CMD,
    ("Motion.DispatchPath", "pvtTickMs"): PVT_TICK,
    ("Motion.DispatchPathBuffer", "interpMode"): INTERP,
    ("Motion.DispatchPathBuffer", "useTcpPathLength"): USE_TCP,
    ("Motion.DispatchPathBuffer", "speedSpace"): SPEED_SPACE,
    ("Motion.DispatchPathBuffer", "speed"): "单位 mm/s；含义同「轨迹下发·同步」。",
    ("Motion.DispatchPathBuffer", "rotAbout"): ROT_ABOUT,
    ("Motion.DispatchPathBuffer", "unwrapRotAxis"): UNWRAP,
    ("Motion.DispatchPathBuffer", "speedAxisCount"): "含义同「轨迹下发·同步」。",
    ("Motion.DispatchPathBuffer", "rotSeparateSp"): ROT_SEP,
    ("Motion.DispatchPathBuffer", "logCommands"): LOG_CMD,
    ("Motion.DispatchPathBuffer", "pvtTickMs"): PVT_TICK,
    ("Motion.DispatchPathBuffer", "append"): "false：清空控制器缓冲再写入（首段）。\ntrue：向已有缓冲追加轨迹段。",
    ("Motion.ReadAxes", "positionSource"): "mpos：测量位置 MPOS（反馈，推荐）。\ndpos：指令位置 DPOS。",
    ("Motion.ReadAxes", "trailSpace"): "3D 窗口坐标系恒为关节轴 0–2；本参数保留供后续导出/扩展，当前不改变 3D 显示。",
    ("Motion.ReadAxes", "rotAbout"): "预留与工具旋转相关扩展；3D 显示当前未使用。",
    ("Motion.ReadAxes", "includeVelocity"): (
        "true：采样 JSON 含 velocity（线性轴为 mm/s 量级，与 MPOS 用户单位一致）。\nfalse：仅位置，轨迹更密。"
    ),
    ("Motion.ReadAxes", "refreshMs"): (
        "后台采样间隔；界面推算 TCP 速度时用同一间隔（Native sync 带回 samplePeriodMs）。过小会加重网口读轴负载。"
    ),
    ("Motion.ReadAxes", "tcpSpeedWindowMs"): (
        "刀尖速度显示：在最近约该时长内刀尖位移÷时间，并带 EMA。与 Dispatch 的 speed 目标无关；密路径看「全程均速」更接近实际。"
    ),
    ("Motion.MoveAbs", "speed"): MOTION_SPEED,
    ("Motion.MoveRel", "speed"): MOTION_SPEED,
    ("Motion.Jog", "speed"): MOTION_SPEED,
    ("Motion.Home", "speed"): MOTION_SPEED,
    ("Motion.SetSpeed", "speed"): MOTION_SPEED,
    ("Motion.SetSpeed", "accel"): "单位 mm/s²（旋转轴为度/s²）。与 Connect 的 units 脉冲当量配合使用。",
    ("Motion.SetAxisParams", "axis"): "物理轴号 0 起；四轴机旋转轴多为 3。",
    ("Motion.SetAxisParams", "speed"): (
        "ZAux SetSpeed。线性轴 mm/s；旋转轴 °/s。留空表示不修改。\nDispatch rotSeparateSp 从轴跟动用此上限。"
    ),
    ("Motion.SetAxisParams", "accel"): "ZAux SetAccel；留空不改。线性 mm/s²，旋转 °/s²。",
    ("Motion.SetAxisParams", "decel"): "ZAux SetDecel；留空不改。",
    ("Motion.SetAxisParams", "units"): "ZAux SetUnits 脉冲当量；留空不改。通常 Connect 已设，勿随意改运行中轴。",
    ("Motion.MoveAbs", "position"): MOTION_POS,
    ("Motion.MoveRel", "delta"): MOTION_POS,
    ("Motion.Simulator.Stop", "onlyIfStarted"): (
        "true：只结束本流程「启动仿真器」拉起的进程。\nfalse：尝试结束探测到的仿真进程。"
    ),
    ("Motion.WaitDigitalIn", "match"): "all：conditionsJson 中全部 DI 满足。\nany：任一满足即继续。",
    ("Motion.WaitEvent", "mode"): "pulse：等待脉冲边沿。\nlatch：锁存直到 ackLatch。",
    ("Motion.WaitEvent", "ackLatch"): "mode=latch 时，true 表示收到事件后需应答清除锁存。",
    ("Motion.Stop", "emergency"): "true：急停；false：减速停止。",
    ("Motion.EnableAxis", "enable"): "true：伺服使能；false：下使能。",
    ("Traj.TcpSpeed4Axis", "inputMode"): (
        "joint（默认）：路点 0–2 为枢轴 mm，刀尖步长按 ForwardTcp 计距（接 Traj.Arc3Point 等枢轴几何时用此项）。\n"
        "tcp：路点 0–2 为刀尖 XYZ；枢轴当刀尖逆解会错轨、PVT 极慢（实测可仅 ~0.05 mm/s 而设定 10）。"
    ),
    ("Traj.TcpSpeed4Axis", "rotAbout"): ROT_ABOUT,
    ("Traj.Rectangle", "closed"): "true：首尾闭合矩形；false：开口四段。",
    ("Traj.Rectangle", "clockwise"): "true：顺时针；false：逆时针。",
    ("Traj.Resample", "includeEndpoints"): "true：保留首末端点；false：仅内部重采样点。",
    ("Traj.Concatenate", "skipDuplicateJoin"): "true：拼接时若首尾重合则去掉重复点。",
    ("Traj.OutwardNormalAxis", "normalAxis"): "写入外法向角(度)的轴号（常为 3，与 motion.rotAxis 一致）。",
    ("Traj.OutwardNormalAxis", "normalOffsetDeg"): (
        "在由点列几何算出的法向角上叠加的常数偏置(度)。法向由轴0–1平面内切向逆时针转 90°得到。"
    ),
}

EXTRA_OPS = [
    {
        "type": "Motion.WaitEvent",
        "displayName": "等待监视事件",
        "category": "Motion",
        "description": "经 PlatformMonitor 等待命名事件（pulse/latch）。需 motion.backend=monitor 且 Monitor 已连接。",
        "params": [
            {"name": "name", "displayName": "事件名", "default": ""},
            {"name": "mode", "displayName": "模式", "default": "pulse"},
            {"name": "timeoutMs", "displayName": "超时(ms)", "default": "5000"},
            {"name": "ackLatch", "displayName": "应答锁存", "default": "false"},
        ],
    },
    {
        "type": "Motion.DispatchPath",
        "displayName": "轨迹下发·同步(旧)",
        "category": "Motion",
        "description": "旧类型名，语义同 Motion.DispatchPathSync。",
        "params": [
            {"name": "axisCount", "displayName": "轴数", "default": "4"},
            {"name": "speed", "displayName": "速度(mm/s)", "default": "100"},
            {"name": "speedAxisCount", "displayName": "计速轴数", "default": "0"},
            {"name": "rotSeparateSp", "displayName": "旋转轴单独SP", "default": "false"},
            {"name": "interpMode", "displayName": "插补模式", "default": "line"},
            {"name": "pvtTickMs", "displayName": "PVT节拍(ms)", "default": "1"},
            {"name": "useTcpPathLength", "displayName": "TCP弧长计速", "default": "false"},
            {"name": "unwrapRotAxis", "displayName": "旋转轴同圈进站", "default": "true"},
            {"name": "logCommands", "displayName": "下发指令日志", "default": "summary"},
            {"name": "pointsJson", "displayName": "点列 JSON", "default": "[[0,0,0,0]]"},
        ],
    },
]


def load_operators(raw: object) -> tuple[dict, list]:
    if isinstance(raw, list):
        return {"version": 1, "categories": dict(CATEGORIES)}, raw
    if isinstance(raw, dict) and "operators" in raw:
        meta = {k: v for k, v in raw.items() if k != "operators"}
        meta.setdefault("version", 1)
        cats = dict(CATEGORIES)
        cats.update(meta.get("categories") or {})
        meta["categories"] = cats
        return meta, list(raw["operators"])
    raise SystemExit("catalog JSON must be an array or {operators:[...]}")


def enrich_param(op_type: str, param: dict) -> None:
    name = param.get("name") or ""
    key = (op_type, name)
    if key in DESC_BY_OP and not param.get("description"):
        param["description"] = DESC_BY_OP[key]
    choices = CHOICES_BY_OP.get(key) or CHOICES_BY_NAME.get(name)
    if choices and not param.get("choices"):
        param["choices"] = [dict(c) for c in choices]
        param["enum"] = [c["value"] for c in choices]
    elif param.get("choices") and not param.get("enum"):
        param["enum"] = [c.get("value", "") for c in param["choices"]]
    default = (param.get("default") or "").strip()
    if default in ("true", "false") and not param.get("choices"):
        param["choices"] = [C("false"), C("true")]
        param["enum"] = ["false", "true"]


def enrich(operators: list) -> list:
    by_type = {op["type"]: op for op in operators}
    for extra in EXTRA_OPS:
        if extra["type"] not in by_type:
            operators.append(json.loads(json.dumps(extra)))
            by_type[extra["type"]] = operators[-1]

    for op in operators:
        t = op["type"]
        # Only fill missing metadata so JSON remains the editable single source.
        if not op.get("ports"):
            op["ports"] = json.loads(json.dumps(PORTS.get(t, EXEC)))
        for p in op.get("params") or []:
            enrich_param(t, p)
    return operators


def write_inc(compact: str) -> None:
    data = compact.encode("utf-8")
    lines = [
        "// Auto-generated by scripts/build-operator-catalog.py; do not edit.",
        "static const unsigned char kMotionOperatorCatalogJsonUtf8[] = {",
    ]
    row: list[str] = []
    for b in data:
        row.append(f"0x{b:02x}")
        if len(row) >= 16:
            lines.append("  " + ", ".join(row) + ",")
            row = []
    if row:
        lines.append("  " + ", ".join(row) + ",")
    lines.append("  0x00")
    lines.append("};")
    lines.append("static const char* kMotionOperatorCatalogJson =")
    lines.append("  reinterpret_cast<const char*>(kMotionOperatorCatalogJsonUtf8);")
    INC_PATH.write_text("\n".join(lines) + "\n", encoding="ascii")


def main() -> int:
    if not JSON_PATH.exists():
        raise SystemExit(f"missing {JSON_PATH}")
    raw = json.loads(JSON_PATH.read_text(encoding="utf-8-sig"))
    meta, operators = load_operators(raw)
    operators = enrich(operators)
    doc = {
        "version": meta.get("version", 1),
        "categories": meta.get("categories") or dict(CATEGORIES),
        "operators": operators,
    }
    pretty = json.dumps(doc, ensure_ascii=False, indent=2) + "\n"
    JSON_PATH.write_text(pretty, encoding="utf-8")
    compact = json.dumps(doc, ensure_ascii=False, separators=(",", ":"))
    write_inc(compact)
    CORE_EMBED_PATH.parent.mkdir(parents=True, exist_ok=True)
    CORE_EMBED_PATH.write_text(pretty, encoding="utf-8")
    print(
        f"Wrote {JSON_PATH.name}, {INC_PATH.name}, {CORE_EMBED_PATH.name} "
        f"({len(operators)} operators, {len(compact)} UTF-8 bytes compact)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
