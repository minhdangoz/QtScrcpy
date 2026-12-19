#!/usr/bin/env bash
source "$(dirname "$0")/../common.sh"
build_mode=${1:-Release}
check_build_mode "$build_mode"
resolve_qt gcc_64
build_dir=${QTSCRCPY_BUILD_DIR:-"$project_root/build/linux-$build_mode"}
cmake_args=()
if [[ -n "$qt_root" ]]; then
    cmake_args+=("-DCMAKE_PREFIX_PATH=$qt_root")
fi
cmake -S "$project_root" -B "$build_dir" \
    "-DCMAKE_BUILD_TYPE=$build_mode" "${cmake_args[@]}" "${@:2}"
cmake --build "$build_dir" --config "$build_mode" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
