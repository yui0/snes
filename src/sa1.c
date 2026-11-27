/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* sa1.c - SA-1 coprocessor: second 65816 core (cpu.c instantiated as a
 * template), I-RAM, BW-RAM, ROM mapper, maths unit, DMA, timers and the
 * S-CPU <-> SA-1 interrupt handshake. */
#include "sfc.h"
#include <string.h>

/* ---------------------------------------------------------------- state */
static struct {
    u8  ccnt, sie, cie, scnt;
    u16 crv, cnv, civ, snv, siv;
    u8  sfr, cfr;                    /* flags visible to S-CPU / SA-1 */
    u8  cxb, dxb, exb, fxb, bmaps, bmap, bbf;
    u8  tmc; u16 hcnt, vcnt;
    u8  dcnt, cdma; u32 sda, dda; u16 dtc;
    u8  mcnt; s16 ma, mb; u64 mr; u8 of;
    u8  vbd; u32 vda; int vbit;
    u8  iram[0x800];
    int in_reset;                    /* CCNT bit5 latched value */
    int timer_key;
    int used;                        /* master clocks consumed by the current SA-1 step */
    int budget;
    u8  last;
} A;

static CPU sa1c;

/* ---------------------------------------------------------------- memory */
static inline u8 *bw(u32 o) { return &S.cart.sram[o & S.cart.sram_mask]; }

static u8 bitmap_read(u32 p)
{
    if (A.bbf & 0x80) return (*bw(p >> 2) >> ((p & 3) * 2)) & 3;
    return (*bw(p >> 1) >> ((p & 1) * 4)) & 15;
}
static void bitmap_write(u32 p, u8 v)
{
    if (A.bbf & 0x80) { u8 *b = bw(p >> 2); int s = (p & 3) * 2; *b = (*b & ~(3 << s)) | ((v & 3) << s); }
    else { u8 *b = bw(p >> 1); int s = (p & 1) * 4; *b = (*b & ~(15 << s)) | ((v & 15) << s); }
}

static int rom_index(u32 bank, u32 off, u32 *idx)
{
    bank &= 0xFF;
    if ((bank & 0x7F) < 0x40) {
        if (off < 0x8000) return 0;
        u32 b = bank & 0x3F, blk;
        if (b < 0x20) blk = (A.cxb & 0x80) ? (A.cxb & 7) : 0;
        else          blk = (A.dxb & 0x80) ? (A.dxb & 7) : 1;
        *idx = (blk << 20) | ((b & 0x1F) << 15) | (off & 0x7FFF);
        return 1;
    }
    if (bank >= 0xC0) {
        u8 r = (bank < 0xD0) ? A.cxb : (bank < 0xE0) ? A.dxb : (bank < 0xF0) ? A.exb : A.fxb;
        *idx = ((u32)(r & 7) << 20) | ((bank & 0x0F) << 16) | off;
        return 1;
    }
    return 0;
}

static u8 reg_read(u32 off);
static void reg_write(u32 off, u8 v);

/* memory access as seen by the S-CPU; returns 0 when the address is not ours */
int sa1_read(u32 addr, u8 *v)
{
    u32 bank = (addr >> 16) & 0xFF, off = addr & 0xFFFF, idx;
    if ((bank & 0x7F) < 0x40) {
        if (off >= 0x2200 && off < 0x2400) { *v = reg_read(off); return 1; }
        if (off >= 0x3000 && off < 0x3800) { *v = A.iram[off - 0x3000]; return 1; }
        if (off >= 0x6000 && off < 0x8000) {
            *v = (A.bmaps & 0x80) ? bitmap_read(0) : *bw(((u32)(A.bmaps & 0x1F) << 13) | (off - 0x6000));
            return 1;
        }
        if ((bank & 0x7F) == 0 && off >= 0xFFEA && off <= 0xFFEF) {
            if (off < 0xFFEC && (A.scnt & 0x10)) { *v = off & 1 ? A.snv >> 8 : A.snv; return 1; }
            if (off >= 0xFFEE && (A.scnt & 0x40)) { *v = off & 1 ? A.siv >> 8 : A.siv; return 1; }
        }
    }
    if (bank >= 0x40 && bank < 0x50) { *v = *bw(((bank & 0x0F) << 16) | off); return 1; }
    if (bank >= 0x60 && bank < 0x70) { *v = bitmap_read(((bank & 0x0F) << 16) | off); return 1; }
    if (rom_index(bank, off, &idx)) { *v = S.cart.rom[idx & S.cart.rom_mask]; return 1; }
    return 0;
}

int sa1_write(u32 addr, u8 v)
{
    u32 bank = (addr >> 16) & 0xFF, off = addr & 0xFFFF;
    if ((bank & 0x7F) < 0x40) {
        if (off >= 0x2200 && off < 0x2400) { reg_write(off, v); return 1; }
        if (off >= 0x3000 && off < 0x3800) { A.iram[off - 0x3000] = v; return 1; }
        if (off >= 0x6000 && off < 0x8000) {
            if (A.bmaps & 0x80) bitmap_write(0, v);
            else *bw(((u32)(A.bmaps & 0x1F) << 13) | (off - 0x6000)) = v;
            return 1;
        }
        return off >= 0x8000;     /* ROM: ignore */
    }
    if (bank >= 0x40 && bank < 0x50) { *bw(((bank & 0x0F) << 16) | off) = v; return 1; }
    if (bank >= 0x60 && bank < 0x70) { bitmap_write(((bank & 0x0F) << 16) | off, v); return 1; }
    return bank >= 0xC0;
}

/* ---------------------------------------------------------------- SA-1 core instance */
static u8 sa1_bus_read(u32 addr);
static void sa1_bus_write(u32 addr, u8 v);

#define C (sa1c)
#define bus_read(a)     sa1_bus_read(a)
#define bus_write(a, v) sa1_bus_write(a, v)
#define bus_tick(n)     (A.used += 2)
#define cpu_reset       sa1_cpu_reset
#define cpu_step        sa1_cpu_step
#include "cpu.c"
#undef C
#undef bus_read
#undef bus_write
#undef bus_tick
#undef cpu_reset
#undef cpu_step

static u8 sa1_bus_read(u32 addr)
{
    u32 bank = (addr >> 16) & 0xFF, off = addr & 0xFFFF, idx;
    A.used += 2;
    if ((bank & 0x7F) < 0x40) {
        if (off < 0x800) return A.last = A.iram[off];
        if (off >= 0x2200 && off < 0x2400) return A.last = reg_read(off);
        if (off >= 0x3000 && off < 0x3800) return A.last = A.iram[off - 0x3000];
        if (off >= 0x6000 && off < 0x8000) {
            if (A.bmap & 0x80) return A.last = bitmap_read(((u32)(A.bmap & 0x7F) << 13) | (off - 0x6000));
            return A.last = *bw(((u32)(A.bmap & 0x7F) << 13) | (off - 0x6000));
        }
        if ((bank & 0x7F) == 0 && off >= 0xFFEA) {            /* vectors */
            if (off == 0xFFEA || off == 0xFFFA) return A.last = A.cnv;
            if (off == 0xFFEB || off == 0xFFFB) return A.last = A.cnv >> 8;
            if (off == 0xFFEE || off == 0xFFFE) return A.last = A.civ;
            if (off == 0xFFEF || off == 0xFFFF) return A.last = A.civ >> 8;
            if (off == 0xFFFC) return A.last = A.crv;
            if (off == 0xFFFD) return A.last = A.crv >> 8;
        }
    }
    if (bank >= 0x40 && bank < 0x50) return A.last = *bw(((bank & 0x0F) << 16) | off);
    if (bank >= 0x60 && bank < 0x70) return A.last = bitmap_read(((bank & 0x0F) << 16) | off);
    if (rom_index(bank, off, &idx)) return A.last = S.cart.rom[idx & S.cart.rom_mask];
    return A.last;
}

static void sa1_bus_write(u32 addr, u8 v)
{
    u32 bank = (addr >> 16) & 0xFF, off = addr & 0xFFFF;
    A.used += 2;
    if ((bank & 0x7F) < 0x40) {
        if (off < 0x800) { A.iram[off] = v; return; }
        if (off >= 0x2200 && off < 0x2400) { reg_write(off, v); return; }
        if (off >= 0x3000 && off < 0x3800) { A.iram[off - 0x3000] = v; return; }
        if (off >= 0x6000 && off < 0x8000) {
            if (A.bmap & 0x80) bitmap_write(((u32)(A.bmap & 0x7F) << 13) | (off - 0x6000), v);
            else *bw(((u32)(A.bmap & 0x7F) << 13) | (off - 0x6000)) = v;
        }
        return;
    }
    if (bank >= 0x40 && bank < 0x50) *bw(((bank & 0x0F) << 16) | off) = v;
    else if (bank >= 0x60 && bank < 0x70) bitmap_write(((bank & 0x0F) << 16) | off, v);
}

/* ---------------------------------------------------------------- DMA */
static void dma_run(void)
{
    u32 n = A.dtc ? A.dtc : 0x10000, s = A.sda, d = A.dda;
    for (u32 i = 0; i < n; i++, s++, d++) {
        u8 v;
        switch (A.dcnt & 3) {
        case 0: { u32 idx; v = rom_index(s >> 16, s & 0xFFFF, &idx) ? S.cart.rom[idx & S.cart.rom_mask] : 0; break; }
        case 1: v = *bw(s); break;
        default: v = A.iram[s & 0x7FF]; break;
        }
        if (A.dcnt & 4) *bw(d) = v; else A.iram[d & 0x7FF] = v;
    }
    A.cfr |= 0x20; A.sfr |= 0x20;
}

/* ---------------------------------------------------------------- registers */
static void update_irq(void)
{
    sa1c.irq_line = (A.cfr & A.cie & 0xE0) != 0;
    if (A.sfr & A.sie & 0xA0) S.cpu.irq_line = 1;
}

static void math_step(void)
{
    if (A.mcnt & 2) {                                /* cumulative */
        A.mr += (s64)((s32)A.ma * (s32)A.mb);
        A.of = (A.mr >> 40) != 0 ? 0x80 : 0;
        A.mr &= 0xFFFFFFFFFFull;
    } else if (A.mcnt & 1) {                         /* divide: signed / unsigned */
        u16 d = (u16)A.mb;
        if (d) {
            s32 q = (s32)A.ma / (s32)d; u32 r = (u32)((s32)A.ma % (s32)d);
            A.mr = ((u64)(u16)r << 16) | (u16)q;
        } else A.mr = (u64)(u16)A.ma << 16 | 0xFFFF;
        A.ma = 0;
    } else {                                         /* multiply */
        A.mr = (u32)((s32)A.ma * (s32)A.mb);
    }
    A.mb = 0;
}

static u32 vdp_data(void)
{
    u32 a = A.vda, v = 0;
    for (int i = 0; i < 3; i++) {
        u32 idx; u32 aa = a + i;
        u8 b = rom_index(aa >> 16, aa & 0xFFFF, &idx) ? S.cart.rom[idx & S.cart.rom_mask] : 0;
        v |= (u32)b << (8 * i);
    }
    return v >> A.vbit;
}

static u8 reg_read(u32 off)
{
    switch (off) {
    case 0x2300: return (A.sfr & 0xA0) | (A.scnt & 0x0F);
    case 0x2301: return (A.cfr & 0xF0) | (A.ccnt & 0x0F);
    case 0x2302: return (S.hc >> 2) & 0xFF;
    case 0x2303: return ((S.hc >> 2) >> 8) & 1;
    case 0x2304: return S.vc & 0xFF;
    case 0x2305: return (S.vc >> 8) & 1;
    case 0x2306: return A.mr;
    case 0x2307: return A.mr >> 8;
    case 0x2308: return A.mr >> 16;
    case 0x2309: return A.mr >> 24;
    case 0x230A: return A.mr >> 32;
    case 0x230B: return A.of;
    case 0x230C: return vdp_data();
    case 0x230D: {
        u8 v = vdp_data() >> 8;
        if (A.vbd & 0x80) {
            int len = (A.vbd & 15) ? (A.vbd & 15) : 16;
            A.vbit += len; A.vda += A.vbit >> 3; A.vbit &= 7;
        }
        return v;
    }
    case 0x230E: return 0x01;
    }
    return 0;
}

static void reg_write(u32 off, u8 v)
{
    switch (off) {
    case 0x2200: {
        int was_reset = A.in_reset;
        A.ccnt = v; A.in_reset = (v & 0x20) != 0;
        if (v & 0x80) { A.cfr |= 0x80; }
        if (v & 0x10) { A.cfr |= 0x10; if (A.cie & 0x10) sa1c.nmi_pending = 1; }
        if (was_reset && !A.in_reset) { sa1_cpu_reset(); }
        update_irq();
        break; }
    case 0x2201: A.sie = v; update_irq(); break;
    case 0x2202:
        if (v & 0x80) A.sfr &= ~0x80;
        if (v & 0x20) A.sfr &= ~0x20;
        if (!(A.sfr & A.sie & 0xA0)) S.cpu.irq_line = 0;
        break;
    case 0x2203: A.crv = (A.crv & 0xFF00) | v; break;
    case 0x2204: A.crv = (A.crv & 0x00FF) | (v << 8); break;
    case 0x2205: A.cnv = (A.cnv & 0xFF00) | v; break;
    case 0x2206: A.cnv = (A.cnv & 0x00FF) | (v << 8); break;
    case 0x2207: A.civ = (A.civ & 0xFF00) | v; break;
    case 0x2208: A.civ = (A.civ & 0x00FF) | (v << 8); break;
    case 0x2209:
        A.scnt = v;
        if (v & 0x80) { A.sfr |= 0x80; update_irq(); }
        break;
    case 0x220A: A.cie = v; update_irq(); break;
    case 0x220B:
        A.cfr &= ~(v & 0xF0);
        update_irq();
        break;
    case 0x220C: A.snv = (A.snv & 0xFF00) | v; break;
    case 0x220D: A.snv = (A.snv & 0x00FF) | (v << 8); break;
    case 0x220E: A.siv = (A.siv & 0xFF00) | v; break;
    case 0x220F: A.siv = (A.siv & 0x00FF) | (v << 8); break;
    case 0x2210: A.tmc = v; break;
    case 0x2211: A.timer_key = -1; break;
    case 0x2212: A.hcnt = (A.hcnt & 0xFF00) | v; break;
    case 0x2213: A.hcnt = (A.hcnt & 0x00FF) | ((v & 1) << 8); break;
    case 0x2214: A.vcnt = (A.vcnt & 0xFF00) | v; break;
    case 0x2215: A.vcnt = (A.vcnt & 0x00FF) | ((v & 1) << 8); break;
    case 0x2220: A.cxb = v; break;
    case 0x2221: A.dxb = v; break;
    case 0x2222: A.exb = v; break;
    case 0x2223: A.fxb = v; break;
    case 0x2224: A.bmaps = v; break;
    case 0x2225: A.bmap = v; break;
    case 0x2230: A.dcnt = v; break;
    case 0x2231: A.cdma = v; break;
    case 0x2232: A.sda = (A.sda & 0xFFFF00) | v; break;
    case 0x2233: A.sda = (A.sda & 0xFF00FF) | (v << 8); break;
    case 0x2234: A.sda = (A.sda & 0x00FFFF) | (v << 16); break;
    case 0x2235: A.dda = (A.dda & 0xFFFF00) | v; break;
    case 0x2236: A.dda = (A.dda & 0xFF00FF) | (v << 8); if ((A.dcnt & 0x80) && !(A.dcnt & 0x20) && (A.dcnt & 4) == 0) dma_run(); break;
    case 0x2237: A.dda = (A.dda & 0x00FFFF) | (v << 16); if ((A.dcnt & 0x80) && !(A.dcnt & 0x20) && (A.dcnt & 4)) dma_run(); break;
    case 0x2238: A.dtc = (A.dtc & 0xFF00) | v; break;
    case 0x2239: A.dtc = (A.dtc & 0x00FF) | (v << 8); break;
    case 0x223F: A.bbf = v; break;
    case 0x2250:
        A.mcnt = v & 3;
        if (v & 2) { A.mr = 0; A.of = 0; }
        break;
    case 0x2251: A.ma = (A.ma & 0xFF00) | v; break;
    case 0x2252: A.ma = (A.ma & 0x00FF) | (v << 8); break;
    case 0x2253: A.mb = (A.mb & 0xFF00) | v; break;
    case 0x2254: A.mb = (A.mb & 0x00FF) | (v << 8); math_step(); break;
    case 0x2258: A.vbd = v; break;
    case 0x2259: A.vda = (A.vda & 0xFFFF00) | v; A.vbit = 0; break;
    case 0x225A: A.vda = (A.vda & 0xFF00FF) | (v << 8); break;
    case 0x225B: A.vda = (A.vda & 0x00FFFF) | (v << 16);
        if (!(A.vbd & 0x80)) { /* fixed mode: bit position advances on VDA write */ }
        break;
    }
}

/* ---------------------------------------------------------------- scheduling */
void sa1_reset(void)
{
    memset(&A, 0, sizeof A);
    A.ccnt = 0x20; A.in_reset = 1;
    A.cxb = 0; A.dxb = 1; A.exb = 2; A.fxb = 3;
    A.timer_key = -1;
    memset(&sa1c, 0, sizeof sa1c);
    sa1c.e = 1; sa1c.p = 0x34; sa1c.s = 0x1FF;
}

static void timer_check(void)
{
    if (!(A.tmc & 3)) return;
    int vmatch = !(A.tmc & 2) || S.vc == (int)A.vcnt;
    int hmatch = !(A.tmc & 1) || S.hc >= (int)A.hcnt * 4;
    int key = S.frame * 512 + S.vc;
    if (vmatch && hmatch && A.timer_key != key) {
        A.timer_key = key;
        A.cfr |= 0x40; update_irq();
    }
}

/* give the SA-1 `clocks` master clocks of run time */
void sa1_run(int clocks)
{
    A.budget += clocks;
    timer_check();
    if (A.in_reset || (A.ccnt & 0x40)) { A.budget = 0; return; }
    while (A.budget > 0) {
        A.used = 0;
        update_irq();
        sa1_cpu_step();
        if (A.used == 0) A.used = 2;
        A.budget -= A.used;
    }
    if (A.sfr & A.sie & 0xA0) S.cpu.irq_line = 1;
}

/* ---------------------------------------------------------------- save states */
#define BLOB(x) do { if (save) memcpy(p, &(x), sizeof(x)); else memcpy(&(x), p, sizeof(x)); p += sizeof(x); } while (0)

int sa1_state(u8 *p, int save)
{
    u8 *start = p;
    BLOB(A); BLOB(sa1c);
    return (int)(p - start);
}
