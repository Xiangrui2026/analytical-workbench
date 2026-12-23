"""Offline interoperability checks. Only a loopback server and dummy key are used."""

import http.server
import json
import os
import subprocess
import sys
import threading
import time
from urllib.parse import parse_qs, urlsplit

calls = []
transport = []


class Handler(http.server.BaseHTTPRequestHandler):
    def data(self, content, status=200):
        raw = json.dumps(content, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

    def do_POST(self):
        payload = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        assert self.headers["Authorization"] == "Bearer synthetic-canary-299"
        assert payload["model"] == "pilot-test" and payload["stream"] is True
        route = self.path.split("/")[1]
        if route in {"split", "cut", "limit", "empty", "stream-error", "drop", "bad", "redirect", "stop-only"}:
            transport.append(route)
            if route == "drop":
                self.close_connection = True
                return
            if route == "redirect":
                self.send_response(307)
                self.send_header("Location", "http://localhost:1/chat/completions")
                self.end_headers()
                return
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream; charset=utf-8")
            self.end_headers()
            self.wfile.write(b": ping\r\n\r\n")
            if route == "empty":
                self.wfile.write(b"data: [DONE]\n\n")
                return
            if route == "split":
                time.sleep(1.2)
            line = 'data: {"choices":[{"delta":{"content":"铜"}}]}\r\n\r\n'.encode()
            pos = line.index("铜".encode()) + 1
            self.wfile.write(line[:pos])
            self.wfile.flush()
            time.sleep(0.03)
            self.wfile.write(line[pos:])
            if route == "cut":
                return
            if route == "stop-only":
                self.wfile.write(b'data: {"choices":[{"delta":{},"finish_reason":"stop"}]}\n\n')
                return
            if route == "limit":
                self.wfile.write(b'data: {"choices":[{"delta":{},"finish_reason":"length"}]}\n\n')
            if route == "stream-error":
                self.wfile.write(b'data: {"error":{"message":"synthetic-canary-299"}}\n\n')
            if route == "bad":
                self.wfile.write(b"data: {broken}\n\n")
            self.wfile.write(b"data: [DONE]")
            return
        if self.path == "/fail/chat/completions":
            self.data({"error": "synthetic-canary-299"}, 401)
            return
        if self.path == "/cancel/chat/completions":
            time.sleep(2)
            return
        assert self.path in ("/v1/chat/completions", "/interrupted/chat/completions")
        msg = payload["messages"][0]
        if msg["role"] == "system":
            task = json.loads(payload["messages"][1]["content"])
            assert "private-operator" not in str(task) and "private-sample-id" not in str(task)
            stage = task["stage"]
            if self.path.startswith("/interrupted/") and stage == "select":
                attempt = calls.count("interrupted")
                if attempt < 3:
                    calls.append("interrupted")
                    if not attempt:
                        time.sleep(1.9)
                        self.data({"error": "synthetic-canary-299"}, 503)
                    else:
                        self.data({"choices": [{"message": {"content": "not json"}}]})
                    return
            calls.append(stage)
            if stage == "propose" and task.get("permittedProfiles") == ["composed"]:
                assert "酱油" in task["task"] and "panel" not in str(task)
                assert ("10.0000/food" in str(task["evidence"])) == (
                    calls.count("search-food") == 1 and "no-results" not in calls
                )
                reply = task["schema"]
                reply["reason"] = "独立分样与处理。"
                reply["candidates"][1]["parameters"].update(dilution=16, aliquot=3)
            elif stage == "propose" and task.get("permittedProfiles") == ["panel"]:
                valid = "validationFeedback" in task
                reply = dict(
                    decision="propose",
                    profile="panel",
                    goal="balanced",
                    reason="水样多组分",
                    strategy={
                        k: "分样测定"
                        for k in (
                            "qualitative",
                            "screening",
                            "quantitative",
                            "interference",
                            "confirmation",
                        )
                    },
                    candidates=[
                        dict(
                            name="候选甲",
                            parameters={"profile": "panel" if valid else "metals", "path": "10"},
                        ),
                        dict(name="候选乙", parameters={"profile": "panel", "path": 11.5}),
                    ],
                )
            elif stage == "evaluate":
                assert "task" not in task and all("trials" not in m for m in task["methods"])
                assert any(m["id"] == "copper_tit" for m in task["methods"])
                reply = dict(id="current", reason="精密度符合模拟判据，保留筛查。")
            elif stage == "propose":
                assert "铜" in task["task"] and task["evidence"]
                reply = dict(
                    decision="propose",
                    profile="copper",
                    goal="balanced",
                    strategy={
                        k: "设计示例 · " + k
                        for k in (
                            "qualitative",
                            "screening",
                            "quantitative",
                            "interference",
                            "confirmation",
                        )
                    },
                    candidates=[
                        dict(name="条件 A", parameters={"path": 10}),
                        dict(name="条件 B", parameters={"path": 11.5, "wlCu": 559}),
                    ],
                    reason="水样铜的独立显色与快速筛查。",
                )
            elif stage == "select":
                assert (
                    task["candidates"][1]["eligible"] and task["candidates"][1]["stats"][0]["rsd"] >= 0
                )
                reply = dict(decision="select", index=1, reason="通过核查后选择较长的光程。")
            else:
                assert stage == "judge" and task["checks"]["ok"] and task["selected"]["index"] == 1
                assert (
                    len(task["checks"]["verify"]["values"]) in (3, 6, 15)
                    and task["checks"]["maxErrorPct"] < 5
                )
                reply = dict(
                    decision="submit", reason="三水平偏差均低于 5%。", review="确认水样形态与光程。"
                )
            if stage == "propose" and "workflow" in task["schema"]:
                reply["workflow"] = {
                    "sampling": "采样并登记",
                    "preservation": "检查保存记录",
                    "pretreatment": "先混匀再分样，保留原始形态。",
                    "quality": "同程空白、加标与独立标准",
                    "reporting": "回算数据并分类留样",
                }
                reply["evaluationRepeats"] = 4
                if task["permittedProfiles"] == ["panel"]:
                    reply["strategy"]["qualitative"] = "样品与空白对照；EDTA 滴定 pH 7 穿越，记录硬度。"
            if stage == "select" and task.get("profile") == "panel":
                reply["reason"] = "钙偏差约 1.87 mg/L，优先保留该条件。"
            if stage == "judge":
                assert task["checks"]["evaluation"]["n"] == 4
                assert task["checks"]["pre"]["controls"]["processBlank"]
                assert task["samplePath"]["steps"]["pretreatment"].startswith("先混匀")
            self.data(
                {
                    "choices": [
                        {
                            "message": {
                                "role": "assistant",
                                "content": json.dumps(reply, ensure_ascii=False),
                            }
                        }
                    ]
                }
            )
            return
        assert msg["role"] == "user"
        calls.append(msg["content"])
        self.data({"choices": [{"message": {"role": "assistant", "content": msg["content"]}}]})

    def do_GET(self):
        assert self.headers.get("Authorization") is None
        parsed = urlsplit(self.path)
        params = parse_qs(parsed.query)
        if parsed.path in ("/DesignWorks", "/Unreachable"):
            assert params["query.bibliographic"] == [
                "soy sauce free amino acids titratable acidity determination"
            ]
            if parsed.path == "/Unreachable":
                calls.append("no-results")
                self.data({}, 503)
            else:
                calls.append("search-food")
                item = dict(
                    title=["Synthetic record"], DOI="10.0000/FOOD", issued={"date-parts": [[2025]]}
                )
                self.data({"message": {"items": [item, item]}})
        elif parsed.path == "/Crossref":
            assert params["query.bibliographic"] == ["water 滴定"]
            self.data(
                {
                    "message": {
                        "items": [
                            {
                                "title": ["Example"],
                                "DOI": "10.0000/TEST",
                                "issued": {"date-parts": [[2025]]},
                            }
                        ]
                    }
                }
            )
        elif parsed.path == "/OpenAlex":
            assert params["search"] == ["water 滴定"]
            self.data(
                {
                    "results": [
                        {
                            "display_name": "Example",
                            "doi": "https://doi.org/10.0000/test",
                            "publication_year": 2025,
                        }
                    ]
                }
            )
        else:
            self.data({}, 404)


if __name__ == "__main__":
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        addr = f"http://127.0.0.1:{server.server_port}"
        subprocess.run(
            [sys.argv[1], "--network-test", addr],
            timeout=100,
            check=True,
            env={**os.environ, "QT_QPA_PLATFORM": "offscreen"},
        )
        server.shutdown()
        assert transport == ["split", "stop-only", "cut", "limit", "empty", "stream-error", "bad", "redirect", "drop"], transport
        assert calls == [
            "check OpenAI",
            "check DeepSeek",
            "check 兼容服务",
            "propose",
            "select",
            "judge",
            "evaluate",
            "propose",
            "propose",
            "select",
            "judge",
            "search-food",
            "propose",
            "select",
            "judge",
            "no-results",
            "propose",
            "select",
            "judge",
            "propose",
            "interrupted",
            "interrupted",
            "interrupted",
            "select",
            "judge",
        ]
