#!/usr/bin/env python3
"""Check pc/video.c, the renderer: python3 tools/check_video.py [--seeds 1-2] [--frames N] [--width 398] [--jobs 2]
[--only fields|scenes|logic] [--fields 0-15,62] [--scene menu,ending] [--part 2/8] [--build-only | --no-build] [--shots N]

Builds tools/video_compare.c with the game, once with both renderers in it: pc/snes/ppu.c (the reference) and pc/video.c. Then runs
  fields  every field, invented play: all pictures equal at 256; middle and sides of the wide picture right (see video_compare.c)
  scenes  title, menus, demos, pause menu, game over, the four endings with the staff roll
  logic   the same play drawn 256, 342, 398 and 432 pixels wide: all memory (WRAM, VRAM, CGRAM, OAM, battery RAM) must be equal
--part i/n takes every n-th run of what is chosen, so that n parts, side by side, are the whole. Parts can start together: the first one
builds, the others wait for it. --frames is 3000 for fields and logic, 6000 for scenes (9500 for an ending: the whole staff roll).
--shots N keeps a wide picture every N frames. Those, and pictures that differ, are PNG files in build/video_check/pictures."""
import argparse, fcntl, glob, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
D = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = D
sys.path.insert(0, os.path.join(ROOT, "tools"))
from rgbpng import write_png

OUT = os.path.join(D, "build/video_check")
PICTURES = os.path.join(OUT, "pictures")
EXE = os.path.join(OUT, "video_compare")
ROM = os.path.join(D, "baserom/umihara.sfc")
FLAGS = "-O2 -w -fno-strict-aliasing -fwrapv -DUMIHARA_PROGRAM".split()
PUBLIC = "ppu_fb ppu_line ppu_draw ppu_hdma ppu_hdma_init ppu_frame_start ppu_frame_begin ppu_take_hdma_cost ppu_mosaic_write ppu_mosaic_counter hdma_cpu_speed".split()
SCENES = ["menu", "idle", "pause", "gameover", "ending"]
FRONT = re.compile(r"^(headless|window|menu|settings|osd.*|ui.*|video)\.c$")


def build():
    """compile everything if a source is newer than the program; one process at a time"""
    os.makedirs(OUT, exist_ok=True)
    os.environ["TMPDIR"] = OUT                       # /tmp is memory on some machines
    with open(os.path.join(OUT, "lock"), "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        sources = [f for folder in ("c", "pc", "tools", "pc/3rd/*", "pc/snes", "pc/lakesnes") for f in glob.glob(os.path.join(D, folder, "*.[ch]"))]
        newest = max(os.path.getmtime(f) for f in sources + [__file__])
        if not os.path.exists(EXE) or os.path.getmtime(EXE) < newest:
            try:
                compile_all()
            except subprocess.CalledProcessError as e:
                sys.exit("does not build: " + e.cmd[-1])
            os.utime(EXE, (newest, newest))          # as old as what it was made from: a change during the build counts
    return EXE


def compile_all():
    pc = os.path.join(ROOT, "pc")
    inc = ["-I" + os.path.join(pc, "snes"), "-I" + os.path.join(pc, "lakesnes"), "-I" + os.path.join(D, "pc")]
    names = lambda prefix: ["-D%s=%s_%s" % (n, prefix, n.replace("ppu_", "")) for n in PUBLIC]
    jobs = [(f, "c_", []) for f in glob.glob(D + "/c/*.c")]
    jobs += [(f, "p_", []) for f in glob.glob(D + "/pc/*.c") if not FRONT.match(os.path.basename(f))]
    jobs += [(f, "s_", []) for f in [pc + "/lakesnes/statehandler.c"]]
    jobs += [(f, "3_", []) for f in glob.glob(D + "/pc/3rd/*/*.c")]
    jobs += [(pc + "/snes/ppu.c", "ref_", names("ref")), (D + "/pc/video.c", "vid_", names("vid") + ["-DVIDEO_CHECK"]),
             (D + "/tools/video_compare.c", "t_", [])]
    def compile(job):
        src, prefix, extra = job
        obj = os.path.join(OUT, prefix + os.path.basename(src)[:-2] + ".o")
        subprocess.run(["gcc", *FLAGS, *extra, *inc, "-c", "-o", obj, src], check=True)
        return obj
    with ThreadPoolExecutor(3) as ex:
        objects = list(ex.map(compile, jobs))
    subprocess.run(["gcc", "-o", EXE + ".new", *objects, "-lm"], check=True)
    os.replace(EXE + ".new", EXE)


def field_ids():
    """the ids in use: the others share field 0's header"""
    rom = open(ROM, "rb").read()
    table = 0x0F218
    heads = [int.from_bytes(rom[table + 2 * i:table + 2 * i + 2], "little") for i in range(64)]
    return [i for i in range(64) if i == 0 or heads[i] != heads[0]]


def endings():
    rom = open(ROM, "rb").read()
    head = lambda i: int.from_bytes(rom[0x0F218 + 2 * i:0x0F218 + 2 * i + 2], "little")
    return [i for i in field_ids() if rom[0x8000 + (head(i) & 0x7FFF) + 0x21] == 0xFF]


def numbers(text):
    """"1-3,7" -> [1, 2, 3, 7]"""
    out = []
    for piece in text.split(","):
        lo, _, hi = piece.partition("-")
        out += range(int(lo), int(hi or lo) + 1)
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--seeds", default="1")
    p.add_argument("--frames", type=int)
    p.add_argument("--width", type=int, default=398)
    p.add_argument("--jobs", type=int, default=2)
    p.add_argument("--only", choices=["fields", "scenes", "logic"])
    p.add_argument("--fields", help="ids, e.g. 0-15,62; for scenes: the fields of the endings")
    p.add_argument("--scene", help="some of " + ",".join(SCENES))
    p.add_argument("--part", default="1/1")
    p.add_argument("--build-only", action="store_true")
    p.add_argument("--no-build", action="store_true")
    p.add_argument("--shots", type=int, default=0)
    a = p.parse_args()
    seeds = numbers(a.seeds)
    part, parts = map(int, a.part.split("/"))
    scenes = a.scene.split(",") if a.scene else SCENES
    if not 1 <= part <= parts or not set(scenes) <= set(SCENES):
        p.error("no such part or scene")
    exe = EXE if a.no_build else build()
    if a.build_only:
        return 0
    os.makedirs(PICTURES, exist_ok=True)
    ids = numbers(a.fields) if a.fields else field_ids()
    frames = a.frames or 3000

    runs = []                                        # (label, arguments)
    wide = ["--width", a.width, "--folder", PICTURES, "--shots", a.shots]
    if a.only in (None, "fields"):
        runs += [("field %d seed %d" % (i, s), ["--field", i, "--seed", s * 100 + i, "--frames", frames, *wide]) for s in seeds for i in ids]
    if a.only in (None, "scenes"):
        runs += [("%s seed %d" % (n, s), ["--scene", n, "--seed", s, "--frames", a.frames or 6000, *wide]) for s in seeds for n in scenes if n != "ending"]
        if "ending" in scenes:
            runs += [("ending from field %d" % i, ["--scene", "ending", "--field", i, "--frames", a.frames or 9500, *wide])
                     for i in endings() if not a.fields or i in ids]
    logic = []
    if a.only in (None, "logic"):
        logic = [(i, s) for s in seeds for i in (ids if a.fields else ids[::4])]
    runs, logic = runs[part - 1::parts], logic[part - 1::parts]
    if not runs and not logic:
        p.error("nothing to run")

    def run(args):
        o = dict(zip(args[::2], map(str, args[1::2])))
        mine = "%s/%s-%s-%s-*" % (PICTURES, o.get("--scene", "play"), o.get("--field", "-1"), o.get("--seed", "1"))
        if "--plain" not in o:
            for f in glob.glob(mine):                # an earlier run's
                os.remove(f)
        r = subprocess.run([exe, ROM, *map(str, args)], capture_output=True, text=True, cwd=OUT)
        for f in glob.glob(mine + ".rgb") if "--plain" not in o else []:
            d = open(f, "rb").read()
            write_png(f[:-4] + ".png", len(d) // 224 // 3, 224, d)
            os.remove(f)
        return r.returncode, (r.stdout + r.stderr).strip()
    bad, total = 0, [0] * 6
    with ThreadPoolExecutor(a.jobs) as ex:
        for (label, _), (status, text) in zip(runs, ex.map(lambda r: run(r[1]), runs)):
            m = re.search(r"pictures (\d+) wrong (\d+), middles (\d+) wrong (\d+), sides (\d+) wrong (\d+)", text)
            if m:
                total = [x + int(y) for x, y in zip(total, m.groups())]
            if status or not m:
                bad += 1
                print("FAIL %s\n    %s" % (label, text.replace("\n", "\n    ")))
        widths = (256, 342, 398, 432)
        same = 0
        plays = [(i, s, w) for i, s in logic for w in widths]
        answers = list(ex.map(lambda t: run(["--field", t[0], "--seed", t[1] * 100 + t[0], "--frames", frames, "--plain", t[2]]), plays))
        for k, (i, s) in enumerate(logic):
            four = answers[4 * k:4 * k + 4]
            if len({t for _, t in four}) == 1 and four[0][1].startswith("memory"):
                same += 1
            else:
                bad += 1
                print("FAIL logic, field %d seed %d: %s" % (i, s, four))
    if runs:
        print("%d pictures at 256, %d wrong; %d middles of wide ones, %d wrong; %d sides, %d wrong" % tuple(total))
    if logic:
        print("%d of %d plays leave the same memory at widths %s" % (same, len(logic), ", ".join(map(str, widths))))
    print("FAIL" if bad else "OK")
    return bad > 0


if __name__ == "__main__":
    sys.exit(main())
