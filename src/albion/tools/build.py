# 訳（translation/out・fix）から日本語のファイルを組み立てて dll/albjp.bin を作る
#   python tools/build.py
import os, sys, re, glob, struct, collections
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from xld import *
from jpenc import Enc
import mkblob
JP = os.path.join(HERE, '..'); T = os.path.join(JP, 'translation'); X = os.path.join(JP, 'orig/cd/ALBION/XLDLIBS')
BS = chr(92)

def unesc(s):
    out = []; i = 0
    while i < len(s):
        if s[i] == BS and i + 1 < len(s):
            c = s[i + 1]; out.append({'n': '\n', 't': '\t', 'r': '\r', BS: BS}.get(c, BS + c)); i += 2
        else: out.append(s[i]); i += 1
    return ''.join(out)

def load_tr():
    tr = {}
    files = sorted(glob.glob(os.path.join(T, 'out', '*.tsv'))) + sorted(glob.glob(os.path.join(T, 'fix', '*.tsv')))
    for p in files:
        for l in open(p, encoding='utf-8'):
            l = l.rstrip('\n')
            if not l or l.startswith('#') or '\t' not in l: continue
            k, v = l.split('\t', 1)
            v = v.split('\t')[-1]
            if v.strip(): tr[k] = unesc(v)
    return tr

def rows(name): return [l.rstrip('\n').split('\t') for l in open(os.path.join(T, 'en', name), encoding='utf-8')]

def main(test=False):
    tr = load_tr()
    e = Enc()
    stat = collections.Counter()
    # 単語（会話の話題）: 英語（大文字小文字を問わない）→ 日本語
    wmap = {}
    for r in rows('words.tsv'):
        en = unesc(r[1]); ja = tr.get('W' + r[0])
        if ja: wmap.setdefault(en.lower(), ja)
    for r in rows('words.tsv'):   # 同じ英語の別の番号にも同じ訳
        en = unesc(r[1])
        if 'W' + r[0] not in tr and en.lower() in wmap: tr['W' + r[0]] = wmap[en.lower()]
    def word_tag(m):
        w = m.group(1); ja = wmap.get(w.lower())
        if ja is None: stat['単語の訳なし'] += 1; return m.group(0)
        return '{WORD' + ja + '}'
    def enc_text(s, breaks=True):
        s = re.sub(r'\{WORD([^}]*)\}', word_tag, s)
        # 命令の中（{WORD…} の日本語）は折り返しの印を入れない
        out = b''; pos = 0
        for m in re.finditer(r'\{[^}]*\}', s):
            out += e.encode(s[pos:m.start()], breaks) + e.encode(m.group(0), False); pos = m.end()
        return out + e.encode(s[pos:], breaks)
    files = []
    # 本文
    uid = {}
    for r in rows('text.tsv'): uid[unesc(r[3])] = r[0]
    from extract import TEXTFILES
    for nm in TEXTFILES:
        items = read_xld(os.path.join(X, 'ENGLISH', nm + '.XLD'))
        out = []
        for x in items:
            strs = read_strtab(x)
            if not strs: out.append(x); continue
            ns = []
            for s in strs:
                en = s.rstrip(b'\0').decode('cp437')
                k = uid.get(en)
                ja = tr.get(k) if k else None
                if k: stat['本文 訳あり' if ja else '本文 訳なし'] += 1
                ns.append(enc_text(ja if ja else en) + b'\0')
            out.append(write_strtab(ns))
        files.append(('XLDLIBS' + BS + 'ENGLISH' + BS + nm + '.XLD', write_xld(out)))
    # システムの文
    lines = [b'\tALBION System texts (JAPANESE)', b'']
    for r in rows('sys.tsv'):
        en = unesc(r[1]); ja = tr.get('S' + r[0])
        if en.strip(): stat['システム 訳あり' if ja else 'システム 訳なし'] += 1
        lines.append(b'[' + r[0].encode() + b':' + enc_text(ja if ja else en) + b']')
    files.append(('XLDLIBS' + BS + 'ENGLISH' + BS + 'SYSTEXTS', b'\r\n'.join(lines) + b'\r\n'))
    # 単語表
    wl = read_xld(os.path.join(X, 'ENGLISH', 'WORDLIS0.XLD'))
    wl = [bytearray(len(b)) for b in wl]
    for r in rows('words.tsv'):
        n = int(r[0]); ja = tr.get('W' + r[0]); en = unesc(r[1])
        b = e.encode(ja, False) if ja else en.encode('cp437')
        if len(b) > 20: print('単語が長い', r[0], ja); b = b[:20]
        wl[n // 1500][(n % 1500) * 21:(n % 1500) * 21 + len(b)] = b
    files.append(('XLDLIBS' + BS + 'ENGLISH' + BS + 'WORDLIS0.XLD', write_xld([bytes(b) for b in wl])))
    # 品物の名前（3 か国語の欄すべてに日本語）
    d = open(os.path.join(X, 'ITEMNAME.DAT'), 'rb').read()
    im = bytearray(len(d))
    for r in rows('items.tsv'):
        k = int(r[0]); ja = tr.get('I' + r[0]); en = unesc(r[1])
        b = e.encode(ja, False) if ja else en.encode('cp437')
        if len(b) > 19: print('品物の名前が長い', k, ja); b = b[:19]
        for slot in range(3): im[k * 60 + slot * 20:k * 60 + slot * 20 + len(b)] = b
    files.append(('XLDLIBS' + BS + 'ITEMNAME.DAT', bytes(im)))
    # 名前（人物・怪物）: 3 か国語の欄すべてに日本語
    ptch = []; npairs = {}
    for r in rows('names.tsv'):
        ja = tr.get('N' + r[0])
        if ja: tr.setdefault('NAME:' + unesc(r[1] or r[2]), ja)
    for fn in sorted(glob.glob(os.path.join(X, 'INITIAL', '*CHAR*.XLD'))) + [os.path.join(X, 'MONCHAR0.XLD')]:
        base = os.path.basename(fn)
        raw = open(fn, 'rb').read()
        n = struct.unpack_from('<H', raw, 6)[0]; sizes = struct.unpack_from('<%dI' % n, raw, 8)
        off = 8 + 4 * n; ents = []
        for k, sz in enumerate(sizes):
            if sz >= 0x142:
                ja = tr.get('N%s:%d' % (base, k))
                if ja is None:   # 同じ名前の別の項目の訳
                    en = raw[off + 0x122:off + 0x132].split(b'\0')[0].decode('cp437').strip() or raw[off + 0x112:off + 0x122].split(b'\0')[0].decode('cp437').strip()
                    ja = tr.get('NAME:' + en)
                if ja:
                    b = e.encode(ja, False)
                    if len(b) > 15: print('名前が長い', base, k, ja); b = b[:15]
                    ents.append((off + 0x112, (b.ljust(16, b'\0')) * 3)); stat['名前'] += 1
                    o48 = raw[off + 0x112:off + 0x142]
                    if 'PRTCHAR' in base or 'NPCCHAR' in base: npairs.setdefault(o48, (b.ljust(16, b'\0')) * 3)
            off += sz
        sub = 'XLDLIBS' + BS + ('INITIAL' + BS if 'INITIAL' in fn else '') + base
        if ents: ptch.append((sub, ents))
    e.save()
    mkblob.build(files, os.path.join(JP, 'dll', 'albjp.bin'), ptch, sorted(npairs.items()))
    for k, v in sorted(stat.items()): print(k, v)

if __name__ == '__main__':
    main()
