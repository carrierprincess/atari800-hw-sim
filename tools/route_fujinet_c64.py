#!/usr/bin/env python3
"""Route the new connections of the Commodore FujiNet board with Freerouting.

    python3 tools/route_fujinet_c64.py --jar <freerouting-2.6.0.jar> [--work <scratch dir>]

Builds the placed board (make_fujinet_c64.py placed), marks the copper kept from the base board
as fixed, exports it as a Specctra design with the board's net classes (power 0.5 mm, bus lines
0.3 mm, the rest 0.25 mm) and the two ground pours as planes, runs Freerouting without its window,
and writes the session to hardware/fujinet-c64/fujinet-c64.ses. make_fujinet_c64.py pcb reads
that session back, so the board itself is rebuilt the same on every run; only this step needs
Java and Freerouting (https://github.com/freerouting/freerouting, release 2.6.0 was used)."""
import argparse, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_fujinet_c64 as gen


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jar", required=True, help="Freerouting jar")
    ap.add_argument("--work", help="scratch directory (default: a new temporary one)")
    ap.add_argument("--passes", type=int, default=50)
    a = ap.parse_args()
    work = a.work or tempfile.mkdtemp(prefix="route-fujinet-c64-")
    os.makedirs(work, exist_ok=True)
    placed = os.path.join(work, "placed.kicad_pcb")
    subprocess.run([sys.executable, os.path.join(HERE, "make_fujinet_c64.py"), "placed", placed], check=True)

    import pcbnew
    board = pcbnew.LoadBoard(placed)
    gen.set_netclasses(board, pcbnew)
    for t in board.GetTracks(): t.SetLocked(True)          # the base copper stays as it is
    dsn = os.path.join(work, "placed.dsn")
    if not pcbnew.ExportSpecctraDSN(board, dsn): sys.exit("Specctra export failed")
    ses = os.path.join(work, "placed.ses")
    subprocess.run(["java", "-Djava.awt.headless=true", "-jar", a.jar, "-de", dsn, "-do", ses,
                    "-mp", str(a.passes), "-mt", "1", "--gui.enabled=false"], check=True)
    if not os.path.exists(ses): sys.exit("Freerouting wrote no session")
    shutil.copyfile(ses, gen.SES)
    print("%s: written from %s" % (os.path.normpath(gen.SES), dsn))


if __name__ == "__main__":
    main()
