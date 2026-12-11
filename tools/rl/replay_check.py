"""Play one fixed stick log through two backends from their starts and compare the game's RAM.

    python replay_check.py SPEC LOG --watch 0x8d,0x95,0xaa,0x80 [--a stella] [--b fujibench]
    python replay_check.py SPEC LOG --record CKPT [--steps 600]      writes LOG from a policy on --a

LOG has one line per frame: the stick bits held. Both backends run the spec's setup, no idle steps,
no sticky actions, then the log one frame at a time. Printed: the first frames where the watched
bytes differ, and for each backend the frames where the stick's button goes down and where the
first watched byte changes.
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from env import FujiEnv  # noqa: E402


def make(spec, backend):
    return FujiEnv(spec, backend=backend, frameskip=1, sticky=0.0, noop_max=0, phase=0, seed=1)


def record(a):
    import gymnasium as gym
    import torch
    sys.path.insert(0, os.path.expanduser("~/dev/temp/fujirl/fujirl"))
    from train_ppo import Agent
    env = FujiEnv(a.spec, backend=a.a, frameskip=4, sticky=0.0, noop_max=0, phase=0, seed=1)
    agent = Agent(env.action_space.n)
    agent.load_state_dict(torch.load(a.record, map_location="cpu", weights_only=False)["model"])
    st = gym.wrappers.FrameStackObservation(env, 4)
    o, _ = st.reset(seed=1)
    rng = torch.Generator().manual_seed(1)
    with open(a.log, "w") as f:
        for _ in range(a.steps):
            with torch.no_grad():
                lg = agent.pi(agent.body(torch.tensor(np.array(o)[None], dtype=torch.float32) / 255))
                act = int(torch.multinomial(torch.softmax(lg, -1), 1, generator=rng))
            for _ in range(4):
                f.write(f"{env.actions[act]}\n")
            o, r, t, tr, _ = st.step(act)
            if t or tr:
                break


def play(spec, backend, log, watch):
    env = make(spec, backend)
    env.reset(seed=1)
    rows = []
    for bits in log:
        env.b.input(bits, 0, 0)
        env.b.run(1)
        rows.append([env.b.ram(w, 1)[0] for w in watch])
    return np.array(rows)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("spec")
    p.add_argument("log")
    p.add_argument("--a", default="stella")
    p.add_argument("--b", default="fujibench")
    p.add_argument("--watch", default="0x8d,0x95,0xaa,0x80")
    p.add_argument("--record", default=None, help="a checkpoint: write LOG from its play on --a")
    p.add_argument("--steps", type=int, default=600)
    a = p.parse_args()
    if a.record:
        record(a)
        return
    watch = [int(x, 0) for x in a.watch.split(",")]
    log = [int(x) for x in open(a.log)]
    ra, rb = play(a.spec, a.a, log, watch), play(a.spec, a.b, log, watch)
    diff = np.where((ra != rb).any(1))[0]
    print(f"{len(log)} frames; watched {a.watch}; frames that differ: {len(diff)}")
    for f in diff[:12]:
        print(f"  frame {f}: {a.a} {[hex(x) for x in ra[f]]}  {a.b} {[hex(x) for x in rb[f]]}")
    presses = [f for f in range(1, len(log)) if log[f] & 16 and not log[f - 1] & 16]
    print(f"button down at frames {presses[:12]}")
    for name, r in ((a.a, ra), (a.b, rb)):
        ch = [f for f in range(1, len(r)) if r[f][1] > r[f - 1][1]]
        print(f"{name}: {hex(watch[1])} rises at frames {ch[:12]}; {hex(watch[0])} at end {hex(r[-1][0])}")


if __name__ == "__main__":
    main()
