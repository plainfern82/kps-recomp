<!--
Target branch: dev. Rules: CONTRIBUTING.md. Write each section in your own words about this diff; delete the rows
that do not apply. Never attach disc files, extracted data or lifted code.
-->

## Problem

<!-- What the player sees, or what is wrong in the code. -->

## Change

<!-- What the diff does and why this way. -->

## Where it reproduces

<!-- Mac or Windows, version, which program (Kid Pix, Moopies, ...). -->

## Proof

<!-- Before and after: a screenshot, a log line, a test that failed and now passes. -->

## Checks run

<!-- The rows of CONTRIBUTING.md "Checks by what you changed" that match, each with its result. -->

- [ ] `python port/check_content.py --staged`
- [ ] `python -m unittest discover -s port/tests -p 'test_*.py'`
- [ ] `KPNATIVE=1 ./check.sh` (14 of 14), `tests/hops.sh`, `./monkey.sh 400 405`

## Not run

<!-- Anything you could not test (the other OS, a program), so it is not assumed to work. -->
