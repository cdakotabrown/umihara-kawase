#!/usr/bin/env python3
"""Run Lua scripts in headless Mesen2 with the shared seeded random-input prelude.

  tools/mesen.py <script.lua> [--seeds 1-4] [--frames 20000] [--set NAME=VALUE ...]

Prints each seed's stdout with a "SEED <n>" header line. As a library: run(script, seed, frames, extra)
returns stdout text, and run_many() runs seeds in parallel."""
import argparse, contextlib, fcntl, json, os, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import game

ROOT = game.ROOT
MESEN = os.path.join(ROOT, "tools/mesen/Mesen")
ROM = os.path.join(game.DIR, game.ROM)
PRELUDE = os.path.join(ROOT, "tools/lua/random_input.lua")

def ensure_controller():
    """Mesen's default config has no SNES controller plugged in, which makes emu.setInput a silent no-op,
    and fills RAM randomly at power-on, which makes runs non-deterministic (breaks tools/lockstep.py).
    It also skips drawing frames when running faster than real time, which leaves stale screen buffers."""
    cfg = os.path.expanduser("~/.config/Mesen2/settings.json")
    if not os.path.exists(cfg):
        return
    d = json.load(open(cfg, encoding="utf-8-sig"))
    changed = False
    if d["Snes"]["Port1"].get("Type") != "SnesController":
        d["Snes"]["Port1"]["Type"] = "SnesController"
        changed = True
    if d["Snes"].get("RamPowerOnState") != "AllZeros" or d["Snes"].get("EnableRandomPowerOnState"):
        d["Snes"]["RamPowerOnState"] = "AllZeros"
        d["Snes"]["EnableRandomPowerOnState"] = False
        changed = True
    if not d["Snes"].get("DisableFrameSkipping"):
        d["Snes"]["DisableFrameSkipping"] = True
        changed = True
    if changed:
        json.dump(d, open(cfg, "w", encoding="utf-8"), indent=2)
        print("Mesen config: SNES controller on port 1, zeroed power-on RAM", file=sys.stderr)

@contextlib.contextmanager
def slot():
    """Wait for one of MESEN_SLOTS (default 6) machine-wide places, so parallel tools don't exhaust memory."""
    n = int(os.environ.get("MESEN_SLOTS", "6"))
    files = [open(os.path.join("/tmp", "mesen-slot-%d-%d" % (os.getuid(), k)), "w") for k in range(n)]
    try:
        while True:
            for f in files:
                try:
                    fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    yield
                    return
                except BlockingIOError:
                    pass
            time.sleep(0.1)
    finally:
        for f in files:
            f.close()

def run(script, seed=1, frames=20000, extra=None, timeout=None, rom=None):
    head = f"SEED={seed}\nFRAMES={frames}\n" + "".join(f"{k}={v}\n" for k, v in (extra or {}).items())
    src = head + open(PRELUDE).read() + "\n" + open(script).read()
    with tempfile.NamedTemporaryFile("w", suffix=".lua", delete=False) as f:
        f.write(src)
    env = dict(os.environ, DOTNET_ROOT=os.path.join(ROOT, "tools/dotnet"))
    timeout = timeout or max(60, frames // 300 + 60)
    try:
        with slot():
            p = subprocess.run([MESEN, "--testrunner", f"--timeout={timeout}", rom or ROM, f.name],
                               capture_output=True, text=True, env=env)
    finally:
        os.unlink(f.name)
    for line in p.stdout.splitlines():
        if line.startswith("LUAERR"):
            print(f"seed {seed}: {line}", file=sys.stderr)
            break
    return p.stdout

def parse_seeds(s):
    lo, _, hi = s.partition("-")
    return range(int(lo), int(hi or lo) + 1)

def run_many(script, seeds, frames, extra=None, jobs=None):
    ensure_controller()
    with ThreadPoolExecutor(jobs or os.cpu_count()) as ex:
        return list(zip(seeds, ex.map(lambda s: run(script, s, frames, extra), seeds)))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("script")
    ap.add_argument("--seeds", default="1")
    ap.add_argument("--frames", type=int, default=20000)
    ap.add_argument("--set", action="append", default=[])
    a = ap.parse_args()
    extra = dict(kv.split("=", 1) for kv in a.set)
    for seed, out in run_many(a.script, parse_seeds(a.seeds), a.frames, extra):
        print(f"SEED {seed}")
        sys.stdout.write(out)

if __name__ == "__main__":
    main()
