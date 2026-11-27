import struct
def read_xld(path):
    d = open(path, 'rb').read()
    assert d[:6] == b'XLD0I\x00', path
    n = struct.unpack_from('<H', d, 6)[0]
    sizes = struct.unpack_from('<%dI' % n, d, 8)
    p = 8 + 4 * n; out = []
    for s in sizes:
        out.append(d[p:p + s]); p += s
    return out
def write_xld(items):
    h = b'XLD0I\x00' + struct.pack('<H', len(items)) + b''.join(struct.pack('<I', len(x)) for x in items)
    return h + b''.join(items)
def read_strtab(b):
    if len(b) < 2: return []
    n = struct.unpack_from('<H', b, 0)[0]
    lens = struct.unpack_from('<%dH' % n, b, 2)
    p = 2 + 2 * n; out = []
    for l in lens:
        out.append(b[p:p + l]); p += l
    return out
def write_strtab(strs):
    return struct.pack('<H', len(strs)) + b''.join(struct.pack('<H', len(s)) for s in strs) + b''.join(strs)
