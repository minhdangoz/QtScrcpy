#!/usr/bin/env bash
# Shared by the Unix build and packaging entry points.
set -euo pipefail

project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)

check_build_mode() {
    case "$1" in
        Release|Debug|MinSizeRel|RelWithDebInfo) ;;
        *) echo "Unknown build mode: $1" >&2; exit 1 ;;
    esac
}

resolve_qt() {
    # QT_ROOT_DIR is exported by install-qt-action; ENV_QT_PATH also accepts
    # the legacy version directory (for example, ~/Qt/5.15.2).
    qt_root=${QT_ROOT_DIR:-${ENV_QT_PATH:-}}
    if [[ -n "$qt_root" && ! -d "$qt_root/lib/cmake" ]]; then
        qt_root="$qt_root/$1"
    fi
    if [[ -n "$qt_root" ]]; then
        [[ -d "$qt_root/lib/cmake" ]] || { echo "Qt not found: $qt_root" >&2; exit 1; }
        export PATH="$qt_root/bin:$PATH"
    fi
}
