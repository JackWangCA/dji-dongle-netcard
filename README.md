# DJI Cellular Dongle as a network card

Turns a first-generation DJI Cellular Dongle (Quectel QDC507 / EG25-G inside) with
an eSIM card such as a 5ber into a USB network card you can plug into anything, with
a management page that runs **on the dongle itself**. Open `http://192.168.225.1`
from whatever it's plugged into; nothing is installed on that device.

- **Status**: network, signal, technology and band, data session, devices plugged in.
- **eSIMs**: list, switch, rename and delete profiles; add one by scanning its QR
  code (a photo or screenshot), pasting a screenshot, or typing the activation code.
- **Mobile data switch**, **roaming switch** and **APN** settings.
- **Data limit** with a monthly reset day; data stops when it's reached.
- **USB mode**: ECM (Mac, Linux, routers, iPad) or RNDIS (Windows).
- **Page password** (optional).

Mobile data is **off** after install. While it's off, the dongle doesn't offer
itself as an internet route, so a computer keeps using its own Wi-Fi or Ethernet.

## How it works

The modem runs a small Linux system (Qualcomm MDM9607, 43 MB of RAM) that already acts
as a router for the USB side (192.168.225.1, DHCP, NAT). This project adds a service
to its writable data partition:

| Piece | What it does |
|---|---|
| `device/www/` | The page (one HTML file, bundled fonts and the jsQR decoder), served by the modem's busybox `httpd`, bound to the USB side only |
| `device/www/cgi-bin/api` | JSON API in shell; every input is checked against a strict pattern |
| `device/netcardd.sh` | Counts data (`AT+QGDCNT`), starts a new period on the reset day, enforces the switch and the limit, keeps dnsmasq alive |
| `src/atc.c` → `atc` | Sends AT commands on the modem's internal channel `/dev/smd9`, under a lock shared with lpac |
| `lpac/` + `build.sh` → `lpac` | [lpac](https://github.com/estkme-group/lpac) built as one static binary, using `AT+CSIM` for the eSIM and the modem's `curl` for HTTPS |

Notes from building it:

- **Static binaries.** The modem has glibc 2.22, and binaries zig links against it
  crash on startup, so `atc` and `lpac` are static musl builds. That rules out
  `dlopen`, so lpac's drivers are compiled in (`lpac/static_loader.c`), and HTTPS
  runs through the modem's own `curl` command (`lpac/http_curlcli.c`).
- **AT channel.** `/dev/smd7` is read continuously by Quectel's GPS task, so it
  swallows replies. `/dev/smd9` belongs to the UART bridge, and nothing is wired to
  the UART on this dongle, so the service stops `quectel-uart-ddp` and uses it.
- **eSIM access.** `AT+CCHO` returns ERROR on this firmware, but `AT+CSIM` works, so
  lpac uses its `at_csim` driver.
- **No packet filter.** The kernel has no iptables `filter` table. "Data off" and
  "limit reached" therefore hang up the data call (`ql_manager_cli data_call down`)
  and turn off IP forwarding. The modem stays reachable, so the page keeps working.
- **No route while off.** `/etc/dnsmasq.conf` links to `/data/netcard/dnsmasq.conf`,
  which says `dhcp-option=3` (no router) while data is off. On each change the
  service restarts dnsmasq and drops the USB link for 2 seconds, so the plugged-in
  device asks for an address again right away.

## Setup

You need `adb`, `zig` and `git` (`brew install android-platform-tools zig git`), plus
Python with `pyusb` and `libusb-package` for the one-time unlock.

1. **Turn on ADB** (once). Plug the dongle in and run:
   ```
   python3 tools/unlock_adb.py
   ```
   Then unplug the dongle and plug it back in. `adb devices` should list it. The
   script reads the modem's challenge, computes the unlock code (igem's published
   method for Quectel EG25 modems) and sets the ADB bit; nothing else changes.
   `--off` turns ADB off again.
2. **Build:** `./build.sh` (fetches lpac and cJSON at pinned commits into `third_party/`).
3. **Install:** `./install.sh`. Run it again to update.
4. Open `http://192.168.225.1`.

**On a Mac:** the dongle appears in System Settings > Network as "Baiwang". Put it
below Wi-Fi and Ethernet in Set Service Order if you only want it used when nothing
else is connected.

## What changes on the dongle

- `/data/netcard/`: everything the service runs, plus its settings and usage count.
- On the system partition (remounted read-write for a moment):
  `/etc/init.d/netcard`, `/etc/rc5.d/S99netcard` and the link `/etc/dnsmasq.conf`.
- At runtime: `quectel-uart-ddp` is stopped, and dnsmasq is restarted with the same
  arguments when the route setting changes.

`./uninstall.sh` removes the boot hook and the link; `./uninstall.sh --all` also
deletes `/data/netcard`. Restart the dongle afterwards.

Before changing anything, back up what you can over ADB. Copy `/data`, `/etc` and
the UBI volumes (`/dev/ubi0_0`, `/dev/ubi2_0`). **Don't** read raw `/dev/mtd*`
partitions such as `efs2` or `mibib`: they are hardware-protected, and the read
hangs ADB until the dongle is replugged.

## Limits and caveats

- **Downloading a profile needs internet.** It uses the dongle's mobile data or, with
  no working plan, the computer's: open the relay app while you press Download. The
  page links to the right one for your computer from the
  [latest release](https://github.com/JackWangCA/dji-dongle-netcard/releases/latest)
  (Mac, Windows, Linux; `tools/relay.py` does the same with Python). The relay listens
  only on the USB link, accepts only the dongle, and passes only HTTPS; the page finds
  it automatically. The apps aren't signed: on a Mac right-click and choose Open the
  first time; on Windows choose More info, then Run anyway. Build them with
  `./build_relay.sh`.
- **The data count** comes from the modem and can differ a little from your
  carrier's. It's saved every 2 minutes, so a sudden unplug can lose up to 2 minutes
  of counting.
- **The monthly reset needs the clock.** The modem gets the time from the network,
  so the reset only works once it has registered at least once.
- **Live camera scanning isn't possible:** browsers allow the camera only on HTTPS
  pages, so QR codes are read from photos and screenshots.
- **RNDIS mode:** Macs can't use it. Switch back from Windows or Linux, or over ADB.
- **Untested so far:** a live data session, usage counting with real traffic,
  profile download, and RNDIS mode.

## Licenses

- Everything not listed below is **MIT** (`LICENSE`).
- `lpac/` is derived from lpac's driver code and is **AGPL-3.0-only**, like lpac's
  drivers and applets. A built `out/lpac` includes lpac (AGPL-3.0 / LGPL-2.1) and
  cJSON (MIT).
- `device/www/jsqr.js` is [jsQR](https://github.com/cozmo/jsQR) 1.4.0, Apache-2.0
  (`device/www/jsqr-LICENSE.txt`).
- Fonts: Source Serif 4 and Hanken Grotesk, SIL Open Font License (`device/www/fonts/`).
