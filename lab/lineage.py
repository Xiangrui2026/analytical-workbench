"""Version the analytical contract independently from the desktop user interface."""

from __future__ import annotations

import platform
from functools import lru_cache
from hashlib import sha256
from pathlib import Path

# Bump compatibility only when the meaning of a saved procedure changes.
EXECUTION_CONTRACT = "cp-method/3"
ROOT = Path(__file__).resolve().parent
SOURCES = (
    "catalog.json",
    "assays.py",
    "assay_plan.py",
    "assay_design.py",
    "assay_readings.py",
    "profile.json",
    "protocol.py",
    "simulation.py",
    "sample_path.py",
    "titration.py",
    "endpoint.py",
    "optics.py",
    "measurement.py",
    "review.py",
    "relay.py",
    "lineage.py",
    "design_loop.py",
    "design_contract.py",
    "method_evaluation.py",
    "planner.py",
    "intake.py",
    "instruments.py",
    "sop_guide.py",
    "precision_sim.py",
    "standardization.py",
    "drivers.py",
    "activity.py",
    "vector_store.py",
)


@lru_cache(maxsize=1)
def fingerprint():
    files = {name: sha256((ROOT / name).read_bytes()).hexdigest() for name in SOURCES}
    digest = sha256("".join(f"{k} {v}\n" for k, v in sorted(files.items())).encode()).hexdigest()
    return {
        "version": "cp-lab/3",
        "contract": EXECUTION_CONTRACT,
        "python": platform.python_version(),
        "digest": digest,
        "files": files,
    }


def require_compatible(saved):
    if saved and saved.get("contract") != EXECUTION_CONTRACT:
        raise ValueError("仿真接口与原方案不兼容。请在方案库派生新设计并复核。")
