"""Snapshots the game's image memory in menu, stage and pause states, to find the variables that
tell them apart (src/android/controls.c uses two: 0x5CED94 in a stage, 0xC64CA0 paused).

    python3 tools/mode_probe/probe.py OUTDIR [route]     route 1: PC Mode (default), 2: Arcade, pause, Exit, Options
    uv run --with numpy python tools/mode_probe/analyze.py MENUS GAMES      (in OUTDIR; comma lists of names)
    uv run --with numpy python tools/mode_probe/check.py NAMES ADDRESSES    (in OUTDIR)

Needs: the desktop build (build/thotd_recomp), game/, Xvfb on :99, xdotool and ImageMagick's import.
The game runs as this script's child, so /proc/<pid>/mem is readable (Yama ptrace_scope 1). Each
snapshot also saves a screenshot: check that each shows the state its name says. Moves are gradual:
the game's cursor is the sum of the movement it reads, so the pointer is never jumped.
GMB_OFF is g_mem_base's offset in the binary: `nm build/thotd_recomp | grep -w g_mem_base`.
"""
import os, subprocess, sys, time, struct

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = sys.argv[1] if len(sys.argv) > 1 else "/tmp/modeprobe/dumps"
ROUTE = sys.argv[2] if len(sys.argv) > 2 else "1"
os.makedirs(OUT, exist_ok=True)
GMB_OFF = int(subprocess.run(["nm", ROOT + "/build/thotd_recomp"], capture_output=True, text=True).stdout.split(" B g_mem_base")[0].split()[-1], 16)
LO, HI = 0x400000, 0x400000 + 0xFF0000

env = dict(os.environ)
env.pop("WAYLAND_DISPLAY", None)
env.update(DISPLAY=":99", SDL_VIDEODRIVER="x11", SDL_AUDIODRIVER="dummy", XDG_CONFIG_HOME=OUT + "/cfg")
game = subprocess.Popen([ROOT + "/build/thotd_recomp", ROOT + "/game/thotd.exe"], env=env,
                        stdout=open(OUT + "/game.log", "w"), stderr=subprocess.STDOUT)
pid = game.pid
X = dict(env)


def xdo(*a):
    subprocess.run(["xdotool", *map(str, a)], env=X, check=False)


def load_base():
    exe = os.path.realpath(ROOT + "/build/thotd_recomp")
    for line in open(f"/proc/{pid}/maps"):
        if line.rstrip().endswith(exe):
            return int(line.split("-")[0], 16)


def dump(name):
    with open(f"/proc/{pid}/mem", "rb", 0) as m:
        m.seek(load_base() + GMB_OFF)
        base = struct.unpack("<q", m.read(8))[0]
        m.seek(base + LO)
        data = m.read(HI - LO)
    open(f"{OUT}/{name}.bin", "wb").write(data)
    subprocess.run(["import", "-window", WIN, f"{OUT}/{name}.png"], env=X)
    print("dumped", name, flush=True)


def key(k):
    xdo("keydown", k); time.sleep(0.1); xdo("keyup", k)


pos = [0, 0]


def glide(x, y, steps=30):
    """window pixels, gradual from the last place"""
    x0, y0 = pos
    for i in range(1, steps + 1):
        xdo("mousemove", "--window", WIN, int(x0 + (x - x0) * i / steps), int(y0 + (y - y0) * i / steps))
        time.sleep(0.03)
    pos[:] = [x, y]


def home():
    """the game's cursor and the pointer both to the top left"""
    pos[:] = [640, 480]
    xdo("mousemove", "--window", WIN, 640, 480); time.sleep(0.2)
    glide(0, 0, 40)


def click():
    xdo("mousedown", 1); time.sleep(0.12); xdo("mouseup", 1)


time.sleep(8)
WIN = subprocess.run(["xdotool", "search", "--name", "House of the Dead"], env=X, capture_output=True,
                     text=True).stdout.split()[0]
if ROUTE == "1":
    dump("demo1")
    key("Return"); time.sleep(4)
    home(); dump("menu_main1")
    glide(640, 505); time.sleep(0.5); dump("menu_main2")          # hovering PC Mode
    click(); time.sleep(3); dump("menu_pc1")
    home(); glide(640, 856); time.sleep(0.5); dump("menu_pc2")     # hovering Start
    click(); time.sleep(12); dump("game1")
    glide(400, 400); click(); time.sleep(2); dump("game2")
    glide(900, 500); click(); time.sleep(4); dump("game3")
    key("Escape"); time.sleep(2); dump("pause1")
    key("Escape"); time.sleep(2); dump("game4")
    time.sleep(6); dump("game5")
else:
    key("Return"); time.sleep(4)
    home(); glide(640, 440); time.sleep(0.5); dump("v_menu_arcade")     # hovering Arcade
    click(); time.sleep(14); dump("v_game1")
    glide(500, 400); click(); time.sleep(3); dump("v_game2")
    key("Escape"); time.sleep(2); dump("v_pause1")
    home(); glide(636, 564); time.sleep(0.5); dump("v_pause2")           # hovering Exit
    click(); time.sleep(6); dump("v_after_exit")
    key("Return"); time.sleep(4); dump("v_after_exit2")
    home(); glide(640, 697); click(); time.sleep(3); dump("v_options")
    key("Escape"); time.sleep(3); dump("v_after_options")
game.terminate()
