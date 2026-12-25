#!/usr/bin/python3
"""sip.py <red,green,blue>

A call between two copies of baresip, a call app from Ubuntu's own packages, on this computer. The first one opens
DeskCam's camera itself, as call apps do that are no browser, and calls the second one, which answers and saves the
picture that it gets. Passes when the middle of that one has this colour. DeskCam must run, with a window of one colour
as its source. Only for the virtual machine of `bun run linux:e2e`.
"""
import json
import pathlib
import shutil
import socket
import subprocess
import sys
import tempfile
import time

wanted = [int(part) for part in sys.argv[1].split(",")]
camera = next((f"/dev/{name.parent.name}" for name in pathlib.Path("/sys/class/video4linux").glob("*/name") if name.read_text().strip() == "DeskCam"), None)
if not camera:
    sys.exit("there is no camera named DeskCam")
work = pathlib.Path(tempfile.mkdtemp())


def start(name, port, control, account, video):
    folder = work / name
    folder.mkdir()
    (folder / "accounts").write_text(f"<sip:{name}@127.0.0.1:{port}>;regint=0;audio_codecs=opus;video_codecs=VP8{account}\n")
    (folder / "contacts").write_text("")
    modules = "".join(f"module {module}.so\n" for module in ["opus", "ausine", "aufile", "aubridge", "vp8", "v4l2", "fakevideo", "swscale", "snapshot"])
    (folder / "config").write_text(
        f"sip_listen 127.0.0.1:{port}\nmodule_path /usr/lib/baresip/modules\n{modules}module_app account.so\nmodule_app menu.so\nmodule_app ctrl_tcp.so\n"
        f"ctrl_tcp_listen 127.0.0.1:{control}\naudio_source ausine,440\naudio_player aubridge,none\naudio_alert aubridge,none\n"
        f"{video}video_display fakevideo,nil\nvideo_size 1280x720\nvideo_bitrate 3000000\nvideo_fps 30\n")
    log = open(work / f"{name}.log", "w")
    return subprocess.Popen(["baresip", "-f", str(folder), "-p", str(folder)], cwd=folder, stdin=subprocess.DEVNULL, stdout=log, stderr=log)


def say(control, command, words=""):
    text = json.dumps({"command": command, "params": words}).encode()
    with socket.create_connection(("127.0.0.1", control), timeout=5) as s:
        s.sendall(b"%d:%s," % (len(text), text))
        return s.recv(65536).decode()


def until(seconds, good):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            if good():
                return True
        except OSError:
            pass
        time.sleep(0.2)
    return False


programs = [start("other", 5072, 4472, ";answermode=auto", ""), start("caller", 5071, 4471, "", f"video_source v4l2,{camera}\n")]
problem = None
try:
    if not until(15, lambda: say(4472, "reginfo") and say(4471, "reginfo")):
        problem = "baresip does not start"
    else:
        say(4471, "dial", "sip:other@127.0.0.1:5072")
        time.sleep(6)
        picture = work / "got.png"
        say(4472, "snapshot_recv", str(picture))
        if not until(10, lambda: picture.exists() and picture.stat().st_size > 0):
            problem = "the other end got no picture"
        else:
            time.sleep(0.5)
            got = subprocess.run(["convert", str(picture), "-format", "%wx%h %[fx:int(255*p{w/2,h/2}.r)] %[fx:int(255*p{w/2,h/2}.g)] %[fx:int(255*p{w/2,h/2}.b)]", "info:"],
                                 capture_output=True, text=True, check=True).stdout.split()
            print(f"call app: the other end got {got[0]}, {','.join(got[1:])} in the middle")
            if any(abs(int(a) - b) > 25 for a, b in zip(got[1:], wanted)):
                problem = f"wanted {wanted}"
finally:
    for program in programs:
        program.terminate()
        program.wait()
if problem:
    for log in work.glob("*.log"):
        print(f"--- {log.name}\n{log.read_text()[-2500:]}")
    sys.exit(problem)
shutil.rmtree(work)
