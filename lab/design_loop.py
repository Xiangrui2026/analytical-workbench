"""One turn of proposal → machine comparison → selection → validation → judgment.

A caller can pause before any network turn. Numerical evidence is never supplied
by the model. Failures are retained, approvals belong to the desktop operator.
"""

from __future__ import annotations

import assay_design
import assays
import sop_guide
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
from protocol import ACTIONS, BRANCHES, PROFILES, UV, channels, checked, execution_modes, plan
from review import diagnose, graph, impact
from sample_path import path, with_steps

VERSION = "cp-designer/3"
MAX_AUTO_ROUNDS = 8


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
    if action and state["round"] < MAX_AUTO_ROUNDS and action not in state["base"].get("actions", []):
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


STATUS_LABELS = {
    "untested": "未做预实验 · 不可复用",
    "photo_pending": "待上传照片验证 · 暂不可复用",
    "verified": "已验证 · 可复用",
    "failed": "验证未通过 · 不可复用",
}


def _init_candidate_status(state):
    statuses = []
    for spec, rec in zip(state.get("candidates", []), state.get("records", []), strict=False):
        if not rec.get("eligible"):
            statuses.append("failed")
            continue
        c_i = checked(state["base"] | spec["parameters"])
        statuses.append("photo_pending" if execution_modes(c_i)["colorimetricRequiresPhoto"] else "untested")
    state["candidateStatus"] = statuses
    state["verifiedSnapshots"] = {}


def _record_candidate_outcome(state, idx, ok, c, d, max_err=None, rsd_pct=None, minutes=None):
    statuses = state.setdefault("candidateStatus", ["untested"] * len(state.get("candidates", [])))
    if not (0 <= idx < len(statuses)):
        return
    statuses[idx] = "verified" if ok else "failed"
    if ok:
        snaps = state.setdefault("verifiedSnapshots", {})
        compact_design = {k: v for k, v in d.items() if k != "verifiedMethods"}
        snaps[str(idx)] = dict(
            config=c,
            design=compact_design,
            maxErrorPct=round(max_err, 4) if max_err is not None else None,
            rsdPct=round(rsd_pct, 4) if rsd_pct is not None else None,
            volume=d.get("volume"),
            minutes=round(minutes, 2) if minutes is not None else None,
        )


def _sync_verified_methods(state):
    cands = state.get("candidates") or []
    recs = state.get("records") or []
    if not cands:
        return
    statuses = state.get("candidateStatus")
    if not isinstance(statuses, list) or len(statuses) != len(cands):
        _init_candidate_status(state)
        statuses = state["candidateStatus"]
    snaps = state.get("verifiedSnapshots") or {}
    items = []
    for i, spec in enumerate(cands):
        rec = recs[i] if i < len(recs) else {}
        st_code = statuses[i]
        snap = snaps.get(str(i))
        reusable = st_code == "verified" and isinstance(snap, dict)
        c_i = snap["config"] if snap else checked(state["base"] | spec["parameters"])
        em_i = execution_modes(c_i)
        if st_code == "verified":
            reason = "已通过预实验与 3 水平独立验证，可直接复用。"
        elif st_code == "photo_pending":
            reason = "手机比色方案需先上传并分析实拍照片后才可复用。"
        elif st_code == "failed":
            errs = rec.get("errors") or []
            reason = "；".join(errs[:2]) if errs else "预实验或独立验证未通过质控，不可复用。"
        else:
            reason = "尚未执行预实验与独立验证，暂不可复用。"
        entry = dict(
            index=i,
            name=spec["name"],
            method=rec.get("method") or (assays.method(c_i) if c_i["profile"] == assays.PROFILE else METHODS[c_i["profile"]]),
            technique=rec.get("technique") or "",
            status=st_code,
            statusZh=STATUS_LABELS.get(st_code, st_code),
            reusable=reusable,
            reason=reason,
            maxErrorPct=snap.get("maxErrorPct") if snap else rec.get("worst"),
            rsdPct=snap.get("rsdPct") if snap else None,
            volume=snap.get("volume") if snap else rec.get("volume"),
            minutes=snap.get("minutes") if snap else (round(rec["time"] / 60.0, 2) if rec.get("time") else None),
            hasColorimetric=em_i["hasColorimetric"],
        )
        if reusable:
            entry["config"] = snap["config"]
            entry["design"] = snap["design"]
        items.append(entry)
    state["verifiedMethods"] = items
    if isinstance(state.get("trial"), dict) and isinstance(state["trial"].get("design"), dict):
        state["trial"]["design"]["verifiedMethods"] = items


def pilot_all_candidates(state):
    """Run pilot + 3-level verify on ALL eligible non-photo candidates so all verified ones are reusable."""
    require(state["stage"] == "pilot", "仅在预实验选择阶段可执行全部候选预实验。")
    if len(state.get("candidateStatus", [])) != len(state.get("candidates", [])):
        _init_candidate_status(state)
    verified_indices = []
    for i, (spec, rec) in enumerate(zip(state["candidates"], state["records"], strict=True)):
        if not rec.get("eligible"):
            state["candidateStatus"][i] = "failed"
            continue
        c_i = checked(state["base"] | spec["parameters"])
        if execution_modes(c_i)["colorimetricRequiresPhoto"]:
            state["candidateStatus"][i] = "photo_pending"
            continue
        edges = graph(c_i)
        d_i = plan(c_i) | dict(edges=edges, impact={k: impact(edges, k) for k, _ in edges}, engine=fingerprint())
        d_i["method"] = assays.method(c_i) if c_i["profile"] == assays.PROFILE else METHODS[c_i["profile"]]
        d_i["strategy"] = state["proposal"]["strategy"]
        if state["proposal"].get("manualSopGuide"):
            d_i["beginnerSopGuide"] = sop_guide.build_beginner_sop_guide(c_i, d_i, state["proposal"]["manualSopGuide"])
        flow = path(c_i, state["proposal"], spec)
        d_i["samplePath"] = flow
        for mode in ("manual", "auto"):
            d_i[mode + "Variant"] = with_steps(plan(c_i | dict(prepMode=mode, titMode=mode, uvMode=mode)), flow)
        d_i.update(d_i["autoVariant"])
        prep_i = prepare(c_i, "pre")
        if not prep_i["ok"]:
            _record_candidate_outcome(state, i, False, c_i, d_i)
            continue
        pre_i = campaign(c_i, "pre", prep_i)
        ver_i = campaign(c_i, "verify", prep_i)
        ver_obs = [t for run in ver_i["runs"] for t in run["observations"]]
        max_err = max((abs(t["errorPct"]) for t in ver_obs if t.get("errorPct") is not None), default=None)
        rsds = [s["rsd"] for s in pre_i["summary"]["stats"] if s.get("rsd") is not None]
        max_rsd = max(rsds) if rsds else 0.0
        ok = (
            pre_i["summary"]["ok"]
            and ver_i["summary"]["ok"]
            and max_err is not None
            and max_err <= c_i["tolerance"]
        )
        est_min = (rec.get("time") or 90.0) / 60.0
        _record_candidate_outcome(state, i, ok, c_i, d_i, max_err=max_err, rsd_pct=max_rsd, minutes=est_min)
        if ok:
            verified_indices.append(i)
    active = state["selection"]["index"]
    if active not in verified_indices and verified_indices:
        active = verified_indices[0]
        compute(
            state,
            dict(
                decision="select",
                index=active,
                reason=f"全部候选预实验完成，选定已验证方案 {state['candidates'][active]['name']}。",
                by=state["selection"].get("by", "ai"),
            ),
            run_autonomous=False,
        )
    if active in verified_indices:
        pilot_step(state, {"pilotMode": "auto"})
    else:
        state["checks"].update(ok=False, failures=["全部候选均未通过预实验或需要上传比色照片。"])
        state["stage"] = "judge"


def recommend_routine(methods, goal="balanced", sample_ml=None, sample_note="", store_path=None):
    """Recommend the best VERIFIED reusable method for new routine batch conditions & sampleNote."""
    import re

    note = str(sample_note or "").strip()
    vector_ctx = None
    if store_path:
        import vector_store

        m_names = " ".join(str(m.get("name", "")) for m in (methods or []) if isinstance(m, dict))
        q_str = f"{note} {m_names}".strip()
        vector_ctx = dict(
            userStandards=vector_store.search(q_str, collection="user_standards", top_k=3, store_path=store_path)["hits"],
            iterationLessons=vector_store.search(q_str, collection="iteration_lessons", top_k=3, store_path=store_path)["hits"],
            onlineLiterature=vector_store.search(q_str, collection="online_literature", top_k=3, store_path=store_path)["hits"],
        )
    warnings = []
    needs_new = False
    prefer_titration = False
    effective_goal = str(goal or "balanced").lower()
    if note:
        if re.search(r"浑浊|混浊|沉淀|悬浮|颜色深|深色|有色|色度高", note):
            prefer_titration = True
            warnings.append(
                "新样品存在浑浊/沉淀或深色本底：建议先离心过滤并核查样品空白；若已验证滴定法，优先选用抗色度干扰更强的滴定法。"
            )
        if re.search(r"急|加急|快检|快速|筛查|初筛|现场", note):
            effective_goal = "fast"
            warnings.append("检测到快速/初筛诉求，已自动切换为「快速优先」推荐。")
        elif re.search(r"高精度|极高精度|仲裁|精密|准确度高", note):
            effective_goal = "precise"
            warnings.append("检测到高精度/仲裁诉求，已自动切换为「精密优先」推荐。")
        if re.search(r"换基质|更换基质|不同基质|固体改液体|液体改固体|超出范围|超量程|浓度翻倍|高十倍|低十倍", note):
            needs_new = True
            warnings.append(
                "检测到基质变化、形态改变或明显超量程风险：建议「派生新设计」重新验证，切勿直接套用原校准范围。"
            )

    if not isinstance(methods, list) or not methods:
        return dict(
            ok=False,
            recommendedIndex=-1,
            name="",
            method="",
            reasonZh="当前方案未包含候选方法列表。",
            differenceWarnings=warnings,
            needsNewVersion=needs_new,
            scores=[],
        )
    verified = [m for m in methods if isinstance(m, dict) and m.get("reusable") is True and m.get("status") == "verified"]
    if not verified:
        return dict(
            ok=False,
            recommendedIndex=-1,
            name="",
            method="",
            reasonZh="当前没有已完成预实验验证的可复用方法，未验证候选不可直接复用。",
            differenceWarnings=warnings,
            needsNewVersion=needs_new,
            scores=[],
        )
    scores = []
    feasible = []
    for m in verified:
        vol = float(m.get("volume") or 0.0)
        ok_vol = True if (sample_ml is None or sample_ml <= 0 or vol <= float(sample_ml)) else False
        err = float(m.get("maxErrorPct") if m.get("maxErrorPct") is not None else 99.0)
        rsd = float(m.get("rsdPct") if m.get("rsdPct") is not None else 99.0)
        mins = float(m.get("minutes") if m.get("minutes") is not None else 10.0)
        meth = str(m.get("method", ""))
        tech = str(m.get("technique", ""))
        is_tit = any(code in meth for code in ("M25", "M03", "M04", "M05", "M23")) or ("滴定" in tech)
        row = dict(
            index=m["index"],
            name=m["name"],
            method=meth,
            feasible=ok_vol,
            maxErrorPct=err,
            rsdPct=rsd,
            minutes=mins,
            volume=vol,
            isTitration=is_tit,
        )
        scores.append(row)
        if ok_vol:
            feasible.append(row)
    if not feasible:
        min_v = min(s["volume"] for s in scores)
        return dict(
            ok=False,
            recommendedIndex=-1,
            name="",
            method="",
            reasonZh=f"当前可用样量 {sample_ml:g} mL 不足（已验证方法最少需样 {min_v:g} mL）。请增加样量或派生新设计。",
            differenceWarnings=warnings,
            needsNewVersion=True,
            scores=scores,
        )
    pool = feasible
    if prefer_titration:
        tit_pool = [r for r in feasible if r["isTitration"]]
        if tit_pool:
            pool = tit_pool
    if effective_goal == "precise":
        best = min(pool, key=lambda r: (r["maxErrorPct"], r["rsdPct"], r["minutes"], r["volume"]))
        pref_zh = "精密优先"
    elif effective_goal == "fast":
        best = min(pool, key=lambda r: (r["minutes"], r["volume"], r["maxErrorPct"]))
        pref_zh = "快速优先"
    else:
        axes = ("maxErrorPct", "minutes", "volume")
        lo = {k: min(r[k] for r in pool) for k in axes}
        span = {k: (max(r[k] for r in pool) - lo[k]) or 1.0 for k in axes}
        best = min(
            pool,
            key=lambda r: (max((r[k] - lo[k]) / span[k] for k in axes), r["maxErrorPct"]),
        )
        pref_zh = "综合均衡"
    vol_note = f"与可用样量 {sample_ml:g} mL" if (sample_ml is not None and sample_ml > 0) else ""
    reason = (
        f"按「{pref_zh}」{vol_note}，从 {len(feasible)} 套已验证可复用方法中推荐「{best['name']}」"
        f"（{best['method']}，验证最大偏差 {best['maxErrorPct']:.3g}%，耗时 {best['minutes']:.2g} min，需样 {best['volume']:.4g}）。"
    )
    if needs_new:
        reason += " 注意：样品情况存在超出原适用范围风险，建议派生新设计。"
    return dict(
        ok=True,
        recommendedIndex=best["index"],
        name=best["name"],
        method=best["method"],
        reasonZh=reason,
        differenceWarnings=warnings,
        needsNewVersion=needs_new,
        scores=scores,
        **({"vectorContext": vector_ctx} if vector_ctx is not None else {}),
    )


def with_stock(state, availability):
    records = state["records"]
    require(type(availability) is list and len(availability) == len(records), "缺少当前候选库存核查。")
    stock_shortages = []
    for i, (row, items) in enumerate(zip(records, availability, strict=True)):
        require([item["sku"] for item in items] == [item["sku"] for item in row["required"]], "库存信息不对应。")
        row["inventory"] = items
        missing = [item["name"] for item in items if not item["ok"]]
        chem_ok = bool(row["eligible"])
        row["chemicallyValid"] = chem_ok
        row["shortages"] = missing
        for item in items:
            if not item["ok"]:
                row["errors"].append(item["name"] + " 模拟库存不足")
                row["eligible"] = False
        if chem_ok and missing:
            stock_shortages.append(
                dict(
                    index=i,
                    name=state["candidates"][i].get("name", f"候选 {i + 1}"),
                    method=row.get("method", ""),
                    missing=missing,
                    note=f"方案科学可行，但缺少试剂：{'、'.join(missing)}。补齐库存后即可直接启用（未丢弃）。",
                )
            )
    state["stockShortageRecommendations"] = stock_shortages
    state["preferred"] = rank(records, state["base"]["goal"])
    state["overview"] = [
        dict(
            index=i,
            **state["candidates"][i],
            **{k: v for k, v in row.items() if k not in ("required", "rows", "inventory", "trials")},
        )
        for i, row in enumerate(records)
    ]
    _init_candidate_status(state)
    state["stage"] = "select"


def compute(state, answer, run_autonomous=True):
    missing = sorted({"decision", "index", "reason"} - set(answer))
    require(not missing, f"select 阶段缺少必需字段：{', '.join(missing)}。")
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
    if state["proposal"].get("manualSopGuide"):
        d["beginnerSopGuide"] = sop_guide.build_beginner_sop_guide(c, d, state["proposal"]["manualSopGuide"])
    d["executionOptions"] = ["manual", "auto"]
    flow = path(c, state["proposal"], state["candidates"][i])
    d["samplePath"] = flow
    require(abs(flow["perRunMl"] * (c["n"] + 3) - d["volume"]) < 0.001, "分样用量核算不一致。")
    for mode in ("manual", "auto"):
        variant = plan(c | dict(prepMode=mode, titMode=mode, uvMode=mode))
        d[mode + "Variant"] = with_steps(variant, flow)
    d.update(d["autoVariant"])
    trial = dict(config=c, design=d)
    sel = dict(answer)
    sel.setdefault("by", "ai")
    state.setdefault("aiPreferredIndex", i)
    state.update(
        stage="pilot",
        selection=sel,
        checks=dict(ok=True, failures=[], action="", maxErrorPct=None),
        trial=trial,
    )
    # Complete forecast and enforce its limits before any preparation or pilot.
    measure_stage(state, "forecast")
    if run_autonomous and state.get("autonomous") and state["stage"] == "pilot":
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
        if not summary["ok"] and phase in ("pre", "verify"):
            fails = list(dict.fromkeys(summary["failures"]))
            diag_txt = summary.get("diagnosis") or ""
            err_txt = (
                f"最大偏差 {summary['maxErrorPct']:.3g}%"
                if summary.get("maxErrorPct") is not None
                else ""
            )
            detail = "；".join(x for x in (err_txt, "、".join(fails[:4]), diag_txt) if x) or "预实验或独立验证未通过质控"
            state["lastFailureFeedback"] = dict(
                phase=phase,
                round=state["round"],
                failures=fails[:6],
                diagnosis=diag_txt,
                action=summary.get("action", ""),
                maxErrorPct=summary.get("maxErrorPct"),
                detail=detail,
            )
            if state.get("storePath"):
                import vector_store

                vector_store.archive_run(
                    dict(
                        title=f"预实验失败经验 · {c.get('name', c.get('profile', ''))}",
                        stage=phase,
                        method=trial.get("design", {}).get("method", c.get("profile", "")),
                        matrix=c.get("matrix", ""),
                        issue=detail,
                        origin="MANUAL_UNVERIFIED" if manuals is not None else "SIMULATED",
                    ),
                    store_path=state["storePath"],
                )
            is_manual = (
                c.get("prepMode") == "manual"
                or c.get("titMode") == "manual"
                or manuals is not None
                or state.get("pilotMode") in ("manual", "mixed")
            )
            if is_manual:
                state["manualPilotFailed"] = True
                state["failureReason"] = detail
                state["failureNextHint"] = "本轮含手动步骤的预实验/验证未通过，系统已记录失败数据。请返回第 1 步点击「带失败数据重新设计并再次预实验」。"
            else:
                state.pop("manualPilotFailed", None)
        if phase in ("pre", "verify") and "selection" in state and "design" in trial:
            idx = state["selection"]["index"]
            pre_stats = trial.get("pre", {}).get("summary", {}).get("stats", [])
            rsds = [item["rsd"] for item in pre_stats if item.get("rsd") is not None]
            max_rsd = max(rsds) if rsds else 0.0
            rec_time = (
                state["records"][idx].get("time")
                if idx < len(state.get("records", []))
                else None
            )
            _record_candidate_outcome(
                state,
                idx,
                summary["ok"] and phase == "verify",
                c,
                trial["design"],
                max_err=summary.get("maxErrorPct"),
                rsd_pct=max_rsd,
                minutes=(rec_time / 60.0) if rec_time else None,
            )
        state["stage"] = "judge"


def pilot_step(state, req):
    """Only the simulator policy or an explicit desktop choice can start a pilot.

    Supports decoupled prepMode ('auto'|'manual'), titrationMode ('auto'|'manual'),
    and uvVisMode ('instrument_sim', always simulated instrument), plus legacy
    pilotMode ('auto'|'manual'|'reselect') for 0.7 backward compatibility.
    """
    trial = state["trial"]
    c = trial["config"]
    step = state["stage"]
    require("answer" not in req, "不能用模型响应代替预实验。")
    if req.get("pilotMode") == "reselect":
        can_reselect = (step == "manualPrep" and "prep" not in trial) or (
            step == "manualPre" and c["prepMode"] == "auto" and "pre" not in trial
        )
        require(
            can_reselect and "readings" not in req,
            "已经提交的预实验记录不可改换方式。",
        )
        c.update(prepMode="auto", titMode="auto", uvMode="auto")
        trial.pop("prep", None)
        state.get("checks", {}).pop("prep", None)
        d = trial["design"]
        d.update(d["autoVariant"])
        d["executionModes"] = execution_modes(c)
        d.pop("referenceLevels", None)
        state.pop("pilotMode", None)
        state["executionModes"] = execution_modes(c)
        state["stage"] = "pilot"
        return
    if step == "pilot":
        em0 = execution_modes(c)
        if em0["colorimetricRequiresPhoto"]:
            photo_res = req.get("photoResult")
            if isinstance(photo_res, dict) and photo_res:
                origin = photo_res.get("origin") or "PHOTO_IMPORTED"
                trial["photoResult"] = photo_res | {"origin": origin}
                state["checks"]["photo"] = dict(
                    ok=True,
                    origin=origin,
                    summary=str(photo_res.get("summary") or "已关联手机比色照片分析结果"),
                )
                state["pilotMode"] = "photo"
                state["executionModes"] = em0
                _record_candidate_outcome(state, state["selection"]["index"], True, c, trial["design"], max_err=0.0, rsd_pct=0.0, minutes=1.0)
                if state.get("mode") == "local":
                    state["judgment"] = dict(
                        decision="submit",
                        reason="已关联手机比色照片分析结果，进入人工审核。",
                        review="请核对照片质控状态、校准曲线与临界复测提示。",
                    )
                    state["stage"] = "ready"
                else:
                    state["stage"] = "judge"
                return
            if not state.get("autonomous") and not em0["hasTitration"] and not em0["hasUvVis"]:
                raise ValueError("手机比色方案必须上传并分析比色照片，不能自动模拟代替实拍。")
        decoupled = any(k in req for k in ("prepMode", "titrationMode", "titMode", "uvVisMode"))
        if decoupled:
            prep_mode = req.get("prepMode", "auto")
            tit_mode = req.get("titrationMode", req.get("titMode", "auto"))
            uv_vis_mode = req.get("uvVisMode", "instrument_sim")
            require(prep_mode in ("auto", "manual"), "配液方式仅支持 auto（自动仪器配液）或 manual（手动配液）。")
            require(tit_mode in ("auto", "manual"), "滴定方式仅支持 auto（自动仪器滴定）或 manual（手动滴定）。")
            require(
                uv_vis_mode == "instrument_sim",
                "UV-Vis 始终为模拟仪器接口（uvVisMode 仅支持 instrument_sim）。",
            )
            uv_mode = "auto"
            state["pilotMode"] = (
                "auto"
                if prep_mode == "auto" and tit_mode == "auto"
                else ("manual" if prep_mode == "manual" and tit_mode == "manual" else "mixed")
            )
        else:
            mode = req.get("pilotMode")
            require(mode in ("manual", "auto"), "请先选择人工 SOP 或自动预实验。")
            prep_mode = tit_mode = uv_mode = mode
            state["pilotMode"] = mode
        c.update(prepMode=prep_mode, titMode=tit_mode, uvMode=uv_mode)
        d = trial["design"]
        if prep_mode == tit_mode == uv_mode and (prep_mode + "Variant") in d:
            d.update(d[prep_mode + "Variant"])
        else:
            d.update(with_steps(plan(c), d["samplePath"]))
        d["executionModes"] = execution_modes(c)
        state["executionModes"] = execution_modes(c)
        state["stage"] = "manualPrep"
        if prep_mode == "manual":
            if uv_mode == "manual":
                d["referenceLevels"] = [
                    {k: challenge(c, "verify", i)[k] / c["dilution"] for k in channels(c) if k in UV}
                    for i in range(3)
                ]
            return
    em = execution_modes(c)
    prep_manual = c["prepMode"] == "manual"
    measure_manual = (c["titMode"] == "manual" and em["hasTitration"]) or (
        c.get("uvMode", "auto") == "manual" and em["hasUvVis"]
    )
    inputs = req.get("readings")
    if state["stage"] == "manualPrep":
        if prep_manual:
            require(bool(inputs), "缺少当前步骤的人工配液记录。")
        else:
            require(inputs is None, "自动仪器配液不接收人工配液读数。")
        prep = prepare(c, "pre", inputs if prep_manual else None)
        trial["prep"] = prep
        state["checks"]["prep"] = [
            {k: r.get(k) for k in ("label", "target", "actual", "volume", "use", "deviation", "unit")}
            for r in prep["rows"]
        ]
        if not prep["ok"]:
            if prep_manual:
                raise ValueError("配液未通过，请核对原始记录。" + "；".join(prep["errors"][:4]))
            state["checks"].update(ok=False, failures=prep["errors"])
            state["stage"] = "judge"
            return
        state["stage"] = "manualPre"
        if measure_manual:
            return
        # Mixed mode: manual prep completed, now run instrument simulators automatically.
        inputs = None
    if state["stage"] == "manualPre":
        if measure_manual:
            require(bool(inputs), "缺少当前步骤的人工预实验读数。")
        else:
            require(inputs is None, "自动仪器测定不接收人工读数。")
        measure_stage(state, "pre", inputs if measure_manual else None)
        if state["stage"] == "judge":
            return
        state["stage"] = "manualVerify"
        if measure_manual:
            return
        inputs = None
    if state["stage"] == "manualVerify":
        if measure_manual:
            require(bool(inputs), "缺少当前步骤的人工验证读数。")
        else:
            require(inputs is None, "自动仪器验证不接收人工读数。")
        measure_stage(state, "verify", inputs if measure_manual else None)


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
            state["round"] < MAX_AUTO_ROUNDS
            and set(answer) == {"decision", "candidates", "reason", "action"},
            f"已达最大自动迭代轮次（{MAX_AUTO_ROUNDS} 轮）。",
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
        state["round"] = state["round"] + 1
        study(state, answer)
    elif stage == "select" and mode == "select":
        compute(state, answer)
    elif stage == "judge" and mode == "submit":
        missing = sorted({"decision", "reason", "review"} - set(answer))
        require(not missing, f"submit 阶段缺少必需字段：{', '.join(missing)}。")
        require(state["checks"]["ok"] and "verify" in state["trial"], "机器检查失败，不能提交批准。")
        string(answer["review"], "复核要点", 600, clip=True)
        if "beginnerSummary" in answer:
            answer["beginnerSummary"] = string(answer["beginnerSummary"], "新手摘要", 400, clip=True)
        state["judgment"] = answer
        state["stage"] = "ready"
    else:
        raise ValueError("模型决策不适用于当前阶段，已停止。")


def enrich_beginner(state):
    """Attach plain-language beginner summaries, next-action hints, and explicit assumptions."""
    intent = state.get("intent", {})
    assumptions = list(
        dict.fromkeys(
            list(intent.get("assumptions", [])) + list(intent.get("questions", []))
        )
    )
    stage = state.get("stage", "")
    trial = state.get("trial", {})
    design = trial.get("design", {})
    c = trial.get("config") or state.get("base", {})
    raw_task = (c.get("task") or "").strip()
    task_snippet = raw_task.splitlines()[0].strip()[:36] if raw_task else "当前分析任务"
    permitted = intent.get("permittedProfiles") or []
    if c.get("profile") == assays.PROFILE and c.get("assays"):
        target_desc = f"{assays.names(c)}（{assays.technique(c)} · {assays.method(c)}）"
    elif stage != "propose" and c.get("profile") in PROFILES:
        target_desc = PROFILES[c["profile"]]["name"]
    elif stage == "propose" and permitted == [c.get("profile")] and c.get("profile") in PROFILES:
        target_desc = PROFILES[c["profile"]]["name"]
    else:
        target_desc = task_snippet

    custom_summary = (state.get("judgment") or {}).get("beginnerSummary") or (
        state.get("proposal") or {}
    ).get("beginnerSummary")

    if custom_summary and stage == "ready":
        summary = custom_summary
    elif stage == "ready":
        max_err = state.get("checks", {}).get("maxErrorPct")
        err_part = f"，3 水平独立验证最大偏差 {max_err:.3g}%" if max_err is not None else ""
        base_sum = design.get("beginnerSummary") or f"已为您完成「{target_desc}」的虚拟方案设计。"
        summary = f"{base_sum} 预实验与独立验证已全部通过{err_part}，等待您最终核对与批准。"
    elif stage == "hold":
        reason = state.get("reason", "当前条件不足或超出模拟范围。")
        summary = f"设计已安全暂停：{reason}"
    elif stage == "pilot":
        summary = f"已选定「{target_desc}」最优候选条件并通过初步仿真，准备进入预实验。"
    elif stage in ("manualPrep", "manualPre", "manualVerify"):
        step_name = {"manualPrep": "人工配液", "manualPre": "人工预实验", "manualVerify": "人工独立验证"}[
            stage
        ]
        summary = f"当前处于「{target_desc}」的{step_name}环节，请按 SOP 录入实测原始读数。"
    elif stage == "select":
        n_cand = len(state.get("overview", []))
        summary = f"已为「{target_desc}」生成并模拟比较了 {n_cand} 套候选条件，正在筛选最优方案。"
    elif stage == "judge":
        summary = f"已完成「{target_desc}」的模拟预实验与独立验证，正在汇总质控并给出审核结论。"
    else:
        summary = f"正在根据您的需求规划「{target_desc}」的采样、前处理与测定方案。"

    hints = {
        "propose": "请等待方案生成，或在模型设置中确认 AI / 离线模式后继续。",
        "inventory": "程序正在自动核对模拟试剂库存，请稍候。",
        "select": "请等待系统从候选条件中选出偏差小、耗样省的最优方案。",
        "pilot": "请选择「自动虚拟预实验」（新手推荐）或「人工 SOP 录入」继续。",
        "manualPrep": "请按配液表填写实际移取量与定容体积，然后提交。",
        "manualPre": "请按 SOP 录入 3 次预实验原始读数并提交核查。",
        "manualVerify": "请按 SOP 录入 3 个独立参考水平的原始读数以完成验证。",
        "judge": "系统正在审核质控与偏差数据，通过后将进入人工批准页。",
        "ready": "请核对下方关键假设与风险提示，勾选「已审核，仅批准模拟测定」后点击「批准并模拟测定」即可一键出报告。",
        "hold": "请根据暂停原因补充样品/浓度信息，或改用「AI 自动设计」重新尝试。",
    }
    state["assumptions"] = assumptions
    state["beginnerSummary"] = summary
    state["nextActionHint"] = hints.get(stage, "请按界面指引继续下一步。")
    if c.get("profile") in PROFILES or (c.get("profile") == assays.PROFILE and c.get("assays")):
        state["executionModes"] = execution_modes(c)
    _sync_verified_methods(state)


def iterate_method(req):
    """Closed-loop iterative method evolution: record lesson to vector DB and produce a new version."""
    import re
    import vector_store

    issue = str(req.get("issue") or "").strip()
    boundary = str(req.get("boundaryCondition") or "").strip()
    note = str(req.get("methodNote") or "").strip()
    if not issue and not boundary:
        raise ValueError("请至少填写本次实验遇到的问题或新的边界条件。")

    state = req.get("state")
    if isinstance(state, dict) and isinstance(state.get("trial"), dict):
        base_c = dict(state["trial"]["config"])
        parent_design = dict(state["trial"].get("design") or {})
    else:
        base_c = checked(req.get("config") or {})
        parent_design = dict(req.get("design") or {})

    parent_ver = int(parent_design.get("methodVersion") or base_c.get("methodVersion") or 1)
    parent_id = str(req.get("parentMethodId") or parent_design.get("methodId") or "")
    new_ver = parent_ver + 1
    parent_method = parent_design.get("method") or (
        assays.method(base_c) if base_c.get("profile") == assays.PROFILE else METHODS.get(base_c.get("profile"), "M06")
    )
    matrix = base_c.get("matrix", "")
    store_path = req.get("storePath")

    lesson_title = f"迭代经验 v{parent_ver}→v{new_ver} · {base_c.get('name', parent_method)}"
    lesson_text = f"基质：{matrix}\n方法：{parent_method}\n问题：{issue}\n边界条件：{boundary}\n备注：{note}"
    lesson = vector_store.add_document(
        collection="iteration_lessons",
        title=lesson_title,
        text=lesson_text,
        note=note or issue[:120],
        tags=[parent_method, f"v{new_ver}"],
        store_path=store_path,
    )

    # Apply targeted engineering refinements based on reported issue / boundary condition.
    evolved = dict(base_c)
    adjustments = []
    combined = f"{issue} {boundary}"
    if re.search(r"高盐|盐度|离子强度|活度|海水|酱油", combined):
        evolved["activityModel"] = "sit"
        evolved["ionicStrength"] = max(float(evolved.get("ionicStrength") or 0.0), 0.8)
        adjustments.append("高盐基质：切换为 IUPAC-NEA SIT 高盐活度模型（I ≥ 0.8 mol/L）。")
    elif re.search(r"缓冲|离子|pH 偏移|终点偏移", combined):
        evolved["activityModel"] = "davies"
        evolved["ionicStrength"] = max(float(evolved.get("ionicStrength") or 0.0), 0.15)
        adjustments.append("溶液活度修正：启用 Davies 活度方程（I = 0.15 mol/L）。")
    if re.search(r"滞后|漂移|波动|过冲|电极慢", combined):
        evolved["mixSec"] = min(30.0, round(float(evolved.get("mixSec", 1.8)) * 1.5, 2))
        evolved["step"] = max(0.005, round(float(evolved.get("step", 0.1)) * 0.6, 3))
        evolved["actions"] = list(dict.fromkeys([*evolved.get("actions", []), "lag", "drift"]))
        adjustments.append(f"动力学优化：延长混匀稳定至 {evolved['mixSec']:g} s，步长降至 {evolved['step']:g} mL，加入漂移/滞后纠正。")
    if re.search(r"浑浊|沉淀|颜色深|基质干扰|回收低", combined):
        evolved["actions"] = list(dict.fromkeys([*evolved.get("actions", []), "matrix"]))
        adjustments.append("基质与前处理增强：增加离心过滤澄清、样品本底空白及基质匹配对照。")
    if not adjustments:
        adjustments.append("已记录新的实验边界条件并生成新版本，进入卡片式预实验复核验证。")

    if note:
        evolved["methodNote"] = note[:600]
    evolved["methodVersion"] = new_ver
    evolved["seed"] = (int(evolved.get("seed", 24051)) + 104728) % 2000000000 + 1
    evolved = checked(evolved)

    history = list(parent_design.get("iterationHistory") or [])
    history.append(
        dict(
            fromVersion=parent_ver,
            toVersion=new_ver,
            lessonId=lesson["id"],
            issue=issue,
            boundaryCondition=boundary,
            methodNote=note,
            adjustments=adjustments,
            createdAt=lesson["createdAt"],
        )
    )
    parent_flag = dict(
        at=lesson["createdAt"],
        issue=issue,
        boundaryCondition=boundary,
        adjustments=adjustments,
        lessonId=lesson["id"],
        childVersion=new_ver,
        childMethodNote=note,
    )
    parent_known = list(parent_design.get("knownIssues") or []) + [parent_flag]
    edges = graph(evolved)
    new_design = plan(evolved) | dict(
        edges=edges,
        impact={k: impact(edges, k) for k, _ in edges},
        engine=fingerprint(),
        method=assays.method(evolved) if evolved["profile"] == assays.PROFILE else METHODS[evolved["profile"]],
        parentMethodId=parent_id,
        parentVersion=parent_ver,
        methodVersion=new_ver,
        methodNote=evolved.get("methodNote", ""),
        iterationHistory=history,
    )

    out_state = None
    if isinstance(state, dict):
        out_state = dict(state)
        out_state["base"] = evolved
        out_state["methodNote"] = evolved.get("methodNote", "")
        out_state["iterationHistory"] = history
        out_state["stage"] = "pilot"
        out_state["trial"] = dict(config=evolved, design=new_design)
        out_state["checks"] = dict(ok=True, failures=[], action="", maxErrorPct=None)
        out_state.pop("pilotMode", None)
        out_state.pop("judgment", None)
        enrich_beginner(out_state)

    return dict(
        ok=True,
        lessonId=lesson["id"],
        parentMethodId=parent_id,
        parentVersion=parent_ver,
        newVersion=new_ver,
        parentFlag=parent_flag,
        parentKnownIssues=parent_known,
        methodNote=evolved.get("methodNote", ""),
        iterationHistory=history,
        adjustmentsZh=adjustments,
        config=evolved,
        design=new_design,
        **({"state": out_state} if out_state is not None else {}),
    )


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
                or ((e.get("id") in ("M24", "M25", "M26")) == (intent["profile"] == assays.PROFILE))
            ],
            retrieval=req.get("retrieval", {}),
        )
        if req.get("storePath"):
            import vector_store

            state["storePath"] = req["storePath"]
            q_str = f"{c.get('task', '')} {c.get('matrix', '')}".strip()
            std_hits = vector_store.search(q_str, collection="user_standards", top_k=3, store_path=req["storePath"])["hits"]
            les_hits = vector_store.search(q_str, collection="iteration_lessons", top_k=3, store_path=req["storePath"])["hits"]
            lit_hits = vector_store.search(q_str, collection="online_literature", top_k=3, store_path=req["storePath"])["hits"]
            state["vectorContext"] = dict(
                userStandards=std_hits,
                iterationLessons=les_hits,
                onlineLiterature=lit_hits,
            )
        if c.get("methodNote"):
            state["methodNote"] = c["methodNote"]
    else:
        require(
            state["version"] == VERSION and state["engine"] == fingerprint()["digest"],
            "设计引擎已变更，请重新发起。",
        )
        if state["stage"] == "inventory":
            with_stock(state, req.get("inventory"))
        elif "selectCandidate" in req and state["stage"] in ("pilot", "select", "ready"):
            idx = req["selectCandidate"]
            require(
                type(idx) is int
                and 0 <= idx < len(state.get("records", []))
                and state["records"][idx]["eligible"],
                "所选候选不存在或未通过核查。",
            )
            state.setdefault(
                "aiPreferredIndex",
                state.get("selection", {}).get("index", state.get("preferred", idx)),
            )
            state.pop("pilotMode", None)
            state.pop("judgment", None)
            compute(
                state,
                dict(
                    decision="select",
                    index=idx,
                    reason=f"用户直接选定候选 {state['candidates'][idx]['name']}。",
                    by="user",
                ),
                run_autonomous=False,
            )
            enrich_beginner(state)
            return {"state": state}
        elif req.get("pilotAll") is True and state["stage"] == "pilot":
            pilot_all_candidates(state)
        elif state["stage"] in ("pilot", "manualPrep", "manualPre", "manualVerify"):
            pilot_step(state, req)
        else:
            advance(state, parse_answer(req.get("answer")))
    while state["stage"] in ("propose", "select", "judge"):
        if state["mode"] == "llm":
            enrich_beginner(state)
            return {"state": state, "messages": prompt(state)}
        require(state["mode"] == "local", "设计模式无效。")
        advance(state, parse_answer(local(state)))
    enrich_beginner(state)
    return {"state": state}
