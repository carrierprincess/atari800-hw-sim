#!/usr/bin/env python3
"""Route the cartridge board with Freerouting.

    python3 tools/route_cart.py --jar <freerouting-2.6.0.jar> [--host <ssh host>] [--work <scratch dir>]

Builds the placed board (make_cart_kicad.py placed), exports it as a Specctra design with the
board's net classes (power 0.3 mm, the rest 0.15 mm) and its keep-outs (a strip along the outline,
and no vias where the silkscreen stamp goes), runs Freerouting without its window, and writes the
session to hardware/cart/cart.ses. make_cart_kicad.py pcb reads that session back, so the board
itself is rebuilt the same on every run; only this step needs Java and Freerouting
(https://github.com/freerouting/freerouting, release 2.6.0 was used). With --host, Freerouting
runs on that machine over ssh (the jar path is then a path there), and the design and session are
copied with rsync."""
import argparse, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_cart_kicad as gen


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jar", required=True, help="Freerouting jar")
    ap.add_argument("--host", help="run Freerouting on this ssh host")
    ap.add_argument("--remote-dir", default="route-cart", help="work folder on the host (default ~/route-cart)")
    ap.add_argument("--work", help="scratch directory (default: a new temporary one)")
    ap.add_argument("--passes", type=int, default=100)
    a = ap.parse_args()
    work = a.work or tempfile.mkdtemp(prefix="route-cart-")
    os.makedirs(work, exist_ok=True)
    placed = os.path.join(work, "placed.kicad_pcb")
    subprocess.run([sys.executable, os.path.join(HERE, "make_cart_kicad.py"), "placed", placed], check=True)

    import pcbnew
    board = pcbnew.LoadBoard(placed)
    gen.set_netclasses(board, pcbnew)
    dsn = os.path.join(work, "placed.dsn")
    if not pcbnew.ExportSpecctraDSN(board, dsn): sys.exit("Specctra export failed")
    ses = os.path.join(work, "placed.ses")
    route = ["java", "-Djava.awt.headless=true", "-jar", a.jar, "-de", "placed.dsn", "-do", "placed.ses",
             "-mp", str(a.passes), "-mt", "1", "--gui.enabled=false"]
    if a.host:
        subprocess.run(["ssh", a.host, "mkdir -p %s && rm -f %s/placed.ses" % (a.remote_dir, a.remote_dir)], check=True)
        subprocess.run(["rsync", "-a", dsn, "%s:%s/" % (a.host, a.remote_dir)], check=True)
        subprocess.run(["ssh", a.host, "cd %s && %s" % (a.remote_dir, " ".join(route))], check=True)
        subprocess.run(["rsync", "-a", "%s:%s/placed.ses" % (a.host, a.remote_dir), ses], check=True)
    else:
        subprocess.run(route, check=True, cwd=work)
    if not os.path.exists(ses): sys.exit("Freerouting wrote no session")
    shutil.copyfile(ses, gen.SES)
    print("%s: written from %s" % (os.path.normpath(gen.SES), dsn))


if __name__ == "__main__":
    main()
