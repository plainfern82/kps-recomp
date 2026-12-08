# Native macOS port of the 1995 Mac Kid Pix Studio

A static recompilation: the 68k programs on your own disc are translated to C
with [macrecomp](https://github.com/sp00nznet/macrecomp) and linked against a
colour Toolbox layer (`port/src`) over SDL2 and AppKit.

**No game files are here, and none may be added.** You need your own disc.

## Layout expected
    original/studio.iso     your disc image
    tools/macrecomp         macrecomp at 3776a71, with patches/macrecomp.patch applied
    venv                    Python with machfs, macresources and capstone
    port/                   this code

Also: Homebrew `sdl2`, `pkg-config` and `ffmpeg`.

## Build
    cd port
    ./build.sh --lift kidpix studio wackytv slideshow puppets moopies stampimator
    ./make-app.sh           # needs your own work/icon.svg

## Test
    ./check.sh              # Kid Pix, headless
    tests/hops.sh           # switch between programs
    ./monkey.sh 400 405     # random sessions
