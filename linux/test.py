"""Uses the real Linux program the way a person would: python3 linux/test.py APPIMAGE OUT_FOLDER

Needs an X11 display, xdotool, python-xlib, curl and a D-Bus session.
"""
import hashlib, json, os, pathlib, re, shutil, subprocess, sys, time
app, out = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
out.mkdir(parents=True, exist_ok=True)
subprocess.run([app, "--appimage-extract"], cwd=out, check=True, stdout=subprocess.DEVNULL)
ff = out / "squashfs-root/usr/bin/ffmpeg"
fake = out / "bin"; fake.mkdir()
env = {**os.environ, "HOME": str(out / "home"), "XDG_DATA_HOME": str(out / "data"), "PATH": f"{fake}:{os.environ['PATH']}", "APPIMAGE_EXTRACT_AND_RUN": "1"}
(out / "home").mkdir(); (out / "data").mkdir()
# A sound card that isn't there, so that the sound code still runs.
(out / "home/.asoundrc").write_text("pcm.!default { type null }\nctl.!default { type null }\n")
def make(*a): subprocess.run([ff, "-v", "error", "-y", *map(str, a)], check=True)
make("-f", "lavfi", "-i", "testsrc2=s=1280x720:r=30:d=4", "-f", "lavfi", "-i", "sine=440:d=4", "-c:v", "libx264", "-c:a", "aac", out / "one.mp4")
make("-f", "lavfi", "-i", "smptebars=s=640x480:r=25:d=2", "-c:v", "libvpx-vp9", out / "two é.webm")
make("-f", "lavfi", "-i", "sine=880:d=3", out / "tune.mp3")
# Stands in for the desktop's file dialog.
(fake / "zenity").write_text(f"#!/bin/sh\nprintf '%s\\n' '{out / 'tune.mp3'}'\n"); (fake / "zenity").chmod(0o755)

session = out / "data/papercut/session.papercut"
def edit():
    try: return json.loads(session.read_text())["project"]["edit"]
    except (OSError, ValueError): return {"video": [], "audio": []}
lens = lambda: [c["len"] for c in edit()["video"]]
sound = lambda: [len(t["clips"]) for t in edit()["audio"]]
def until(what, f, secs=40):
    end = time.time() + secs
    while time.time() < end:
        if f(): print("ok  ", what, flush=True); return
        if p.poll() is not None: break
        time.sleep(.2)
    shot("failed"); sys.exit(f"FAIL {what}: {lens()} {sound()}, program {p.poll()}\n" + log.read_text()[-3000:])
def shot(n): subprocess.run([ff, "-v", "error", "-y", "-f", "x11grab", "-video_size", "1280x900", "-i", os.environ["DISPLAY"], "-frames:v", "1", out / f"{n}.png"])
def x(*a): subprocess.run(["xdotool", *map(str, a)], check=True); time.sleep(.3)

log = out / "log.txt"
p = subprocess.Popen([app, out / "one.mp4", out / "two é.webm"], env=env, stdout=log.open("w"), stderr=subprocess.STDOUT)
try:
    until("imports two videos", lambda: lens() == [120, 60])
    win = subprocess.run(["xdotool", "search", "--sync", "--onlyvisible", "--name", "^Paper Cut"], capture_output=True, text=True, timeout=20).stdout.split()[0]
    x("windowfocus", win); x("key", "Escape"); shot("start")
    x("key", "Home"); x("key", "--repeat", 3, "shift+Right"); x("key", "s"); until("splits at frame 30", lambda: lens() == [30, 90, 60])
    x("key", "ctrl+z"); until("undoes", lambda: lens() == [120, 60])
    x("key", "ctrl+y"); until("redoes", lambda: lens() == [30, 90, 60])
    x("key", "i"); x("key", "--repeat", 2, "shift+Right"); x("key", "o"); x("key", "ctrl+x"); until("cuts a section", lambda: sum(lens()) == 160)
    x("key", "End"); x("key", "ctrl+v"); until("pastes it", lambda: sum(lens()) == 180)
    before = sum(sound()); x("key", "ctrl+i"); until("imports through the dialog", lambda: sum(sound()) > before)
    n = len(lens()); notes = out / "notes.txt"; notes.write_text("no media")
    subprocess.run([sys.executable, pathlib.Path(__file__).with_name("drop.py"), win, notes, out / "two é.webm", out / "one.mp4"], check=True, timeout=30)
    until("takes dropped files, but not a text file", lambda: len(lens()) == n + 2)
    x("key", "ctrl+z"); x("key", "ctrl+z"); until("which can be undone", lambda: len(lens()) == n)
    x("key", "Home"); x("key", "space"); time.sleep(1.5); shot("playing"); x("key", "space")
    x("key", "Home"); shot("edited")
finally:
    if p.poll() is None: p.terminate()
    try: p.wait(10)
    except subprocess.TimeoutExpired: p.kill()
    # Ending the AppImage's starter leaves the program itself running.
    subprocess.run(["pkill", "-x", "papercut|AppRun"]); time.sleep(1)
saved = out / "saved.papercut"; saved.write_text(json.dumps(json.loads(session.read_text())["project"]))
for name in ("out.mp4", "out.mp3"):
    r = subprocess.run([app, "--render", saved, out / name], env=env, capture_output=True, text=True, timeout=120)
    assert r.returncode == 0, (name, r.returncode, r.stderr[-2000:])
info = subprocess.run([ff, "-i", out / "out.mp4", "-map", "0:v", "-f", "null", "-"], capture_output=True, text=True).stderr
frames = int(re.findall(r"frame=\s*(\d+)", info)[-1]); need = max([sum(lens())] + [c["at"] + c["len"] for t in edit()["audio"] for c in t["clips"]])
assert frames == need, (frames, need); assert "Audio: aac" in info, info
print("ok   exports every frame:", frames)
assert subprocess.run([app, "--render", session], env=env, capture_output=True).returncode == 2
r = subprocess.run([app, "--render", session, out / "no.mp4"], env=env, capture_output=True, text=True); assert r.returncode == 3 and "nothing to export" in r.stderr, r
print("ok   refuses a wrong command and an empty project")

# A newer release: the button has to download it, put it in the AppImage's place and start it.
feed = out / "feed"; feed.mkdir(); mine = out / "my copy.AppImage"; shutil.copy2(app, mine)
new = feed / "PaperCut-x86_64.AppImage"; new.write_bytes(app.read_bytes() + b"newer"); sha = lambda f: hashlib.sha256(f.read_bytes()).hexdigest()
def release(v, digest): (feed / "latest.json").write_text(json.dumps({"tag_name": "v" + v, "assets": [{"name": new.name, "size": new.stat().st_size, "digest": "sha256:" + digest}]}))
env = {**env, "PAPERCUT_TEST": "1", "PAPERCUT_TEST_FEED": feed.as_uri() + "/"}; env.pop("APPIMAGE_EXTRACT_AND_RUN")
def window():
    r = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "^Paper Cut"], capture_output=True, text=True).stdout.split(); return r[0] if r else ""
assert not window(), "the first copy is still open"
release("99.1.2", "0" * 64); old = sha(mine); p = subprocess.Popen([mine], env=env, stdout=log.open("a"), stderr=subprocess.STDOUT)
until("opens again", window); time.sleep(3); shot("update"); x("mousemove", 1025, 744, "click", 1); time.sleep(4); shot("damaged")
assert p.poll() is None and sha(mine) == old and not (out / "my copy.AppImage.new").exists(); print("ok   refuses a damaged update")
release("99.1.3", sha(new)); x("mousemove", 1025, 744, "click", 1)
end = time.time() + 40
while p.poll() is None and time.time() < end: time.sleep(.2)
if p.poll() is None: shot("failed"); sys.exit("FAIL the update didn't restart it\n" + log.read_text()[-2000:])
assert sha(mine) == sha(new) and os.access(mine, os.X_OK); print("ok   replaces the AppImage")
while not window() and time.time() < end: time.sleep(.2)
time.sleep(2); shot("updated"); assert window(), "it didn't open again"; print("ok   opens the new one by itself")
subprocess.run(["pkill", "-x", "papercut|AppRun"])
