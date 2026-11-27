# 訳の検査: python tools/check_ja.py T01 [T02 ...]（引数なしで全部）
# translation/work/<組>.tsv と translation/out/<組>.tsv を比べる
import os, re, sys, glob, collections
HERE = os.path.dirname(os.path.abspath(__file__))
T = os.path.join(HERE, '..', 'translation')
OPTIONAL = {'{HE }', '{HIS }', '{HIM }', '{HIM2}', '{MAN }', '{HE}', '{HIS}', '{HIM}'}
ALLOW_ASCII = re.compile(r'LP|SP|TP|SPSC|Alt|F|AI|DDT|HQ|COM|OK|DNA|UFO|CD|NO|II|III|IV|[IVX]+|Kg|kg|g|m|km|x|X')
LIMIT = {'N': 7, 'I': 9, 'W': 10}

def tags(s): return re.findall(r'\{[^}]*\}', s)
def fmts(s): return re.findall(r'%[-0-9.]*l?[a-z]', s)

def load(path):
    d = collections.OrderedDict()
    if not os.path.exists(path): return d
    for l in open(path, encoding='utf-8'):
        l = l.rstrip('\n')
        if not l or l.startswith('#'): continue
        p = l.split('\t')
        d[p[0]] = p
    return d

def encodable(s):
    for ch in s:
        if ord(ch) >= 0x3000 or 0xff00 <= ord(ch) <= 0xffef or ch in '…‥’“”‘':
            continue
        try: ch.encode('cp437')
        except Exception: return ch
    return None

def check(batch):
    src = load(os.path.join(T, 'work', batch + '.tsv'))
    out = load(os.path.join(T, 'out', batch + '.tsv'))
    errs = []
    for k, p in src.items():
        en = p[-1]
        if k not in out: errs.append((k, '訳が無い')); continue
        ja = out[k][-1]
        if not ja.strip(): errs.append((k, '訳が空')); continue
        opt = lambda t: re.fullmatch(r'\{(HE|HIS|HIM|HIM2|MAN)\s*\}', t)
        te = [t for t in tags(en) if not opt(t)]; tj = [t for t in tags(ja) if not opt(t)]
        if te != tj: errs.append((k, '命令が違う %s → %s' % (te, tj)))
        if fmts(en) != fmts(ja): errs.append((k, '書式が違う %s → %s' % (fmts(en), fmts(ja))))
        if en.count('^') != ja.count('^'): errs.append((k, '改行 ^ の数が違う %d → %d' % (en.count('^'), ja.count('^'))))
        body = re.sub(r'\{[^}]*\}|%[-0-9.]*l?[a-z]', '', ja)
        left = [w for w in re.findall(r'[A-Za-z]+', body) if not ALLOW_ASCII.fullmatch(w)]
        if left: errs.append((k, '英字が残っている %s' % left[:5]))
        bad = encodable(ja)
        if bad: errs.append((k, '使えない字 %r' % bad))
        if '「' in ja and ja.count('「') != ja.count('」'): errs.append((k, '「」の数が合わない'))
        lim = LIMIT.get(k[0])
        if lim and len(body) > lim: errs.append((k, '長すぎる（%d 字、%d 字まで）' % (len(body), lim)))
    for k in out:
        if k not in src: errs.append((k, '元に無い id'))
    return errs

if __name__ == '__main__':
    names = sys.argv[1:] or sorted(os.path.basename(p)[:-4] for p in glob.glob(os.path.join(T, 'work', '*.tsv')))
    total = 0
    for b in names:
        e = check(b)
        total += len(e)
        for k, m in e: print('%s\t%s\t%s' % (b, k, m))
    print('問題 %d 件' % total)
