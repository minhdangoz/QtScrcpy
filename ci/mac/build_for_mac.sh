#!/usr/bin/env bash
source "$(dirname "$0")/../common.sh"
build_mode=${1:-Release}
cpu_arch=${2:-arm64}
check_build_mode "$build_mode"
case "$cpu_arch" in
    x64) cmake_arch=x86_64; qt_kit=clang_64; deployment_target=10.15 ;;
    arm64) cmake_arch=arm64; qt_kit=macos; deployment_target=11.0 ;;
    *) echo "Unknown architecture: $cpu_arch" >&2; exit 1 ;;
esac
resolve_qt "$qt_kit"
build_dir=${QTSCRCPY_BUILD_DIR:-"$project_root/build/mac-$cpu_arch-$build_mode"}
cmake_args=()
if [[ -n "$qt_root" ]]; then
    cmake_args+=("-DCMAKE_PREFIX_PATH=$qt_root")
fi
cmake -S "$project_root" -B "$build_dir" \
    "-DCMAKE_BUILD_TYPE=$build_mode" "-DCMAKE_OSX_ARCHITECTURES=$cmake_arch" \
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=$deployment_target" "${cmake_args[@]}" "${@:3}"
cmake --build "$build_dir" --config "$build_mode" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
bundle="$project_root/output/$cpu_arch/$build_mode/QtScrcpy.app"
actual_target=$(/usr/libexec/PlistBuddy -c 'Print :LSMinimumSystemVersion' "$bundle/Contents/Info.plist")
[[ "$actual_target" == "$deployment_target" ]] || { echo "Unexpected bundle minimum macOS: $actual_target" >&2; exit 1; }
lipo "$bundle/Contents/MacOS/QtScrcpy" -verify_arch "$cmake_arch"
