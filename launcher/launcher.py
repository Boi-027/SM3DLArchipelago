"""Super Mario 3D Land x Archipelago - the launcher. Give it your own European 3D Land ROM and it does the rest: downloads
3D Land Recompiled's source, adds the Archipelago client, builds the game on this PC, installs the Archipelago world -
then starts the game and connects it to your server and slot. Nothing of the game is in here or downloaded.

Run from source:  python launcher/launcher.py
Build the .exe:   python launcher/build_launcher.py
"""
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import urllib.request
import zipfile

VERSION = "0.1.0"
REPO = "https://github.com/Boi-027/SM3DLArchipelago"
LATEST_API = "https://api.github.com/repos/Boi-027/SM3DLArchipelago/releases/latest"

# the 3D Land Recompiled version the patch is made for
COMMIT = "f32c384d192783461f3f65d0e377ce611c19b01e"
SOURCE_URL = f"https://codeload.github.com/Okxmir/super-mario-3d-land-recompiled/zip/{COMMIT}"
SOURCE_SHA = "82ae2d5764412724ce886bdf8f4c6465452783aee86409cff20fcfb63dfbde59"
SOURCE_NAME = "3D Land Recompiled 1.1.11"
NEEDED_GB = 5

BASE = sys._MEIPASS if getattr(sys, "frozen", False) else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAYLOAD = os.path.join(BASE, "launcher", "payload")
WORLD = os.path.join(BASE, "sm3dl.apworld")
YAML = os.path.join(BASE, "Super Mario 3D Land.yaml")
CONFIG = os.environ.get("SM3DL_AP_LAUNCHER_CONFIG") or \
    os.path.join(os.environ.get("APPDATA", os.path.expanduser("~")), "SM3DL AP Launcher", "config.json")
EXE = "SuperMario3DLandArchipelago.exe"
LANGUAGES = {"en": "English", "fr": "Français", "de": "Deutsch", "es": "Español", "it": "Italiano", "nl": "Nederlands",
             "pt": "Português", "ru": "Русский"}
GAME_LANGUAGE = {"en": 1, "fr": 2, "de": 3, "it": 4, "es": 5, "nl": 8, "pt": 9, "ru": 10}  # (the 3DS's numbers)
NO_WINDOW = 0x08000000


def load_config():
    cfg = {"rom": "", "home": os.environ.get("SystemDrive", "C:") + "\\SM3DLAP", "archipelago": default_archipelago(),
           "language": "en", "hd": False}
    try:
        with open(CONFIG, encoding="utf8") as f:
            saved = json.load(f)
        cfg.update({k: v for k, v in saved.items() if k in cfg and isinstance(v, type(cfg[k]))})
    except (OSError, ValueError, AttributeError):
        pass
    return cfg


def save_config(cfg):
    os.makedirs(os.path.dirname(CONFIG), exist_ok=True)
    with open(CONFIG, "w", encoding="utf8") as f:
        json.dump(cfg, f, indent=1)


def default_archipelago():
    for p in (r"C:\ProgramData\Archipelago", os.path.expandvars(r"%LOCALAPPDATA%\Archipelago")):
        if os.path.exists(os.path.join(p, "ArchipelagoLauncher.exe")) or os.path.isdir(os.path.join(p, "custom_worlds")):
            return p
    return ""


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def check_rom(path):
    """"" if this looks like the supported ROM, else what is wrong (the build checks every byte of the game code)"""
    try:
        with open(path, "rb") as f:
            head = f.read(0x200)
            at = 0
            if head[0x100:0x104] == b"NCSD":  # (a cartridge: its first partition is the game)
                at = struct.unpack_from("<I", head, 0x120)[0] * 0x200
                f.seek(at)
                head = f.read(0x200)
            if head[0x100:0x104] != b"NCCH":
                return "This isn't a 3DS game (.3ds, .cci or .cxi)."
            product = head[0x150:0x160].rstrip(b"\0").decode("ascii", "replace")
            if not product.startswith("CTR-P-ARE"):
                return f"This is another game ({product})."
            if product != "CTR-P-AREP":
                region = {"E": "the American", "J": "the Japanese"}.get(product[-1], "another region's")
                return f"This is {region} version. The European one (CTR-P-AREP) is needed."
            f.seek(at + 0x200)
            if f.read(6) != b"CtrApp":
                return "This ROM is encrypted. A decrypted dump is needed."
    except (OSError, struct.error):
        return "The file can't be read."
    return ""


def game_dir(cfg):
    return os.path.join(cfg["home"], "Game")


def source_dir(cfg):
    return os.path.join(cfg["home"], "src")


def stamp(cfg):
    """what a finished build is made of: another version of any of it means building again"""
    h = hashlib.sha256(COMMIT.encode())
    for folder in ("client", "patch"):
        for name in sorted(os.listdir(os.path.join(BASE, folder))):
            if os.path.isfile(os.path.join(BASE, folder, name)):
                h.update(name.encode() + open(os.path.join(BASE, folder, name), "rb").read())
    return h.hexdigest()


def built(cfg):
    try:
        with open(os.path.join(game_dir(cfg), ".archipelago-build"), encoding="utf8") as f:
            return f.read().strip() if os.path.exists(os.path.join(game_dir(cfg), EXE)) else ""
    except OSError:
        return ""


def hd_ready(cfg):
    folder = os.path.join(game_dir(cfg), "userdata", "hd-textures", "sm3dl-1080p-1.2.0b")
    return os.path.isdir(folder) and len(os.listdir(folder)) >= 297


def home_problem(home):
    """why the game can't be installed there, or \"\""""
    if not os.path.isabs(home) or home.startswith("\\\\"):
        return "Choose a folder on one of this PC's drives."
    if len(home) > 60:  # (the build's own paths are long, and Windows stops at 260 characters)
        return "That folder's path is too long for the build: choose one closer to the drive, such as C:\\SM3DLAP."
    if not home.isascii():
        return "Choose a folder whose path has only plain letters, such as C:\\SM3DLAP."
    if os.path.isdir(home) and os.listdir(home) and not os.path.exists(os.path.join(home, ".sm3dl-archipelago")):
        return "That folder has other files in it: choose an empty or new one."
    return ""


def status(cfg):
    """{step: (state, text)} - state: 'ok', 'todo', 'bad' (needs the player), 'off' (optional, not wanted)"""
    out, now, want = {}, built(cfg), stamp(cfg)
    if cfg["rom"] and not (problem := check_rom(cfg["rom"])):
        out["rom"] = ("ok", "European version, decrypted. It stays where it is.")
    elif now or os.path.exists(os.path.join(source_dir(cfg), "extracted", "SM3DL-EUR.cxi")):
        out["rom"] = ("ok", "Already read into the game's folder.")
    else:
        out["rom"] = ("bad", problem if cfg["rom"] else "Choose your own dump of the European version, decrypted.")
    ready = os.path.exists(os.path.join(source_dir(cfg), ".ready-" + COMMIT))
    problem = home_problem(cfg["home"])
    out["source"] = ("bad", problem) if problem else \
        ("ok", f"{SOURCE_NAME} is here.") if ready else ("todo", f"{SOURCE_NAME} is downloaded from its own GitHub page.")
    out["build"] = ("ok", "Built, with the Archipelago client in it.") if now == want else \
        ("todo", "This launcher has a newer client: the game is built again. Saves are kept." if now else
         "Built on this PC from your ROM. The first time takes 3 to 20 minutes.")
    out["hd"] = ("ok", "The 1080p textures are installed.") if hd_ready(cfg) else \
        ("todo", "Henriko Magnifico's 1080p textures (107 MB).") if cfg["hd"] else \
        ("off", "Optional: Henriko Magnifico's 1080p textures (107 MB).")
    ap = cfg["archipelago"]
    if ap and os.path.isdir(ap):
        there = os.path.join(ap, "custom_worlds", "sm3dl.apworld")
        same = os.path.exists(there) and sha256(there) == sha256(WORLD)
        out["world"] = ("ok", "Installed in Archipelago.") if same else ("todo", "Goes into Archipelago's custom_worlds.")
    else:
        out["world"] = ("off", "Only needed to generate seeds. Choose Archipelago's folder to install it.")
    return out


def download(url, path, want, progress):
    """a file from the internet, kept only if it is exactly the expected one"""
    req = urllib.request.Request(url, headers={"User-Agent": "SM3DL-AP-Launcher"})
    part = path + ".partial"
    with urllib.request.urlopen(req, timeout=60) as r, open(part, "wb") as f:
        total, got = int(r.headers.get("Content-Length") or 0), 0
        while chunk := r.read(1 << 16):
            f.write(chunk)
            got += len(chunk)
            progress(got / total if total else min(0.9, got / 4e6))
    if sha256(part) != want:
        os.remove(part)
        raise RuntimeError("The download didn't match its checksum, so it wasn't used. Try again.")
    os.replace(part, path)


def fetch_source(cfg, log, step):
    """the source exactly as published: the build's tools and the files read from the ROM are kept"""
    home, src = cfg["home"], source_dir(cfg)
    archive = os.path.join(home, f"source-{COMMIT[:8]}.zip")
    if not os.path.exists(archive) or sha256(archive) != SOURCE_SHA:
        log(f"Downloading {SOURCE_NAME}")
        download(SOURCE_URL, archive, SOURCE_SHA, lambda f: step("source", f * 0.8))
    for name in ("src", "tools", "scripts"):
        shutil.rmtree(os.path.join(src, name), ignore_errors=True)
    for old in os.listdir(src) if os.path.isdir(src) else ():
        if old.startswith(".ready-"):
            os.remove(os.path.join(src, old))
    with zipfile.ZipFile(archive) as z:
        for info in z.infolist():
            rel = info.filename.partition("/")[2]
            target = os.path.normpath(os.path.join(src, rel))
            if not rel or info.is_dir():
                continue
            if not target.startswith(os.path.normpath(src) + os.sep):
                raise RuntimeError("The downloaded source has a file outside its folder.")
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with z.open(info) as a, open(target, "wb") as b:
                shutil.copyfileobj(a, b)
    open(os.path.join(src, ".ready-" + COMMIT), "w").close()
    step("source", 1)


# how far the build is when each of its stages starts; compiling counts its own files
STAGES = {"Preparing dependencies": (0.02, "Downloading the compiler and tools"),
          "Extracting the ROM": (0.25, "Reading your ROM"),
          "Recompiling ARM code": (0.32, "Translating the game's code for PC"),
          "Preparing game resources": (0.42, "Preparing fonts and system files"),
          "Adding Archipelago": (0.45, "Adding the Archipelago client"),
          "Compiling the game": (0.47, "Compiling the game"),
          "Writing game files": (0.97, "Putting the game in its folder")}


class Runner:
    """runs the build's programs, and can stop them with everything they started"""
    process = None
    stopped = False

    def run(self, args, cwd, line, env=None):
        if self.stopped:
            raise RuntimeError("Stopped.")
        self.process = subprocess.Popen(args, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        stdin=subprocess.DEVNULL, text=True, encoding="utf8", errors="replace", env=env,
                                        creationflags=NO_WINDOW | 0x00004000)  # (BELOW_NORMAL: the PC stays usable)
        for text in self.process.stdout:
            line(text.rstrip())
        code = self.process.wait()
        self.process = None
        if self.stopped:
            raise RuntimeError("Stopped.")
        return code

    def stop(self):
        self.stopped = True
        if (p := self.process) and p.poll() is None:
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(p.pid)], creationflags=NO_WINDOW, capture_output=True)


def build(cfg, log, step, runner):
    src, out, last = source_dir(cfg), game_dir(cfg), []
    cmd = [os.path.join(os.environ["SystemRoot"], r"System32\WindowsPowerShell\v1.0\powershell.exe"), "-NoProfile",
           "-ExecutionPolicy", "Bypass", "-File", os.path.join(BASE, "patch", "build_game.ps1"),
           "-Source", src, "-Output", out, "-Language", cfg["language"]]
    if cfg["rom"] and not check_rom(cfg["rom"]):
        cmd += ["-Cartridge", cfg["rom"]]
    env = {k: v for k, v in os.environ.items() if k.upper() != "PSMODULEPATH"}  # (another PowerShell's modules)
    with open(os.path.join(cfg["home"], "build.log"), "w", encoding="utf8") as f:
        def line(text):
            f.write(text + "\n")
            f.flush()
            last.append(text)
            del last[:-40]
            if text.startswith("Build stage: "):
                at, words = STAGES.get(text[13:], (None, None))
                if words:
                    step("build", at)
                    log(words)
            elif text.startswith("Downloading "):
                log("Downloading " + text[12:].split("-")[0].split(".")[0])
            elif m := re.match(r"\[(\d+)/(\d+)\]", text):
                step("build", 0.47 + 0.5 * int(m[1]) / int(m[2]))
        code = runner.run(cmd, src, line, env)
    if code or not os.path.exists(os.path.join(out, EXE)):
        why = next((t for t in last if re.search(r"error|mismatch|could not|failed|denied", t, re.I)), "")
        raise RuntimeError(f"The build stopped. {why[:160]} The whole log is build.log in the game's folder.")
    with open(os.path.join(out, ".archipelago-build"), "w", encoding="utf8") as f:
        f.write(stamp(cfg))
    step("build", 1)


def setup(cfg, log, step=lambda key, f: None, runner=None):
    runner = runner or Runner()
    st = status(cfg)
    for key in ("rom", "source"):
        if st[key][0] == "bad":
            raise RuntimeError(st[key][1])
    os.makedirs(cfg["home"], exist_ok=True)
    open(os.path.join(cfg["home"], ".sm3dl-archipelago"), "a").close()
    if st["build"][0] != "ok":
        free = shutil.disk_usage(cfg["home"]).free / 1e9
        first = not os.path.isdir(os.path.join(source_dir(cfg), "build"))
        if first and free < NEEDED_GB:
            raise RuntimeError(f"The build needs about {NEEDED_GB} GB free on that drive; it has {free:.1f}.")
        if game_running(cfg):
            raise RuntimeError("Close the game first.")
        fetch_source(cfg, log, step)  # (fresh each time: the patch goes on an untouched source)
        build(cfg, log, step, runner)
    if cfg["hd"] and st["hd"][0] != "ok":
        log("Downloading the HD textures")
        step("hd", 0.1)
        said = []
        runner.run([os.path.join(source_dir(cfg), r"build\p\python\python.exe"),
                    os.path.join(source_dir(cfg), r"tools\hd_pack.py"), game_dir(cfg)], source_dir(cfg),
                   lambda t: (said.append(t), [step("hd", int(m) / 100) for m in re.findall(r"(\d+)%", t)]))
        if not hd_ready(cfg):
            raise RuntimeError("The HD textures couldn't be installed. The game is ready without them.")
    step("hd", 1)
    if st["world"][0] == "todo":
        log("Installing the world into Archipelago")
        dest = os.path.join(cfg["archipelago"], "custom_worlds")
        os.makedirs(dest, exist_ok=True)
        shutil.copy2(WORLD, os.path.join(dest, "sm3dl.apworld"))
    step("world", 1)
    copy_yaml(cfg)
    log("All set. Press Play!")


def copy_yaml(cfg):
    """the player's options file, never over one they edited"""
    path = os.path.join(cfg["home"], "Super Mario 3D Land.yaml")
    if not os.path.exists(path) and os.path.isdir(cfg["home"]):
        shutil.copy2(YAML, path)
    return path


def game_running(cfg):
    """the exe can't be replaced while it runs"""
    path = os.path.join(game_dir(cfg), EXE)
    if not os.path.exists(path):
        return False
    try:
        with open(path, "r+b"):
            return False
    except OSError:
        return True


def ini_path(cfg):
    return os.path.join(game_dir(cfg), "userdata", "archipelago.ini")


def set_game_language(cfg, code):
    """an installed game's language (a new one gets it from the build)"""
    path = os.path.join(game_dir(cfg), "userdata", "settings.ini")
    if os.path.exists(path):
        with open(path, encoding="utf8") as f:
            lines = [line for line in f.read().splitlines() if not line.startswith("language=")]
        with open(path, "w", encoding="utf8") as f:
            f.write("\n".join(lines + [f"language={GAME_LANGUAGE[code]}"]) + "\n")


def read_ini(cfg):
    try:
        with open(ini_path(cfg), encoding="utf8") as f:
            return dict(line.rstrip("\n").split("=", 1) for line in f if "=" in line)
    except OSError:
        return {}


def play(cfg, server, slot, password):
    """starts the game, connected if there is a slot. The password goes to the game only, never to a file."""
    env = dict(os.environ)
    if getattr(sys, "frozen", False):  # (PyInstaller's own folder must not be on the game's DLL search)
        env = {k: v for k, v in env.items() if not k.startswith("_PYI") and k != "_MEIPASS2"}
    if slot:
        ini = read_ini(cfg) | {"server": server, "slot": slot}
        os.makedirs(os.path.dirname(ini_path(cfg)), exist_ok=True)
        with open(ini_path(cfg), "w", encoding="utf8", newline="\n") as f:
            f.writelines(f"{k}={v}\n" for k, v in ini.items())
        env["SM3DL_AP_CONNECT"] = "1"
        if password:
            env["SM3DL_AP_PASSWORD"] = password
    subprocess.Popen([os.path.join(game_dir(cfg), EXE)], cwd=game_dir(cfg), env=env)


def newer_release():
    """the newest release's version if it is newer than this launcher, else \"\""""
    try:
        req = urllib.request.Request(LATEST_API, headers={"User-Agent": "SM3DL-AP-Launcher"})
        with urllib.request.urlopen(req, timeout=15) as r:
            tag = json.load(r)["tag_name"].lstrip("v")
        as_numbers = lambda v: [int(n) for n in re.findall(r"\d+", v)]
        return tag if as_numbers(tag) > as_numbers(VERSION) else ""
    except (OSError, ValueError, KeyError):
        return ""


if __name__ == "__main__":
    if "--setup" in sys.argv:  # (no window: the same setup, for testing and unattended installs)
        setup(load_config(), lambda s: print(s, flush=True))
        sys.exit(0)
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from ui import App
    App().mainloop()
