u() { su user -c "export XDG_RUNTIME_DIR=/run/user/10000; $*"; }
A=alsa_output.platform-sound.HiFi__Speaker__sink
mount -t debugfs d /sys/kernel/debug 2>/dev/null
D=/sys/kernel/debug
set_c() { amixer -q -c0 cset name="$1" "$2" 2>&1 | head -n 1; }
play() {
 echo; echo "== $1: $2 Hz"
 speaker-test -D plughw:0,1 -c 2 -r 48000 -t sine -f $2 -S 40 -l 0 > /tmp/st.log 2>&1 & p=$!
 sleep 3
 grep -E 'state|hw_ptr' /proc/asound/card0/pcm1p/sub0/status | tr '\n' ' '; echo
 if [ -n "$3" ]; then
  cat $D/asoc/*/*/dapm/* $D/asoc/*/dapm/* 2>/dev/null | grep -E ': On' | grep -iE 'wsa|spk|multimedia2|stream1' | cut -c1-70 | head -n 24
  for r in $D/regmap/sdw*; do echo "amp ${r##*/}"
   grep -E '^(3402|3403|3406|3407|3409|3410|3413|3414|3422|3427|344b|346c|346d|3483|3484):' $r/registers | tr '\n' ' '; echo; done
  grep -E '(wsa|va|lpass|LPASS|mclk|fsgen|tx_core|WSA)' $D/clk/clk_summary | cut -c1-75 | head -n 20
 fi
 sleep 5; kill $p; wait $p 2>/dev/null; grep -iE 'error|fail|busy' /tmp/st.log | head -n 3; sleep 2
}
u "pactl suspend-sink $A 1; pactl list sinks" | grep -E 'Name|Mute|State' | head -n 6
dmesg | grep -iE 'wsa|swr|soundwire|sdw|q6apm|q6prm|gprsvc|audio|snd|asoc' | tail -n 20
for d in /sys/bus/soundwire/devices/sdw:*; do echo "${d##*/} $(cat $d/status 2>/dev/null) dev $(cat $d/device_number 2>/dev/null)"; done
aplay -l | grep card
amixer -c0 contents | grep -E "name=|: values" | sed 's/.*name=//' | paste - - | grep -E 'Spkr|WSA|MultiMedia[12]' | cut -c1-90
dmesg -c > /dev/null
play "1 as it is now" 400 full
for s in Left Right; do set_c "Spkr$s COMP Switch" 0; done
play "2 without compander" 700
for s in Left Right; do set_c "Spkr$s COMP Switch" 0; set_c "Spkr$s BOOST Switch" 0; done
play "3 without boost" 1000
for s in Left Right; do set_c "Spkr$s BOOST Switch" 1; set_c "Spkr$s COMP Switch" 1; done
set_c "WSA_COMP1 Switch" 1; set_c "WSA_COMP2 Switch" 1
play "4 both companders" 1400
set_c "WSA_COMP1 Switch" 0; set_c "WSA_COMP2 Switch" 0
echo; dmesg | tail -n 15; u "pactl suspend-sink $A 0"; echo "== done"
