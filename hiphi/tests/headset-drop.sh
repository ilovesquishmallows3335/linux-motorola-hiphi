J=${1:?Bluetooth address of the headset}
u() { su user -c "export XDG_RUNTIME_DIR=/run/user/10000; $*"; }
btmon > /tmp/btmon.log 2>&1 & m=$!
nmcli -t -f ACTIVE,FREQ,SIGNAL dev wifi | grep ^yes
timeout 25 bluetoothctl connect $J | tail -n 1; sleep 6
for i in $(seq 20); do
 s=$(u "pactl list short sinks" | grep -m1 bluez | cut -f2)
 echo "$i ${s:-NOT CONNECTED} $(timeout 5 btmgmt conn-info $J < /dev/null | grep -i rssi)"
 [ -n "$s" ] || break
 u "timeout 8 paplay -d $s /usr/share/sounds/alsa/Front_Right.wav"; sleep 2
done
kill $m; grep -aE "Disconnect Complete|Reason:|Hardware Error" /tmp/btmon.log | tail -n 8
dmesg | grep -iE 'bluetooth|hci' | tail -n 10; echo "== done"
