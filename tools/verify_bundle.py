"""Read-only verification of an exported ChemPilot directory.

Compare the archive manifest, per-run CSV, aggregate numbers, QC rules, RIS
and (if pypdf is installed) report content. Replay synthetic readings with
the checked-in simulator on request. Does not load code from the archive.
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import statistics
import sys
from hashlib import sha256
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from lineage import fingerprint
from measurement import run, summarize
from protocol import checked
from simulation import prepare

FILES = {
    "raw.json",
    "ChemPilot.pdf",
    "SOP.pdf",
    "references.ris",
    "summary.csv",
    "observations.csv",
    "quality.csv",
    "curves.csv",
}


def require(result, message):
    if not result:
        raise ValueError(message)


def compare(value, expected, label, relative=6e-8):
    if expected is None:
        require(value in (None, "", "—"), label)
    else:
        require(math.isclose(float(value), float(expected), rel_tol=relative, abs_tol=1e-11), label)


def manifest(directory):
    found = set()
    for line in (directory / "SHA256SUMS").read_text("utf8").splitlines():
        digest, name = line.split("  ", 1)
        require(name in FILES and name not in found, "Unknown or duplicated manifest entry")
        target = directory / name
        require(not target.is_symlink(), f"Unexpected symlink: {name}")
        require(sha256(target.read_bytes()).hexdigest() == digest, f"Checksum mismatch: {name}")
        found.add(name)
    require(found == FILES, "Missing manifest entries")


def read_csv(directory, name):
    with (directory / (name + ".csv")).open(encoding="utf-8-sig", newline="") as stream:
        yield from csv.DictReader(stream)


def stages(data):
    for stage in ("forecast", "pre", "verify"):
        if stage in data:
            yield stage, data[stage]["runs"], data[stage]["summary"]
    yield "batch", data["runs"], data["summary"]


def compare_tables(path, d):
    configs = d["config"]
    source = d["origin"]
    require(d["approval"]["origin"] == source, "Approval source differs from batch")
    require(bool(d.get("basis")) == bool(configs.get("routine")), "Lot lineage mismatch")
    if d.get("basis"):
        require(
            not any(k in d for k in ("forecast", "pre", "verify", "photo", "document")),
            "Stale source data",
        )
        require(d["approval"]["plan"] == d["basis"]["hash"], "Source plan mismatch")
    counts = list(read_csv(path, "summary"))
    require(len(counts) == len(d["summary"]["stats"]), "Summary size")
    for row, item in zip(counts, d["summary"]["stats"], strict=True):
        require(
            row["metric"] == item["id"] and row["origin"] == source and row["unit"] == item["unit"],
            "Metric or units",
        )
        require(int(row["n"]) == len(d["runs"]) == item["n"], "Replicate count")
        for key, label in (("mean", "mean"), ("sd", "sd"), ("rsd_pct", "rsd"), ("u_scenario", "u")):
            compare(row[key], item.get(label), f"Summary mismatch {item['id']} {key}")
        values = [
            next(o["value"] for o in r["observations"] if o["id"] == item["id"]) for r in d["runs"]
        ]
        if None not in values:
            compare(item["mean"], statistics.fmean(values), "Independent mean")
            if len(values) > 1:
                compare(item["sd"], statistics.stdev(values), "Independent SD")
        require(row["threshold"] == item["decision"], "Decision mismatch")
    readings = list(read_csv(path, "observations"))
    qcs = list(read_csv(path, "quality"))
    i = q = 0
    for stage, runs, _summary in stages(d):
        for pos, r in enumerate(runs):
            require(pos == r["index"] and r["stage"] == stage, "Repeated or missing step")
            if stage == "batch":
                require(r["runId"] == f"{d['batchId']}/{pos}", "Run ID")
            for obs in r["observations"]:
                row = readings[i]
                i += 1
                require(
                    (row["stage"], row["id"], int(row["run"]), row["unit"], row["origin"])
                    == (stage, obs["id"], pos + 1, obs["unit"], r["origin"]),
                    "Observation index",
                )
                compare(row["value"], obs["value"], "Observation")
                compare(row["assigned"], obs.get("assigned"), "Verification target")
            for test in r["qc"]:
                row = qcs[q]
                q += 1
                require(
                    row["stage"] == stage
                    and row["test"] == test["name"]
                    and row["pass"] == ("是" if test["ok"] else "否"),
                    "QC trace",
                )
                compare(row["value"], test.get("value"), "QC value")
    aggregate = [(stage, t) for stage, _, summary in stages(d) for t in summary.get("qc", [])]
    require(len(qcs) == q + len(aggregate) and i == len(readings), "Extra or missing records")
    for row, (stage, check) in zip(qcs[q:], aggregate, strict=True):
        require(
            row["stage"] == stage and row["test"] == check["name"] and row["run"] == "aggregate",
            "Aggregate QC",
        )
        compare(row["value"], check.get("value"), "Aggregate value")
    curve_rows = 0
    for row in read_csv(path, "curves"):
        require(None not in row and row["field_1"] != "", "Malformed curve row")
        curve_rows += 1
    expected_rows = 0
    for _, runs, _ in stages(d):
        for r in runs:
            for record in r["raw"].values():
                for part in record.get("components", []):
                    expected_rows += (
                        len(part["points"])
                        + 1
                        + sum(
                            role in part["signals"]
                            for role in ("sample", "reference", "spike", "negative", "end")
                        )
                    )
                expected_rows += sum(len(record.get(k, [])) for k in ("scan", "points", "standards"))
                expected_rows += sum(
                    isinstance(record.get(k), list) for k in ("sample", "ref", "spike", "end")
                )
                expected_rows += sum(len(trace["trace"]) + 1 for trace in record.get("raw", []))
    require(expected_rows == curve_rows, "Curve completeness")
    citations = (path / "references.ris").read_text("utf8")
    require(citations.count("ER  - ") == len(d["bibliography"]), "Bibliography count")
    for paper in d["bibliography"]:
        require("ID  - " + paper["id"] + "\n" in citations, "Missing citation")
    require(len(d["runs"]) == configs["n"] or not d["summary"]["ok"], "Partial batch released")


def check_pdf(path, d):
    try:
        from pypdf import PdfReader
    except ImportError:
        return False
    for name in ("SOP.pdf", "ChemPilot.pdf"):
        pdf = PdfReader(path / name)
        content = "".join("".join((p.extract_text() or "").split()) for p in pdf.pages)
        require(d["approval"]["hash"] in content, "Approval hash missing from " + name)
        require("".join(d["config"]["sample"].split()) in content, "Sample missing")
        if d.get("basis"):
            require(d["basis"]["hash"] in content, "Plan ID missing")
        if name == "ChemPilot.pdf":
            require(d["batchId"] in content, "Missing batch ID")
            for stat in d["summary"]["stats"]:
                if stat.get("mean") is not None:
                    require(format(stat["mean"], ".7g") in content, "PDF mean differs for " + stat["id"])
    return True


def replay(data):
    c = checked(data["config"])
    require(data["origin"] in ("SIMULATED", "MIXED_UNVERIFIED"), "Unknown origin")
    require(
        data["design"]["engine"]["digest"] == fingerprint()["digest"], "Use the archived engine revision"
    )
    inputs = data["prep"].get("manualInput")
    require(
        (inputs is not None) == (c["prepMode"] == "manual"), "Missing or unexpected manual preparation"
    )
    fresh = prepare(c, "batch" if c.get("routine") else "pre", inputs)
    require(
        fresh["rows"] == data["prep"]["rows"] and fresh["source"] == data["prep"]["source"],
        "Preparation replay",
    )
    for stage, runs, summary in stages(data):
        prep = prepare(c, "forecast") if stage == "forecast" else fresh
        redone = []
        for pos, observed in enumerate(runs):
            manual = observed.get("manualInput")
            required = (
                stage != "forecast"
                and bool(data["design"].get("manual"))
                and (c["titMode"] == "manual" or c.get("uvMode") == "manual")
            )
            require((manual is not None) == required, "Missing or unexpected manual readings")
            result = run(c, stage, pos, prep, manual)
            if stage == "batch":
                require(result["origin"] == data["origin"], "Batch origin differs from input")
            for key in ("observations", "qc", "raw", "ok", "origin"):
                require(observed[key] == result[key], f"Replay mismatch {stage} {pos} {key}")
            redone.append(result)
        require(summarize(c, redone) == summary, "Summary replay " + stage)


def verify(path, rerun=False):
    manifest(path)
    data = json.loads((path / "raw.json").read_bytes())
    compare_tables(path, data)
    pdf = check_pdf(path, data)
    if rerun:
        replay(data)
    print(
        f"PASS {data['config']['sample']}  n={len(data['runs'])}  PDF={'checked' if pdf else 'hash only'}  replay={rerun}"
    )
    return data


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument(
        "--replay",
        action="store_true",
        help="Recompute with the identical engine and archived manual inputs",
    )
    args = parser.parse_args()
    results = list(args.directory.rglob("SHA256SUMS"))
    if not results:
        parser.error("No ChemPilot report folders found")
    for file in results:
        verify(file.parent, args.replay)
