#!/usr/bin/python3
"""call.py <firefox | chromium> <red,green,blue>

Opens page.html in this browser, as Ubuntu installs it, and passes when the other end of the call shows this colour,
from the camera named DeskCam. DeskCam must run, with a window of one colour as its source. Only for the virtual machine
of `bun run linux:e2e`: the question for the camera is answered beforehand, in a profile of its own.
"""
import http.server
import json
import os
import pathlib
import shutil
import subprocess
import sys
import threading

here = pathlib.Path(__file__).resolve().parent
browser, wanted = sys.argv[1], [int(part) for part in sys.argv[2].split(",")]
result, told, steps = {}, threading.Event(), []


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = (here / "page.html").read_bytes() if self.path == "/" else b""
        self.send_response(200 if body else 404)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        said = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        self.send_response(204)
        self.end_headers()
        if "step" in said:
            steps.append(said["step"])
        else:
            result.update(said)
            told.set()

    def log_message(self, *_):
        pass


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Page)
threading.Thread(target=server.serve_forever, daemon=True).start()
address = f"http://127.0.0.1:{server.server_port}/"  # Pages from this computer may ask for a camera.

# In the folder that the sandbox of the browser leaves it.
profile = pathlib.Path.home() / "snap" / browser / "common" / "deskcam-test"
shutil.rmtree(profile, ignore_errors=True)
profile.mkdir(parents=True)
if browser == "firefox":
    settings = {"media.navigator.permission.disabled": True, "browser.shell.checkDefaultBrowser": False, "datareporting.policy.dataSubmissionEnabled": False,
                "browser.aboutwelcome.enabled": False, "termsofuse.bypassNotification": True, "media.autoplay.default": 0}
    (profile / "user.js").write_text("".join(f"user_pref({json.dumps(name)}, {json.dumps(value)});\n" for name, value in settings.items()))
    command = ["/snap/bin/firefox", "--no-remote", "--profile", str(profile), address]
else:
    command = ["/snap/bin/chromium", f"--user-data-dir={profile}", "--no-first-run", "--ozone-platform=wayland", "--password-store=basic",
               "--use-fake-ui-for-media-stream", address]  # Which says yes to the question, and leaves the cameras as they are.
log = open(pathlib.Path.home() / f"{browser}.log", "w")
program = subprocess.Popen(command, stdout=log, stderr=log, start_new_session=True)
# What the user does: goes to the browser's window with Alt+Tab.
switch = f"imports.searchPath.unshift('{here.parent / 'gnome'}'); const {{key, SHIFT, ALT, TAB}} = imports.user; key(SHIFT); key(ALT, TAB);"
for _ in range(60):
    if told.wait(1) or program.poll() is not None:
        break
    if steps and steps[-1] == "needs the focus":
        subprocess.run(["gjs", "-c", switch], stderr=subprocess.DEVNULL)
if program.poll() is None:
    os.killpg(program.pid, 15)
    program.wait()
print(f"{browser}: {json.dumps(result) if result else f'gave no result. The page: {steps}'}")
if not result:
    print(pathlib.Path(log.name).read_text()[-1500:])
if not result or "error" in result:
    sys.exit(1)
near = all(abs(got - want) <= 25 for got, want in zip(result["middle"], wanted))
if not near or result["perSecond"] < 20:
    sys.exit(f"wanted {wanted} in the middle, 20 pictures a second or more")
