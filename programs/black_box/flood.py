#!/usr/bin/env python3
"""Flood the black box's command line, then ask it how it coped (step 4b).

    python3 programs/black_box/flood.py            2000 characters
    python3 programs/black_box/flood.py 10000      or any other number

Quit `make monitor` first. Sends the characters as fast as the line allows while
reading everything the board sends back, then sends `status` and prints it.
"""
import glob
import os
import select
import sys
import termios
import time

from graph import open_port, send          # the same port set-up as the graph

LINE = b"flood flood flood flood flood flood\r"  # Enter: each line is a command
QUIET_S = 1.0                                     # no bytes for this long: the board is done
STUCK_S = 5.0                                     # no bytes at all for this long: stuck


def flood(fd, total):
    """Send total bytes, reading at the same time. Returns bytes received."""
    out = (LINE * (total // len(LINE) + 1))[:total]
    sent = received = 0
    last_seen = time.monotonic()
    while sent < len(out):
        want_write = [fd] if sent < len(out) else []
        readable, writable, _ = select.select([fd], want_write, [], 0.5)
        if readable:
            received += len(os.read(fd, 4096))
            last_seen = time.monotonic()
        if writable:
            try:
                sent += os.write(fd, out[sent:sent + 64])
            except BlockingIOError:
                pass
        if time.monotonic() - last_seen > STUCK_S:
            sys.exit(f"stuck after sending {sent} of {total} bytes: nothing back for {STUCK_S:.0f} s")
    return received


def drain(fd):
    """Read until the board goes quiet. Returns the bytes."""
    data = b""
    start = time.monotonic()
    while select.select([fd], [], [], QUIET_S)[0]:
        data += os.read(fd, 4096)
        if time.monotonic() - start > 30:
            break
    return data


def ask_status(fd):
    termios.tcflush(fd, termios.TCIFLUSH)
    send(fd, "\rstatus\r")
    text = drain(fd).decode("ascii", "replace")
    if "up " not in text:
        return None
    return text[text.index("up "):].split("\r\n> ")[0].strip()


def main():
    total = int(sys.argv[1]) if len(sys.argv) > 1 else 2000
    ports = glob.glob("/dev/cu.usbmodem*")
    if not ports:
        sys.exit("no /dev/cu.usbmodem* found: is the Nucleo plugged in?")
    fd = open_port(ports[0])
    try:
        before = ask_status(fd)
        if before is None:
            sys.exit("no answer to status before the flood: is black_box running?")
        print("before:\n" + before + "\n")

        print(f"flooding {total} bytes...")
        start = time.monotonic()
        received = flood(fd, total)
        received += len(drain(fd))
        took = time.monotonic() - start
        print(f"sent {total} bytes in {took:.1f} s, received {received} back\n")

        after = ask_status(fd)
        if after is None:
            sys.exit("no answer to status after the flood: the link or the board is stuck")
        print("after:\n" + after)
    finally:
        termios.tcflush(fd, termios.TCIOFLUSH)  # so close() has nothing left to wait for
        os.close(fd)


if __name__ == "__main__":
    main()
