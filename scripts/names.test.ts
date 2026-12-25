// README.md, docs/ and site/ name no other product. Say what kind of program it is: "a call app", "a browser",
// "another capture tool", "a container", "a virtual machine", "a private network". Named only: the systems that
// DeskCam runs on, and the free tools that must be installed or typed to build it.
import { expect, test } from "bun:test";
import { readdirSync, readFileSync, statSync } from "node:fs";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dir, "..");

/** Found in any case, also in a link. */
const names = [
  // calls and chat
  "Zoom", "Discord", "Skype", "Webex", "FaceTime", "WhatsApp", "Telegram", "Google",
  // browsers, and what apps are made with
  "Chrome", "Chromium", "Firefox", "Safari", "Electron",
  // capture, streaming and video
  "OBS", "Streamlabs", "XSplit", "ManyCam", "DroidCam", "Snagit", "Camtasia", "ShareX", "NDI", "WebRTC",
  "ffmpeg", "x264", "VLC", "YouTube", "Twitch", "OpenSSL",
  // editors and other apps
  "Notepad", "TextEdit", "VS Code", "VSCode", "Photoshop",
  // graphics cards
  "NVIDIA", "GeForce", "AMD", "Radeon",
  // AI tools, and the tool that runs the Tasks
  "FleetCommand", "fleetctl", "Claude", "Anthropic", "Antigravity", "OpenAI", "ChatGPT", "Codex", "Gemini",
  "Copilot", "OpenCode",
  // networks between computers
  "Tailscale", "Tailscale[A-Za-z]+", "tailnet", "ZeroTier", "WireGuard",
  // containers, virtual machines and paid build tools
  "Docker", "Podman", "OrbStack", "Colima", "Lima", "Parallels", "VMware", "VirtualBox", "QEMU", "UTM", "Hyper-V",
  "Visual Studio", "VisualStudio", "Homebrew",
  // who makes them, and which model: say the Mac, macOS, a browser. The site needs the word apple-touch-icon.
  "Apple(?!-touch-icon)", "Mac Studio", "MacBook", "iPhone", "Mozilla",
  // remote desktop apps
  "RustDesk", "TeamViewer", "AnyDesk", "Parsec", "Splashtop", "Moonlight",
];

/** Found only as written here, because they are also ordinary words, or part of an address that must stay. */
const exactNames = [
  "Teams", "Slack", "Edge", "Brave", "Opera", "Loom", "Finder", "Task Manager", "Cursor", "Intel", "SRT", "GitHub",
];

const whole = (list: string[], flags: string) => new RegExp(`(?<![A-Za-z0-9])(?:${list.join("|")})(?![A-Za-z0-9])`, flags);
const patterns = [whole(names, "gi"), whole(exactNames, "g")];

function namesIn(text: string): { line: number; name: string }[] {
  return text.split("\n").flatMap((line, i) => patterns.flatMap((p) => [...line.matchAll(p)].map((m) => ({ line: i + 1, name: m[0] }))));
}

function textFiles(): string[] {
  const inside = ["docs", "site"].flatMap((dir) =>
    readdirSync(join(root, dir), { recursive: true, encoding: "utf8" }).map((file) => join(dir, file)),
  );
  return ["README.md", ...inside].filter((file) => statSync(join(root, file)).isFile() && !/\.(png|jpe?g|webp|gif|ico|woff2)$/i.test(file));
}

test("README.md, docs/ and site/ name no other product", () => {
  const files = textFiles();
  expect(files.length).toBeGreaterThan(10);
  // The name of the file is read too, as line 0.
  const found = files.flatMap((file) => namesIn(`${file}\n${readFileSync(join(root, file), "utf8")}`).map((f) => `${file}:${f.line - 1} names ${f.name}`));
  expect(found).toEqual([]);
});

test("a name is found with its line, and ordinary words are not names", () => {
  expect(namesIn("Pick a window.\nOpen it in zoom, or in Teams.")).toEqual([
    { line: 2, name: "zoom" },
    { line: 2, name: "Teams" },
  ]);
  expect(namesIn("https://zoom.us")).toHaveLength(1);
  expect(namesIn("[a private network](https://tailscale.com)\n`Self.TailscaleIPs`\nVisual Studio 2022")).toHaveLength(3);
  expect(namesIn("[Tools](https://visualstudio.microsoft.com/downloads/), [a page](https://support.apple.com/guide)")).toHaveLength(2);
  expect(namesIn('<link rel="apple-touch-icon" href="img/icon.png">')).toEqual([]);
  expect(namesIn("The packages that [this list](../../linux/Dockerfile) names.")).toEqual([]);
  expect(namesIn("the edge of the window, two teams, cursor: pointer, https://github.com/princemanjee/DeskCam")).toEqual([]);
});
