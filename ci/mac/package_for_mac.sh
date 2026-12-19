#!/usr/bin/env bash
source "$(dirname "$0")/../common.sh"
publish_dir=${1:-"$project_root/ci/build"}
[[ -d "$publish_dir/QtScrcpy.app" ]] || { echo "Missing QtScrcpy.app: $publish_dir" >&2; exit 1; }
# hdiutil is provided by macOS, so packaging needs no global Python packages.
staging=$(mktemp -d)
trap 'rm -rf "$staging"' EXIT
cp -R "$publish_dir/QtScrcpy.app" "$staging/"
ln -s /Applications "$staging/Applications"
hdiutil create -volname QtScrcpy -srcfolder "$staging" -ov -format UDZO "$publish_dir/QtScrcpy.dmg"
hdiutil verify "$publish_dir/QtScrcpy.dmg"
