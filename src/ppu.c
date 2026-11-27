/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* ppu.c - S-PPU1/2: registers + scanline renderer (modes 0-7, sprites,
 * windows, colour math, mosaic, offset-per-tile). Hi-res modes 5/6 are
 * rendered at 256 pixels wide (approximation). */
#include "sfc.h"
#include <string.h>

#define P (S.ppu)

/* ------------------------------------------------------------ registers */
void ppu_reset(void)
{
    memset(&P, 0, sizeof P);
    P.inidisp = 0x80;
    P.fb_h = 224;
    P.m7sel = 0;
    P.oam_priority = 0;
}

void ppu_frame_start(void) {}

void ppu_latch_counters(void)
{
    P.hcnt = (S.hc >> 2) & 0x1FF;
    P.vcnt = S.vc & 0x1FF;
    P.latched = 1;
}

static inline u32 vram_xlate(u16 a)
{
    switch ((P.vmain >> 2) & 3) {
    case 1: return (a & 0xFF00) | ((a & 0x1F) << 3) | ((a >> 5) & 7);
    case 2: return (a & 0xFE00) | ((a & 0x3F) << 3) | ((a >> 6) & 7);
    case 3: return (a & 0xFC00) | ((a & 0x7F) << 3) | ((a >> 7) & 7);
    }
    return a;
}
static inline int vram_step(void)
{
    static const u8 st[4] = { 1, 32, 128, 128 };
    return st[P.vmain & 3];
}
static inline u16 vram_word(u16 a)
{
    u32 i = (vram_xlate(a) * 2) & 0xFFFF;
    return P.vram[i] | (P.vram[i + 1] << 8);
}

static inline s32 sext13(int v) { return (v & 0x1000) ? (v | ~0x1FFF) : (v & 0x1FFF); }

u8 ppu_read(u32 reg)
{
    switch (reg & 0xFF) {
    case 0x34: return P.mpy & 0xFF;
    case 0x35: return (P.mpy >> 8) & 0xFF;
    case 0x36: return (P.mpy >> 16) & 0xFF;
    case 0x37: ppu_latch_counters(); return S.last_bus;
    case 0x38: {
        u32 a = P.oamadd & 0x3FF;
        u8 v = (a & 0x200) ? P.oam[0x200 + (a & 0x1F)] : P.oam[a];
        P.oamadd = (P.oamadd + 1) & 0x3FF;
        return v;
    }
    case 0x39: {
        u8 v = P.vram_latch & 0xFF;
        if (!(P.vmain & 0x80)) { P.vram_latch = vram_word(P.vmadd); P.vmadd += vram_step(); }
        return v;
    }
    case 0x3A: {
        u8 v = P.vram_latch >> 8;
        if (P.vmain & 0x80) { P.vram_latch = vram_word(P.vmadd); P.vmadd += vram_step(); }
        return v;
    }
    case 0x3B: {
        u8 v;
        if (!P.cg_hi) v = P.cgram[P.cgadd] & 0xFF;
        else { v = (P.cgram[P.cgadd] >> 8) & 0x7F; P.cgadd++; }
        P.cg_hi ^= 1;
        return v;
    }
    case 0x3C: { u8 v = P.hlatch_hi ? (P.hcnt >> 8) & 1 : P.hcnt & 0xFF; P.hlatch_hi ^= 1; return v; }
    case 0x3D: { u8 v = P.vlatch_hi ? (P.vcnt >> 8) & 1 : P.vcnt & 0xFF; P.vlatch_hi ^= 1; return v; }
    case 0x3E: return 0x01;
    case 0x3F: { u8 v = 0x02 | (P.latched ? 0x40 : 0) | (S.cart.pal ? 0x10 : 0); P.latched = 0; P.hlatch_hi = P.vlatch_hi = 0; return v; }
    }
    return S.last_bus;
}

void ppu_write(u32 reg, u8 v)
{
    switch (reg & 0xFF) {
    case 0x00: P.inidisp = v; break;
    case 0x01: P.obsel = v; break;
    case 0x02: P.oam_reload = (P.oam_reload & 0x100) | v; P.oamadd = P.oam_reload << 1; break;
    case 0x03: P.oam_reload = (P.oam_reload & 0xFF) | ((v & 1) << 8); P.oam_priority = v & 0x80;
               P.oamadd = P.oam_reload << 1; break;
    case 0x04: {
        u32 a = P.oamadd & 0x3FF;
        if (a & 0x200) P.oam[0x200 + (a & 0x1F)] = v;
        else if (!(a & 1)) P.oam_latch = v;
        else { P.oam[a - 1] = P.oam_latch; P.oam[a] = v; }
        P.oamadd = (P.oamadd + 1) & 0x3FF;
        break;
    }
    case 0x05: P.bgmode = v; break;
    case 0x06: P.mosaic = v; break;
    case 0x07: case 0x08: case 0x09: case 0x0A: P.bgsc[(reg & 0xFF) - 7] = v; break;
    case 0x0B: case 0x0C: P.bgnba[(reg & 0xFF) - 0x0B] = v; break;
    case 0x0D: case 0x0F: case 0x11: case 0x13: {
        int n = ((reg & 0xFF) - 0x0D) >> 1;
        P.hofs[n] = (v << 8) | (P.bgofs_latch & ~7) | ((P.hofs[n] >> 8) & 7);
        P.bgofs_latch = v;
        if (n == 0) { P.m7hofs = (v << 8) | P.m7_latch; P.m7_latch = v; }
        break;
    }
    case 0x0E: case 0x10: case 0x12: case 0x14: {
        int n = ((reg & 0xFF) - 0x0E) >> 1;
        P.vofs[n] = (v << 8) | P.bgofs_latch;
        P.bgofs_latch = v;
        if (n == 0) { P.m7vofs = (v << 8) | P.m7_latch; P.m7_latch = v; }
        break;
    }
    case 0x15: P.vmain = v; break;
    case 0x16: P.vmadd = (P.vmadd & 0xFF00) | v; P.vram_latch = vram_word(P.vmadd); break;
    case 0x17: P.vmadd = (P.vmadd & 0x00FF) | (v << 8); P.vram_latch = vram_word(P.vmadd); break;
    case 0x18: {
        u32 i = (vram_xlate(P.vmadd) * 2) & 0xFFFF;
        P.vram[i] = v;
        if (!(P.vmain & 0x80)) P.vmadd += vram_step();
        break;
    }
    case 0x19: {
        u32 i = (vram_xlate(P.vmadd) * 2 + 1) & 0xFFFF;
        P.vram[i] = v;
        if (P.vmain & 0x80) P.vmadd += vram_step();
        break;
    }
    case 0x1A: P.m7sel = v; break;
    case 0x1B: P.m7a = (v << 8) | P.m7_latch; P.m7_latch = v; break;
    case 0x1C: P.m7b = (v << 8) | P.m7_latch; P.m7_latch = v;
               P.mpy = (s32)(s16)P.m7a * (s32)(s8)v; break;
    case 0x1D: P.m7c = (v << 8) | P.m7_latch; P.m7_latch = v; break;
    case 0x1E: P.m7d = (v << 8) | P.m7_latch; P.m7_latch = v; break;
    case 0x1F: P.m7x = (v << 8) | P.m7_latch; P.m7_latch = v; break;
    case 0x20: P.m7y = (v << 8) | P.m7_latch; P.m7_latch = v; break;
    case 0x21: P.cgadd = v; P.cg_hi = 0; break;
    case 0x22:
        if (!P.cg_hi) P.cg_latch = v;
        else { P.cgram[P.cgadd] = ((v & 0x7F) << 8) | P.cg_latch; P.cgadd++; }
        P.cg_hi ^= 1;
        break;
    case 0x23: P.w12sel = v; break;
    case 0x24: P.w34sel = v; break;
    case 0x25: P.wobjsel = v; break;
    case 0x26: case 0x27: case 0x28: case 0x29: P.wh[(reg & 0xFF) - 0x26] = v; break;
    case 0x2A: P.wbglog = v; break;
    case 0x2B: P.wobjlog = v; break;
    case 0x2C: P.tm = v; break;
    case 0x2D: P.ts = v; break;
    case 0x2E: P.tmw = v; break;
    case 0x2F: P.tsw = v; break;
    case 0x30: P.cgwsel = v; break;
    case 0x31: P.cgadsub = v; break;
    case 0x32:
        if (v & 0x20) P.fixed_r = v & 31;
        if (v & 0x40) P.fixed_g = v & 31;
        if (v & 0x80) P.fixed_b = v & 31;
        break;
    case 0x33: P.setini = v; break;
    }
}

/* ------------------------------------------------------------ BG */
static inline int tile_pix(int bpp, u32 addr, int px, int py)
{
    const u8 *v = P.vram;
    int sh = 7 - px;
    u32 a = (addr + py * 2) & 0xFFFF;
    int c = ((v[a] >> sh) & 1) | (((v[a + 1] >> sh) & 1) << 1);
    if (bpp >= 4) {
        u32 b = (addr + 16 + py * 2) & 0xFFFF;
        c |= (((v[b] >> sh) & 1) << 2) | (((v[b + 1] >> sh) & 1) << 3);
    }
    if (bpp == 8) {
        u32 d = (addr + 32 + py * 2) & 0xFFFF, e = (addr + 48 + py * 2) & 0xFFFF;
        c |= (((v[d] >> sh) & 1) << 4) | (((v[d + 1] >> sh) & 1) << 5)
           | (((v[e] >> sh) & 1) << 6) | (((v[e + 1] >> sh) & 1) << 7);
    }
    return c;
}

static inline u16 map_entry(int n, int tx, int ty)
{
    int sc = P.bgsc[n];
    u32 base = (u32)(sc & 0xFC) << 9;
    int scx = sc & 1, scy = sc & 2;
    int sb = ((scx && (tx & 32)) ? 1 : 0) + ((scy && (ty & 32)) ? (scx ? 2 : 1) : 0);
    u32 a = (base + sb * 0x800 + (((ty & 31) * 32 + (tx & 31)) << 1)) & 0xFFFF;
    return P.vram[a] | (P.vram[a + 1] << 8);
}

static inline u16 cg_direct(int c, int pal)
{
    int r = ((c & 7) << 2) | ((pal & 1) << 1);
    int g = (((c >> 3) & 7) << 2) | (pal & 2);
    int b = (((c >> 6) & 3) << 3) | ((pal & 4));
    return r | (g << 5) | (b << 10);
}

static void render_bg(int n, int bpp, int y)
{
    int mode = P.bgmode & 7;
    u16 *lc = P.lc[n]; u8 *lp = P.lp[n];
    int hires = (mode == 5 || mode == 6);
    int big = hires ? 1 : ((P.bgmode >> (4 + n)) & 1);
    int tsh = big ? 4 : 3;
    int msz = ((P.mosaic >> n) & 1) ? (P.mosaic >> 4) + 1 : 1;
    int line = y + 1;
    int yy = msz > 1 ? line - ((line - 1) % msz) : line;
    u32 chr = (u32)(((n < 2 ? P.bgnba[0] : P.bgnba[1]) >> ((n & 1) * 4)) & 0xF) << 13;
    int pal_base = (mode == 0) ? n * 32 : 0;
    int opt = (mode == 2 || mode == 4 || mode == 6) && n < 2;
    int direct = (P.cgwsel & 1) && bpp == 8;
    int chr_bytes = bpp * 8;                    /* bytes per tile */
    int hofs = P.hofs[n] & 0x3FF, vofs = P.vofs[n] & 0x3FF;

    for (int x = 0; x < 256; x++) {
        int xs = msz > 1 ? x - (x % msz) : x;
        int h = hofs, v = vofs;
        if (opt) {
            int col = (xs + (hofs & 7)) >> 3;
            if (col > 0) {
                int bh = P.hofs[2], bv = P.vofs[2];
                int tx3 = (col - 1) + ((bh & ~7) >> 3), ty3 = bv >> 3;
                u16 he = map_entry(2, tx3, ty3);
                int en = n == 0 ? 0x2000 : 0x4000;
                if (mode == 4) {
                    if (he & en) {
                        if (he & 0x8000) v = he & 0x3FF;
                        else h = (he & 0x3F8) | (hofs & 7);
                    }
                } else {
                    u16 ve = map_entry(2, tx3, ty3 + 1);
                    if (he & en) h = (he & 0x3F8) | (hofs & 7);
                    if (ve & en) v = ve & 0x3FF;
                }
            }
        }
        int sx = hires ? (xs * 2 + 1 + h * 2) : (xs + h);
        int sy = yy + v;
        int tx = sx >> tsh, ty = sy >> tsh;
        u16 e = map_entry(n, tx, ty);
        int ix = sx & ((1 << tsh) - 1), iy = sy & ((1 << tsh) - 1);
        if (e & 0x4000) ix = ((1 << tsh) - 1) - ix;
        if (e & 0x8000) iy = ((1 << tsh) - 1) - iy;
        int ch = e & 0x3FF;
        if (big) { ch += (ix >> 3) + ((iy >> 3) << 4); }
        ix &= 7; iy &= 7;
        int c = tile_pix(bpp, chr + (u32)ch * chr_bytes, ix, iy);
        if (!c) { lp[x] = 0; continue; }
        int pal = (e >> 10) & 7;
        if (direct) lc[x] = cg_direct(c, pal);
        else if (bpp == 2) lc[x] = P.cgram[(pal_base + (pal << 2) + c) & 0xFF];
        else if (bpp == 4) lc[x] = P.cgram[((pal << 4) + c) & 0xFF];
        else lc[x] = P.cgram[c];
        lp[x] = ((e >> 13) & 1) + 1;
    }
}

static void render_mode7(int y, int extbg)
{
    u16 *lc = P.lc[0]; u8 *lp = P.lp[0];
    u16 *lc2 = P.lc[1]; u8 *lp2 = P.lp[1];
    int hf = P.m7sel & 1, vf = (P.m7sel >> 1) & 1, rep = (P.m7sel >> 6) & 3;
    int a = (s16)P.m7a, b = (s16)P.m7b, c = (s16)P.m7c, d = (s16)P.m7d;
    int cx = sext13(P.m7x), cy = sext13(P.m7y);
    int hofs = sext13(P.m7hofs), vofs = sext13(P.m7vofs);
    int line = y + 1;
    int yy = vf ? 255 - line : line;
    #define CLIP(n) (((n) & 0x2000) ? ((n) | ~1023) : ((n) & 1023))
    int ox = hofs - cx, oy = vofs - cy;
    ox = CLIP(ox); oy = CLIP(oy);
    int msz = (P.mosaic & 1) ? (P.mosaic >> 4) + 1 : 1;
    (void)msz;
    s32 org_x = ((a * ox) & ~63) + ((b * oy) & ~63) + ((b * yy) & ~63) + (cx << 8);
    s32 org_y = ((c * ox) & ~63) + ((d * oy) & ~63) + ((d * yy) & ~63) + (cy << 8);
    for (int x = 0; x < 256; x++) {
        int xx = hf ? 255 - x : x;
        int px = (org_x + a * xx) >> 8, py = (org_y + c * xx) >> 8;
        int tile, col;
        int outside = (px | py) & ~1023;
        if (outside && rep == 2) { lp[x] = 0; lp2[x] = 0; continue; }
        if (outside && rep == 3) tile = 0;
        else tile = P.vram[((((py >> 3) & 127) << 7) + ((px >> 3) & 127)) << 1];
        col = P.vram[(tile * 128 + ((py & 7) << 4) + ((px & 7) << 1) + 1) & 0xFFFF];
        if (extbg) {
            int c7 = col & 0x7F;
            if (c7) { lc2[x] = P.cgram[c7]; lp2[x] = (col >> 7) + 1; } else lp2[x] = 0;
        }
        if (!col) { lp[x] = 0; continue; }
        lc[x] = (P.cgwsel & 1) ? cg_direct(col, 0) : P.cgram[col];
        lp[x] = 1;
    }
}

/* ------------------------------------------------------------ sprites */
static const u8 obj_w[8][2] = { {8,16},{8,32},{8,64},{16,32},{16,64},{32,64},{16,32},{16,32} };
static const u8 obj_h[8][2] = { {8,16},{8,32},{8,64},{16,32},{16,64},{32,64},{32,64},{32,32} };

static void render_sprites(int y)
{
    u16 *lc = P.lc[4]; u8 *lp = P.lp[4];
    memset(lp, 0, 256);
    int sz = P.obsel >> 5;
    u32 base0 = (u32)(P.obsel & 7) << 14;
    u32 base1 = base0 + ((u32)(((P.obsel >> 3) & 3) + 1) << 13);
    int first = P.oam_priority ? ((P.oam_reload >> 1) & 0x7F) : 0;
    int idx[32], cnt = 0;
    int scan = y;           /* sprite top is displayed on scanline Y+1 == row Y */
    for (int i = 0; i < 128 && cnt < 32; i++) {
        int s = (first + i) & 127;
        const u8 *o = &P.oam[s * 4];
        int hi = (P.oam[512 + (s >> 2)] >> ((s & 3) * 2)) & 3;
        int big = (hi >> 1) & 1;
        int h = obj_h[sz][big], w = obj_w[sz][big];
        int x = o[0] | ((hi & 1) << 8);
        if (x >= 256) x -= 512;
        if (x <= -w) continue;
        int dy = (scan - o[1]) & 0xFF;
        if (dy >= h) continue;
        idx[cnt++] = s;
    }
    int tiles = 0;
    for (int k = 0; k < cnt; k++) {
        int s = idx[k];
        const u8 *o = &P.oam[s * 4];
        int hi = (P.oam[512 + (s >> 2)] >> ((s & 3) * 2)) & 3;
        int big = (hi >> 1) & 1;
        int h = obj_h[sz][big], w = obj_w[sz][big];
        int x = o[0] | ((hi & 1) << 8);
        if (x >= 256) x -= 512;
        int dy = (scan - o[1]) & 0xFF;
        u8 attr = o[3];
        int hflip = attr & 0x40, vflip = attr & 0x80;
        int pal = (attr >> 1) & 7, pri = (attr >> 4) & 3;
        if (vflip) dy = h - 1 - dy;
        int trow = dy >> 3, fy = dy & 7;
        u32 base = (attr & 1) ? base1 : base0;
        int tw = w >> 3;
        for (int tc = 0; tc < tw; tc++) {
            if (++tiles > 34) return;
            int col = hflip ? tw - 1 - tc : tc;
            int tile = (o[2] & 0xF0) | (((o[2] & 0x0F) + col) & 0x0F);
            tile = (tile + (trow << 4)) & 0xFF;
            u32 addr = base + tile * 32;
            int tx = x + tc * 8;
            if (tx <= -8 || tx >= 256) continue;
            for (int px = 0; px < 8; px++) {
                int sx = tx + px;
                if (sx < 0 || sx > 255 || lp[sx]) continue;
                int c = tile_pix(4, addr, hflip ? 7 - px : px, fy);
                if (!c) continue;
                lc[sx] = P.cgram[128 + (pal << 4) + c];
                lp[sx] = (pri + 1) | (pal >= 4 ? 0x10 : 0);
            }
        }
    }
}

/* ------------------------------------------------------------ windows */
static void win_region(u8 *out, int w1en, int w1inv, int w2en, int w2inv, int logic)
{
    if (!w1en && !w2en) { memset(out, 0, 256); return; }
    for (int x = 0; x < 256; x++) {
        int a = (x >= P.wh[0] && x <= P.wh[1]) ^ w1inv;
        int b = (x >= P.wh[2] && x <= P.wh[3]) ^ w2inv;
        int r;
        if (w1en && !w2en) r = a;
        else if (!w1en && w2en) r = b;
        else switch (logic) { case 0: r = a | b; break; case 1: r = a & b; break;
                              case 2: r = a ^ b; break; default: r = !(a ^ b); }
        out[x] = r;
    }
}

/* ------------------------------------------------------------ compose */
#define BL(n, p) ((n) * 4 + (p))
#define OB(p)    (16 + (p))
static const u8 ord0[] = { OB(3), BL(0,1), BL(1,1), OB(2), BL(0,0), BL(1,0), OB(1), BL(2,1), BL(3,1), OB(0), BL(2,0), BL(3,0), 255 };
static const u8 ord1[] = { OB(3), BL(0,1), BL(1,1), OB(2), BL(0,0), BL(1,0), OB(1), BL(2,1), OB(0), BL(2,0), 255 };
static const u8 ord1b[] = { BL(2,1), OB(3), BL(0,1), BL(1,1), OB(2), BL(0,0), BL(1,0), OB(1), OB(0), BL(2,0), 255 };
static const u8 ord2[] = { OB(3), BL(0,1), OB(2), BL(1,1), OB(1), BL(0,0), OB(0), BL(1,0), 255 };
static const u8 ord6[] = { OB(3), BL(0,1), OB(2), OB(1), BL(0,0), OB(0), 255 };
static const u8 ord7[] = { OB(3), OB(2), OB(1), BL(0,0), OB(0), 255 };
static const u8 ord7x[] = { OB(3), OB(2), BL(1,1), OB(1), BL(0,0), OB(0), BL(1,0), 255 };

static const u8 *order_for(void)
{
    int m = P.bgmode & 7;
    switch (m) {
    case 0: return ord0;
    case 1: return (P.bgmode & 8) ? ord1b : ord1;
    case 6: return ord6;
    case 7: return (P.setini & 0x40) ? ord7x : ord7;
    default: return ord2;
    }
}

/* returns 15-bit colour; *layer = 0..4 or 5 for backdrop; *mathok = obj palette >=4 */
static inline u16 pick(const u8 *ord, int x, int enable, const u8 (*win)[256], int winen, int *layer, int *objm)
{
    for (const u8 *o = ord; *o != 255; o++) {
        int l = *o >> 2, pr = *o & 3;
        if (!(enable & (1 << l))) continue;
        u8 v = P.lp[l][x];
        if (!v || (v & 7) != pr + 1) continue;
        if ((winen & (1 << l)) && win[l][x]) continue;
        *layer = l;
        *objm = (l == 4) ? ((v & 0x10) != 0) : 1;
        return P.lc[l][x];
    }
    *layer = 5; *objm = 1;
    return P.cgram[0];
}

void ppu_render_line(int y)
{
    u32 *row = &P.fb[y * FB_W];
    if (P.inidisp & 0x80) {
        for (int x = 0; x < FB_W; x++) row[x] = 0xFF000000;
        return;
    }
    int mode = P.bgmode & 7;
    int en = P.tm | P.ts;
    switch (mode) {
    case 0: for (int n = 0; n < 4; n++) if (en & (1 << n)) render_bg(n, 2, y); break;
    case 1: if (en & 1) render_bg(0, 4, y); if (en & 2) render_bg(1, 4, y); if (en & 4) render_bg(2, 2, y); break;
    case 2: if (en & 1) render_bg(0, 4, y); if (en & 2) render_bg(1, 4, y); break;
    case 3: if (en & 1) render_bg(0, 8, y); if (en & 2) render_bg(1, 4, y); break;
    case 4: if (en & 1) render_bg(0, 8, y); if (en & 2) render_bg(1, 2, y); break;
    case 5: if (en & 1) render_bg(0, 4, y); if (en & 2) render_bg(1, 2, y); break;
    case 6: if (en & 1) render_bg(0, 4, y); break;
    case 7: if (en & 3) render_mode7(y, (P.setini & 0x40) != 0); break;
    }
    if (en & 0x10) render_sprites(y); else memset(P.lp[4], 0, 256);
    for (int n = 0; n < 5; n++) {
        if (!(en & (1 << n)) && n < 4) memset(P.lp[n], 0, 256);
    }

    /* windows */
    static u8 win[6][256];
    {
        win_region(win[0], (P.w12sel >> 1) & 1, P.w12sel & 1, (P.w12sel >> 3) & 1, (P.w12sel >> 2) & 1, P.wbglog & 3);
        win_region(win[1], (P.w12sel >> 5) & 1, (P.w12sel >> 4) & 1, (P.w12sel >> 7) & 1, (P.w12sel >> 6) & 1, (P.wbglog >> 2) & 3);
        win_region(win[2], (P.w34sel >> 1) & 1, P.w34sel & 1, (P.w34sel >> 3) & 1, (P.w34sel >> 2) & 1, (P.wbglog >> 4) & 3);
        win_region(win[3], (P.w34sel >> 5) & 1, (P.w34sel >> 4) & 1, (P.w34sel >> 7) & 1, (P.w34sel >> 6) & 1, (P.wbglog >> 6) & 3);
        win_region(win[4], (P.wobjsel >> 1) & 1, P.wobjsel & 1, (P.wobjsel >> 3) & 1, (P.wobjsel >> 2) & 1, P.wobjlog & 3);
        win_region(win[5], (P.wobjsel >> 5) & 1, (P.wobjsel >> 4) & 1, (P.wobjsel >> 7) & 1, (P.wobjsel >> 6) & 1, (P.wobjlog >> 2) & 3);
    }

    const u8 *ord = order_for();
    int bright = P.inidisp & 15;
    int math_on = (P.cgadsub & 0x3F) != 0;
    int use_sub = (P.cgwsel >> 1) & 1;
    u16 fixed = P.fixed_r | (P.fixed_g << 5) | (P.fixed_b << 10);
    int sub = (P.cgadsub & 0x80) != 0, half = (P.cgadsub & 0x40) != 0;
    int clipmode = (P.cgwsel >> 6) & 3, prevmode = (P.cgwsel >> 4) & 3;

    for (int x = 0; x < FB_W; x++) {
        int layer, objm;
        u16 col = pick(ord, x, P.tm, (const u8 (*)[256])win, P.tmw, &layer, &objm);
        int cw = win[5][x];
        int clip = clipmode == 3 || (clipmode == 1 && !cw) || (clipmode == 2 && cw);
        int prevent = prevmode == 3 || (prevmode == 1 && !cw) || (prevmode == 2 && cw);
        if (clip) col = 0;
        if (math_on && !prevent && (P.cgadsub & (1 << layer)) && objm) {
            u16 scol; int sl = 5, so;
            int sub_backdrop = 0;
            if (use_sub) {
                scol = pick(ord, x, P.ts, (const u8 (*)[256])win, P.tsw, &sl, &so);
                if (sl == 5) { scol = fixed; sub_backdrop = 1; }
            } else scol = fixed;
            int h = half && !sub_backdrop;
            int r1 = col & 31, g1 = (col >> 5) & 31, b1 = (col >> 10) & 31;
            int r2 = scol & 31, g2 = (scol >> 5) & 31, b2 = (scol >> 10) & 31;
            if (!sub) {
                r1 += r2; g1 += g2; b1 += b2;
                if (h) { r1 >>= 1; g1 >>= 1; b1 >>= 1; }
                if (r1 > 31) r1 = 31; if (g1 > 31) g1 = 31; if (b1 > 31) b1 = 31;
            } else {
                r1 -= r2; g1 -= g2; b1 -= b2;
                if (r1 < 0) r1 = 0; if (g1 < 0) g1 = 0; if (b1 < 0) b1 = 0;
                if (h) { r1 >>= 1; g1 >>= 1; b1 >>= 1; }
            }
            col = r1 | (g1 << 5) | (b1 << 10);
        }
        int r = col & 31, g = (col >> 5) & 31, b = (col >> 10) & 31;
        if (bright != 15) { r = r * bright / 15; g = g * bright / 15; b = b * bright / 15; }
        r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
        row[x] = 0xFF000000u | (b << 16) | (g << 8) | r;
    }
}
