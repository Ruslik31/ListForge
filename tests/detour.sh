#!/bin/sh
# Runs inside tests/openwrt.sh's disposable root with test doubles for services.
set -eu
[ "$0" = /tmp/lf-test.sh ] && [ -f /tmp/.listforge-sandbox ] || exit 99
D=/tmp/dnsmasq.lab.d
M="$D/detour-list-all-policies.conf"
G="$D/00-listforge-guard.conf"
F=/usr/libexec/listforge-guard
B=/usr/libexec/listforge-detour
S=/tmp/listforge-state
P=/etc/listforge/lists
O=/tmp/listforge/out/ai/current
mkdir -p "$D" "$S" "$P" "$O" /tmp/run/ubus /usr/libexec/detour /etc/detour/lists /tmp/detour/lists
cat >/etc/config/dhcp <<'EOF'
config dnsmasq 'lab'
 option confdir '/tmp/dnsmasq.lab.d'
EOF
cat >/etc/config/detour <<'EOF'
config main 'main'
 option enabled '1'
config exit 'vpn'
 option id '3'
 option device 'tunnel0'
config policy 'p_ai'
 option id '10'
 list exit 'vpn'
 option on_down 'block'
config list 'domains'
 option policy 'p_ai'
 option file '/tmp/listforge/out/ai/current/domains.txt'
config list 'addresses'
 option policy 'p_ai'
 option file '/tmp/listforge/out/ai/current/cidr.txt'
 option kind 'auto'
config list 'bad'
 option policy 'p_ai'
 option file '/tmp/listforge/out/ai/current/domains.txt'
 option kind 'cidr'
config list 'mixed'
 option policy 'p_ai'
 option file '/tmp/listforge/out/ai/current/domains.txt'
 list url 'https://test.invalid/list'
config list 'plain'
 option policy 'p_ai'
 option file '/tmp/listforge/out/ai/current/plain.txt'
EOF
echo '{"id":"ai","enabled":true,"protect":"safe.example\nexact.example\nx.parent.example"}' >"$P/ai.json"
echo '{"storage":"/tmp/listforge","detour":true,"reserve":8}' >/etc/listforge/storage.json
echo safe.example >"$O/domains.txt"
echo 192.0.2.0/24 >"$O/cidr.txt"
cat >/usr/libexec/detour/lists-update <<'EOF'
#!/bin/sh
echo "$*" >> /tmp/updates
for n in "$@"; do
 echo '{"ok":true}' > "/tmp/detour/lists/$n.status"
 echo sample > "/tmp/detour/lists/$n.data"
 echo snap > "/etc/detour/lists/$n.snap"
done
EOF
cat >/usr/libexec/detour/dnsmasq-restart <<'EOF'
#!/bin/sh
echo restart >> /tmp/restarts
EOF
chmod +x /usr/libexec/detour/*
"$B" sync
"$B" sync
test "$(cat /tmp/updates)" = "domains addresses"
ucode /usr/libexec/listforge-policies detour /tmp/listforge > /tmp/plan
test "$(jsonfilter -i /tmp/plan -e '@.policies[0].lists[*]')" = ai
echo 'OK: Auto domain and CIDR, ignored mixed URL, wrong type and noncanonical output'
# The status API runs over real local ubus. Only test the generated files here.
mkdir -p /tmp/mocks
for bin in ip nft; do
 printf '#!/bin/sh\nexit 0\n' >"/tmp/mocks/$bin"
 chmod +x "/tmp/mocks/$bin"
done
export PATH="/tmp/mocks:$PATH"
ubusd &
sleep 1
cat >/tmp/status.uc <<'EOF'
import * as ubus from 'ubus';
import * as uloop from 'uloop';
uloop.init();
const c = ubus.connect();
const h = c.publish('detour', {
 status:{call:()=>({policies:[{id:10,enabled:true,on_down:'block',active:'vpn'}],
                     exits:[{name:'vpn',device:'tunnel0',id:3,enabled:true,up:true,healthy:true,last_ok:1}]}),args:{}}
});
uloop.run();
EOF
ucode /tmp/status.uc &
sleep 1
ubus call detour status >/dev/null
cat >"$M" <<'EOF'
nftset=/safe.example/4#inet#detour#dom4_p10,6#inet#detour#dom6_p10
nftset=/api.safe.example/exact.example/unrelated.example/4#inet#detour#dom4_p10,4#inet#detour#dom4_p90,6#inet#detour#dom6_p90
nftset=/parent.example/4#inet#detour#dom4_p7
nftset=/unsafe.example/4#inet#detour#dom4_p8
EOF
ucode "$F" boot
grep -qx 'address=/safe.example/' "$G"
! grep -q '^nftset=' "$G" || exit 20
test ! -e /tmp/restarts
ucode "$F" update
test "$(jsonfilter -i "$S/guard.state" -e '@.ai')" = vpn
for name in api.safe.example exact.example; do
 line=$(grep -F "nftset=/$name/" "$G")
 for target in guard4_10 guard6_10 dom4_p10 dom4_p90 dom6_p90; do
  echo "$line" |grep -q "#$target"
 done
done
grep -F 'nftset=/x.parent.example/' "$G" |grep -q '#dom4_p7'
if grep -qE 'unrelated|unsafe' "$G";then exit 21;fi
cp "$G" /tmp/accepted
ucode "$F" poll
test "$(wc -l </tmp/restarts)" = 1
sed 's/api.safe.example/new.safe.example/' "$M" >"$D/.next"
mv "$D/.next" "$M"
ucode "$F" poll
grep -F 'nftset=/new.safe.example/' "$G" |grep -q '#guard4_10'
if grep -q 'api.safe.example' "$G";then exit 22;fi
test "$(wc -l </tmp/restarts)" = 2
echo 'OK: cold boot, exact overlap, parent and child, external DNS update, no extra restart'
mv "$M" "$D/detour-list-legacy.conf"
ucode "$F" poll
test "$(wc -l </tmp/restarts)" = 2
rm "$D/detour-list-legacy.conf"
ucode "$F" poll
grep -F 'nftset=/safe.example/' "$G" |grep -q '#dom4_p10'
if grep -q '#dom4_p90' "$G";then exit 23;fi
test "$(wc -l </tmp/restarts)" = 3
echo 'OK: legacy Detour and removal of the final DNS list'
