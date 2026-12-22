"""Sample custody, material balance and an illustrative water-sample transfer model.

The language model names and explains the treatment. Only subsampling, transfer,
blank and recovery are numerical simulations. No chemical conversion is inferred.
"""

from __future__ import annotations

import assays
from protocol import LABEL, UV, channels
from simulation import noise_scale, stream

STEPS = {
    "sampling": "采样与标识",
    "preservation": "运输、保存与接收",
    "pretreatment": "试样预处理",
    "quality": "过程质控",
    "reporting": "复核、留样与处置",
}
DESCRIPTIONS = {
    "sampling": "分析对象和形态、代表性、采样及标识",
    "preservation": "容器相容性、保存和运输、接收检查及拒收条件",
    "pretreatment": "针对各目标逐一说明混匀、分样、是否分离或消解、干扰及理由。不得改变目标形态。不同候选的差异写入各自的 pretreatment",
    "quality": "处理空白、处理前加标、校准、独立核查与失控处置",
    "reporting": "回算、单位、适用范围、留样与分类处置",
}


def defaults(profile):
    targets = () if profile == assays.PROFILE else channels({"profile": profile})
    details = []
    if "fe" in targets:
        details.append("Fe(III) 单独分样，核查价态与原色，避免改变价态的处理。")
    if "cu" in targets:
        details.append("可显色铜另取一份，检查散射、络合干扰及基质匹配。")
    if "cu_tit" in targets:
        details.append("只接受已分离的单金属铜模拟样，核对共存络合金属，不将分离假设写成实测。")
    if "total" in targets:
        details.append("硬度与选择性钙独立分样，分别调节测定条件，不共用处理后试液。")
    if "acid" in targets:
        details.append("一元强酸单独取样，避免预先中和，核查共存酸碱及基质空白。")
    return dict(
        sampling="明确目标形态与采样代表性，登记样品号、来源、采样点、时间和容器，保留原始记录。",
        preservation="按目标方法核查容器、保存时限、运输条件及交接。破损、超时或形态变化则暂停。",
        pretreatment="检查外观、浊度与均匀性，确认所需相后分样。未经验证不以过滤或消解替代形态鉴别。"
        + "".join(details),
        quality="处理空白走同一流程，加标在处理前完成。核对独立标准，异常时冻结并重查留样。",
        reporting="按分样和稀释关系回算，记录单位、适用形态与复测条件。留样可追溯，剩余物按实验室规定分类。",
    )


def portions(c):
    if c["profile"] == assays.PROFILE:
        return list(assays.portions(c))
    records = []
    for b in channels(c):
        optical = b in UV
        dilution = c["dilution"] if optical else 1
        final = 1 if optical else c["aliquot"]
        take = final / dilution
        copies = 1 + int(c["spike"])
        records.append(
            dict(
                channel=b,
                label=LABEL[b],
                sourceMl=take,
                workingMl=final,
                dilution=dilution,
                copies=copies,
                perRunMl=take * copies,
            )
        )
    return records


def path(c, proposal, chosen):
    workflow = proposal.get("workflow", {})
    steps = defaults(c["profile"])
    steps.update(workflow)
    if chosen.get("pretreatment"):
        steps["pretreatment"] = (
            steps["pretreatment"] + " " if c["profile"] == assays.PROFILE else ""
        ) + chosen["pretreatment"]
    if not c["spike"]:
        steps["quality"] = "同程空白和独立核查。本情景不做加标，不能据此判断加标回收。"
    allocation = portions(c)
    lines = []
    for r in allocation:
        if r.get("sampleState") == "solid":
            t = assays.targets(c)[r["channel"]]
            if t["kind"] == "titration":
                lines.append(
                    f"{r['label']} 称样 {r['sampleMassG']:g} g × {r['copies']} 份，提取定容至 {r['extractMl']:g} mL，移取 {c['aliquot']:g} mL 滴定"
                )
            else:
                dil = f"，再稀释 ×{r['dilution']:g}" if r["dilution"] != 1 else ""
                lines.append(
                    f"{r['label']} 称样 {r['sampleMassG']:g} g × {r['copies']} 份，提取定容至 {r['extractMl']:g} mL{dil}"
                )
            continue
        if c["profile"] == assays.PROFILE and assays.targets(c)[r["channel"]]["kind"] == "titration":
            lines.append(
                f"{r['label']} {r['sourceMl']:g} mL × {r['copies']} 份，补至 {r['workingMl']:g} mL 后整份滴定，按原样体积回算"
            )
            continue
        dilution = (
            f"定容至 {r['workingMl']:g} mL，回算 ×{r['dilution']:g}"
            if r["dilution"] != 1
            else "不另稀释"
        )
        lines.append(f"{r['label']} {r['sourceMl']:.6g} mL × {r['copies']} 份，{dilution}")
    total = sum(r["perRunMl"] for r in allocation)
    is_composed = c["profile"] == assays.PROFILE
    vol_unit = (
        "g"
        if is_composed and assays.all_solid(c)
        else ("g/mL" if is_composed and assays.has_solid(c) else "mL")
    )
    total_mass = sum(r.get("perRunG", 0.0) for r in allocation)
    allocation_text = f"每次平行需原样 {total:.6g} {vol_unit}。" + "。".join(lines) + "。独立验证另用参考样。"
    if c["spike"]:
        allocation_text += "每路原样与处理前加标样分别取用。"
    out = dict(
        steps=steps,
        portions=allocation,
        perRunMl=total,
        volumeUnit=vol_unit,
        allocation=allocation_text,
        authored=list(workflow),
        version="cp-sample/1",
        limits=assays.MODEL
        if is_composed
        else "模拟分样、转移损失、过程空白和稀释。分离、消解、形态转化等化学处理仅为方案假设，未模拟其机理。",
    )
    if total_mass > 0:
        out["perRunG"] = round(total_mass, 6)
    return out


def with_steps(procedure, flow):
    """Include the exact same workflow in the approved manual and automatic SOP."""
    before = [STEPS[k] + "　" + flow["steps"][k] for k in ("sampling", "preservation", "pretreatment")]
    before += ["分样与用量　" + flow["allocation"], "过程质控　" + flow["steps"]["quality"]]
    after = ["复核与处置　" + flow["steps"]["reporting"], "模拟范围　" + flow["limits"]]
    return dict(
        sop=before + procedure["sop"][1:] + after,
        sequenceIndex=procedure["sequenceIndex"] + len(before) - 1,
        manual=procedure["manual"],
    )


def transfer(c, stage, index, channel):
    """Independent engineering assumptions, paired across comparisons, not measured recoveries."""
    if c.get("sampleModel") != "cp-sample/1":
        return None
    scale = noise_scale(c)
    rng = stream(c, stage, index, channel + ".processing")
    retained = 1 - abs(rng.gauss(0, 0.0006 * scale))
    blank = abs(rng.gauss(0, 0.00008 * scale))
    return dict(
        origin="SIMULATED",
        retainedFraction=retained,
        blankFraction=blank,
        spikeTiming="before" if c["spike"] else "none",
    )


def processed(value, span, process):
    if process is None:
        return value
    return value * process["retainedFraction"] + span * process["blankFraction"]
