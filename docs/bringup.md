# Bring-up notes

Walls we hit, what they looked like, what they were and what moved them. Newest last.

**Quitting Kid Pix looped back to Kid Pix.** The launcher matched program names by prefix, so "Kid Pix Studio"
started "Kid Pix". Match the whole name (the Studio's own name carries a trailing "tm" byte).

**Crash after switching programs.** Each program is its own library, unloaded when you leave it. The system font and
the native menus held pointers into the unloaded one. Anything Objective-C or with static strings must live in the
host (`host.c`, `cnative.m`, `csysfont.c`), never in a program library.

**Stack overflow in Moopies.** A loop that crosses lifted functions recursed once per trip. `m68k_jump` must be a
tail call (`musttail`) so the host stack does not grow.

**Click and drag did nothing in Moopies and Stampimator.** Mac Pascal passes a Point by value, as 4 bytes. Our
`EqualPt` treated it as a pointer.

**Digital Puppets froze, then (after a fix) asked for the CD.** Two separate faults.
- The converter decoded a switch table as instructions. The first case after the table was swallowed, junk text
  earlier in the code produced fake function starts inside the table, and a jump landed on a byte that no
  function owned. Tables of the form `move.w T(pc,Dn.w),Dn` / `jmp B(pc,Dn.w)` are now found from the bytes and
  treated as data (`port/tests/test_lift_switch.py`).
- The program walks the mounted-volume list (low memory `VCBQHdr`) for the CD before it will read its library. We
  had none. `main.c` now puts one entry in it.

**Movies looked 16-bit.** Frames were reduced to the 256-colour screen palette. They are now kept in full colour for
the screen; only a frame pasted into a picture is reduced (with dithering), because the paint canvas is 256 colours.

**Windows.**
- Renaming onto an existing file fails; use `MoveFileEx` with replace (`win/compat.h`).
- There is no `d_type` and no `..namedfork/rsrc`; use `stat` and the `:rsrc` stream.
- Native programs cannot follow MSYS2's soft links; use hard links.
- MSYS2 rewrites arguments that look like paths: set `MSYS2_ARG_CONV_EXCL=/Source`.
- Menus are drawn light whatever the system setting; `win/native.c` paints the bar itself.
