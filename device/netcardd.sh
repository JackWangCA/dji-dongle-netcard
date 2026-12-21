#!/bin/sh
# Background watcher: counts data, starts a new period on the reset day,
# and enforces the on/off switch and the limit every few seconds.
. /data/netcard/lib.sh

last=-1           # last modem counter seen (sent+received bytes)
saved_at=0
dirty=0
missing=0
last_resume=$(dmesg | grep CONTROLLER_RESUME_EVENT | tail -n1)
used=$(usage_used)
period=$(sed -n 2p "$STATE/usage" 2>/dev/null)

period_key() {
    # The month the current period started in, as YYYY-MM. Needs a real clock:
    # before the network sets the time the modem thinks it's 1980.
    y=$(date +%Y); m=$(date +%m); d=$(date +%d)
    [ "$y" -ge 2024 ] || { echo ""; return; }
    day=$(conf reset_day 1)
    m=${m#0}; d=${d#0}
    if [ "$d" -lt "$day" ]; then m=$((m - 1)); [ $m -eq 0 ] && { m=12; y=$((y - 1)); }; fi
    printf '%04d-%02d\n' "$y" "$m"
}

save() {
    printf '%s\n%s\n' "$used" "$period" > "$STATE/usage.tmp" && mv "$STATE/usage.tmp" "$STATE/usage"
    saved_at=$(cut -d. -f1 /proc/uptime); dirty=0
}

while :; do
    if [ -e "$RUN/usage_reset" ]; then rm -f "$RUN/usage_reset"; used=0; save; fi

    c=$(at "AT+QGDCNT?" 2>/dev/null | sed -n 's/^+QGDCNT: *\([0-9]*\),\([0-9]*\).*/\1 \2/p')
    if [ -n "$c" ]; then
        set -- $c
        now=$(( $1 + $2 ))
        if [ "$last" -ge 0 ]; then
            if [ "$now" -ge "$last" ]; then delta=$((now - last)); else delta=$now; fi
            if [ "$delta" -gt 0 ]; then used=$((used + delta)); dirty=1; fi
        fi
        last=$now
    fi

    key=$(period_key)
    if [ -n "$key" ] && [ "$key" != "$period" ]; then
        [ -n "$period" ] && used=0
        period=$key; save
    fi

    t=$(cut -d. -f1 /proc/uptime)
    if [ $dirty -eq 1 ] && [ $((t - saved_at)) -ge 120 ]; then save; fi
    printf '%s\n%s\n' "$used" "$period" > "$RUN/usage.live"

    apply_data
    led_apply

    # After the USB connection wakes from sleep, some computers (seen on a Mac)
    # leave the dongle's network adapter marked inactive until the link is
    # re-announced. Drop and restore the link once after each wake-up.
    resume=$(dmesg | grep CONTROLLER_RESUME_EVENT | tail -n1)
    if [ -n "$resume" ] && [ "$resume" != "$last_resume" ]; then
        [ -n "$last_resume" ] && { sleep 3; ip link set ecm0 down; sleep 2; ip link set ecm0 up; }
        last_resume=$resume
    fi

    # Keep the address server alive: without it the page can't be reached.
    if pidof dnsmasq >/dev/null; then save_dnsmasq_cmd
    else
        missing=$((missing + 1)); [ $missing -ge 3 ] && { start_dnsmasq; missing=0; }
    fi
    sleep 5
done
