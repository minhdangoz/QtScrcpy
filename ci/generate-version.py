#!/usr/bin/env python3
"""Use a release tag, the nearest reachable version tag, or the checked-in version."""
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parent.parent
VERSION_FILE = ROOT / "QtScrcpy/appversion"


def version_from_tag(tag):
    match = re.fullmatch(r"v?(\d+\.\d+\.\d+)(?:[-+][0-9A-Za-z.-]+)?", tag)
    return match.group(1) if match else None


def main():
    tag = os.environ.get("GITHUB_REF_NAME", "") if os.environ.get("GITHUB_REF_TYPE") == "tag" else ""
    if tag:
        version = version_from_tag(tag)
        if not version:
            raise SystemExit(f"Invalid release tag: {tag}; expected vMAJOR.MINOR.PATCH")
    else:
        result = subprocess.run(
            ["git", "describe", "--tags", "--abbrev=0", "--match", "v[0-9]*"],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        version = version_from_tag(result.stdout.strip()) if result.returncode == 0 else None
        version = version or VERSION_FILE.read_text(encoding="utf-8").strip()
        if not re.fullmatch(r"\d+\.\d+\.\d+", version):
            raise SystemExit("QtScrcpy/appversion must contain MAJOR.MINOR.PATCH")
    VERSION_FILE.write_text(version + "\n", encoding="utf-8")
    print(f"QtScrcpy version: {version}")


if __name__ == "__main__":
    main()
