"""One turn of proposal → machine comparison → selection → validation → judgment.

A caller can pause before any network turn. Numerical evidence is never supplied
by the model. Failures are retained, approvals belong to the desktop operator.
"""

from __future__ import annotations

from design_contract import (
    METHODS,
    candidate_list,
    configure,
    initial,
    parameters,
    parse_answer,
    prompt,
    require,
    string,
)
from instruments import prepare
from lineage import fingerprint
from measurement import campaign
from method_evaluation import evaluate, seeds
from planner import rank, settings
from protocol import ACTIONS, BRANCHES, PROFILES, UV, checked, plan
from review import diagnose, graph, impact

VERSION = "cp-designer/1"


def local(state):
    """Offline constrained planning. Kept explicitly separate from a language model."""
    if state["stage"] == "propose":
        intent = state["intent"]
        key = intent["profile"]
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
            review="请核对样品形态、基质分离前提和预计浓度。仅供模拟使用。",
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
    options = candidate_list(c, answer["candidates"], 1 if state["round"] > 1 else 2)
    streams = seeds(c, 3, "development")
    state["candidates"] = options
    state["records"] = []
    for spec in options:
        candidate = checked(c | spec["parameters"])
        record = evaluate(candidate, streams)
        key = candidate["profile"]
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
    trial = dict(config=c, design=d)
    summary = dict(ok=True, failures=[], action="", maxErrorPct=None)
    for phase in ("forecast", "prepare", "pre", "verify"):
        if phase == "prepare":
            prep = prepare(c, "pre")
            trial["prep"] = prep
            summary["prep"] = [
                {
                    k: r.get(k)
                    for k in ("label", "target", "actual", "volume", "use", "deviation", "unit")
                }
                for r in prep["rows"]
            ]
            if not prep["ok"]:
                summary.update(ok=False, failures=prep["errors"])
                break
            continue
        result = campaign(c, phase, trial.get("prep"))
        trial[phase] = result
        s = result["summary"]
        observations = [t for run in result["runs"] for t in run["observations"]]
        summary[phase] = dict(
            ok=s["ok"],
            n=s["n"],
            values=observations,
            rsd=[{"id": t["id"], "rsd": t.get("rsd")} for t in s["stats"]] if phase == "pre" else [],
            qcFailures=[q["name"] for run in result["runs"] for q in run["qc"] if not q["ok"]],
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
            if phase != "forecast":
                diagnostic = diagnose(c, result["runs"])
                result["diagnosis"] = diagnostic
                summary.update(action=diagnostic["action"], diagnosis=diagnostic["label"])
        if not summary["ok"]:
            break
    state.update(stage="judge", selection=answer, checks=summary, trial=trial)


def advance(state, answer):
    stage = state["stage"]
    mode = answer["decision"]
    state["events"].append(dict(stage=stage, round=state["round"], reply=answer))
    if mode == "hold":
        require(set(answer) == {"reason", "decision"}, "暂停只允许填写理由。")
        state.update(stage="hold", reason=answer["reason"])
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
            require(
                all(o not in state["candidates"] for o in answer["candidates"]), "修订必须更改实验条件。"
            )
        # A new random stream is required after a failed validation.
        state["base"]["seed"] = (state["base"]["seed"] + 104728) % 2000000000 + 1
        state["history"].append(
            {
                k: state.pop(k)
                for k in ("overview", "records", "selection", "trial", "checks")
                if k in state
            }
        )
        state["round"] = 2
        study(state, answer)
    elif stage == "select" and mode == "select":
        compute(state, answer)
    elif stage == "judge" and mode == "submit":
        require(set(answer) == {"decision", "reason", "review"}, "最终判断字段不符。")
        require(state["checks"]["ok"] and "verify" in state["trial"], "机器检查失败，不能提交批准。")
        string(answer["review"], "复核要点", 600)
        state["judgment"] = answer
        d = state["trial"]["design"]
        d["method"] = METHODS[state["trial"]["config"]["profile"]]
        d["strategy"] = state["proposal"]["strategy"]
        d["executionOptions"] = ["manual", "auto"]
        manual = plan(state["trial"]["config"] | dict(prepMode="manual", titMode="manual"))
        d["manualVariant"] = {k: manual[k] for k in ("sop", "sequenceIndex")}
        state["stage"] = "ready"
    else:
        raise ValueError("模型决策不适用于当前阶段，已停止。")


def turn(req):
    state = req.get("state")
    if not state:
        c, intent = initial(req["config"])
        state = dict(
            version=VERSION,
            base=c,
            intent=intent,
            stage="propose",
            round=1,
            history=[],
            events=[],
            mode=req["mode"],
            engine=fingerprint()["digest"],
            evidence=req.get("evidence", []),
        )
    else:
        require(
            state["version"] == VERSION and state["engine"] == fingerprint()["digest"],
            "设计引擎已变更，请重新发起。",
        )
        if state["stage"] == "inventory":
            with_stock(state, req.get("inventory"))
        else:
            advance(state, parse_answer(req["answer"]))
    while state["stage"] in ("propose", "select", "judge"):
        if state["mode"] == "llm":
            return {"state": state, "messages": prompt(state)}
        require(state["mode"] == "local", "设计模式无效。")
        advance(state, parse_answer(local(state)))
    return {"state": state}
