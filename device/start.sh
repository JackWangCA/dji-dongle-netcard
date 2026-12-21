#!/bin/sh
# Starts the network-card service. Safe to run more than once.
. /data/netcard/lib.sh

# Free the internal AT channel (the UART bridge holds it; nothing is wired to the UART).
kill $(pidof quectel-uart-ddp) 2>/dev/null

# Stop any copy of ours that's already running.
[ -s "$RUN/httpd.pid" ] && kill "$(cat "$RUN/httpd.pid")" 2>/dev/null
[ -s "$RUN/netcardd.pid" ] && kill "$(cat "$RUN/netcardd.pid")" 2>/dev/null
rm -f "$RUN/blocked"

# Offer the internet route only while data is allowed (see lan_route in lib.sh).
if data_allowed; then lan_route on; else lan_route off; fi

touch "$CONF/httpd.conf"
setsid "$D/netcardd.sh" </dev/null > "$RUN/netcardd.log" 2>&1 &
echo $! > "$RUN/netcardd.pid"

# Serve the page only on the USB side (192.168.225.1), never on the cellular side.
(
    i=0
    while ! ip -4 addr show bridge0 2>/dev/null | grep -q "inet 192.168.225.1/"; do
        i=$((i + 1)); [ $i -gt 120 ] && exit 1; sleep 1
    done
    setsid httpd -f -p 192.168.225.1:80 -h "$D/www" -c "$CONF/httpd.conf" -r "Network card" </dev/null >/dev/null 2>&1 &
    echo $! > "$RUN/httpd.pid"
) &
