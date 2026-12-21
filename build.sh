#!/bin/sh
# Builds the two programs that run on the dongle, as static ARMv7 binaries:
#   out/lpac  eSIM manager (lpac, drivers compiled in, HTTPS through the modem's curl)
#   out/atc   AT command client that shares a lock with lpac
# Needs: zig (brew install zig) and git. Sources of lpac and cJSON are fetched
# into third_party/ at pinned commits.
#
# Why static musl: the dongle has glibc 2.22, and binaries linked against it by
# zig crash on startup, so everything is self-contained instead.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"

LPAC_REPO=https://github.com/estkme-group/lpac
LPAC_COMMIT=b93436bd0cf3729f4553bffebce360137468c087
CJSON_REPO=https://github.com/CoelacanthusHex/cJSON
CJSON_COMMIT=4818f043bda624b5738384eae3a0189b2bd1f5e1

fetch() { # dir repo commit
    if [ ! -d "$1/.git" ]; then git clone --quiet "$2" "$1"; fi
    git -C "$1" fetch --quiet origin "$3" 2>/dev/null || true
    git -C "$1" -c advice.detachedHead=false checkout --quiet "$3"
}
mkdir -p third_party out
fetch third_party/lpac "$LPAC_REPO" "$LPAC_COMMIT"
fetch third_party/cJSON "$CJSON_REPO" "$CJSON_COMMIT"

CC="zig cc -target arm-linux-musleabi -mcpu=cortex_a7 -Os -static -s"
L=third_party/lpac

$CC -std=gnu11 -D_GNU_SOURCE \
    -DLPAC_VERSION="\"$(git -C $L rev-parse --short HEAD)-netcard\"" \
    -Ddriver_if=driver_apdu_at_if \
    -I$L -I$L/euicc -I$L/utils -I$L/cjson-ext -I$L/driver -I$L/src -I$L/driver/apdu \
    -Ithird_party/cJSON -Ithird_party/cJSON/cjson \
    $L/src/*.c $L/src/applet/*.c $L/src/applet/*/*.c \
    $L/euicc/*.c $L/utils/lpac/utils.c $L/cjson-ext/cjson-ext/cJSON_ex.c third_party/cJSON/cjson/cJSON.c \
    $L/driver/apdu/at_etsi_csim.c $L/driver/apdu/at_helpers.c $L/driver/apdu/at_cmd_unix.c \
    lpac/static_loader.c lpac/http_curlcli.c \
    -o out/lpac

$CC -o out/atc src/atc.c

ls -l out/
