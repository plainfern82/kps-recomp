"""movies.py - make the disc's QuickTime movies playable by ffmpeg.

Classic Mac movies keep the samples in the data fork and the 'moov' atom in the
resource fork. Writes work/movies/<id>.mov (data + moov) for each, from the forks
already extracted. Run from port/:  python3 src/movies.py
"""
import os, shutil, struct, sys

def moov_resource(rsrc):
    data_off, map_off = struct.unpack('>II', rsrc[:8])
    types = map_off + struct.unpack('>H', rsrc[map_off + 24:map_off + 26])[0]
    for t in range(struct.unpack('>H', rsrc[types:types + 2])[0] + 1):
        entry = types + 2 + 8 * t
        if rsrc[entry:entry + 4] != b'moov':
            continue
        refs = types + struct.unpack('>H', rsrc[entry + 6:entry + 8])[0]
        off = data_off + (struct.unpack('>I', rsrc[refs + 4:refs + 8])[0] & 0xFFFFFF)
        n = struct.unpack('>I', rsrc[off:off + 4])[0]
        return rsrc[off + 4:off + 4 + n]
    return None

def shift_chunks(moov, by):
    """Add `by` to every chunk offset (stco) in a moov atom, and mark the data as
    being in this file: some of these still name the author's own working file."""
    out = bytearray(moov)
    def walk(start, end):
        p = start
        while p + 8 <= end:
            size = struct.unpack('>I', out[p:p + 4])[0]
            kind = bytes(out[p + 4:p + 8])
            if size < 8 or p + size > end:
                return
            if kind in (b'moov', b'trak', b'mdia', b'minf', b'stbl', b'dinf'):
                walk(p + 8, p + size)
            elif kind == b'dref':
                e = p + 16
                for _ in range(struct.unpack('>I', out[p + 12:p + 16])[0]):
                    out[e + 4:e + 8] = b'url '                        # ffmpeg follows any alias
                    out[e + 11] |= 1                                  # self-contained
                    e += struct.unpack('>I', out[e:e + 4])[0]
            elif kind == b'stco':
                for i in range(struct.unpack('>I', out[p + 12:p + 16])[0]):
                    at = p + 16 + 4 * i
                    out[at:at + 4] = struct.pack('>I', struct.unpack('>I', out[at:at + 4])[0] + by)
            p += size
    walk(0, len(out))
    return bytes(out)

def flatten(data, moov):
    if data[:8] == b'\0\0\0\0mdat':                       # "to the end of the file": give it a size
        return struct.pack('>I', len(data)) + data[4:] + moov
    if data[4:8] == b'mdat':
        return data + moov
    # bare samples with no atom around them: wrap them, and move the index along
    return struct.pack('>I', len(data) + 8) + b'mdat' + data + shift_chunks(moov, 8)

def main():
    os.makedirs('work/movies', exist_ok=True)
    made = 0
    for line in open('work/forks/manifest.tsv', 'rb').read().split(b'\n'):
        f = line.split(b'\t')
        if len(f) < 7 or f[2] != b'MooV':
            continue
        i = f[0].decode()
        out = 'work/movies/%s.mov' % i
        if os.path.lexists(out):
            os.remove(out)
        rsrc = open('work/forks/%s.rsrc' % i, 'rb').read()
        moov = moov_resource(rsrc) if len(rsrc) > 16 else None
        if moov is None:                                   # already self-contained
            if sys.platform == 'win32':                    # native programs cannot follow its soft links
                try:
                    os.link('work/forks/%s.data' % i, out)
                except OSError:
                    shutil.copyfile('work/forks/%s.data' % i, out)
            else:
                os.symlink('../forks/%s.data' % i, out)
        else:
            with open(out, 'wb') as f_:
                f_.write(flatten(open('work/forks/%s.data' % i, 'rb').read(), moov))
        made += 1
    print('%d movies' % made)

if __name__ == '__main__':
    main()
