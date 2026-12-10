# Notes for AI coding agents (and humans in a hurry)

Read [README.md](README.md) and [CONTRIBUTING.md](CONTRIBUTING.md) first; this file is the short version plus
what is easy to get wrong.

## Hard rules
- **Nothing from the disc goes in the repository**: no disc image, nothing extracted (`work/`), nothing
  translated (`port/gen/`), no built programs, no screenshots of the artwork. `.gitignore` is an allow-list:
  a new tracked file must be named there. Run `python port/check_content.py --staged` before committing.
- **Never say or help find where to get the disc.** Not in code, comments, commits, issues or PRs.
- Keep your own paths, machine names, addresses and credentials out of commits, logs and PR text.
- Work on `dev`; pull requests target `dev`. Never commit to `main`.
- Do not edit lifted output (`port/gen/`): it is regenerated on every build.

## How the pieces fit
- The original 68k programs are lifted to C by [macrecomp](https://github.com/sp00nznet/macrecomp)
  (cloned by `setup.py` at a pinned commit, then `patches/macrecomp.patch` applied). Each program
  (kidpix, studio, wackytv, slideshow, puppets, moopies, stampimator) becomes its own library; one host
  (`kphost`) loads them and the Studio picker switches between them.
- `port/src` is our Toolbox layer over SDL2: QuickDraw (`cqd.c`), events/window (`cplat.c`, `cwindow.c`),
  files and the virtual disc volume (`cfiles.c`), sound (`csound.c`), SANE floating point (`csane.inc`),
  menus and boxes (`cmenu.inc`; native in `cnative.m` on macOS, `win/native.c` on Windows).
- A bug in how 68k is lifted belongs in the lifter, so in `patches/macrecomp.patch`, with a disc-free test in
  `port/tests/test_*.py`. To change it: edit `tools/macrecomp/tools/lift68k.py`, then
  `git -C tools/macrecomp diff > patches/macrecomp.patch`, re-lift every program, and run the tests.
  Fixes worth sending upstream should go as a small branch to macrecomp.
- A missing or wrong Toolbox call goes in `port/src` with a comment saying what the original did. Find
  trap names in `tools/macrecomp/tools/traps.json`.

## Build and test (needs your own disc for anything but the unit tests)
    python3 setup.py /path/to/disc.iso      # first time: fetch, lift, build, make the app
    cd port && ./build.sh                   # rebuild C only (~1 min); --lift re-lifts named programs
    ./venv/bin/python -m unittest discover -s port/tests      # no disc needed
    cd port && KPNATIVE=1 ./check.sh        # plays the real programs headless
    tests/hops.sh; ./monkey.sh 400 405      # program switching; random sessions
Full checks keep a machine busy for minutes; do not run several builds into the same `build/` at once.

## Headless harness
`tests/app.sh PROGRAM NAME "SCRIPT"` runs a program on dummy video/audio and writes `tests/out/NAME.log`.
Script is `TIME COMMAND ...;` with commands `down X Y`, `up`, `move X Y`, `key c`, `chr N`, `keyup X`,
`cmd`, `menu 'Menu>Item'`, `menus x` (dump menus to the log), `shot FILE.ppm`, `quit`. Coordinates are the
game's 640x480 frame. Set `KPSCRIPT2` to script a program the Studio launches. In dummy mode the game draws
its own menu strip; `KPNATIVE=1` enables the native menu logic. Shots are PPM: convert before viewing.

Useful switches: `KPFILES=1` (file lookups), `MRDLG=1` (dialog text), `MRTRAPS=1` (trap histogram),
`MRTRACE=1` (every trap, huge), `MRBRK=<hex addr>` (print args at a function; segment N code is at
`0x30000 + N<<16`), `MRHEAP=1`, `KPMENULOG=1`, `KPSOUNDLOG=1`. `[stub] ...` and `trap $XXXX unimplemented`
lines in a log name what is missing. `MRRET` prints the stack top, not d0, so do not read C-style returns from it.

## Gotchas learned the hard way
- Lifted code and the generic QuickDraw trap range: a trap you add in `cqd.c` must come before the
  generic range check, or it is swallowed.
- Key events carry `char | (Mac virtual key code << 8)`; some programs (Puppets) need the key code and
  key-up events, and only get key-ups when they set `SysEvtMask` bit 4.
- Menu IDs: the MENU resource header ID is authoritative; look up by resource number for GetMenu/SetMenuBar.
- Windows recreates the window per program, so any window setting must survive that (see `plat_handoff`).
- Each Windows test needs an interactive desktop session; DPI scaling makes screenshots larger than the
  window's logical size.
