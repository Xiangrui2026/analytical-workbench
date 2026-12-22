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
    if command == "estimate_precision":
        from precision_sim import estimate_precision

        return estimate_precision(checked(req.get("config", {})), None, req.get("trials", 120))
    if command == "list_drivers":
        from drivers import list_drivers

        return list_drivers()
    if command == "document":
        return document(req["path"])
    if command == "interpret":
        return interpret(req["text"])
    if command == "activity_ablation":
        from activity import activity_ablation

        return activity_ablation(checked(req.get("config", {})))
    if command == "vector_search":
        import vector_store

        return vector_store.search(
            req.get("query", ""),
            collection=req.get("collection", "all"),
            top_k=req.get("topK", 6),
            store_path=req.get("storePath"),
        )
    if command == "vector_add_pdf":
        import vector_store

        return vector_store.add_pdf(
            collection=req.get("collection", "user_standards"),
            path=req.get("path", ""),
            title=req.get("title", ""),
            note=req.get("note", ""),
            tags=req.get("tags"),
            text=req.get("text", ""),
            ocr_text=req.get("ocrText", ""),
            store_path=req.get("storePath"),
        )
    if command == "vector_archive_run":
        import vector_store

        return vector_store.archive_run(req, store_path=req.get("storePath"))
    if command == "vector_list":
        import vector_store

        return vector_store.list_documents(
            collection=req.get("collection", "all"),
            store_path=req.get("storePath"),
        )
    if command == "vector_delete":
        import vector_store

        return vector_store.delete_document(req["id"], store_path=req.get("storePath"))
    if command == "iterate_method":
        from design_loop import iterate_method

        return iterate_method(req)
    if command == "recommend_routine":
        from design_loop import recommend_routine

        return recommend_routine(
            req.get("methods", []),
            goal=req.get("goal", "balanced"),
            sample_ml=req.get("sampleMl"),
            sample_note=req.get("sampleNote", ""),
            store_path=req.get("storePath"),
        )
    if command == "standardize_titrant":
        from protocol import kit
        from standardization import is_titrant_row, run_standardization

        c_std = checked(req.get("config", {}))
        rows_std = kit(c_std)[0]
        wanted = req.get("sku") or req.get("key")
        row = next(
            (r for r in rows_std if is_titrant_row(r) and (not wanted or r["key"] == wanted or r["sku"] == wanted)),
            None,
        )
        if row is None:
            raise ValueError("当前方案未找到需要标定的滴定液工作液。")
        return run_standardization(
            c_std,
            row,
            mode=req.get("mode", "auto"),
            manual_replicates=req.get("replicates"),
            stage=req.get("stage", "pre"),
        )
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
