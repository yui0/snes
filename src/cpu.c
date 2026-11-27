/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* cpu.c - Ricoh 5A22 / WDC 65816 core.
 * This file is also used as a template: sa1.c defines C, bus_read, bus_write,
 * bus_tick, cpu_reset and cpu_step to instantiate a second core for the SA-1. */
#include "sfc.h"

#ifndef C
#define C (S.cpu)
#endif
#define F_C 0x01
#define F_Z 0x02
#define F_I 0x04
#define F_D 0x08
#define F_X 0x10
#define F_M 0x20
#define F_V 0x40
#define F_N 0x80

#define M8 (C.p & F_M)
#define X8 (C.p & F_X)

static inline u8 rd(u32 a) { return bus_read(a & 0xFFFFFF); }
static inline void wr(u32 a, u8 v) { bus_write(a & 0xFFFFFF, v); }
static inline void io(void) { bus_tick(6); }

static inline u16 rd16(u32 a) { u16 l = rd(a); return l | (rd(a + 1) << 8); }
/* 16-bit read confined to bank 0 (direct page / stack pointers) */
static inline u16 rd16w(u32 a) { u16 l = rd(a & 0xFFFF); return l | (rd((a + 1) & 0xFFFF) << 8); }
static inline void wr16(u32 a, u16 v) { wr(a, v); wr(a + 1, v >> 8); }

static inline u8 fetch8(void) { u8 v = rd(((u32)C.pb << 16) | C.pc); C.pc++; return v; }
static inline u16 fetch16(void) { u16 l = fetch8(); return l | (fetch8() << 8); }

static inline void nz8(u8 v)   { C.p = (C.p & ~(F_N | F_Z)) | (v & 0x80) | (v ? 0 : F_Z); }
static inline void nz16(u16 v) { C.p = (C.p & ~(F_N | F_Z)) | ((v >> 8) & 0x80) | (v ? 0 : F_Z); }
static inline void nzw(u16 v, int m8) { if (m8) nz8((u8)v); else nz16(v); }

/* ------------------------------------------------------------ stack */
static inline void push8(u8 v)
{
    wr(C.s, v);
    if (C.e) C.s = 0x100 | ((C.s - 1) & 0xFF); else C.s--;
}
static inline u8 pull8(void)
{
    if (C.e) C.s = 0x100 | ((C.s + 1) & 0xFF); else C.s++;
    return rd(C.s);
}
static inline void push16(u16 v) { push8(v >> 8); push8(v); }
static inline u16 pull16(void) { u16 l = pull8(); return l | (pull8() << 8); }

/* ------------------------------------------------------------ addressing */
static inline u32 a_dpbase(u8 o) { if (C.d & 0xFF) io(); return (C.d + o) & 0xFFFF; }
static u32 a_dp(void)   { return a_dpbase(fetch8()); }
static u32 a_dpx(void)  { u8 o = fetch8(); if (C.d & 0xFF) io(); io(); return (C.d + o + C.x) & 0xFFFF; }
static u32 a_dpy(void)  { u8 o = fetch8(); if (C.d & 0xFF) io(); io(); return (C.d + o + C.y) & 0xFFFF; }
static u32 a_idp(void)  { u32 p = a_dp(); return ((u32)C.db << 16) | rd16w(p); }
static u32 a_idpx(void) { u32 p = a_dpx(); return ((u32)C.db << 16) | rd16w(p); }
static u32 a_ildp(void) { u32 p = a_dp(); u32 l = rd16w(p); return l | ((u32)rd((p + 2) & 0xFFFF) << 16); }
static u32 a_abs(void)  { return ((u32)C.db << 16) | fetch16(); }
static u32 a_long(void) { u32 l = fetch16(); return l | ((u32)fetch8() << 16); }
static u32 a_sr(void)   { u8 o = fetch8(); io(); return (C.s + o) & 0xFFFF; }

static u32 a_absi(u32 idx, int w)
{
    u32 base = ((u32)C.db << 16) | fetch16();
    u32 ea = (base + idx) & 0xFFFFFF;
    if (w || !X8 || ((base ^ ea) & 0xFF00)) io();
    return ea;
}
static u32 a_idpy(int w)
{
    u32 p = a_dp();
    u32 base = ((u32)C.db << 16) | rd16w(p);
    u32 ea = (base + C.y) & 0xFFFFFF;
    if (w || !X8 || ((base ^ ea) & 0xFF00)) io();
    return ea;
}
static u32 a_ildpy(void)
{
    u32 p = a_dp();
    u32 l = rd16w(p) | ((u32)rd((p + 2) & 0xFFFF) << 16);
    return (l + C.y) & 0xFFFFFF;
}
static u32 a_isry(void)
{
    u32 p = a_sr();
    u32 base = ((u32)C.db << 16) | rd16w(p);
    io();
    return (base + C.y) & 0xFFFFFF;
}
static u32 a_longx(void) { return (a_long() + C.x) & 0xFFFFFF; }

/* ------------------------------------------------------------ ALU */
static void do_adc(u16 v)
{
    int m8 = M8; u32 a = m8 ? (C.a & 0xFF) : C.a; u32 c = C.p & F_C;
    u32 r; int sb = m8 ? 0x80 : 0x8000;
    if (!(C.p & F_D)) {
        r = a + v + c;
        if (((~(a ^ v)) & (a ^ r)) & sb) C.p |= F_V; else C.p &= ~F_V;
        if (r > (m8 ? 0xFFu : 0xFFFFu)) C.p |= F_C; else C.p &= ~F_C;
    } else {
        int n = m8 ? 2 : 4; u32 res = 0, carry = c, partial = 0;
        for (int i = 0; i < n; i++) {
            u32 raw = ((a >> (4 * i)) & 0xF) + ((v >> (4 * i)) & 0xF) + carry;
            if (i == n - 1) {
                partial = res | (raw << (4 * i));
                if (((~(a ^ v)) & (a ^ partial)) & sb) C.p |= F_V; else C.p &= ~F_V;
            }
            if (raw > 9) raw += 6;
            carry = raw > 0xF;
            res |= (raw & 0xF) << (4 * i);
        }
        if (carry) C.p |= F_C; else C.p &= ~F_C;
        r = res;
    }
    if (m8) { C.a = (C.a & 0xFF00) | (r & 0xFF); nz8(r); } else { C.a = r; nz16(r); }
}

static void do_sbc(u16 v)
{
    int m8 = M8; u32 a = m8 ? (C.a & 0xFF) : C.a; u32 c = C.p & F_C;
    u32 nv = m8 ? (u8)~v : (u16)~v; u32 r; int sb = m8 ? 0x80 : 0x8000;
    if (!(C.p & F_D)) {
        r = a + nv + c;
        if (((~(a ^ nv)) & (a ^ r)) & sb) C.p |= F_V; else C.p &= ~F_V;
        if (r > (m8 ? 0xFFu : 0xFFFFu)) C.p |= F_C; else C.p &= ~F_C;
    } else {
        int n = m8 ? 2 : 4; u32 res = 0, carry = c, partial;
        for (int i = 0; i < n; i++) {
            int raw = (int)((a >> (4 * i)) & 0xF) + (int)((nv >> (4 * i)) & 0xF) + (int)carry;
            if (i == n - 1) {
                partial = res | ((u32)raw << (4 * i));
                if (((~(a ^ nv)) & (a ^ partial)) & sb) C.p |= F_V; else C.p &= ~F_V;
            }
            if (raw <= 0xF) raw -= 6;
            carry = raw > 0xF;
            res |= (u32)(raw & 0xF) << (4 * i);
        }
        if (carry) C.p |= F_C; else C.p &= ~F_C;
        r = res;
    }
    if (m8) { C.a = (C.a & 0xFF00) | (r & 0xFF); nz8(r); } else { C.a = r; nz16(r); }
}

static void do_cmp(u16 reg, u16 v, int w8)
{
    u32 r = w8 ? (u32)(u8)reg - (u8)v : (u32)reg - v;
    if (w8 ? (u8)reg >= (u8)v : reg >= v) C.p |= F_C; else C.p &= ~F_C;
    nzw(r, w8);
}

static u16 shiftop(int op, u16 v, int m8)
{
    u32 r; int top = m8 ? 0x80 : 0x8000; u32 mask = m8 ? 0xFF : 0xFFFF;
    switch (op) {
    case 0: /* ASL */ if (v & top) C.p |= F_C; else C.p &= ~F_C; r = (v << 1) & mask; break;
    case 1: { /* ROL */ u32 c = C.p & F_C; if (v & top) C.p |= F_C; else C.p &= ~F_C; r = ((v << 1) | c) & mask; break; }
    case 2: /* LSR */ if (v & 1) C.p |= F_C; else C.p &= ~F_C; r = (v & mask) >> 1; break;
    case 3: { /* ROR */ u32 c = C.p & F_C; if (v & 1) C.p |= F_C; else C.p &= ~F_C; r = ((v & mask) >> 1) | (c ? top : 0); break; }
    case 4: r = (v + 1) & mask; break;
    default: r = (v - 1) & mask; break;
    }
    nzw(r, m8);
    return r;
}

static void rmw(u32 ea, int op)
{
    if (M8) { u8 v = rd(ea); io(); v = shiftop(op, v, 1); wr(ea, v); }
    else    { u16 v = rd16(ea); io(); v = shiftop(op, v, 0); wr(ea + 1, v >> 8); wr(ea, v); }
}

static void tsb_trb(u32 ea, int trb)
{
    if (M8) {
        u8 v = rd(ea); io();
        if (!(v & C.a & 0xFF)) C.p |= F_Z; else C.p &= ~F_Z;
        v = trb ? v & ~C.a : v | C.a; wr(ea, v);
    } else {
        u16 v = rd16(ea); io();
        if (!(v & C.a)) C.p |= F_Z; else C.p &= ~F_Z;
        v = trb ? v & ~C.a : v | C.a; wr(ea + 1, v >> 8); wr(ea, v);
    }
}

static void do_bit(u32 ea, int imm)
{
    if (M8) {
        u8 v = rd(ea);
        if (!(v & C.a & 0xFF)) C.p |= F_Z; else C.p &= ~F_Z;
        if (!imm) C.p = (C.p & ~(F_N | F_V)) | (v & 0xC0);
    } else {
        u16 v = rd16(ea);
        if (!(v & C.a)) C.p |= F_Z; else C.p &= ~F_Z;
        if (!imm) C.p = (C.p & ~(F_N | F_V)) | ((v >> 8) & 0xC0);
    }
}

/* store of register `r` with width flag */
static void store(u32 ea, u16 r, int w8)
{
    if (w8) wr(ea, r); else { wr(ea, r); wr(ea + 1, r >> 8); }
}
static u16 load(u32 ea, int w8) { return w8 ? rd(ea) : rd16(ea); }

static void set_x_flag_fix(void) { if (C.p & F_X) { C.x &= 0xFF; C.y &= 0xFF; } }

static void branch(int cond)
{
    s8 o = fetch8();
    if (cond) { io(); C.pc += o; }
}

/* ------------------------------------------------------------ interrupts */
static void interrupt(int type)
{
    /* type: 0 NMI, 1 IRQ, 2 BRK, 3 COP */
    static const u16 vn[4] = { 0xFFEA, 0xFFEE, 0xFFE6, 0xFFE4 };
    static const u16 ve[4] = { 0xFFFA, 0xFFFE, 0xFFFE, 0xFFF4 };
    io(); io();
    if (!C.e) push8(C.pb);
    push16(C.pc);
    u8 p = C.p;
    if (C.e) { p |= 0x20; if (type >= 2) p |= 0x10; else p &= ~0x10; }
    push8(p);
    C.p |= F_I; C.p &= ~F_D;
    C.pb = 0;
    C.pc = rd16(C.e ? ve[type] : vn[type]);
}

void cpu_reset(void)
{
    C.a = C.x = C.y = 0; C.s = 0x1FF; C.d = 0; C.db = 0; C.pb = 0;
    C.p = 0x34; C.e = 1; C.wai = C.stp = 0; C.nmi_pending = C.irq_line = 0;
    C.pc = rd16(0xFFFC);
}

/* addressing-mode for the regular 8-op ALU group, indexed by opcode & 0x1F */
enum { AM_NONE = 0, AM_IDPX, AM_SR, AM_DP, AM_ILDP, AM_IMM, AM_ABS, AM_LONG,
       AM_IDPY, AM_IDP, AM_ISRY, AM_DPX, AM_ILDPY, AM_ABSY, AM_ABSX, AM_LONGX };
static const u8 alu_mode[32] = {
    [0x01] = AM_IDPX, [0x03] = AM_SR, [0x05] = AM_DP, [0x07] = AM_ILDP, [0x09] = AM_IMM,
    [0x0D] = AM_ABS, [0x0F] = AM_LONG, [0x11] = AM_IDPY, [0x12] = AM_IDP, [0x13] = AM_ISRY,
    [0x15] = AM_DPX, [0x17] = AM_ILDPY, [0x19] = AM_ABSY, [0x1D] = AM_ABSX, [0x1F] = AM_LONGX,
};

static u32 alu_ea(int mode, int store_op)
{
    switch (mode) {
    case AM_IDPX: return a_idpx();
    case AM_SR: return a_sr();
    case AM_DP: return a_dp();
    case AM_ILDP: return a_ildp();
    case AM_IMM: { u32 ea = ((u32)C.pb << 16) | C.pc; C.pc += M8 ? 1 : 2; return ea; }
    case AM_ABS: return a_abs();
    case AM_LONG: return a_long();
    case AM_IDPY: return a_idpy(store_op);
    case AM_IDP: return a_idp();
    case AM_ISRY: return a_isry();
    case AM_DPX: return a_dpx();
    case AM_ILDPY: return a_ildpy();
    case AM_ABSY: return a_absi(C.y, store_op);
    case AM_ABSX: return a_absi(C.x, store_op);
    default: return a_longx();
    }
}

static void alu_group(u8 op)
{
    int grp = op >> 5, mode = alu_mode[op & 0x1F];
    int m8 = M8;
    u32 ea = alu_ea(mode, grp == 4);
    if (grp == 4) { store(ea, C.a, m8); return; }
    u16 v = load(ea, m8);
    switch (grp) {
    case 0: if (m8) { C.a = (C.a & 0xFF00) | ((C.a | v) & 0xFF); nz8(C.a); } else { C.a |= v; nz16(C.a); } break;
    case 1: if (m8) { C.a = (C.a & 0xFF00) | ((C.a & v) & 0xFF); nz8(C.a); } else { C.a &= v; nz16(C.a); } break;
    case 2: if (m8) { C.a = (C.a & 0xFF00) | ((C.a ^ v) & 0xFF); nz8(C.a); } else { C.a ^= v; nz16(C.a); } break;
    case 3: do_adc(v); break;
    case 5: if (m8) { C.a = (C.a & 0xFF00) | (v & 0xFF); nz8(v); } else { C.a = v; nz16(v); } break;
    case 6: do_cmp(C.a, v, m8); break;
    case 7: do_sbc(v); break;
    }
}

static inline void set_a_from(u16 v)   /* transfer into A honouring M */
{
    if (M8) { C.a = (C.a & 0xFF00) | (v & 0xFF); nz8(v); } else { C.a = v; nz16(v); }
}
static inline void set_x(u16 *r, u16 v)
{
    if (X8) { *r = v & 0xFF; nz8(*r); } else { *r = v; nz16(v); }
}

void cpu_step(void)
{
    if (C.stp) { bus_tick(6); return; }
    if (C.nmi_pending == 2) C.nmi_pending = 1;       /* latch: taken at the following boundary */
    else if (C.nmi_pending) {
        C.nmi_pending = 0; C.wai = 0;
        interrupt(0);
        return;
    }
    if (C.irq_line) {
        if (!(C.p & F_I)) { C.wai = 0; interrupt(1); return; }
        C.wai = 0;           /* WAI resumes even when I is set */
    }
    if (C.wai) { bus_tick(6); return; }

    u8 op = fetch8();
    switch (op) {
    case 0x00: fetch8(); interrupt(2); break;                 /* BRK */
    case 0x02: fetch8(); interrupt(3); break;                 /* COP */
    case 0x04: tsb_trb(a_dp(), 0); break;
    case 0x06: rmw(a_dp(), 0); break;
    case 0x08: io(); push8(C.p); break;                       /* PHP */
    case 0x0A: io(); if (M8) C.a = (C.a & 0xFF00) | shiftop(0, C.a & 0xFF, 1); else C.a = shiftop(0, C.a, 0); break;
    case 0x0B: io(); push16(C.d); break;                      /* PHD */
    case 0x0C: tsb_trb(a_abs(), 0); break;
    case 0x0E: rmw(a_abs(), 0); break;
    case 0x10: branch(!(C.p & F_N)); break;
    case 0x14: tsb_trb(a_dp(), 1); break;
    case 0x16: rmw(a_dpx(), 0); break;
    case 0x18: io(); C.p &= ~F_C; break;
    case 0x1A: io(); if (M8) { C.a = (C.a & 0xFF00) | shiftop(4, C.a & 0xFF, 1); } else C.a = shiftop(4, C.a, 0); break;
    case 0x1B: io(); C.s = C.e ? (0x100 | (C.a & 0xFF)) : C.a; break;   /* TCS */
    case 0x1C: tsb_trb(a_abs(), 1); break;
    case 0x1E: rmw(a_absi(C.x, 1), 0); break;
    case 0x20: { u16 t = fetch16(); io(); push16(C.pc - 1); C.pc = t; break; }   /* JSR */
    case 0x22: { u16 t = fetch16(); u8 b = fetch8(); push8(C.pb); io(); push16(C.pc - 1); C.pc = t; C.pb = b; break; } /* JSL */
    case 0x24: do_bit(a_dp(), 0); break;
    case 0x26: rmw(a_dp(), 1); break;
    case 0x28: io(); io(); C.p = pull8(); if (C.e) C.p |= 0x30; set_x_flag_fix(); break; /* PLP */
    case 0x2A: io(); if (M8) C.a = (C.a & 0xFF00) | shiftop(1, C.a & 0xFF, 1); else C.a = shiftop(1, C.a, 0); break;
    case 0x2B: io(); io(); C.d = pull16(); nz16(C.d); break;  /* PLD */
    case 0x2C: do_bit(a_abs(), 0); break;
    case 0x2E: rmw(a_abs(), 1); break;
    case 0x30: branch(C.p & F_N); break;
    case 0x34: do_bit(a_dpx(), 0); break;
    case 0x36: rmw(a_dpx(), 1); break;
    case 0x38: io(); C.p |= F_C; break;
    case 0x3A: io(); if (M8) { C.a = (C.a & 0xFF00) | shiftop(5, C.a & 0xFF, 1); } else C.a = shiftop(5, C.a, 0); break;
    case 0x3B: io(); C.a = C.s; nz16(C.a); break;             /* TSC */
    case 0x3C: do_bit(a_absi(C.x, 0), 0); break;
    case 0x3E: rmw(a_absi(C.x, 1), 1); break;
    case 0x40: {                                              /* RTI */
        io(); io();
        C.p = pull8(); C.pc = pull16();
        if (C.e) C.p |= 0x30; else C.pb = pull8();
        set_x_flag_fix();
        break; }
    case 0x42: fetch8(); break;                               /* WDM */
    case 0x44: case 0x54: {                                   /* MVP / MVN */
        u8 d = fetch8(), s = fetch8();
        C.db = d;
        u8 v = rd(((u32)s << 16) | C.x); wr(((u32)d << 16) | C.y, v);
        if (op == 0x54) { C.x++; C.y++; } else { C.x--; C.y--; }
        if (X8) { C.x &= 0xFF; C.y &= 0xFF; }
        io(); io();
        C.a--;
        if (C.a != 0xFFFF) C.pc -= 3;
        break; }
    case 0x46: rmw(a_dp(), 2); break;
    case 0x48: io(); if (M8) push8(C.a); else push16(C.a); break;   /* PHA */
    case 0x4A: io(); if (M8) C.a = (C.a & 0xFF00) | shiftop(2, C.a & 0xFF, 1); else C.a = shiftop(2, C.a, 0); break;
    case 0x4B: io(); push8(C.pb); break;
    case 0x4C: C.pc = fetch16(); break;                       /* JMP abs */
    case 0x4E: rmw(a_abs(), 2); break;
    case 0x50: branch(!(C.p & F_V)); break;
    case 0x56: rmw(a_dpx(), 2); break;
    case 0x58: io(); C.p &= ~F_I; break;
    case 0x5A: io(); if (X8) push8(C.y); else push16(C.y); break;
    case 0x5B: io(); C.d = C.a; nz16(C.d); break;             /* TCD */
    case 0x5C: { u16 t = fetch16(); u8 b = fetch8(); C.pc = t; C.pb = b; break; } /* JML */
    case 0x5E: rmw(a_absi(C.x, 1), 2); break;
    case 0x60: io(); io(); C.pc = pull16() + 1; io(); break;  /* RTS */
    case 0x62: { u16 o = fetch16(); io(); push16(C.pc + o); break; }   /* PER */
    case 0x64: store(a_dp(), 0, M8); break;                   /* STZ */
    case 0x66: rmw(a_dp(), 3); break;
    case 0x68: io(); io(); if (M8) { u8 v = pull8(); C.a = (C.a & 0xFF00) | v; nz8(v); } else { C.a = pull16(); nz16(C.a); } break;
    case 0x6A: io(); if (M8) C.a = (C.a & 0xFF00) | shiftop(3, C.a & 0xFF, 1); else C.a = shiftop(3, C.a, 0); break;
    case 0x6B: io(); io(); C.pc = pull16() + 1; C.pb = pull8(); break;   /* RTL */
    case 0x6C: { u16 p = fetch16(); C.pc = rd16w(p); break; } /* JMP (abs) in bank 0 */
    case 0x6E: rmw(a_abs(), 3); break;
    case 0x70: branch(C.p & F_V); break;
    case 0x74: store(a_dpx(), 0, M8); break;
    case 0x76: rmw(a_dpx(), 3); break;
    case 0x78: io(); C.p |= F_I; break;
    case 0x7A: io(); io(); if (X8) { C.y = pull8(); nz8(C.y); } else { C.y = pull16(); nz16(C.y); } break;
    case 0x7B: io(); C.a = C.d; nz16(C.a); break;             /* TDC */
    case 0x7C: { u16 p = fetch16() + C.x; io(); C.pc = rd16(((u32)C.pb << 16) | p); break; }
    case 0x7E: rmw(a_absi(C.x, 1), 3); break;
    case 0x80: branch(1); break;
    case 0x82: { u16 o = fetch16(); io(); C.pc += o; break; } /* BRL */
    case 0x84: store(a_dp(), C.y, X8); break;
    case 0x86: store(a_dp(), C.x, X8); break;
    case 0x88: io(); set_x(&C.y, C.y - 1); break;
    case 0x89: do_bit(alu_ea(AM_IMM, 0), 1); break;           /* BIT # */
    case 0x8A: io(); set_a_from(C.x); break;
    case 0x8B: io(); push8(C.db); break;
    case 0x8C: store(a_abs(), C.y, X8); break;
    case 0x8E: store(a_abs(), C.x, X8); break;
    case 0x90: branch(!(C.p & F_C)); break;
    case 0x94: store(a_dpx(), C.y, X8); break;
    case 0x96: store(a_dpy(), C.x, X8); break;
    case 0x98: io(); set_a_from(C.y); break;
    case 0x9A: io(); C.s = C.e ? (0x100 | (C.x & 0xFF)) : C.x; break;   /* TXS */
    case 0x9B: io(); set_x(&C.y, C.x); break;                 /* TXY */
    case 0x9C: store(a_abs(), 0, M8); break;
    case 0x9E: store(a_absi(C.x, 1), 0, M8); break;
    case 0xA0: { int w8 = X8; u32 ea = ((u32)C.pb << 16) | C.pc; C.pc += w8 ? 1 : 2; set_x(&C.y, load(ea, w8)); break; }
    case 0xA2: { int w8 = X8; u32 ea = ((u32)C.pb << 16) | C.pc; C.pc += w8 ? 1 : 2; set_x(&C.x, load(ea, w8)); break; }
    case 0xA4: set_x(&C.y, load(a_dp(), X8)); break;
    case 0xA6: set_x(&C.x, load(a_dp(), X8)); break;
    case 0xA8: io(); set_x(&C.y, C.a); break;                 /* TAY */
    case 0xAA: io(); set_x(&C.x, C.a); break;                 /* TAX */
    case 0xAB: io(); io(); C.db = pull8(); nz8(C.db); break;  /* PLB */
    case 0xAC: set_x(&C.y, load(a_abs(), X8)); break;
    case 0xAE: set_x(&C.x, load(a_abs(), X8)); break;
    case 0xB0: branch(C.p & F_C); break;
    case 0xB4: set_x(&C.y, load(a_dpx(), X8)); break;
    case 0xB6: set_x(&C.x, load(a_dpy(), X8)); break;
    case 0xB8: io(); C.p &= ~F_V; break;
    case 0xBA: io(); set_x(&C.x, C.s); break;                 /* TSX */
    case 0xBB: io(); set_x(&C.x, C.y); break;                 /* TYX */
    case 0xBC: set_x(&C.y, load(a_absi(C.x, 0), X8)); break;
    case 0xBE: set_x(&C.x, load(a_absi(C.y, 0), X8)); break;
    case 0xC0: { int w8 = X8; u32 ea = ((u32)C.pb << 16) | C.pc; C.pc += w8 ? 1 : 2; do_cmp(C.y, load(ea, w8), w8); break; }
    case 0xC2: { u8 m = fetch8(); io(); C.p &= ~m; if (C.e) C.p |= 0x30; break; }       /* REP */
    case 0xC4: do_cmp(C.y, load(a_dp(), X8), X8); break;
    case 0xC6: rmw(a_dp(), 5); break;
    case 0xC8: io(); set_x(&C.y, C.y + 1); break;
    case 0xCA: io(); set_x(&C.x, C.x - 1); break;
    case 0xCB: io(); C.wai = 1; break;                        /* WAI */
    case 0xCC: do_cmp(C.y, load(a_abs(), X8), X8); break;
    case 0xCE: rmw(a_abs(), 5); break;
    case 0xD0: branch(!(C.p & F_Z)); break;
    case 0xD4: { u32 p = a_dp(); push16(rd16w(p)); break; }   /* PEI */
    case 0xD6: rmw(a_dpx(), 5); break;
    case 0xD8: io(); C.p &= ~F_D; break;
    case 0xDA: io(); if (X8) push8(C.x); else push16(C.x); break;
    case 0xDB: io(); io(); C.stp = 1; break;                  /* STP */
    case 0xDC: { u16 p = fetch16(); u16 l = rd16w(p); C.pc = l; C.pb = rd((p + 2) & 0xFFFF); break; }  /* JML [abs] */
    case 0xDE: rmw(a_absi(C.x, 1), 5); break;
    case 0xE0: { int w8 = X8; u32 ea = ((u32)C.pb << 16) | C.pc; C.pc += w8 ? 1 : 2; do_cmp(C.x, load(ea, w8), w8); break; }
    case 0xE2: { u8 m = fetch8(); io(); C.p |= m; set_x_flag_fix(); break; }              /* SEP */
    case 0xE4: do_cmp(C.x, load(a_dp(), X8), X8); break;
    case 0xE6: rmw(a_dp(), 4); break;
    case 0xE8: io(); set_x(&C.x, C.x + 1); break;
    case 0xEA: io(); break;                                   /* NOP */
    case 0xEB: {                                              /* XBA */
        io(); io(); C.a = (C.a >> 8) | (C.a << 8); nz8(C.a & 0xFF); break; }
    case 0xEC: do_cmp(C.x, load(a_abs(), X8), X8); break;
    case 0xEE: rmw(a_abs(), 4); break;
    case 0xF0: branch(C.p & F_Z); break;
    case 0xF4: { u16 v = fetch16(); push16(v); break; }       /* PEA */
    case 0xF6: rmw(a_dpx(), 4); break;
    case 0xF8: io(); C.p |= F_D; break;
    case 0xFA: io(); io(); if (X8) { C.x = pull8(); nz8(C.x); } else { C.x = pull16(); nz16(C.x); } break;
    case 0xFB: {                                              /* XCE */
        io(); int c = C.p & F_C; if (C.e) C.p |= F_C; else C.p &= ~F_C;
        C.e = c;
        if (C.e) { C.p |= 0x30; C.x &= 0xFF; C.y &= 0xFF; C.s = 0x100 | (C.s & 0xFF); }
        break; }
    case 0xFC: {                                              /* JSR (abs,x) */
        u16 lo = fetch8(); push16(C.pc);
        u16 p = lo | (fetch8() << 8); io();
        C.pc = rd16(((u32)C.pb << 16) | (u16)(p + C.x)); break; }
    case 0xFE: rmw(a_absi(C.x, 1), 4); break;
    default:
        if (alu_mode[op & 0x1F] != AM_NONE) alu_group(op);
        break;
    }
}
