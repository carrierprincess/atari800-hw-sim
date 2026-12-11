#!/usr/bin/env python3
"""fujinet_kim1_feeder.py PORT TYPED OUT DONE - the teletype on MAME's kim1 serial line, for
tests/fujinet_kim1.sh: types what the FujiNet typed on the bench, by the FujiNet's own rules.

It listens on 127.0.0.1:PORT for MAME's null modem (-bitb socket.127.0.0.1:PORT), then:
  - types RUBOUT every half second until the monitor prints "KIM" (the FujiNet's knock);
  - replays TYPED (every byte the FujiNet typed) from its last RUBOUT before the "L": the RUBOUT,
    waiting for "KIM"; the "L" and the paper tape as one stream, as the FujiNet sends it, then
    waiting for "KIM"; then the rest a character at a time, waiting for the line to go quiet
    after each character the monitor answers by printing;
  - writes everything MAME's KIM-1 printed to OUT, then creates DONE for the referee script.
The null modem sends at its own rate (2400 baud, 8 data bits, 2 stop bits, set in the cfg the test
writes), back to back as the FujiNet does. Waits are in wall time: MAME runs unthrottled, far
faster than a real KIM-1, so each wait is longer than the KIM-1 needs."""
import socket
import sys
import time

port, typed_path, out_path, done_path = int(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4]
typed = open(typed_path, "rb").read()
srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", port))
srv.listen(1)
srv.settimeout(120)
conn, _ = srv.accept()
conn.settimeout(0.05)
got = bytearray()


def pump(seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            d = conn.recv(4096)
            if not d:
                return
            got.extend(d)
        except socket.timeout:
            pass


def kims(since):
    return bytes(b & 0x7F for b in got[since:] if b & 0x7F).count(b"KIM")


def wait_kim(since, seconds):
    end = time.time() + seconds
    while time.time() < end and kims(since) == 0:
        pump(0.05)
    return kims(since) > 0


def quiet(seconds=0.5, most=30):
    end = time.time() + most
    while time.time() < end:
        n = len(got)
        pump(seconds)
        if len(got) == n:
            return


# the knock
for _ in range(60):
    mark = len(got)
    conn.sendall(b"\x7f")
    if wait_kim(mark, 0.5):
        break
quiet()
L = typed.index(b"L", typed.rindex(b"\x7f", 0, typed.index(b"L")))
end = typed.index(b";00", L) + 11
mark = len(got)
conn.sendall(b"\x7f")
wait_kim(mark, 10)
quiet()
mark = len(got)
conn.sendall(typed[L:end])
wait_kim(mark, 60)
quiet()
for c in typed[end:]:
    conn.sendall(bytes([c]))
    if chr(c) in " \r\n.GQL\x7f":
        quiet()
quiet(1.0)
open(out_path, "wb").write(bytes(got))
open(done_path, "w").close()
pump(2.0)
