"""ChemPilot 0.9+ Live DeepSeek LLM Four-Case End-to-End Benchmark.

Drives the real `lab/design_loop.py` (`cp-method/3`) state machine with live
`deepseek-chat` API calls across all 4 paper benchmark cases (Glucose, Iron Ore,
Calcium Tablet, Aspirin), including automatic validation-feedback self-repair.

Security: Reads `DEEPSEEK_API_KEY` strictly from environment; never writes keys to disk.
Outputs: `research/runs/2026-12-22-PaperEval09-DeepSeek/`
"""
from __future__ import annotations

import csv
import json
import os
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
for p in (str(ROOT / "lab"), str(ROOT / "tools")):
    if p not in sys.path:
        sys.path.insert(0, p)

import design_loop  # noqa: E402
import eval_four_cases as base_eval  # noqa: E402
import instruments  # noqa: E402
import lineage  # noqa: E402
import measurement  # noqa: E402
import precision_sim  # noqa: E402
import protocol  # noqa: E402

OUT_DIR = Path(os.environ.get("LLM_OUT_DIR", str(ROOT / "research" / "runs" / "2026-12-22-PaperEval09-DeepSeek")))
OUT_DIR.mkdir(parents=True, exist_ok=True)
VDB_PATH = str(ROOT / "research" / "runs" / "2026-12-22-PaperEval09-Smoke" / "smoke_vectors.db")

ENDPOINT = os.environ.get("LLM_ENDPOINT", os.environ.get("DEEPSEEK_ENDPOINT", "https://api.deepseek.com/v1/chat/completions"))
MODEL = os.environ.get("LLM_MODEL", os.environ.get("DEEPSEEK_MODEL", "deepseek-chat"))
API_KEY = os.environ.get("LLM_API_KEY", os.environ.get("DEEPSEEK_API_KEY", "")).strip()

TASKS = [
    {
        "id": "C1_glucose",
        "title": "1. 葡萄糖含量检测（液样）",
        "task": "测定液样中葡萄糖含量（约 15 g/L），同时设计氧化还原滴定法与 UV-Vis 显色光度法进行比较，平行测定 5 次。",
        "matrix": "无色澄明葡萄糖水溶液",
        "sampleMl": 50.0,
    },
    {
        "id": "C2_iron_ore",
        "title": "2. 铁矿石中铁含量检测（固体粉末）",
        "task": "测定铁矿石固体粉末中铁含量（约 52 g/100 g），包含称样酸溶定容前处理，同时设计重铬酸钾氧化还原滴定法与邻菲罗啉 UV-Vis 光度法进行比较，平行测定 5 次。",
        "matrix": "赤铁矿固体粉末（酸溶后定容）",
        "sampleMl": 50.0,
    },
    {
        "id": "C3_calcium_tablet",
        "title": "3. 补钙制剂中钙离子含量检测（固体片剂）",
        "task": "测定补钙制剂固体片剂中钙离子含量（约 300 mg/tablet），含称样酸溶定容，同时设计 pH 12 EDTA 络合滴定法与 UV-Vis 显色光度法进行比较，平行测定 5 次。",
        "matrix": "碳酸钙咀嚼片固体粉末（含少量镁辅料）",
        "sampleMl": 50.0,
    },
    {
        "id": "C4_aspirin",
        "title": "4. 阿司匹林有效成分测定（固体片剂）",
        "task": "测定阿司匹林固体片剂中乙酰水杨酸含量（约 100 mg/tablet），含称样提取定容，同时设计 NaOH 酸碱滴定法与 276 nm UV-Vis 光度法进行比较，平行测定 5 次。",
        "matrix": "阿司匹林固体片剂粉末（中性乙醇提取）",
        "sampleMl": 50.0,
    },
]


class _PreservePostRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if code in (301, 302, 303, 307, 308):
            return urllib.request.Request(
                newurl,
                data=req.data,
                headers=dict(req.header_items()),
                method=req.get_method(),
            )
        return super().redirect_request(req, fp, code, msg, headers, newurl)


_OPENER = urllib.request.build_opener(_PreservePostRedirect())


def _builtin_evidence() -> list[dict]:
    """Match src/autodesign.cpp startDesign(): attach M01–M09, M23–M26 method catalog."""
    cat_path = ROOT / "lab" / "catalog.json"
    if not cat_path.exists():
        return []
    raw = json.loads(cat_path.read_text(encoding="utf-8"))
    methods = raw.get("methods", raw) if isinstance(raw, dict) else raw
    allowed = {"M01", "M02", "M03", "M04", "M05", "M06", "M07", "M08", "M09", "M23", "M24", "M25", "M26"}
    out = []
    if isinstance(methods, list):
        for r in methods:
            mid = r.get("id", "")
            if mid in allowed:
                out.append({"id": mid, "title": r.get("title", ""), "limits": r.get("limits", ""), "refs": r.get("refs", [])})
    return out


def call_deepseek(messages: list[dict], timeout: int = 240) -> tuple[str, dict, float]:
    """Match src/network.cpp modelChat() payload 1-to-1 (no artificial max_tokens cap)."""
    t0 = time.perf_counter()
    body_obj: dict = {
        "model": MODEL,
        "messages": messages,
        "stream": True,
    }
    if "api.deepseek.com" in ENDPOINT.lower():
        body_obj["response_format"] = {"type": "json_object"}
        body_obj["thinking"] = {"type": "disabled"}
    payload = json.dumps(body_obj, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(
        ENDPOINT,
        data=payload,
        headers={
            "Content-Type": "application/json",
            "Accept": "text/event-stream",
            "Authorization": f"Bearer {API_KEY}",
            "User-Agent": "curl/8.5.0",
        },
        method="POST",
    )
    chunks: list[str] = []
    usage: dict = {}
    with _OPENER.open(req, timeout=timeout) as resp:
        while True:
            raw_line = resp.readline()
            if not raw_line:
                break
            line = raw_line.decode("utf-8", errors="ignore").strip()
            if not line.startswith("data:"):
                continue
            body = line[5:].strip()
            if body == "[DONE]":
                break
            try:
                ev = json.loads(body)
            except Exception:
                continue
            if ev.get("usage"):
                usage = ev["usage"]
            choices = ev.get("choices") or []
            if choices:
                delta = choices[0].get("delta") or {}
                if delta.get("content"):
                    chunks.append(delta["content"])
                elif choices[0].get("message", {}).get("content"):
                    chunks.append(choices[0]["message"]["content"])
                if choices[0].get("finish_reason") in ("stop", "length"):
                    # Keep reading only briefly if usage follows, else done on [DONE]
                    pass
    dt = time.perf_counter() - t0
    content = "".join(chunks)
    if not content.strip():
        raise RuntimeError("Empty SSE response from model endpoint")
    return content, usage, dt


def run_live_case(case: dict) -> dict:
    t_start = time.perf_counter()
    base_cfg = protocol.checked(
        {
            "task": case["task"],
            "matrix": case["matrix"],
            "sampleMl": case["sampleMl"],
            "n": 5,
            "spike": True,
        }
    )
    resp = design_loop.turn(
        dict(
            config=base_cfg,
            mode="llm",
            evidence=_builtin_evidence(),
            autonomous=True,
            storePath=VDB_PATH if Path(VDB_PATH).exists() else "",
        )
    )
    llm_calls = 0
    repairs = 0
    prompt_tokens = 0
    completion_tokens = 0
    api_latency_s = 0.0
    repair_logs: list[str] = []

    max_steps = 18
    for _ in range(max_steps):
        state = resp["state"]
        stage = state.get("stage")
        if stage == "ready":
            break
        if stage == "inventory":
            inv = base_eval.make_full_inventory(state)
            resp = design_loop.turn(dict(state=state, inventory=inv))
            continue
        if stage == "pilot":
            resp = design_loop.turn(dict(state=state, pilotAll=True))
            continue
        if stage == "hold":
            break

        messages = resp.get("messages")
        if not messages:
            break

        # Call DeepSeek with automatic contract self-repair (up to 4 repairs per stage)
        stage_ok = False
        cur_messages = list(messages)
        for attempt in range(5):
            answer, usage, dt = call_deepseek(cur_messages)
            llm_calls += 1
            prompt_tokens += int(usage.get("prompt_tokens", 0))
            completion_tokens += int(usage.get("completion_tokens", 0))
            api_latency_s += dt
            try:
                resp = design_loop.turn(dict(state=state, answer=answer))
                stage_ok = True
                break
            except Exception as exc:
                repairs += 1
                err_msg = str(exc)[:300]
                repair_logs.append(f"[{stage} #{attempt + 1}] {err_msg}")
                # Feed validation feedback back to DeepSeek (same mechanism as ChemPilot UI)
                try:
                    ctx = json.loads(cur_messages[1]["content"])
                except Exception:
                    ctx = {"original": cur_messages[1]["content"]}
                ctx["validationFeedback"] = err_msg
                ctx["repair"] = "请仅根据 validationFeedback 修正本阶段 JSON 输出，严格返回合法 JSON 对象。"
                cur_messages = [
                    cur_messages[0],
                    {"role": "user", "content": json.dumps(ctx, ensure_ascii=False)},
                ]
        if not stage_ok:
            break

    total_s = time.perf_counter() - t_start
    st = resp["state"]
    stage = st.get("stage")
    overview = st.get("overview", [])
    verified = st.get("verifiedMethods", [])
    trial = st.get("trial", {})
    verify_ok = bool(trial.get("verify", {}).get("summary", {}).get("ok", False))

    techniques = [str(c.get("technique", "")) for c in overview]
    has_tit = any("滴定" in t or "M25" in str(c.get("method", "")) for c, t in zip(overview, techniques))
    has_uv = any("光度" in t or "UV" in t or "M24" in str(c.get("method", "")) for c, t in zip(overview, techniques))

    chosen_name = ""
    chosen_method = ""
    l4_rsd = None
    l4_u = None
    formal_mean = None
    formal_rsd = None
    formal_unit = ""

    if trial.get("config") and trial.get("design"):
        c_cfg = trial["config"]
        c_des = trial["design"]
        sel_idx = st.get("selection", {}).get("index", 0)
        if 0 <= sel_idx < len(overview):
            chosen_name = str(overview[sel_idx].get("name", ""))
            chosen_method = str(overview[sel_idx].get("method", ""))
        prec = precision_sim.estimate_precision(c_cfg, c_des, trials=40)
        l4_rsd = round(float(prec.get("predictedRsdPct", 0.0)), 3)
        l4_u = round(float(prec.get("expandedUncertaintyPct", 0.0)), 3)
        if verify_ok:
            prep = instruments.prepare(c_cfg, "batch")
            runs = [measurement.run(c_cfg, "batch", i, prep) for i in range(c_cfg["n"])]
            bsum = measurement.summarize(c_cfg, runs)
            if bsum.get("stats"):
                st0 = bsum["stats"][0]
                formal_mean = round(float(st0.get("mean", 0.0)), 4)
                formal_rsd = round(float(st0.get("rsd", 0.0)), 4)
                formal_unit = str(st0.get("unit", ""))

    return {
        "caseId": case["id"],
        "title": case["title"],
        "model": MODEL,
        "finalStage": stage,
        "holdReason": str(st.get("reason", st.get("judgment", {}).get("reason", "")))[:240],
        "passed": stage == "ready" and verify_ok,
        "verifyOk": verify_ok,
        "llmCalls": llm_calls,
        "selfRepairs": repairs,
        "repairLogs": repair_logs,
        "promptTokens": prompt_tokens,
        "completionTokens": completion_tokens,
        "totalTokens": prompt_tokens + completion_tokens,
        "apiLatencySec": round(api_latency_s, 2),
        "totalWallSec": round(total_s, 2),
        "candidatesCount": len(overview),
        "hasTitration": has_tit,
        "hasUvVis": has_uv,
        "crossPrincipleOk": has_tit and has_uv,
        "verifiedMethodsCount": sum(1 for m in verified if m.get("status") == "verified"),
        "chosenName": chosen_name,
        "chosenMethod": chosen_method,
        "l4RsdPct": l4_rsd,
        "l4ExpandedUncPct": l4_u,
        "formalMean": formal_mean,
        "formalUnit": formal_unit,
        "formalRsdPct": formal_rsd,
    }


def main() -> int:
    if not API_KEY:
        print("ERROR: DEEPSEEK_API_KEY environment variable is not set.", file=sys.stderr)
        return 2

    results = []
    for case in TASKS:
        print(f"Running {case['id']} ({case['title']}) with {MODEL} ...", flush=True)
        try:
            res = run_live_case(case)
        except Exception as exc:
            res = {
                "caseId": case["id"],
                "title": case["title"],
                "model": MODEL,
                "finalStage": "error",
                "passed": False,
                "error": str(exc),
            }
        results.append(res)
        print(
            f"  -> stage={res.get('finalStage')} passed={res.get('passed')} "
            f"calls={res.get('llmCalls')} repairs={res.get('selfRepairs')} "
            f"tokens={res.get('totalTokens')} time={res.get('totalWallSec')}s "
            f"chosen={res.get('chosenName')}",
            flush=True,
        )

    all_passed = all(r.get("passed") for r in results)
    out = {
        "model": MODEL,
        "engine": lineage.fingerprint(),
        "origin": "LIVE_LLM_DESIGN + SIMULATED_VERIFICATION",
        "allPassed": all_passed,
        "cases": results,
    }
    (OUT_DIR / "deepseek_eval.json").write_text(json.dumps(out, ensure_ascii=False, indent=2), encoding="utf-8")

    # Write CSV
    csv_fields = [
        "caseId", "title", "model", "passed", "llmCalls", "selfRepairs",
        "totalTokens", "apiLatencySec", "candidatesCount", "crossPrincipleOk",
        "chosenName", "chosenMethod", "l4RsdPct", "l4ExpandedUncPct", "formalMean", "formalUnit", "formalRsdPct",
    ]
    with (OUT_DIR / "summary.csv").open("w", encoding="utf-8-sig", newline="") as f:
        w = csv.DictWriter(f, fieldnames=csv_fields)
        w.writeheader()
        for r in results:
            w.writerow({k: r.get(k, "") for k in csv_fields})

    # Write Markdown summary
    lines = [
        f"# ChemPilot 0.9+ 真实 DeepSeek (`{MODEL}`) 四案例端到端实测报告",
        "",
        f"- **实测模型**：`{MODEL}`（真实在线 API 驱动，自动契约自修复）",
        f"- **通过率**：`{sum(1 for r in results if r.get('passed'))}/{len(results)}`",
        "- **数据声明**：方案设计、候选选择与验证决策均为 `deepseek-chat` 真实联网输出；物理化学仿真与 5 平行验证数据由 `cp-method/3` 确定性引擎生成（`SIMULATED`）。",
        "",
        "| 案例 | 通过 | API轮次 / 自修复 | 总Token | API耗时(s) | 候选数 / 双原理 | 选定主方案 | L4 U(k=2) (%) | 正式5平行均值 (RSD) |",
        "|---|:---:|---:|---:|---:|---|---|---:|---|",
    ]
    for r in results:
        cross = "✓ 滴定+光度" if r.get("crossPrincipleOk") else "单原理"
        mean_str = f"{r.get('formalMean')} {r.get('formalUnit')} ({r.get('formalRsdPct')}%)" if r.get("formalMean") is not None else "—"
        lines.append(
            f"| {r['title']} | {'✓' if r.get('passed') else '✗'} | "
            f"{r.get('llmCalls', 0)} / {r.get('selfRepairs', 0)} | {r.get('totalTokens', 0)} | "
            f"{r.get('apiLatencySec', 0)} | {r.get('candidatesCount', 0)} ({cross}) | "
            f"{r.get('chosenName', '—')} ({r.get('chosenMethod', '')}) | "
            f"±{r.get('l4ExpandedUncPct', '—')} | {mean_str} |"
        )
    (OUT_DIR / "README.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"\nSaved DeepSeek report to {OUT_DIR / 'README.md'}", flush=True)
    return 0 if all_passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
