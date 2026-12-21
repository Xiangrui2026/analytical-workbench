"""One JSON request on stdin, one response on stdout. No remote control or shell."""
import json
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from protocol import checked, plan
from instruments import prepare
from measurement import campaign, run, summarize
from review import diagnose, graph, impact
from intake import document, interpret


def dispatch(req):
    command=req["command"]
    if command=="document":
        return document(req["path"])
    if command=="interpret":
        return interpret(req["text"])
    c=checked(req.get("config",{}))
    if command=="design":
        edges=graph(c)
        return plan(c)|dict(edges=edges,impact={k:impact(edges,k) for k,_ in edges})
    if command=="prepare":
        if not plan(c)["ok"]:
            raise ValueError("设计检查尚未通过。")
        if c["prepMode"]=="manual" and not req.get("manual"):
            raise ValueError("缺少人工配液记录。")
        return prepare(c,"pre",req.get("manual") if c["prepMode"]=="manual" else None)
    if command in ("forecast","pre","verify"):
        result=campaign(c,command,req.get("prep"),req.get("manual"))
        if command!="forecast" and not result["summary"]["ok"]:
            result["diagnosis"]=diagnose(c,result["runs"])
        return result
    if command=="batch":
        return run(c,"batch",req["index"],req["prep"],req.get("manual"))
    if command=="summarize":
        summary=summarize(c,req["runs"])
        response=dict(summary=summary)
        if not summary["ok"]:
            response["diagnosis"]=diagnose(c,req["runs"])
        return response
    if command=="benchmark":
        from benchmark import benchmark
        return benchmark(c,req.get("samples",12))
    raise ValueError("未知指令。")


def main():
    try:
        request=json.load(sys.stdin)
        print(json.dumps(dict(ok=True,data=dispatch(request)),ensure_ascii=False,allow_nan=False,separators=(",",":")))
    except Exception as e:
        print(json.dumps(dict(ok=False,error=str(e)[:500] or type(e).__name__),ensure_ascii=False))


if __name__=="__main__":
    main()
