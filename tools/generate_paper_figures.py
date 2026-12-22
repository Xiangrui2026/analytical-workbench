"""Generate 4 publication-grade 300 DPI figures for the ChemPilot paper directly from verified benchmark data."""
from __future__ import annotations

import csv
import json
from pathlib import Path

import matplotlib as mpl
import matplotlib.patches as patches
import matplotlib.pyplot as plt
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
VAULT_ATTACH = Path(r"C:\Workspace\XiangruiKong\Attachments")
LOCAL_FIG_DIR = ROOT / "research" / "runs" / "2026-12-22-PaperEval08" / "figures"
LOCAL_FIG_DIR.mkdir(parents=True, exist_ok=True)

mpl.rcParams["font.sans-serif"] = ["Microsoft YaHei", "SimHei", "DejaVu Sans"]
mpl.rcParams["axes.unicode_minus"] = False
mpl.rcParams["figure.dpi"] = 300
mpl.rcParams["savefig.dpi"] = 300

TEAL = "#0F766E"
TEAL_LIGHT = "#CCFBF1"
BLUE = "#2563EB"
BLUE_LIGHT = "#DBEAFE"
AMBER = "#D97706"
AMBER_LIGHT = "#FEF3C7"
RED = "#DC2626"
RED_LIGHT = "#FEE2E2"
SLATE = "#334155"
MUTED = "#64748B"
BORDER = "#CBD5E1"
BG_SOFT = "#F8FAFC"


def _save_fig(fig: plt.Figure, filename: str) -> None:
    for d in (LOCAL_FIG_DIR, VAULT_ATTACH):
        if d.exists():
            fig.savefig(d / filename, bbox_inches="tight", facecolor="white")
    plt.close(fig)


def make_fig1_architecture() -> None:
    """Fig 1: ChemPilot 4-Layer Decoupled Architecture & 8-Step Closed-Loop Workflow."""
    fig, ax = plt.subplots(figsize=(11.5, 6.4))
    ax.set_xlim(0, 100)
    ax.set_ylim(0, 62)
    ax.axis("off")

    def box(x, y, w, h, title, body, fc, ec, title_c=SLATE, fs_t=9.5, fs_b=8.0):
        rect = patches.FancyBboxPatch(
            (x, y), w, h, boxstyle="round,pad=0.35,rounding_size=1.2",
            facecolor=fc, edgecolor=ec, linewidth=1.4
        )
        ax.add_patch(rect)
        ax.text(x + w / 2, y + h - 1.8, title, ha="center", va="top",
                fontsize=fs_t, fontweight="bold", color=title_c)
        if body:
            ax.text(x + w / 2, y + (h - 2.6) / 2, body, ha="center", va="center",
                    fontsize=fs_b, color=SLATE, linespacing=1.35)

    # Top title strip
    ax.text(50, 60.2, "ChemPilot (v0.9+) 四层解耦架构与八步分析化学闭环工作流",
            ha="center", va="center", fontsize=13, fontweight="bold", color="#0F172A")

    # ── Top Banner: 8-Step Guided Workflow ──
    wf_rect = patches.FancyBboxPatch(
        (2, 48.2), 96, 9.2, boxstyle="round,pad=0.3,rounding_size=1.2",
        facecolor="#F0FDFA", edgecolor=TEAL, linewidth=1.5
    )
    ax.add_patch(wf_rect)
    ax.text(4, 56.1, "第 1 层 · C++17 / Qt 6 桌面交互层与八步引导闭环（主界面零模拟真值参数）",
            ha="left", va="center", fontsize=9.8, fontweight="bold", color=TEAL)
    steps = [
        "1.研究任务\n自然语言+AI/驱动", "2.分析策略\n跨原理+库存", "3.虚拟仿真\n活度+L4精度",
        "4.配液准备\n标定+SOP", "5.预实验验证\n双路径闭环", "6.SOP与审批\n零基础指南",
        "7.重复测定\n驱动弹框/实机", "8.结果报告\nPDF/CSV+迭代"
    ]
    xs = np.linspace(4.2, 86.2, 8)
    for i, (sx, lbl) in enumerate(zip(xs, steps)):
        sbox = patches.FancyBboxPatch(
            (sx, 49.4), 9.6, 5.2, boxstyle="round,pad=0.2,rounding_size=0.8",
            facecolor="white", edgecolor=TEAL if i != 4 else AMBER, linewidth=1.2
        )
        ax.add_patch(sbox)
        ax.text(sx + 4.8, 52.0, lbl, ha="center", va="center", fontsize=7.3,
                fontweight="bold" if i in (2, 4, 6) else "normal", color=SLATE, linespacing=1.25)
        if i < 7:
            ax.annotate("", xy=(xs[i + 1] - 0.15, 52.0), xytext=(sx + 9.75, 52.0),
                        arrowprops=dict(arrowstyle="->", color=TEAL, lw=1.2))

    # ── Layer 2: Orchestration & Closed-Loop Recovery ──
    box(2, 34.0, 46, 11.4,
        "第 2 层 · 契约编排与跨原理 AI 引擎（cp-method/3）",
        "• 滴定(M25) / UV-Vis(M24) / 比色(M26) 平等头对头比较\n"
        "• HTTP/1.1 SSE 流式自修复 + 缺料好方案保留不丢弃\n"
        "• 情景感知复用推荐 + 零基础一对一基元玻璃器皿 SOP",
        BLUE_LIGHT, BLUE, title_c="#1E40AF")

    box(52, 34.0, 46, 11.4,
        "双路径预实验/测定失败闭环修正控制器",
        "• 全自动模式：自动捕获失败诊断回传 LLM 持续优化（≤8轮）\n"
        "• 含手动步骤：置位 manualPilotFailed 立即跳回第1步高亮重设计\n"
        "• 防造假护栏：纯手动模式严禁混用模拟读数，失败经验自动入库",
        AMBER_LIGHT, AMBER, title_c="#92400E")

    # ── Layer 3: Deterministic Scientific & CV Kernels ──
    box(2, 18.8, 56, 12.2,
        "第 3 层 · 确定性物理化学快速仿真内核（Python 3.14）",
        "• 五档溶液离子活度：Ideal / 扩展DH / Davies / SIT / 高盐 Pitzer (I ≤ 6.0 M)\n"
        "• 第一性原理六级 EDTA α_Y4-(pH, I, T) + 温度相关 Kw(T) + 电荷平衡快速求解\n"
        "• Gran(1952) 双侧线性化终点 + 电极滞后/杂散光 + L4 蒙特卡洛 U(k=2) 归因",
        "#ECFDF5", TEAL, title_c=TEAL)

    box(61, 18.8, 37, 12.2,
        "Smart Color 高通量比色引擎（C++17）",
        "• 同帧空白参比 + 自动 ROI 与网格预设\n"
        "• 逐 ROI 反光/过曝/均匀性光学质控\n"
        "• LOOCV 五模型防过拟合优选 + 多图连续测定",
        "#EFF6FF", BLUE, title_c="#1D4ED8")

    # ── Layer 4: Local Vector DB & Pluggable Hardware Drivers ──
    box(2, 3.0, 50, 12.6,
        "第 4 层 · 三分区本地 SQLite 混合语义向量知识库（vectors.db）",
        "库一 online_literature（58篇内置+在线题录） | 库二 user_standards（最高优先+OCR）\n"
        "库三 iteration_lessons（迭代经验沉淀 · 老方法保留并标红 knownIssues）\n"
        "全本地零外泄 · 每次新设计自动按「标准 > 经验 > 文献」顺序注入上下文",
        "#FEF9C3", "#CA8A04", title_c="#854D0E")

    box(55, 3.0, 43, 12.6,
        "自动化实验设施与可插拔驱动抽象（lab/drivers.py）",
        "• 解耦执行矩阵：自动/手动配液 × 自动/手动滴定 + UV-Vis 仪器接口\n"
        "• 测试驱动（sim_titrator_v1 / sim_uvvis_v1）：仅测定启动时自身弹框\n"
        "• 实体硬件模板（hw_titrator_serial / hw_uvvis_visa）+ CSV 试剂批量入库",
        "#F1F5F9", SLATE, title_c="#0F172A")

    # Vertical / Loop arrows between layers
    arrow_kw = dict(arrowstyle="<->", color="#475569", lw=1.4)
    ax.annotate("", xy=(25, 48.1), xytext=(25, 45.6), arrowprops=arrow_kw)
    ax.annotate("", xy=(75, 48.1), xytext=(75, 45.6), arrowprops=arrow_kw)
    ax.annotate("", xy=(25, 33.8), xytext=(25, 31.2), arrowprops=arrow_kw)
    ax.annotate("", xy=(78, 33.8), xytext=(78, 31.2), arrowprops=arrow_kw)
    ax.annotate("", xy=(27, 18.6), xytext=(27, 15.8), arrowprops=arrow_kw)
    ax.annotate("", xy=(76, 18.6), xytext=(76, 15.8), arrowprops=arrow_kw)
    # Horizontal arrow between Layer 2 boxes
    ax.annotate("", xy=(51.8, 39.7), xytext=(48.2, 39.7), arrowprops=dict(arrowstyle="<->", color=AMBER, lw=1.5))

    _save_fig(fig, "chempilot_fig1_architecture.png")


def make_fig2_activity_ablation() -> None:
    """Fig 2: 5-Model Ionic Activity Ablation & Titration Endpoint Accuracy Comparison."""
    rows = list(csv.DictReader(open(ROOT / "research/runs/2026-12-22-PaperEval08/activity_ablation.csv", encoding="utf-8-sig")))
    models = ["ideal", "debye_huckel", "davies", "sit", "pitzer"]
    labels = {
        "ideal": "Ideal (γ = 1)",
        "debye_huckel": "Extended DH (I ≤ 0.1 M)",
        "davies": "Davies (I ≤ 0.5 M)",
        "sit": "IUPAC-NEA SIT (I ≤ 3.5 M)",
        "pitzer": "Pitzer (I ≤ 6.0 M)",
    }
    colors = {"ideal": MUTED, "debye_huckel": "#8B5CF6", "davies": RED, "sit": BLUE, "pitzer": TEAL}
    styles = {"ideal": "--", "debye_huckel": ":", "davies": "-.", "sit": "-", "pitzer": "-"}
    markers = {"ideal": "s", "debye_huckel": "^", "davies": "D", "sit": "o", "pitzer": "o"}

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.2, 4.4))

    # Panel (a): log10 K'(Ca-EDTA, pH 10) vs I
    for m in models:
        sub = [r for r in rows if r["model"] == m]
        xs = [float(r["ionicStrength"]) for r in sub]
        ys = [float(r["log10KCaPh10"]) for r in sub]
        lw = 2.4 if m in ("sit", "pitzer", "davies") else 1.7
        ax1.plot(xs, ys, label=labels[m], color=colors[m], linestyle=styles[m],
                 marker=markers[m], markersize=6, linewidth=lw)

    ax1.annotate("Davies 高盐发散\n(10.25，高估 4.27 数量级)",
                 xy=(2.0, 10.2455), xytext=(1.12, 10.45),
                 arrowprops=dict(arrowstyle="->", color=RED, lw=1.2),
                 fontsize=8.2, color=RED, fontweight="bold")
    ax1.annotate("Pitzer 物理自洽\n(5.97，较理想降 4.19 数量级)",
                 xy=(2.0, 5.9722), xytext=(0.98, 5.45),
                 arrowprops=dict(arrowstyle="->", color=TEAL, lw=1.2),
                 fontsize=8.0, color=TEAL, fontweight="bold")
    ax1.set_title("(a) 不同活度模型下 Ca-EDTA 条件稳定常数消融 (25 ℃, pH 10)", fontsize=10, fontweight="bold", pad=10)
    ax1.set_xlabel(r"离子强度 $I$ / ($\mathrm{mol\cdot L^{-1}}$)", fontsize=9.5)
    ax1.set_ylabel(r"$\log_{10} K'(\mathrm{Ca\text{-}EDTA})$", fontsize=9.5)
    ax1.set_ylim(5.2, 11.35)
    ax1.grid(True, linestyle="--", alpha=0.35)
    ax1.spines["top"].set_visible(False)
    ax1.spines["right"].set_visible(False)
    ax1.legend(loc="lower left", fontsize=7.8, frameon=True, facecolor="white", framealpha=0.92)

    # Panel (b): Endpoint estimator absolute relative error comparison
    groups = ["强酸碱高盐滴定\n(SIT, I = 1.5 M)", "Ca/Mg-EDTA 络合滴定\n(含精密噪声)"]
    baseline_err = [0.0337, 0.1684]
    improved_err = [0.0000, 0.0270]
    x = np.arange(len(groups))
    w = 0.32

    b1 = ax2.bar(x - w / 2, baseline_err, width=w, label="传统固定步长穿越插值", color="#94A3B8", edgecolor=SLATE, lw=0.8)
    b2 = ax2.bar(x + w / 2, improved_err, width=w, label="Gran(1952) 线性化 / 自适应局部平衡", color=TEAL, edgecolor="#065F46", lw=0.8)

    for bar, val in zip(b1, baseline_err):
        ax2.text(bar.get_x() + bar.get_width() / 2, val + 0.005, f"{val:.4f}%",
                 ha="center", va="bottom", fontsize=8.5, fontweight="bold", color=SLATE)
    for bar, val in zip(b2, improved_err):
        txt = "0.0000%\n(完全消除)" if val == 0 else f"{val:.4f}%\n(误差降 6.2×)"
        ax2.text(bar.get_x() + bar.get_width() / 2, val + 0.005, txt,
                 ha="center", va="bottom", fontsize=8.3, fontweight="bold", color=TEAL)

    ax2.set_title("(b) 高盐与噪声体系滴定终点估计器绝对相对误差对比", fontsize=10, fontweight="bold", pad=10)
    ax2.set_xticks(x)
    ax2.set_xticklabels(groups, fontsize=9)
    ax2.set_ylabel("终点体积绝对相对误差 / %", fontsize=9.5)
    ax2.set_ylim(0, 0.215)
    ax2.grid(True, axis="y", linestyle="--", alpha=0.35)
    ax2.spines["top"].set_visible(False)
    ax2.spines["right"].set_visible(False)
    ax2.legend(loc="upper left", fontsize=8.2, frameon=True, facecolor="white")

    fig.tight_layout(pad=1.8)
    _save_fig(fig, "chempilot_fig2_activity_ablation.png")


def make_fig3_four_cases_benchmark() -> None:
    """Fig 3: 4-Case Cross-Principle U(k=2) & Time Pareto + L4 Variance Attribution."""
    cases = ["1. 葡萄糖\n(液样)", "2. 铁矿石\n(固粉)", "3. 补钙制剂\n(片剂)", "4. 阿司匹林\n(片剂)"]
    m25_u = [0.530, 0.930, 0.908, 0.973]
    m24_u = [0.975, 3.112, 2.954, 3.110]
    m25_t = [2.72, 2.95, 2.58, 2.49]
    m24_t = [0.68, 0.77, 1.00, 0.69]

    # Variance attribution (%) from PaperEval08
    solid_prep = [0, 84, 73, 82]
    pipetting = [40, 8, 14, 9]
    std_inst = [60, 8, 13, 9]

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.4, 4.5))
    x = np.arange(len(cases))
    w = 0.34

    # Panel (a): U(k=2) bars + single-run time overlay
    b1 = ax1.bar(x - w / 2, m25_u, width=w, label="滴定法 M25 · U(k=2) (%)", color=TEAL)
    b2 = ax1.bar(x + w / 2, m24_u, width=w, label="UV-Vis M24 · U(k=2) (%)", color=BLUE, alpha=0.85)
    for bar, v, t in zip(b1, m25_u, m25_t):
        ax1.text(bar.get_x() + bar.get_width() / 2, v + 0.08, f"±{v:.2f}%\n({t:.2f}m)",
                 ha="center", va="bottom", fontsize=7.6, color=TEAL, fontweight="bold")
    for bar, v, t in zip(b2, m24_u, m24_t):
        ax1.text(bar.get_x() + bar.get_width() / 2, v + 0.08, f"±{v:.2f}%\n({t:.2f}m)",
                 ha="center", va="bottom", fontsize=7.6, color="#1D4ED8", fontweight="bold")

    ax1.set_title("(a) 四案例跨原理 L4 不确定度 U(k=2) 与单次耗时对比", fontsize=10, fontweight="bold", pad=10)
    ax1.set_xticks(x)
    ax1.set_xticklabels(cases, fontsize=8.8)
    ax1.set_ylabel("L4 蒙特卡洛扩展不确定度 U(k=2) / %", fontsize=9.2)
    ax1.set_ylim(0, 4.25)
    ax1.grid(True, axis="y", linestyle="--", alpha=0.35)
    ax1.spines["top"].set_visible(False)
    ax1.spines["right"].set_visible(False)
    ax1.legend(loc="upper center", ncol=2, fontsize=7.8, frameon=True, facecolor="white")

    # Panel (b): Stacked horizontal bar for L4 variance attribution
    y = np.arange(len(cases))
    ax2.barh(y, solid_prep, height=0.52, label="固体称样与提取定容", color=AMBER)
    ax2.barh(y, pipetting, left=solid_prep, height=0.52, label="移液与分样", color=TEAL)
    left2 = [a + b for a, b in zip(solid_prep, pipetting)]
    ax2.barh(y, std_inst, left=left2, height=0.52, label="滴定液标定、电极与读数噪声", color="#94A3B8")

    for i in range(len(cases)):
        if solid_prep[i] >= 15:
            ax2.text(solid_prep[i] / 2, i, f"{solid_prep[i]}%", ha="center", va="center",
                     color="white", fontsize=8.8, fontweight="bold")
        if pipetting[i] >= 12:
            ax2.text(solid_prep[i] + pipetting[i] / 2, i, f"{pipetting[i]}%", ha="center", va="center",
                     color="white", fontsize=8.5, fontweight="bold")
        if std_inst[i] >= 12:
            ax2.text(left2[i] + std_inst[i] / 2, i, f"{std_inst[i]}%", ha="center", va="center",
                     color="white", fontsize=8.5, fontweight="bold")

    ax2.set_title("(b) 主方案 L4 不确定度核心误差源方差占比归因", fontsize=10, fontweight="bold", pad=10)
    ax2.set_yticks(y)
    ax2.set_yticklabels(cases, fontsize=8.8)
    ax2.set_ylim(3.7, -0.55)
    ax2.grid(True, axis="x", linestyle="--", alpha=0.35)
    ax2.spines["top"].set_visible(False)
    ax2.spines["right"].set_visible(False)
    ax2.legend(loc="lower center", bbox_to_anchor=(0.5, -0.26), ncol=3, fontsize=7.6, frameon=True, facecolor="white")

    fig.tight_layout(pad=1.8)
    _save_fig(fig, "chempilot_fig3_four_cases_benchmark.png")


def make_fig4_smartcolor_and_stress() -> None:
    """Fig 4: Smart Color LOOCV Two-Stage Screening Curve & 4-Case Stress Verification Matrix."""
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.4, 4.4), gridspec_kw={"width_ratios": [1.05, 1.15]})

    # Panel (a): Smart Color two-stage threshold & guard-band screening curve
    std_c = np.array([0.0, 10.0, 20.0, 30.0, 40.0])
    # Deterministic Beer-Lambert-like apparent absorbance from Smart Color demo ladder
    std_a = np.array([0.000, 0.142, 0.281, 0.418, 0.556])
    slope, intercept = np.polyfit(std_c, std_a, 1)
    x_line = np.linspace(0, 42, 100)
    y_line = slope * x_line + intercept

    T, delta = 25.0, 3.0
    ax1.axvspan(0, T - delta, color="#ECFDF5", alpha=0.75, label="低侧通过区 (< T - Δ)")
    ax1.axvspan(T - delta, T + delta, color="#FEF3C7", alpha=0.85, label="临界复核带 [T - Δ, T + Δ]")
    ax1.axvspan(T + delta, 42, color="#FEE2E2", alpha=0.65, label="高侧超标区 (> T + Δ)")
    ax1.axvline(T, color=RED, linestyle="--", linewidth=1.3)

    ax1.plot(x_line, y_line, color=TEAL, linewidth=2.0, label="LOOCV 优选模型 (R² = 0.9999)")
    ax1.scatter(std_c, std_a, color="#0F172A", s=48, zorder=5, label="同帧标准梯队 (0–40 mg/L)")

    # Unknown sample points illustrating the 3 verdicts
    unk_c = [12.4, 24.6, 33.8]
    unk_a = [slope * c + intercept for c in unk_c]
    unk_col = [TEAL, AMBER, RED]
    unk_lbl = ["X1: 通过\n(12.4)", "X2: 转精密复核\n(24.6)", "X3: 超标\n(33.8)"]
    for uc, ua, col, lbl in zip(unk_c, unk_a, unk_col, unk_lbl):
        ax1.scatter([uc], [ua], color=col, edgecolor="white", s=90, marker="D", zorder=6)
        if uc == 24.6:
            tx, ty = 26.8, 0.21
        elif uc == 12.4:
            tx, ty = 6.5, 0.255
        else:
            tx, ty = 27.5, 0.54
        ax1.annotate(lbl, xy=(uc, ua), xytext=(tx, ty),
                     fontsize=7.6, fontweight="bold", color=col,
                     arrowprops=dict(arrowstyle="->", color=col, lw=1.0))

    ax1.set_title("(a) Smart Color LOOCV 校准与两阶段阈值复核判定", fontsize=10, fontweight="bold", pad=10)
    ax1.set_xlabel(r"浓度 / ($\mathrm{mg\cdot L^{-1}}$)", fontsize=9.2)
    ax1.set_ylabel("表观吸光度 A_app", fontsize=9.2)
    ax1.set_xlim(-1, 42)
    ax1.set_ylim(-0.04, 0.64)
    ax1.spines["top"].set_visible(False)
    ax1.spines["right"].set_visible(False)
    ax1.legend(loc="upper left", fontsize=7.1, frameon=True, facecolor="white", framealpha=0.92)

    # Panel (b): 4-Case Stress & Smoke Verification Matrix
    row_labels = ["A1 葡萄糖\n(基质+杂散光)", "A2 铁矿石\n(高盐+缺料)", "A3 补钙制剂\n(镁干扰+手动)", "A4 阿司匹林\n(标液+OCR)"]
    col_labels = ["质控硬拦截\n/物理修正", "双路径\n失败闭环", "缺料保留\n/防造假", "三分区向量\n召回/OCR", "驱动自检\n/SOP/CSV"]
    cell_texts = [
        ["ok=False\n杂散光拦截", "全自动闭环\n≤8轮优化", "M26实拍\n门禁锁定", "失败经验\n自动入库", "L4 RSD\n0.419%"],
        ["Pitzer 1.5M\nΔpH=-0.066", "自动切选\n有库存方案", "缺料方案\n保留1条", "高盐文献\n语义召回", "双驱动绿灯\nCSV导入通过"],
        ["α_Y=0.996\nGran 10.2mL", "手动跳回\n偏差10.7%", "纯手动严禁\n混模拟数据", "三库全召回\n老方法标红", "迭代v2\n闭环归档"],
        ["NaOH+12%\n标液拦截", "自动标定\nRSD 0.021%", "人工标定\n缺项拒收", "扫描PDF\nOCR入优先库", "14步SOP\n含器皿填表"],
    ]
    mat = np.ones((4, 5))
    ax2.imshow(mat, cmap=mpl.colors.ListedColormap(["#ECFDF5"]), aspect="auto", vmin=0, vmax=1)
    for r in range(4):
        for c in range(5):
            rect = patches.Rectangle((c - 0.48, r - 0.46), 0.96, 0.92,
                                     facecolor="#ECFDF5" if (r + c) % 2 == 0 else "#F0FDFA",
                                     edgecolor="#0F766E", linewidth=1.0)
            ax2.add_patch(rect)
            ax2.text(c, r, f"[通过]\n{cell_texts[r][c]}", ha="center", va="center",
                     fontsize=7.0, color="#065F46", fontweight="bold", linespacing=1.18)

    ax2.set_title("(b) 四案例故意异常压力测试与端到端闭环验证矩阵 (4/4 全通过)", fontsize=10, fontweight="bold", pad=10)
    ax2.set_xticks(range(5))
    ax2.set_xticklabels(col_labels, fontsize=8.0, fontweight="bold")
    ax2.set_yticks(range(4))
    ax2.set_yticklabels(row_labels, fontsize=8.2, fontweight="bold")
    ax2.tick_params(length=0)
    for spine in ax2.spines.values():
        spine.set_visible(False)

    fig.tight_layout(pad=1.6)
    _save_fig(fig, "chempilot_fig4_stress_closed_loop.png")


def make_fig5_llm_comparison() -> None:
    """Fig 5: Live Head-to-Head Comparison of deepseek-chat vs gpt-6.3-astra across 4 Benchmark Cases."""
    ds = json.loads((ROOT / "research/runs/2026-12-22-PaperEval09-DeepSeek/deepseek_eval.json").read_text(encoding="utf-8"))
    gp = json.loads((ROOT / "research/runs/2026-12-22-PaperEval09-GPT63Astra/deepseek_eval.json").read_text(encoding="utf-8"))

    cases = ["C1 葡萄糖\n(液样)", "C2 铁矿石\n(固粉)", "C3 补钙制剂\n(固片)", "C4 阿司匹林\n(固片)"]
    ds_lat = [c["apiLatencySec"] for c in ds["cases"]]
    gp_lat = [c["apiLatencySec"] for c in gp["cases"]]
    ds_tok = [c["totalTokens"] / 1000.0 for c in ds["cases"]]
    gp_tok = [c["totalTokens"] / 1000.0 for c in gp["cases"]]

    ds_tag = ["超量程\n(hold)", "通过\n(ready)", "滴定过\n(hold)", "超量程\n(hold)"]
    gp_tag = ["滴定过\n(hold)", "通过\n(ready)", "通过\n(ready)", "通过\n(ready)"]

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11.5, 4.5))
    x = np.arange(len(cases))
    w = 0.35

    # Panel (a): API Latency (log scale) with truthful status tags
    b1 = ax1.bar(x - w / 2, ds_lat, width=w, label="deepseek-chat (均 30.0 s)", color=TEAL)
    b2 = ax1.bar(x + w / 2, gp_lat, width=w, label="gpt-6.3-astra (均 270.9 s)", color=BLUE, alpha=0.85)
    ax1.set_yscale("log")
    ax1.set_ylim(5, 1600)
    for bar, v, tag in zip(b1, ds_lat, ds_tag):
        col = TEAL if "通过" in tag else (AMBER if "滴定" in tag else MUTED)
        ax1.text(bar.get_x() + bar.get_width() / 2, v * 1.15, f"{v:.1f}s\n{tag}",
                 ha="center", va="bottom", fontsize=7.2, fontweight="bold", color=col, linespacing=1.12)
    for bar, v, tag in zip(b2, gp_lat, gp_tag):
        col = "#1D4ED8" if "通过" in tag else AMBER
        ax1.text(bar.get_x() + bar.get_width() / 2, v * 1.15, f"{v:.0f}s\n{tag}",
                 ha="center", va="bottom", fontsize=7.2, fontweight="bold", color=col, linespacing=1.12)

    ax1.set_title("(a) 双模型四案例真实 API 耗时（对数轴）与最终状态", fontsize=10, fontweight="bold", pad=10)
    ax1.set_xticks(x)
    ax1.set_xticklabels(cases, fontsize=8.6)
    ax1.set_ylabel("累计 API 响应耗时 / s（对数坐标）", fontsize=9.0)
    ax1.grid(True, axis="y", linestyle="--", alpha=0.35)
    ax1.spines["top"].set_visible(False)
    ax1.spines["right"].set_visible(False)
    ax1.legend(loc="upper center", ncol=2, fontsize=8.0, frameon=True, facecolor="white")

    # Panel (b): Token consumption (k tokens) & capability summary bars
    b3 = ax2.bar(x - w / 2, ds_tok, width=w, label="deepseek-chat (总 60.3k · 自修复 2 次)", color=TEAL)
    b4 = ax2.bar(x + w / 2, gp_tok, width=w, label="gpt-6.3-astra (总 109.9k · 自修复 5 次)", color=BLUE, alpha=0.85)
    for bar, v, c in zip(b3, ds_tok, ds["cases"]):
        ax2.text(bar.get_x() + bar.get_width() / 2, v + 0.8, f"{v:.1f}k\n修{c['selfRepairs']}次",
                 ha="center", va="bottom", fontsize=7.4, fontweight="bold", color=TEAL, linespacing=1.12)
    for bar, v, c in zip(b4, gp_tok, gp["cases"]):
        col = AMBER if c["selfRepairs"] >= 3 else "#1D4ED8"
        ax2.text(bar.get_x() + bar.get_width() / 2, v + 0.8, f"{v:.1f}k\n修{c['selfRepairs']}次",
                 ha="center", va="bottom", fontsize=7.4, fontweight="bold", color=col, linespacing=1.12)

    ax2.set_title("(b) 双模型四案例总 Token 消耗与契约自修复次数对比", fontsize=10, fontweight="bold", pad=10)
    ax2.set_xticks(x)
    ax2.set_xticklabels(cases, fontsize=8.6)
    ax2.set_ylabel("总 Token 消耗 / 千 Token", fontsize=9.0)
    ax2.set_ylim(0, 49.0)
    ax2.grid(True, axis="y", linestyle="--", alpha=0.35)
    ax2.spines["top"].set_visible(False)
    ax2.spines["right"].set_visible(False)
    ax2.legend(loc="upper center", ncol=1, fontsize=7.8, frameon=True, facecolor="white")

    fig.tight_layout(pad=1.8)
    _save_fig(fig, "chempilot_fig5_llm_comparison.png")


def main() -> None:
    make_fig1_architecture()
    make_fig2_activity_ablation()
    make_fig3_four_cases_benchmark()
    make_fig4_smartcolor_and_stress()
    make_fig5_llm_comparison()
    print("Generated 5 figures to:", VAULT_ATTACH, "and", LOCAL_FIG_DIR)


if __name__ == "__main__":
    main()
