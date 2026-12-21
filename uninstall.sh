#!/bin/sh
# Removes the boot hook and the dnsmasq link, and stops the service.
# Pass --all to also delete /data/netcard (settings and usage history).
set -eu
adb wait-for-device
adb shell '
for f in /tmp/netcard/httpd.pid /tmp/netcard/netcardd.pid; do [ -s $f ] && kill $(cat $f) 2>/dev/null; done
mount -o remount,rw / && {
  rm -f /etc/rc5.d/S99netcard /etc/init.d/netcard
  [ -L /etc/dnsmasq.conf ] && rm -f /etc/dnsmasq.conf
  [ -e /etc/dnsmasq.conf.orig ] && mv /etc/dnsmasq.conf.orig /etc/dnsmasq.conf
  sync; }; mount -o remount,ro /
echo 1 > /proc/sys/net/ipv4/ip_forward'
if [ "${1:-}" = --all ]; then adb shell 'rm -rf /data/netcard /tmp/netcard'; fi
echo "Removed. Restart the dongle (unplug and replug) to bring Quectel's services back to stock."
