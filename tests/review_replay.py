"""Exercise review-only UI and reject an altered simulated measurement."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from verify_review import load_review, verify


def main(executable):
    with tempfile.TemporaryDirectory() as work:
        root = Path(work) / "多组分审核"
        subprocess.run(
            [executable, "--review-example", root],
            env=dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1"),
            timeout=85,
            check=True,
        )
        project = load_review(root)
        if "approval" in project or "runs" in project or not (root / "SOP-review.pdf").exists():
            raise ValueError("The simulation must wait at review")
        verify(project)
        project["pre"]["runs"][0]["observations"][0]["value"] += 1
        try:
            verify(project)
        except ValueError as exc:
            if "pre observations" in str(exc):
                return
            raise
        raise ValueError("Modified pilot was accepted")


if __name__ == "__main__":
    main(sys.argv[1])
