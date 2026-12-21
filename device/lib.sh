# Shared helpers for the network-card service (busybox ash).
D=/data/netcard
CONF=$D/conf
STATE=$D/state
RUN=/tmp/netcard
mkdir -p "$CONF" "$STATE" "$RUN"

# Settings with defaults. Mobile data starts OFF so nothing is used until you turn it on.
conf() { if [ -s "$CONF/$1" ]; then cat "$CONF/$1"; else echo "$2"; fi; }
setconf() { printf '%s\n' "$2" > "$CONF/$1.tmp" && mv "$CONF/$1.tmp" "$CONF/$1"; }

at() { "$D/atc" "$@"; }
lpac() {
    flock /tmp/netcard-at.lock env LPAC_APDU=at_csim LPAC_APDU_AT_DEVICE=/dev/smd9 "$D/lpac" "$@" 2>"$RUN/lpac.err"
}

# Data is allowed when the switch is on and the limit (if any) isn't reached.
data_allowed() {
    [ "$(conf data off)" = on ] || return 1
    limit=$(conf limit 0)
    [ "$limit" -gt 0 ] 2>/dev/null || return 0
    used=$(usage_used)
    [ "$used" -lt "$limit" ]
}

usage_used() { if [ -s "$STATE/usage" ]; then sed -n 1p "$STATE/usage"; else echo 0; fi; }

# Cut or restore traffic for the plugged-in device. The modem keeps its own
# connection either way, so this page and eSIM downloads still work.
block_forwarding() {
    echo 0 > /proc/sys/net/ipv4/ip_forward
    for f in /proc/sys/net/ipv6/conf/*/forwarding; do echo 0 > "$f"; done 2>/dev/null
}
allow_forwarding() {
    echo 1 > /proc/sys/net/ipv4/ip_forward
    echo 1 > /proc/sys/net/ipv6/conf/all/forwarding 2>/dev/null
}

# Whether devices on the USB side are offered the dongle as their internet route.
# /etc/dnsmasq.conf links to this file, so the setting holds whenever Quectel's
# manager (re)starts dnsmasq. With no route offered, a plugged-in computer keeps
# using its own Wi-Fi or Ethernet while mobile data is off.
lan_route() {
    want=$1
    if [ "$want" = off ]; then body='dhcp-option=3'; else body='# route offered'; fi
    [ "$(sed -n 2p "$D/dnsmasq.conf" 2>/dev/null)" = "$body" ] && [ "$2" != force ] && return 0
    printf '# Written by the network-card service. Mobile data: %s\n%s\n' "$want" "$body" > "$D/dnsmasq.conf.tmp" &&
        mv "$D/dnsmasq.conf.tmp" "$D/dnsmasq.conf"
    restart_dnsmasq
    # Briefly drop the USB network link so the plugged-in device asks for a new
    # address now instead of when its lease runs out.
    ip link set ecm0 down 2>/dev/null; sleep 2; ip link set ecm0 up 2>/dev/null
}
# Quectel's manager starts dnsmasq with its own arguments; we keep a copy of
# them so we can restart it (to apply our setting) or bring it back if it dies.
save_dnsmasq_cmd() {
    pid=$(pidof dnsmasq | cut -d' ' -f1)
    [ -n "$pid" ] && tr '\0' ' ' < /proc/$pid/cmdline > "$RUN/dnsmasq.cmd"
}
start_dnsmasq() {
    [ -s "$RUN/dnsmasq.cmd" ] || return 1
    for try in 1 2 3; do
        $(cat "$RUN/dnsmasq.cmd") 2>/dev/null
        sleep 1
        pidof dnsmasq >/dev/null && return 0
    done
    return 1
}
restart_dnsmasq() {
    save_dnsmasq_cmd
    pid=$(pidof dnsmasq | cut -d' ' -f1)
    if [ -n "$pid" ]; then
        kill "$pid"
        i=0; while [ -d /proc/$pid ] && [ $i -lt 50 ]; do usleep 100000; i=$((i + 1)); done
    fi
    start_dnsmasq
}

# The modem can hold a data connection that ql_manager doesn't track (seen:
# PDP 1 active on rmnet_data0 while ql_manager said Disconnected), so judge
# by the interface's address.
wan_ip() { ip -4 addr show rmnet_data0 2>/dev/null | sed -n 's/.*inet \([0-9.]*\).*/\1/p' | head -n1; }
hang_up() {
    ql_manager_cli data_call down 1 v4 >/dev/null 2>&1
    sleep 2
    [ -n "$(wan_ip)" ] && at "AT+CGACT=0,1" >/dev/null 2>&1
    return 0
}

apply_data() {
    if data_allowed; then
        if [ -e "$RUN/blocked" ]; then
            rm -f "$RUN/blocked"
            allow_forwarding
            ql_manager_cli data_call up 1 v4 >/dev/null 2>&1
            lan_route on
        fi
    else
        if [ ! -e "$RUN/blocked" ]; then
            touch "$RUN/blocked"
            hang_up
            lan_route off
        fi
        block_forwarding
    fi
}

# Status light. The DJI dongle's light is driven by quectel_daemon: a DJI thread
# on GPIO 1015 (paused while /tmp/factory_led_test exists) and the modem's
# network light on GPIO 1018. Pins are active-low (0 = lit). "Off" pauses the
# thread, sets 1015 high and un-exports 1018 so the daemon can't drive it.
# "On" undoes that; the full stock pattern returns at the next restart.
G=/sys/class/gpio
led_apply() {
    want=$(conf led on)
    if [ "$want" = off ]; then
        # Re-assert every loop: quectel_daemon re-creates its pins after restarts.
        [ -e /tmp/factory_led_test ] || touch /tmp/factory_led_test
        [ "$(cat $G/gpio1015/value 2>/dev/null)" = 1 ] || echo 1 > $G/gpio1015/value 2>/dev/null
        [ -d $G/gpio1018 ] && echo 1018 > $G/unexport 2>/dev/null
    elif [ "$(cat "$RUN/led" 2>/dev/null)" = off ]; then
        # Only when switching back on, so other users of the light are left alone.
        rm -f /tmp/factory_led_test
        if [ ! -d $G/gpio1018 ]; then
            echo 1018 > $G/export 2>/dev/null; echo out > $G/gpio1018/direction 2>/dev/null; echo 1 > $G/gpio1018/value 2>/dev/null
        fi
    fi
    echo "$want" > "$RUN/led"
    return 0
}

# Bring the data call up just for an eSIM download, even if mobile data is off.
# Forwarding to the plugged-in device stays blocked. Prints "temp" if it had
# to connect (so the caller hangs up afterwards).
data_up_for_download() {
    [ -n "$(wan_ip)" ] && return 0
    ql_manager_cli data_call up 1 v4 >/dev/null 2>&1
    i=0
    while [ $i -lt 40 ]; do
        sleep 1; i=$((i + 1))
        [ -n "$(wan_ip)" ] && { echo temp; return 0; }
    done
    data_allowed || hang_up
    return 1
}
