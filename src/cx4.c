/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* cx4.c - Capcom CX4 (Mega Man X2 / X3): sprite, bitmap and wireframe coprocessor.
 *
 * The chip exposes 8 KB of work RAM at $6000-$7FFF. Writing the command port ($7F4F)
 * runs an operation whose parameters and results live at fixed RAM offsets; writing
 * $7F47 starts a DMA from cartridge ROM into the RAM. Maths use floating point and
 * libm rather than the chip's lookup tables.
 */
#include "sfc.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

static u8 R[0x2000];

#define PI_ 3.14159265358979323846
/* offsets wrap inside the 8 KB RAM, as the address lines do on the chip */
#define M_(o) ((o) & 0x1FFF)
static int rd16(int o)       { return (s16)(R[M_(o)] | (R[M_(o + 1)] << 8)); }
static int rdu16(int o)      { return R[M_(o)] | (R[M_(o + 1)] << 8); }
static int rd24(int o)       { return R[M_(o)] | (R[M_(o + 1)] << 8) | (R[M_(o + 2)] << 16); }
static void wr16(int o, int v) { R[M_(o)] = (u8)v; R[M_(o + 1)] = (u8)(v >> 8); }
static void wr32(int o, int v) { wr16(o, v); wr16(o + 2, v >> 16); }

/* angles are 9-bit (512 = full turn); amplitudes are 16-bit fixed point, +-32767 = +-1.0 */
static int fsin(int a)
{
    int v = (int)(sin((a & 511) * (2 * PI_ / 512)) * 32768.0);
    return v > 32767 ? 32767 : v < -32767 ? -32767 : v;
}
static int fcos(int a) { return fsin(a + 128); }

/* byte `off` past the LoROM address (bank:addr); every access is masked to the ROM image */
static u8 romb(u32 bank, u32 addr, u32 off)
{
    return S.cart.rom[((((bank << 15) | (addr & 0x7FFF))) + off) & S.cart.rom_mask];
}
static int rom16(u32 bank, u32 addr, u32 off) { return (s16)((romb(bank, addr, off) << 8) | romb(bank, addr, off + 1)); }

/* ---------------------------------------------------------------- 3-D transform */
typedef struct { double x, y, z; } V3;

/* rotate about X, then Y, then Z; angles in 1/128 turn (the chip's wireframe unit) */
static V3 rotate_xyz(V3 v, int ax, int ay, int az)
{
    double t = -(double)ax * PI_ / 64, c = cos(t), s = sin(t);
    double y = v.y * c - v.z * s, z = v.y * s + v.z * c;
    t = -(double)ay * PI_ / 64; c = cos(t); s = sin(t);
    double x = v.x * c + z * s;
    z = -v.x * s + z * c;
    t = -(double)az * PI_ / 64; c = cos(t); s = sin(t);
    V3 r = { x * c - y * s, x * s + y * c, z };
    return r;
}

/* plain scaled rotation used by the model drawer / command 2D */
static void xform_scaled(int x, int y, int z, int ax, int ay, int az, int scale, int *ox, int *oy)
{
    V3 v = rotate_xyz((V3){ x, y, z }, ax, ay, az);
    *ox = (s16)(int)(v.x * scale / 256);
    *oy = (s16)(int)(v.y * scale / 256);
}

/* perspective version used by the line-list command (centre z = 0x95) */
static void xform_persp(int x, int y, int z, int ax, int ay, int az, int scale, int *ox, int *oy)
{
    V3 v = rotate_xyz((V3){ x, y, z - 0x95 }, ax, ay, az);
    *ox = (s16)(int)(v.x * scale / (0x90 * (v.z + 0x95)) * 0x95);
    *oy = (s16)(int)(v.y * scale / (0x90 * (v.z + 0x95)) * 0x95);
}

/* ---------------------------------------------------------------- line stepping */
/* fixed-point step (8.8) along the major axis; returns the pixel count */
static int line_step(int dx, int dy, int *sx, int *sy)
{
    if (abs(dx) > abs(dy)) {
        *sy = (s16)((256 * dy) / abs(dx));
        *sx = dx < 0 ? -256 : 256;
        return abs(dx) + 1;
    }
    if (dy) {
        *sx = (s16)((256 * dx) / abs(dy));
        *sy = dy < 0 ? -256 : 256;
        return abs(dy) + 1;
    }
    *sx = dx; *sy = dy;
    return 0;
}

/* ---------------------------------------------------------------- sprite list -> OAM */
static void op_oam(void)
{
    int first = R[0x626], count = R[0x620];
    int offx = rd16(0x621), offy = rd16(0x623);
    u8 *oam = R + first * 4;
    u8 *hi  = R + 0x200 + (first >> 2);
    int room = 128 - first;
    int shift = (first & 3) * 2;                    /* position of this sprite's 2 bits in the high table */

    for (int i = 0; i < room; i++) oam[i * 4 + 1] = 0xE0;     /* park unused sprites off-screen */
    if (!count) return;

    for (int n = 0; n < count; n++) {
        const u8 *d = R + 0x220 + n * 16;
        int X = rd16(0x220 + n * 16) - offx, Y = rd16(0x222 + n * 16) - offy;
        u8 base = d[5], attr = d[4] | d[6];
        u32 tb = d[9], ta = d[7] | (d[8] << 8);
        int parts = romb(tb, ta, 0);
        int single = parts == 0;
        if (single) parts = 1;
        for (int p = 0; p < parts; p++) {
            u8 e[4] = { romb(tb, ta, 1 + p * 4), romb(tb, ta, 2 + p * 4), romb(tb, ta, 3 + p * 4), romb(tb, ta, 4 + p * 4) };
            u8 ox, oy, name, flags, bits;
            if (single) {
                ox = (u8)X; oy = (u8)Y; name = base; flags = attr;
                bits = 0x02 | ((X & 0x100) ? 0x01 : 0);          /* large size, X bit 8 */
            } else {
                int bx = (s8)e[1], by = (s8)e[2];
                int big = (e[0] & 0x20) != 0;
                if (attr & 0x40) bx = -bx - 8;
                bx += X;
                if (big && (attr & 0x40)) bx -= 8;
                if (bx < -16 || bx > 272) continue;
                if (attr & 0x80) by = -by - 8;
                by += Y;
                if (big && (attr & 0x80)) by -= 8;
                if (by < -16 || by > 224) continue;
                ox = (u8)bx; oy = (u8)by;
                flags = attr ^ (e[0] & 0xC0);
                name = base + e[3];
                bits = (big ? 0x02 : 0) | ((bx & 0x100) ? 0x01 : 0);
            }
            if (room <= 0) continue;
            oam[0] = ox; oam[1] = oy; oam[2] = name; oam[3] = flags;
            *hi = (*hi & ~(3 << shift)) | (bits << shift);
            oam += 4; room--;
            shift = (shift + 2) & 7;
            if (shift == 0) hi++;
        }
    }
}

/* ---------------------------------------------------------------- bitmap scale / rotate */
static void op_bitmap(int pad)
{
    int ang = rdu16(0x1F80) & 0x1FF;
    int xs = rdu16(0x1F8F), ys = rdu16(0x1F92);
    if (xs & 0x8000) xs = 0x7FFF;
    if (ys & 0x8000) ys = 0x7FFF;
    int A, B, C, D;
    if      (ang == 0)   { A =  xs; B = 0;   C = 0;   D =  ys; }
    else if (ang == 128) { A = 0;   B = -ys; C = xs;  D = 0;   }
    else if (ang == 256) { A = -xs; B = 0;   C = 0;   D = -ys; }
    else if (ang == 384) { A = 0;   B = ys;  C = -xs; D = 0;   }
    else {
        A = (fcos(ang) * xs) >> 15;  B = -((fsin(ang) * ys) >> 15);
        C = (fsin(ang) * xs) >> 15;  D = (fcos(ang) * ys) >> 15;
    }
    int w = R[0x1F89] & ~7, h = R[0x1F8C] & ~7;
    memset(R, 0, (w + pad / 4) * h / 2);
    int cx = rd16(0x1F83), cy = rd16(0x1F86);
    int32_t lx = (cx << 12) - cx * A - cx * B, ly = (cy << 12) - cy * C - cy * D;
    int out = 0; u8 bit = 0x80;
    for (int y = 0; y < h; y++) {
        uint32_t X = (uint32_t)lx, Y = (uint32_t)ly;
        for (int x = 0; x < w; x++) {
            u8 px = 0;
            if ((X >> 12) < (uint32_t)w && (Y >> 12) < (uint32_t)h) {
                uint32_t a = (Y >> 12) * w + (X >> 12);
                px = R[0x600 + (a >> 1)];
                if (a & 1) px >>= 4;
            }
            /* planar 2bpp-pair tile layout: bits 0/1 in the first row pair, 2/3 sixteen bytes on */
            if (px & 1) R[out & 0x1FFF] |= bit;
            if (px & 2) R[(out + 1) & 0x1FFF] |= bit;
            if (px & 4) R[(out + 16) & 0x1FFF] |= bit;
            if (px & 8) R[(out + 17) & 0x1FFF] |= bit;
            bit >>= 1;
            if (!bit) { bit = 0x80; out += 32; }
            X += A; Y += C;
        }
        out += 2 + pad;
        if (out & 0x10) out &= ~0x10; else out -= w * 4 + pad;
        lx += B; ly += D;
    }
}

/* ---------------------------------------------------------------- wireframe */
static void plot_line(int x1, int y1, int z1, int x2, int y2, int z2, u8 col)
{
    int ax = R[0x1F86], ay = R[0x1F87], az = R[0x1F88], sc = R[0x1F90];
    int px, py, qx, qy;
    xform_scaled(x1, y1, z1, ax, ay, az, sc, &px, &py);
    xform_scaled(x2, y2, z2, ax, ay, az, sc, &qx, &qy);
    int X = (s16)(px + 48) << 8, Y = (s16)(py + 48) << 8;
    int dx = (s16)((s16)(qx + 48) - (s16)(px + 48)), dy = (s16)((s16)(qy + 48) - (s16)(py + 48));
    int sx, sy, n = line_step(dx, dy, &sx, &sy);
    if (!n) n = 1;
    for (; n > 0; n--, X += sx, Y += sy) {
        int x = (s16)(X >> 8), y = (s16)(Y >> 8);
        if (x < 0 || y < 0 || x > 95 || y > 95) continue;
        int a = 0x300 + (y >> 3) * 192 + ((x >> 3) << 4) + (y & 7) * 2;
        u8 keep = (u8)((0x7F >> (x & 7)) | (0x7F << (8 - (x & 7))));
        R[a] &= keep; R[a + 1] &= keep;
        if (col & 1) R[a] |= ~keep;
        if (col & 2) R[a + 1] |= ~keep;
    }
}

static void op_wire(void)
{
    u32 bank = R[0x1F82], base = rdu16(0x1F80);
    for (int n = R[0x295], i = 0; n > 0; n--, i += 5) {
        u32 pa = (romb(bank, base, i) << 8) | romb(bank, base, i + 1);
        int back = i;
        while (pa == 0xFFFF && back >= 5) { back -= 5; pa = (romb(bank, base, back + 2) << 8) | romb(bank, base, back + 3); }   /* repeat of previous endpoint */
        u32 pb = (romb(bank, base, i + 2) << 8) | romb(bank, base, i + 3);
        plot_line(rom16(bank, pa, 0), rom16(bank, pa, 2), rom16(bank, pa, 4),
                  rom16(bank, pb, 0), rom16(bank, pb, 2), rom16(bank, pb, 4), romb(bank, base, i + 4));
    }
}

static void op_wire_points(void)
{
    int ax = R[0x1F83], ay = R[0x1F86], az = R[0x1F89], sc = R[0x1F8C];
    int cnt = rdu16(0x1F80);
    for (int i = 0; i < cnt; i++) {
        int o = i * 16, tx, ty;
        xform_persp(rd16(o + 1), rd16(o + 5), rd16(o + 9), ax, ay, az, sc, &tx, &ty);
        wr16(o + 1, (s16)(tx + 0x80));
        wr16(o + 5, (s16)(ty + 0x50));
    }
    wr16(0x600, 23); wr16(0x602, 0x60); wr16(0x605, 0x40);
    wr16(0x608, 23); wr16(0x60A, 0x60); wr16(0x60D, 0x40);
    int lines = rdu16(0xB00);
    for (int i = 0; i < lines; i++) {
        int a = R[0xB02 + i * 2] << 4, b = R[0xB03 + i * 2] << 4;
        int dx = (s16)(rd16(b + 1) - rd16(a + 1)), dy = (s16)(rd16(b + 5) - rd16(a + 5)), sx, sy;
        int n = line_step(dx, dy, &sx, &sy);
        int o = i * 8;
        wr16(o + 0x600, n ? n : 1); wr16(o + 0x602, (s16)sx); wr16(o + 0x605, (s16)sy);
    }
}

/* ---------------------------------------------------------------- trapezoid edge table */
static void op_trapezoid(void)
{
    int a1 = rdu16(0x1F8C) & 0x1FF, a2 = rdu16(0x1F8F) & 0x1FF;
    int c1 = fcos(a1), c2 = fcos(a2);
    int t1 = c1 ? (int)(((int64_t)fsin(a1) << 16) / c1) : (int)0x80000000;
    int t2 = c2 ? (int)(((int64_t)fsin(a2) << 16) / c2) : (int)0x80000000;
    int y = (s16)(rd16(0x1F83) - rd16(0x1F89));
    int base = rd16(0x1F86) - rd16(0x1F80), width = rd16(0x1F93);
    for (int j = 0; j < 225; j++, y++) {
        int l = 1, r = 0;
        if (y >= 0) {
            l = (s16)(((t1 * y) >> 16) + base);
            r = (s16)(((t2 * y) >> 16) + base + width);
            if (l < 0 && r < 0) { l = 1; r = 0; }
            else if (l > 255 && r > 255) { l = 255; r = 254; }
            else {
                if (l < 0) l = 0; else if (l > 255) l = 255;
                if (r < 0) r = 0; else if (r > 255) r = 255;
            }
        }
        R[0x800 + j] = (u8)l;
        R[0x900 + j] = (u8)r;
    }
}

/* ---------------------------------------------------------------- command dispatch */
static void command(u8 v)
{
    if (R[0x1F4D] == 0x0E && v < 0x40 && !(v & 0xC3)) { R[0x1F80] = v >> 2; return; }
    switch (v) {
    case 0x00:
        switch (R[0x1F4D]) {
        case 0x00: op_oam(); break;
        case 0x03: op_bitmap(0); break;
        case 0x05: op_wire_points(); break;
        case 0x07: op_bitmap(64); break;
        case 0x08: op_wire(); break;
        }
        break;
    case 0x01:
        memset(R + 0x300, 0, 16 * 12 * 3 * 4);
        op_wire();
        break;
    case 0x05: {                                    /* ratio */
        int d = rd16(0x1F83), q = 0x10000;
        if (d) q = (s16)(0x10000 / d) * rd16(0x1F81) >> 8;
        wr16(0x1F80, q);
        break; }
    case 0x0D: {                                    /* scale a vector to a given length */
        double x = rd16(0x1F80), y = rd16(0x1F83), len = sqrt(x * x + y * y);
        double k = rd16(0x1F86) / len;
        wr16(0x1F89, (s16)(int)(x * k * 0.98));
        wr16(0x1F8C, (s16)(int)(y * k * 0.99));
        break; }
    case 0x10: {                                    /* polar -> rectangular */
        int a = rdu16(0x1F80) & 0x1FF, dist = rd16(0x1F83);
        int x = (dist * fcos(a)) >> 15, y = (dist * fsin(a)) >> 15;
        u8 keep = R[0x1F8C];
        y -= y >> 6;
        wr32(0x1F86, x); wr32(0x1F89, y);
        R[0x1F8C] = keep;
        break; }
    case 0x13: {                                    /* polar -> rectangular, double radius, rounded */
        int a = rdu16(0x1F80) & 0x1FF, d2 = rd16(0x1F83) * 2;
        int x = fcos(a) * d2, y = fsin(a) * d2;
        x = (x >> 8) + ((x >> 7) & 1); y = (y >> 8) + ((y >> 7) & 1);
        wr32(0x1F86, x); wr16(0x1F89, y); R[0x1F8B] = (u8)(y >> 16);
        break; }
    case 0x15: {                                    /* hypotenuse */
        double x = rd16(0x1F80), y = rd16(0x1F83);
        wr16(0x1F80, (s16)(int)sqrt(x * x + y * y));
        break; }
    case 0x1F: {                                    /* angle of (x, y), 9-bit */
        int x = rd16(0x1F80), y = rd16(0x1F83), r;
        if (x == 0) r = y > 0 ? 0x80 : 0x180;
        else {
            r = (s16)(int)(atan((double)y / x) / (2 * PI_) * 512);
            if (x < 0) r += 0x100;
            r &= 0x1FF;
        }
        wr16(0x1F86, r);
        break; }
    case 0x22: op_trapezoid(); break;
    case 0x25: wr32(0x1F80, (uint32_t)rd24(0x1F80) * (uint32_t)rd24(0x1F83)); break;
    case 0x2D: {
        int tx, ty;
        xform_scaled(rd16(0x1F81), rd16(0x1F84), rd16(0x1F87), R[0x1F89], R[0x1F8A], R[0x1F8B], R[0x1F90], &tx, &ty);
        wr16(0x1F80, tx); wr16(0x1F83, ty);
        break; }
    case 0x40: {
        unsigned sum = 0;
        for (int i = 0; i < 0x800; i++) sum += R[i];
        wr16(0x1F80, sum);
        break; }
    case 0x54: {
        int32_t a = rd24(0x1F80);
        if (a & 0x800000) a |= ~0xFFFFFF;
        int64_t p = (int64_t)a * a;
        wr32(0x1F83, (uint32_t)p); wr16(0x1F87, (uint32_t)(p >> 32));
        break; }
    case 0x5C: {                                    /* immediate ROM constants */
        static const uint32_t im[12] = { 0xFF000000u, 0xFF00FFFFu, 0xFF000000u, 0x0000FFFFu, 0x0000FFFFu, 0x7FFFFF80u,
                                         0xFF008000u, 0x7FFF007Fu, 0xFFFF7FFFu, 0xFF010000u, 0x0100FEFFu, 0x00FEFF00u };
        for (int i = 0; i < 12; i++) wr32(i * 4, im[i]);
        break; }
    case 0x89: R[0x1F80] = 0x36; R[0x1F81] = 0x43; R[0x1F82] = 0x05; break;
    }
}

/* ---------------------------------------------------------------- bus interface */
static int mapped(u32 a) { u32 b = (a >> 16) & 0x7F, o = a & 0xFFFF; return b < 0x40 && o >= 0x6000 && o < 0x8000; }

void cx4_reset(void) { memset(R, 0, sizeof R); }

int cx4_read(u32 a, u8 *v)
{
    if (!mapped(a)) return 0;
    u32 o = (a & 0xFFFF) - 0x6000;
    *v = o == 0x1F5E ? 0 : R[o];
    return 1;
}

int cx4_write(u32 a, u8 v)
{
    if (!mapped(a)) return 0;
    u32 o = (a & 0xFFFF) - 0x6000;
    R[o] = v;
    if (o == 0x1F4F) command(v);
    else if (o == 0x1F47) {
        u32 n = rdu16(0x1F43), src = ((u32)R[0x1F42] << 16) | rdu16(0x1F40), dst = rdu16(0x1F45) & 0x1FFF;
        for (u32 i = 0; i < n; i++) R[(dst + i) & 0x1FFF] = bus_peek(src + i);
    }
    return 1;
}

int cx4_state(u8 *p, int save)
{
    if (save) memcpy(p, R, sizeof R); else memcpy(R, p, sizeof R);
    return (int)sizeof R;
}
