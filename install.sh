#!/bin/sh
# Installs (or updates) the network-card service on a dongle reachable over ADB.
# Run ./build.sh first. Turn ADB on once with tools/unlock_adb.py.
#
# Changes on the dongle:
#   /data/netcard/                 everything we run (writable data partition)
#   /etc/init.d/netcard            starts /data/netcard/start.sh at boot   } system partition,
#   /etc/rc5.d/S99netcard          link to it                             } remounted
#   /etc/dnsmasq.conf              link to /data/netcard/dnsmasq.conf     } read-write briefly
# Undo with ./uninstall.sh.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"
[ -x out/lpac ] && [ -x out/atc ] || { echo "Run ./build.sh first."; exit 1; }

adb wait-for-device
host=$(adb shell uname -n | tr -d '\r')
[ "$host" = mdm9607 ] || { echo "The ADB device is '$host', not the dongle's modem (mdm9607). Stopping."; exit 1; }

echo "Copying files…"
adb shell 'mkdir -p /data/netcard'
adb push device/. /data/netcard/ >/dev/null
adb push out/lpac out/atc /data/netcard/ >/dev/null
adb shell 'cd /data/netcard && chmod 755 lpac atc *.sh www/cgi-bin/api'
# Until the service writes it, offer no internet route (mobile data starts off).
adb shell '[ -s /data/netcard/dnsmasq.conf ] || printf "# Written by the network-card service. Mobile data: off\ndhcp-option=3\n" > /data/netcard/dnsmasq.conf'

echo "Adding the boot hook…"
adb shell 'mount -o remount,rw / && {
cat > /etc/init.d/netcard <<"HOOK"
#!/bin/sh
# Starts the network-card service from /data/netcard. Removed by uninstall.sh.
case "$1" in
  start|"") [ -x /data/netcard/start.sh ] && /data/netcard/start.sh >/dev/null 2>&1 & ;;
esac
exit 0
HOOK
chmod 755 /etc/init.d/netcard
ln -sf ../init.d/netcard /etc/rc5.d/S99netcard
[ -e /etc/dnsmasq.conf ] && [ ! -L /etc/dnsmasq.conf ] && mv /etc/dnsmasq.conf /etc/dnsmasq.conf.orig
ln -sf /data/netcard/dnsmasq.conf /etc/dnsmasq.conf
sync; }; mount -o remount,ro /'

echo "Starting…"
adb shell '/data/netcard/start.sh </dev/null >/dev/null 2>&1; sleep 3'
sleep 6
if adb shell 'ps | grep -q "[n]etcardd" && ps | grep -q "[h]ttpd -f -p 192.168.225.1"'; then :; else
    echo "The service didn't start; see /tmp/netcard/netcardd.log on the dongle."; exit 1; fi
echo "Done. Open http://192.168.225.1 on the device the dongle is plugged into."
echo "Mobile data starts off; turn it on in Settings."
