"""Machines the RL environment can run a game on, behind one small interface.

Each backend holds one console with a stick in each jack and gives back the picture, RAM for
scoring, and (where the emulator has them) save states:

    b.input(stick0, stick1, console)   stick bits UP 1, DOWN 2, LEFT 4, RIGHT 8, FIRE 16;
                                       console bits RESET 8, SELECT 2
    b.run(frames)
    b.frame() -> HxWx3 uint8 (the picture after the last frame)
    b.ram(addr, n) -> bytes            test-only debug read, for reward in training
    b.save() -> bytes or None, b.load(bytes)

Backends:
    StellaBackend     Stella's libretro core (the referee build) through stella/libse.so
    FujibenchBackend  a fujibench bench through libfujifarm: the 2600 block with a cartridge, two
                      joystick blocks and a television on its RF lead; the picture is the set's

One backend per process: the libretro core keeps global state.
"""
import ctypes
import os

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
CON_RESET, CON_SELECT = 8, 2


class StellaBackend:
    name = "stella"

    def __init__(self, rom, seed=1, core=None, lib=None):
        core = core or os.environ.get("STELLA_CORE",
                                      os.path.expanduser("~/dev/temp/fujirl/stella_ref/core/stella_ref_libretro.so"))
        lib = lib or os.environ.get("FUJIRL_SE", os.path.join(HERE, "build", "libse.so"))
        self.L = L = ctypes.CDLL(lib)
        L.se_open.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint32]
        L.se_input.argtypes = [ctypes.c_int] * 3
        L.se_run.argtypes = [ctypes.c_int]
        L.se_frame.argtypes = [ctypes.POINTER(ctypes.c_int)] * 2
        L.se_frame.restype = ctypes.POINTER(ctypes.c_uint32)
        L.se_ram.argtypes = [ctypes.c_char_p, ctypes.c_int]
        L.se_save.argtypes = [ctypes.c_char_p, ctypes.c_int]
        L.se_load.argtypes = [ctypes.c_char_p, ctypes.c_int]
        if L.se_open(core.encode(), rom.encode(), seed) != 0:
            raise RuntimeError(f"Stella would not start {rom}")
        self._ram = ctypes.create_string_buffer(128)

    def input(self, s0, s1=0, con=0):
        self.L.se_input(s0, s1, con)

    def run(self, n):
        self.L.se_run(n)

    def frame(self):
        w, h = ctypes.c_int(), ctypes.c_int()
        p = self.L.se_frame(ctypes.byref(w), ctypes.byref(h))
        a = np.ctypeslib.as_array(p, shape=(h.value, w.value)).view(np.uint8).reshape(h.value, w.value, 4)
        return a[:, :, 2::-1]          # XRGB8888 little-endian is B,G,R,X in memory

    def ram(self, addr, n):
        self.L.se_ram(self._ram, 128)
        o = addr - 0x80
        return self._ram.raw[o:o + n]

    def save(self):
        n = self.L.se_state_size()
        b = ctypes.create_string_buffer(n)
        if self.L.se_save(b, n) != 0:
            return None
        return b.raw

    def load(self, state):
        if self.L.se_load(state, len(state)) != 0:
            raise RuntimeError("Stella refused the state")


class FujibenchBackend:
    name = "fujibench"

    def __init__(self, rom, seed=1, machine="2600", lib=None, opts=""):
        lib = lib or os.environ.get("FUJIFARM_LIB",
                                    os.path.expanduser("~/dev/temp/fujifarm/fujifarm/build-head/libfujifarm.so"))
        self.L = L = ctypes.CDLL(lib)
        L.ff_create.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
        L.ff_create.restype = ctypes.c_void_p
        L.ff_reset.argtypes = [ctypes.c_void_p, ctypes.c_uint64]
        L.ff_console.argtypes = [ctypes.c_void_p, ctypes.c_int]
        L.ff_step.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int]
        L.ff_frame_rgba.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int)]
        L.ff_frame_rgba.restype = ctypes.POINTER(ctypes.c_uint8)
        L.ff_ram.argtypes = [ctypes.c_void_p, ctypes.c_uint16, ctypes.c_char_p, ctypes.c_int]
        err = ctypes.create_string_buffer(512)
        self.f = L.ff_create(machine.encode(), rom.encode(), opts.encode(), err, 512)
        if not self.f:
            raise RuntimeError(f"fujibench would not set up {rom}: {err.value.decode()}")
        self.sticks = bytearray(2)
        self.con = 0
        self._ram = ctypes.create_string_buffer(256)
        self._align()

    def _align(self):
        # The bench counts frames from the console's first VSYNC, Stella from its first partial
        # frame, so after the same setup the bench's game is a frame behind Stella's (Flappy Bird's
        # frame counter, tools/rl/replay_check.py). One idle frame first puts them level.
        self.L.ff_step(self.f, bytes(2), 2, 1)

    def input(self, s0, s1=0, con=0):
        self.sticks[0], self.sticks[1] = s0, s1
        if con != self.con:
            self.L.ff_console(self.f, con)
            self.con = con

    def run(self, n):
        self.L.ff_step(self.f, bytes(self.sticks), 2, n)

    def frame(self):
        w, h = ctypes.c_int(), ctypes.c_int()
        p = self.L.ff_frame_rgba(self.f, ctypes.byref(w), ctypes.byref(h))
        return np.ctypeslib.as_array(p, shape=(h.value, w.value, 4))[:, :, :3]

    def ram(self, addr, n):
        self.L.ff_ram(self.f, addr, self._ram, n)
        return self._ram.raw[:n]

    def save(self):
        return None                    # fujibench save states have not landed yet

    def load(self, state):
        raise RuntimeError("fujibench has no save states yet")

    def power_cycle(self):
        self.L.ff_reset(self.f, 0)
        self._align()


BACKENDS = {"stella": StellaBackend, "fujibench": FujibenchBackend}
