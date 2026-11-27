# game.gog (MODE2/2352) の ISO9660 を orig/cd へ展開する
import os, struct, sys
SRC = sys.argv[1]; OUT = sys.argv[2]
f = open(SRC, 'rb')
def sec(n, cnt=1):
    out = b''
    for i in range(cnt):
        f.seek((n + i) * 2352 + 24); out += f.read(2048)
    return out
pvd = sec(16)
root = pvd[156:156 + 34]
def walk(lba, size, path):
    data = sec(lba, (size + 2047) // 2048)
    p = 0
    while p < len(data):
        l = data[p]
        if l == 0:
            p = (p // 2048 + 1) * 2048; continue
        rec = data[p:p + l]
        elba = struct.unpack_from('<I', rec, 2)[0]; esz = struct.unpack_from('<I', rec, 10)[0]
        flags = rec[25]; nl = rec[32]; name = rec[33:33 + nl]
        p += l
        if name in (b'\x00', b'\x01'): continue
        nm = name.decode('ascii').split(';')[0]
        full = os.path.join(path, nm)
        if flags & 2:
            os.makedirs(full, exist_ok=True); walk(elba, esz, full)
        else:
            with open(full, 'wb') as o:
                o.write(sec(elba, (esz + 2047) // 2048)[:esz])
            print(full[len(OUT):], esz)
lba = struct.unpack_from('<I', root, 2)[0]; sz = struct.unpack_from('<I', root, 10)[0]
walk(lba, sz, OUT)
