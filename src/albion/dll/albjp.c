/*
 * Albion 日本語化（GOG 版 DOSBox 0.74-2.1 用）
 * DOSBOX\winmm.dll として置く（足すだけ、消せば英語に戻る）。winmm の関数は全部 System の winmm.dll へ回す。
 *
 * - DOSBox の fopen/fread/fseek/ftell/fclose を横取りする
 *   - ゲームは C:\XLDLIBS\ENGLISH\… を CD より先に探すので、その名前で日本語の文章ファイルを差し出す
 *     （ゲームのフォルダに実物は置かない）
 *   - MAIN.EXE を読むときに、字→字形の表（0x80 以上）と、字形を描く呼び出し 3 か所、
 *     行の折り返しの「/」の判定を書き換える
 * - 画面の日本語は独自の 2 バイト: 前 0x80-0xAF、後 0xB0-0xFF（字の番号 = (前-0x80)*80 + (後-0xB0)）
 *   前は幅 7 の字形（w）に、後は字形 0（描かず幅もなし）に割り当て、幅と折り返しはゲームの計算に任せる。
 *   描くときだけ DLL が日本語の字形を描く。字の間の 0x01 は幅 0 の「ここで折り返してよい」印
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdarg.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32; typedef int16_t s16;

/* ===================== DOSBox 0.74-2.1（GOG, md5 2318a446）の番地 ===================== */
#define DB_LOOPCALL       0x004017eau  /* Normal_Loop: call [eax*4+CallBack_Handlers] */
#define DB_CB_HANDLERS    0x0075b460u  /* CallBack_Handlers[128] */
#define DB_CB_ILLEGAL     0x00415e30u  /* illegal_handler */
#define DB_REGS           0x0075b1e0u  /* cpu_regs: eax ecx edx ebx esp ebp esi edi, eip, flags */
#define DB_SEGPHYS        0x0075b110u  /* Segs.phys[es cs ss ds fs gs] */
#define DB_MEMBASE        0x01d4a380u  /* HostPt MemBase */
#define DB_MEMPAGES       0x01d4a3c8u  /* memory.pages */
#define DB_PAGING_CR3     0x0075b6ccu
#define DB_TLB_READ       0x0075b6d0u
#define DB_TLB_WRITE      0x00b5b6d0u
#define DB_PAGING_ON      0x01b7bb14u
#define IAT_FOPEN  0x0243198cu
#define IAT_FREAD  0x0243199cu
#define IAT_FSEEK  0x024319a8u
#define IAT_FTELL  0x024319acu
#define IAT_FCLOSE 0x02431974u

/* ===================== MAIN.EXE（LE）の既定番地とファイル上の位置 ===================== */
#define G_MAP1      0x0013f257u   /* 字→字形の表（字 - 0x20）、普通の字体の組 */
#define F_MAP1      0x00105257u
#define G_MAP2      0x0013f415u   /* 同、TECF の組 */
#define F_MAP2      0x00105415u
#define GLYPH_LEAD  23            /* 'w'（幅 7、大きい字は 14） */
#define G_SHADE     0x0013f782u   /* 色の表: [色*7 + 濃さ] */
#define G_BASELINE  0x001892a8u   /* 行の基準の高さ（字体の +0xa を引く） */
#define G_SHADOWREF 0x00093152u   /* mov ax,[0x199972] の番地部分（データのずれを読む） */
#define D_SHADOW    0x00199972u
/* 字形を描く呼び出し: mov esi,[ebp-F] ; call [esi+0x22] → FE 38 cb ; 90 90 */
static const struct { u32 g, f; u8 fontv, strv; } SITES[3] = {
    {0x0009317eu, 0x000b117eu, 0x24, 0x1c},
    {0x000937a9u, 0x000b17a9u, 0x24, 0x1c},
    {0x000939b2u, 0x000b19b2u, 0x28, 0x20},
};
/* 行の折り返し: cmp eax,0x2f（'/' の後で切る）→ cmp eax,0x01（日本語の字の間の印） */
#define F_WRAPSL    0x000b4c16u
static const u8 orig_wrapsl[3] = {0x83, 0xf8, 0x2f};

/* ===================== ログ ===================== */
static FILE *logfp;
static void LOG(const char *fmt, ...)
{
#ifdef ALJP_TEST
    va_list ap;
    if (!logfp) return;
    va_start(ap, fmt); vfprintf(logfp, fmt, ap); va_end(ap);
    fputc('\n', logfp); fflush(logfp);
#else
    (void)fmt;
#endif
}

/* ===================== データ（リソースに埋め込み） ===================== */
static const u8 *blob; static u32 blobsize;
static const u8 *find_sec(const char *tag, u32 *size)
{
    u32 p = 8;
    if (!blob) return 0;
    while (p + 8 <= blobsize) {
        u32 sz = *(const u32 *)(blob + p + 4);
        if (memcmp(blob + p, tag, 4) == 0) { if (size) *size = sz; return blob + p + 8; }
        p += 8 + ((sz + 3) & ~3u);
    }
    return 0;
}
/* 字形: GL08 は字の番号ごとに 8 行（左詰め 8 ビット）、GL16 は 16 行（16 ビット） */
static const u8 *gl8; static u32 ngl8;
static const u16 *gl16; static u32 ngl16;
static int is_jl(u8 c) { return c >= 0x80 && c <= 0xAF; }
static int is_jt(u8 c) { return c >= 0xB0; }
static u32 jidx(u8 a, u8 b) { return (u32)(a - 0x80) * 80 + (b - 0xB0); }

/* 差し出すファイル: [名前 32][大きさ u32][中身] の並び（名前は "XLDLIBS\ENGLISH\SYSTEXTS" の形、大文字） */
typedef struct { const char *name; const u8 *data; u32 size; } RFile;
static RFile rfiles[64]; static int nrfiles;
static void load_files(void)
{
    u32 n, p = 0;
    const u8 *s = find_sec("FILE", &n);
    if (!s) return;
    while (p + 36 <= n && nrfiles < 64) {
        u32 sz = *(const u32 *)(s + p + 32);
        rfiles[nrfiles].name = (const char *)(s + p);
        rfiles[nrfiles].size = sz;
        rfiles[nrfiles].data = s + p + 36;
        nrfiles++;
        p += 36 + ((sz + 3) & ~3u);
    }
}

static char self_path[MAX_PATH];
static const char *self_path_dir(void)
{
    static char d[MAX_PATH];
    char *q;
    strcpy(d, self_path);
    q = strrchr(d, '\\');
    if (q) *q = 0;
    return d;
}
/* 部分の書き換え: [名前 32][項目数 u32]{[位置 u32][長さ u32][中身（4 の倍数に詰める）]}… の並び */
typedef struct { const char *name; u32 n; const u8 *ent; } PFile;
static PFile pfiles[64]; static int npfiles;
static void load_patches(void)
{
    u32 n, p = 0;
    const u8 *s = find_sec("PTCH", &n);
    if (!s) return;
    while (p + 36 <= n && npfiles < 64) {
        u32 cnt = *(const u32 *)(s + p + 32), q = p + 36, k;
        pfiles[npfiles].name = (const char *)(s + p);
        pfiles[npfiles].n = cnt;
        pfiles[npfiles].ent = s + q;
        for (k = 0; k < cnt; k++) q += 8 + ((*(const u32 *)(s + q + 4) + 3) & ~3u);
        npfiles++;
        p = q;
    }
}
/* 読んだ範囲 [pos, pos+n) に重なる書き換えを当てる */
static void apply_patches(const PFile *pf, u8 *buf, u32 pos, u32 n)
{
    const u8 *e = pf->ent;
    u32 k;
    for (k = 0; k < pf->n; k++) {
        u32 off = *(const u32 *)e, len = *(const u32 *)(e + 4), i;
        const u8 *d = e + 8;
        for (i = 0; i < len; i++) if (off + i >= pos && off + i < pos + n) buf[off + i - pos] = d[i];
        e += 8 + ((len + 3) & ~3u);
    }
}

/* ===================== CD 像（game.gog、MODE2/2352）から読む ===================== */
static char iso_path[MAX_PATH];
/* 名前の対: セーブ・CURRENT には元の名前で書き、読むときに日本語にする（DLL を外しても名前が化けない） */
static const u8 *npair; static u32 nnpair;
static u16 nhead[2][256]; static u16 nnext[2][2048];   /* 先頭の字ごとの鎖（番号 +1、0 で終わり） */
static void load_names(void)
{
    u32 n, k;
    npair = find_sec("NAME", &n);
    nnpair = npair ? n / 96 : 0;
    if (nnpair > 2047) nnpair = 2047;
    for (k = nnpair; k-- > 0;) {
        int d;
        for (d = 0; d < 2; d++) {
            u8 c = npair[k * 96 + d * 48];
            nnext[d][k] = nhead[d][c]; nhead[d][c] = (u16)(k + 1);
        }
    }
}
/* to_ja=1: 元 → 日本語、0: 日本語 → 元。入れ替えた数を返す */
static int swap_names(u8 *buf, u32 n, int to_ja)
{
    int from = to_ja ? 0 : 1, cnt = 0;
    u32 i, k;
    if (!nnpair || n < 48) return 0;
    for (i = 0; i + 48 <= n; i++) {
        for (k = nhead[from][buf[i]]; k; k = nnext[from][k - 1]) {
            const u8 *e = npair + (k - 1) * 96;
            if (!memcmp(buf + i, e + from * 48, 48)) { memcpy(buf + i, e + (1 - from) * 48, 48); i += 47; cnt++; break; }
        }
    }
    return cnt;
}

static int iso_sec(FILE *f, u32 lba, u8 *out, u32 cnt)
{
    u32 i;
    for (i = 0; i < cnt; i++) {
        if (fseek(f, (long)((lba + i) * 2352u + 24u), SEEK_SET)) return 0;
        if (fread(out + i * 2048, 1, 2048, f) != 2048) return 0;
    }
    return 1;
}
/* path は "ALBION\XLDLIBS\MONCHAR0.XLD" の形（大文字）。見つかれば malloc した中身を返す */
static u8 *iso_load(const char *path, u32 *size)
{
    FILE *f;
    u8 sec[2048], *dir = 0, *res = 0;
    u32 lba, len, i;
    const char *p = path;
    if (!iso_path[0] || !(f = fopen(iso_path, "rb"))) return 0;
    if (!iso_sec(f, 16, sec, 1) || memcmp(sec + 1, "CD001", 5)) goto out;
    lba = *(u32 *)(sec + 156 + 2); len = *(u32 *)(sec + 156 + 10);
    for (;;) {
        const char *q = strchr(p, '\\');
        size_t nl = q ? (size_t)(q - p) : strlen(p);
        u32 cnt = (len + 2047) / 2048, found = 0, pos = 0;
        free(dir);
        dir = (u8 *)malloc(cnt * 2048);
        if (!dir || !iso_sec(f, lba, dir, cnt)) goto out;
        while (pos < cnt * 2048) {
            u8 rl = dir[pos];
            if (!rl) { pos = (pos / 2048 + 1) * 2048; continue; }
            {
                u8 nlen = dir[pos + 32];
                const char *nm = (const char *)dir + pos + 33;
                size_t el = nlen;
                for (i = 0; i < nlen; i++) if (nm[i] == ';') { el = i; break; }
                if (el && nm[el - 1] == '.') el--;
                if (el == nl && !_strnicmp(nm, p, nl)) {
                    lba = *(u32 *)(dir + pos + 2); len = *(u32 *)(dir + pos + 10); found = 1; break;
                }
            }
            pos += rl;
        }
        if (!found) goto out;
        if (!q) break;
        p = q + 1;
    }
    res = (u8 *)malloc(((len + 2047) / 2048) * 2048);
    if (res && !iso_sec(f, lba, res, (len + 2047) / 2048)) { free(res); res = 0; }
    if (res) *size = len;
out:
    free(dir);
    fclose(f);
    return res;
}
static void find_iso(void)
{
    char d[MAX_PATH], *q;
    int up;
    strcpy(d, self_path_dir());
    for (up = 0; up < 5; up++) {
        char t[MAX_PATH];
        sprintf(t, "%s\\game.gog", d);
        if (GetFileAttributesA(t) != INVALID_FILE_ATTRIBUTES) { strcpy(iso_path, t); return; }
        q = strrchr(d, '\\');
        if (!q) return;
        *q = 0;
    }
}

/* ===================== ゲームのメモリ ===================== */
static u8 *MB(void) { return *(u8 **)DB_MEMBASE; }
static u32 MSIZE(void) { return (*(u32 *)DB_MEMPAGES) * 4096u; }
static u32 phys32(u32 a) { return (MB() && a + 4 <= MSIZE()) ? *(u32 *)(MB() + a) : 0; }
static u8 *Lw(u32 lin, int write)
{
    u8 *r;
    if (!MB()) return 0;
    r = (write ? (u8 **)DB_TLB_WRITE : (u8 **)DB_TLB_READ)[lin >> 12];
    if (r) r += (lin & ~0xfffu);
    else if (!*(u8 *)DB_PAGING_ON) r = (lin < MSIZE()) ? MB() + (lin & ~0xfffu) : 0;
    else {
        u32 cr3 = *(u32 *)DB_PAGING_CR3;
        u32 pde = phys32(cr3 + ((lin >> 22) << 2)), pte;
        if (!(pde & 1)) return 0;
        pte = phys32((pde & ~0xfffu) + (((lin >> 12) & 0x3ff) << 2));
        if (!(pte & 1)) return 0;
        if ((pte & ~0xfffu) >= MSIZE()) return 0;
        r = MB() + (pte & ~0xfffu);
    }
    return r + (lin & 0xfff);
}
static u32 *R(void) { return (u32 *)DB_REGS; }
enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI, EIP };
static u32 dsbase(void) { return ((u32 *)DB_SEGPHYS)[3]; }
static u32 ssbase(void) { return ((u32 *)DB_SEGPHYS)[2]; }
static u32 csbase(void) { return ((u32 *)DB_SEGPHYS)[1]; }
static u8 rd8(u32 a) { u8 *p = Lw(dsbase() + a, 0); return p ? *p : 0; }
static u16 rd16(u32 a) { return (u16)(rd8(a) | rd8(a + 1) << 8); }
static u32 rd32(u32 a) { return (u32)rd16(a) | (u32)rd16(a + 2) << 16; }
static void wr8(u32 a, u8 v) { u8 *p = Lw(dsbase() + a, 1); if (p) *p = v; }
static u32 srd32(u32 a) { u32 v = 0; int i; for (i = 3; i >= 0; i--) { u8 *p = Lw(ssbase() + a + i, 0); v = v << 8 | (p ? *p : 0); } return v; }
static void swr32(u32 a, u32 v) { int i; for (i = 0; i < 4; i++) { u8 *p = Lw(ssbase() + a + i, 1); if (p) *p = (u8)(v >> (i * 8)); } }
static u8 crd8(u32 a) { u8 *p = Lw(csbase() + a, 0); return p ? *p : 0; }
static u32 crd32(u32 a) { return crd8(a) | crd8(a + 1) << 8 | crd8(a + 2) << 16 | (u32)crd8(a + 3) << 24; }

/* ===================== 字を描く ===================== */
static int cb_site[3];
static u32 dcode, ddata; static int located;
static u32 D(u32 x) { return x + ddata; }

typedef struct { u32 buf; s32 pitch, ox, oy, cx0, cy0, cx1, cy1; } Surf;
static void get_surf(u32 s, Surf *o)
{
    o->buf = rd32(s + 0xa);
    o->pitch = rd16(s + 0x14);
    o->ox = (s16)rd16(s + 0x16); o->oy = (s16)rd16(s + 0x18);
    o->cx0 = (s16)rd16(s + 0x1a); o->cy0 = (s16)rd16(s + 0x1c);
    o->cx1 = o->cx0 + (s16)rd16(s + 0x1e) - 1; o->cy1 = o->cy0 + (s16)rd16(s + 0x20) - 1;
}
static void put(const Surf *s, s32 x, s32 y, u8 c)
{
    x += s->ox; y += s->oy;
    if (x < s->cx0 || x > s->cx1 || y < s->cy0 || y > s->cy1) return;
    wr8(s->buf + (u32)(y * s->pitch + x), c);
}
/* 行ごとの濃さ（元の字体の見た目に寄せる。上が明るく下が濃い） */
static const u8 shade8[8] = {1, 2, 2, 3, 3, 4, 4, 4};
static const u8 shade16[16] = {1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4};

/* 1 字を描く。font: 字体の構造（+0 幅 +2 高さ +6 字の間 +0xa 上の高さ） */
static void draw_j(u32 surf, s32 x, s32 y, u32 font, u32 idx, u16 ink, u16 shadow)
{
    Surf s;
    /* 太字の字体でも日本語は太らせない（8 ドットの漢字は横に太らせると中が埋まって読めない） */
    int fw = rd16(font), fh = rd16(font + 2), fat = 0;
    int big = fw >= 16, tall = fh >= 16;
    int pass, r, c;
    get_surf(surf, &s);
    y += (s16)(rd16(D(G_BASELINE)) - rd16(font + 0xa));
    for (pass = 0; pass < 2; pass++) {
        u16 col = pass == 0 ? shadow : ink;
        s32 dx = pass == 0 ? 1 : 0, dy = pass == 0 ? 1 : 0;
        if (col == 0xffff) continue;
        if (big && gl16 && idx < ngl16) {
            const u16 *g = gl16 + idx * 16;
            for (r = 0; r < 16; r++) for (c = 0; c < 16; c++) if (g[r] & (0x8000 >> c)) {
                u8 v = rd8(D(G_SHADE) + col * 7u + shade16[r]);
                put(&s, x + c + dx, y + r + dy, v);
                if (fat) put(&s, x + c + dx + 1, y + r + dy, v);
            }
        } else if (gl8 && idx < ngl8) {
            const u8 *g = gl8 + idx * 8;
            int sy = tall ? 2 : 1, sx = big ? 2 : 1;
            for (r = 0; r < 8; r++) for (c = 0; c < 8; c++) if (g[r] & (0x80 >> c)) {
                u8 v = rd8(D(G_SHADE) + col * 7u + shade8[r]);
                int i, j;
                for (j = 0; j < sy; j++) for (i = 0; i < sx + (fat ? 1 : 0); i++)
                    put(&s, x + c * sx + i + dx, y + r * sy + j + dy, v);
            }
        }
    }
}

static u32 site_cb(int k)
{
    u32 *reg = R();
    u32 at = reg[EIP] - 4, ebp = reg[EBP], esp = reg[ESP];
    u32 font = srd32(ebp - SITES[k].fontv), str = srd32(ebp - SITES[k].strv);
    u8 a, b;
    if (!located) {
        dcode = at - SITES[k].g;
        ddata = crd32(G_SHADOWREF + dcode) - D_SHADOW;
        located = 1;
        LOG("ゲームの位置 code+%08x data+%08x", dcode, ddata);
    }
    a = rd8(str - 1); b = rd8(str);
    if (is_jl(a) && is_jt(b)) {
        u32 glyph = srd32(esp), ink = srd32(esp + 4), shadow = srd32(esp + 8);
        (void)glyph;
#ifdef ALJP_TEST
        { static int n; if (n++ < 400) LOG("字 k=%d idx=%u x=%d y=%d font=%08x w=%d h=%d sp=%d a=%d ink=%u sh=%u fn=%08x", k, jidx(a, b), (s32)reg[EDX], (s32)reg[EBX], font, rd16(font), rd16(font + 2), rd16(font + 6), rd16(font + 0xa), ink, shadow, rd32(font + 0x22)); }
#endif
        draw_j(reg[EAX], (s32)reg[EDX], (s32)reg[EBX], font, jidx(a, b), (u16)ink, (u16)shadow);
        reg[ESP] = esp + 12;          /* 呼ばれた側が片付ける 3 つの引数 */
        reg[EIP] = at + 6;
    } else {
        /* 元の mov esi,[ebp-F] ; call [esi+0x22] の代わり */
        reg[ESI] = font;
        reg[ESP] = esp - 4;
        swr32(esp - 4, at + 6);
        reg[EIP] = rd32(font + 0x22);
    }
    return 0;
}
static u32 site_cb0(void) { return site_cb(0); }
static u32 site_cb1(void) { return site_cb(1); }
static u32 site_cb2(void) { return site_cb(2); }

/* ===================== MAIN.EXE の書き換え ===================== */
typedef u32 (*CBHandler)(void);
static int alloc_cb(CBHandler h)
{
    u32 *tab = (u32 *)DB_CB_HANDLERS;
    int i;
    for (i = 127; i > 0; i--) if (tab[i] == (u32)h) return i;
    for (i = 127; i > 0; i--) if (tab[i] == DB_CB_ILLEGAL) { tab[i] = (u32)h; return i; }
    return -1;
}
static int in_read(u32 off, u32 pos, u32 n) { return off >= pos && off < pos + n; }
/* 読んだ範囲に重なる所だけ書く。orig があれば、範囲内の元の中身が合うときだけ */
static int overlay(u8 *buf, u32 pos, u32 n, u32 off, const u8 *src, u32 len, const u8 *orig)
{
    u32 i;
    if (orig) for (i = 0; i < len; i++) if (in_read(off + i, pos, n) && buf[off + i - pos] != orig[i]) return -1;
    for (i = 0; i < len; i++) if (in_read(off + i, pos, n)) buf[off + i - pos] = src[i];
    return 0;
}
static void patch_exe(u8 *buf, u32 pos, u32 n)
{
    static const CBHandler H[3] = {site_cb0, site_cb1, site_cb2};
    static const u8 o1[6] = {0x8b, 0x75, 0xdc, 0xff, 0x56, 0x22}, o3[6] = {0x8b, 0x75, 0xd8, 0xff, 0x56, 0x22};
    u8 map[0x80];
    int k, i;
    if (!gl8) return;
    /* 字→字形: 0x80-0xAF は幅 7 の字形、0xB0-0xFF は 0（描かない） */
    for (i = 0; i < 0x80; i++) map[i] = (0x80 + i) <= 0xAF ? GLYPH_LEAD : 0;
    overlay(buf, pos, n, F_MAP1 + 0x60, map, 0x80, 0);
    overlay(buf, pos, n, F_MAP2 + 0x60, map, 0x80, 0);
    for (k = 0; k < 3; k++) {
        u8 st[6];
        if (cb_site[k] <= 0) cb_site[k] = alloc_cb(H[k]);
        if (cb_site[k] <= 0) { LOG("コールバックが取れない"); return; }
        st[0] = 0xFE; st[1] = 0x38; st[2] = (u8)cb_site[k]; st[3] = (u8)(cb_site[k] >> 8); st[4] = 0x90; st[5] = 0x90;
        if (overlay(buf, pos, n, SITES[k].f, st, 6, k == 2 ? o3 : o1) < 0) LOG("MAIN.EXE の中身が違う %08x", SITES[k].f);
        else if (in_read(SITES[k].f, pos, n)) LOG("MAIN.EXE 書き換え %08x cb=%d", SITES[k].f, cb_site[k]);
    }
    {
        static const u8 st[3] = {0x83, 0xf8, 0x01};
        overlay(buf, pos, n, F_WRAPSL, st, 3, orig_wrapsl);
    }
}

/* ===================== ファイルの横取り ===================== */
typedef void *(__cdecl *fopen_t)(const char *, const char *);
typedef size_t (__cdecl *fread_t)(void *, size_t, size_t, void *);
typedef int (__cdecl *fseek_t)(void *, long, int);
typedef long (__cdecl *ftell_t)(void *);
typedef int (__cdecl *fclose_t)(void *);
typedef size_t (__cdecl *fwrite_t)(const void *, size_t, size_t, void *);
static fopen_t r_fopen; static fread_t r_fread; static fseek_t r_fseek; static ftell_t r_ftell; static fclose_t r_fclose;
static fwrite_t r_fwrite; static u32 iat_fwrite;

typedef struct { void *fp; int exe; const RFile *rf; u32 pos; const PFile *pf; RFile own; int nm; } VF;
#define NVF 64
static VF vfs[NVF];
static CRITICAL_SECTION vf_cs;
static VF *vf_find(void *fp)
{
    int i;
    for (i = 0; i < NVF; i++) if (vfs[i].fp == fp) return &vfs[i];
    return 0;
}
/* path の末尾が name（"\" 区切り、大文字小文字を問わない）か */
static int tail_match(const char *path, const char *name)
{
    size_t lp = strlen(path), ln = strlen(name), i;
    if (lp < ln) return 0;
    if (lp > ln && path[lp - ln - 1] != '\\' && path[lp - ln - 1] != '/') return 0;
    path += lp - ln;
    for (i = 0; i < ln; i++) {
        char a = path[i], b = name[i];
        if (a == '/') a = '\\';
        if (a >= 'a' && a <= 'z') a -= 32;
        if (a != b) return 0;
    }
    return 1;
}

static void *__cdecl my_fopen(const char *path, const char *mode)
{
    void *fp;
    int i, exe, rd, nm = 0;
    const RFile *rf = 0;
    const PFile *pf = 0;
    u8 *own = 0; u32 ownsz = 0;
    if (!path) return r_fopen(path, mode);
    rd = mode && !strchr(mode, 'w') && !strchr(mode, 'a') && !strchr(mode, '+');
    exe = tail_match(path, "MAIN.EXE");
    if (rd) for (i = 0; i < nrfiles; i++) if (tail_match(path, rfiles[i].name)) { rf = &rfiles[i]; break; }
    if (rd && !rf) for (i = 0; i < npfiles; i++) if (tail_match(path, pfiles[i].name)) { pf = &pfiles[i]; break; }
    /* セーブと CURRENT は名前を入れ替える（読み書きどちらも） */
    if (nnpair && !rf && !pf && !exe) {
        char up[MAX_PATH]; size_t k;
        for (k = 0; path[k] && k < MAX_PATH - 1; k++) { char c = path[k]; if (c == '/') c = '\\'; if (c >= 'a' && c <= 'z') c -= 32; up[k] = c; }
        up[k] = 0;
        nm = strstr(up, "\\SAVES\\SAVE.") || strstr(up, "\\XLDLIBS\\CURRENT\\");
    }
    fp = r_fopen(path, mode);
    /* CD にしかないファイル: 手元に無ければ CD 像から読み、書き換えて差し出す */
    if (!fp && pf) {
        char ip[MAX_PATH];
        sprintf(ip, "ALBION\\%s", pf->name);
        own = iso_load(ip, &ownsz);
        if (own) { apply_patches(pf, own, 0, ownsz); fp = r_fopen(self_path, "rb"); }
        if (!fp) { free(own); own = 0; }
    }
    /* 差し出すファイルは、実物が無ければ DLL 自身を開いて器にする（中身はこちらで返す） */
    if (!fp && rf) fp = r_fopen(self_path, "rb");
    if (fp && (exe || rf || pf || nm)) {
        VF *v;
        EnterCriticalSection(&vf_cs);
        v = vf_find(0);
        if (v) {
            memset(v, 0, sizeof *v);
            v->fp = fp; v->exe = exe; v->rf = rf; v->pos = 0; v->nm = nm;
            if (own) { v->own.name = pf->name; v->own.data = own; v->own.size = ownsz; v->rf = &v->own; }
            else v->pf = pf;
        } else free(own);
        LeaveCriticalSection(&vf_cs);
        LOG("fopen %s (%s)%s", path, mode, rf ? " → 差し替え" : own ? " → CD 像から書き換え" : pf ? " → 書き換え" : nm ? " → 名前の入れ替え" : "");
    }
    return fp;
}
static size_t __cdecl my_fread(void *buf, size_t sz, size_t cnt, void *fp)
{
    VF *v = fp ? vf_find(fp) : 0;
    u32 n, pos;
    if (!v) return r_fread(buf, sz, cnt, fp);
    if (v->nm) {
        size_t r = r_fread(buf, sz, cnt, fp);
        if (r) { int c = swap_names((u8 *)buf, (u32)(r * sz), 1); if (c) LOG("読み: 名前 %d 個を日本語に", c); }
        return r;
    }
    if (v->exe || v->pf) {
        long p0 = r_ftell(fp);
        size_t r = r_fread(buf, sz, cnt, fp);
        if (r && v->exe) patch_exe((u8 *)buf, (u32)p0, (u32)(r * sz));
        if (r && v->pf) apply_patches(v->pf, (u8 *)buf, (u32)p0, (u32)(r * sz));
        return r;
    }
    n = (u32)(sz * cnt);
    pos = v->pos;
    if (pos >= v->rf->size || !sz) return 0;
    if (n > v->rf->size - pos) n = v->rf->size - pos;
    n -= n % sz;
    memcpy(buf, v->rf->data + pos, n);
    v->pos = pos + n;
    return n / sz;
}
static int __cdecl my_fseek(void *fp, long off, int whence)
{
    VF *v = fp ? vf_find(fp) : 0;
    long np;
    if (!v || !v->rf) return r_fseek(fp, off, whence);
    np = whence == SEEK_SET ? off : whence == SEEK_CUR ? (long)v->pos + off : (long)v->rf->size + off;
    if (np < 0) return -1;
    v->pos = (u32)np;
    return 0;
}
static long __cdecl my_ftell(void *fp)
{
    VF *v = fp ? vf_find(fp) : 0;
    if (!v || !v->rf) return r_ftell(fp);
    return (long)v->pos;
}
static size_t __cdecl my_fwrite(const void *buf, size_t sz, size_t cnt, void *fp)
{
    VF *v = fp ? vf_find(fp) : 0;
    u32 n = (u32)(sz * cnt);
    if (v && v->nm && buf && n >= 48) {
        u8 *tmp = (u8 *)malloc(n);
        if (tmp) {
            size_t r; int c;
            memcpy(tmp, buf, n);
            c = swap_names(tmp, n, 0);
            if (c) LOG("書き: 名前 %d 個を元に戻す", c);
            r = r_fwrite(tmp, sz, cnt, fp);
            free(tmp);
            return r;
        }
    }
    return r_fwrite(buf, sz, cnt, fp);
}
static int __cdecl my_fclose(void *fp)
{
    VF *v = fp ? vf_find(fp) : 0;
    if (v) {
        EnterCriticalSection(&vf_cs);
        if (v->own.data) free((void *)v->own.data);
        memset(v, 0, sizeof *v);
        LeaveCriticalSection(&vf_cs);
    }
    return r_fclose(fp);
}

/* ===================== 取り付け ===================== */
static void put32(u32 addr, u32 val)
{
    DWORD old;
    VirtualProtect((void *)addr, 4, PAGE_EXECUTE_READWRITE, &old);
    *(u32 *)addr = val;
    VirtualProtect((void *)addr, 4, old, &old);
}
static int check_dosbox(void)
{
    static const u8 loopcall[7] = {0xff, 0x14, 0x85, 0x60, 0xb4, 0x75, 0x00};
    HMODULE crt = GetModuleHandleA("msvcrt.dll");
    if ((uintptr_t)GetModuleHandleA(NULL) != 0x400000 || !crt) return 0;
    if (IsBadReadPtr((void *)DB_LOOPCALL, 7) || memcmp((void *)DB_LOOPCALL, loopcall, 7)) return 0;
    if (*(void **)IAT_FOPEN != (void *)GetProcAddress(crt, "fopen")) return 0;
    if (*(void **)IAT_FREAD != (void *)GetProcAddress(crt, "fread")) return 0;
    if (*(void **)IAT_FSEEK != (void *)GetProcAddress(crt, "fseek")) return 0;
    if (*(void **)IAT_FTELL != (void *)GetProcAddress(crt, "ftell")) return 0;
    if (*(void **)IAT_FCLOSE != (void *)GetProcAddress(crt, "fclose")) return 0;
    return 1;
}
static void load_blob(HMODULE self)
{
    HRSRC r = FindResourceA(self, "ALJP", (LPCSTR)RT_RCDATA);
    HGLOBAL g;
    u32 sz, n;
    if (!r) return;
    g = LoadResource(self, r);
    sz = SizeofResource(self, r);
    if (!g || sz < 8) return;
    blob = (const u8 *)LockResource(g); blobsize = sz;
    if (memcmp(blob, "ALJP", 4)) { blob = 0; return; }
    gl8 = find_sec("GL08", &n); ngl8 = gl8 ? n / 8 : 0;
    gl16 = (const u16 *)find_sec("GL16", &n); ngl16 = gl16 ? n / 32 : 0;
    load_files();
    load_patches();
    load_names();
}
static void install(HMODULE self)
{
    char path[MAX_PATH], *q;
    GetModuleFileNameA(self, path, MAX_PATH);
    strcpy(self_path, path);
    q = strrchr(path, '\\');
#ifdef ALJP_TEST
    if (q) {
        strcpy(q + 1, "aljp_debug.txt");
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) { strcpy(q + 1, "aljp.log"); logfp = fopen(path, "w"); }
    }
#endif
    if (!check_dosbox()) { LOG("DOSBox の版が違うので何もしない"); return; }
#ifdef ALJP_TEST
    if (q) {
        strcpy(q + 1, "aljp_off.txt");
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) { LOG("aljp_off.txt があるので差し替えない"); return; }
    }
#endif
    (void)q;
    InitializeCriticalSection(&vf_cs);
    load_blob(self);
    find_iso();
    LOG("データ %u バイト、字 %u/%u、差し出すファイル %d、書き換え %d、CD 像 %s", blobsize, ngl8, ngl16, nrfiles, npfiles, iso_path);
    if (!blob) return;
    r_fopen = *(fopen_t *)IAT_FOPEN; r_fread = *(fread_t *)IAT_FREAD; r_fseek = *(fseek_t *)IAT_FSEEK;
    r_ftell = *(ftell_t *)IAT_FTELL; r_fclose = *(fclose_t *)IAT_FCLOSE;
    put32(IAT_FOPEN, (u32)my_fopen); put32(IAT_FREAD, (u32)my_fread); put32(IAT_FSEEK, (u32)my_fseek);
    put32(IAT_FTELL, (u32)my_ftell); put32(IAT_FCLOSE, (u32)my_fclose);
    /* fwrite は取り込み表の近くを探す */
    {
        HMODULE crt = GetModuleHandleA("msvcrt.dll");
        void *fw = crt ? (void *)GetProcAddress(crt, "fwrite") : 0;
        u32 a;
        for (a = IAT_FCLOSE - 0x200; fw && a < IAT_FCLOSE + 0x200; a += 4)
            if (*(void **)a == fw) { iat_fwrite = a; break; }
        if (iat_fwrite) { r_fwrite = (fwrite_t)fw; put32(iat_fwrite, (u32)my_fwrite); }
    }
    LOG("取り付け完了（名前の対 %u、fwrite %08x）", nnpair, iat_fwrite);
}

/* ===================== winmm の転送 ===================== */
#include "winmm_exports.h"
#define DECL(n) static FARPROC p_##n;
WINMM_FUNCS(DECL)
static void load_winmm(void)
{
    char path[MAX_PATH];
    HMODULE w;
    GetSystemDirectoryA(path, MAX_PATH);
    lstrcatA(path, "\\winmm.dll");
    w = LoadLibraryA(path);
    if (!w) return;
#define GETP(n) p_##n = GetProcAddress(w, #n);
    WINMM_FUNCS(GETP)
}
#define THUNK(n) __declspec(naked) void ex_##n(void) { __asm { jmp dword ptr [p_##n] } }
WINMM_FUNCS(THUNK)

#ifdef ALJP_TEST
#include "testctl.inc"
#endif

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        load_winmm();
        install(h);
#ifdef ALJP_TEST
        ctl_start();
#endif
    }
    return TRUE;
}
