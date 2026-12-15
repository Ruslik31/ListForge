#!/usr/bin/env bash
# Run only against the pinned disposable x86-64 OpenWrt root, without a network.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
img=openwrt-25.12.5-x86-64-rootfs.tar.gz
sha=2dae4250b1b742062ed5787adcdc9dd6d26c7f69f94ced46548eb512d5957e8a
if [[ -n ${OPENWRT_TAR:-} ]]; then
    cp "$OPENWRT_TAR" "$work/$img"
else
    curl -fsSL --retry 3 --max-time 100 "https://downloads.openwrt.org/releases/25.12.5/targets/x86/64/$img" -o "$work/$img"
fi
echo "$sha  $work/$img" | sha256sum -c -
root="$work/root"
mkdir "$root"
tar -xzf "$work/$img" -C "$root"
install -m 755 root/usr/libexec/listforge-* "$root/usr/libexec/"
install -m 644 tests/detour.sh "$root/tmp/lf-test.sh"
touch "$root/dev/null" "$root/dev/urandom" "$root/tmp/.listforge-sandbox"
runner=(unshare -Urnmpf --kill-child)
if [[ $EUID -eq 0 ]]; then
    # Ubuntu runners restrict unprivileged user namespaces.
    runner=(unshare -nmpf --kill-child)
fi
timeout -k 5 45 "${runner[@]}" bash -eu -c '
    mount --make-rprivate /
    mount -t proc proc "$1/proc"
    for dev in null urandom; do mount --bind "/dev/$dev" "$1/dev/$dev"; done
    exec chroot "$1" /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin LC_ALL=C /bin/sh /tmp/lf-test.sh
' -- "$root"
