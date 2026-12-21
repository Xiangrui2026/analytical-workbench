"""Black-box acceptance test for new, independently exportable reports."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from verify_bundle import replay, verify


def check_routes(reports):
    lots = [verify(f.parent, True) for f in reports]
    routes = {(d["config"]["profile"], d["config"]["prepMode"], bool(d.get("basis"))) for d in lots}
    if len(lots) != 4 or routes != {
        ("copper", "auto", False),
        ("copper", "manual", True),
        ("acid", "manual", False),
        ("acid", "auto", True),
    }:
        raise ValueError("Missing pilot/batch execution combination")
    if len({d.get("basis", d["approval"])["hash"] for d in lots}) != 2:
        raise ValueError("Method revision changed during reuse")
    hand = next(d for d in lots if d["config"]["profile"] == "copper" and d.get("basis"))
    # Recompute from the archived operator form. No synthesized replacements.
    hand["runs"][0]["manualInput"]["cu_read"]["sample"] += 0.1
    try:
        replay(hand)
    except ValueError as exc:
        if "Replay mismatch" in str(exc):
            return
        raise
    raise ValueError("Inconsistent original reading was accepted")


def main(executable, mode="--showcase"):
    with tempfile.TemporaryDirectory() as scratch:
        root = Path(scratch) / "测定与归档"
        subprocess.run(
            [executable, mode, root],
            check=True,
            timeout=155,
            env=dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1"),
        )
        reports = list(root.glob("reports/*/*/SHA256SUMS"))
        if mode == "--assay-test":
            if len(reports) != 3:
                raise ValueError("Missing composed exports")
            data = [verify(f.parent, True) for f in reports]
            if not all(d["config"]["profile"] == "composed" and d["summary"]["ok"] for d in data):
                raise ValueError("Composed report incomplete")
            routine = next(d for d in data if "basis" in d and d["config"]["prepMode"] == "auto")
            manual = next(d for d in data if d["config"]["prepMode"] == "manual")
            if len(manual["runs"]) != 2 or any("manualInput" not in v for v in manual["runs"]):
                raise ValueError("Missing composed manual inputs")
            primary = next(d for d in data if "basis" not in d)
            if routine["basis"]["hash"] != primary["approval"]["hash"] or routine["config"]["x1"] != 35:
                raise ValueError("Approved method changed during reuse")
            if not {"P33", "S16"} <= {r["id"] for r in primary["bibliography"]}:
                raise ValueError("Assay references")
            return
        if mode == "--design-test":
            return check_routes(reports)
        if len(reports) != 3:
            raise ValueError("Expected three reports")
        lots = [verify(f.parent, True) for f in reports]
        if len({lot["batchId"] for lot in lots}) != 3:
            raise ValueError("Duplicate batches")
        if len({lot["prep"]["ticket"] for lot in lots}) != 3:
            raise ValueError("Reused calibration")
        if len({lot.get("basis", lot["approval"])["hash"] for lot in lots}) != 1:
            raise ValueError("No common plan")
        # Corrupt only a fresh test fixture. Audit must reject it.
        (reports[0].parent / "summary.csv").write_text("truncated", encoding="utf8")
        try:
            verify(reports[0].parent)
        except ValueError as error:
            if "Checksum" in str(error):
                return
            raise
        raise ValueError("Corrupted export was accepted")


if __name__ == "__main__":
    main(*sys.argv[1:])
