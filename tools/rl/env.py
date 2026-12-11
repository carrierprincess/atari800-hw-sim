"""FujiEnv: a Gymnasium environment for one game on one backend (backends.py).

The game is described by a spec file (JSON, kept with the training code, not here):

    {
      "id": "pong-miertink", "machine": "2600",
      "rom": "pong-miertink/pong-atari2600.bin",          relative to $FUJIRL_ROMS, or absolute
      "setup": [{"console": ["select"], "frames": 60}, {"frames": 10}, ...],
                                                         inputs from power-on to the first play frame
      "ready": [{"addr": "0xa0", "eq": 1}, ...],         all checked after setup
      "score": [{"addr": "0x8b", "fmt": "bin", "bytes": 1, "sign": 1}, ...],
                                                         a field may also have "and" (a mask on each
                                                         byte before decoding) and "scale"
      "lives": {"addr": "0xb9"},                         optional; given to wrappers as info["lives"]
      "done": {"addr": "0xa0", "eq": 2},                 or a list: any one of them ends the game
      "actions": [[0], ["up"], ["down"]]                 the stick switches each action holds
      "noop_max": 0,                                     optional: caps the idle steps after a reset
      "shaping": {"alive": 0.01, "death": -1}            optional, training only (shaped=True):
                                                         added per step, and when the game ends
    }

Observation: the picture, cropped to the backend's view of the active screen (VIEW below), turned
to luminance, resized to 84x84 by area, as the max of the last two frames of each step. Stack
frames with gymnasium.wrappers.FrameStackObservation.

Reward: the change in score (RAM, a test-only read). The picture is the only thing a deployed
player sees.
"""
import json
import os

import cv2
import gymnasium as gym
import numpy as np

from backends import BACKENDS

cv2.setNumThreads(1)               # one console per process: many of them run side by side

BITS = {"up": 1, "down": 2, "left": 4, "right": 8, "fire": 16}
CON = {"reset": 8, "select": 2}

# The part of each backend's picture that is the console's active screen, as (x0, y0, x1, y1) in
# pixels of that backend's frame. Measured so both cover the same TIA dots (tools/rl/view_check.py).
VIEW = {
    ("stella", "2600"): None,          # the core's whole frame: 160 dots by its lines
    # the NTSC set at its default knobs on a 2600's RF lead: Stella's 228 lines, one row each, and its
    # 160 dots at 4 pixels each; view_check.py on Pong, correlation 0.976
    ("fujibench", "2600"): (73, 7, 712, 235),
}


def _addr(s):
    return int(s, 0) if isinstance(s, str) else int(s)


def read_value(backend, field):
    n = field.get("bytes", 1)
    raw = backend.ram(_addr(field["addr"]), n)
    if "and" in field:
        raw = bytes(b & _addr(field["and"]) for b in raw)
    if field.get("fmt", "bin") == "bcd":
        v = 0
        for b in raw:
            v = v * 100 + (b >> 4) * 10 + (b & 15)
        return v * field.get("scale", 1)
    return int.from_bytes(raw, "little") * field.get("scale", 1)


def matches(backend, rule):
    if isinstance(rule, list):
        return any(matches(backend, r) for r in rule)
    v = read_value(backend, rule)
    if "eq" in rule:
        return v == rule["eq"]
    if "ne" in rule:
        return v != rule["ne"]
    raise ValueError(rule)


def load_spec(path):
    with open(path) as f:
        spec = json.load(f)
    rom = spec["rom"]
    if not os.path.isabs(rom):
        rom = os.path.join(os.environ.get("FUJIRL_ROMS", ""), rom)
    spec["rom_path"] = rom
    return spec


class FujiEnv(gym.Env):
    metadata = {"render_modes": ["rgb_array"], "render_fps": 60}

    def __init__(self, spec, backend="stella", frameskip=4, sticky=0.25, noop_max=30,
                 max_frames=108000, seed=1, render_mode=None, view=None, backend_kw=None, delay=0,
                 phase=None, shaped=False):
        self.spec = load_spec(spec) if isinstance(spec, str) else spec
        self.b = BACKENDS[backend](self.spec["rom_path"], seed=seed, **(backend_kw or {}))
        self.view = view if view is not None else VIEW.get((backend, self.spec["machine"]))
        self.frameskip, self.sticky, self.noop_max, self.max_frames = frameskip, sticky, noop_max, max_frames
        if "noop_max" in self.spec:
            self.noop_max = min(self.noop_max, int(self.spec["noop_max"]))
        self.shaping = self.spec.get("shaping", {}) if shaped else {}
        # frames before a decision reaches the stick's switches. The AI stick changes them within
        # two lines of a field's end, so a game reading them after VSYNC sees the decision in the
        # next frame: delay 0. (Until 2026-12-11 it looked once a millisecond, 0-15 lines late.)
        # a number, or (lo, hi) drawn for each decision; -1 means (0, 1). An edge-triggered button
        # read early in the frame can see the stick's change one or two frames late.
        self.delay = (0, 1) if delay == -1 else (tuple(delay) if isinstance(delay, (tuple, list)) else (delay, delay))
        # extra single frames after the start, so decisions fall on every phase of the game's own
        # frame cycles: None draws 0-3 each episode (a stick decides whenever its tuner's fields
        # fall); a number fixes it
        self.phase = phase
        self.render_mode = render_mode
        self.actions = [sum(BITS[k] for k in a if k) if a != [0] else 0 for a in self.spec["actions"]]
        self.action_space = gym.spaces.Discrete(len(self.actions))
        self.observation_space = gym.spaces.Box(0, 255, (84, 84), np.uint8)
        self.start = None              # state at the first play frame (where the backend has states)
        self.rng = np.random.default_rng(seed)
        self.last_bits = 0

    # -- the picture -------------------------------------------------------------------------
    def gray(self):
        f = self.b.frame()
        if self.view:
            x0, y0, x1, y1 = self.view
            f = f[y0:y1, x0:x1]
        return cv2.cvtColor(np.ascontiguousarray(f), cv2.COLOR_RGB2GRAY)

    def obs84(self, g):
        return cv2.resize(g, (84, 84), interpolation=cv2.INTER_AREA)

    def render(self):
        return np.ascontiguousarray(self.b.frame())

    # -- reset ---------------------------------------------------------------------------------
    def _setup(self):
        for st in self.spec["setup"]:
            s0 = sum(BITS[k] for k in st.get("stick", []))
            con = sum(CON[k] for k in st.get("console", []))
            self.b.input(s0, 0, con)
            self.b.run(st["frames"])
        self.b.input(0, 0, 0)
        ready = self.spec.get("ready", [])
        if not all(matches(self.b, r) for r in (ready if isinstance(ready, list) else [ready])):
            raise RuntimeError(f"{self.spec['id']}: setup did not reach play on {self.b.name}")

    def reset(self, *, seed=None, options=None):
        super().reset(seed=seed)
        if seed is not None:
            self.rng = np.random.default_rng(seed)
        if self.start is not None:
            self.b.load(self.start)
        elif not getattr(self, "_set_up_once", False):
            self._setup()
            self.start = self.b.save()
            self._set_up_once = True
        else:                          # no save states: power the console off and on again
            self.b.power_cycle()
            self._setup()
        self.frames = 0
        self.last_bits = 0
        self.score = self._score()
        for _ in range(int(self.rng.integers(0, self.noop_max + 1))):
            self.b.input(0, 0, 0)
            self.b.run(self.frameskip)
            self.frames += self.frameskip
        extra = int(self.rng.integers(0, 4)) if self.phase is None else int(self.phase)
        if extra:
            self.b.input(0, 0, 0)
            self.b.run(extra)
            self.frames += extra
        self.score = self._score()
        g = self.gray()
        return self.obs84(g), self._info()

    def _info(self):
        lives = self.spec.get("lives")
        return {"lives": read_value(self.b, lives)} if lives else {}

    def _score(self):
        return sum(f.get("sign", 1) * read_value(self.b, f) for f in self.spec["score"])

    # -- step ----------------------------------------------------------------------------------
    def step(self, action):
        bits = self.actions[int(action)]
        prev = None
        lo, hi = self.delay
        delay = int(self.rng.integers(lo, hi + 1)) if hi > lo else lo
        for i in range(self.frameskip):
            if i < delay:
                held = self.last_bits
            elif self.sticky and self.rng.random() < self.sticky:
                held = self.last_bits
            else:
                held = bits
            self.last_bits = held
            self.b.input(held, 0, 0)
            self.b.run(1)
            if i == self.frameskip - 2:
                prev = self.gray()
        g = self.gray()
        if prev is not None and prev.shape == g.shape:
            g = np.maximum(g, prev)
        self.frames += self.frameskip
        s = self._score()
        reward = float(s - self.score)
        self.score = s
        terminated = matches(self.b, self.spec["done"])
        if self.shaping:
            reward += self.shaping.get("alive", 0.0)
            if terminated:
                reward += self.shaping.get("death", 0.0)
        truncated = self.frames >= self.max_frames
        return self.obs84(g), reward, terminated, truncated, self._info()
