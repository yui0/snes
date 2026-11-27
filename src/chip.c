/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* chip.c - cartridge coprocessors: Super FX (GSU), OBC-1, and dispatch to the
 * per-chip modules (sa1.c, sdd1.c, cx4.c, upd77.c, dsp1.c). */
#include "sfc.h"
#include <string.h>

/* ================================================================ Super FX (GSU) */
#define F_Z   0x0002
#define F_CY  0x0004
#define F_S   0x0008
#define F_OV  0x0010
#define F_G   0x0020
#define F_A1  0x0100
#define F_A2  0x0200
#define F_B   0x1000
#define F_IRQ 0x8000

static struct {
    u16 r[16];
    u16 sfr;
    u8  pbr, rombr, rambr, cfgr, scbr, scmr, colr, por, bramr;
    u16 cbr;
    int sreg, dreg;
    u16 ramaddr;
    int delay; u16 target;
    int nat, pend_pbr;      /* natural R15 after fetches; pending PBR for LJMP (-1 = none) */
    u8  cache[512];
} G;

static inline u8 *gram(u32 off) { return &S.cart.sram[off & S.cart.sram_mask]; }

static u8 gsu_rom_byte(u32 bank, u16 off)
{
    bank &= 0x7F;
    if (bank < 0x40) return S.cart.rom[(((bank << 15) | (off & 0x7FFF))) & S.cart.rom_mask];
    if (bank < 0x60) return S.cart.rom[(((bank - 0x40) << 16) | off) & S.cart.rom_mask];
    if (bank == 0x70 || bank == 0x71) return *gram(((bank & 1) << 16) | off);
    return 0;
}

static inline u8 gsu_fetch(void)
{
    u8 v = gsu_rom_byte(G.pbr, G.r[15]);
    G.r[15]++;
    G.nat = G.r[15];
    return v;
}

static inline void gsu_zs(u16 v)
{
    G.sfr = (G.sfr & ~(F_Z | F_S)) | (v ? 0 : F_Z) | ((v & 0x8000) ? F_S : 0);
}
static inline void gsu_setc(int c) { if (c) G.sfr |= F_CY; else G.sfr &= ~F_CY; }
static inline void gsu_setov(int c) { if (c) G.sfr |= F_OV; else G.sfr &= ~F_OV; }

static int gsu_bpp(void) { static const u8 t[4] = { 2, 4, 4, 8 }; return t[G.scmr & 3]; }

static u32 gsu_pix_addr(int x, int y, int bpp)
{
    int ht = ((G.scmr >> 2) & 1) | ((G.scmr >> 4) & 2);
    u32 cn;
    switch (ht) {
    case 0:  cn = (x >> 3) * 16 + (y >> 3); break;
    case 1:  cn = (x >> 3) * 20 + (y >> 3); break;
    case 2:  cn = (x >> 3) * 24 + (y >> 3); break;
    default: cn = ((y & 0x80) ? 0x200 : 0) + ((x & 0x80) ? 0x100 : 0) + ((y & 0x78) << 1) + ((x & 0x78) >> 3); break;
    }
    return ((u32)G.scbr << 10) + cn * (bpp * 8) + (y & 7) * 2;
}

static void gsu_plot(int x, int y)
{
    int bpp = gsu_bpp();
    u8 c = G.colr;
    x &= 0xFF; y &= 0xFF;
    if (G.por & 2 && bpp < 8) { if ((x ^ y) & 1) c >>= 4; c &= 0x0F; }
    if (!(G.por & 1)) {
        u8 m = (bpp == 8 && !(G.por & 8)) ? 0xFF : (bpp == 8 ? 0x0F : (1 << bpp) - 1);
        if (!(c & m)) return;
    }
    u32 a = gsu_pix_addr(x, y, bpp);
    int bit = 7 - (x & 7);
    for (int k = 0; k < bpp; k++) {
        u8 *p = gram(a + (k >> 1) * 16 + (k & 1));
        *p = (*p & ~(1 << bit)) | (((c >> k) & 1) << bit);
    }
}

static u8 gsu_rpix(int x, int y)
{
    int bpp = gsu_bpp();
    u32 a = gsu_pix_addr(x & 0xFF, y & 0xFF, bpp);
    int bit = 7 - (x & 7); u8 c = 0;
    for (int k = 0; k < bpp; k++) c |= ((*gram(a + (k >> 1) * 16 + (k & 1)) >> bit) & 1) << k;
    return c;
}

static inline u16 gram16(u32 a) { return *gram(a) | (*gram(a + 1) << 8); }
static inline void gram_w16(u32 a, u16 v) { *gram(a) = v; *gram(a + 1) = v >> 8; }

static void gsu_stop(void)
{
    G.sfr &= ~F_G;
    G.sfr |= F_IRQ;
    if (!(G.cfgr & 0x80)) S.cpu.irq_line = 1;
}

#define SR (G.r[G.sreg])
#define DR (G.r[G.dreg])
#define RESET() do { G.sfr &= ~(F_A1 | F_A2 | F_B); G.sreg = G.dreg = 0; } while (0)

static void gsu_branch(int cond)
{
    s8 o = (s8)gsu_fetch();
    if (cond) { G.target = G.r[15] + o; G.delay = 1; }
}

static void gsu_step(void)
{
    u8 op = gsu_fetch();
    int alt = (G.sfr >> 8) & 3;
    int n = op & 15;
    switch (op >> 4) {
    case 0x0:
        switch (op) {
        case 0x00: gsu_stop(); RESET(); return;
        case 0x01: break;
        case 0x02: G.cbr = G.r[15] & 0xFFF0; break;
        case 0x03: gsu_setc(SR & 1); DR = SR >> 1; gsu_zs(DR); break;
        case 0x04: { int c = G.sfr & F_CY; gsu_setc(SR & 0x8000); DR = (SR << 1) | (c ? 1 : 0); gsu_zs(DR); break; }
        case 0x05: gsu_branch(1); return;
        case 0x06: gsu_branch(!(!!(G.sfr & F_S) ^ !!(G.sfr & F_OV))); return;
        case 0x07: gsu_branch(!!(G.sfr & F_S) ^ !!(G.sfr & F_OV)); return;
        case 0x08: gsu_branch(!(G.sfr & F_Z)); return;
        case 0x09: gsu_branch(G.sfr & F_Z); return;
        case 0x0A: gsu_branch(!(G.sfr & F_S)); return;
        case 0x0B: gsu_branch(G.sfr & F_S); return;
        case 0x0C: gsu_branch(!(G.sfr & F_CY)); return;
        case 0x0D: gsu_branch(G.sfr & F_CY); return;
        case 0x0E: gsu_branch(!(G.sfr & F_OV)); return;
        default:   gsu_branch(G.sfr & F_OV); return;
        }
        break;
    case 0x1:   /* TO / MOVE */
        if (G.sfr & F_B) { G.r[n] = SR; RESET(); return; }
        G.dreg = n; return;
    case 0x2:   /* WITH */
        G.sreg = G.dreg = n; G.sfr |= F_B; return;
    case 0x3:
        if (op <= 0x3B) {       /* STW / STB (Rn) */
            G.ramaddr = G.r[n];
            if (alt & 1) *gram(G.ramaddr) = SR; else gram_w16(G.ramaddr, SR);
        } else if (op == 0x3C) {    /* LOOP */
            G.r[12]--; gsu_zs(G.r[12]);
            if (G.r[12]) { G.target = G.r[13]; G.delay = 1; }
        } else { G.sfr |= (op == 0x3D ? F_A1 : op == 0x3E ? F_A2 : (F_A1 | F_A2)); return; }
        break;
    case 0x4:
        if (op <= 0x4B) {       /* LDW / LDB (Rn) */
            G.ramaddr = G.r[n];
            if (alt & 1) DR = *gram(G.ramaddr); else DR = gram16(G.ramaddr);
        } else if (op == 0x4C) {    /* PLOT / RPIX */
            if (alt & 1) { DR = gsu_rpix(G.r[1], G.r[2]); gsu_zs(DR); }
            else { gsu_plot(G.r[1], G.r[2]); G.r[1]++; }
        } else if (op == 0x4D) { DR = (SR >> 8) | (SR << 8); gsu_zs(DR); }
        else if (op == 0x4E) {      /* COLOR / CMODE */
            if (alt & 1) G.por = SR & 0x1F;
            else {
                u8 c = SR;
                if (G.por & 4) c = (G.colr & 0xF0) | (c >> 4);
                else if (G.por & 8) c = (G.colr & 0xF0) | (c & 0x0F);
                G.colr = c;
            }
        } else { DR = ~SR; gsu_zs(DR); }
        break;
    case 0x5: {                 /* ADD / ADC */
        u32 o = (alt & 2) ? (u32)n : G.r[n], s = SR;
        u32 c = ((alt & 1) && (G.sfr & F_CY)) ? 1 : 0;
        u32 r = s + o + c;
        gsu_setov(~(s ^ o) & (s ^ r) & 0x8000); gsu_setc(r > 0xFFFF);
        DR = r; gsu_zs(DR); break; }
    case 0x6: {                 /* SUB / SBC / CMP */
        u32 o = (alt & 2) && alt != 3 ? (u32)n : G.r[n], s = SR;
        u32 b = (alt == 1 && !(G.sfr & F_CY)) ? 1 : 0;
        s32 r = (s32)s - (s32)o - (s32)b;
        gsu_setov((s ^ o) & (s ^ (u32)r) & 0x8000); gsu_setc(r >= 0);
        if (alt != 3) DR = r;
        gsu_zs((u16)r); break; }
    case 0x7:
        if (op == 0x70) {       /* MERGE */
            G.r[0] = (G.r[7] & 0xFF00) | (G.r[8] >> 8);
            G.sfr = (G.sfr & ~(F_Z | F_S | F_OV | F_CY)) | (!(G.r[0] & 0xF0F0) ? F_Z : 0) | ((G.r[0] & 0x8080) ? F_S : 0)
                  | ((G.r[0] & 0xC0C0) ? F_OV : 0) | ((G.r[0] & 0xE0E0) ? F_CY : 0);
        } else {                /* AND / BIC */
            u16 o = (alt & 2) ? n : G.r[n];
            DR = (alt & 1) ? SR & ~o : SR & o; gsu_zs(DR);
        }
        break;
    case 0x8: {                 /* MULT / UMULT */
        u32 o = (alt & 2) ? (u32)n : G.r[n];
        if (alt & 1) DR = (u8)SR * (u8)o; else DR = (s8)SR * (s8)o;
        gsu_zs(DR); break; }
    case 0x9:
        switch (op) {
        case 0x90: gram_w16(G.ramaddr, SR); break;                  /* SBK */
        case 0x91: case 0x92: case 0x93: case 0x94: G.r[11] = G.r[15] + n; break;   /* LINK */
        case 0x95: DR = (s8)SR; gsu_zs(DR); break;
        case 0x96:
            gsu_setc(SR & 1);
            DR = (alt & 1) ? (SR == 0xFFFF ? 0 : (s16)SR >> 1) : (s16)SR >> 1; gsu_zs(DR); break;
        case 0x97: { int c = G.sfr & F_CY; gsu_setc(SR & 1); DR = (SR >> 1) | (c ? 0x8000 : 0); gsu_zs(DR); break; }
        case 0x9E: DR = SR & 0xFF; G.sfr = (G.sfr & ~(F_Z | F_S)) | (DR ? 0 : F_Z) | ((DR & 0x80) ? F_S : 0); break;
        case 0x9F: {
            s32 t = (s32)(s16)SR * (s32)(s16)G.r[6];
            if (alt & 1) { G.r[4] = t; }
            gsu_setc((t >> 15) & 1); DR = t >> 16; gsu_zs(DR); break; }
        default:                /* 98-9D JMP / LJMP */
            if (alt & 1) { G.pend_pbr = SR & 0x7F; G.target = G.r[n]; G.delay = 1; }
            else { G.target = G.r[n]; G.delay = 1; }
            break;
        }
        break;
    case 0xA:
        if (alt == 0) { DR = 0; G.r[n] = (s8)gsu_fetch(); }          /* IBT */
        else if (alt == 1) { u8 y = gsu_fetch(); G.ramaddr = y << 1; G.r[n] = gram16(G.ramaddr); }   /* LMS */
        else if (alt == 2) { u8 y = gsu_fetch(); G.ramaddr = y << 1; gram_w16(G.ramaddr, G.r[n]); } /* SMS */
        else { G.r[n] = (s8)gsu_fetch(); }
        break;
    case 0xB:                   /* FROM / MOVES */
        if (G.sfr & F_B) {
            DR = G.r[n];
            gsu_setov(G.r[n] & 0x80); G.sfr = (G.sfr & ~(F_S | F_Z)) | ((G.r[n] & 0x8000) ? F_S : 0) | (G.r[n] ? 0 : F_Z);
            RESET(); return;
        }
        G.sreg = n; return;
    case 0xC:
        if (op == 0xC0) { DR = SR >> 8; G.sfr = (G.sfr & ~(F_Z | F_S)) | (DR ? 0 : F_Z) | ((DR & 0x80) ? F_S : 0); }
        else {                  /* OR / XOR */
            u16 o = (alt & 2) ? n : G.r[n];
            DR = (alt & 1) ? SR ^ o : SR | o; gsu_zs(DR);
        }
        break;
    case 0xD:
        if (op == 0xDF) {
            u8 b = gsu_rom_byte(G.rombr, G.r[14]);
            if (alt == 2) G.rambr = SR & 1;
            else if (alt == 3) G.rombr = SR;
            else G.colr = b;
        } else { G.r[n]++; gsu_zs(G.r[n]); }
        break;
    case 0xE:
        if (op == 0xEF) {       /* GETB family */
            u8 b = gsu_rom_byte(G.rombr, G.r[14]);
            if (alt == 0) DR = b;
            else if (alt == 1) DR = (DR & 0xFF) | (b << 8);
            else if (alt == 2) DR = (DR & 0xFF00) | b;
            else DR = (s8)b;
        } else { G.r[n]--; gsu_zs(G.r[n]); }
        break;
    default:                    /* 0xF0-0xFF: IWT / LM / SM */
        if (alt == 0 || alt == 3) { u16 v = gsu_fetch(); v |= gsu_fetch() << 8; G.r[n] = v; }
        else if (alt == 1) { u16 a = gsu_fetch(); a |= gsu_fetch() << 8; G.ramaddr = a; G.r[n] = gram16(a); }
        else { u16 a = gsu_fetch(); a |= gsu_fetch() << 8; G.ramaddr = a; gram_w16(a, G.r[n]); }
        break;
    }
    RESET();
}

static void gsu_run(int max)
{
    while ((G.sfr & F_G) && max-- > 0) {
        int d = G.delay;
        G.delay = 0;
        G.nat = G.r[15];
        gsu_step();
        if (d) {
            G.r[15] = G.target;
            if (G.pend_pbr >= 0) { G.pbr = G.pend_pbr; G.cbr = G.r[15] & 0xFFF0; G.pend_pbr = -1; }
        } else if (!G.delay && G.r[15] != G.nat) {
            /* an instruction wrote R15: the following instruction still executes first */
            G.target = G.r[15]; G.r[15] = G.nat; G.delay = 1;
        }
    }
}

static int gsu_map(u32 a, int *kind, u32 *off)
{
    u32 b = (a >> 16) & 0xFF, o = a & 0xFFFF;
    if (b >= 0x80) b &= 0x7F;
    if (b < 0x40) {
        if (o >= 0x8000) { *kind = 0; *off = ((b << 15) | (o & 0x7FFF)); return 1; }
        if (o >= 0x6000) { *kind = 1; *off = o - 0x6000; return 1; }
        if (o >= 0x3000 && o < 0x3300) { *kind = 2; *off = o - 0x3000; return 1; }
        return 0;
    }
    if (b < 0x60) { *kind = 0; *off = ((b - 0x40) << 16) | o; return 1; }
    if (b == 0x70 || b == 0x71) { *kind = 1; *off = ((b & 1) << 16) | o; return 1; }
    return 0;
}

static int gsu_read(u32 addr, u8 *v)
{
    int k; u32 o;
    if (!gsu_map(addr, &k, &o)) return 0;
    if (k == 0) { *v = S.cart.rom[o & S.cart.rom_mask]; return 1; }
    if (k == 1) { *v = *gram(o); return 1; }
    if (o < 0x20) { *v = (o & 1) ? G.r[o >> 1] >> 8 : G.r[o >> 1] & 0xFF; return 1; }
    if (o >= 0x100) { *v = G.cache[(o - 0x100) & 511]; return 1; }
    switch (o) {
    case 0x30: *v = G.sfr & 0xFF; break;
    case 0x31: *v = G.sfr >> 8; G.sfr &= ~F_IRQ; S.cpu.irq_line = 0; break;
    case 0x34: *v = G.pbr; break;
    case 0x36: *v = G.rombr; break;
    case 0x3B: *v = 4; break;
    case 0x3C: *v = G.rambr; break;
    case 0x3E: *v = G.cbr & 0xFF; break;
    case 0x3F: *v = G.cbr >> 8; break;
    default: *v = 0; break;
    }
    return 1;
}

static int gsu_write(u32 addr, u8 v)
{
    int k; u32 o;
    if (!gsu_map(addr, &k, &o)) return 0;
    if (k == 0) return 1;
    if (k == 1) { *gram(o) = v; return 1; }
    if (o < 0x20) {
        int r = o >> 1;
        if (o & 1) G.r[r] = (G.r[r] & 0xFF) | (v << 8); else G.r[r] = (G.r[r] & 0xFF00) | v;
        if (o == 0x1F) { G.sfr |= F_G; G.delay = 0; }
        return 1;
    }
    if (o >= 0x100) { G.cache[(o - 0x100) & 511] = v; return 1; }
    switch (o) {
    case 0x30: G.sfr = (G.sfr & 0xFF00) | (v & 0x7E) | (G.sfr & F_G ? (v & F_G) : (v & F_G)); break;
    case 0x31: G.sfr = (G.sfr & 0x00FF) | (v << 8); break;
    case 0x33: G.bramr = v; break;
    case 0x34: G.pbr = v & 0x7F; break;
    case 0x37: G.cfgr = v; break;
    case 0x38: G.scbr = v; break;
    case 0x39: break;
    case 0x3A: G.scmr = v; break;
    case 0x3C: G.rambr = v & 1; break;
    }
    return 1;
}


/* ================================================================ OBC1 */
static int ob_addr, ob_base, ob_shift;

static void obc1_init(void)
{
    u8 *r = S.cart.sram;
    if (!r) return;
    ob_base = (r[0x1FF5] & 1) ? 0x1800 : 0x1C00;
    ob_addr = r[0x1FF6] & 0x7F;
    ob_shift = (r[0x1FF6] & 3) << 1;
}

static int obc1_map(u32 a)
{
    u32 b = (a >> 16) & 0x7F, o = a & 0xFFFF;
    return b < 0x40 && o >= 0x6000 && o < 0x8000;
}

static int obc1_read(u32 a, u8 *v)
{
    u8 *r = S.cart.sram; u32 o = a & 0xFFFF;
    if (!obc1_map(a) || !r) return 0;
    switch (o) {
    case 0x7FF0: case 0x7FF1: case 0x7FF2: case 0x7FF3: *v = r[ob_base + (ob_addr << 2) + (o & 3)]; break;
    case 0x7FF4: *v = r[ob_base + (ob_addr >> 2) + 0x200]; break;
    default: *v = r[o & 0x1FFF];
    }
    return 1;
}

static int obc1_write(u32 a, u8 v)
{
    u8 *r = S.cart.sram; u32 o = a & 0xFFFF;
    if (!obc1_map(a) || !r) return 0;
    switch (o) {
    case 0x7FF0: case 0x7FF1: case 0x7FF2: case 0x7FF3: r[ob_base + (ob_addr << 2) + (o & 3)] = v; break;
    case 0x7FF4: {
        u8 t = r[ob_base + (ob_addr >> 2) + 0x200];
        r[ob_base + (ob_addr >> 2) + 0x200] = (t & ~(3 << ob_shift)) | ((v & 3) << ob_shift);
        break; }
    case 0x7FF5: ob_base = (v & 1) ? 0x1800 : 0x1C00; break;
    case 0x7FF6: ob_addr = v & 0x7F; ob_shift = (v & 3) << 1; break;
    }
    r[o & 0x1FFF] = v;
    return 1;
}


static int uses_upd77(void)
{
    Cart *c = &S.cart;
    return c->dsp1 || c->dsp2 || c->dsp3 || c->dsp4 || c->st010 || c->st011;
}

int chip_read(u32 addr, u8 *v)
{
    if (uses_upd77()) return upd77_active() ? upd77_read(addr, v) : dsp1_hle_read(addr, v);
    if (S.cart.sa1) return sa1_read(addr, v);
    if (S.cart.c4) return cx4_read(addr, v);
    if (S.cart.sdd1) return sdd1_read(addr, v);
    if (S.cart.obc1) return obc1_read(addr, v);
    if (S.cart.gsu) return gsu_read(addr, v);
    return 0;
}

int chip_write(u32 addr, u8 v)
{
    if (uses_upd77()) return upd77_active() ? upd77_write(addr, v) : dsp1_hle_write(addr, v);
    if (S.cart.sa1) return sa1_write(addr, v);
    if (S.cart.c4) return cx4_write(addr, v);
    if (S.cart.sdd1) return sdd1_write(addr, v);
    if (S.cart.obc1) return obc1_write(addr, v);
    if (S.cart.gsu) return gsu_write(addr, v);
    return 0;
}

/* advance the coprocessor by `clocks` master clocks (GSU: about one instruction per 2 clocks) */
void chip_run(int clocks)
{
    static int budget;
    if (S.cart.sa1) { sa1_run(clocks); return; }
    if (uses_upd77()) { upd77_run(clocks); return; }
    if (!S.cart.gsu || !(G.sfr & F_G)) return;
    budget += clocks;
    gsu_run(budget >> 1);
    budget &= 1;
}

void chip_reset(void)
{
    memset(&G, 0, sizeof G);
    G.pend_pbr = -1;
    if (S.cart.sa1) sa1_reset();
    upd77_reset();
    dsp1_hle_reset();
    cx4_reset();
    sdd1_reset();
    if (S.cart.obc1) obc1_init();
}

/* ================================================================ save states */
#define BLOB(x) do { if (save) memcpy(p, &(x), sizeof(x)); else memcpy(&(x), p, sizeof(x)); p += sizeof(x); } while (0)

int chip_state(u8 *p, int save)
{
    u8 *start = p;
    BLOB(G);
    BLOB(ob_addr); BLOB(ob_base); BLOB(ob_shift);
    p += upd77_state(p, save);
    p += dsp1_hle_state(p, save);
    p += cx4_state(p, save);
    p += sdd1_state(p, save);
    return (int)(p - start);
}
