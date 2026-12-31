#!/usr/bin/env bash
# Build a portable AppImage of `livim` from the tree that `cmake --install` produces for .deb and .rpm.
# glibc floor: the AppImage bundles everything except glibc and GPU/GL drivers, so build on the
# oldest distro you want to support (e.g. an Ubuntu 22.04 container).
#
# Usage: packaging/make-appimage.sh [<build-preset-dir> [<config>]]   (defaults: build/gcc Release)
# Needs patchelf and zsync. Overrides: OUTPUT, VERSION.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ASSETS_DIR="$REPO_ROOT/packaging/assets"
TOOLS_DIR="$REPO_ROOT/packaging/.tools"
BUILD_DIR="$REPO_ROOT/${1:-build/gcc}"
CONFIG="${2:-Release}"
APPDIR="$BUILD_DIR/AppDir"

[ "$(uname -m)" = x86_64 ] || { echo "error: only x86_64 is supported"; exit 1; }
command -v zsyncmake >/dev/null || { echo "error: zsyncmake not found (install zsync)"; exit 1; }
[ -x "$BUILD_DIR/$CONFIG/livim" ] || { echo "error: no livim binary in $BUILD_DIR/$CONFIG (build it first, e.g. cmake --build --preset gcc-app)"; exit 1; }

VERSION="${VERSION:-$(sed -n 's/^[[:space:]]*project([[:space:]]*LiViM[[:space:]]\+VERSION[[:space:]]\+\([0-9.]\+\).*/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -1)}"
[ -n "$VERSION" ] || { echo "error: could not read version from CMakeLists.txt (set VERSION=...)"; exit 1; }
OUT_FILE="${OUTPUT:-$REPO_ROOT/dist/LiViM-$VERSION-x86_64.AppImage}"

# Dated releases with checksums: the `continuous` builds of these projects change without notice.
fetch_tool() { # <name> <sha256> <url> -> tool path on stdout
    local out="$TOOLS_DIR/$1"
    if ! echo "$2  $out" | sha256sum --check --status 2>/dev/null; then
        mkdir -p "$TOOLS_DIR"
        curl -fsSL --retry 3 "$3" -o "$out"
        echo "$2  $out" | sha256sum --check --quiet >&2
        chmod +x "$out"
    fi
    echo "$out"
}
LINUXDEPLOY="$(fetch_tool linuxdeploy-20251107-x86_64.AppImage \
    c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d \
    https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage)"
APPIMAGETOOL="$(fetch_tool appimagetool-1.9.1-x86_64.AppImage \
    ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 \
    https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage)"
RUNTIME="$(fetch_tool runtime-20251108-x86_64 \
    2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d \
    https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64)"

export APPIMAGE_EXTRACT_AND_RUN=1   # the tools are AppImages themselves; containers have no FUSE

rm -rf "$APPDIR"
cmake --install "$BUILD_DIR" --config "$CONFIG" --prefix "$APPDIR/usr" --strip
install -Dm644 -t "$APPDIR/usr/share/metainfo" "$ASSETS_DIR/io.github.tschnz.livim.metainfo.xml"

# Adds the system libraries that .deb declares as dependencies instead (xcb, xkbcommon).
"$LINUXDEPLOY" --appdir "$APPDIR" \
    --executable "$APPDIR/usr/bin/livim" \
    --deploy-deps-only "$APPDIR/usr/Qt6/plugins" \
    --desktop-file "$ASSETS_DIR/livim.desktop" \
    --icon-file "$ASSETS_DIR/livim.png"

# AppImages take these from the system: https://github.com/AppImageCommunity/pkg2appimage/blob/master/excludelist
rm -f "$APPDIR"/usr/lib/lib{expat,fontconfig,freetype,harfbuzz,z}.so*

# AppImageUpdate looks for the .zsync next to the AppImage of the latest GitHub release.
# appimagetool writes the .zsync into the working directory.
mkdir -p "$(dirname "$OUT_FILE")"
cd "$(dirname "$OUT_FILE")"
VERSION="$VERSION" "$APPIMAGETOOL" --runtime-file "$RUNTIME" \
    --updateinformation "gh-releases-zsync|tschnz|Live-Video-Magnification|latest|LiViM-*-x86_64.AppImage.zsync" \
    "$APPDIR" "$OUT_FILE"

[ -f "$OUT_FILE.zsync" ] || { echo "error: $OUT_FILE.zsync was not generated"; exit 1; }
echo "done -> $OUT_FILE"
