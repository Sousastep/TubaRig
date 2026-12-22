#!/usr/bin/env bash
# tubarig-render --bench on a Raspberry Pi, with temperature, clock speed, fan and throttling
# logged beside it (PLAN_PI 13a). Args go to --bench. The log: $BENCH_LOG, else bench-monitor.csv
# in build-linux/. get_throttled: 0x0 = no undervoltage, clock capping or throttling since boot.
set -u
cd "$(dirname "$0")/.."
log="${BENCH_LOG:-build-linux/bench-monitor.csv}"
echo "time,temp_c,arm_mhz,throttled,fan_rpm" > "$log"
monitor() {
    while true; do
        t=$(($(cat /sys/class/thermal/thermal_zone0/temp) / 100))
        mhz=$(($(vcgencmd measure_clock arm | cut -d= -f2) / 1000000))
        fan=$(cat /sys/class/hwmon/hwmon*/fan1_input 2>/dev/null | head -1)
        echo "$(date +%T),$((t / 10)).$((t % 10)),$mhz,$(vcgencmd get_throttled | cut -d= -f2),${fan:-}" >> "$log"
        sleep "${BENCH_LOG_EVERY:-5}"
    done
}
monitor & pid=$!
trap 'kill $pid 2>/dev/null' EXIT
echo "governor $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor), before: $(vcgencmd get_throttled) $(vcgencmd measure_temp)"
./build-linux/tubarig-render --bench "$@"
status=$?
awk -F, 'NR > 1 { n++; if ($2 > hot) hot = $2; if (min == "" || $3 < min) min = $3; if ($3 > max) max = $3; sum += $3; if ($5 > fan) fan = $5; last = $4 }
    END { printf "  Pi: hottest %.1f C, clock %d-%d MHz (average %d), fan up to %d rpm, throttled=%s, %d readings\n", hot, min, max, n ? sum / n : 0, fan, last, n }' "$log"
exit $status
