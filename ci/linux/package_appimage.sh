#!/usr/bin/env bash
source "$(dirname "$0")/../common.sh"
build_mode=${1:-Release}
check_build_mode "$build_mode"
resolve_qt gcc_64
qmake_bin=${QMAKE:-$(command -v qmake)}
[[ -x "$qmake_bin" ]] || { echo "qmake not found" >&2; exit 1; }

binary_dir="$project_root/output/x64/$build_mode"
package_dir="$project_root/output/appimage"
appdir="$package_dir/QtScrcpy.AppDir"
[[ -x "$binary_dir/QtScrcpy" ]] || { echo "Build QtScrcpy first" >&2; exit 1; }
# Remove only the staging tree owned by this packager.
rm -rf "$appdir"
mkdir -p "$appdir/usr/bin" "$appdir/usr/share/applications" \
    "$appdir/usr/share/icons/hicolor/256x256/apps"
for payload in QtScrcpy adb scrcpy-server sndcpy.sh sndcpy.apk; do
    cp "$binary_dir/$payload" "$appdir/usr/bin/"
done
chmod +x "$appdir/usr/bin/adb" "$appdir/usr/bin/sndcpy.sh"
cp -R "$project_root/keymap" "$project_root/config" "$appdir/usr/share/"
convert "$project_root/QtScrcpy/res/image/tray/logo.png" -resize 256x256 \
    "$appdir/usr/share/icons/hicolor/256x256/apps/QtScrcpy.png"
cat > "$appdir/usr/share/applications/QtScrcpy.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=QtScrcpy
Comment=Display and control Android devices
Exec=QtScrcpy
Icon=QtScrcpy
Categories=Utility;
Terminal=false
DESKTOP
cat > "$appdir/AppRun" <<'APPRUN'
#!/usr/bin/env bash
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
export LD_LIBRARY_PATH="$HERE/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$HERE/usr/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="$HERE/usr/plugins/platforms"
export PATH="$HERE/usr/bin:$PATH"
export QTSCRCPY_ADB_PATH="$HERE/usr/bin/adb"
export QTSCRCPY_SERVER_PATH="$HERE/usr/bin/scrcpy-server"
export QTSCRCPY_KEYMAP_PATH="$HERE/usr/share/keymap"
export QTSCRCPY_CONFIG_PATH="$HERE/usr/share/config"
exec "$HERE/usr/bin/QtScrcpy" "$@"
APPRUN
chmod +x "$appdir/AppRun"

tools_dir=${QTSCRCPY_DEPLOY_TOOLS_DIR:-"$project_root/build/appimage-tools"}
mkdir -p "$tools_dir"
for tool in linuxdeploy linuxdeploy-plugin-qt; do
    tool_path="$tools_dir/$tool-x86_64.AppImage"
    if [[ ! -x "$tool_path" ]]; then
        curl --fail --location --retry 3 \
            "https://github.com/linuxdeploy/$tool/releases/download/continuous/$tool-x86_64.AppImage" \
            --output "$tool_path"
        chmod +x "$tool_path"
    fi
done
export PATH="$tools_dir:$PATH"
export QMAKE="$qmake_bin"
export APPIMAGE_EXTRACT_AND_RUN=1
export ARCH=x86_64
export VERSION
VERSION=$(cat "$project_root/QtScrcpy/appversion")
export OUTPUT=QtScrcpy-x86_64.AppImage
cd "$package_dir"
# A Qt deployment failure must fail packaging; never publish a partial fallback.
"$tools_dir/linuxdeploy-x86_64.AppImage" --appdir "$appdir" --plugin qt \
    --executable "$appdir/usr/bin/QtScrcpy" --executable "$appdir/usr/bin/adb" \
    --desktop-file "$appdir/usr/share/applications/QtScrcpy.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/256x256/apps/QtScrcpy.png" --output appimage
[[ -s "$OUTPUT" && -f "$appdir/usr/plugins/platforms/libqxcb.so" ]]
echo "AppImage created: $package_dir/$OUTPUT"
