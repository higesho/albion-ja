# 日本語 → ゲームの 2 バイト（前 0x80-0xAF、後 0xB0-0xFF）。字の番号は translation/cmap.tsv に固定
import os
HERE = os.path.dirname(os.path.abspath(__file__))
CMAP = os.path.join(HERE, '..', 'translation', 'cmap.tsv')
BRK = 0x01   # 幅 0 の「ここで折り返してよい」印
NO_START = set('、。，．・：；？！ー－」』）〕］｝〉》…‥ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ々〜～’”゛゜')
NO_END = set('「『（〔［｛〈《‘“')
MAXCH = 48 * 80

def load_cmap():
    if not os.path.exists(CMAP): return []
    return [l.rstrip('\n') for l in open(CMAP, encoding='utf-8') if l.rstrip('\n')]

class Enc:
    def __init__(self):
        self.chars = load_cmap()
        self.idx = {c: i for i, c in enumerate(self.chars)}
        self.added = False
    def code(self, ch):
        i = self.idx.get(ch)
        if i is None:
            i = len(self.chars)
            if i >= MAXCH: raise ValueError('字が多すぎる')
            self.chars.append(ch); self.idx[ch] = i; self.added = True
        return bytes([0x80 + i // 80, 0xB0 + i % 80])
    def save(self):
        if self.added:
            os.makedirs(os.path.dirname(CMAP), exist_ok=True)
            open(CMAP, 'w', encoding='utf-8').write('\n'.join(self.chars) + '\n')
    @staticmethod
    def is_wide(ch):
        return ord(ch) >= 0x3000 or 0xff00 <= ord(ch) <= 0xffef or ch in '…‥―〜’“”‘'
    def encode(self, s, breaks=True):
        out = bytearray(); prev = None
        for ch in s:
            w = self.is_wide(ch)
            if breaks and w and prev is not None and self.is_wide(prev) and ch not in NO_START and prev not in NO_END:
                out.append(BRK)
            if w: out += self.code(ch)
            else:
                b = ch.encode('cp437')
                out += b
            prev = ch
        return bytes(out)
