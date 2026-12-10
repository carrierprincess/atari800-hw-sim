#!/usr/bin/env python3
"""WebSocket-to-TCP relay so the browser build's FujiNet can call BBSes.

Runs behind the site's CloudFront distribution at /bbs/*:

  GET /bbs/ws?host=H&port=P   WebSocket. Binary frames carry the raw TCP stream both ways.
                              Only host:port pairs on FujiNet's BBS list are allowed.
  GET /bbs/http?url=U         HTTPS GET of a FujiNet BBS-list URL (https://fujinet.online/bbs/...),
                              returned as-is. Lets N: HTTP opens of the list work in the browser.
  GET /bbs/health             "ok"

Limits: WebSockets only from ALLOWED_ORIGINS, 2 sessions per client address, 20 in all,
15 minutes idle, 2 hours per session.
"""
import asyncio
import os
import time
import urllib.parse
import urllib.request

from websockets.asyncio.server import serve
from websockets.datastructures import Headers
from websockets.http11 import Response

LIST_URL = "https://fujinet.online/bbs/list/atari8/atascii"
HTTP_PREFIXES = ("https://fujinet.online/bbs/",)
ALLOWED_ORIGINS = set(filter(None, os.environ.get(
    "BBS_ORIGINS", "https://fujibench.com,https://www.fujibench.com").split(",")))
PER_CLIENT = 2
TOTAL = 20
IDLE_S = 15 * 60
MAX_S = 2 * 60 * 60
LIST_TTL = 3600
MAX_HTTP = 256 * 1024

allowed = set()          # {(host, port)}
allowed_at = 0.0
sessions = {}            # client address -> count


def log(*a):
    print(time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), *a, flush=True)


def http_get(url):
    req = urllib.request.Request(url, headers={"User-Agent": "FujiNet"})
    with urllib.request.urlopen(req, timeout=20) as r:
        return r.status, r.read(MAX_HTTP + 1)


def refresh_list():
    """Parse name|host|port|status|modes lines into the allowlist."""
    global allowed, allowed_at
    if allowed and time.time() - allowed_at < LIST_TTL:
        return
    try:
        _, body = http_get(LIST_URL)
    except Exception as e:  # keep the old list if the fetch fails
        log("list fetch failed:", e)
        allowed_at = time.time() - LIST_TTL + 300
        return
    new = set()
    for line in body.decode("latin-1").replace("\x9b", "\n").splitlines():
        f = line.split("|")
        if len(f) >= 3 and f[2].strip().isdigit():
            new.add((f[1].strip().lower(), int(f[2])))
    if new:
        allowed, allowed_at = new, time.time()
        log("allowlist:", len(new), "boards")


def client_addr(conn):
    xff = conn.request.headers.get("X-Forwarded-For", "")
    return xff.split(",")[0].strip() or conn.remote_address[0]


def plain(status, reason, body, ctype="text/plain; charset=utf-8", extra=()):
    if isinstance(body, str):
        body = body.encode()
    h = Headers([("Content-Type", ctype), ("Content-Length", str(len(body))),
                 ("Cache-Control", "no-store"), ("Cross-Origin-Resource-Policy", "same-origin"), *extra])
    return Response(status, reason, h, body)


async def process_request(conn, request):
    u = urllib.parse.urlsplit(request.path)
    q = urllib.parse.parse_qs(u.query)
    if u.path == "/bbs/health":
        return plain(200, "OK", "ok")
    if u.path == "/bbs/http":
        url = q.get("url", [""])[0]
        if not url.startswith(HTTP_PREFIXES):
            return plain(403, "Forbidden", "url not allowed")
        try:
            status, body = await asyncio.to_thread(http_get, url)
        except urllib.error.HTTPError as e:
            return plain(e.code, "Error", "")
        except Exception as e:
            return plain(502, "Bad Gateway", str(e))
        if len(body) > MAX_HTTP:
            return plain(502, "Bad Gateway", "too large")
        return plain(status, "OK", body, "application/octet-stream")
    if u.path != "/bbs/ws":
        return plain(404, "Not Found", "")
    if request.headers.get("Origin", "") not in ALLOWED_ORIGINS:
        return plain(403, "Forbidden", "origin not allowed")
    await asyncio.to_thread(refresh_list)
    host = q.get("host", [""])[0].strip().lower()
    port = q.get("port", ["0"])[0]
    if not port.isdigit() or (host, int(port)) not in allowed:
        return plain(403, "Forbidden", "not on the FujiNet BBS list")
    who = client_addr(conn)
    if sessions.get(who, 0) >= PER_CLIENT or sum(sessions.values()) >= TOTAL:
        return plain(429, "Too Many Requests", "too many sessions")
    return None


async def handler(ws):
    q = urllib.parse.parse_qs(urllib.parse.urlsplit(ws.request.path).query)
    host, port = q["host"][0].strip().lower(), int(q["port"][0])
    who = client_addr(ws)
    sessions[who] = sessions.get(who, 0) + 1
    start = last = time.monotonic()
    log("open", host, port, "sessions", sum(sessions.values()))
    try:
        try:
            reader, writer = await asyncio.wait_for(asyncio.open_connection(host, port), 10)
        except Exception as e:
            log("connect failed", host, port, e)
            await ws.close(4001, "connect failed")
            return

        async def up():
            nonlocal last
            async for m in ws:
                if isinstance(m, str):
                    m = m.encode("latin-1", "replace")
                writer.write(m)
                await writer.drain()
                last = time.monotonic()

        async def down():
            nonlocal last
            while True:
                d = await reader.read(4096)
                if not d:
                    return
                await ws.send(d)
                last = time.monotonic()

        async def watchdog():
            while True:
                await asyncio.sleep(30)
                now = time.monotonic()
                if now - last > IDLE_S or now - start > MAX_S:
                    return

        tasks = [asyncio.create_task(c()) for c in (up, down, watchdog)]
        await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        for t in tasks:
            t.cancel()
        writer.close()
        await ws.close()
    finally:
        sessions[who] -= 1
        if not sessions[who]:
            del sessions[who]
        log("close", host, port, "after", int(time.monotonic() - start), "s")


async def main():
    port = int(os.environ.get("BBS_PORT", "8080"))
    async with serve(handler, "0.0.0.0", port, process_request=process_request,
                     max_size=65536, ping_interval=30, ping_timeout=30):
        log("listening on", port)
        await asyncio.Future()


if __name__ == "__main__":
    asyncio.run(main())
