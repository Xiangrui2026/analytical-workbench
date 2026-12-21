"""One turn of proposal → machine comparison → selection → validation → judgment.

A caller can pause before any network turn. Numerical evidence is never supplied
by the model. Failures are retained, approvals belong to the desktop operator.
"""

from __future__ import annotations

import assay_design
import assays
from design_contract import (
    METHODS,
    candidate_list,
    canonical_answer,
    configure,
    initial,
    normalize_candidate,
    parameters,
    parse_answer,
    prompt,
    require,
    string,
)
from instruments import prepare
from lineage import fingerprint
from measurement import campaign, challenge
from method_evaluation import evaluate, experiment, seeds
from planner import rank, settings
from protocol import ACTIONS, BRANCHES, PROFILES, UV, channels, checked, plan
from review import diagnose, graph, impact
from sample_path import path, with_steps

VERSION = "cp-designer/3"


def local(state):
    """Offline constrained planning. Kept explicitly separate from a language model."""
    if state["stage"] == "propose":
        intent = state["intent"]
        key = intent["profile"]
        if key == assays.PROFILE:
            return assay_design.offline(state)
        if not key:
            return dict(decision="hold", reason=" ".join(intent["questions"]))
        active = BRANCHES[key]
        c = state["base"] | {"profile": key}
        proposals = []
        seen = set()
        for name, patch, _ in settings(c):
            fields = {k: (c | patch)[k] for k in parameters(key)}
            if tuple(fields.values()) in seen:
                continue
            seen.add(tuple(fields.values()))
            proposals.append(dict(name=name, parameters=fields))
            if len(proposals) == 4:
                break
        if len(proposals) < 2:
            proposals.append(dict(name="改变光程", parameters={"path": 8 if c["path"] != 8 else 12}))
        if key == "copper":
            proposals = proposals[:3] + [
                dict(
                    name="已分离 Cu(II) · EDTA 滴定",
                    parameters={"profile": "copper_tit", "cuEdta": c["cuEdta"]},
                )
            ]
        optical = any(k in UV for k in active)
        return dict(
            decision="propose",
            profile=key,
            goal=intent["goal"],
            candidates=proposals,
            reason="按需求匹配 "
            + PROFILES[key]["name"]
            + "，保持快检和确认分工，比较样量、偏差及耗时。",
            strategy=dict(
                qualitative="与试剂空白及阴性基质对照比较，核对响应方向和特征区间。",
                screening="手机同图标定并分档，临界或反光复测。"
                if optical
                else "试纸或色阶初筛，临界与阳性转独立确认。",
                quantitative=(
                    "光度法与已分离铜的络合滴定并列评估"
                    if key == "copper"
                    else PROFILES[key]["instruments"]
                )
                + "，独立参考液核查，按分样量回算。",
                interference="核对基质、加标与共存组分。失控时不发布浓度。",
                confirmation="三份预实验与三个独立参考水平，按预先规定的判据确认。",
            ),
        )
    if state["stage"] == "select":
        index = state["preferred"]
        if index < 0:
            return dict(decision="hold", reason="无候选同时满足质控、量程和模拟库存条件。请检查比较表。")
        row = state["overview"][index]
        return dict(
            decision="select",
            index=index,
            reason=f"按偏好选择非支配候选 {row['name']}。最差偏差 {row['worst']:.3g}%，原样 {row['volume']:.3g} mL。",
        )
    checks = state["checks"]
    if checks["ok"]:
        return dict(
            decision="submit",
            reason=f"三个参考水平最大绝对相对偏差 {checks['maxErrorPct']:.3g}%，仿真及全部核查通过。",
            review=assays.MODEL
            if state["base"]["profile"] == assays.PROFILE
            else "请核对样品形态、基质分离前提和预计浓度。仅供模拟使用。",
        )
    action = checks["action"]
    if action and state["round"] == 1:
        candidate = state["candidates"][state["selection"]["index"]]
        return dict(
            decision="revise",
            action=action,
            reason="诊断后补做 " + ACTIONS[action],
            candidates=[candidate],
        )
    return dict(decision="hold", reason="机器检查未通过。" + "，".join(checks["failures"][:4]))


def study(state, answer):
    c = state["base"]
    options = candidate_list(
        c, answer["candidates"], 1 if state["round"] > 1 else 2, state.setdefault("notices", [])
    )
    streams = seeds(c, 3, "development")
    state["candidates"] = options
    state["records"] = []
    for spec in options:
        candidate = checked(c | spec["parameters"])
        record = evaluate(candidate, streams)
        key = candidate["profile"]
        if key == assays.PROFILE:
            record.update(
                method=assays.method(candidate),
                technique=assays.technique(candidate),
                scope=assays.names(candidate),
            )
        else:
            record.update(
                method=METHODS[key], technique=PROFILES[key]["instruments"], scope=PROFILES[key]["scope"]
            )
        if key == "copper_tit":
            record["scope"] = "仅限已分离、无其他络合金属的 Cu(II) 模拟水样，不能解释为原水总铜。"
        state["records"].append(record)
    state["stage"] = "inventory"


def with_stock(state, availability):
    records = state["records"]
    require(type(availability) is list and len(availability) == len(records), "缺少当前候选库存核查。")
    for row, items in zip(records, availability, strict=True):
        require([i["sku"] for i in items] == [i["sku"] for i in row["required"]], "库存信息不对应。")
        row["inventory"] = items
        for item in items:
            if not item["ok"]:
                row["errors"].append(item["name"] + " 模拟库存不足")
                row["eligible"] = False
    state["preferred"] = rank(records, state["base"]["goal"])
    state["overview"] = [
        dict(
            index=i,
            **state["candidates"][i],
            **{k: v for k, v in row.items() if k not in ("required", "rows", "inventory", "trials")},
        )
        for i, row in enumerate(records)
    ]
    state["stage"] = "select"


def compute(state, answer):
    require(set(answer) == {"decision", "index", "reason"}, "选择阶段只能返回编号与理由。")
    i = answer["index"]
    require(
        type(i) is int and 0 <= i < len(state["records"]) and state["records"][i]["eligible"],
        "拒绝选择不存在或未通过检查的候选。",
    )
    c = checked(state["base"] | state["candidates"][i]["parameters"])
    edges = graph(c)
    d = plan(c) | dict(edges=edges, impact={k: impact(edges, k) for k, _ in edges}, engine=fingerprint())
    require(d["ok"], "方案未通过本地量程检查。")
    d["method"] = assays.method(c) if c["profile"] == assays.PROFILE else METHODS[c["profile"]]
    d["strategy"] = state["proposal"]["strategy"]
    d["executionOptions"] = ["manual", "auto"]
    flow = path(c, state["proposal"], state["candidates"][i])
    d["samplePath"] = flow
    require(abs(flow["perRunMl"] * (c["n"] + 3) - d["volume"]) < 0.001, "分样用量核算不一致。")
    for mode in ("manual", "auto"):
        variant = plan(c | dict(prepMode=mode, titMode=mode, uvMode=mode))
        d[mode + "Variant"] = with_steps(variant, flow)
    d.update(d["autoVariant"])
    trial = dict(config=c, design=d)
    state.update(
        stage="pilot",
        selection=answer,
        checks=dict(ok=True, failures=[], action="", maxErrorPct=None),
        trial=trial,
    )
    # Complete forecast and enforce its limits before any preparation or pilot.
    measure_stage(state, "forecast")
    if state.get("autonomous") and state["stage"] == "pilot":
        independent_study(state)
        if state["checks"]["ok"]:
            pilot_step(state, {"pilotMode": "auto"})
        else:
            state["stage"] = "judge"


def independent_study(state):
    """Retest all candidates on a separate random stream, including inexpensive screening."""
    # Apply each candidate to the original defaults, never the winning patch.
    c = state["base"]
    if c["profile"] == "copper_tit":
        c = c | {"profile": "copper"}
    candidates = {f"candidate{i}": opt for i, opt in enumerate(state["candidates"])}
    methods = list(candidates)
    if any(k in UV for k in channels(c)):
        methods += ["log", "visual"]
    n = state["proposal"].get("evaluationRepeats", 4)
    study = experiment(c, methods, n, candidates)
    winner = state["selection"]["index"]
    study["selected"] = f"candidate{winner}"
    study["automatic"] = True
    state["trial"]["study"] = study
    summary = []
    for row in study["rows"]:
        compact = {k: row[k] for k in ("id", "name", "eligible", "screen", "errors") if k in row}
        compact["stats"] = [
            {k: v for k, v in stat.items() if k not in ("readings", "series")} for stat in row["stats"]
        ]
        summary.append(compact)
    checks = state["checks"]
    checks["evaluation"] = dict(n=n, methods=summary, selected=study["selected"])
    if not study["rows"][winner]["eligible"]:
        checks.update(ok=False, failures=["已选条件未通过独立方法评价，检查评价记录并修订。"])


def measure_stage(state, phase, manuals=None):
    trial, summary = state["trial"], state["checks"]
    c = trial["config"]
    result = campaign(c, phase, trial.get("prep"), manuals)
    trial[phase] = result
    s = result["summary"]
    observations = [t for run in result["runs"] for t in run["observations"]]
    metrics = [q for run in result["runs"] for q in run["qc"]]
    summary[phase] = dict(
        ok=s["ok"],
        n=s["n"],
        values=observations,
        rsd=[{"id": t["id"], "rsd": t.get("rsd")} for t in s["stats"]] if phase == "pre" else [],
        qcFailures=[q["name"] for q in metrics if not q["ok"]],
        controls={
            kind: [q["value"] for q in metrics if q["kind"] == kind]
            for kind in ("refPct", "recPct", "blank", "processBlank")
        },
    )
    if phase in ("forecast", "verify"):
        error = max(
            (abs(t["errorPct"]) for t in observations if t.get("errorPct") is not None), default=None
        )
        summary[phase]["maxErrorPct"] = error
        if phase == "verify":
            summary["maxErrorPct"] = error
        if error is None or error > c["tolerance"]:
            summary.update(ok=False, failures=["模拟偏差超过预设容差或缺失"])
    if not s["ok"]:
        summary.update(
            ok=False, failures=summary["failures"] + s["failures"] + summary[phase]["qcFailures"]
        )
        if phase != "forecast" and state.get("pilotMode") != "manual":
            diagnostic = diagnose(c, result["runs"])
            result["diagnosis"] = diagnostic
            summary.update(action=diagnostic["action"], diagnosis=diagnostic["label"])
    if not summary["ok"] or phase == "verify":
        state["stage"] = "judge"


def pilot_step(state, req):
    """Only the simulator policy or an explicit desktop choice can start a pilot."""
    trial = state["trial"]
    c = trial["config"]
    step = state["stage"]
    require("answer" not in req, "不能用模型响应代替预实验。")
    if req.get("pilotMode") == "reselect":
        require(
            step == "manualPrep" and "prep" not in trial and "readings" not in req,
            "已经提交的预实验记录不可改换方式。",
        )
        c.update(prepMode="auto", titMode="auto", uvMode="auto")
        d = trial["design"]
        d.update(d["autoVariant"])
        d.pop("referenceLevels", None)
        state.pop("pilotMode", None)
        state["stage"] = "pilot"
        return
    if step == "pilot":
        mode = req.get("pilotMode")
        require(mode in ("manual", "auto"), "请先选择人工 SOP 或自动预实验。")
        state["pilotMode"] = mode
        c.update(prepMode=mode, titMode=mode, uvMode=mode)
        d = trial["design"]
        d.update(d[mode + "Variant"])
        state["stage"] = "manualPrep"
        if mode == "manual":
            d["referenceLevels"] = [
                {k: challenge(c, "verify", i)[k] / c["dilution"] for k in channels(c) if k in UV}
                for i in range(3)
            ]
            return
    manual = state["pilotMode"] == "manual"
    inputs = req.get("readings")
    if manual:
        require(bool(inputs), "缺少当前步骤的人工记录。")
    else:
        require(inputs is None, "自动预实验不接收人工读数。")
    if state["stage"] == "manualPrep":
        prep = prepare(c, "pre", inputs if manual else None)
        trial["prep"] = prep
        state["checks"]["prep"] = [
            {k: r.get(k) for k in ("label", "target", "actual", "volume", "use", "deviation", "unit")}
            for r in prep["rows"]
        ]
        if not prep["ok"]:
            if manual:
                raise ValueError("配液未通过，请核对原始记录。" + "；".join(prep["errors"][:4]))
            state["checks"].update(ok=False, failures=prep["errors"])
            state["stage"] = "judge"
            return
        state["stage"] = "manualPre"
        if manual:
            return
    if state["stage"] == "manualPre":
        measure_stage(state, "pre", inputs)
        if state["stage"] == "judge":
            return
        state["stage"] = "manualVerify"
        if manual:
            return
    if state["stage"] == "manualVerify":
        measure_stage(state, "verify", inputs)


def advance(state, answer):
    stage = state["stage"]
    answer = canonical_answer(answer, state)
    mode = answer["decision"]
    state["events"].append(dict(stage=stage, round=state["round"], reply=answer))
    if mode == "hold":
        require(set(answer) == {"reason", "decision"}, "暂停只允许填写理由。")
        state.update(stage="hold", reason=answer["reason"])
    elif stage == "propose" and mode == "concept" and state["intent"]["profile"] == assays.PROFILE:
        require(
            set(answer) == {"decision", "reason", "plan"}, "构想只需说明依据和方案，不接收观测数据。"
        )
        state.update(
            stage="hold", reason=answer["reason"], concept=string(answer["plan"], "研究方案", 4000)
        )
    elif stage == "propose" and mode == "propose":
        state["base"] = configure(state["base"], state["intent"], answer)
        state["proposal"] = answer
        study(state, answer)
    elif mode == "revise" and stage in ("select", "judge"):
        require(
            state["round"] == 1 and set(answer) == {"decision", "candidates", "reason", "action"},
            "最多允许一次受控修订。",
        )
        action = answer["action"]
        require(
            action == "" or (action in ACTIONS and action == state.get("checks", {}).get("action")),
            "纠正措施缺少独立诊断支持。",
        )
        if action:
            state["base"]["actions"] = list(dict.fromkeys([*state["base"]["actions"], action]))
        else:
            previous = {
                normalize_candidate(state["base"], v, i)[1] for i, v in enumerate(state["candidates"], 1)
            }
            proposed = candidate_list(state["base"], answer["candidates"], 1)
            changed = {normalize_candidate(state["base"], v, i)[1] for i, v in enumerate(proposed, 1)}
            require(bool(changed - previous), "修订必须更改实验条件，不能只改名称或重新抽样。")
        # A new random stream is required after a failed validation.
        state["base"]["seed"] = (state["base"]["seed"] + 104728) % 2000000000 + 1
        state["history"].append(
            {
                k: state.pop(k)
                for k in ("overview", "records", "selection", "trial", "checks", "pilotMode")
                if k in state
            }
        )
        state.pop("pilotMode", None)
        state["round"] = 2
        study(state, answer)
    elif stage == "select" and mode == "select":
        compute(state, answer)
    elif stage == "judge" and mode == "submit":
        require(set(answer) == {"decision", "reason", "review"}, "最终判断字段不符。")
        require(state["checks"]["ok"] and "verify" in state["trial"], "机器检查失败，不能提交批准。")
        string(answer["review"], "复核要点", 600)
        state["judgment"] = answer
        state["stage"] = "ready"
    else:
        raise ValueError("模型决策不适用于当前阶段，已停止。")


def turn(req):
    state = req.get("state")
    if not state:
        c, intent = initial(req["config"])
        autonomous = req.get("autonomous") is True
        if autonomous or intent["profile"] == assays.PROFILE:
            c["sampleModel"] = "cp-sample/1"
        state = dict(
            autonomous=autonomous,
            version=VERSION,
            designProtocol=4,
            base=c,
            intent=intent,
            stage="propose",
            round=1,
            history=[],
            events=[],
            mode=req["mode"],
            engine=fingerprint()["digest"],
            evidence=[
                e
                for e in req.get("evidence", [])
                if not e.get("id", "").startswith("M")
                or ((e.get("id") in ("M24", "M25")) == (intent["profile"] == assays.PROFILE))
            ],
            retrieval=req.get("retrieval", {}),
        )
    else:
        require(
            state["version"] == VERSION and state["engine"] == fingerprint()["digest"],
            "设计引擎已变更，请重新发起。",
        )
        if state["stage"] == "inventory":
            with_stock(state, req.get("inventory"))
        elif state["stage"] in ("pilot", "manualPrep", "manualPre", "manualVerify"):
            pilot_step(state, req)
        else:
            advance(state, parse_answer(req.get("answer")))
    while state["stage"] in ("propose", "select", "judge"):
        if state["mode"] == "llm":
            return {"state": state, "messages": prompt(state)}
        require(state["mode"] == "local", "设计模式无效。")
        advance(state, parse_answer(local(state)))
    return {"state": state}
