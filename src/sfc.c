/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* sfc.c - system: cartridge (LoROM/HiROM/ExHiROM, SRAM), memory bus,
 * CPU I/O registers, DMA/HDMA, scanline timing and the public API. */
#include "sfc.h"
#include <stdlib.h>
#include <string.h>

SNES S;

/* ================================================================ cartridge */

static int ck_ok(const u8 *r, u32 size, u32 base)
{
    if (base + 0x40 > size) return 0;
    const u8 *h = r + base;
    return (u16)((h[0x1C] | (h[0x1D] << 8)) + (h[0x1E] | (h[0x1F] << 8))) == 0xFFFF;
}

static int score_header(const u8 *r, u32 size, u32 base)
{
    if (base + 0x40 > size) return -100;
    const u8 *h = r + base;
    int score = 0;
    u16 ck = h[0x1C] | (h[0x1D] << 8);
    u16 cc = h[0x1E] | (h[0x1F] << 8);
    if ((u16)(ck + cc) == 0xFFFF) score += 8;
    u8 map = h[0x15];
    int hi = (base == 0xFFC0 || base == 0x40FFC0);
    if ((map & 0x0F) == (hi ? 1 : 0)) score += 3;
    if ((map & 0xE0) == 0x20) score += 1;
    u16 reset = h[0x3C] | (h[0x3D] << 8);
    if (reset >= 0x8000) score += 3; else score -= 4;
    for (int i = 0; i < 21; i++) {
        u8 c = h[i];
        if (c >= 0x20 && c < 0x7F) score++;
        else if (c >= 0xA0) score++;   /* JIS half-width katakana */
        else if (c != 0) score -= 2;
    }
    if (h[0x17] > 0x10) score -= 3;
    return score;
}

void cart_free(void)
{
    free(S.cart.rom);
    free(S.cart.sram);
    memset(&S.cart, 0, sizeof S.cart);
}

int cart_load(const u8 *data, u32 size)
{
    if (!data || size < 0x8000) return -1;
    if ((size & 0x3FF) == 512) { data += 512; size -= 512; }  /* copier header */
    cart_free();

    int lo = score_header(data, size, 0x7FC0);
    int hi = score_header(data, size, 0xFFC0);
    int ex = size > 0x400000 ? score_header(data, size, 0x40FFC0) : -100;
    u32 base; int hirom;
    if (ex > hi && ex > lo) { base = 0x40FFC0; hirom = 1; }
    else if (hi > lo)       { base = 0xFFC0;   hirom = 1; }
    else                    { base = 0x7FC0;   hirom = 0; }

    /* Interleaved HiROM dump: header sits at the LoROM position but declares a HiROM map.
     * The file holds the upper 32K half of every 64K bank first, then all lower halves. */
    u8 *deint = NULL;
    if (!hirom && base == 0x7FC0 && size >= 0x100000 && !(size & 0xFFFF) && ((data[0x7FC0 + 0x15] & 0xEF) == 0x21) && ck_ok(data, size, 0x7FC0) && !ck_ok(data, size, 0xFFC0)) {
        u32 nb = size >> 16;
        deint = (u8 *)malloc(size);
        if (deint) {
            for (u32 k = 0; k < nb; k++) {
                memcpy(deint + k * 0x10000 + 0x8000, data + k * 0x8000, 0x8000);
                memcpy(deint + k * 0x10000, data + (nb + k) * 0x8000, 0x8000);
            }
            data = deint; base = 0xFFC0; hirom = 1;
        }
    }

    /* pad to a power of two, mirroring the tail */
    u32 p2 = 1; while (p2 < size) p2 <<= 1;
    u8 *rom = (u8 *)malloc(p2);
    if (!rom) return -2;
    memcpy(rom, data, size);
    if (p2 > size) {
        u32 half = p2 >> 1, tail = size - half;
        for (u32 i = size; i < p2; i += tail)
            memcpy(rom + i, rom + half, (p2 - i < tail) ? p2 - i : tail);
    }
    Cart *c = &S.cart;
    c->rom = rom; c->rom_size = size; c->rom_mask = p2 - 1;
    c->hirom = hirom;
    const u8 *h = data + base;
    memcpy(c->title, h, 21); c->title[21] = 0;
    for (int i = 0; i < 21; i++) if (!c->title[i]) c->title[i] = ' ';
    for (int i = 20; i >= 0 && c->title[i] == ' '; i--) c->title[i] = 0;
    c->fastrom = (h[0x15] & 0x30) == 0x30;
    c->type = h[0x16];
    {
        int dspc = ((c->type & 0x0F) >= 3 && (c->type >> 4) == 0);
        int other = ((c->type >> 4) == 0x0F);
        int ext = h[-1];
        c->dsp2 = dspc && strstr(c->title, "DUNGEON");
        c->dsp3 = dspc && strstr(c->title, "GUNDAM");
        c->dsp4 = dspc && (strstr(c->title, "TOP GEAR") || strstr(c->title, "PLANET"));
        c->dsp1 = dspc && !c->dsp2 && !c->dsp3 && !c->dsp4;
        c->spc7110 = other && c->type != 0xF3 && ext == 0x00;
        c->st010 = other && c->type != 0xF3 && ext == 0x01 && (strstr(c->title, "F1 ROC") || strstr(c->title, "EXHAUST"));
        c->st011 = other && c->type != 0xF3 && ext == 0x01 && !c->st010;
    }
    c->gsu = ((c->type & 0x0F) >= 3 && (c->type >> 4) == 1);
    c->obc1 = ((c->type & 0x0F) >= 3 && (c->type >> 4) == 2);
    c->sdd1 = ((c->type & 0x0F) >= 3 && (c->type >> 4) == 4);
    c->c4 = (c->type == 0xF3);
    c->sa1 = ((c->type & 0x0F) >= 3 && (c->type >> 4) == 3);
    c->coproc = c->dsp1 || c->gsu || c->obc1 || c->sdd1 || c->c4 || c->sa1 || c->dsp3 || c->dsp4 || c->st010 || c->st011;
    u8 region = h[0x19];
    c->pal = (region >= 2 && region <= 0x0C) || region == 0x11;
    u8 sr = h[0x18];
    c->sram_size = (sr && sr < 12) ? (1024u << sr) : 0;
    if (c->sram_size > 0x20000) c->sram_size = 0x20000;
    /* some carts declare no SRAM but have battery (type byte); give them 8K */
    u8 type = h[0x16];
    if (c->gsu && c->sram_size < 0x8000) c->sram_size = 0x8000;
    if (c->obc1 && c->sram_size < 0x2000) c->sram_size = 0x2000;
    if (c->sa1 && c->sram_size < 0x8000) c->sram_size = 0x8000;
    if (!c->sram_size && (type == 2 || type == 5 || type == 6 || type == 0x35 || type == 0x34))
        c->sram_size = 0x2000;
    if (c->sram_size) {
        c->sram = (u8 *)malloc(c->sram_size);
        if (c->sram) memset(c->sram, 0xFF, c->sram_size);   /* blank battery RAM reads as 0xFF */
        c->sram_mask = c->sram_size - 1;
    }
    free(deint);
    return 0;
}

u8 cart_read(u32 addr, int *handled)
{
    Cart *c = &S.cart;
    u32 bank = addr >> 16, off = addr & 0xFFFF;
    *handled = 1;
    if (c->coproc) { u8 cv; if (chip_read(addr, &cv)) return cv; }
    if (!c->hirom) {
        if ((bank & 0x7F) >= 0x70 && (bank & 0x7F) <= 0x7D && off < 0x8000) {
            if (c->sram) return c->sram[((bank & 0x0F) * 0x8000 + off) & c->sram_mask];
            *handled = 0; return 0;
        }
        if (off >= 0x8000)
            return c->rom[(((bank & 0x7F) << 15) | (off & 0x7FFF)) & c->rom_mask];
        if ((bank >= 0x40 && bank < 0x70) || (bank >= 0xC0 && bank < 0xF0)) {
            if (c->rom_size > 0x400000)           /* ExLoROM: lower half = upper 2MB of the ROM */
                return c->rom[(0x400000 + (((bank & 0x3F) << 15) | off)) & c->rom_mask];
            return c->rom[(((bank & 0x7F) << 15) | (off & 0x7FFF)) & c->rom_mask];
        }
        *handled = 0; return 0;
    }
    /* HiROM / ExHiROM */
    if ((bank & 0x7F) >= 0x20 && (bank & 0x7F) < 0x40 && off >= 0x6000 && off < 0x8000) {
        if (c->sram) return c->sram[(((bank & 0x1F) << 13) | (off & 0x1FFF)) & c->sram_mask];
        *handled = 0; return 0;
    }
    if ((bank >= 0x40 && bank < 0x7E) || bank >= 0xC0 || off >= 0x8000) {
        u32 idx;
        if (bank >= 0xC0)      idx = ((bank - 0xC0) << 16) | off;
        else if (bank >= 0x80) idx = ((bank & 0x3F) << 16) | off;
        else if (bank >= 0x40) idx = ((bank - 0x40) << 16) | off;
        else                   idx = (bank << 16) | off;
        if (c->rom_mask >= 0x7FFFFF && bank >= 0x40 && bank < 0x7E) idx += 0x400000; /* ExHiROM */
        return c->rom[idx & c->rom_mask];
    }
    *handled = 0; return 0;
}

int cart_write(u32 addr, u8 v)
{
    Cart *c = &S.cart;
    u32 bank = addr >> 16, off = addr & 0xFFFF;
    if (c->coproc && chip_write(addr, v)) return 1;
    if (!c->sram) return 0;
    if (!c->hirom) {
        if ((bank & 0x7F) >= 0x70 && (bank & 0x7F) <= 0x7D && off < 0x8000) {
            c->sram[((bank & 0x0F) * 0x8000 + off) & c->sram_mask] = v;
            return 1;
        }
        return 0;
    }
    if ((bank & 0x7F) >= 0x20 && (bank & 0x7F) < 0x40 && off >= 0x6000 && off < 0x8000) {
        c->sram[(((bank & 0x1F) << 13) | (off & 0x1FFF)) & c->sram_mask] = v;
        return 1;
    }
    return 0;
}

/* ================================================================ bus / timing / DMA */

#define HBLANK_CLK   1096
#define HDMA_CLK     1104
#define NMI_DELAY    8

static int pending_clk;       /* master clocks not yet given to the APU */

/* Brings the APU / coprocessor up to the present before the CPU touches the shared ports, so a
 * port access lands at the right point of the SPC700's instruction stream. */
static void sync_apu(void)
{
    if (pending_clk) { int p = pending_clk; pending_clk = 0; apu_run(p); chip_run(p); }
}
static int irq_trig;          /* hc at which the H/V IRQ fires on this line, or -1 */
static int irq_fired;
static int hblank_done;
static int joy_commit_line;

void bus_write_nt(u32 addr, u8 v);

/* ------------------------------------------------------------ timing */
static int speed(u32 a)
{
    u32 bank = a >> 16, off = a & 0xFFFF;
    if ((bank & 0xFE) == 0x7E) return 8;
    if (bank < 0x40 || (bank >= 0x80 && bank < 0xC0)) {
        if (off < 0x2000) return 8;
        if (off < 0x4000) return 6;
        if (off < 0x4200) return 12;
        if (off < 0x6000) return 6;
        if (off < 0x8000) return 8;
        return (bank >= 0x80 && (S.memsel & 1)) ? 6 : 8;
    }
    if (bank < 0x80) return 8;
    return (S.memsel & 1) ? 6 : 8;
}

void bus_tick(int clocks) { S.hc += clocks; pending_clk += clocks; }

/* ------------------------------------------------------------ reads */
static u8 io_read(u32 off)
{
    switch (off) {
    case 0x4016: {
        u8 d = (S.joy_shift[0] >> 15) & 1;
        S.joy_shift[0] = (S.joy_shift[0] << 1) | 1;
        return (S.last_bus & 0xFC) | d;
    }
    case 0x4017: {
        u8 d = (S.joy_shift[1] >> 15) & 1;
        S.joy_shift[1] = (S.joy_shift[1] << 1) | 1;
        return 0x1C | d;
    }
    case 0x4210: { u8 v = (S.rdnmi & 0x80) | 0x02 | (S.last_bus & 0x70); if (S.rdnmi & 0x80) S.cpu.nmi_pending = 0; S.rdnmi &= 0x7F; return v; }
    case 0x4211: { u8 v = (S.timeup & 0x80) | (S.last_bus & 0x7F); S.timeup = 0; S.cpu.irq_line = 0; return v; }
    case 0x4212: {
        u8 v = (S.last_bus & 0x3E);
        if (S.hvbjoy & 0x80) v |= 0x80;
        if (S.hc >= HBLANK_CLK || S.hc < 4) v |= 0x40;
        if (S.joy_busy) v |= 1;
        return v;
    }
    case 0x4213: return S.wrio;
    case 0x4214: return S.rddiv & 0xFF;
    case 0x4215: return S.rddiv >> 8;
    case 0x4216: return S.rdmpy & 0xFF;
    case 0x4217: return S.rdmpy >> 8;
    case 0x4218: case 0x4219: case 0x421A: case 0x421B:
    case 0x421C: case 0x421D: case 0x421E: case 0x421F: {
        int n = (off - 0x4218) >> 1;
        return (off & 1) ? S.joy_auto[n] >> 8 : S.joy_auto[n] & 0xFF;
    }
    }
    if (off >= 0x4300 && off < 0x4380) {
        int c = (off >> 4) & 7;
        switch (off & 0xF) {
        case 0: return S.dma[c].ctrl;
        case 1: return S.dma[c].dest;
        case 2: return S.dma[c].src & 0xFF;
        case 3: return S.dma[c].src >> 8;
        case 4: return S.dma[c].bank_a;
        case 5: return S.dma[c].size & 0xFF;
        case 6: return S.dma[c].size >> 8;
        case 7: return S.dma[c].ibank;
        case 8: return S.dma[c].haddr & 0xFF;
        case 9: return S.dma[c].haddr >> 8;
        case 0xA: return S.dma[c].hline;
        case 0xB: case 0xF: return S.dma[c].unused;
        }
    }
    return S.last_bus;
}

u8 bus_peek(u32 addr)
{
    u32 bank = addr >> 16, off = addr & 0xFFFF;
    u8 v;
    if ((bank & 0xFE) == 0x7E) {
        v = S.wram[((bank & 1) << 16) | off];
    } else if (bank < 0x40 || (bank >= 0x80 && bank < 0xC0)) {
        if (off < 0x2000) v = S.wram[off];
        else if (off < 0x2100) v = S.last_bus;
        else if (off < 0x2140) v = ppu_read(off);
        else if (off < 0x2180) { sync_apu(); v = apu_port_read(off & 3); }
        else if (off == 0x2180) { v = S.wram[S.wmadd & 0x1FFFF]; S.wmadd = (S.wmadd + 1) & 0x1FFFF; }
        else if (off < 0x4000) { v = S.last_bus; if (S.cart.coproc) chip_read(addr, &v); }
        else if (off < 0x6000) { if (S.cart.sdd1 && off >= 0x4800 && off < 0x4808) chip_read(addr, &v); else v = io_read(off); }
        else { int h; v = cart_read(addr, &h); if (!h) v = S.last_bus; }
    } else {
        int h; v = cart_read(addr, &h); if (!h) v = S.last_bus;
    }
    S.last_bus = v;
    return v;
}

u8 bus_read(u32 addr)
{
    bus_tick(speed(addr));
    return bus_peek(addr);
}

/* ------------------------------------------------------------ irq timer */
static void irq_recalc(void)
{
    int mode = (S.nmitimen >> 4) & 3;
    irq_trig = -1;
    if (mode == 0) return;
    int vmatch = (S.vc == S.vtime);
    if (mode == 1) irq_trig = S.htime * 4 + 14;
    else if (mode == 2) { if (vmatch) irq_trig = 10; }
    else { if (vmatch) irq_trig = S.htime * 4 + 14; }
    if (S.vtime >= S.lines && mode != 1) irq_trig = -1;
}

/* ------------------------------------------------------------ DMA */
static const u8 dma_pat[8][4] = {
    {0, 0, 0, 0}, {0, 1, 0, 1}, {0, 0, 0, 0}, {0, 0, 1, 1},
    {0, 1, 2, 3}, {0, 1, 0, 1}, {0, 0, 0, 0}, {0, 0, 1, 1},
};
static const u8 dma_len[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };

static void dma_xfer_byte(int c, u32 a, int bidx, int to_a)
{
    u32 b = 0x2100 | ((S.dma[c].dest + bidx) & 0xFF);
    if (!to_a) {
        u8 v = bus_peek(a);
        /* writes to the B bus do not tick; bus_write would */
        bus_write_nt(b, v);
    } else {
        u8 v = bus_peek(b);
        bus_write_nt(a, v);
    }
}

static void dma_run(void)
{
    bus_tick(8);
    for (int c = 0; c < 8; c++) {
        if (!(S.mdmaen & (1 << c))) continue;
        bus_tick(8);
        u8 ctrl = S.dma[c].ctrl;
        int mode = ctrl & 7, step = (ctrl >> 3) & 3, to_a = ctrl & 0x80;
        u32 bank = (u32)S.dma[c].bank_a << 16;
        u16 a = S.dma[c].src;
        u32 n = S.dma[c].size ? S.dma[c].size : 0x10000;
        int i = 0;
        int sd = (!to_a && S.cart.sdd1) ? sdd1_dma_begin(c, bank | a) : 0;
        while (n--) {
            if (sd) bus_write_nt(0x2100 | ((S.dma[c].dest + dma_pat[mode][i & 3]) & 0xFF), sdd1_byte());
            else dma_xfer_byte(c, bank | a, dma_pat[mode][i & 3], to_a);
            i++;
            if (step == 0) a++; else if (step == 2) a--;
            bus_tick(8);
        }
        S.dma[c].src = a;
        S.dma[c].size = 0;
    }
    S.mdmaen = 0;
}

static u8 hdma_read(int c, u32 *addr)
{
    u8 v = bus_peek(*addr);
    *addr = (*addr & 0xFF0000) | ((*addr + 1) & 0xFFFF);
    return v;
}

static void hdma_load_header(int c)
{
    u32 t = ((u32)S.dma[c].bank_a << 16) | S.dma[c].haddr;
    u8 cnt = hdma_read(c, &t);
    S.dma[c].hline = cnt;
    if (S.dma[c].ctrl & 0x40) {
        u8 lo = hdma_read(c, &t); u8 hi = hdma_read(c, &t);
        S.dma[c].size = lo | (hi << 8);
    }
    S.dma[c].haddr = t & 0xFFFF;
    if (cnt == 0) S.hdma_active[c] = 0;
    S.dma[c].hdo = 1;
}

static void hdma_init(void)
{
    for (int c = 0; c < 8; c++) {
        S.hdma_active[c] = 0;
        if (!(S.hdmaen & (1 << c))) continue;
        S.dma[c].haddr = S.dma[c].src;
        S.hdma_active[c] = 1;
        hdma_load_header(c);
    }
}

static void hdma_run(void)
{
    int any = 0;
    for (int c = 0; c < 8; c++) if ((S.hdmaen & (1 << c)) && S.hdma_active[c]) any = 1;
    if (!any) return;
    bus_tick(8);
    for (int c = 0; c < 8; c++) {
        if (!(S.hdmaen & (1 << c)) || !S.hdma_active[c]) continue;
        bus_tick(8);
        if (S.dma[c].hdo) {
            int mode = S.dma[c].ctrl & 7, to_a = S.dma[c].ctrl & 0x80;
            int indirect = S.dma[c].ctrl & 0x40;
            u32 src;
            if (indirect) src = ((u32)S.dma[c].ibank << 16) | S.dma[c].size;
            else src = ((u32)S.dma[c].bank_a << 16) | S.dma[c].haddr;
            for (int i = 0; i < dma_len[mode]; i++) {
                dma_xfer_byte(c, src, dma_pat[mode][i], to_a);
                src = (src & 0xFF0000) | ((src + 1) & 0xFFFF);
                bus_tick(8);
            }
            if (indirect) S.dma[c].size = src & 0xFFFF;
            else S.dma[c].haddr = src & 0xFFFF;
        }
        S.dma[c].hline--;
        S.dma[c].hdo = (S.dma[c].hline & 0x80) != 0;
        if ((S.dma[c].hline & 0x7F) == 0) hdma_load_header(c);
    }
}

/* ------------------------------------------------------------ writes */
static void io_write(u32 off, u8 v)
{
    switch (off) {
    case 0x4016:
        if ((S.joy_strobe & 1) && !(v & 1)) {
            S.joy_shift[0] = S.pad[0];
            S.joy_shift[1] = S.pad[1];
        }
        S.joy_strobe = v & 1;
        if (v & 1) { S.joy_shift[0] = S.pad[0]; S.joy_shift[1] = S.pad[1]; }
        return;
    case 0x4200: {
        u8 old = S.nmitimen;
        S.nmitimen = v;
        if (!(old & 0x80) && (v & 0x80) && (S.rdnmi & 0x80)) S.cpu.nmi_pending = 1;
        if (!(v & 0x30)) { S.timeup = 0; S.cpu.irq_line = 0; }
        irq_recalc();
        return;
    }
    case 0x4201:
        if ((S.wrio & 0x80) && !(v & 0x80)) ppu_latch_counters();
        S.wrio = v; return;
    case 0x4202: S.wrmpya = v; return;
    case 0x4203:
        S.wrmpyb = v; S.rdmpy = S.wrmpya * v; S.rddiv = v; return;
    case 0x4204: S.wrdiv = (S.wrdiv & 0xFF00) | v; return;
    case 0x4205: S.wrdiv = (S.wrdiv & 0x00FF) | (v << 8); return;
    case 0x4206:
        S.wrdivb = v;
        if (v) { S.rddiv = S.wrdiv / v; S.rdmpy = S.wrdiv % v; }
        else   { S.rddiv = 0xFFFF; S.rdmpy = S.wrdiv; }
        return;
    case 0x4207: S.htime = (S.htime & 0x100) | v; irq_recalc(); return;
    case 0x4208: S.htime = (S.htime & 0xFF) | ((v & 1) << 8); irq_recalc(); return;
    case 0x4209: S.vtime = (S.vtime & 0x100) | v; irq_recalc(); return;
    case 0x420A: S.vtime = (S.vtime & 0xFF) | ((v & 1) << 8); irq_recalc(); return;
    case 0x420B: S.mdmaen = v; if (v) dma_run(); return;
    case 0x420C: S.hdmaen = v; return;
    case 0x420D: S.memsel = v; return;
    }
    if (off >= 0x4300 && off < 0x4380) {
        int c = (off >> 4) & 7;
        switch (off & 0xF) {
        case 0: S.dma[c].ctrl = v; break;
        case 1: S.dma[c].dest = v; break;
        case 2: S.dma[c].src = (S.dma[c].src & 0xFF00) | v; break;
        case 3: S.dma[c].src = (S.dma[c].src & 0x00FF) | (v << 8); break;
        case 4: S.dma[c].bank_a = v; break;
        case 5: S.dma[c].size = (S.dma[c].size & 0xFF00) | v; break;
        case 6: S.dma[c].size = (S.dma[c].size & 0x00FF) | (v << 8); break;
        case 7: S.dma[c].ibank = v; break;
        case 8: S.dma[c].haddr = (S.dma[c].haddr & 0xFF00) | v; break;
        case 9: S.dma[c].haddr = (S.dma[c].haddr & 0x00FF) | (v << 8); break;
        case 0xA: S.dma[c].hline = v; break;
        case 0xB: case 0xF: S.dma[c].unused = v; break;
        }
    }
}

void bus_write_nt(u32 addr, u8 v)
{
    u32 bank = addr >> 16, off = addr & 0xFFFF;
    S.last_bus = v;
    if ((bank & 0xFE) == 0x7E) { S.wram[((bank & 1) << 16) | off] = v; return; }
    if (bank < 0x40 || (bank >= 0x80 && bank < 0xC0)) {
        if (off < 0x2000) S.wram[off] = v;
        else if (off < 0x2100) { }
        else if (off < 0x2140) ppu_write(off, v);
        else if (off < 0x2180) { sync_apu(); apu_port_write(off & 3, v); }
        else if (off < 0x2184) {
            if (off == 0x2180) { S.wram[S.wmadd & 0x1FFFF] = v; S.wmadd = (S.wmadd + 1) & 0x1FFFF; }
            else if (off == 0x2181) S.wmadd = (S.wmadd & 0x1FF00) | v;
            else if (off == 0x2182) S.wmadd = (S.wmadd & 0x100FF) | (v << 8);
            else S.wmadd = (S.wmadd & 0x0FFFF) | ((v & 1) << 16);
        }
        else if (off < 0x4000) { if (S.cart.coproc) chip_write(addr, v); }
        else if (off >= 0x4000 && off < 0x6000) { if (S.cart.sdd1 && off >= 0x4800 && off < 0x4808) chip_write(addr, v); else io_write(off, v); }
        else if (off >= 0x6000) cart_write(addr, v);
        return;
    }
    cart_write(addr, v);
}

void bus_write(u32 addr, u8 v)
{
    bus_tick(speed(addr));
    bus_write_nt(addr, v);
}

/* ------------------------------------------------------------ scanline events */
static void line_start(void)
{
    S.hvbjoy &= ~0x40;
    hblank_done = 0;
    irq_fired = 0;
    if (S.vc == 0) {
        S.rdnmi &= 0x7F; S.hvbjoy &= 0x7F;
        S.timeup &= 0x7F;
        ppu_frame_start();
        S.vis_lines = (S.ppu.setini & 4) ? 239 : 224;
        S.ppu.fb_h = S.vis_lines;
        if (S.hdmaen) hdma_init();
        else for (int c = 0; c < 8; c++) S.hdma_active[c] = 0;
    }
    if (S.vc == S.vis_lines + 1) {
        S.rdnmi |= 0x80; S.hvbjoy |= 0x80;
        if (S.nmitimen & 0x80) S.cpu.nmi_pending = 2;      /* delivered after one more instruction */
        if (S.nmitimen & 1) { S.joy_busy = 1; joy_commit_line = S.vc + 3; }
        S.ppu.oamadd = S.ppu.oam_reload << 1;
        S.ppu.overscan_frame = (S.ppu.setini & 4) != 0;
    }
    if (S.joy_busy && S.vc == joy_commit_line) {
        S.joy_busy = 0;
        for (int i = 0; i < 4; i++) S.joy_auto[i] = S.pad[i];
    }
    irq_recalc();
}

static void sys_events(void)
{
    for (;;) {
        if (irq_trig >= 0 && !irq_fired && S.hc >= irq_trig) {
            irq_fired = 1; S.timeup |= 0x80; S.cpu.irq_line = 1;
        }
        if (!hblank_done && S.hc >= HBLANK_CLK) {
            hblank_done = 1;
            S.hvbjoy |= 0x40;
            if (S.vc >= 1 && S.vc <= S.vis_lines) ppu_render_line(S.vc - 1);
            if (S.vc < S.vis_lines && S.hdmaen) hdma_run();
        }
        if (S.hc >= LINE_CLOCKS) {
            S.hc -= LINE_CLOCKS;
            S.vc++;
            if (S.vc >= S.lines) { S.vc = 0; S.frame++; S.frame_done = 1; }
            line_start();
            continue;
        }
        break;
    }
}

/* ------------------------------------------------------------ reset / API */
void bus_reset(void)
{
    memset(S.wram, 0, sizeof S.wram);
    S.hc = 0; S.vc = 0; S.frame = 0; S.frame_done = 0;
    S.lines = S.cart.pal ? LINES_PAL : LINES_NTSC;
    S.vis_lines = 224;
    S.nmitimen = 0; S.wrio = 0xFF; S.rdnmi = 0; S.timeup = 0; S.hvbjoy = 0;
    S.htime = S.vtime = 0x1FF;
    S.wrmpya = S.wrmpyb = 0xFF; S.wrdiv = 0xFFFF; S.wrdivb = 0xFF;
    S.rddiv = 0; S.rdmpy = 0;
    S.memsel = 0; S.mdmaen = S.hdmaen = 0;
    S.joy_strobe = 0; S.joy_busy = 0; S.wmadd = 0;
    memset(S.joy_auto, 0, sizeof S.joy_auto);
    memset(S.joy_shift, 0, sizeof S.joy_shift);
    memset(S.dma, 0xFF, sizeof S.dma);
    memset(S.hdma_active, 0, sizeof S.hdma_active);
    S.last_bus = 0;
    pending_clk = 0; irq_trig = -1; irq_fired = 0; hblank_done = 0;
    joy_commit_line = -1;
}

int sfc_load(const u8 *data, u32 size) { return cart_load(data, size); }

void sfc_reset(void)
{
    bus_reset();
    chip_reset();
    ppu_reset();
    apu_reset();
    cpu_reset();
    pending_clk = 0;
    S.hc = 186;
    line_start();
}

void sfc_run_frame(void)
{
    S.frame_done = 0;
    while (!S.frame_done) {
        cpu_step();
        sync_apu();
        sys_events();
    }
}

const u32 *sfc_framebuffer(void) { return S.ppu.fb; }
int sfc_width(void) { return FB_W; }
int sfc_height(void) { return S.ppu.fb_h ? S.ppu.fb_h : 224; }
void sfc_set_pad(int port, unsigned buttons) { if (port >= 0 && port < 4) S.pad[port] = (u16)buttons; }
u8 *sfc_sram(void) { return S.cart.sram; }
u32 sfc_sram_size(void) { return S.cart.sram_size; }
const char *sfc_title(void) { return S.cart.title; }
int sfc_is_pal(void) { return S.cart.pal; }
int sfc_chip_ok(void)
{
    Cart *c = &S.cart;
    if (c->dsp1) return 1;                     /* built-in maths when no firmware is loaded */
    if (c->dsp2 || c->dsp3 || c->dsp4 || c->st010 || c->st011) return upd77_active();
    int k = sfc_chip();
    return k == 0 || k == 3 || k == 4 || k == 5 || k == 7;
}

int sfc_firmware_loaded(void) { return upd77_active(); }

int sfc_chip(void)
{
    u8 t = S.cart.type;
    if (S.cart.c4) return 7;
    if (S.cart.st010 || S.cart.st011) return 8;
    if (S.cart.dsp2) return 9;
    if (S.cart.spc7110) return 10;
    if ((t & 0x0F) < 3) return 0;
    switch (t >> 4) { case 0: return 1; case 1: return 2; case 2: return 3; case 3: return 4; case 4: return 5; }
    return 6;
}

int sfc_audio_read(s16 *out, int max_frames)
{
    int avail = S.apu.audio_w - S.apu.audio_r;
    if (avail > 8192) { S.apu.audio_r = S.apu.audio_w - 8192; avail = 8192; }
    int n = avail < max_frames ? avail : max_frames;
    for (int i = 0; i < n; i++) {
        int k = (S.apu.audio_r + i) & 8191;
        out[2 * i] = S.apu.audio[2 * k];
        out[2 * i + 1] = S.apu.audio[2 * k + 1];
    }
    S.apu.audio_r += n;
    return n;
}

/* ================================================================ save states */
#define BLOB(x) do { if (save) memcpy(p, &(x), sizeof(x)); else memcpy(&(x), p, sizeof(x)); p += sizeof(x); } while (0)

#define STATE_MAGIC 0x31434653u        /* "SFC1" */

u32 sfc_state_size(void)
{
    return 16 + sizeof(SNES) + sizeof(int) * 5 + 2 * 131072 + 8192 + 4096 + 32768;
}

static int state_io(u8 *buf, int save)
{
    u8 *p = buf;
    u32 magic = STATE_MAGIC, sz = sizeof(SNES);
    if (save) { memcpy(p, &magic, 4); memcpy(p + 4, &sz, 4); }
    p += 8;
    if (save) {
        memcpy(p, &S, sizeof S);
    } else {
        Cart keep = S.cart;                 /* ROM / SRAM pointers belong to the running cartridge */
        memcpy(&S, p, sizeof S);
        S.cart = keep;
    }
    p += sizeof S;
    BLOB(pending_clk); BLOB(irq_trig); BLOB(irq_fired); BLOB(hblank_done); BLOB(joy_commit_line);
    if (S.cart.sram_size) {
        if (save) memcpy(p, S.cart.sram, S.cart.sram_size); else memcpy(S.cart.sram, p, S.cart.sram_size);
        p += S.cart.sram_size;
    }
    p += chip_state(p, save);
    p += sa1_state(p, save);
    return (int)(p - buf);
}

int sfc_state_save(u8 *buf)
{
    if (!S.cart.rom) return 0;
    return state_io(buf, 1);
}

int sfc_state_load(const u8 *buf, u32 size)
{
    u32 magic, sz;
    if (!S.cart.rom || size < 8) return -1;
    memcpy(&magic, buf, 4); memcpy(&sz, buf + 4, 4);
    if (magic != STATE_MAGIC || sz != sizeof(SNES)) return -2;
    state_io((u8 *)buf, 0);
    return 0;
}
