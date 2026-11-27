/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* upd77.c - NEC uPD77C25 / uPD96050 signal-processor core.
 *
 * The SNES cartridge DSPs (DSP-1/2/3/4, Seta ST010/ST011) are general-purpose NEC
 * DSPs running a mask-ROM program. This file interprets that program, so the
 * chips behave as the original firmware dictates. The firmware itself is NOT part of
 * this project: supply it with sfc_set_firmware() (see sfc.h).
 *
 *   uPD77C25 : 24-bit instructions, 2K program words, 1K x 16 data ROM, 256 x 16 data RAM
 *   uPD96050 : same instruction set widened to 16K program words, 2K data ROM / RAM
 *
 * Instruction word (bit 23..22 selects the class):
 *   00 OP  : [21:20] P-select [19:16] ALU [15] acc [14:13] DPL [12:9] DPH [8] RP-- [7:4] src [3:0] dst
 *   01 RT  : like OP, then return from subroutine
 *   10 JP  : [21:13] branch code [12:2] address [1:0] bank (96050)
 *   11 LD  : [21:6] 16-bit immediate [3:0] dst
 */

#include "sfc.h"
#include <stdlib.h>
#include <string.h>

typedef struct { u8 c, z, s0, s1, ov0, ov1; } Flags;

typedef struct {
    u16 ram[2048];
    u16 stack[8];
    u16 pc, rp, dp, sp;
    u16 k, l, m, n, tr, trb, dr, sr, so, si;
    u16 acc[2];
    Flags fl[2];
    u32 frac;                /* clock accumulator */
    u8  running;
} Core;

static Core U;
static u32 prog[16384];
static u16 drom[2048];
static u8  *fw_buf;
static u32  fw_size;
static int  kind;            /* 0 = uPD77C25, 1 = uPD96050 */
static int  active;          /* firmware loaded and core usable */
static u32  hz;

#define SR_RQM 0x8000
#define SR_DRS 0x1000
#define SR_DRC 0x0400

static u16 PC_MASK, RP_MASK, DP_MASK, STK_MASK;

void sfc_set_firmware(const u8 *data, u32 size)
{
    free(fw_buf); fw_buf = 0; fw_size = 0;
    if (data && size) {
        fw_buf = malloc(size);
        if (fw_buf) { memcpy(fw_buf, data, size); fw_size = size; }
    }
}

const char *sfc_firmware_name(void)
{
    Cart *c = &S.cart;
    if (c->dsp1) return "dsp1.rom";
    if (c->dsp2) return "dsp2.rom";
    if (c->dsp3) return "dsp3.rom";
    if (c->dsp4) return "dsp4.rom";
    if (c->st010) return "st010.rom";
    if (c->st011) return "st011.rom";
    return 0;
}

static int load_firmware(void)
{
    u32 pw = kind ? 16384 : 2048, dw = kind ? 2048 : 1024;
    u32 need = pw * 3 + dw * 2;
    if (!fw_buf || fw_size < need) return 0;
    for (u32 i = 0; i < pw; i++) prog[i] = fw_buf[i * 3] | (fw_buf[i * 3 + 1] << 8) | (fw_buf[i * 3 + 2] << 16);
    const u8 *d = fw_buf + pw * 3;
    for (u32 i = 0; i < dw; i++) drom[i] = d[i * 2] | (d[i * 2 + 1] << 8);
    return 1;
}

int upd77_active(void) { return active; }

void upd77_reset(void)
{
    Cart *c = &S.cart;
    memset(&U, 0, sizeof U);
    active = 0;
    kind = (c->st010 || c->st011) ? 1 : 0;
    if (!(c->dsp1 || c->dsp2 || c->dsp3 || c->dsp4 || c->st010 || c->st011)) return;
    hz = c->st011 ? 15000000 : c->st010 ? 11000000 : 8000000;
    PC_MASK  = kind ? 0x3FFF : 0x07FF;
    RP_MASK  = kind ? 0x07FF : 0x03FF;
    DP_MASK  = kind ? 0x07FF : 0x00FF;
    STK_MASK = kind ? 7 : 3;
    active = load_firmware();
    U.rp = RP_MASK;
}

/* ------------------------------------------------------------------ ALU */
static void alu(int op, int which, u16 p)
{
    Flags *f = &U.fl[which], *o = &U.fl[which ^ 1];
    u32 q = U.acc[which], r = 0;
    int ov = 0, carry = f->c, logic = 0;
    switch (op) {
    case 0: return;
    case 1: r = q | p; logic = 1; break;
    case 2: r = q & p; logic = 1; break;
    case 3: r = q ^ p; logic = 1; break;
    case 4: r = q - p;                       ov = ((q ^ p) & (q ^ r) & 0x8000) != 0; carry = (r & 0x10000) != 0; break;
    case 5: r = q + p;                       ov = (~(q ^ p) & (q ^ r) & 0x8000) != 0; carry = (r & 0x10000) != 0; break;
    case 6: r = q - p - o->c;                ov = ((q ^ p) & (q ^ r) & 0x8000) != 0; carry = (r & 0x10000) != 0; break;
    case 7: r = q + p + o->c;                ov = (~(q ^ p) & (q ^ r) & 0x8000) != 0; carry = (r & 0x10000) != 0; break;
    case 8: r = q - 1;                       ov = ((q ^ 1) & (q ^ r) & 0x8000) != 0; carry = (r & 0x10000) != 0; break;
    case 9: r = q + 1;                       ov = (~(q ^ 1) & (q ^ r) & 0x8000) != 0; carry = (r & 0x10000) != 0; break;
    case 10: r = ~q; logic = 1; break;
    case 11: r = (q & 0x8000) | (q >> 1);    carry = q & 1; logic = 2; break;
    case 12: r = (q << 1) | o->c;            carry = (q >> 15) & 1; logic = 2; break;
    case 13: r = (q << 2) | 3;               carry = 0; logic = 2; break;
    case 14: r = (q << 4) | 15;              carry = 0; logic = 2; break;
    case 15: r = (q << 8) | (q >> 8);        carry = 0; logic = 2; break;
    }
    r &= 0xFFFF;
    U.acc[which] = (u16)r;
    f->s0 = (r >> 15) & 1;
    f->z = r == 0;
    f->c = logic == 1 ? 0 : carry;
    f->ov0 = (u8)ov;
    if (ov) { if (!f->ov1) f->s1 = f->s0; f->ov1 ^= 1; }
    else if (logic) { f->ov1 = 0; }
}

/* ------------------------------------------------------------------ sources / destinations */
static u16 src_val(int s)
{
    switch (s) {
    case 0:  return U.trb;
    case 1:  return U.acc[0];
    case 2:  return U.acc[1];
    case 3:  return U.tr;
    case 4:  return U.dp;
    case 5:  return U.rp;
    case 6:  return drom[U.rp & RP_MASK];
    case 7:  return (u16)(0x8000 - U.fl[0].s1);
    case 8:  U.sr |= SR_RQM; return U.dr;
    case 9:  return U.dr;
    case 10: return U.sr;
    case 11: case 12: return U.si;
    case 13: return U.k;
    case 14: return U.l;
    default: return U.ram[U.dp & DP_MASK];
    }
}

static void dst_set(int d, u16 v)
{
    switch (d) {
    case 1:  U.acc[0] = v; break;
    case 2:  U.acc[1] = v; break;
    case 3:  U.tr = v; break;
    case 4:  U.dp = v & DP_MASK; break;
    case 5:  U.rp = v & RP_MASK; break;
    case 6:  U.dr = v; U.sr |= SR_RQM; break;
    case 7:  U.sr = (U.sr & 0x907C) | (v & ~0x907C); break;
    case 8:  U.so = (U.so & 0xFF00) | (v & 0xFF); break;
    case 9:  U.so = (U.so & 0x00FF) | (v & 0xFF00); break;
    case 10: U.k = v; break;
    case 11: U.k = v; U.l = drom[U.rp & RP_MASK]; break;
    case 12: U.l = v; U.k = U.ram[(U.dp | 0x40) & DP_MASK]; break;
    case 13: U.l = v; break;
    case 14: U.trb = v; break;
    case 15: U.ram[U.dp & DP_MASK] = v; break;
    }
}

static int cond(u32 b)
{
    if (b >= 0xB0) {
        switch (b) {
        case 0xB0: return (U.dp & 15) == 0;
        case 0xB1: return (U.dp & 15) != 0;
        case 0xB2: return (U.dp & 15) == 15;
        case 0xB3: return (U.dp & 15) != 15;
        case 0xB4: return 1;                     /* serial input acknowledged: no serial port modelled */
        case 0xB6: return 0;
        case 0xB8: return 1;
        case 0xBA: return 0;
        case 0xBC: return !(U.sr & SR_RQM);
        case 0xBE: return (U.sr & SR_RQM) != 0;
        }
        return 0;
    }
    Flags *f = &U.fl[(b >> 2) & 1];
    int v = 0;
    switch ((b >> 3) & 7) {
    case 0: v = f->c; break;
    case 1: v = f->z; break;
    case 2: v = f->ov0; break;
    case 3: v = f->ov1; break;
    case 4: v = f->s0; break;
    case 5: v = f->s1; break;
    }
    return v == (int)((b >> 1) & 1);
}

static void step(void)
{
    u32 op = prog[U.pc & PC_MASK];
    U.pc = (U.pc + 1) & PC_MASK;
    switch (op >> 22) {
    case 0: case 1: {
        u16 idb = src_val((op >> 4) & 15);
        int ps = (op >> 20) & 3;
        u16 p = ps == 0 ? U.ram[U.dp & DP_MASK] : ps == 1 ? idb : ps == 2 ? U.m : U.n;
        alu((op >> 16) & 15, (op >> 15) & 1, p);
        dst_set(op & 15, idb);
        switch ((op >> 13) & 3) {
        case 1: U.dp = (U.dp & ~15) | ((U.dp + 1) & 15); break;
        case 2: U.dp = (U.dp & ~15) | ((U.dp - 1) & 15); break;
        case 3: U.dp &= ~15; break;
        }
        U.dp = (U.dp ^ (((op >> 9) & 15) << 4)) & DP_MASK;
        if (op & 0x100) U.rp = (U.rp - 1) & RP_MASK;
        if ((op >> 22) == 1) U.pc = U.stack[--U.sp & STK_MASK] & PC_MASK;
        break; }
    case 2: {
        u32 b = (op >> 13) & 0x1FF, na = (op >> 2) & 0x7FF;
        if (b >= 0x100) {
            u32 t = na | ((op & 3) << 11) | ((b & 1) ? 0x2000 : 0);
            if (!kind) t = na;
            if (b & 0x40) U.stack[U.sp++ & STK_MASK] = U.pc;
            U.pc = t & PC_MASK;
        } else if (b >= 0x80 && cond(b)) {
            U.pc = ((na | ((op & 3) << 11)) & (kind ? 0x3FFF : 0x7FF)) | (kind ? (U.pc & 0x2000) : 0);
        }
        break; }
    default:
        dst_set(op & 15, (u16)(op >> 6));
        break;
    }
    int prod = (s16)U.k * (s16)U.l;
    U.m = (u16)(prod >> 15);
    U.n = (u16)(prod << 1);
}

void upd77_run(int clocks)
{
    if (!active) return;
    U.frac += (u32)clocks * (hz / 1000);
    u32 per = 21477272 / 1000;
    int guard = 0;
    while (U.frac >= per && guard++ < 200000) { step(); U.frac -= per; }
}

/* ------------------------------------------------------------------ host side */
u8 upd77_read_dr(void)
{
    if (!active || !(U.sr & SR_RQM)) return 0;
    if (!(U.sr & SR_DRC)) {
        if (!(U.sr & SR_DRS)) { U.sr |= SR_DRS; return U.dr & 0xFF; }
        U.sr &= ~(SR_RQM | SR_DRS);
        return U.dr >> 8;
    }
    U.sr &= ~SR_RQM;
    return U.dr & 0xFF;
}

void upd77_write_dr(u8 v)
{
    if (!active || !(U.sr & SR_RQM)) return;
    if (!(U.sr & SR_DRC)) {
        if (!(U.sr & SR_DRS)) { U.dr = (U.dr & 0xFF00) | v; U.sr |= SR_DRS; return; }
        U.dr = (U.dr & 0x00FF) | (v << 8);
        U.sr &= ~(SR_RQM | SR_DRS);
        return;
    }
    U.dr = (U.dr & 0xFF00) | v;
    U.sr &= ~SR_RQM;
}

u8 upd77_read_sr(void) { return active ? (u8)(U.sr >> 8) : 0x80; }

u8 upd77_read_ram(u32 byte)
{
    u16 w = U.ram[(byte >> 1) & 0x7FF];
    return (byte & 1) ? w >> 8 : w & 0xFF;
}

void upd77_write_ram(u32 byte, u8 v)
{
    u16 *w = &U.ram[(byte >> 1) & 0x7FF];
    *w = (byte & 1) ? (*w & 0x00FF) | (v << 8) : (*w & 0xFF00) | v;
}

/* ------------------------------------------------------------------ mapping */
/* Returns 1 when `a` hits the chip; *what = 0 data register, 1 status register, 2 RAM window */
static int map(u32 a, int *what, u32 *ram_off)
{
    Cart *c = &S.cart;
    u32 bank = (a >> 16) & 0x7F, off = a & 0xFFFF;
    if (c->st010 || c->st011) {
        if (bank >= 0x68 && bank < 0x70 && off < 0x1000) { *what = 2; *ram_off = off; return 1; }
        if (bank >= 0x60 && bank < 0x68 && off < 0x4000) { *what = off & 1; return 1; }
        return 0;
    }
    if (c->dsp3 || c->dsp2) {
        if (bank >= 0x20 && bank < 0x40 && off >= 0x8000) { *what = off >= 0xC000; return 1; }
        return 0;
    }
    if (c->dsp4) {
        if (bank >= 0x30 && bank < 0x40 && off >= 0x8000) { *what = off >= 0xC000; return 1; }
        return 0;
    }
    if (!c->hirom) {
        if (c->rom_size > 0x100000) {
            if (bank >= 0x60 && bank < 0x70 && off < 0x8000) { *what = off >= 0x4000; return 1; }
        } else {
            if (bank >= 0x30 && bank < 0x40 && off >= 0x8000) { *what = off >= 0xC000; return 1; }
            if (bank < 0x20 && off >= 0x6000 && off < 0x8000) { *what = off >= 0x7000; return 1; }
        }
    } else if (bank < 0x20 && off >= 0x6000 && off < 0x8000) { *what = off >= 0x7000; return 1; }
    return 0;
}

int upd77_read(u32 addr, u8 *v)
{
    int w; u32 ro = 0;
    if (!map(addr, &w, &ro)) return 0;
    *v = w == 0 ? upd77_read_dr() : w == 1 ? upd77_read_sr() : upd77_read_ram(ro);
    return 1;
}

int upd77_write(u32 addr, u8 val)
{
    int w; u32 ro = 0;
    if (!map(addr, &w, &ro)) return 0;
    if (w == 0) upd77_write_dr(val);
    else if (w == 2) upd77_write_ram(ro, val);
    return 1;
}

int upd77_state(u8 *p, int save)
{
    if (save) memcpy(p, &U, sizeof U); else memcpy(&U, p, sizeof U);
    return (int)sizeof U;
}
