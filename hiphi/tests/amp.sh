P=/sys/bus/platform; W=3250000.soundwire; D=/sys/kernel/debug
mount -t debugfs d $D 2>/dev/null
c() { amixer -q -c0 cset name="$1" "$2" 2>&1 | head -n 1; }
st() { echo "-- $1"; for d in /sys/bus/soundwire/devices/sdw:*; do echo "${d##*/} $(cat $d/status)"; done
 grep -hE '^0x(014|500|101c|1048|1090):' $D/soundwire/*/qualcomm-sdw/qualcomm-registers | tr '\n' ' '; echo; }
st "before"
su user -c 'XDG_RUNTIME_DIR=/run/user/10000 pactl suspend-sink alsa_output.platform-sound.HiFi__Speaker__sink 1'
for d in 3240000.codec 33f0000.codec 3440000.pinctrl; do echo on > $P/devices/$d/power/control; done
dmesg -c > /dev/null
echo $W > $P/drivers/qcom-soundwire/unbind; sleep 2
echo $W > $P/drivers/qcom-soundwire/bind
echo on > $P/devices/$W/power/control
for d in /sys/bus/soundwire/devices/sdw:*; do echo on > $d/power/control; done
sleep 8; st "after restart"
aplay -l | grep -c MultiMedia2
c "WSA_CODEC_DMA_RX_0 Audio Mixer MultiMedia2" 1
for s in Left Right; do
 c "Spkr$s PA Volume" 12; c "Spkr$s WSA MODE" 0; c "Spkr$s VISENSE Switch" 0
 c "Spkr$s DAC Switch" 1; c "Spkr$s COMP Switch" 1; c "Spkr$s BOOST Switch" 1
done
c "WSA RX0 MUX" AIF1_PB; c "WSA RX1 MUX" AIF1_PB; c "WSA_RX0 INP0" RX0; c "WSA_RX1 INP0" RX1
echo "LISTEN NOW"
timeout 12 speaker-test -D plughw:0,1 -c 2 -r 48000 -t sine -f 600 -S 40 -l 0 > /tmp/st.log 2>&1 & sleep 5
st "playing"
for r in $D/regmap/sdw*; do grep -E '^(3402|3403|3410|3413|3414|3422|3427|3483|3484):' $r/registers | tr '\n' ' '; echo; done
wait; tail -n 2 /tmp/st.log; dmesg | tail -n 20; echo "== done"
