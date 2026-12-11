#!/usr/bin/env python3
"""fujinet_referee_compare.py - compares two fujinet_referee runs: the SIO traffic byte for byte,
transaction by transaction, and the screen (text and picture).

    fujinet_referee_compare.py RUN_A RUN_B      (each the path stem: RUN.trace, RUN.screen)

A transaction is one command frame (the bytes on DATA OUT while COMMAND is low) and everything
on DATA IN and DATA OUT until the next one. Timing is reported but not compared: the stock
firmware answers through NetSIO in wall-clock time. Exits 1 when anything differs."""
import difflib
import sys


def load(stem):
    tx = []
    cur = None
    cmd_low = False
    edges = {"M": 0, "P": 0, "I": 0}
    framing = 0
    rates = {}
    for line in open(stem + ".trace"):
        f = line.split()
        cyc, kind, val = int(f[0]), f[1], f[2]
        if "FRAMING" in f[3:]:
            framing += 1
        for tok in f[3:]:
            if tok.startswith("@"):
                rates[tok[1:]] = rates.get(tok[1:], 0) + 1
        if kind == "C":
            if val == "0":
                cur = {"at": cyc, "cmd": [], "runs": [], "low": True}
                tx.append(cur)
                cmd_low = True
            else:
                cmd_low = False
                if cur:
                    cur["high_at"] = cyc
            continue
        if kind in edges:
            edges[kind] += 1
            if cur is not None:
                cur["runs"].append([kind + val, cyc, []])
            continue
        if cur is None:
            continue
        if kind == ">" and cmd_low:
            cur["cmd"].append(val)
            continue
        if not cur["runs"] or cur["runs"][-1][0] != kind:
            cur["runs"].append([kind, cyc, []])
        cur["runs"][-1][2].append(val)
    return tx, edges, framing, rates


def summarize(run):
    kind, _, data = run
    if kind[0] in "MPI":
        return {"M": "MOTOR", "P": "PROCEED", "I": "INTERRUPT"}[kind[0]] + "=" + kind[1:]
    who = "dev" if kind == "<" else "host"
    if len(data) <= 12:
        return "%s[%d] %s" % (who, len(data), " ".join(data))
    return "%s[%d] %s .. %s" % (who, len(data), " ".join(data[:6]), " ".join(data[-4:]))


def lines(tx):
    out = []
    for t in tx:
        s = "CMD " + " ".join(t["cmd"])
        for r in t["runs"]:
            s += " | " + summarize(r)
        out.append(s)
    return out


def full(tx):
    """every byte, for an exact comparison"""
    return [("CMD", tuple(t["cmd"]), tuple((r[0], tuple(r[2])) for r in t["runs"])) for t in tx]


def ack_latency(tx):
    """machine cycles from COMMAND going high to the first byte from the device"""
    lat = []
    for t in tx:
        if "high_at" not in t:
            continue
        for r in t["runs"]:
            if r[0] == "<":
                lat.append(r[1] - t["high_at"])
                break
    lat.sort()
    if not lat:
        return "none"
    return "median %d, min %d, max %d cycles (%d answers)" % (lat[len(lat) // 2], lat[0], lat[-1], len(lat))


def main():
    a, b = sys.argv[1], sys.argv[2]
    ta, ea, fa, ra = load(a)
    tb, eb, fb, rb = load(b)
    la, lb = lines(ta), lines(tb)
    print("A %s: %d transactions, %d framing errors, edges %s, bytes above 19200 baud %s" % (a, len(ta), fa, ea, ra or "none"))
    print("B %s: %d transactions, %d framing errors, edges %s, bytes above 19200 baud %s" % (b, len(tb), fb, eb, rb or "none"))
    print("A ACK latency: " + ack_latency(ta))
    print("B ACK latency: " + ack_latency(tb))
    same = full(ta) == full(tb)
    if same:
        print("SIO traffic: identical, byte for byte")
    else:
        print("SIO traffic: DIFFERS")
        for d in difflib.unified_diff(la, lb, "A", "B", n=1, lineterm=""):
            print("  " + d)
        # where summaries agree but bytes do not
        for i, (x, y) in enumerate(zip(full(ta), full(tb))):
            if x != y and la[i] == lb[i]:
                print("  transaction %d: same summary, different bytes: %s" % (i, la[i]))
    sa = open(a + ".screen").read()
    sb = open(b + ".screen").read()
    if sa == sb:
        print("screen: identical")
    else:
        print("screen: DIFFERS")
        for d in difflib.unified_diff(sa.splitlines(), sb.splitlines(), "A", "B", n=0, lineterm=""):
            print("  " + d)
    sys.exit(0 if same and sa == sb else 1)


main()
