"""Trajectory selection for both double-click launchers."""
import tkinter as tk
from tkinter import ttk

OPTIONS = [
    ("Ellipse", "椭圆", "10 × 6 mm   ·   闭合"),
    ("SineWave", "正弦波", "10 × 3 mm   ·   2 个周期，终点沿 X 前移 10 mm"),
    ("FigureEight", "八字形", "8 × 4 mm   ·   中心交叉"),
    ("Rose", "玫瑰线", "8 × 6 mm   ·   三瓣"),
]


class Selector:
    def __init__(self, root, mode):
        self.root = root
        self.result = []
        root.title("MotionFlow  |  TCP 仿真测试")
        root.resizable(False, False)
        panel = ttk.Frame(root, padding=24)
        panel.pack(fill="both", expand=True)
        title = "Studio 实时预览" if mode == "studio" else "自动化测试"
        ttk.Label(panel, text="选择测试轨迹", font=("Microsoft YaHei UI", 16, "bold")).pack(anchor="w")
        ttk.Label(panel, text=f"{title}   ·   本机 zsimu   ·   缓冲下发 · PVT 插补   ·   目标速度 5 mm/s", foreground="#385970").pack(anchor="w", pady=(4,16))
        self.flags = {}
        for key, name, hint in OPTIONS:
            var = tk.BooleanVar(root, value=key == "Ellipse")
            self.flags[key] = var
            ttk.Checkbutton(panel, text=f"{name}     {hint}", variable=var,
                            command=self.update).pack(anchor="w", fill="x", pady=7)
        ttk.Separator(panel).pack(fill="x", pady=14)
        ttk.Label(panel,text="按列表顺序执行，每条轨迹从当前轴位置开始。完成后打开汇总报告。").pack(anchor="w")
        bar = ttk.Frame(panel)
        bar.pack(fill="x", pady=(18,0))
        for label, state in [("全选",True),("清空",False)]:
            ttk.Button(bar,text=label,width=6,command=lambda v=state:self.select(v)).pack(side="left",padx=2)
        self.start = ttk.Button(bar,command=self.accept)
        self.start.pack(side="right",padx=2)
        ttk.Button(bar,text="取消",command=root.destroy).pack(side="right",padx=2)
        root.bind("<Escape>",lambda _:root.destroy())
        self.update()
        root.update_idletasks()
        root.geometry(f"+{max(0,(root.winfo_screenwidth()-root.winfo_width())//2)}+{max(0,(root.winfo_screenheight()-root.winfo_height())//2)}")

    def select(self, state):
        for flag in self.flags.values():
            flag.set(state)
        self.update()

    def update(self):
        n = sum(flag.get() for flag in self.flags.values())
        self.start.config(text=f"开始测试（{n} 项）",state="normal" if n else "disabled")

    def accept(self):
        self.result = [key for key,flag in self.flags.items() if flag.get()]
        if self.result:
            self.root.destroy()


def choose(mode):
    root = tk.Tk()
    dialog = Selector(root,mode)
    root.mainloop()
    return dialog.result
