"""Black-box acceptance test for new, independently exportable reports."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from verify_bundle import verify


def main(executable):
    with tempfile.TemporaryDirectory() as scratch:
        root = Path(scratch) / "测定与归档"
        subprocess.run(
            [executable, "--showcase", root],
            check=True,
            timeout=155,
            env=dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1"),
        )
        reports = list(root.glob("reports/*/*/SHA256SUMS"))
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
    main(sys.argv[1])
