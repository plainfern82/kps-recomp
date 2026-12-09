# Native macOS port of the 1995 Mac Kid Pix Studio

A static recompilation: the 68k programs on your own disc are translated to C
with [macrecomp](https://github.com/sp00nznet/macrecomp) and linked against a
colour Toolbox layer (`port/src`) over SDL2 and AppKit.

**No game files are here, and none may be added.** You need your own disc.

## Build
You need a Mac with Apple Silicon, the command line tools, and Homebrew's `sdl2`,
`pkg-config` and `ffmpeg`. Then, with your own disc image:

    python3 setup.py /path/to/disc.iso

It checks the image, fetches macrecomp (and applies `patches/macrecomp.patch`),
translates the programs, builds them and makes `Kid Pix Studio.app` here. Your
pictures are saved in `Saved/`.

## Test
    ./check.sh              # Kid Pix, headless
    tests/hops.sh           # switch between programs
    ./monkey.sh 400 405     # random sessions
