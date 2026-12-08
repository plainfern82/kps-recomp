# montage.py OUT.png COLS a.ppm b.ppm ...  - half-size grid, in argument order
import sys, struct, zlib
def load(p):
    d = open(p, 'rb').read(); return d[d.index(b'255\n') + 4:]
def ch(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
out, cols, files = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
W, H, G = 320, 240, 6
rows = []
for r in range(0, len(files), cols):
    imgs = []
    for f in files[r:r + cols]:
        try:
            d = load(f)
            imgs.append([b''.join(d[(y*2*640 + x*2)*3:(y*2*640 + x*2)*3 + 3] for x in range(W)) for y in range(H)])
        except Exception:
            imgs.append([b'\x80\x00\x00' * W] * H)
    while len(imgs) < cols: imgs.append([b'\xff\x00\xff' * W] * H)
    for y in range(H): rows.append(b'\0' + (b'\xff\x00\xff' * G).join(i[y] for i in imgs))
    rows += [b'\0' + b'\xff\x00\xff' * (W*cols + G*(cols-1))] * G
open(out, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', W*cols + G*(cols-1), len(rows), 8, 2, 0, 0, 0))
                      + ch(b'IDAT', zlib.compress(b''.join(rows))) + ch(b'IEND', b''))
