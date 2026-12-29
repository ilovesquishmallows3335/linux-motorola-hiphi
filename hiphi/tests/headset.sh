J=${1:?Bluetooth address of the headset}
u() { su user -c "export XDG_RUNTIME_DIR=/run/user/10000; $*"; }
sig() { timeout 5 btmgmt conn-info $J < /dev/null; }
try() {
 bluetoothctl power off > /dev/null; sleep 3; bluetoothctl power on > /dev/null; sleep 3
 for n in 1 2 3; do
  bluetoothctl info $J | grep -q "Connected: yes" && break
  timeout 25 bluetoothctl connect $J | tail -n 1; sleep 5
 done
 sleep 4; s=$(u "pactl list short sinks" | grep -m1 bluez | cut -f2)
 echo "output: ${s:-none}"; sig
 [ -n "$s" ] && u "pactl set-default-sink $s; pactl set-sink-volume $s 60%; timeout 15 paplay -d $s /usr/share/sounds/alsa/Front_Right.wav" && echo PLAYED
 sig
}
echo "== Wi-Fi on"; try
echo "== Wi-Fi off"; nmcli radio wifi off; sleep 3; try; nmcli radio wifi on
dmesg | grep -iE 'bluetooth|hci' | tail -n 15; echo "== done"
