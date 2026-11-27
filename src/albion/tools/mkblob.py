# DLL に埋め込むデータ（dll/albjp.bin）: 字形 GL08（美咲 8x8）・GL16（東雲 16）と差し出すファイル FILE
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from jpenc import load_cmap
JP = os.path.join(HERE, '..')
def load_bdf(path):
    g = {}; fbb = None; cur = None; bm = None
    for l in open(path, encoding='latin1'):
        l = l.rstrip('\n')
        if l.startswith('FONTBOUNDINGBOX'): fbb = list(map(int, l.split()[1:]))
        elif l.startswith('ENCODING'): cur = int(l.split()[1])
        elif l.startswith('BBX'): bbx = list(map(int, l.split()[1:]))
        elif l == 'BITMAP': bm = []
        elif l == 'ENDCHAR': g[cur] = (bbx, bm); bm = None
        elif bm is not None: bm.append(l.strip())
    return g, fbb
def rows(entry, fbb, size, bits):
    (w, h, ox, oy), bm = entry
    out = [0] * size
    top = (fbb[1] + fbb[3]) - (h + oy)
    for r, hx in enumerate(bm):
        v = int(hx, 16); nb = len(hx) * 4; y = top + r
        if 0 <= y < size: out[y] = ((v << bits) >> nb >> max(ox, 0)) & ((1 << bits) - 1)
    return out
def build(files, out, ptch=(), names=()):
    chars = load_cmap()
    m, mf = load_bdf(os.path.join(JP, 'font', 'misaki_gothic_2nd.bdf'))
    s, sf = load_bdf(os.path.join(JP, 'font', 'shnmk16.bdf'))
    g8 = bytearray(); g16 = bytearray(); miss = []
    for ch in chars:
        e = m.get(ord(ch))
        if not e: miss.append(ch)
        g8 += bytes(rows(e, mf, 8, 8) if e else [0] * 8)
        try:
            j = ch.encode('euc_jp'); code = ((j[0] - 0x80) << 8) | (j[1] - 0x80)
            e = s.get(code)
        except Exception: e = None
        g16 += struct.pack('<16H', *(rows(e, sf, 16, 16) if e else [0] * 16))
    if miss: print('美咲に無い字:', ''.join(miss))
    secs = [(b'GL08', bytes(g8)), (b'GL16', bytes(g16))]
    fb = bytearray()
    for name, data in files:
        nm = name.upper().encode('ascii'); assert len(nm) < 32
        fb += nm.ljust(32, b'\0') + struct.pack('<I', len(data)) + data + b'\0' * ((-len(data)) % 4)
    secs.append((b'FILE', bytes(fb)))
    pb = bytearray()
    for name, ents in ptch:
        nm = name.upper().encode('ascii'); assert len(nm) < 32
        pb += nm.ljust(32, b'\0') + struct.pack('<I', len(ents))
        for off, data in ents:
            pb += struct.pack('<II', off, len(data)) + data + b'\0' * ((-len(data)) % 4)
    if pb: secs.append((b'PTCH', bytes(pb)))
    # 名前の対: [元の 3 欄 48][日本語の 3 欄 48]（セーブの読み書きで入れ替える）
    if names: secs.append((b'NAME', b''.join(o + j for o, j in names)))
    blob = bytearray(b'ALJP' + struct.pack('<I', len(secs)))
    for tag, d in secs:
        blob += tag + struct.pack('<I', len(d)) + d + b'\0' * ((-len(d)) % 4)
    open(out, 'wb').write(blob)
    print(out, len(blob), 'bytes, chars', len(chars), 'files', len(files))
