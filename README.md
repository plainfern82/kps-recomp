# The 1995 Mac Kid Pix Studio, native on macOS and Windows

A static recompilation: the 68k programs on your own disc are translated to C
with [macrecomp](https://github.com/sp00nznet/macrecomp) and linked against a
colour Toolbox layer (`port/src`) over SDL2, with AppKit or Win32 menus and boxes.

**No game files are here, and none may be added.** You need your own disc.

**We give no instructions on how to obtain one.** This project does not say where to find the disc or a copy of
it, does not link to one, and will not answer questions about it. If you do not already have the disc, this
project is not for you.

## Build on macOS
You need a Mac with Apple Silicon, the command line tools, and Homebrew's `sdl2`,
`pkg-config` and `ffmpeg`. Then, with your own disc image:

    python3 setup.py /path/to/disc.iso

It checks the image, fetches macrecomp (and applies `patches/macrecomp.patch`),
translates the programs, builds them and makes `Kid Pix Studio.app` here. Your
pictures are saved in `Saved/`.

## Build on Windows 11
Install [MSYS2](https://www.msys2.org), open its **CLANG64** window, and:

    pacman -S git diffutils perl mingw-w64-clang-x86_64-{clang,lld,pkgconf,SDL2,ffmpeg,python,python-pip,python-capstone}
    python setup.py /c/path/to/disc.iso

This makes a `Kid Pix Studio` shortcut here. Ctrl does what Command did.

## Platforms
macOS and Windows 11. **Linux is planned.** It needs a Linux version of the system font and of the menus and boxes (the
parts that are native on the other two); the rest is portable. Help welcome.

## Licence
MIT, see [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md). The licence covers this code only, not the disc.

## Contributing
Work lands on `dev`; `main` moves only when `dev` has passed CI and the checks by hand. See
[CONTRIBUTING.md](CONTRIBUTING.md) for what to run, and [docs/bringup.md](docs/bringup.md) for the problems
already met and solved.

## What is not in this repository
No disc, no file from it, nothing extracted from it and nothing translated from it: the build makes
those on your machine from your own disc. `port/check_content.py` refuses such files (disc images,
Mac resource forks, movies, pictures, sounds, built programs, the converter's output) and runs on every
push and pull request, and as a local pre-commit check. Please run `python port/check_content.py --staged`
before you commit.

## Test
    ./check.sh              # Kid Pix, headless
    tests/hops.sh           # switch between programs
    ./monkey.sh 400 405     # random sessions
