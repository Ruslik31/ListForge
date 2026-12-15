#!/usr/bin/env bash
# Build the two APKs for one package architecture. Always check the selected SDK.
set -euo pipefail
arch=${1:?Specify the package architecture from ci/targets.tsv}
dest=$(realpath -m "${2:-dist}")
cd "$(dirname "$0")/.."
version=$(cat VERSION)
record=$(awk -v a="$arch" '$1 !~ /^#/ && $2==a {print $0}' ci/targets.tsv)
[[ -n $record ]] || { echo "Unknown architecture: $arch" >&2; exit 1; }
read -r target expected sha file <<< "$record"
[[ $expected == "$arch" ]]
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
archive="$tmp/sdk.tar.zst"
if [[ -n ${SDK_TARBALL:-} ]]; then
    archive=$(realpath "$SDK_TARBALL")
else
    curl -fsSL --retry 4 --retry-all-errors --connect-timeout 20 --max-time 240 \
        "https://downloads.openwrt.org/releases/25.12.5/targets/$target/$file" -o "$archive"
fi
echo "$sha  $archive" | sha256sum -c -
export SDK="$tmp/sdk"
mkdir "$SDK"
tar --zstd -xf "$archive" -C "$SDK" --strip-components=1
bash build-sdk.sh "$tmp/packages"
check() {
    local pkg=$1 cpu=$2
    "$SDK/staging_dir/host/bin/apk" adbdump "$tmp/packages/$pkg-$version.apk" > "$tmp/meta"
    grep -Fxq "  name: $pkg" "$tmp/meta"
    grep -Fxq "  version: $version" "$tmp/meta"
    grep -Fxq "  arch: $cpu" "$tmp/meta"
}
check listforge "$arch"
check luci-app-listforge noarch
mkdir -p "$dest"
install -m 644 "$tmp/packages/listforge-$version.apk" "$dest/listforge-$arch-$version.apk"
install -m 644 "$tmp/packages/luci-app-listforge-$version.apk" "$dest/"
