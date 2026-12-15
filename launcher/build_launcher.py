"""Builds dist/SM3DL.AP.Launcher.exe: one file with the launcher, the client's source, the patch and the world.
Nothing of the game goes in. Needs: pip install pyinstaller pillow

    python launcher/build_launcher.py
"""
import os
import subprocess
import sys

import PyInstaller.__main__
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
BUILD = os.path.join(ROOT, "build")
os.makedirs(BUILD, exist_ok=True)
subprocess.run([sys.executable, os.path.join(ROOT, "tools", "package_world.py")], check=True)

# the icon is the window's own
sys.path.insert(0, HERE)
import ui  # noqa: E402
app = ui.App()
app.withdraw()
app.icon.save(os.path.join(BUILD, "launcher.ico"), sizes=[(n, n) for n in (16, 24, 32, 48, 64, 128, 256)])
app.destroy()

data = [("client", "client"), ("patch", "patch"), ("launcher/payload", "launcher/payload"), ("sm3dl.apworld", "."),
        ("Super Mario 3D Land.yaml", ".")]
args = [os.path.join(HERE, "launcher.py"), "--name", "SM3DL.AP.Launcher", "--onefile", "--windowed", "--noconfirm",
        "--clean", "--icon", os.path.join(BUILD, "launcher.ico"), "--paths", HERE, "--hidden-import", "ui",
        "--exclude-module", "numpy", "--distpath", os.path.join(ROOT, "dist"), "--workpath", BUILD, "--specpath", BUILD]
for source, target in data:
    args += ["--add-data", f"{os.path.join(ROOT, *source.split('/'))}{os.pathsep}{target}"]
PyInstaller.__main__.run(args)
