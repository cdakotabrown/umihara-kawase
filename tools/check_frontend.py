#!/usr/bin/env python3
"""Drives the window program without a display: first start, menu, settings, states, rewind, pads, sound, timing.

  tools/check_frontend.py [--program build/frontend/umihara] [--rom baserom/umihara.sfc] [--out FOLDER] [--jobs 4] [name...]
  tools/check_frontend.py --groups                    the groups, one name per line
  tools/check_frontend.py --group NAME ...            one group, in FOLDER/NAME: groups can run side by side, each takes under a minute;
                                                      "time" measures pacing and wants the machine to itself

Each test is a scripted player (UMI_ACTIONS, see pc/window.c) in a folder of its own; what the program says it does (UMI_LOG)
is checked, and pictures of all pages are left in --out/shots for looking at. Exit status 1 if anything fails."""
import argparse, os, re, shutil, struct, subprocess, sys, tempfile, time, zlib
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ap = argparse.ArgumentParser()
ap.add_argument("--program", default=os.path.join(HERE, "build/frontend/umihara"))
ap.add_argument("--rom", default=os.path.join(HERE, "baserom/umihara.sfc"))
ap.add_argument("--out", help="normally check_frontend beside the program")
ap.add_argument("--jobs", type=int, default=4)
ap.add_argument("--group")
ap.add_argument("--groups", action="store_true")
ap.add_argument("names", nargs="*")
args = ap.parse_args()
PROGRAM, ROM = os.path.abspath(args.program), os.path.abspath(args.rom)
OUT = os.path.abspath(args.out or os.path.join(os.path.dirname(PROGRAM), "check_frontend"))
if args.group: OUT = os.path.join(OUT, args.group)
SHOTS = os.path.join(OUT, "shots")


class Failed(Exception): pass


def need(condition, text):
    if not condition: raise Failed(text)


def call(command, timeout, **more):
    """exit status and output; through a file, because Wine's background services would hold a pipe open"""
    with tempfile.TemporaryFile(dir=OUT) as out:         # not in /tmp, which may be memory
        try: status = subprocess.run(command, stdout=out, stderr=subprocess.STDOUT, timeout=timeout, **more).returncode
        except subprocess.TimeoutExpired: status = None
        out.seek(0)
        return status, out.read().decode("utf-8", "replace")


class Script:
    """Builds UMI_ACTIONS; at(n) moves on by n ticks."""
    def __init__(self, start=10): self.t, self.actions = start, []
    def at(self, ticks): self.t += ticks; return self
    def do(self, *actions, gap=5):
        for a in actions: self.actions.append("%d:%s" % (self.t, a)); self.t += gap
        return self
    def key(self, *names, gap=5): return self.do(*["key=" + n for n in names], gap=gap)
    def play(self): return self.key("Return").at(700)    # from the title into the first field
    def button(self, *names, gap=8): return self.do(*["button=" + n for n in names], gap=gap)
    def __str__(self): return ",".join(self.actions)


def run(folder, script, *extra, env=(), program=PROGRAM, real_time=False, forced=True, timeout=60, code=0, kill_after=None):
    e = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", SDL_RENDER_DRIVER="software", UMI_LOG="1", UMI_ACTIONS=str(script), UMI_NEW="1", UMI_PAK="1")
    e.pop("UMI_FAST", None)
    if not real_time: e["UMI_FAST"] = "1"
    e.update(dict(env))
    for name in ("UMI_NEW", "UMI_PAK"):                  # {"UMI_NEW": ""}: with the offer to go on where one stopped; {"UMI_PAK": ""}: with unpacking
        if not e[name]: del e[name]
    if program.endswith(".exe"): e.update(SDL_VIDEODRIVER="dummy", WINEDEBUG="-all")     # its SDL has no "offscreen"
    command = (["wine"] if program.endswith(".exe") else []) + [program] + (["--folder", folder] if forced else []) + list(extra)
    if kill_after: command = ["timeout", "-s", "KILL", str(kill_after)] + command
    status, text = call(command, timeout, env=e, cwd=OUT)
    need(status is not None, "hangs:\n" + text[-1500:])
    with open(os.path.join(OUT, "logs", os.path.basename(folder.rstrip("/")) + ".txt"), "a") as f: f.write(text + "-" * 40 + "\n")
    need(kill_after or code is None or status == code, "exit status %d\n%s" % (status, text[-1500:]))
    need("script:" not in text, "the script went wrong:\n" + text[-1500:])
    return text


def unpacked(folder): return os.path.exists(folder + "/assets/fixed.json") and not os.path.exists(folder + "/assets.new")


def fresh(name, pak=True):
    folder = os.path.join(OUT, "players", name)
    if os.path.isdir(folder): os.chmod(folder, 0o755); shutil.rmtree(folder)
    os.makedirs(folder)
    if pak: shutil.copy(os.path.join(OUT, "umihara.pak"), folder)
    return folder


def png(path):
    data = open(path, "rb").read()
    need(data[:8] == b"\x89PNG\r\n\x1a\n", path + " is no PNG")
    at, body = 8, b""
    while at < len(data):
        n, kind = struct.unpack(">I4s", data[at:at + 8])
        chunk = data[at + 8:at + 8 + n]
        need(struct.unpack(">I", data[at + 8 + n:at + 12 + n])[0] == zlib.crc32(kind + chunk), "bad checksum in " + path)
        if kind == b"IHDR": w, h = struct.unpack(">II", chunk[:8])
        if kind == b"IDAT": body += chunk
        at += 12 + n
    raw, rows, above = zlib.decompress(body), [], bytes(w * 3)
    need(len(raw) == h * (1 + w * 3), "wrong length in " + path)
    for y in range(h):
        line = raw[y * (1 + w * 3):(y + 1) * (1 + w * 3)]
        above = bytes((a + b) & 255 for a, b in zip(line[1:], above)) if line[0] == 2 else line[1:]
        rows.append(above)
    return w, h, rows


def colours(picture): return len({row[i:i + 3] for row in picture[2] for i in range(0, len(row), 3)})
def memory(text): return [(m[0], int(m[1])) for m in re.findall(r"memory: (\w+), frame (\d+)", text)]
def ini(folder): return open(os.path.join(folder, "umihara.ini"), encoding="utf-8").read()
def setting(folder, name): m = re.search(r"^%s = ([^#\n]*)" % name, ini(folder), re.M); return m and m[1].strip()


# ---- first start -----------------------------------------------------------------------------------------------------

def first_start():
    """nothing there: wrong files are explained, then the right one starts the game; the second start needs no ROM"""
    folder = fresh("first", pak=False)
    def file(name, data):
        path = os.path.join(folder, name)
        open(path, "wb").write(data)
        return path
    rom = open(ROM, "rb").read()
    bad = [file("notes.txt", b"hello"), file("rom.zip", b"PK\3\4" + bytes(100)), file("other.bin", bytes(0x100000)),
           file("changed.bin", rom[:0x9000] + bytes([rom[0x9000] ^ 255]) + rom[0x9001:]), os.path.join(folder, "missing.sfc"), folder]
    s = Script().do("shot=%s/start.png" % SHOTS)
    for b in bad: s.do("drop=" + b)
    s.do("shot=%s/start_trouble.png" % SHOTS, "drop=" + ROM).at(200).do("memory", "quit")
    text = run(folder, s)
    troubles = re.findall(r"trouble: (.*)", text)
    need(len(troubles) == len(bad), "expected %d explanations, got %s" % (len(bad), troubles))
    need("nothing" not in text.lower().split("trouble")[0], "a complaint before anything happened")
    need("unpack" in troubles[1], "the ZIP is not explained: " + troubles[1])
    need(memory(text) and memory(text)[0][1] > 50, "the game did not start")
    need(unpacked(folder), "the files were not written")
    need("say: Ready" in text, "no word that the ROM was taken")
    text = run(fresh("first_hint", pak=False), Script().do("drop=" + ROM).at(700).do("quit"), real_time=True)
    need(text.find("Esc: menu") > text.find("say: Ready") > 0, "the first start does not say how to open the menu: " + text[-300:])
    text = run(folder, Script(200).do("memory", "quit"))
    need("start screen" not in text and "trouble" not in text and memory(text)[0][1] > 50, "the second start was not silent")


def first_start_quit():
    """the player gives up: Esc, and the Quit button with a pad and with the mouse"""
    folder = fresh("quit", pak=False)
    run(folder, Script().key("Escape").at(500))
    run(folder, Script().do("pad+").at(10).button("dpright", "a").at(500))
    need(not os.path.exists(folder + "/assets"), "files from nowhere")


def rom_beside_program():
    """program and ROM alone in a folder with a foreign name, no arguments; the 512-byte copier header; pak on the command line"""
    folder = fresh("海腹川背 Ünï", pak=False)
    program = shutil.copy(PROGRAM, folder)
    open(folder + "/wrong game.sfc", "wb").write(bytes(0x100000))
    open(folder + "/海腹 Käwase (Japan).smc", "wb").write(bytes(512) + open(ROM, "rb").read())
    s = Script(200).do("memory", "quit")
    text = run(folder, s, program=program, forced=False)
    need("start screen" not in text and memory(text), "the ROM beside the program was not used")
    need(unpacked(folder) and os.path.exists(folder + "/umihara.ini"), "the player's files are not beside the program")
    other = fresh("argument", pak=False)
    need(memory(run(other, s, ROM)), "the path of a ROM as argument")
    need(memory(run(fresh("argument2", pak=False), s, other + "/umihara.pak")), "the path of a pak as argument")


def not_writable():
    """program folder and user folder closed: explained, no crash; user folder open: used"""
    if PROGRAM.endswith(".exe"): return "skipped: Wine takes neither the folder's rights nor HOME from here"
    folder = fresh("closed", pak=False)
    program = shutil.copy(PROGRAM, folder)
    home = fresh("closed_home", pak=False)
    os.chmod(folder, 0o555); os.chmod(home, 0o555)
    env = {"HOME": home, "XDG_DATA_HOME": home}
    try:
        text = run(folder, Script().do("drop=" + ROM, "shot=%s/start_closed.png" % SHOTS).at(10).key("Escape"), program=program, forced=False, env=env)
        need("not writable" in text, "no word about the closed folder")
        os.chmod(home, 0o755)
        text = run(folder, Script().do("drop=" + ROM).at(200).key("F5").do("quit"), program=program, forced=False, env=env)
        need("Saved" in text and unpacked(home + "/umihara"), "the user folder is not used")
    finally:
        os.chmod(folder, 0o755); os.chmod(home, 0o755)
    folder = fresh("closed_pak")                      # a pak on a read-only disk: the game still runs
    os.chmod(folder, 0o555)
    try: text = run(folder, Script(150).key("F5", "F12").do("memory", "quit"))
    finally: os.chmod(folder, 0o755)
    need(memory(text) and "Not saved" in text and "cannot be saved" in text, "a closed folder is not reported")


# ---- umihara.ini -----------------------------------------------------------------------------------------------------

def ini_by_hand():
    """comments, unknown names and order stay; bad values are reported and ignored"""
    folder = fresh("ini")
    before = ("\ufeff; my file\r\n[video]\r\nscaling = CRT   # mine\r\nfuture_thing = 12 parsecs\r\nvolume = 900\r\nmusic = loud\r\n"
              "key_b = Space, Comma, Blorb\r\nkey_l =\r\nthis is no setting\r\n" + "x" * 3000 + "\r\n")
    open(folder + "/umihara.ini", "w", encoding="utf-8", newline="").write(before)
    text = run(folder, Script(100).key("Escape", "Up", "Up", "Return").key("Escape").do("size=640x480").at(5).do("quit"))
    after = ini(folder)
    for line in ("; my file", "[video]", "future_thing = 12 parsecs", "this is no setting", "x" * 3000): need(line in after, "lost: " + line[:40])
    need(re.search(r"scaling = crt +# mine", after), "scaling or its comment")
    need(setting(folder, "volume") == "100" and setting(folder, "music") == "100", "bad numbers did not go back to normal")
    need(setting(folder, "key_b") == "Space, Comma" and setting(folder, "key_l") == "none", "keys: %s / %s" % (setting(folder, "key_b"), setting(folder, "key_l")))
    need("line 5" in text and "volume cannot be" in text and "Blorb" in text, "the bad values are not reported")
    again = after
    run(folder, Script(60).do("size=700x500").at(5).do("quit"))
    need(re.sub(r"window_\w+ = .*", "", ini(folder)) == re.sub(r"window_\w+ = .*", "", again), "writing twice changes the file")


def ini_older():
    """a file from before there were play styles: its view was the default and becomes the new one, everything else stays; a choice made since then stays"""
    folder = fresh("ini_older")
    def start(text):
        open(folder + "/umihara.ini", "w").write(text)
        run(folder, Script(60).do("size=640x480").at(5).do("quit"))
        return [setting(folder, k) for k in ("play_style", "view", "volume", "sprite_limit")]
    need(start("view = original\nvolume = 40\nsprite_limit = on\n") == ["enhanced", "16:9", "40", "on"], "an older file: " + ini(folder)[:600])
    need(start("view = 16:10\nvolume = 40\n")[:2] == ["enhanced", "16:10"], "an older file with a view of its own")
    need(start("view = original\nplay_style = enhanced\n")[1] == "original", "4:3 cannot be chosen")


def ini_damaged():
    """a file of rubbish is put aside; a folder in its place does no harm"""
    folder = fresh("ini_damaged")
    rubbish = bytes(range(256)) * 40
    open(folder + "/umihara.ini", "wb").write(rubbish)
    text = run(folder, Script(60).do("shot=%s/ini_damaged.png" % SHOTS, "quit"))
    need("damaged" in text and open(folder + "/umihara.ini.damaged", "rb").read() == rubbish, "the damaged file is not kept aside")
    need(setting(folder, "scaling") == "sharp", "no fresh file")
    folder = fresh("ini_folder")
    os.mkdir(folder + "/umihara.ini")
    need(memory(run(folder, Script(60).do("size=640x480").at(5).do("memory", "quit"))), "umihara.ini is a folder")


# ---- menu ------------------------------------------------------------------------------------------------------------

PAGES = ["save", "load", "video", "sound", "controls", "game", "extras", "help"]

def tour(name, size, extra=(), settings=None):
    folder = fresh("tour_" + name)
    if settings: open(folder + "/umihara.ini", "w").write(settings)
    s = Script(300)
    if size: s.do("size=" + size).at(5)
    if settings: s.play()
    s.key("F5").at(200 if not size else 5).do("shot=%s/%s_playing.png" % (SHOTS, name)).key("Escape").do("shot=%s/%s_main.png" % (SHOTS, name))
    for p in PAGES:
        if p == "video" and settings: s.key("Down")       # in a field there is one more row, "Retry this field"
        s.key("Down", "Return").at(3).do("shot=%s/%s_%s.png" % (SHOTS, name, p))
        if p in ("controls", "help"): s.key(*["PageDown"] * 6).do("shot=%s/%s_%s_end.png" % (SHOTS, name, p))
        if p == "sound": s.key("Up", "Return").at(3).do("shot=%s/%s_soundtest.png" % (SHOTS, name)).key("Escape").key("Escape")
        elif p == "extras": s.key("Up", "Return").at(3).do("shot=%s/%s_about.png" % (SHOTS, name)).key("Escape").key("Escape")
        else: s.key("Escape")
    s.key("Down", "Return").at(3).do("shot=%s/%s_ask.png" % (SHOTS, name)).key("Escape", "Escape").at(5).do("memory", "quit")
    text = run(folder, s, *extra)
    shots = re.findall(r"shot: (\S+) (\d+)x(\d+) (\w+)", text)
    need(len(shots) == len(PAGES) + 7, "only %d pictures" % len(shots))
    titles = set(re.findall(r"menu: ([^/]+) /", text))
    need({"Save state", "Load state", "Video", "Sound", "Controls", "Game", "Extras", "Help", "About", "Sound test", "One moment"} <= titles, "pages seen: %s" % titles)
    need("menu: closed" in text, "the menu did not close")
    if size: need(all("%sx%s" % s[1:3] == size for s in shots), "pictures of the wrong size: %s" % shots[0][1:3].__str__())
    for path, *_ in shots: need(colours(png(path)) > 20, path + " looks empty")
    return shots

def pages_small(): "every page at 400 x 300"; tour("small", "400x300")
def pages_normal(): "every page at 896 x 672"; tour("normal", "896x672")
def pages_large(): "every page at 1920 x 1080"; tour("large", "1920x1080")
def pages_wide(): "every page over a wide view of a field, in a window of 21:9"; tour("wide", "1680x720", settings="view = fit\n")
def pages_fullscreen():
    "every page in fullscreen"
    shots = tour("full", None, ("--fullscreen",))
    need(len({s[1:3] for s in shots}) == 1, "the size changes on the way")


def menu_mouse():
    """hover, click, wheel, right button; the slider follows the click"""
    folder = fresh("mouse")
    s = Script(300).do("size=896x672").key("Escape").do("mouse=300x240", "mouse=300x283", "click=300x283").at(3)       # Sound
    s.do("click=640x110").at(3).do("shot=%s/mouse_slider.png" % SHOTS, "rightclick=300x300").at(3).do("rightclick=300x300").at(5).do("memory", "quit")
    text = run(folder, s)
    need("Sound / Volume" in text and "menu: closed" in text, "the mouse does not get around:\n" + text[-800:])
    need(0 < int(setting(folder, "volume")) < 100, "the slider stayed at " + setting(folder, "volume"))


def menu_pad():
    """the whole way with a controller: Select + Start held opens it, the game sees neither; change a value; back"""
    folder = fresh("pad")
    s = Script(300).do("pad+").at(20).do("memory", "button+back", "button+start", gap=1).at(45).do("button-back", "button-start").at(5)
    s.button("dpdown", "dpdown", "dpdown", "a", "dpdown", "dpdown", "dpright").do("shot=%s/pad_video.png" % SHOTS).button("b", "b").at(5)
    s.do("memory").at(60).do("pad-").at(10).do("memory", "quit")
    text = run(folder, s)
    need("Player 1" in text and "controller is gone" in text, "plugging in and out is not noticed")
    need("Video / Scaling" in text and "menu: closed" in text, "the pad does not get around:\n" + text[-800:])
    need(setting(folder, "scaling") == "integer", "scaling is " + setting(folder, "scaling"))


def two_pads():
    """player 2's pad and keys play too, or not; the second pad is told apart; a pad that goes away while in use opens the menu"""
    folder = fresh("two_pads")
    open(folder + "/umihara.ini", "w").write("p2_key_b = K\n")
    s = Script(300).do("pad=1", "pad+", "pad=2", "pad+").at(10).do("button+dpright").at(2).do("pads", "button-dpright").at(5).do("key+K").at(2).do("pads", "key-K").at(5)
    s.do("pad=1", "button+dpleft").at(2).do("pads", "button-dpleft").at(5)
    got = re.findall(r"pads: (\w+) (\w+)", run(folder, s.do("quit")))
    need(got == [("0100", "0100"), ("8000", "8000"), ("0200", "0000")], "taking turns: %s" % got)
    open(folder + "/umihara.ini", "a").write("player_2_plays = off\n")
    ini_text = ini(folder).replace("player_2_plays = on", "player_2_plays = off")
    open(folder + "/umihara.ini", "w").write(ini_text)
    text = run(folder, s := Script(300).do("pad=1", "pad+", "pad=2", "pad+").at(10).do("button+dpright").at(2).do("pads", "button-dpright").at(5)
               .do("pad-").at(20).do("pad=1").button("dpup").do("pad-").at(20).key("Escape").at(5).do("quit"))
    need(re.findall(r"pads: (\w+) (\w+)", text) == [("0000", "0100")], "apart: %s" % re.findall(r"pads: .*", text))
    need(text.count("menu: open") == 1 and "Player 1's controller is gone" in text, "the menu did not open when the pad went away:\n" + text[-600:])


def bindings():
    """a new key and a new button; the old owner loses it; the file has it"""
    folder = fresh("bindings")
    down = ["Down"] * 5
    s = Script(300).do("pad+").at(20).key("Escape", *down).key("Return").key(*["Down"] * 7).key("Return").at(5).do("shot=%s/binding.png" % SHOTS)
    s.key("Tab").at(5).do("shot=%s/binding_done.png" % SHOTS).key("Up", "Delete").key(*["Up"] * 5).key("Right").key(*["Down"] * 7).key("Return").button("rightshoulder")
    s.at(5).key("Return").key("Escape").at(5).key("Escape", "Escape").at(5).do("quit")
    text = run(folder, s)
    need(setting(folder, "key_b") == "Tab" and setting(folder, "key_fast") == "none", "key: b %s, fast %s" % (setting(folder, "key_b"), setting(folder, "key_fast")))
    need(setting(folder, "key_right") == "none", "Delete did not clear a key: " + setting(folder, "key_right"))
    changed = [n for n in ("up", "down", "left", "right", "b", "y") if setting(folder, "pad_" + n) == "rightshoulder"]
    need(changed and setting(folder, "pad_r") == "none", "button: %s, r %s\n%s" % (changed, setting(folder, "pad_r"), text[-800:]))


# ---- nothing of the player's is ever lost ----------------------------------------------------------------------------

FAULTS = r"""
/* Counts what a program does to files under FAULT_FOLDER, and at number FAULT_AT kills it (in the middle, if it is a write), or with
 * FAULT_FULL from there on nothing can be written any more: a full disk. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static FILE *ours[64];
static char names[64][300];
static int count;
static int point(const char *what, const char *name) {
    const char *at = getenv("FAULT_AT"), *log = getenv("FAULT_LOG");
    static FILE *(*open)(const char *, const char *);
    static int (*close)(FILE *);
    count++;
    if (!open) { *(void **)&open = dlsym(RTLD_NEXT, "fopen"); *(void **)&close = dlsym(RTLD_NEXT, "fclose"); }
    FILE *f = log ? open(log, "a") : NULL;
    if (f) { fprintf(f, "%s %s\n", what, name); close(f); }
    return at && (getenv("FAULT_FULL") ? count >= atoi(at) : count == atoi(at));
}
static void die(void) { kill(getpid(), SIGKILL); pause(); }
static int full(void) { return getenv("FAULT_FULL") != NULL; }
static int mine(const char *p) { const char *f = getenv("FAULT_FOLDER"); return f && !strncmp(p, f, strlen(f)) && !strchr(p, '~'); }
static int find(FILE *f) { for (int i = 0; i < 64; i++) if (f && ours[i] == f) return i; return -1; }
#define REAL(type, name, ...) static type (*real)(__VA_ARGS__); if (!real) *(void **)&real = dlsym(RTLD_NEXT, name)
FILE *fopen(const char *p, const char *mode) {
    REAL(FILE *, "fopen", const char *, const char *);
    int track = *mode != 'r' && mine(p);
    FILE *f = real(p, mode);
    if (track && f) {
        int i = 0;
        while (ours[i]) i++;
        ours[i] = f; snprintf(names[i], sizeof names[i], "%s", p);
        if (point("open", p) && !full()) die();
    }
    return f;
}
FILE *fopen64(const char *p, const char *mode) { return fopen(p, mode); }
size_t fwrite(const void *d, size_t size, size_t n, FILE *f) {
    REAL(size_t, "fwrite", const void *, size_t, size_t, FILE *);
    int i = find(f);
    if (i < 0 || !point("write", names[i])) return real(d, size, n, f);
    real(d, 1, size * n / 2, f);
    fflush(f);
    if (!full()) die();
    errno = ENOSPC;
    return 0;
}
int fsync(int fd) {
    REAL(int, "fsync", int);
    const char *name = "?";
    for (int i = 0; i < 64; i++) if (ours[i] && fileno(ours[i]) == fd) name = names[i];
    if (point("sync", name) && !full()) die();
    return real(fd);
}
int fclose(FILE *f) {
    REAL(int, "fclose", FILE *);
    int i = find(f);
    if (i >= 0) { ours[i] = NULL; if (point("close", names[i]) && !full()) die(); }
    return real(f);
}
int rename(const char *a, const char *b) {
    REAL(int, "rename", const char *, const char *);
    if (!mine(a)) return real(a, b);
    if (point("rename", a) && !full()) die();
    int r = real(a, b);
    if (point("renamed", b) && !full()) die();
    return r;
}
int remove(const char *p) {
    REAL(int, "remove", const char *);
    if (mine(p) && point("remove", p) && !full()) die();
    return real(p);
}
"""

def data(path): return open(path, "rb").read() if os.path.exists(path) else None

class Saving:
    """a player's folder, and something that writes one of its files"""
    def __init__(self, test, name, file, script, before=None):
        self.test, self.name, self.file, self.script = test, name, file, script
        self.start = fresh("%s_%s" % (test, name))
        if before: run(self.start, before)
        if name == "pak": open(self.start + "/umihara.pak", "wb").write(b"an older pak")
        self.old = data(os.path.join(self.start, file))
    def go(self, tag, **faults):
        folder = os.path.join(OUT, "players", "%s_%s_%s" % (self.test, self.name, tag))
        shutil.rmtree(folder, ignore_errors=True)
        shutil.copytree(self.start, folder)
        env = {"LD_PRELOAD": "%s/%s.so" % (OUT, self.test), "FAULT_FOLDER": folder, "FAULT_LOG": folder + ".log"}
        if os.path.exists(folder + ".log"): os.remove(folder + ".log")
        env.update({k: str(v) for k, v in faults.items()})
        if self.script: text = run(folder, self.script, env=env, code=None)
        else:
            text = call([PROGRAM, "--import", ROM, folder + "/umihara.pak"], 60, env=dict(os.environ, **env))[1]
        return folder, text, data(os.path.join(folder, self.file))

def savings(test):
    """what can be interrupted: each writes over an older file of the same name"""
    library = os.path.join(OUT, test)
    open(library + ".c", "w").write(FAULTS)
    subprocess.run(["gcc", "-shared", "-fPIC", "-O1", "-o", library + ".so", library + ".c", "-ldl"], check=True)
    battery = Script(100).do("battery=3").at(130)
    return [Saving(test, "state", "states/quick.state", Script(200).key("F5").at(5).do("quit"), Script(100).key("F5").do("quit")),
            Saving(test, "load", "states/before-load.state", Script(200).key("F7").at(5).do("quit"), Script(100).key("F5", "F7").do("quit")),
            Saving(test, "settings", "umihara.ini", Script(50).key("Escape", "Down", "Down", "Down", "Return").key("Down", "Down", "Right").key("Escape", "Escape").at(5).do("quit"), Script(50).do("quit")),
            Saving(test, "battery", "umihara.srm", Script(100).do("battery=99").at(130).do("quit"), battery.do("quit")),
            Saving(test, "pak", "umihara.pak", None)]

def killed():
    """killed at every single step of writing a state, the settings, the battery RAM, the pak: the old file or the new one is whole"""
    if PROGRAM.endswith(".exe"): return "skipped: needs LD_PRELOAD; see killed_any_time"
    told = []
    for s in savings("killed"):
        folder, text, new = s.go("whole")
        need(new and new != s.old, "%s: nothing new was written" % s.name)
        steps = open(folder + ".log").read().splitlines()
        synced = {l[5:] for l in steps if l.startswith("sync ")}
        for l in steps: need(not l.startswith("rename ") or l[7:] in synced, "%s: renamed before it was on the disk: %s" % (s.name, l))
        def one_kill(k):
            folder, text, now = s.go(str(k), FAULT_AT=k)
            left = "nothing" if now is None else "%d bytes" % len(now)
            same = now in (s.old, new)
            if not same and s.name in ("state", "load") and now: same = "Loaded" in run(folder, Script(60).key(*(["F7"] if s.name == "state" else ["Escape", "Down", "Down", "Return", "Left", "Return"])).at(5).do("quit"))
            need(same, "%s, killed at step %d of %d (%s): %s left, neither the old nor the new file" % (s.name, k, len(steps), steps[k - 1], left))
            if k % 3 == 0:                            # and what lies about does not trouble the next start
                after = run(folder, Script(60).key("F5").do("memory", "quit"), *([ROM] if s.name == "pak" else []))
                need("Saved" in after and memory(after), "%s, killed at step %d: the next start: %s" % (s.name, k, after[-500:]))
            shutil.rmtree(folder)
        with ThreadPoolExecutor(3) as pool: list(pool.map(one_kill, range(1, len(steps) + 1)))
        told.append("%s %d" % (s.name, len(steps)))
    return "steps: " + ", ".join(told)

def disk_full():
    """nothing can be written any more: the old files stay, the player is told, the game goes on; the battery RAM is written when there is room again"""
    if PROGRAM.endswith(".exe"): return "skipped: needs LD_PRELOAD"
    for s in savings("full"):
        folder, text, now = s.go("full", FAULT_AT=1, FAULT_FULL=1)
        need(now == s.old, "%s: the old file is gone" % s.name)
        word = {"state": "Not saved", "load": "Loaded", "settings": "cannot be saved", "battery": "cannot be saved", "pak": "full"}[s.name]
        need(word in text, "%s: the player is not told: %s" % (s.name, text[-500:]))

def older_recordings():
    """a state from the replay menu brings its own recordings: the present ones are kept in a file, a later copy never replaces an earlier one; rewinding takes none away"""
    folder = fresh("older")
    run(folder, Script(310).key("Return").at(700).key("Return").at(30).key("Backspace").at(150).key("F5").at(130).do("quit"))
    first, kept = data(folder + "/umihara.srm"), []
    need(first, "the replay menu did not prepare the battery memory")
    for n in (1, 2):
        now = bytearray(first)
        now[0x7F0] ^= n
        open(folder + "/umihara.srm", "wb").write(now)
        text = run(folder, Script(60).key("F7").at(130).do("quit"))
        need("Older recordings came back" in text, "not told: " + text[-500:])
        kept.append(bytes(now))
    need([data(folder + "/umihara.srm.before-load"), data(folder + "/umihara.srm.before-load-2")] == kept, "the recordings from before the load are gone")
    folder = fresh("older_rewind")                    # rewinding to before the recording, and closing the window in the middle of it
    run(folder, Script(300).play().at(200).do("battery=5").at(5).do("key+R", gap=0).at(90).do("quit"))
    need(data(folder + "/umihara.srm") == bytes((5 + i * 7) & 255 for i in range(0x800)), "closed while rewinding: the last recording is gone")


def stuck():
    """a hang in the game's logic: with a history it goes back a little, without one it starts over; either way it plays on and says so"""
    for rewind, words in (("on", "taken back"), ("off", "start over")):
        folder = fresh("stuck_" + rewind)
        open(folder + "/umihara.ini", "w").write("rewind = %s\n" % rewind)
        text = run(folder, Script(300).play().do("battery=5").at(130).do("memory", "stuck").at(5).do("memory").at(100).do("memory", "quit"))
        f = [b for _, b in memory(text)]
        need(words in text, "%s: %s" % (rewind, text[-500:]))
        need(f[1] < f[0] or rewind == "off", "it did not go back: %s" % f)
        need(f[2] >= f[1] + 90, "it does not go on: %s" % f)
        need(data(folder + "/umihara.srm") == bytes((5 + i * 7) & 255 for i in range(0x800)), "the recordings changed")


def killed_any_time():
    """killed at any moment while it saves again and again: what is there can be used"""
    folder = fresh("any_time")
    states, recordings = Script(60), Script(60)       # (not together: battery RAM changed from outside does not fit to the states)
    for i in range(400):
        states.key("F5", gap=3).key("F7", gap=3)
        recordings.do("battery=%d" % (i % 200)).at(120).key("Escape", "Down", "Down", "Down", "Return").key("Down", "Down", "Right").key("Escape", "Escape")
    good = 0
    for i in range(12):
        run(folder, recordings if i % 2 else states, kill_after=1.5 + i * 0.173 + (2 if PROGRAM.endswith(".exe") else 0))
        text = run(folder, Script(60).key("F7").at(5).do("memory", "quit"))
        need("Loaded" in text or not good and i < 4 and "nothing saved" in text, "round %d: the quick save does not load: %s" % (i, text[-600:]))
        need("damaged" not in text and "umihara.ini, line" not in text, "round %d: %s" % (i, text[-600:]))
        for name in ("umihara.srm", "umihara.srm.bak"): need(data(folder + "/" + name) is None or len(data(folder + "/" + name)) == 0x800, name + " is not whole")
        good += "Loaded" in text
    return "%d rounds" % good


# ---- playing ---------------------------------------------------------------------------------------------------------

def states():
    """quick save and slots bring memory back exactly, also after a restart; F7 by mistake can be undone; delete asks first"""
    folder = fresh("states")
    s = Script(300).key("Return").at(300).do("key+P", "key-P").at(5).key("F5").do("memory").key("P").do("key+Right").at(120).do("key-Right").key("P").at(5).do("memory")
    s.key("F7").do("memory").key("Escape", "Down", "Return").key("Right", "Return").key("Escape", "Escape").at(5).do("quit")
    text = run(folder, s)
    m = memory(text)
    need(m[0] == m[2] and m[1] != m[0], "quick load: %s" % m)
    need("Saved: Slot 1" in text and os.path.exists(folder + "/states/slot-1.state"), "slot 1 was not written")
    s = Script(300).key("P").at(5).key("Escape", "Down", "Down", "Return").key("Right", "Return").at(5).do("memory")
    s.key("Escape", "Down", "Down", "Return").do("shot=%s/slots.png" % SHOTS).key("Down", "Right", "Right", "Return").at(5).do("memory", "quit")
    text = run(folder, s)
    again = memory(text)
    need(again[0] == m[0], "slot 1 after a restart: %s, was %s" % (again[0], m[0]))
    need("Loaded: Before loading" in text and again[1] != again[0], "undoing a load")
    run(folder, Script(100).key("Escape", "Down", "Down", "Return").key("Right", "Delete", "Down", "Return").at(5).do("quit"))
    need(not os.path.exists(folder + "/states/slot-1.state"), "Delete did not remove slot 1")
    open(folder + "/states/quick.state", "wb").write(b"rubbish" * 100)
    text = run(folder, Script(200).key("P").at(5).do("memory").key("F7").do("memory", "quit"))
    need("Not loaded" in text and memory(text)[0] == memory(text)[1], "a damaged state")
    before = data(folder + "/states/before-load.state")
    run(folder, Script(200).key("F7").at(5).do("quit"))
    need(before and data(folder + "/states/before-load.state") == before, "a load that failed replaced the moment before the last good one")


def keeps_line():
    """hanging on the line: the menu, a rewind, a load and another window do not drop her; the button held all along just goes on"""
    folder = fresh("keeps_line")
    hang = lambda: Script(300).key("Return").at(695).do("key+X").at(60).do("line")
    lines = lambda text: re.findall(r"line: (\w+)", text)
    frames = lambda text: [b for _, b in memory(text)]
    text = run(folder, hang().key("Escape").at(20).do("memory").key("Escape").at(30).do("line", "memory", "quit"))
    need(lines(text) == ["hooked"] * 2 and frames(text)[1] > frames(text)[0] + 15, "the menu, button held: %s, %s" % (lines(text), frames(text)))
    text = run(folder, hang().key("Escape").at(20).do("key-X").at(5).do("memory").key("Escape").at(30).do("line", "memory", "shot=%s/keeps_line.png" % SHOTS)
               .do("key+X").at(30).do("line", "memory", "quit"))
    f = frames(text)
    need(lines(text) == ["hooked"] * 3 and f[1] <= f[0] + 1 and f[2] > f[1] + 15, "the menu, button let go: %s, %s" % (lines(text), f))
    text = run(folder, hang().key("Escape").at(20).do("key-X").key("Escape").at(10).key("Z").at(30).do("line", "memory", "quit"))
    need(lines(text) == ["hooked", "none"], "jump does not go on without the line: %s" % lines(text))


def keeps_line_2():
    """the same: another window, a loaded state, rewinding, a controller"""
    folder = fresh("keeps_line_2")
    hang = lambda: Script(300).key("Return").at(695).do("key+X").at(60).do("line")
    lines = lambda text: re.findall(r"line: (\w+)", text)
    text = run(folder, hang().do("focus-").at(20).do("focus+").at(20).do("line", "key+X").at(30).do("line", "memory", "quit"))
    need(lines(text) == ["hooked"] * 3, "another window: %s" % lines(text))
    text = run(folder, hang().key("F5").do("key-X").at(60).do("line").key("F7").at(30).do("line", "key+X").at(30).do("line", "quit"))
    need(lines(text) == ["hooked", "none", "hooked", "hooked"], "a loaded state: %s" % lines(text))
    text = run(folder, hang().do("key-X", "line", "key+R").at(25).do("key-R").at(30).do("line", "key+X").at(30).do("line", "quit"))
    need(lines(text)[2:] == ["hooked"] * 2, "rewinding: %s" % lines(text))
    s = Script(100).do("pad+").at(200).button("start").at(690).do("button+x").at(60).do("line")
    text = run(folder, s.do("pad-").at(20).key("Escape").at(20).do("line", "key+X").at(30).do("line", "quit"))
    need(lines(text) == ["hooked"] * 3, "a controller that goes away: %s" % lines(text))
    s = Script(100).do("pad+").at(200).button("start").at(690).do("button+x").at(60).do("line").key("Escape").at(20).button("b").at(30).do("line", "pads", "quit")
    text = run(folder, s)
    need(lines(text) == ["hooked"] * 2 and re.findall(r"pads: (\w+)", text) == ["4000"], "a controller: %s" % text[-500:])


def line_frames(text):
    return {int(n): (state, int(rest), int(x)) for state, rest, x, n in re.findall(r"line: (\w+), rest (\d+), girl (-?\d+), frame (\d+)", text)}


def reel_steers():
    """reeling while steering: only if it is on, not in the Original style; an attempt saved with it on or off plays the same with the other setting"""
    def play(name, on, style="enhanced"):
        folder = fresh(name)
        open(folder + "/umihara.ini", "w").write("reel_while_steering = %s\nplay_style = %s\n" % (on, style))
        s = Script(300).key("Return").at(695).do("key+X").at(60).do("line", "key+Down", "key+Right", gap=1)
        s.do(*["line"] * 30, gap=1).do("key-Down").do(*["line"] * 10, gap=1).do("key-Right", "key+Up", "key+Left", gap=1).do(*["line"] * 20, gap=1).do("key-Up", "key-Left", gap=1)
        s.do(*["line"] * 20, gap=1).do("key-X", "poke=25A:00", "poke=43C:3C").at(850)            # the last life
        for k in "Down Return - - Down Down X Down Down X Return - X - X -".split():                 # REPLAY, save, the attempt, its name, yes
            s.do(*(["key+" + k, "key-" + k] if k != "-" else [])).at(35 if k != "-" else 40)
        return folder, line_frames(run(folder, s.do("quit"), timeout=90))
    def watch(folder, on):
        path = folder + "/umihara.ini"
        text = open(path).read()
        need("reel_while_steering = " in text, "not in umihara.ini")
        open(path, "w").write(re.sub("reel_while_steering = .*", "reel_while_steering = " + on, text))
        s = Script(450)
        for k in "Down Return - - Down X Down Down X - X".split(): s.do(*(["key+" + k, "key-" + k] if k != "-" else [])).at(35 if k != "-" else 40)
        return line_frames(run(folder, s.do(*["line"] * 900, gap=1).do("quit"), timeout=90))
    jobs = ThreadPoolExecutor(3)
    (steering, on), (plain, off), (_, original) = [j.result() for j in [jobs.submit(play, *a) for a in (("reel_on", "on"), ("reel_off", "off"), ("reel_original", "on", "original"))]]
    rests = lambda played: [r for _, (_, r, _) in sorted(played.items())]
    need(all(state == "hooked" for state, _, _ in on.values()) and min(rests(on)) < rests(on)[0] - 30, "on, it does not reel: %s" % rests(on))
    need(rests(on)[-1] > min(rests(on)) + 10, "nor out: %s" % rests(on))
    need(len(set(rests(off))) == 1 and off == original, "off or in the Original style it reels: %s, %s" % (rests(off), rests(original)))
    compared = 0
    for (folder, played), other in ((steering, on), "off"), ((plain, off), "on"):
        seen = watch(folder, other)
        both = sorted(set(played) & set(seen))
        need(len(both) > 60, "the recording was not watched: %d frames" % len(both))
        wrong = [n for n in both if played[n] != seen[n]]
        need(not wrong, "watched with it %s: frame %d is %s, was %s" % (other, wrong[0] if wrong else 0, seen[wrong[0]] if wrong else "", played[wrong[0]] if wrong else ""))
        compared += len(both)
    return "%d frames as recorded" % compared


def reel_steers_editor():
    """a run kept in a stage's file, made with reeling while steering, is watched the same with it off"""
    folder = fresh("reel_editor")
    open(folder + "/umihara.ini", "w").write("reel_while_steering = on\n")
    s = Script(200).do("ed:open").at(10).do("ed:tap Play").at(150).do("key+X").at(60).do("line", "key+Down", "key+Right", gap=1).do(*["line"] * 40, gap=1)
    run(folder, s.do("key-Down", "key-Right", "key-X").at(20).key("Escape").at(10).do("ed:tap Save").at(10).do("quit"), timeout=90)
    need("run " in open(folder + "/mods/My stages/stages/00.tmj", encoding="utf-8").read(), "the run is not in the stage's file")
    played = line_frames(run(folder, Script(200).do("ed:open").at(10).do("ed:tap Watch").at(150).do(*["line"] * 130, gap=1).do("quit"), timeout=90))
    open(folder + "/umihara.ini", "w").write("reel_while_steering = off\n")
    seen = line_frames(run(folder, Script(200).do("ed:open").at(10).do("ed:tap Watch").at(150).do(*["line"] * 130, gap=1).do("quit"), timeout=90))
    hooked = [n for n in sorted(played) if played[n][0] == "hooked"]
    need(len(hooked) > 40 and played[hooked[-1]][1] < played[hooked[0]][1] - 30, "the run does not reel: %s" % [played[n] for n in hooked][::8])
    need(played == seen, "the run in the editor depends on the option")
    return "%d frames" % len(seen)


def quick_hands():
    """a button pressed and let go within one frame counts; a stick near an edge does not flicker; F9 asks; a demo does not shake the pad"""
    folder = fresh("quick_hands")
    pads = lambda text: re.findall(r"pads: (\w+)", text)
    text = run(folder, Script(300).do("pad+").at(10).do("tap=a", gap=1).do("pads", gap=1).do("pads", "quit"))
    need(pads(text) == ["8000", "0000"], "a short press: %s" % pads(text))
    s = Script(300).do("pad+").at(10).do("axis=lefty:100").at(2).do("pads")
    for x in (36, 44, 36, 47): s.do("axis=leftx:%d" % x, gap=2).do("pads", gap=1)      # the edge of the sector is at 41
    s.do("axis=leftx:70", gap=2).do("pads").do("axis=leftx:0", "axis=lefty:32", gap=2).do("pads").do("axis=lefty:25", gap=2).do("pads").do("axis=lefty:32", gap=2).do("pads", "quit")
    got = pads(run(folder, s))
    need(got == ["0400"] * 5 + ["0500", "0400", "0000", "0000"], "the stick: %s" % got)
    text = run(folder, Script(300).do("memory").key("F9").at(5).key("Return").at(20).do("memory").key("F9", "Down", "Return").at(5).do("quit"))
    need(memory(text)[1][1] > memory(text)[0][1] and text.count("say: Reset") == 1 and text.count("One moment") >= 2, "F9: " + text[-500:])
    text = run(folder, Script(300).key("F1", "F1").at(20).do("quit"))
    need("menu: Help" in text and "menu: closed" in text, "F1 does not close the help")


def where(text): return [dict(zip(("field", "frame", "lives", "clock", "state", "speed"), (int(m[0], 16), int(m[1]), int(m[2], 16), int(m[3]), m[4], int(m[5]))))
                         for m in re.findall(r"field: (\w+), frame (\d+), lives (\w+), clock (\d+), state (.+), speed (\d)", text)]


def retry():
    """a lost life takes its time, with its music; Retry goes back to the beginning of the attempt with its lives and clock, also from the menu, and rewinding undoes it"""
    folder = fresh("retry")
    s = Script(300).key("Return").at(700).do("field", "poke=43C:3C").at(30).do("field").at(60).do("field").at(500).do("field").at(700).do("field").key("F2").at(5).do("field")
    s.at(100).do("key+R").at(150).do("key-R").at(5).do("field").at(150).key("Escape").do("shot=%s/retry_row.png" % SHOTS).key("Down", "Down", "Down", "Return").at(5).do("field", "quit")
    text = run(folder, s)
    w = where(text)
    need(w[0]["lives"] == 0x10 and w[1]["speed"] == 0 and w[2]["speed"] == 0 and w[3]["lives"] == 9, "a lost life: %s" % w[:4])
    need(w[4]["frame"] > 300 and w[4]["clock"] < 1774, "the next attempt: %s" % w[4])
    need(w[5]["frame"] < 20 and w[5]["lives"] == 9 and w[5]["clock"] == 1774, "retry: %s" % w[5])
    need(w[6]["frame"] > 300, "rewinding over a retry: %s" % w[6])
    need(w[7]["frame"] < 20 and w[7]["clock"] == 1774, "retry from the menu: %s" % w[7])
    text = run(folder, Script(200).key("F2").do("quit"))
    need("Retry works in a field" in text, "retry on the title: " + text[-200:])


def comes_back():
    """closed in the middle of a game, the next start offers to go on there, once; each new field is saved, the last three are kept"""
    folder = fresh("comes_back")
    door = lambda s: s.do("poke=43B:0", "poke=43A:1", gap=1).at(1000)
    s = Script(300).key("Return").at(700)
    for _ in range(4): door(s).do("field")
    text = run(folder, s.do("memory", "quit"))
    w = where(text)
    need([x["field"] for x in w] == sorted({x["field"] for x in w}) and len(w) == 4, "doors: %s" % w)
    need(all(os.path.exists(folder + "/states/auto-%d.%s" % (n, e)) for n in (1, 2, 3) for e in ("state", "thumb")) and not os.path.exists(folder + "/states/auto-4.state"), "autosaves")
    need(setting(folder, "stopped") == "on" and len(open(folder + "/umihara.times").read().split("\n")) == 5, "the best times: " + repr(open(folder + "/umihara.times").read()))
    kept = data(folder + "/states/stopped.state")
    offer = {"UMI_NEW": ""}
    text = run(folder, Script(30).do("quit"), env=offer)
    need("Welcome back" in text and setting(folder, "stopped") == "on", "closed at the question, it should ask again")
    text2 = run(folder, Script(30).do("shot=%s/welcome.png" % SHOTS).key("Return", gap=0).at(2).do("memory", "field").at(60).do("field", "quit"), env=offer)
    need("Welcome back" in text2 and where(text2)[0]["field"] == w[-1]["field"] and (where(text2)[1]["frame"] - where(text2)[0]["frame"] & 0xFFFF) in range(40, 70), "it does not go on: " + text2[-600:])
    text = run(folder, Script(30).key("Down", "Return").at(300).do("memory", "quit"), env=offer)
    need("Welcome back" in text and "Loaded" not in text and setting(folder, "stopped") == "off", "starting from the title")
    need(os.path.exists(folder + "/states/stopped.state") and not os.path.exists(folder + "/states/before-load.state"), "the other game should still be there")
    text = run(folder, Script(60).do("memory", "quit"), env=offer)
    need("Welcome" not in text, "it offers the same game twice")
    s = Script(200).key("Escape", "Down", "Down", "Return").key("Down", "Down", "Right").do("shot=%s/autosaves.png" % SHOTS).key("Return").at(5).do("field", "quit")
    got = where(run(folder, s))
    need(got and got[0]["field"] == w[-1]["field"] and got[0]["frame"] < 20, "loading the latest autosave: %s" % got)
    open(folder + "/umihara.ini", "a").close()
    text = ini(folder).replace("autosave = on", "autosave = off")
    open(folder + "/umihara.ini", "w").write(text)
    run(folder, Script(300).key("Return").at(700).do("quit"))
    need(setting(folder, "stopped") == "off", "switched off, it saves all the same")


def styles():
    """Original locks what it should and nothing else, the player's values come back; the game's memory is the same in both"""
    folder = fresh("styles")
    play = Script(300).key("Return").at(700).do("key+Right").at(60).do("key-Right", "key+X").at(40).do("key-X").at(60).do("memory")
    enhanced = run(folder, play.do("shot=%s/style_enhanced.png" % SHOTS).do("quit"))
    path = folder + "/umihara.ini"
    text = open(path).read().replace("play_style = enhanced", "play_style = original").replace("interpolation = original", "interpolation = cubic")
    open(path, "w").write(text)
    play = Script(300).key("Return").at(700).do("key+Right").at(60).do("key-Right", "key+X").at(40).do("key-X").at(60).do("memory")
    s = play.do("shot=%s/style_original.png" % SHOTS).key("F2").do("key+R").at(20).do("key-R").do("memory", "key+Tab").at(5).do("field", "key-Tab").do("poke=43C:3C").at(70).do("field")
    s.key("Escape").key(*["Down"] * 3).key("Return").do("shot=%s/original_video.png" % SHOTS).key("Down", "Down", "Down", "Down", "Right", "Escape").key("Down", "Down", "Down", "Return").do("shot=%s/original_game.png" % SHOTS)
    original = run(folder, s.key("Right").key("Escape", "Escape").at(5).do("memory", "quit"))
    m, n = memory(enhanced), memory(original)
    need(m[0] == n[0], "the two styles do not play the same: %s, %s" % (m[0], n[0]))
    need("Retry belongs" in original and n[1][1] > n[0][1] + 15, "retry or rewind works in the Original style")
    need(all(x["speed"] == 0 for x in where(original)), "it goes fast in the Original style")
    views = re.findall(r"view (\d+)", original)
    need(views == ["256", "256", "342"], "view widths: %s" % views)
    need([setting(folder, k) for k in ("play_style", "view", "sprite_limit", "interpolation")] == ["enhanced", "16:9", "off", "cubic"], "the player's own settings are lost: " + ini(folder)[:900])


def rewind_and_speed():
    """rewinding goes back frame by frame, freezing stands still, N is one frame, fast forward is quicker"""
    folder = fresh("rewind")
    s = Script(300).key("Return").at(250).do("memory", "key+R", gap=0).at(101).do("memory", "key-R", gap=0).at(20).key("P").do("memory").at(50).do("memory")
    s.key("N").do("memory").key("P").at(5)
    f = [b for _, b in memory(run(folder, s.do("quit")))]
    need(95 <= f[0] - f[1] <= 102, "100 pictures of rewinding went back %d frames" % (f[0] - f[1]))
    need(f[2] == f[3], "frozen, but it moved from %d to %d" % (f[2], f[3]))
    need(f[4] == f[3] + 1, "next frame went from %d to %d" % (f[3], f[4]))
    text = run(folder, Script(120).do("memory", "key+Tab", gap=0).at(400).do("key-Tab", "memory", "quit"), real_time=True)
    t = [float(x) for x in re.findall(r"clock ([\d.]+)", text)]
    f = [b for _, b in memory(text)]
    rate = (f[1] - f[0]) / (t[1] - t[0])
    need(200 < rate < 260, "fast forward runs at %.0f frames a second instead of 240" % rate)


def stick():
    """the stick pushed right, and a little unsteadily up, is the same to the game as the direction pad; below the dead zone it is nothing"""
    folder = fresh("stick")
    def walk(press, release):
        s = Script(100).do("pad+").at(200).button("start").at(700).do(*press, gap=0).at(60).do(*release, gap=0).at(30).do("memory", "quit")
        return memory(run(folder, s))[0]
    pad, still = walk(["button+dpright"], ["button-dpright"]), walk([], [])
    need(pad != still, "the direction pad does nothing")
    need(walk(["axis=leftx:90", "axis=lefty:-25"], ["axis=leftx:0", "axis=lefty:0"]) == pad, "the stick is not the direction pad")
    need(walk(["axis=leftx:30"], ["axis=leftx:0"]) == still, "the dead zone does not work")


def files():
    """the old pak becomes ordinary files; an edited one counts at the next start; a mod is laid over them, one with a mistake is switched off, and the menu
    turns them; --build makes a pak of the folder that starts"""
    folder = fresh("files")
    env = {"UMI_PAK": ""}
    start = lambda: run(folder, Script(400).do("memory", "quit"), env=env)
    text = start()
    need("ordinary files now" in text and unpacked(folder), "the pak is not unpacked: " + text)
    os.remove(folder + "/umihara.pak")
    count = sum(len(fs) for _, _, fs in os.walk(folder + "/assets"))
    plain = memory(start())[0][0]
    need(count > 350 and plain == memory(text)[0][0], "from the files it plays differently")
    texts = folder + "/assets/stages/00.tmj"
    def stage(path, water):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        whole = open(texts, encoding="utf-8").read()
        changed = re.sub(r'("name":"water_level"[^}]*"value":)\d+', r"\g<1>%d" % water, whole)
        need(changed != whole, "water_level is not where it was")
        open(path, "w", encoding="utf-8").write(changed)
    play = lambda: re.findall(r"water: (\d+)", run(folder, Script(300).key("Return").at(700).do("water", "quit"), env=env))
    before = play()
    stage(folder + "/mods/High tide/stages/00.tmj", 300)
    high = play()
    need(before != high, "the mod changes nothing: %s %s" % (before, high))
    stage(folder + "/mods/Zero tide/stages/00.tmj", 200)
    need(play() not in (before, high), "the later mod should win")
    open(folder + "/mods/Zero tide/stages/00.tmj", "w").write("{ nonsense")
    text = run(folder, Script(60).do("shot=%s/bad_mod.png" % SHOTS, "quit"), env=env)
    need("Zero tide" in text and "switched off" in text and open(folder + "/umihara.mods").read() == "+ High tide\n- Zero tide\n", "a mod with a mistake: " + text[-600:])
    need(play() == high, "the good mod should stay")
    s = Script(300).key("Escape", *["Down"] * 7).key("Return", "Down", "Down", "Return").at(5).do("shot=%s/mods.png" % SHOTS).key("Return", "Escape", "Escape", "Escape")
    text = run(folder, s.at(400).key("Return").at(700).do("water", "quit"), env=env)
    need(re.findall(r"water: (\d+)", text) == before and open(folder + "/umihara.mods").read().startswith("- High tide"), "switched off in the menu: " + text[-900:])
    os.remove(folder + "/assets/graphics/font.png")
    text = run(folder, Script(60).do("shot=%s/files_missing.png" % SHOTS, "quit"), env=env)
    need("font.png" in text, "a missing file is not named: " + text)
    whole = fresh("files_whole")
    start_whole = run(whole, Script(400).do("memory", "quit"), env=env)
    other = fresh("files_built", pak=False)
    status, said = call((["wine"] if PROGRAM.endswith(".exe") else []) + [PROGRAM, "--build", whole + "/assets", other + "/umihara.pak"], 60)
    need(status == 0 and memory(run(other, Script(100).do("memory", "quit"))), "--build: " + said)
    return "%d files" % count


def editor_log(text): return [dict(re.findall(r"(\w+) (\S+)", l.split(' problem "')[0])) for l in text.splitlines() if l.startswith("editor: stage")]


def editor(folder, script, **more):
    text = run(folder, script, env={"UMI_PAK": ""}, **more)
    need("cannot do" not in text and "DIFFERENT" not in text, text[-900:])
    return text, editor_log(text)


def drag(s, a, b, name="press"):
    return s.do("ed:%s %s" % (name, a), "ed:move " + b, "ed:%s %s" % (name.replace("press", "release"), b), gap=3)


def editor_builds():
    """from the menu; blocks, undo, redo, a creature moved and removed, erasing, marking and pasting; saved, it is in the game, now and at the next start"""
    folder = fresh("editor_builds")
    s = Script(400).key("Escape", *["Down"] * 7).key("Return", "Down", "Return").at(10).do("ed:print", "ed:tap block 1")
    drag(s, "30x46", "33x50").do("ed:print", "ed:tap Undo", "ed:print", "ed:tap Redo", "ed:print")                    # 1-3
    s.do("ed:tap Things", "ed:tap Red butterfly", "ed:move 3x20", "ed:release 3x20", "ed:print")                        # 4
    drag(s, "3x20", "5x25").do("ed:print").key("Delete").do("ed:print")                                             # 5, 6
    drag(s, "30x46", "33x50", "rpress").do("ed:print", "ed:tap Select")                                               # 7
    drag(s, "50x37", "54x43").do("key+Left Ctrl", "key=C", "key=V", "key-Left Ctrl", "ed:move 25x30", "ed:press 25x30", "ed:release 25x30", "ed:print")   # 8
    s.do("shot=%s/editor_builds.png" % SHOTS, "ed:tap Save", "ed:print", "ed:tap Close").at(30).do("memory", "quit")  # 9
    text, e = editor(folder, s)
    solid, things, steps = [int(x["solid"]) for x in e], [int(x["creatures"]) for x in e], [int(x["steps"]) for x in e]
    need(len(e) == 10 and "the game is back, the same" in text, text[-900:])
    need(solid[1] == solid[0] + 20 and solid[2] == solid[0] and solid[3] == solid[1] and steps[1:4] == [1, 0, 1], "blocks: %s %s" % (solid, steps))
    need(things[4] == things[5] == things[0] + 1 and things[6] == things[0] and solid[7] == solid[0], "things: %s %s" % (things, solid))
    need(solid[8] > solid[0] and e[8]["changed"] == "1" and e[9]["changed"] == "0", "pasting, saving: %s" % solid)
    need(os.path.exists(folder + "/mods/My stages/stages/00.tmj") and "Your stages are in the game now" in text, "not saved")
    _, again = editor(folder, Script(60).do("ed:open").at(10).do("ed:print", "quit"))
    need(again[0]["solid"] == e[9]["solid"] and again[0]["changed"] == "0", "not the same after the next start: %s" % again)
    return "%s cells" % e[9]["solid"]


def editor_plays():
    """a new stage is played from its start to the door, saved, and the run watched; she is dropped elsewhere; the player's game waits meanwhile"""
    folder = fresh("editor_plays")
    battery = lambda: open(folder + "/umihara.srm", "rb").read()
    text = run(folder, Script(200).do("battery=9").at(130).do("quit"), env={"UMI_PAK": ""})
    before = battery()
    s = Script(200).play().do("ed:open").at(10).do("ed:tap Stages", "ed:tap + Garden").at(10).do("ed:print", "ed:tap Play").at(60)
    s.do("shot=%s/editor_play.png" % SHOTS, "key+Right").at(270).do("key-Right").do("key+Up").at(60).do("key-Up").at(300).do("ed:print")
    s.do("shot=%s/editor_run.png" % SHOTS, "ed:tap Save", "ed:tap Watch").at(700).do("ed:print")
    s.do("ed:tap Umihara", "ed:move 30x20", "ed:release 30x20").at(60).key("Escape").at(10).do("ed:print", "ed:tap Close").at(60).do("field", "quit")
    text, e = editor(folder, s, timeout=90)
    need(e[1]["open"] == "1" and e[1]["cleared"] == "1" and int(e[1]["run"]) > 200, "she did not get to the door: %s" % e[1:])
    need(e[2]["open"] == "1" and e[2]["cleared"] == "1" and e[2]["run"] == e[1]["run"], "watching: %s" % e[2:])
    need(int(e[3]["run"]) < 100 and e[3]["trying"] == "0", "dropped: %s" % e[3:])
    need("the game is back, the same" in text and "field: 00" in text, text[-600:])
    need(battery() == before, "the recordings have changed")
    new = os.listdir(folder + "/mods/My stages/stages")
    need(len(new) == 1 and "run " in open(folder + "/mods/My stages/stages/" + new[0], encoding="utf-8").read(), "the run is not in the file")
    return "%s frames" % e[1]["run"]


def editor_keeps():
    """closed with unsaved work: offered again; not saved: gone; an original stage changed and brought back; closed while a stage is played"""
    folder = fresh("editor_keeps")
    s = Script(60).do("ed:open").at(10).do("ed:tap block 0")
    drag(s, "30x46", "33x50").do("ed:print", "quit")
    _, a = editor(folder, s)
    need(os.path.exists(folder + "/unsaved stage.tmj"), "unsaved work is lost")
    s = Script(60).do("ed:open").at(10).do("ed:print", "ed:tap Close", "ed:tap Do not save").at(30).do("ed:open").at(10).do("ed:print", "ed:tap Play").at(100).do("quit")
    text, b = editor(folder, s)
    need(b[0]["solid"] == a[0]["solid"] and b[0]["changed"] == "1" and b[0]["stage"] == a[0]["stage"], "not brought back: %s" % b)
    need(int(b[1]["solid"]) == int(a[0]["solid"]) - 20 and b[1]["changed"] == "0" and not os.path.exists(folder + "/unsaved stage.tmj"), "should be forgotten: %s" % b)
    s = Script(60).do("ed:open").at(10).do("ed:tap block 0")
    drag(s, "30x46", "33x50").do("ed:tap Save", "ed:tap Stage", "ed:tap Back to the original", "ed:tap Delete it", "ed:print", "ed:tap Close").at(30).do("quit")
    _, c = editor(folder, s)
    need(c[0]["solid"] == b[1]["solid"] and not os.path.exists(folder + "/mods/My stages/stages/00.tmj"), "not the original: %s" % c)


def editor_sizes():
    """every page of it in small, wide and large windows, with real clicks of the mouse"""
    folder = fresh("editor_sizes")
    for w, h in (640, 480), (1920, 800), (2560, 1440):
        s = Script(60).do("size=%dx%d" % (w, h)).at(5).do("ed:open").at(10)
        for tab in "Blocks", "Scenery", "Things", "Moving", "Stage": s.do("ed:tap " + tab).at(5).do("shot=%s/editor_%d_%s.png" % (SHOTS, w, tab)).at(3)
        s.do("ed:tap Stages").at(60).do("shot=%s/editor_%d_stages.png" % (SHOTS, w)).at(3).key("Escape").do("click=%dx%d" % (w // 2, h // 2), "wheel=5").at(5).do("shot=%s/editor_%d_zoom.png" % (SHOTS, w)).at(3)
        text, _ = editor(folder, s.do("ed:print", "ed:tap Close").at(20).do("quit"), timeout=90)
        need(text.count(" ok") >= 7 and "the same" in text, text[-600:])


def rumble():
    """switched on, the pad shakes when the girl is lost; switched off, never"""
    for on in ("on", "off"):
        folder = fresh("rumble_" + on)
        open(folder + "/umihara.ini", "w").write("rumble = %s\nfast_speed = 10\n" % on)
        s = Script(100).do("pad+").at(200).button("start").at(700).do("key+Tab").at(18600).do("key-Tab").at(5).do("shot=%s/rumble.png" % SHOTS, "quit")      # until the clock has run out
        text = run(folder, s)
        need(bool(re.search(r"rumble: [1-9]", text)) == (on == "on"), "rumble %s: %s" % (on, re.findall(r"rumble: .*", text)))


def fullscreen():
    """F11, Alt+Enter and the menu; the next start remembers it"""
    folder = fresh("fullscreen")
    run(folder, Script(60).key("F11").at(10).do("shot=%s/f11.png" % SHOTS).do("quit"))
    need(setting(folder, "fullscreen") == "on", "F11 was not remembered")
    text = run(folder, Script(60).key("Escape", "Down", "Down", "Down", "Return", "Right").at(5).do("shot=%s/f11_off.png" % SHOTS).key("Escape", "Escape").at(5).do("quit"))
    need(setting(folder, "fullscreen") == "off" and "closed" in text, "the menu did not switch it off")


def rate_of(text):
    """pictures a second between two "memory" lines, without the time the program gave up because the machine had none for it; and that time"""
    t = [float(x) for x in re.findall(r"clock ([\d.]+)", text)]
    ticks = [int(x) for x in re.findall(r"^(\d+) memory", text, re.M)]
    lost = sum(float(ms) for at, ms in re.findall(r"^(\d+) late: ([\d.]+) ms", text, re.M) if ticks[0] < int(at) <= ticks[1]) / 1000
    return (ticks[1] - ticks[0]) / (t[1] - t[0] - lost), ", %.2f s lost to other programs" % lost if lost else ""


def displays():
    """displays of 60 and 59.94 Hz set the pace, slower and faster ones do not; the sound stays whole"""
    def measure(hz):
        text = run(fresh("display%d" % (hz * 100)), Script(120).do("memory").at(900).do("memory", "quit"), real_time=True, env={"UMI_DISPLAY": str(hz), "UMI_SOUND_CLOCK": "0"})
        follows = 59 < hz < 61
        (rate, lost), want = rate_of(text), hz if follows else 60.0988
        need(("follow %d" % follows) in text, "%s Hz: %s" % (hz, re.findall("display: .*", text)))
        need(abs(rate - want) < 0.3, "%.3f pictures a second on a display of %s Hz" % (rate, hz))
        return "%s Hz: %.2f/s%s" % (hz, rate, lost)
    with ThreadPoolExecutor(3) as pool: return "; ".join(pool.map(measure, (50, 59.94, 60, 75, 120, 144, 239, 240)))


def pauses():
    """focus lost: the game waits (if set), minimised: no drawing; both come back"""
    folder = fresh("pauses")
    def script(name): return Script(200).do("focus-").at(5).do("memory").at(40).do("shot=%s/%s.png" % (SHOTS, name), "memory", "focus+").at(40).do("memory", "minimise").at(60).do("memory", "restore").at(20).do("memory", "quit")
    f = [b for _, b in memory(run(folder, script("background")))]
    need(f[0] == f[1] and f[2] > f[1] + 20, "focus: %s" % f)
    need(f[3] > f[2] + 40 and f[4] > f[3], "minimised: %s" % f)
    run(folder, Script(60).do("size=640x480").at(5).do("quit"))
    path = folder + "/umihara.ini"
    text = open(path).read().replace("pause_unfocused = on", "pause_unfocused = off")
    open(path, "w").write(text)
    f = [b for _, b in memory(run(folder, script("background_runs")))]
    need(f[1] > f[0] + 30, "it waits although it should not: %s" % f)


def pictures():
    """all ways of scaling, both pixel shapes, all view widths; F12 is a PNG of the console's pixels"""
    folder = fresh("pictures")
    s = Script(300).play().key("F12").do("size=1000x700").key("Escape").key(*["Down"] * 4, "Return").key("Down", "Down")
    for n in ("integer", "smooth", "scanlines", "crt", "sharp"): s.key("Right").key("Escape", "Escape").at(3).do("shot=%s/scale_%s.png" % (SHOTS, n)).key("Escape", *["Down"] * 4, "Return")
    s.key("Down").key("Right").key("Escape", "Escape").at(3).do("shot=%s/square.png" % SHOTS).key("Escape", *["Down"] * 4, "Return").key("Right", "Down")
    for n in ("fit", "original", "16_10", "16_9"): s.key("Right").key("Escape", "Escape").at(6).do("shot=%s/view_%s.png" % (SHOTS, n), "memory").key("Escape", *["Down"] * 4, "Return")
    text = run(folder, s.key("Escape", "Escape").at(5).do("quit"))
    w, h, rows = png(folder + "/screenshots/umihara-0001.png")
    need((w, h) == (342, 224) and colours((w, h, rows)) > 8, "screenshot %dx%d" % (w, h))
    different = {zlib.crc32(b"".join(png("%s/scale_%s.png" % (SHOTS, n))[2])) for n in ("integer", "smooth", "scanlines", "crt", "sharp")}
    need(len(different) == 5, "some ways of scaling look the same")
    views = [int(v) for v in re.findall(r"view (\d+)", text)]
    need(views[0] >= 256 and views[1:] == [256, 308, 342], "view widths %s" % views)


def battery():
    """umihara.srm: loaded, copied to .bak, a damaged one is replaced by the copy"""
    folder = fresh("battery")
    data = bytes((i * 7) & 255 for i in range(0x800))
    open(folder + "/umihara.srm", "wb").write(data)
    run(folder, Script(100).do("quit"))
    kept = open(folder + "/umihara.srm.bak", "rb").read()
    need(kept == data, "no copy of the battery memory")
    open(folder + "/umihara.srm", "wb").write(b"short")
    text = run(folder, Script(100).do("quit"))
    need("damaged" in text and open(folder + "/umihara.srm.bak", "rb").read() == data, "a short file")
    folder = fresh("battery_new")                     # the game's own replay menu prepares the memory: it must reach the disk by itself
    s = Script(310).key("Return").at(700).key("Return").at(30).key("Backspace").at(150).do("focus-").at(10)
    run(folder, s.key("F9", "Down", "Return"), kill_after=15)
    need(os.path.getsize(folder + "/umihara.srm") == 0x800, "the battery memory was not written while playing")


def sound_lost():
    """the sound device disappears and comes back; Safe and Low open too"""
    folder = fresh("sound_lost")
    s = Script(200).do("memory", "noaudio").at(150).do("memory", "quit")
    text = run(folder, s, real_time=True)
    need(re.findall(r"sound (\w+)", text)[:2] == ["on", "on"], "sound: " + text[-600:])
    text = run(folder, s, env={"SDL_AUDIODRIVER": "nonsense"})
    need(memory(text) and "sound off" in text, "without any sound device the game must run")


def sound_written():
    """what goes to the device: music in the game, silence in the menu, the sound test plays, no steps between blocks"""
    folder = fresh("sound_written")
    raw = folder + "/out.raw"
    s = Script(600).key("Escape").at(120).key(*["Down"] * 7).key("Return", "Return").key("Return").at(150).key("Escape", "Escape", "Escape").at(200).do("quit")
    run(folder, s, env={"SDL_AUDIODRIVER": "disk", "SDL_DISKAUDIOFILE": raw}, real_time=True)
    data = memoryview(open(raw, "rb").read()).cast("h")
    loud = [max(map(abs, data[i:i + 4096])) for i in range(0, len(data) - 4096, 4096)]      # 43 ms each
    quiet = [i for i, v in enumerate(loud) if v < 4]
    runs, begin = [], None
    for i, v in enumerate(loud + [9999]):
        if v < 4 and begin is None: begin = i
        if v >= 4 and begin is not None: runs.append((begin, i - begin)); begin = None
    need(max(loud) > 1000, "nothing to hear")
    need(any(n > 20 and b > 20 for b, n in runs), "the menu is not silent: %s" % runs)
    last = max(b + n for b, n in runs if n > 20)
    need(sum(v > 200 for v in loud[last:]) > 40, "neither sound test nor music after the menu")


def timing():
    """60.0988 pictures a second for half a minute; with sound clocks 0.3 % slow and fast the sound neither runs dry nor piles up"""
    def measure(clock):
        text = run(fresh("timing%+d" % clock), Script(120).do("memory").at(1800).do("memory", "quit"), real_time=True, env={"UMI_SOUND_CLOCK": str(clock)})
        rate, lost = rate_of(text)
        gaps, level, target, most = map(int, re.search(r"gaps (\d+), waiting (\d+) of (\d+), at most (\d+)", text).groups())
        need(abs(rate - 60.0988) < 0.05, "%.3f pictures a second" % rate)
        late = [float(x) for x in re.findall(r"gap in the sound, .* lately up to ([\d.]+)", text)]
        need(len(late) == gaps and all(x > 10 for x in late), "gaps in the sound although the pictures were in time: %s, clock %+d" % (late, clock))
        need(most < 4 * target, "up to %d frames of sound waiting, clock %+d" % (most, clock))
        return "%.3f/s, sound %+.1f %%: %d waiting, at most %d%s%s" % (rate, clock / 1e4, level, most, lost, ", %d gaps when this busy machine was late" % gaps if gaps else "")
    with ThreadPoolExecutor(3) as pool: return "; ".join(pool.map(measure, (-3000, 0, 3000)))


def groups():
    return {"start": [first_start, first_start_quit, rom_beside_program, not_writable, ini_by_hand, ini_older, ini_damaged, menu_mouse, menu_pad, two_pads, bindings, fullscreen],
            "pages": [pages_small, pages_normal, pages_wide, pages_large, pages_fullscreen, pictures],
            "play": [states, keeps_line, keeps_line_2, retry, comes_back, styles, quick_hands, reel_steers, reel_steers_editor, rewind_and_speed, stick, pauses, battery, sound_lost, files],
            "editor": [editor_builds, editor_plays, editor_keeps, editor_sizes],
            "safety": [killed, disk_full, older_recordings, stuck],
            "any_time": [killed_any_time],
            "rumble": [rumble],
            "time": [sound_written, timing],
            "displays": [displays]}
TESTS = [t for g in groups().values() for t in g]


def one(test):
    begin = time.time()
    try: note, ok = test() or "", True
    except (Failed, subprocess.TimeoutExpired, OSError, IndexError, TypeError, KeyError) as e: note, ok = "%s: %s" % (type(e).__name__, e), False
    print("%-6s %-20s %5.1f s  %s" % ("ok" if ok else "FAILED", test.__name__, time.time() - begin, note), flush=True)
    return ok


def main():
    if args.groups: print("\n".join(groups())); return
    if args.group and args.group not in groups(): sys.exit("no such group; there are: " + " ".join(groups()))
    chosen = [t for t in (groups()[args.group] if args.group else TESTS) if not args.names or t.__name__ in args.names]
    if not chosen: sys.exit("no such test; there are: " + " ".join(t.__name__ for t in TESTS))
    os.makedirs(SHOTS, exist_ok=True); os.makedirs(os.path.join(OUT, "logs"), exist_ok=True)
    for f in os.listdir(OUT + "/logs"): os.remove(OUT + "/logs/" + f)
    status, text = call((["wine"] if PROGRAM.endswith(".exe") else []) + [PROGRAM, "--import", ROM, OUT + "/umihara.pak"], 60)
    if status != 0: sys.exit("--import failed: " + text)
    last = [t for t in chosen if t in (timing, sound_written, displays)]        # these want the machine to themselves
    with ThreadPoolExecutor(args.jobs) as pool: results = list(pool.map(one, [t for t in chosen if t not in last]))
    results += [one(t) for t in last]
    print("%d of %d passed; pictures in %s" % (sum(results), len(results), SHOTS))
    sys.exit(not all(results))


if __name__ == "__main__": main()
