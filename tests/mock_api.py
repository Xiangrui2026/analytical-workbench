"""Offline interoperability checks. Only a loopback server and dummy key are used."""

import http.server
import json
import os
import subprocess
import sys
import threading
from urllib.parse import parse_qs, urlsplit

calls = []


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
        assert payload["model"] == "pilot-test" and payload["stream"] is False
        if self.path == "/fail/chat/completions":
            self.data({"error": "synthetic-canary-299"}, 401)
            return
        assert self.path == "/v1/chat/completions"
        msg = payload["messages"][0]
        assert msg["role"] == "user"
        calls.append(msg["content"])
        self.data({"choices": [{"message": {"role": "assistant", "content": msg["content"]}}]})

    def do_GET(self):
        assert self.headers.get("Authorization") is None
        parsed = urlsplit(self.path)
        params = parse_qs(parsed.query)
        if parsed.path == "/Crossref":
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
            timeout=48,
            check=True,
            env={**os.environ, "QT_QPA_PLATFORM": "offscreen"},
        )
        server.shutdown()
        assert calls == ["check OpenAI", "check DeepSeek", "check 兼容服务"]
