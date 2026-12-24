#!/usr/bin/env python3
"""Makes build/dist/umihara-windows.zip and umihara-linux.tar.gz.   packaging/make_packages.py [--rom FILE] [--no-build]

Both hold the program, a README for players and the licences of the code that is not ours, and nothing else. Before writing
"ok" this checks: only files of the list below; nothing of the ROM (rom_check.py: therefore a ROM is needed to make
packages); no path of this computer; the exe imports only DLLs of Windows, the Linux program only glibc 2.34 or older; both
programs, unpacked into a folder with a space and an accent, import the ROM and then play from the folder "assets" alone, with the
same result (the exe under Wine, if there is one).

The Linux program is built by CMakeLists.txt with a static SDL2, whose source CMake downloads the first time; the exe by
`make windows` (toolchain and SDL2 as described in the Makefile)."""
import argparse, hashlib, glob, gzip, io, os, re, shutil, subprocess, sys, tarfile, tempfile, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import rom_check

os.environ["TMPDIR"] = tempfile.tempdir = os.path.join(TOP, "build/scratch/release/tmp")     # /tmp can be memory, and small
os.makedirs(tempfile.tempdir, exist_ok=True)
DIST = os.path.join(TOP, "build/dist")
LINUX, WINDOWS = os.path.join(TOP, "build/package-linux"), os.path.join(TOP, "build/package-windows")
WINDOWS_DLLS = set("""advapi32 comdlg32 comctl32 gdi32 imm32 kernel32 msvcrt ole32 oleaut32 opengl32 setupapi shell32 user32
                      version winmm ws2_32 dbghelp""".split())
GLIBC = (2, 34)
WHEN = (2026, 1, 1, 0, 0, 0)                          # the same input gives the same package


def fail(text):
    sys.exit("NOT PACKAGED: " + text)


def run(*command, **more):
    p = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", cwd=TOP, **more)
    if p.returncode:
        fail("%s\n%s" % (" ".join(command), p.stdout[-3000:]))
    return p.stdout


def make_value(name):
    return run("make", "-s", "print-" + name).strip()


def build(jobs):
    strip_paths = "-ffile-prefix-map=%s=." % TOP
    run("cmake", "-S", ".", "-B", LINUX, "-DCMAKE_BUILD_TYPE=Release", "-DUMIHARA_FETCH_SDL2=ON", "-DUMIHARA_OLD_GLIBC=ON",
        "-DUMIHARA_HEADLESS=OFF", "-DCMAKE_EXE_LINKER_FLAGS=-s", "-DCMAKE_C_FLAGS=" + strip_paths)
    run("cmake", "--build", LINUX, "-j", jobs)
    run("make", "-j" + jobs, "windows", "PCW=build/package-windows", "WIN_CFLAGS=-std=gnu11 -O2 -w -fno-strict-aliasing -fwrapv " + strip_paths)


def licences():
    """name in the package -> file, for everything that is linked in and not ours"""
    out = {"LakeSnes.txt": "pc/lakesnes/LICENSE.txt"}
    for folder in sorted(glob.glob(os.path.join(TOP, "pc/3rd/*/"))):
        name, texts = os.path.basename(folder[:-1]), [f for f in os.listdir(folder) if re.match(r"(?i)(licen[cs]e|copying|ofl)", f)]
        if not texts:
            fail("pc/3rd/%s has no licence file" % name)
        for t in texts:
            out[name + ("" if len(texts) == 1 else "-" + os.path.splitext(t)[0]) + ".txt"] = os.path.join(folder, t)
    for t in glob.glob(os.path.join(TOP, "pc/font/*OFL*")) + glob.glob(os.path.join(TOP, "pc/font/LICEN*")):
        out["font-" + os.path.splitext(os.path.basename(t))[0] + ".txt"] = t
    if glob.glob(os.path.join(TOP, "pc/font/*")) and not any(n.startswith("font-") for n in out):
        fail("pc/font has no licence file")
    return {n: open(os.path.join(TOP, f), "rb").read() for n, f in out.items()}


def readme():
    return open(os.path.join(HERE, "README-players.txt"), encoding="utf-8").read()


def collect():
    linux = {"umihara": open(os.path.join(LINUX, "umihara"), "rb").read()}
    windows = {"umihara.exe": open(os.path.join(WINDOWS, "umihara.exe"), "rb").read()}
    for files, sdl in (linux, glob.glob(LINUX + "/_deps/sdl2-src/LICENSE.txt")), (windows, glob.glob(make_value("SDL2_WIN") + "/../LICENSE.txt")):
        if not sdl:
            fail("SDL2's LICENSE.txt was not found")
        for name, text in licences().items():
            files["licences/" + name] = text
        files["licences/SDL2.txt"] = open(sdl[0], "rb").read()
    windows["licences/MinGW-w64.txt"] = open(os.path.join(make_value("MINGW_ROOT"), "share/doc/mingw-w64-common/copyright"), "rb").read()
    linux["README.txt"] = readme().encode()
    windows["README.txt"] = readme().replace("\n", "\r\n").encode("utf-8-sig")       # Notepad of older Windows
    for f in windows:
        if f.startswith("licences/"):
            windows[f] = windows[f].replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
    return linux, windows


def check_list(files, program):
    for name in files:
        if name not in (program, "README.txt") and not re.fullmatch(r"licences/[\w.-]+\.txt", name):
            fail("%s does not belong into a package" % name)
    for name, data in files.items():
        for word in {os.path.expanduser("~"), TOP, "/home/", "C:\\Users\\"}:
            if word.encode() in data:
                fail("%s mentions %s" % (name, word))


def check_programs(linux, windows):
    with tempfile.TemporaryDirectory() as d:
        a, b = os.path.join(d, "umihara"), os.path.join(d, "umihara.exe")
        open(a, "wb").write(linux["umihara"]); open(b, "wb").write(windows["umihara.exe"])
        dynamic = run("objdump", "-p", "-T", a)
        needed = re.findall(r"NEEDED\s+(\S+)", dynamic)
        odd = [n for n in needed if not re.match(r"(libc|libm|libdl|libpthread|librt|ld-linux.*)\.so", n)]
        if odd:
            fail("the Linux program needs " + ", ".join(odd))
        newest = max(tuple(map(int, v.split("."))) for v in re.findall(r"GLIBC_(\d+(?:\.\d+)+)", dynamic))
        if newest > GLIBC:
            fail("the Linux program needs glibc " + ".".join(map(str, newest)))
        dlls = re.findall(r"DLL Name: (\S+)", run("objdump", "-p", b) if "pei-x86-64" in run("objdump", "-i") else
                          run(make_value("MINGW_ROOT") + "/bin/x86_64-w64-mingw32-objdump", "-p", b))
        odd = [n for n in dlls if n.lower().removesuffix(".dll") not in WINDOWS_DLLS]
        if odd or not dlls:
            fail("the exe imports " + ", ".join(odd or ["nothing?"]))
    print("Linux: needs %s, glibc %s\nWindows: imports %s" % (" ".join(needed), ".".join(map(str, newest)), " ".join(sorted(set(dlls)))))


def write(linux, windows):
    os.makedirs(DIST, exist_ok=True)
    tar_path, zip_path = os.path.join(DIST, "umihara-linux.tar.gz"), os.path.join(DIST, "umihara-windows.zip")
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w") as t:
        for name, data in sorted(linux.items()):
            m = tarfile.TarInfo("umihara/" + name)
            m.size, m.mode, m.mtime = len(data), 0o755 if name == "umihara" else 0o644, 1767225600
            t.addfile(m, io.BytesIO(data))
    with open(tar_path, "wb") as f, gzip.GzipFile("", "wb", 9, f, 0) as g:
        g.write(raw.getvalue())
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, data in sorted(windows.items()):
            m = zipfile.ZipInfo("umihara/" + name, WHEN)
            m.compress_type, m.external_attr = zipfile.ZIP_DEFLATED, 0o644 << 16
            z.writestr(m, data)
    return tar_path, zip_path


def play(name, command, folder, env, actions):
    try:
        p = subprocess.run(command, cwd=folder, env=dict(env, UMI_ACTIONS=actions), timeout=150, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired:
        fail(name + ": still running after 150 s")
    text = p.stdout.decode(errors="replace")
    if p.returncode:
        fail("%s: exit status %d\n%s" % (name, p.returncode, text[-2000:]))
    return text


def try_out(tar_path, zip_path, rom):
    """as a player would, but without a window: unpack, start with the ROM; then the program and its folder "assets" in another
    folder, no ROM anywhere: through the menus into the first field and on. The memory must be the same on both systems"""
    actions = ",".join("%d:key=Return" % t for t in range(300, 1000, 60)) + ",1100:key+Right,1200:key-Right,1300:key=X,1400:memory,1400:quit"
    memories = {}
    with tempfile.TemporaryDirectory(prefix="umihara é ") as d:
        with tarfile.open(tar_path) as t:
            t.extractall(os.path.join(d, "l"), filter="data")
        with zipfile.ZipFile(zip_path) as z:
            z.extractall(os.path.join(d, "w"))
        env = dict(os.environ, UMI_FAST="1", UMI_NEW="1", SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy", WINEDEBUG="-all",
                   WINEPREFIX=os.path.join(TOP, "build/wine"), XDG_DATA_HOME=os.path.join(d, "data"))
        todo = [("Linux", [], "l", "umihara")]
        if shutil.which("wine"):
            todo.append(("Windows (Wine)", ["wine"], "w", "umihara.exe"))
        else:
            print("Windows: NOT RUN, there is no Wine here")
        for name, wine, folder, program in todo:
            first, second = os.path.join(d, folder, "umihara"), os.path.join(d, folder, "other computer")
            copy = shutil.copy(rom, os.path.join(d, "game é.sfc"))
            play(name, wine + [os.path.join(first, program), copy], first, env, "300:quit")
            os.unlink(copy)
            os.mkdir(second)
            if not os.path.exists(os.path.join(first, "assets", "fixed.json")):
                fail("%s: no assets/ in the program's folder" % name)
            shutil.copy(os.path.join(first, program), second)
            shutil.copytree(os.path.join(first, "assets"), os.path.join(second, "assets"))
            text = play(name, wine + [os.path.join(second, program)], second, env, actions)
            found = re.search(r"memory: (\w+)", text)
            if not found or "start screen" in text:
                fail("%s: does not play from assets/:\n%s" % (name, text[-2000:]))
            files = sorted(os.path.join(at, f) for at, _, names in os.walk(os.path.join(second, "assets")) for f in names)
            memories[name] = found.group(1), tuple((os.path.basename(f), hashlib.sha1(open(f, "rb").read()).hexdigest()) for f in files)
            print("%s: wrote %d files from the ROM; elsewhere, without the ROM, played 1400 frames (memory %s)" % (name, len(files), found.group(1)))
    if len(set(memories.values())) > 1:
        fail("not the same files or memory on both systems")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rom", default=os.path.join(TOP, "baserom/umihara.sfc"), help="to check that nothing of it is in the packages")
    ap.add_argument("--no-build", action="store_true", help="package what build/package-* holds")
    ap.add_argument("--jobs", default="3")
    a = ap.parse_args()
    if not os.path.exists(a.rom):
        fail("no ROM at %s, so it cannot be checked that the packages contain nothing of it" % a.rom)
    if not a.no_build:
        build(a.jobs)
    linux, windows = collect()
    check_list(linux, "umihara")
    check_list(windows, "umihara.exe")
    check_programs(linux, windows)
    paths = write(linux, windows)
    try:
        if not rom_check.check(rom_check.Rom(open(a.rom, "rb").read()), paths):
            fail("ROM data, see above")
        print("no ROM data found")
        try_out(*paths, a.rom)
    except BaseException:
        for p in paths:
            os.unlink(p)                              # nothing that failed a check stays in build/dist
        raise
    for p in paths:
        print("\n%s, %d bytes" % (os.path.relpath(p, TOP), os.path.getsize(p)))
        for name, data in rom_check.contents(p):
            print("  %8d  %s" % (len(data), name.split(":", 1)[1]))


if __name__ == "__main__":
    main()
