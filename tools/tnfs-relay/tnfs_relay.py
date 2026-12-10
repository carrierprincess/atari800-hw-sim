"""Read-only TNFS relay for the browser build.

Browsers cannot send UDP, so the browser build asks this relay to do whole TNFS operations
for it over HTTP: check a host, list a folder, read a file. Each request mounts, does its
work and unmounts within one call, so a session never outlives the address it was made from.

    GET /tnfs/mount?host=H               -> "rc\t<code>\t<version>\n"
    GET /tnfs/list?host=H&path=P&pattern=X
                                         -> "rc\t0\n" then "<dir 0|1>\t<size>\t<mtime>\t<name>\n"
    GET /tnfs/read?host=H&path=P         -> the file's bytes (200), or "rc\t<code>\n" (404/502)

Only the hosts in ALLOWED_HOSTS are reachable, only on the TNFS port, and nothing is written.
Runs as an AWS Lambda function (lambda_handler) or locally (python3 tnfs_relay.py --serve).
"""
import base64
import os
import random
import socket
import struct
import time

ALLOWED_HOSTS = {
    "tnfs.fujinet.online",
    "apps.irata.online",
    "fujinet.atari8bit.net",
    "fujinet.pl",
}
PORT = 16384
TIMEOUT = 2.0
RETRIES = 4
READ_MAX = 512
MAX_FILE = 4 * 1024 * 1024
STRIPES = 8

OK, ENOENT, EIO, EOF_, ENET = 0x00, 0x02, 0x03, 0x21, 0xFE


class TnfsError(Exception):
    def __init__(self, code, msg=""):
        super().__init__(msg or f"TNFS error ${code:02X}")
        self.code = code


class Session:
    def __init__(self, host):
        info = socket.getaddrinfo(host, PORT, type=socket.SOCK_DGRAM)
        fam, typ, proto, _, addr = info[0]
        self.sock = socket.socket(fam, typ, proto)
        self.sock.connect(addr)
        self.sid = 0
        self.seq = random.randrange(256)
        self.retry_ms = 1000

    def _packet(self, cmd, payload):
        seq = self.seq
        self.seq = (self.seq + 1) & 0xFF
        return seq, struct.pack("<HBB", self.sid, seq, cmd) + payload

    def request(self, cmd, payload=b""):
        """One transaction, retried; returns the reply payload starting with the result byte."""
        seq, pkt = self._packet(cmd, payload)
        for attempt in range(RETRIES):
            if attempt:
                time.sleep(min(self.retry_ms, 3000) / 1000)
            self.sock.send(pkt)
            deadline = time.monotonic() + TIMEOUT
            while True:
                left = deadline - time.monotonic()
                if left <= 0:
                    break
                self.sock.settimeout(left)
                try:
                    data = self.sock.recv(1024)
                except socket.timeout:
                    break
                if len(data) < 5 or data[2] != seq or data[3] != cmd:
                    continue
                if data[4] == 0x07:  # try again later
                    ms = data[5] | data[6] << 8 if len(data) >= 7 else 1000
                    time.sleep(min(ms, 3000) / 1000)
                    break
                if cmd == 0x00:
                    self.sid = data[0] | data[1] << 8
                return data[4:]
        raise TnfsError(ENET, "no reply")

    def requests(self, batch):
        """Several transactions in flight at once: batch is [(cmd, payload)], replies in order."""
        pending = {}
        for i, (cmd, payload) in enumerate(batch):
            seq, pkt = self._packet(cmd, payload)
            pending[seq] = [i, cmd, pkt, 0]
        out = [None] * len(batch)
        while pending:
            for p in pending.values():
                if p[3] >= RETRIES:
                    raise TnfsError(ENET, "no reply")
                p[3] += 1
                self.sock.send(p[2])
            deadline = time.monotonic() + TIMEOUT
            while pending:
                left = deadline - time.monotonic()
                if left <= 0:
                    break
                self.sock.settimeout(left)
                try:
                    data = self.sock.recv(1024)
                except socket.timeout:
                    break
                if len(data) < 5 or data[2] not in pending:
                    continue
                p = pending[data[2]]
                if data[3] != p[1] or data[4] == 0x07:
                    continue
                out[p[0]] = data[4:]
                del pending[data[2]]
        return out

    def mount(self):
        r = self.request(0x00, b"\x00\x01/\x00\x00\x00")  # v1.0, root, no user or password
        if r[0] != OK:
            raise TnfsError(r[0], "mount refused")
        version = r[2] << 8 | r[1] if len(r) >= 3 else 0
        if len(r) >= 5:
            self.retry_ms = r[3] | r[4] << 8
        if version < 0x0102:
            self.umount()
            raise TnfsError(EIO, f"TNFS server {version >> 8}.{version & 0xFF} is too old")
        return version

    def umount(self):
        try:
            self.request(0x01)
        except TnfsError:
            pass
        self.sock.close()

    def listdir(self, path, pattern):
        diropt = 0
        if pattern.startswith("!"):
            pattern, diropt = f"**/{pattern[1:]}*", 0x30
        elif pattern.endswith("/"):
            pattern, diropt = pattern[:-1], 0x08
        req = bytes([diropt, 0, 0, 0]) + pattern.encode("latin-1") + b"\0" + (path or "/").encode("latin-1") + b"\0"
        r = self.request(0x17, req)
        if len(r) < 2 or r[0] != OK:
            raise TnfsError(r[0] if r else EIO)
        handle = r[1]
        entries = []
        try:
            while True:
                r = self.request(0x18, bytes([handle, 32]))
                if r[0] != OK or len(r) < 5:
                    break
                count, eof, p = r[1], r[2] & 1, 5
                for _ in range(count):
                    if p + 13 >= len(r):
                        break
                    flags = r[p]
                    size, mtime = struct.unpack_from("<II", r, p + 1)
                    p += 13
                    end = r.index(0, p) if 0 in r[p:] else len(r)
                    name = r[p:end].decode("latin-1")
                    p = end + 1
                    if not flags & 0x06:  # hidden and special entries are skipped
                        entries.append((flags & 1, size, mtime, name))
                if eof or count == 0:
                    break
        finally:
            self.request(0x12, bytes([handle]))
        return entries

    def _open(self, path):
        r = self.request(0x29, b"\x01\x00\xc0\x01" + path.encode("latin-1") + b"\0")
        if len(r) < 2:
            raise TnfsError(EIO)
        if r[0] != OK:
            raise TnfsError(r[0])
        return r[1]

    def read_file(self, path):
        st = self.request(0x24, path.encode("latin-1") + b"\0")
        if st[0] != OK:
            raise TnfsError(st[0])
        size = struct.unpack_from("<I", st, 7)[0] if len(st) >= 11 else 0
        if size > MAX_FILE:
            raise TnfsError(EIO, "file too large for the relay")
        stripes = max(1, min(STRIPES, -(-size // READ_MAX)))
        span = -(-max(size, 1) // stripes)
        span = -(-span // READ_MAX) * READ_MAX
        fds = [self._open(path) for _ in range(stripes)]
        try:
            offs = [i * span for i in range(stripes)]
            ends = [min(size, (i + 1) * span) for i in range(stripes)]
            self.requests([(0x25, bytes([fd, 0]) + struct.pack("<I", o)) for fd, o in zip(fds, offs)])
            parts = [bytearray() for _ in range(stripes)]
            done = [offs[i] >= ends[i] for i in range(stripes)]
            while not all(done):
                live = [i for i in range(stripes) if not done[i]]
                replies = self.requests([(0x21, bytes([fds[i], READ_MAX & 0xFF, READ_MAX >> 8])) for i in live])
                for i, r in zip(live, replies):
                    if r[0] == EOF_:
                        done[i] = True
                        continue
                    if r[0] != OK or len(r) < 3:
                        raise TnfsError(r[0] or EIO)
                    got = min(r[1] | r[2] << 8, len(r) - 3)
                    if got <= 0:
                        done[i] = True
                        continue
                    parts[i] += r[3:3 + got]
                    if offs[i] + len(parts[i]) >= ends[i]:
                        del parts[i][ends[i] - offs[i]:]
                        done[i] = True
            data = b"".join(parts)
            if size == 0:  # unknown size from STAT: read the rest serially
                fd = fds[0]
                self.request(0x25, bytes([fd, 0]) + struct.pack("<I", len(data)))
                buf = bytearray(data)
                while len(buf) <= MAX_FILE:
                    r = self.request(0x21, bytes([fd, READ_MAX & 0xFF, READ_MAX >> 8]))
                    if r[0] != OK or len(r) < 3:
                        break
                    buf += r[3:3 + (r[1] | r[2] << 8)]
                data = bytes(buf)
            return data
        finally:
            for fd in fds:
                try:
                    self.request(0x23, bytes([fd]))
                except TnfsError:
                    pass


def handle(path, query):
    """Returns (status, content_type, body_bytes, cacheable)."""
    host = query.get("host", "")
    if host not in ALLOWED_HOSTS:
        return 403, "text/plain", b"rc\t253\thost not allowed\n", False
    tpath = query.get("path", "/") or "/"
    if not tpath.startswith("/") or len(tpath) > 255 or "\0" in tpath:
        return 400, "text/plain", b"rc\t3\tbad path\n", False
    op = path.rstrip("/").rsplit("/", 1)[-1]
    if op not in ("mount", "list", "read"):
        return 404, "text/plain", b"rc\t2\tunknown operation\n", False
    try:
        s = Session(host)
    except OSError:
        return 502, "text/plain", f"rc\t{ENET}\thost not found\n".encode(), False
    try:
        version = s.mount()
        if op == "mount":
            return 200, "text/plain", f"rc\t0\t{version}\n".encode(), False
        if op == "list":
            rows = s.listdir(tpath, query.get("pattern", ""))
            body = "rc\t0\n" + "".join(f"{d}\t{sz}\t{mt}\t{n}\n" for d, sz, mt, n in rows)
            return 200, "text/plain; charset=latin-1", body.encode("latin-1"), True
        return 200, "application/octet-stream", s.read_file(tpath), True
    except TnfsError as e:
        status = 404 if e.code == ENOENT else 502
        return status, "text/plain", f"rc\t{e.code}\t{e}\n".encode(), False
    finally:
        try:
            s.umount()
        except OSError:
            pass


def lambda_handler(event, context):
    status, ctype, body, cacheable = handle(event.get("rawPath", ""), event.get("queryStringParameters") or {})
    return {
        "statusCode": status,
        "headers": {
            "content-type": ctype,
            "cache-control": "public, max-age=300" if cacheable and status == 200 else "no-store",
            "cross-origin-resource-policy": "same-origin",
        },
        "isBase64Encoded": True,
        "body": base64.b64encode(body).decode(),
    }


if __name__ == "__main__":
    import sys
    from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
    from urllib.parse import parse_qsl, urlsplit

    if len(sys.argv) < 2 or sys.argv[1] != "--serve":
        sys.exit("usage: tnfs_relay.py --serve [port] [static-dir]")
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 8080
    root = sys.argv[3] if len(sys.argv) > 3 else "."

    class Handler(SimpleHTTPRequestHandler):
        def __init__(self, *a, **k):
            super().__init__(*a, directory=root, **k)

        def end_headers(self):
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
            super().end_headers()

        def do_GET(self):
            u = urlsplit(self.path)
            if not u.path.startswith("/tnfs/"):
                return super().do_GET()
            status, ctype, body, _ = handle(u.path, dict(parse_qsl(u.query)))
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
