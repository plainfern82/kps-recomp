"""icon.py - the app icon, made on your machine from the icon on your disc.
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
open('work/icon.svg', 'w').write(
    '<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024">'
    '<rect x="100" y="100" width="824" height="824" rx="186" fill="#99ee11"/>'
    '<g transform="translate(192 192) scale(20)">%s</g></svg>\n' % dots)
