#!/bin/sh
# Builds the double-click relay (src/relay.c) for macOS, Windows and Linux into
# out/relay/, ready to attach to a GitHub release. Needs zig; on a Mac, lipo
# and codesign (Xcode command-line tools) make one ad-hoc-signed universal app.
set -e
cd "$(dirname "$0")"
O=out/relay; rm -rf "$O"; mkdir -p "$O/tmp"
CF="-Os -s -Wall"

zig cc -target aarch64-macos $CF -o "$O/tmp/mac-arm64" src/relay.c
zig cc -target x86_64-macos  $CF -o "$O/tmp/mac-x64"   src/relay.c
mkdir -p "$O/tmp/mac"
lipo -create -output "$O/tmp/mac/netcard-relay" "$O/tmp/mac-arm64" "$O/tmp/mac-x64"
codesign --force -s - "$O/tmp/mac/netcard-relay"
(cd "$O/tmp/mac" && zip -q -X ../../netcard-relay-mac.zip netcard-relay)

for a in x86_64 aarch64; do
  n=$([ $a = x86_64 ] && echo x64 || echo arm64)
  zig cc -target $a-windows-gnu $CF -o "$O/netcard-relay-windows-$n.exe" src/relay.c -lws2_32
  mkdir -p "$O/tmp/linux-$n"
  zig cc -target $a-linux-musl $CF -static -o "$O/tmp/linux-$n/netcard-relay" src/relay.c
  tar -C "$O/tmp/linux-$n" -czf "$O/netcard-relay-linux-$n.tar.gz" netcard-relay
done
rm -f "$O"/*.pdb; rm -rf "$O/tmp"
ls -l "$O"
