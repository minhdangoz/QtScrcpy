#!/usr/bin/env bash
source "$(dirname "$0")/../common.sh"
publish_dir=${1:?Usage: publish_for_mac.sh directory x64/arm64 [build-mode]}
cpu_arch=${2:?Missing architecture}
build_mode=${3:-Release}
check_build_mode "$build_mode"
case "$cpu_arch" in
    x64) resolve_qt clang_64 ;;
    arm64) resolve_qt macos ;;
    *) echo "Unknown architecture: $cpu_arch" >&2; exit 1 ;;
esac
# Preserve the historical script-relative destination argument.
if [[ "$publish_dir" != /* ]]; then publish_dir="$project_root/ci/mac/$publish_dir"; fi
app="$publish_dir/QtScrcpy.app"
[[ ! -e "$app" ]] || { echo "Destination exists: $app" >&2; exit 1; }
mkdir -p "$publish_dir"
cp -R "$project_root/output/$cpu_arch/$build_mode/QtScrcpy.app" "$app"
cp -R "$project_root/keymap" "$app/Contents/MacOS/"
chmod +x "$app/Contents/MacOS/adb" "$app/Contents/MacOS/sndcpy.sh"
macdeployqt "$app" -always-overwrite
# Ad-hoc signing is required to launch the arm64 bundle after deployment.
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
