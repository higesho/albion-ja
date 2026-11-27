# 英文を抜き出して translation/en/ に置く
#   text.tsv  : イベント文・マップ文（重複を除いた文。id, 最初の場所, 回数, 英文）
#   sys.tsv   : SYSTEXTS（番号, 英文, 見出し）
#   words.tsv : 単語表（番号, 英文）
#   items.tsv : 品物の名前（番号, 英文）
#   names.tsv : 人物・怪物の名前（ファイル:番号, 英文）
import os, sys, re, glob, collections
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from xld import *
JP = os.path.join(HERE, '..'); X = os.path.join(JP, 'orig/cd/ALBION/XLDLIBS')
OUT = os.path.join(JP, 'translation/en'); os.makedirs(OUT, exist_ok=True)
BS = chr(92)
def esc(s): return s.replace(BS, BS + BS).replace('\t', BS + 't').replace('\n', BS + 'n').replace('\r', BS + 'r')
def dec(b): return b.decode('cp437')
SKIP = re.compile(r'^\s*(place ?holder|places? for further|place holder for further)', re.I)
TEXTFILES = ['EVNTTXT0', 'EVNTTXT1', 'EVNTTXT2', 'EVNTTXT3', 'EVNTTXT9', 'MAPTEXT1', 'MAPTEXT2', 'MAPTEXT3']
def text_items():
    """(ファイル名, 項目, 番号, 英文) を決まった順で"""
    for nm in TEXTFILES:
        for i, x in enumerate(read_xld(os.path.join(X, 'ENGLISH', nm + '.XLD'))):
            for j, s in enumerate(read_strtab(x)):
                yield nm, i, j, dec(s.rstrip(b'\0'))
def main():
    uniq = collections.OrderedDict(); cnt = collections.Counter()
    for nm, i, j, t in text_items():
        if not t.strip() or SKIP.match(t): continue
        if t not in uniq: uniq[t] = '%s:%02d:%03d' % (nm, i, j)
        cnt[t] += 1
    with open(os.path.join(OUT, 'text.tsv'), 'w', encoding='utf-8') as f:
        for k, (t, loc) in enumerate(uniq.items()):
            f.write('T%05d\t%s\t%d\t%s\n' % (k + 1, loc, cnt[t], esc(t)))
    print('text', len(uniq), 'words', sum(len(re.sub(r'\{[^}]*\}', '', t).split()) for t in uniq))
    # SYSTEXTS
    src = dec(open(os.path.join(X, 'ENGLISH', 'SYSTEXTS'), 'rb').read())
    head = ''; rows = []
    for line in src.split('\r\n'):
        m = re.match(r'\[(\d{4}):(.*)\]\s*$', line)
        if m: rows.append((m.group(1), m.group(2), head))
        elif line.strip().startswith('***'): head = line.strip().strip('*').strip()
    with open(os.path.join(OUT, 'sys.tsv'), 'w', encoding='utf-8') as f:
        for n, t, h in rows: f.write('%s\t%s\t%s\n' % (n, esc(t), h))
    print('sys', len(rows))
    # 単語
    w = read_xld(os.path.join(X, 'ENGLISH', 'WORDLIS0.XLD'))
    n = 0
    with open(os.path.join(OUT, 'words.tsv'), 'w', encoding='utf-8') as f:
        for k, b in enumerate(w):
            for i in range(0, len(b), 21):
                s = b[i:i + 21].split(b'\0')[0]
                if s: f.write('%d\t%s\n' % (k * 1500 + i // 21, esc(dec(s)))); n += 1
    print('words', n)
    # 品物
    d = open(os.path.join(X, 'ITEMNAME.DAT'), 'rb').read()
    with open(os.path.join(OUT, 'items.tsv'), 'w', encoding='utf-8') as f:
        for k in range(len(d) // 60):
            f.write('%d\t%s\t%s\n' % (k, esc(dec(d[k * 60 + 20:k * 60 + 40].split(b'\0')[0])), esc(dec(d[k * 60:k * 60 + 20].split(b'\0')[0]))))
    # 名前
    n = 0
    with open(os.path.join(OUT, 'names.tsv'), 'w', encoding='utf-8') as f:
        for fn in sorted(glob.glob(os.path.join(X, 'INITIAL', '*CHAR*.XLD'))) + [os.path.join(X, 'MONCHAR0.XLD')]:
            base = os.path.basename(fn)
            for k, x in enumerate(read_xld(fn)):
                if len(x) < 0x142: continue
                en = dec(x[0x122:0x132].split(b'\0')[0]).strip()
                de = dec(x[0x112:0x122].split(b'\0')[0]).strip()
                if en or de: f.write('%s:%d\t%s\t%s\n' % (base, k, esc(en), esc(de))); n += 1
    print('names', n)
if __name__ == "__main__":
    main()
