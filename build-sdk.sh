#!/usr/bin/env bash
# Build packages offline when JSON_TARBALL points to the pinned json-c archive.
# Requires a matching OpenWrt APK SDK unpacked on a Linux filesystem.
set -euo pipefail
: "${SDK:?Set SDK to an unpacked OpenWrt SDK}"
src="$(cd "$(dirname "$0")" && pwd)"
dest="$(realpath -m "${1:-dist}")"
export SDK="$(realpath "$SDK")"
export STAGING_DIR=$(echo "$SDK"/staging_dir/target-*)
export STAGING_DIR_HOST="$SDK"/staging_dir/host
export PATH="$STAGING_DIR_HOST/bin:$PATH"
cc=$(echo "$SDK"/staging_dir/toolchain-*/bin/*-openwrt-linux-gcc)
if [[ ! -x "$cc" || ! -d "$STAGING_DIR" || ! -x "$STAGING_DIR_HOST/bin/apk" ]]; then
    echo "Expected a musl OpenWrt 25.12 APK SDK with one target." >&2; exit 1
fi
root="$(mktemp -d)"
trap 'rm -rf -- "$root"' EXIT
tarball="$root/json-c-0.18-nodoc.tar.gz"
if [[ -n "${JSON_TARBALL:-}" ]]; then
    cp "$JSON_TARBALL" "$tarball"
else
    curl -fsSL --retry 2 -o "$tarball" https://sources.openwrt.org/json-c-0.18-nodoc.tar.gz
fi
echo "602cdefc1d2aab8318fc0814b7ce7d59e72514d4276ca3eff92f35f86cf1c160  $tarball" | sha256sum -c -
mkdir "$root/src"
tar -xf "$tarball" -C "$root/src" --strip-components=1
export JSONDIR="$root/prefix"
cpu=$("$cc" -dumpmachine | cut -d- -f1)
cmake -S "$root/src" -B "$root/build" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DCMAKE_C_COMPILER="$cc" -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR="$cpu" \
    -DDISABLE_EXTRA_LIBS=TRUE -DBUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX="$JSONDIR"
cmake --build "$root/build" -j4 --target install
bash "$src/package.sh" "$dest"
(cd "$dest" && sha256sum listforge-*.apk luci-app-listforge-*.apk)
