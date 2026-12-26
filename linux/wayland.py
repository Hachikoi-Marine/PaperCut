"""Drags files from another program onto the real program on Wayland: python3 linux/wayland.py APPIMAGE OUT_FOLDER POINTER

Needs sway, grim and GTK 3 for Python. POINTER is linux/pointer.c, compiled.
"""
import json, os, pathlib, subprocess, sys, time
app, out, pointer = (pathlib.Path(a).resolve() for a in sys.argv[1:4]); out.mkdir(parents=True, exist_ok=True)
subprocess.run([app, "--appimage-extract"], cwd=out, check=True, stdout=subprocess.DEVNULL); ff = out / "squashfs-root/usr/bin/ffmpeg"
files = [out / "first.mp4", out / "sécond clip.mp4"]
for f, n in zip(files, (2, 3)): subprocess.run([ff, "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc2=s=640x360:r=30:d={n}", "-c:v", "libx264", f], check=True)
env = {**os.environ, "HOME": str(out / "home"), "XDG_DATA_HOME": str(out / "data"), "XDG_SESSION_TYPE": "wayland", "APPIMAGE_EXTRACT_AND_RUN": "1", "WLR_BACKENDS": "headless", "WLR_RENDERER": "pixman", "WLR_LIBINPUT_NO_DEVICES": "1", "GDK_BACKEND": "wayland"}
for k in ("DISPLAY", "WAYLAND_DISPLAY"): env.pop(k, None)
(out / "home").mkdir(exist_ok=True); (out / "data").mkdir(exist_ok=True)
(out / "sway.conf").write_text("xwayland disable\noutput HEADLESS-1 resolution 1920x1080\ndefault_border none\nfocus_follows_mouse no\n")
source = """
import sys, gi; gi.require_version("Gtk", "3.0"); from gi.repository import Gtk, Gdk
w = Gtk.Window(title="source"); b = Gtk.EventBox(); b.add(Gtk.Label(label="drag me")); w.add(b)
b.drag_source_set(Gdk.ModifierType.BUTTON1_MASK, [], Gdk.DragAction.COPY); b.drag_source_add_uri_targets()
b.connect("drag-data-get", lambda *a: a[2].set_uris(sys.argv[1:])); w.connect("destroy", Gtk.main_quit); w.show_all(); Gtk.main()
"""
log = (out / "log.txt").open("w"); started = []
def start(*a, **k): p = subprocess.Popen([str(x) for x in a], env=env, stderr=log, **{"stdout": log, **k}); started.append(p); return p
def lens():
    try: return [c["len"] for c in json.loads((out / "data/papercut/session.papercut").read_text())["project"]["edit"]["video"]]
    except (OSError, ValueError): return []
def windows():
    r = subprocess.run(["swaymsg", "-t", "get_tree"], env=env, capture_output=True, text=True); names = []
    def walk(n):
        if n.get("pid") and n.get("type") == "con": names.append(n["name"])
        for c in n.get("nodes", []): walk(c)
    if r.returncode == 0: walk(json.loads(r.stdout))
    return names
def until(what, f, secs=25):
    end = time.time() + secs
    while time.time() < end:
        if f(): print("ok  ", what, flush=True); return
        time.sleep(.2)
    shot("failed"); log.flush(); sys.exit(f"FAIL {what}: {windows()} {lens()}\n" + (out / "log.txt").read_text()[-3000:])
def shot(n): subprocess.run(["grim", out / f"{n}.png"], env=env)
try:
    run = pathlib.Path(env["XDG_RUNTIME_DIR"]); start("sway", "-c", out / "sway.conf")
    for _ in range(50):
        socks = [p for p in run.glob("wayland-*") if not p.name.endswith(".lock")]; ipc = list(run.glob("sway-ipc.*"))
        if socks and ipc: break
        time.sleep(.2)
    env["WAYLAND_DISPLAY"], env["SWAYSOCK"] = socks[0].name, str(ipc[0])
    mouse = start(pointer, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True); assert mouse.stdout.readline() == "ok\n"
    def do(c, wait=.05): mouse.stdin.write(c + "\n"); mouse.stdin.flush(); assert mouse.stdout.readline() == "ok\n", c; time.sleep(wait)
    start("/usr/bin/python3", "-c", source, *[f.as_uri() for f in files]); until("the other program opens", lambda: "source" in windows())
    start(app); until("opens on Wayland", lambda: any((n or "").startswith("Paper Cut") for n in windows())); time.sleep(3); shot("start")
    do("move 400 500", .3); do("down", .2)
    for x in range(410, 1441, 25): do(f"move {x} 500")
    time.sleep(.4); shot("dragging"); do("up", .3)
    until("takes files dragged from another program", lambda: lens() == [60, 90]); shot("dropped")
finally:
    for p in reversed(started): p.terminate()
