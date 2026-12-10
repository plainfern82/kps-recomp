"""icon.py - the app icon, made on your machine from the icon on your disc
(work/icon.ico on Windows).
Writes work/icon.svg: the 32x32 original, kept crisp, on a rounded tile.
Run from port/:  python3 src/icon.py
"""
res = 'work/apps/studio/rsrc/'
levels = [255, 204, 153, 102, 51, 0]                 # the Mac's 256-colour system table
colours = [(levels[i // 36], levels[i // 6 % 6], levels[i % 6]) for i in range(215)]
ramp = [238, 221, 187, 170, 136, 119, 85, 68, 34, 17]
colours += [(v, 0, 0) for v in ramp] + [(0, v, 0) for v in ramp] + [(0, 0, v) for v in ramp]
colours += [(v, v, v) for v in ramp] + [(0, 0, 0)]

pixels = open(res + 'icl8_128.bin', 'rb').read()
mask = open(res + 'ICN#_128.bin', 'rb').read()[128:256]
dots = ''.join('<rect x="%d" y="%d" width="1.04" height="1.04" fill="#%02x%02x%02x"/>'
               % ((x, y) + colours[pixels[y * 32 + x]])
               for y in range(32) for x in range(32) if mask[y * 4 + x // 8] & (0x80 >> x % 8))
import struct, sys, zlib

def png(size):
    """The icon on its tile as a PNG, for the Windows .ico (hard pixels, no smoothing)."""
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    rows = b''
    for y in range(size):
        rows += b'\0'
        for x in range(size):
            sx, sy = x * 32 // size, y * 32 // size
            on = mask[sy * 4 + sx // 8] & (0x80 >> sx % 8)
            rows += bytes(colours[pixels[sy * 32 + sx]]) + b'\xff' if on else b'\0\0\0\0'
    head = struct.pack('>IIBBBBB', size, size, 8, 6, 0, 0, 0)
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', head) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b'')

if sys.platform == 'win32':
    import os, shutil, subprocess
    sizes = [16, 32, 48, 64, 128, 256]
    images = None
    if os.path.exists('work/icon.svg') and shutil.which('rsvg-convert'):
        # the Mac's icon (work/icon.svg), so both builds look alike
        try:
            images = [subprocess.run(['rsvg-convert', '-w', str(s), '-h', str(s), 'work/icon.svg'],
                                     check=True, stdout=subprocess.PIPE).stdout for s in sizes]
        except Exception:
            images = None
    if images is None:
        images = [png(s) for s in sizes]
    at = 6 + 16 * len(sizes)
    out = struct.pack('<HHH', 0, 1, len(sizes))
    for s, image in zip(sizes, images):
        out += struct.pack('<BBBBHHII', s % 256, s % 256, 0, 0, 1, 32, len(image), at)
        at += len(image)
    open('work/icon.ico', 'wb').write(out + b''.join(images))
    sys.exit()

open('work/icon.svg', 'w').write(
    '<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024">'
    '<rect x="100" y="100" width="824" height="824" rx="186" fill="#99ee11"/>'
    '<g transform="translate(192 192) scale(20)">%s</g></svg>\n' % dots)
