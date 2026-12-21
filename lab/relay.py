"""One JSON request on stdin, one response on stdout. No remote control or shell."""

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE / "vendor")]
from instruments import prepare
from intake import document, interpret
from lineage import fingerprint, require_compatible
from measurement import campaign, run, summarize
from protocol import batch_check, checked, plan
from review import diagnose, graph, impact


def dispatch(req):
    command = req["command"]
    if command == "auto_design":
        from design_loop import turn

        return turn(req)
    if command == "method_experiment":
        from method_evaluation import experiment

        return experiment(checked(req["config"]), req["methods"], req["n"], req.get("custom"))
    if command == "document":
        return document(req["path"])
    if command == "interpret":
        return interpret(req["text"])
    c = checked(req.get("config", {}))
    if command in {"batch_check", "prepare", "forecast", "pre", "verify", "batch", "summarize"}:
        saved = req.get("engine")
        require_compatible(saved)
        if command != "batch_check" and saved and saved.get("digest") != fingerprint()["digest"]:
            raise ValueError("执行引擎与本次设计不同。请恢复原版本，或新建批次并重新核查。")
    if command == "batch_check":
        return batch_check(c) | {"engine": fingerprint()}
    if c.get("routine") and command not in ("prepare", "batch", "summarize", "benchmark"):
        raise ValueError("例行批次只做备料、测定和数据处理。")
    if command == "compare":
        from planner import compare

        return compare(c, req.get("draws", 6))
    if command == "design":
        edges = graph(c)
        return plan(c) | dict(
            edges=edges, impact={k: impact(edges, k) for k, _ in edges}, engine=fingerprint()
        )
    if command == "prepare":
        if not (batch_check(c) if c.get("routine") else plan(c))["ok"]:
            raise ValueError("设计检查尚未通过。")
        if c["prepMode"] == "manual" and not req.get("manual"):
            raise ValueError("缺少人工配液记录。")
        return prepare(
            c,
            "batch" if c.get("routine") else "pre",
            req.get("manual") if c["prepMode"] == "manual" else None,
        )
    if command in ("forecast", "pre", "verify"):
        result = campaign(c, command, req.get("prep"), req.get("manual"))
        if command != "forecast" and not result["summary"]["ok"]:
            result["diagnosis"] = diagnose(c, result["runs"])
        return result
    if command == "batch":
        index = req["index"]
        if type(index) is not int or not 0 <= index < c["n"]:
            raise ValueError("测定序号超出批次范围。")
        return run(c, "batch", index, req["prep"], req.get("manual")) | {
            "engineDigest": fingerprint()["digest"]
        }
    if command == "summarize":
        summary = summarize(c, req["runs"])
        response = dict(summary=summary)
        if not summary["ok"]:
            response["diagnosis"] = diagnose(c, req["runs"])
        return response
    if command == "benchmark":
        from benchmark import benchmark

        return benchmark(c, req.get("samples", 12))
    raise ValueError("未知指令。")


def main():
    try:
        request = json.load(sys.stdin)
        print(
            json.dumps(
                dict(ok=True, data=dispatch(request)),
                ensure_ascii=False,
                allow_nan=False,
                separators=(",", ":"),
            )
        )
    except Exception as e:
        print(json.dumps(dict(ok=False, error=str(e)[:500] or type(e).__name__), ensure_ascii=False))


if __name__ == "__main__":
    main()
