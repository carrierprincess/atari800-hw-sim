#!/usr/bin/env python3
"""Route the fujisid board with Freerouting.

    python3 tools/route_fujisid.py --jar <freerouting-2.6.0.jar> [--host <ssh host>] [--work <scratch dir>]

Builds the placed board (make_fujisid.py placed), exports it as a Specctra design with the
board's net classes (power 0.4 mm, supplies at the RP2350B 0.25 mm, the rest 0.15 mm) and keep-outs, runs Freerouting without its
window, and writes the session to hardware/fujisid/fujisid.ses. make_fujisid.py pcb reads
that session back, so the board itself is rebuilt the same on every run; only this step needs Java
and Freerouting (https://github.com/freerouting/freerouting, release 2.6.0 was used). With --host,
the design and the jar are copied to that machine and Freerouting runs there."""
import argparse, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_fujisid as gen


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jar", required=True, help="Freerouting jar")
    ap.add_argument("--host", help="run Freerouting on this ssh host")
    ap.add_argument("--work", help="scratch directory (default: a new temporary one)")
    ap.add_argument("--passes", type=int, default=50)
    ap.add_argument("--threads", type=int, default=1)
    a = ap.parse_args()
    work = a.work or tempfile.mkdtemp(prefix="route-fujisid-")
    os.makedirs(work, exist_ok=True)
    placed = os.path.join(work, "placed.kicad_pcb")
    subprocess.run([sys.executable, os.path.join(HERE, "make_fujisid.py"), "placed", placed], check=True)

    import pcbnew
    board = pcbnew.LoadBoard(placed)
    gen.set_netclasses(board, pcbnew)
    ns = board.GetDesignSettings().m_NetSettings      # the router keeps the wider clearance (make_fujisid.py)
    ns.GetDefaultNetclass().SetClearance(pcbnew.FromMM(gen.ROUTER_CLEARANCE))
    for name in gen.CLASSES:
        if name != "Default": ns.GetNetClassByName(name).SetClearance(pcbnew.FromMM(gen.ROUTER_CLEARANCE))
    ns.RecomputeEffectiveNetclasses()
    dsn = os.path.join(work, "placed.dsn")
    if not pcbnew.ExportSpecctraDSN(board, dsn): sys.exit("Specctra export failed")
    ses = os.path.join(work, "placed.ses")
    cmd = ["java", "-Djava.awt.headless=true", "-jar", "{jar}", "-de", "{dsn}", "-do", "{ses}",
           "-mp", str(a.passes), "-mt", str(a.threads), "--gui.enabled=false"]
    if a.host:
        remote = "route-fujisid"
        subprocess.run(["ssh", a.host, "mkdir -p %s" % remote], check=True)
        subprocess.run(["rsync", "-a", a.jar, dsn, "%s:%s/" % (a.host, remote)], check=True)
        r = " ".join(c.format(jar=os.path.basename(a.jar), dsn="placed.dsn", ses="placed.ses") for c in cmd)
        subprocess.run(["ssh", a.host, "cd %s && rm -f placed.ses && %s" % (remote, r)], check=True)
        subprocess.run(["rsync", "-a", "%s:%s/placed.ses" % (a.host, remote), ses], check=True)
    else:
        subprocess.run([c.format(jar=a.jar, dsn=dsn, ses=ses) for c in cmd], check=True)
    if not os.path.exists(ses): sys.exit("Freerouting wrote no session")
    shutil.copyfile(ses, gen.SES)
    print("%s: written from %s" % (os.path.normpath(gen.SES), dsn))


if __name__ == "__main__":
    main()
