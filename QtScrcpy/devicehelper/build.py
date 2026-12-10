#!/usr/bin/env python3
"""Regenerate the bundled app catalog DEX from Java source using an Android SDK."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", default=os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME"))
    parser.add_argument("--api", default="28", help="compile SDK API level (default: 28)")
    parser.add_argument("--build-tools", default="35.0.1")
    args = parser.parse_args()
    if not args.sdk:
        parser.error("Set ANDROID_SDK_ROOT/ANDROID_HOME or pass --sdk")
    sdk = Path(args.sdk).resolve()
    android_jar = sdk / "platforms" / ("android-" + args.api) / "android.jar"
    d8 = sdk / "build-tools" / args.build_tools / ("d8.bat" if os.name == "nt" else "d8")
    source_dir = Path(__file__).resolve().parent
    destination = source_dir.parent / "res" / "devicehelper" / "app-catalog.dex"
    with tempfile.TemporaryDirectory(prefix="qtscrcpy-catalog-") as directory:
        classes = Path(directory) / "classes"
        dex = Path(directory) / "dex"
        classes.mkdir()
        dex.mkdir()
        subprocess.run(["javac", "--release", "8", "-Xlint:-options", "-classpath", str(android_jar),
                        "-d", str(classes), str(source_dir / "AppCatalog.java")], check=True)
        subprocess.run([str(d8), "--min-api", "21", "--lib", str(android_jar),
                        "--output", str(dex), *map(str, sorted(classes.rglob("*.class")))], check=True)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(dex / "classes.dex", destination)
    print(f"Generated {destination} ({destination.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
