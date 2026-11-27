/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* sdd1.c - S-DD1 graphics decompressor and its ROM mapper.
 *
 * Stream model: an adaptive binary context coder driven by Golomb-coded run lengths.
 *  - Each of 32 contexts holds a state (0..32) and a most-probable-symbol bit.
 *  - A state names a Golomb parameter k (0..7); all contexts that share k draw from one
 *    run counter, so runs are consumed in stream order.
 *  - A codeword is one flag bit: 0 = a "long run" of 2^k most-probable symbols, 1 = k more
 *    bits giving a short run of MPS followed by one LPS.
 *  - Decoded bits are distributed over the bit-planes of the tile data in one of four
 *    layouts selected by the stream header.
 */
#include "sfc.h"
#include <string.h>

/* state table: Golomb parameter, next state after MPS-run / after LPS */
static const struct { u8 k, mps, lps; } T[33] = {
    {0,25,25},{0, 2, 1},{0, 3, 1},{0, 4, 2},{0, 5, 3},{1, 6, 4},{1, 7, 5},{1, 8, 6},{1, 9, 7},
    {2,10, 8},{2,11, 9},{2,12,10},{2,13,11},{3,14,12},{3,15,13},{3,16,14},{3,17,15},{4,18,16},
    {4,19,17},{5,20,18},{5,21,19},{6,22,20},{6,23,21},{7,24,22},{7,24,23},{0,26, 1},{1,27, 2},
    {2,28, 4},{3,29, 8},{4,30,12},{5,31,16},{6,32,18},{7,24,22}
};

typedef struct {
    const u8 *src;
    u32 bitpos;                 /* absolute bit index into src (MSB first) */
    u8  state[32], mps[32];
    u16 hist[8];                /* previous bits of each plane */
    int left[8], advance[8], live[8];   /* per-k run: MPS symbols left, ends with state advance (else LPS), in progress */
    int layout, hi_mask, lo_mask;
    int plane, count;
    u8  held;
} Dec;

static Dec Z;

static u32 getbits(int n)
{
    u32 v = 0;
    while (n--) {
        u8 b = Z.src[Z.bitpos >> 3];
        v = (v << 1) | ((b >> (7 - (Z.bitpos & 7))) & 1);
        Z.bitpos++;
    }
    return v;
}

static int rev7(int x)
{
    int r = 0;
    for (int i = 0; i < 7; i++) if (x & (1 << i)) r |= 1 << (6 - i);
    return r;
}

/* 0 = plain MPS, 1 = LPS, 2 = last MPS of a long run (state advances) */
static int golomb(int k)
{
    if (!Z.live[k]) {
        Z.live[k] = 1;
        if (getbits(1) == 0) { Z.left[k] = 1 << k; Z.advance[k] = 1; }
        else {
            int d = (int)getbits(k);
            int idx = (d << (7 - k)) | (0x7F >> k);
            Z.left[k] = 128 - rev7(idx) - 1;     /* MPS symbols before the LPS */
            Z.advance[k] = 0;
        }
    }
    if (Z.left[k] > 0) {
        if (--Z.left[k] == 0 && Z.advance[k]) { Z.live[k] = 0; return 2; }
        return 0;
    }
    Z.live[k] = 0;
    return 1;
}

static int plane_bit(int pl)
{
    int ctx = ((pl & 1) << 4) | ((Z.hist[pl] & Z.hi_mask) >> 5) | (Z.hist[pl] & Z.lo_mask);
    int st = Z.state[ctx], bit;
    int g = golomb(T[st].k);
    if (g == 1) {
        Z.state[ctx] = T[st].lps;
        if (st < 2) Z.mps[ctx] ^= 1;
        bit = st < 2 ? Z.mps[ctx] : Z.mps[ctx] ^ 1;
    } else {
        if (g == 2) Z.state[ctx] = T[st].mps;
        bit = Z.mps[ctx];
    }
    Z.hist[pl] = (u16)((Z.hist[pl] << 1) | bit);
    return bit;
}

static void dec_init(const u8 *in)
{
    static const int hi[4] = { 0x01C0, 0x0180, 0x00C0, 0x0180 }, lo[4] = { 1, 1, 1, 3 };
    memset(&Z, 0, sizeof Z);
    Z.src = in;
    Z.layout = in[0] >> 6;
    Z.hi_mask = hi[(in[0] >> 4) & 3];
    Z.lo_mask = lo[(in[0] >> 4) & 3];
    Z.bitpos = 4;                                /* header nibble consumed; data starts at bit 3 of byte 0 */
}

static u8 dec_byte(void)
{
    u8 out = 0;
    if (Z.layout == 3) {
        for (int p = 0; p < 8; p++) if (plane_bit(p)) out |= 1 << p;
        return out;
    }
    /* layouts 0..2 emit a pair of bytes (two planes) at a time, interleaved bit by bit */
    int odd = Z.count & 1;
    Z.count++;
    if (!odd) {
        u8 hi = 0;
        for (int b = 0x80; b; b >>= 1) {
            if (plane_bit(Z.plane))     out |= b;
            if (plane_bit(Z.plane + 1)) hi  |= b;
        }
        Z.held = hi;
        return out;
    }
    if ((Z.count & 15) == 0) {
        if (Z.layout == 1) Z.plane = (Z.plane + 2) & 7;
        else if (Z.layout == 2) Z.plane ^= 2;
    }
    return Z.held;
}

/* ------------------------------------------------------------------ mapper */
static u8 en, arm, bank[4] = { 0, 1, 2, 3 };

static u8 *rom_ptr(u32 a, int *mapped)
{
    u32 b = (a >> 16) & 0xFF, o = a & 0xFFFF, idx;
    *mapped = 1;
    if (b >= 0xC0) idx = ((u32)(bank[(b >> 4) & 3] & 7) << 20) | ((b & 0x0F) << 16) | o;
    else if ((b & 0x7F) < 0x40 && o >= 0x8000) {
        u32 bb = b & 0x3F;
        if (bb < 0x20) idx = (bb << 15) | (o & 0x7FFF);
        else idx = ((u32)(bank[2 + ((bb >> 4) & 1)] & 7) << 20) | ((bb & 0x0F) << 15) | (o & 0x7FFF);
    } else { *mapped = 0; return 0; }
    return &S.cart.rom[idx & S.cart.rom_mask];
}

int sdd1_dma_begin(int ch, u32 addr)
{
    int m; u8 *p;
    if (!S.cart.sdd1 || !(en & (1 << ch)) || !(arm & (1 << ch))) return 0;
    p = rom_ptr(addr, &m);
    if (!m) return 0;
    arm &= ~(1 << ch);
    dec_init(p);
    return 1;
}

u8 sdd1_byte(void) { return dec_byte(); }

void sdd1_reset(void)
{
    en = arm = 0;
    for (int i = 0; i < 4; i++) bank[i] = i;
}

int sdd1_read(u32 addr, u8 *v)
{
    u32 b = (addr >> 16) & 0xFF, o = addr & 0xFFFF;
    int m;
    if ((b & 0x7F) < 0x40 && o >= 0x4800 && o < 0x4808) {
        *v = o == 0x4800 ? en : o == 0x4801 ? arm : o >= 0x4804 ? bank[o - 0x4804] : 0;
        return 1;
    }
    u8 *p = rom_ptr(addr, &m);
    if (!m) return 0;
    *v = *p;
    return 1;
}

int sdd1_write(u32 addr, u8 v)
{
    u32 b = (addr >> 16) & 0xFF, o = addr & 0xFFFF;
    if ((b & 0x7F) < 0x40 && o >= 0x4800 && o < 0x4808) {
        if (o == 0x4800) en = v;
        else if (o == 0x4801) arm = v;
        else if (o >= 0x4804) bank[o - 0x4804] = v & 7;
        return 1;
    }
    return 0;
}

int sdd1_state(u8 *p, int save)
{
    u8 *s = p;
    if (save) { *p++ = en; *p++ = arm; memcpy(p, bank, 4); } else { en = *p++; arm = *p++; memcpy(bank, p, 4); }
    return (int)(p + 4 - s);
}
