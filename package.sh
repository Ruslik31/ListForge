#!/bin/bash
set -euo pipefail
: "${SDK:?Set SDK to an unpacked OpenWrt 25.12 SDK}" "${JSONDIR:?Set JSONDIR to the target json-c prefix}"
root="$(cd "$(dirname "$0")" && pwd)"
dest="$(realpath -m "$1")"
mkdir -p "$dest"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
cd "$root"
export STAGING_DIR=$(echo "$SDK"/staging_dir/target-*)
export STAGING_DIR_HOST="$SDK"/staging_dir/host
export PATH="$STAGING_DIR_HOST/bin:$PATH"
cc=$(echo "$SDK"/staging_dir/toolchain-*/bin/*-openwrt-linux-gcc)
arch=${STAGING_DIR##*/target-}
arch=${arch%_musl*}
arch=${arch//+/_}
[[ -x $cc && -d $STAGING_DIR && $arch =~ ^[[:alnum:]_-]+$ ]] || { echo "Unsupported SDK layout" >&2; exit 1; }
core="$work/core"
ui="$work/ui"
install -d "$core/usr/libexec/rpcd" "$ui"
"$cc" -Os -D_GNU_SOURCE -D_FORTIFY_SOURCE=2 -I"$JSONDIR/include" -std=c11 -Wall -Wextra -Werror -fstack-protector-strong -fPIE -pie -Wl,-z,now,-z,relro -o "$core/usr/libexec/rpcd/listforge" src/*.c -L"$JSONDIR/lib" -ljson-c -s
cp -r root/etc root/lib "$core/"
cp root/usr/libexec/listforge-{detour,policies,guard} "$core/usr/libexec/"
mkdir -p "$ui/usr"
cp -r root/usr/share "$ui/usr/"
cp -r root/www "$ui/"
find "$work" -type d -exec chmod 755 {} +
find "$work" -type f -exec chmod 644 {} +
chmod 755 "$core/etc/init.d/listforge" "$core/usr/libexec/rpcd/listforge" "$core/usr/libexec/listforge-"{detour,policies,guard}
version=$(cat "$root/VERSION")
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+-r[0-9]+$ ]] || { echo "Invalid VERSION" >&2; exit 1; }
pack(){
 local p="$1" arch="$2" deps="$3" desc="$4" files="$5"; shift 5
 fakeroot bash -c 'chown -R 0:0 "$1"; shift; exec apk mkpkg "$@"' -- "$files" --info "name:$p" --info "version:$version" --info "description:$desc" --info "arch:$arch" --info "license:MIT" --info "origin:listforge" --info "maintainer:ListForge" --info "depends:$deps" --files "$files" --output "$dest/$p-$version.apk" "$@"
}
pack listforge "$arch" 'libc libgcc1 libjson-c5 curl ca-bundle rpcd' 'Bounded-memory list compiler with dependency tracking' "$core" --script "post-install:scripts/post-install" --script "post-upgrade:scripts/post-install" --script "pre-deinstall:scripts/pre-deinstall"
pack luci-app-listforge noarch 'listforge luci-base' 'LuCI for ListForge' "$ui" --script "post-install:scripts/luci-reload" --script "post-upgrade:scripts/luci-reload" --script "post-deinstall:scripts/luci-reload"
