#!/usr/bin/env python3
"""Build the port from your own disc:   python3 setup.py /path/to/disc.iso

Everything it makes (original/, tools/, venv/, port/work, port/gen, port/build
and the app) comes from your disc or the internet and stays out of git.
"""
import hashlib, os, shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
WINDOWS = sys.platform == "win32"          # run it with MSYS2's clang64 Python
MACRECOMP = "https://github.com/sp00nznet/macrecomp"
COMMIT = "3776a714aa99402038a169a05ed6cad6021c55ed"
DISC_SHA256 = "5167fc1eca587df4920db6bf3c6ec1d6a118a55fc301daefdfd98997b0ce5a22"
PACKAGES = ["machfs==1.3", "macresources==1.2"] + ([] if WINDOWS else ["capstone==5.0.9"])
PROGRAMS = ["kidpix", "studio", "wackytv", "slideshow", "puppets", "moopies", "stampimator"]

def say(text): print("==", text, flush=True)
def run(*cmd, cwd=ROOT): subprocess.run([str(c) for c in cmd], cwd=cwd, check=True)

def need_tools():
    if not WINDOWS:
        os.environ["PATH"] = "/opt/homebrew/bin:" + os.environ["PATH"]
        if sys.platform != "darwin":
            sys.exit("Only macOS and Windows are supported.")
    missing = [t for t in ("git", "clang", "pkg-config", "ffmpeg", "ffprobe", "sh") if not shutil.which(t)]
    if missing or subprocess.run(["pkg-config", "--exists", "sdl2"]).returncode:
        if WINDOWS:
            sys.exit("In MSYS2's CLANG64 window:  pacman -S git mingw-w64-clang-x86_64-{clang,lld,pkgconf,SDL2,ffmpeg,"
                     "python,python-pip,python-capstone}")
        sys.exit("Install the tools first:  xcode-select --install  and  brew install sdl2 pkg-config ffmpeg")

def take_disc(given):
    here = ROOT / "original" / "studio.iso"
    source = Path(given).expanduser().resolve() if given else here
    if not source.is_file():
        sys.exit(__doc__)
    say("checking the disc image")
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    if digest != DISC_SHA256:
        print("This is not the exact image the port was made with (sha256 %s).\n"
              "The 1995 Macintosh 'Kid Pix Studio' disc may still work; other versions will not." % digest)
    if source != here:
        here.parent.mkdir(exist_ok=True)
        shutil.copyfile(source, here)

def get_macrecomp():
    where = ROOT / "tools" / "macrecomp"
    if where.exists():
        return say("macrecomp: already here")
    say("fetching macrecomp")
    run("git", "clone", "-q", MACRECOMP, where)
    run("git", "-C", where, "checkout", "-q", COMMIT)
    run("git", "-C", where, "apply", ROOT / "patches" / "macrecomp.patch")

def venv_python():
    return ROOT / "venv" / "bin" / ("python.exe" if WINDOWS else "python")

def get_python():
    if not venv_python().exists():
        say("setting up Python")
        run(sys.executable, "-m", "venv", *(["--system-site-packages"] if WINDOWS else []), ROOT / "venv")
    run(venv_python(), "-m", "pip", "install", "-q", *PACKAGES)

def main():
    need_tools()
    take_disc(sys.argv[1] if len(sys.argv) > 1 else None)
    get_macrecomp()
    get_python()
    say("translating and building (a few minutes)")
    run("sh", "build.sh", "--lift", *PROGRAMS, cwd=ROOT / "port")
    say("making the app")
    run("sh", "make-app.sh", cwd=ROOT / "port")
    say("done: open '%s'" % (ROOT / ("Kid Pix Studio.lnk" if WINDOWS else "Kid Pix Studio.app")))

if __name__ == "__main__":
    main()
