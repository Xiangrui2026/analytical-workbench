"""Stage the optional pure Python PDF reader for the isolated worker.

Uses an already installed distribution. No network or pip actions at build time.
Only the package sources and the distribution license enter the runtime tree.
"""

from __future__ import annotations

import argparse
import importlib.metadata
import shutil
from pathlib import Path


def stage(root):
    try:
        package = importlib.metadata.distribution("pypdf")
    except importlib.metadata.PackageNotFoundError:
        print("pypdf unavailable, PDF text import disabled")
        return False
    if not package.files:
        raise RuntimeError("pypdf is missing distribution metadata")
    copied = 0
    for file in package.files:
        path = Path(file)
        if path.is_absolute() or ".." in path.parts:
            continue
        if path.parts[0] == "pypdf" and (path.suffix == ".py" or path.name == "py.typed"):
            dest = root / path
            copied += 1
        elif path.name == "LICENSE" and path.parts[0].startswith("pypdf-"):
            dest = root / "pypdf-LICENSE.txt"
        else:
            continue
        dest.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(file.locate(), dest)
    if not copied or not (root / "pypdf-LICENSE.txt").is_file():
        raise RuntimeError("Incomplete PDF reader distribution")
    (root / "pypdf-version.txt").write_text(package.version + "\n", encoding="ascii")
    print(f"Staged pypdf {package.version}")
    return True


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("dest", type=Path)
    stage(parser.parse_args().dest)
