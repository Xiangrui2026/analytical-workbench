"""Recompute an automated review from its stored virtual inputs, without model or device access."""

from __future__ import annotations

import argparse
import json
import sqlite3
import sys
from copy import deepcopy
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from design_loop import independent_study, measure_stage, study
from lineage import fingerprint
from protocol import checked
from simulation import prepare


def require(ok, name):
    if not ok:
        raise ValueError(f"Review mismatch: {name}")


def verify(project):
    state = deepcopy(project["designer"])
    require(state.get("autonomous") and state["stage"] == "ready", "not a review-only design")
    require(
        state["engine"] == fingerprint()["digest"] == project["design"]["engine"]["digest"],
        "engine revision",
    )
    c = checked(project["config"])
    idx = state["selection"]["index"]
    require(c == checked(state["base"] | state["candidates"][idx]["parameters"]), "selected parameters")
    per = project["design"]["samplePath"]["perRunMl"]
    require(abs(per * (c["n"] + 3) - project["design"]["volume"]) < 0.001, "sample balance")
    # Keep the original inventory observation, never reserve any materials.
    paired = deepcopy(state)
    study(paired, {"candidates": state["candidates"]})
    for left, right in zip(paired["records"], state["records"], strict=True):
        for key in ("trials", "stats", "volume", "required"):
            require(left[key] == right[key], "candidate " + key)
    require(all(row["ok"] for row in state["records"][idx]["inventory"]), "inventory")
    evidence = state["checks"]
    prep = prepare(c, "pre")
    require(prep["rows"] == project["prep"]["rows"], "solutions")
    state["trial"] = {"config": c}
    state["checks"] = {"ok": True, "failures": [], "maxErrorPct": None, "action": ""}
    independent_study(state)
    recorded = next(s for s in project["methodStudies"] if s.get("automatic"))
    new = state["trial"]["study"]
    for key in ("rows", "seeds", "selected", "n"):
        require(recorded[key] == new[key], "study " + key)
    require(state["checks"]["evaluation"] == evidence["evaluation"], "evaluation summary")
    for phase in ("forecast", "pre", "verify"):
        if phase == "pre":
            state["trial"]["prep"] = prep
        measure_stage(state, phase)
        require(state["checks"][phase] == evidence[phase], phase + " checks")
        require(state["trial"][phase] == project[phase], phase + " observations")
    require(state["checks"]["ok"] and evidence["ok"], "quality decision")
    return len(state["candidates"]), evidence["maxErrorPct"]


def load_review(folder, project_id=None):
    path = (folder / "pilot.sqlite").resolve(strict=True)
    conn = sqlite3.connect(path.as_uri() + "?mode=ro", uri=True)
    try:
        require(conn.execute("PRAGMA integrity_check").fetchone() == ("ok",), "SQLite integrity")
        require(not conn.execute("PRAGMA foreign_key_check").fetchall(), "foreign keys")
        if project_id:
            row = conn.execute("SELECT body FROM projects WHERE id=?", (project_id,)).fetchone()
        else:
            row = conn.execute(
                "SELECT body FROM projects WHERE json_extract(body, '$.designer.autonomous')=1 ORDER BY updated DESC LIMIT 1"
            ).fetchone()
        if not row:
            raise ValueError("No matching automated review")
        return json.loads(row[0])
    finally:
        conn.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--project-id")
    ns = parser.parse_args()
    count, bias = verify(load_review(ns.folder, ns.project_id))
    print(f"PASS {count} candidates, max error {bias:.4g}%, simulation replay only")


if __name__ == "__main__":
    main()
