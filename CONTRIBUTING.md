# Contributing

Issues and pull requests are welcome.

## The one rule

**Nothing from the disc goes in the repository.** No disc image, no file from it, nothing extracted from it
(`work/`), nothing translated from it (`port/gen/`), no built program, no screenshots that are a copy of its
artwork beyond what a bug report needs. The tool ships; its output is made on each person's machine from their
own disc. `.gitignore` is an allow-list (everything is ignored unless named), and `port/check_content.py`
refuses the rest in CI, in history and before each commit.

**No help finding the disc.** Do not ask here where to get it, and do not offer, link or describe a place to get
it or anything from it, in an issue, a pull request, a comment or a commit. Such posts are removed, and repeating
it gets you blocked. Questions about building from a disc you already own are welcome.

## Branches

- **`dev`** is where work lands. Open pull requests against it, one topic each.
- **`main`** moves only by merging `dev` once CI is green and the checks below have been run on a real disc.
  Nothing is committed to it directly.

## Before a pull request

1. `python port/check_content.py --staged` and `python -m unittest discover -s port/tests -p 'test_*.py'`
   (no disc needed; CI runs both, and the content check over all history).
2. Run what matches your change, from the table below, on your own disc. Say which you ran and what you did not
   (for example "Windows not run").
3. A new behaviour comes with a case: a check in `port/check.sh` when it needs the disc, a `test_*.py` when it
   does not.

### Checks by what you changed

| You changed | Run |
|---|---|
| The converter (`patches/macrecomp.patch`, anything lifting 68k code) | `./build.sh --lift` for all seven programs (no errors), the unit tests, then everything in the next row |
| The Toolbox layer (`port/src/*.c`, `*.inc`) | `./build.sh`, `KPNATIVE=1 ./check.sh` (all 14), `tests/hops.sh`, `./monkey.sh 400 405` |
| Menus, dialogs, printing (`cnative.m`, `win/native.c`) | the above, then by hand on that system: menus, Open, Save, Print, quit with an unsaved picture |
| Windows-only code (`port/src/win/`, `_WIN32` branches) | the above on Windows 11 (MSYS2 CLANG64), and say so if you could not |
| `setup.py`, `build.sh`, `make-app.sh` | `python setup.py disc.iso` in an empty folder, both systems if you touched shared steps |

`./check.sh` plays the real programs headless and looks at their output, so run it on the Mac or the PC you
changed, not only the one you have.

## Where a fix belongs

- A bug in how 68k code is lifted belongs in `patches/macrecomp.patch` (and is worth sending to
  [macrecomp](https://github.com/sp00nznet/macrecomp)), with a test in `port/tests/` that needs no disc.
- A missing Toolbox call or wrong behaviour belongs in `port/src/` with a comment saying what the original did.
- A program-specific fix is found by what the code does (a trap, an address in its own segment), with a
  comment that says what it fixes and why. Do not edit lifted output: it is thrown away on every build.
- A wall you got past goes in `docs/bringup.md`: what it looked like, what it was, what moved it.

## Style

- Commit titles are plain sentences saying what changed ("Fix switch tables read as code").
- Keep your own paths, machine names and addresses out of commits and logs you attach.
