#!/usr/bin/env python3
"""Lend this computer's internet to the dongle for eSIM downloads.

Run it while you add an eSIM from the dongle's page, then press Ctrl-C:

    python3 relay.py

It's an HTTPS-only relay (HTTP CONNECT to port 443) that listens only on the
USB connection to the dongle (192.168.225.x) and only accepts the dongle
(192.168.225.1). The dongle's page finds it by itself. The traffic is the
carrier's own end-to-end encrypted HTTPS; the relay can't read it.

Needs only Python 3, nothing to install.
"""
import ipaddress
import select
import socket
import subprocess
import sys
import threading

PORT = 8118
DONGLE = "192.168.225.1"
USB_NET = ipaddress.ip_network("192.168.225.0/24")


def usb_address():
    """This computer's address on the dongle's USB network."""
    try:  # ask the OS which local address it would use to reach the dongle
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect((DONGLE, 80))
        ip = s.getsockname()[0]
        s.close()
        if ipaddress.ip_address(ip) in USB_NET:
            return ip
    except OSError:
        pass
    try:  # fall back to scanning interface addresses
        out = subprocess.run(["ifconfig"], capture_output=True, text=True).stdout
        for word in out.split():
            try:
                if ipaddress.ip_address(word) in USB_NET and word != DONGLE:
                    return word
            except ValueError:
                pass
    except OSError:
        pass
    return None


def pipe(a, b):
    socks = [a, b]
    try:
        while True:
            r, _, x = select.select(socks, [], socks, 120)
            if x or not r:
                return
            for s in r:
                data = s.recv(65536)
                if not data:
                    return
                (b if s is a else a).sendall(data)
    except OSError:
        return
    finally:
        a.close()
        b.close()


def handle(conn, addr):
    if addr[0] != DONGLE:
        conn.close()
        return
    try:
        conn.settimeout(15)
        head = b""
        while b"\r\n\r\n" not in head and len(head) < 8192:
            chunk = conn.recv(4096)
            if not chunk:
                conn.close()
                return
            head += chunk
        line = head.split(b"\r\n", 1)[0].decode("latin-1")
        parts = line.split()
        if len(parts) >= 2 and parts[0] == "GET" and parts[1] == "/netcard-relay":
            conn.sendall(b"HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nnetcard-relay\n")
            conn.close()
            return
        if len(parts) < 2 or parts[0] != "CONNECT":
            conn.sendall(b"HTTP/1.0 405 Only CONNECT\r\n\r\n")
            conn.close()
            return
        host, _, port = parts[1].rpartition(":")
        if port != "443" or not host:
            conn.sendall(b"HTTP/1.0 403 Only HTTPS\r\n\r\n")
            conn.close()
            return
        upstream = socket.create_connection((host.strip("[]"), 443), timeout=20)
        upstream.settimeout(None)
        conn.settimeout(None)
        conn.sendall(b"HTTP/1.0 200 Connection established\r\n\r\n")
        print(f"  relaying to {host}", flush=True)
        pipe(conn, upstream)
    except OSError as e:
        try:
            conn.sendall(f"HTTP/1.0 502 {e}\r\n\r\n".encode())
        except OSError:
            pass
        conn.close()


def main():
    ip = usb_address()
    if not ip:
        sys.exit("This computer isn't connected to the dongle's USB network (192.168.225.x).\n"
                 "Plug the dongle in and make sure its network adapter is on.")
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        srv.bind((ip, PORT))
    except OSError as e:
        sys.exit(f"Couldn't listen on {ip}:{PORT}: {e}")
    srv.listen(16)
    print(f"Relay on {ip}:{PORT}. The dongle can now download eSIMs through this computer.", flush=True)
    print("Leave this open while you press Download on the page; press Ctrl-C when done.", flush=True)
    try:
        while True:
            conn, addr = srv.accept()
            threading.Thread(target=handle, args=(conn, addr), daemon=True).start()
    except KeyboardInterrupt:
        print("\nRelay stopped.", flush=True)


if __name__ == "__main__":
    main()
