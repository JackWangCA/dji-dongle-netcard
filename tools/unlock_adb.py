#!/usr/bin/env python3
"""Turn on ADB (a root shell over USB) on a first-generation DJI Cellular Dongle.

The dongle has a Quectel modem that keeps ADB locked behind a challenge code.
This script talks to the modem's AT port over USB (no driver needed), reads the
challenge, computes the unlock code with the method published for Quectel EG25
modems (igem's qadbkey-unlock, https://xnux.eu/devices/feature/qadbkey-unlock.c),
enters it, and switches the ADB interface on. Unplug and replug the dongle
afterwards for the change to take effect.

Nothing else is changed. To turn ADB off again, run with --off.

Needs: pip install pyusb libusb-package, and openssl on PATH.
"""
import subprocess
import sys
import time

import usb.core
import usb.util

try:
    import libusb_package
    BACKEND = libusb_package.get_libusb1_backend()
except Exception:
    BACKEND = None

IDS = [(0x2CA3, 0x4006), (0x2C7C, 0x0125)]  # DJI factory ID, plain Quectel EG25 ID
AT_INTERFACE = 2


def open_port():
    for vid, pid in IDS:
        dev = usb.core.find(idVendor=vid, idProduct=pid, backend=BACKEND)
        if dev is not None:
            break
    else:
        sys.exit("No DJI Cellular Dongle found. Check the cable carries data.")
    intf = dev.get_active_configuration()[(AT_INTERFACE, 0)]
    if dev.is_kernel_driver_active(AT_INTERFACE) if sys.platform.startswith("linux") else False:
        dev.detach_kernel_driver(AT_INTERFACE)
    usb.util.claim_interface(dev, AT_INTERFACE)
    bulk = lambda d: usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == d
                                              and usb.util.endpoint_type(e.bmAttributes) == usb.util.ENDPOINT_TYPE_BULK)
    return dev, bulk(usb.util.ENDPOINT_OUT), bulk(usb.util.ENDPOINT_IN)


def at(out, inp, cmd, timeout=3.0):
    try:
        while True:
            inp.read(4096, timeout=100)
    except usb.core.USBError:
        pass
    out.write((cmd + "\r").encode())
    buf, end = b"", time.time() + timeout
    while time.time() < end and b"OK\r\n" not in buf and b"ERROR" not in buf:
        try:
            buf += bytes(inp.read(4096, timeout=300))
        except usb.core.USBError:
            pass
    lines = [l.strip() for l in buf.decode(errors="replace").splitlines()]
    return [l for l in lines if l and l != cmd]


def main():
    off = "--off" in sys.argv
    dev, out, inp = open_port()
    try:
        ident = " ".join(at(out, inp, "ATI"))
        print("Modem:", ident)
        if "QDC507" not in ident and "EG25" not in ident:
            sys.exit("This isn't the modem this script was written for. Stopping without changes.")
        cfg = next((l for l in at(out, inp, 'AT+QCFG="usbcfg"') if l.startswith("+QCFG:")), None)
        if not cfg:
            sys.exit("Couldn't read the USB configuration. Stopping without changes.")
        fields = cfg.split(",")[1:]          # vid, pid, diag, nmea, at, modem, net, adb, uac
        if len(fields) != 9:
            sys.exit(f"Unexpected USB configuration {cfg!r}. Stopping without changes.")
        want = "0" if off else "1"
        if fields[7] == want:
            print("ADB is already", "off." if off else "on.")
            return
        if not off:
            challenge = next((l.split(":", 1)[1].strip() for l in at(out, inp, "AT+QADBKEY?") if l.startswith("+QADBKEY:")), None)
            if not challenge or not challenge.isdigit():
                sys.exit("The modem didn't give an unlock challenge. Stopping without changes.")
            digest = subprocess.run(["openssl", "passwd", "-1", "-salt", challenge, "SH_adb_quectel"],
                                    capture_output=True, text=True, check=True).stdout.strip()
            code = digest[12:28]
            if "OK" not in at(out, inp, f'AT+QADBKEY="{code}"'):
                sys.exit("The modem rejected the unlock code. Stopping.")
        fields[7] = want
        if "OK" not in at(out, inp, 'AT+QCFG="usbcfg",' + ",".join(fields)):
            sys.exit("The modem refused the new USB configuration.")
        print("Done. Unplug the dongle, wait 5 seconds, plug it back in, then run: adb devices")
    finally:
        usb.util.release_interface(dev, AT_INTERFACE)
        usb.util.dispose_resources(dev)


if __name__ == "__main__":
    main()
