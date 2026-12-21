"""Opt-in official DeepSeek smoke run on the bundled synthetic water task.

This is never invoked by builds or automated tests. Requires an interactive
console. Pass the application path and a new workspace directory only.
"""

import argparse
import getpass
import os
import subprocess
import sys
import warnings
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    if not sys.stdin.isatty() or not args.program.is_file() or args.folder.exists():
        parser.error("Use a terminal, an existing ChemPilot binary and a fresh output directory.")
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1")
    warnings.simplefilter("error", getpass.GetPassWarning)
    secret = getpass.getpass("DeepSeek API key (hidden, synthetic trial only): ").strip()
    if not 10 <= len(secret) < 500 or not secret.isascii() or any(ch.isspace() for ch in secret):
        parser.error("Invalid input.")
    task = subprocess.run(
        [args.program.resolve(), "--deepseek-trial", args.folder.resolve()],
        input=(secret + chr(10)).encode("ascii"),
        capture_output=True,
        env=env,
        timeout=450,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    for line in task.stderr.decode("utf8", "replace").splitlines():
        if line.startswith(("REVIEW OK", "Stopped at")):
            print(line.replace(secret, "[redacted]")[:180])
    if task.returncode:
        print("Trial incomplete. No automatic retry.")
        return 1
    print("Human review pending.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
