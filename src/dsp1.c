/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* dsp1.c - built-in DSP-1: the chip's maths, computed with floating point.
 *
 * Used when no DSP-1 firmware has been supplied (see upd77.c for the firmware route).
 * Values are 16-bit fixed point (1.15, i.e. 0x8000 = 1.0) and angles are 16-bit turns
 * (0x10000 = 360 degrees). The camera model is the one the SNES titles use for Mode 7:
 *
 *   02h Parameter  sets up a camera (focus F, distances Lfe / Les, azimuth Aas, zenith Azs)
 *   0Ah Raster     returns the Mode 7 matrix (A,B,C,D) for one scanline of that camera
 *   06h Project    maps a world point to screen H,V and scale M
 *   0Eh Target     maps a screen point back onto the ground plane
 *
 * The remaining commands are small vector / matrix helpers.
 */
#include "sfc.h"
#include <math.h>
#include <string.h>

#define PI_ 3.14159265358979323846

static int sat16(double v)
{
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int)v;
}

/* 1.15 sine / cosine of a 16-bit angle, truncated like the chip's tables */
static int sn(int a) { int v = (int)(sin(a * PI_ / 32768.0) * 32768.0); return v > 32767 ? 32767 : v; }
static int cs(int a) { int v = (int)(cos(a * PI_ / 32768.0) * 32768.0); return v > 32767 ? 32767 : v; }

/* ---------------------------------------------------------------- camera state */
static struct {
    int cx, cy;                  /* ground point the camera looks at */
    int sin_aas, cos_aas, sin_azs, cos_azs;
    double nx, ny, nz;           /* view direction */
    double gx, gy, gz;           /* eye position */
    double les;
    double centre_z;             /* height of the aim point above the ground */
    int voffset;
    int cos_azs_clip, sin_azs_clip;
} Cam;

static const int max_azs[16] = {
    0x38b4, 0x38b7, 0x38ba, 0x38be, 0x38c0, 0x38c4, 0x38c7, 0x38ca,
    0x38ce, 0x38d0, 0x38d4, 0x38d7, 0x38da, 0x38dd, 0x38e0, 0x38e4
};

static int lead_zeros15(int v)          /* number of left shifts that bring |v| to bit 14 (0..15) */
{
    int e = 0, i = 0x4000;
    if (v < 0) { while ((v & i) && i) { i >>= 1; e++; } }
    else       { while (!(v & i) && i) { i >>= 1; e++; } }
    return e;
}

static void parameter(int fx, int fy, int fz, int lfe, int les, int aas, int azs, int *vof, int *vva, int *cx, int *cy)
{
    Cam.sin_aas = sn(aas); Cam.cos_aas = cs(aas);
    Cam.sin_azs = sn(azs); Cam.cos_azs = cs(azs);
    double sa = sin(aas * PI_ / 32768.0), ca = cos(aas * PI_ / 32768.0);
    double sz = sin(azs * PI_ / 32768.0), cz = cos(azs * PI_ / 32768.0);
    Cam.nx = sz * -sa; Cam.ny = sz * ca; Cam.nz = cz;

    double cxp = fx + lfe * Cam.nx, cyp = fy + lfe * Cam.ny, czp = fz + lfe * Cam.nz;
    Cam.gx = cxp - les * Cam.nx; Cam.gy = cyp - les * Cam.ny; Cam.gz = czp - les * Cam.nz;
    Cam.les = les;
    Cam.centre_z = czp;

    /* the zenith angle is limited so the horizon stays on screen */
    int e = lead_zeros15((int)czp);
    int mx = max_azs[e > 15 ? 15 : e];
    int clipped = azs;
    if (azs < 0) { if (clipped < -mx + 1) clipped = -mx + 1; }
    else if (clipped > mx) clipped = mx;
    double az = clipped * PI_ / 32768.0;
    double tz = tan(az);
    Cam.sin_azs_clip = sn(clipped); Cam.cos_azs_clip = cs(clipped);

    *cx = Cam.cx = sat16(floor(cxp + czp * tz * sa));
    *cy = Cam.cy = sat16(floor(cyp - czp * tz * ca));

    *vof = 0;
    if (azs != clipped || azs == mx) {
        int d = azs == -32768 ? -32767 - mx : azs - mx;
        double dd = d * PI_ / 32768.0;
        if (dd > 1.0) dd = 1.0;
        *vof = sat16(floor(les * tan(dd)));
    }
    Cam.voffset = (les * Cam.cos_azs_clip) >> 15;
    double s = sin(az);
    *vva = s != 0 ? sat16(floor(-les * cos(az) / s)) : 0;
}

static void raster(int vs, int *a, int *b, int *c, int *d)
{
    int den = ((vs * Cam.sin_azs) >> 15) + Cam.voffset;
    if (den == 0) { *a = *b = *c = *d = 0; return; }
    double s = 256.0 * Cam.centre_z / den;
    double s2 = s * 32768.0 / (Cam.cos_azs_clip ? Cam.cos_azs_clip : 1);
    *a = sat16(floor(s * Cam.cos_aas / 32768.0));
    *c = sat16(floor(s * Cam.sin_aas / 32768.0));
    *b = sat16(floor(-s2 * Cam.sin_aas / 32768.0));
    *d = sat16(floor(s2 * Cam.cos_aas / 32768.0));
}

static void project(int x, int y, int z, int *h, int *v, int *m)
{
    double px = x - Cam.gx, py = y - Cam.gy, pz = z - Cam.gz;
    double depth = px * Cam.nx + py * Cam.ny + pz * Cam.nz;
    double ca = Cam.cos_aas / 32768.0, sa = Cam.sin_aas / 32768.0;
    double cz = Cam.cos_azs / 32768.0, sz = Cam.sin_azs / 32768.0;
    double hh = px * ca + py * sa;
    double vv = px * cz * -sa + py * cz * ca - pz * sz;
    double den = Cam.les - depth;
    if (den == 0) { *h = *v = *m = 0; return; }
    double s = Cam.les / den;
    *h = sat16(floor(hh * s));
    *v = sat16(floor(vv * s));
    *m = sat16(floor(256.0 * s));
}

static void target(int h, int v, int *x, int *y)
{
    int den = ((v * Cam.sin_azs) >> 15) + Cam.voffset;
    if (den == 0) { *x = Cam.cx; *y = Cam.cy; return; }
    double k = Cam.centre_z / den;
    double u = h * k, w = v * k * 32768.0 / (Cam.cos_azs_clip ? Cam.cos_azs_clip : 1);
    double ca = Cam.cos_aas / 32768.0, sa = Cam.sin_aas / 32768.0;
    *x = sat16(floor(Cam.cx + u * ca - w * sa));
    *y = sat16(floor(Cam.cy - u * sa + w * ca));
}

/* ---------------------------------------------------------------- attitude matrices */
static int mat[3][3][3];          /* three matrices (A, B, C) */

static void set_matrix(int which, int m, int zr, int yr, int xr)
{
    int sz = sn(zr), cz = cs(zr), sy = sn(yr), cy = cs(yr), sx = sn(xr), cx = cs(xr);
    m >>= 1;
    int (*M)[3] = mat[which];
    int mcz = (m * cz) >> 15, msz = (m * sz) >> 15;
    M[0][0] = (mcz * cy) >> 15;
    M[0][1] = -((msz * cy) >> 15);
    M[0][2] = (m * sy) >> 15;
    M[1][0] = ((msz * cx) >> 15) + ((((mcz * sx) >> 15) * sy) >> 15);
    M[1][1] = ((mcz * cx) >> 15) - ((((msz * sx) >> 15) * sy) >> 15);
    M[1][2] = -(((m * sx) >> 15) * cy >> 15);
    M[2][0] = ((msz * sx) >> 15) - ((((mcz * cx) >> 15) * sy) >> 15);
    M[2][1] = ((mcz * sx) >> 15) + ((((msz * cx) >> 15) * sy) >> 15);
    M[2][2] = (((m * cx) >> 15) * cy) >> 15;
}

static void apply(int which, int transpose, int a, int b, int c, int *o0, int *o1, int *o2)
{
    int (*M)[3] = mat[which];
    int in[3] = { a, b, c }, out[3];
    for (int i = 0; i < 3; i++) {
        int s = 0;
        for (int j = 0; j < 3; j++) s += (in[j] * (transpose ? M[j][i] : M[i][j])) >> 15;
        out[i] = s;
    }
    *o0 = (short)out[0]; *o1 = (short)out[1]; *o2 = (short)out[2];
}

/* ---------------------------------------------------------------- inverse (mantissa, exponent) */
static void inverse(int coef, int exp, int *ic, int *ie)
{
    if (coef == 0) { *ic = 0x7FFF; *ie = 0x2F; return; }
    int sign = 1;
    if (coef < 0) { if (coef < -32767) coef = -32767; coef = -coef; sign = -1; }
    while (coef < 0x4000) { coef <<= 1; exp--; }
    if (coef == 0x4000) {
        if (sign == 1) *ic = 0x7FFF;
        else { *ic = -0x4000; exp--; }
    } else {
        *ic = sign * (int)((1 << 29) / coef);
    }
    *ie = 1 - exp;
}

/* ---------------------------------------------------------------- command port */
static struct {
    u8  cmd;
    int wleft, wbyte, wptr;
    int rleft, rbyte, rptr;
    u16 wtmp;
    short in[8], out[8];
    int  raster_vs;
} D;

static const u8 in_words[64] = { [0x00]=2,[0x10]=2,[0x30]=2,[0x20]=2,[0x04]=2,[0x24]=2,[0x08]=3,[0x18]=4,[0x38]=4,[0x28]=3,
    [0x0C]=3,[0x2C]=3,[0x1C]=6,[0x3C]=6,[0x02]=7,[0x12]=7,[0x22]=7,[0x32]=7,[0x0A]=1,[0x1A]=1,[0x2A]=1,[0x3A]=1,
    [0x06]=3,[0x16]=3,[0x26]=3,[0x36]=3,[0x0E]=2,[0x1E]=2,[0x2E]=2,[0x3E]=2,
    [0x01]=4,[0x05]=4,[0x11]=4,[0x15]=4,[0x21]=4,[0x25]=4,
    [0x0D]=3,[0x09]=3,[0x1D]=3,[0x19]=3,[0x2D]=3,[0x29]=3,[0x03]=3,[0x13]=3,[0x23]=3,[0x33]=3,
    [0x0B]=3,[0x1B]=3,[0x2B]=3,[0x3B]=3,[0x14]=6,[0x34]=6,[0x0F]=1,[0x1F]=1,[0x2F]=1,[0x3F]=1 };

static void ret(int n, int a, int b, int c, int d)
{
    D.out[0] = (short)a; D.out[1] = (short)b; D.out[2] = (short)c; D.out[3] = (short)d;
    D.rleft = n; D.rptr = 0; D.rbyte = 0;
}

static void run_raster(void)
{
    int a, b, c, d;
    raster(D.raster_vs, &a, &b, &c, &d);
    D.raster_vs++;
    ret(4, a, b, c, d);
}

static void run(void)
{
    short *i = D.in;
    int a, b, c, d;
    switch (D.cmd) {
    case 0x00: ret(1, (i[0] * i[1]) >> 15, 0, 0, 0); break;
    case 0x20: ret(1, ((i[0] * i[1]) >> 15) + 1, 0, 0, 0); break;
    case 0x10: case 0x30: inverse(i[0], i[1], &a, &b); ret(2, a, b, 0, 0); break;
    case 0x04: case 0x24: ret(2, (sn(i[0]) * i[1]) >> 15, (cs(i[0]) * i[1]) >> 15, 0, 0); break;
    case 0x08: { int size = (i[0] * i[0] + i[1] * i[1] + i[2] * i[2]) << 1; ret(2, size & 0xFFFF, (size >> 16) & 0xFFFF, 0, 0); break; }
    case 0x18: ret(1, (i[0] * i[0] + i[1] * i[1] + i[2] * i[2] - i[3] * i[3]) >> 15, 0, 0, 0); break;
    case 0x38: ret(1, ((i[0] * i[0] + i[1] * i[1] + i[2] * i[2] - i[3] * i[3]) >> 15) + 1, 0, 0, 0); break;
    case 0x28: ret(1, (int)sqrt((double)i[0] * i[0] + (double)i[1] * i[1] + (double)i[2] * i[2]), 0, 0, 0); break;
    case 0x0C: case 0x2C: {
        int s = sn(i[0]), co = cs(i[0]);
        ret(2, ((i[2] * s) >> 15) + ((i[1] * co) >> 15), ((i[2] * co) >> 15) - ((i[1] * s) >> 15), 0, 0);
        break; }
    case 0x1C: case 0x3C: {                        /* rotate about Z, then Y, then X */
        int x = i[3], y = i[4], z = i[5];
        int x1 = ((y * sn(i[0])) >> 15) + ((x * cs(i[0])) >> 15);
        int y1 = ((y * cs(i[0])) >> 15) - ((x * sn(i[0])) >> 15);
        x = (short)x1; y = (short)y1;
        int z1 = ((x * sn(i[1])) >> 15) + ((z * cs(i[1])) >> 15);
        x1 = ((x * cs(i[1])) >> 15) - ((z * sn(i[1])) >> 15);
        z = (short)z1;
        int y2 = ((z * sn(i[2])) >> 15) + ((y * cs(i[2])) >> 15);
        int z2 = ((z * cs(i[2])) >> 15) - ((y * sn(i[2])) >> 15);
        ret(3, x1, y2, z2, 0);
        break; }
    case 0x02: case 0x12: case 0x22: case 0x32:
        parameter(i[0], i[1], i[2], i[3], i[4], i[5], i[6], &a, &b, &c, &d);
        ret(4, a, b, c, d);
        break;
    case 0x0A: case 0x1A: case 0x2A: case 0x3A:
        D.raster_vs = i[0];
        run_raster();
        break;
    case 0x06: case 0x16: case 0x26: case 0x36: project(i[0], i[1], i[2], &a, &b, &c); ret(3, a, b, c, 0); break;
    case 0x0E: case 0x1E: case 0x2E: case 0x3E: target(i[0], i[1], &a, &b); ret(2, a, b, 0, 0); break;
    case 0x01: case 0x05: set_matrix(0, i[0], i[1], i[2], i[3]); break;
    case 0x11: case 0x15: set_matrix(1, i[0], i[1], i[2], i[3]); break;
    case 0x21: case 0x25: set_matrix(2, i[0], i[1], i[2], i[3]); break;
    case 0x0D: case 0x09: apply(0, 0, i[0], i[1], i[2], &a, &b, &c); ret(3, a, b, c, 0); break;
    case 0x1D: case 0x19: apply(1, 0, i[0], i[1], i[2], &a, &b, &c); ret(3, a, b, c, 0); break;
    case 0x2D: case 0x29: apply(2, 0, i[0], i[1], i[2], &a, &b, &c); ret(3, a, b, c, 0); break;
    case 0x03: case 0x33: apply(0, 1, i[0], i[1], i[2], &a, &b, &c); ret(3, a, b, c, 0); break;
    case 0x13: apply(1, 1, i[0], i[1], i[2], &a, &b, &c); ret(3, a, b, c, 0); break;
    case 0x23: apply(2, 1, i[0], i[1], i[2], &a, &b, &c); ret(3, a, b, c, 0); break;
    case 0x0B: ret(1, (i[0] * mat[0][0][0] + i[1] * mat[0][0][1] + i[2] * mat[0][0][2]) >> 15, 0, 0, 0); break;
    case 0x1B: case 0x3B: ret(1, (i[0] * mat[1][0][0] + i[1] * mat[1][0][1] + i[2] * mat[1][0][2]) >> 15, 0, 0, 0); break;
    case 0x2B: ret(1, (i[0] * mat[2][0][0] + i[1] * mat[2][0][1] + i[2] * mat[2][0][2]) >> 15, 0, 0, 0); break;
    case 0x14: case 0x34: {                         /* gyrate: fold a body-frame rotation into angles */
        double zr = i[0], xr = i[1], yr = i[2], u = i[3], f = i[4], l = i[5];
        double sy = sin(yr * PI_ / 32768.0), cy = cos(yr * PI_ / 32768.0);
        double cx = cos(xr * PI_ / 32768.0), tx = tan(xr * PI_ / 32768.0);
        double zz = zr + (cx != 0 ? (u * cy - f * sy) / cx : 0);
        double xx = xr + u * sy + f * cy;
        double yy = yr - (u * cy + f * sy) * tx + l;
        ret(3, sat16(floor(zz)), sat16(floor(xx)), sat16(floor(yy)), 0);
        break; }
    case 0x0F: case 0x1F: case 0x2F: case 0x3F: ret(1, 0, 0, 0, 0); break;     /* RAM test: pass */
    }
}

static u8 dr_read(void)
{
    if (!D.rleft) return 0;
    u16 w = (u16)D.out[D.rptr];
    u8 v = D.rbyte ? w >> 8 : w & 0xFF;
    if (D.rbyte) {
        D.rbyte = 0; D.rptr++;
        if (--D.rleft == 0 && (D.cmd & 0x0F) == 0x0A) run_raster();     /* raster: next line follows automatically */
    } else D.rbyte = 1;
    return v;
}

static void dr_write(u8 v)
{
    if (!D.wleft) {
        if (v == 0x80) return;                      /* NOP: games use it to resynchronise */
        D.cmd = v & 0x3F; D.rleft = 0; D.wptr = 0; D.wbyte = 0;
        D.wleft = in_words[D.cmd];
        return;
    }
    if (!D.wbyte) { D.wtmp = v; D.wbyte = 1; return; }
    D.in[D.wptr++] = (short)(D.wtmp | (v << 8));
    D.wbyte = 0;
    if (--D.wleft == 0) run();
}

/* ---------------------------------------------------------------- mapping */
static int map(u32 a, int *is_sr)
{
    u32 bank = (a >> 16) & 0x7F, off = a & 0xFFFF;
    if (!S.cart.hirom) {
        if (S.cart.rom_size > 0x100000) {
            if (bank >= 0x60 && bank < 0x70 && off < 0x8000) { *is_sr = off >= 0x4000; return 1; }
        } else {
            if (bank >= 0x30 && bank < 0x40 && off >= 0x8000) { *is_sr = off >= 0xC000; return 1; }
            if (bank < 0x20 && off >= 0x6000 && off < 0x8000) { *is_sr = off >= 0x7000; return 1; }
        }
    } else if (bank < 0x20 && off >= 0x6000 && off < 0x8000) { *is_sr = off >= 0x7000; return 1; }
    return 0;
}

void dsp1_hle_reset(void) { memset(&D, 0, sizeof D); memset(&Cam, 0, sizeof Cam); memset(mat, 0, sizeof mat); }

int dsp1_hle_read(u32 addr, u8 *v)
{
    int sr;
    if (!S.cart.dsp1 || !map(addr, &sr)) return 0;
    *v = sr ? 0x80 : dr_read();
    return 1;
}

int dsp1_hle_write(u32 addr, u8 v)
{
    int sr;
    if (!S.cart.dsp1 || !map(addr, &sr)) return 0;
    if (!sr) dr_write(v);
    return 1;
}

int dsp1_hle_state(u8 *p, int save)
{
    if (save) { memcpy(p, &D, sizeof D); memcpy(p + sizeof D, &Cam, sizeof Cam); memcpy(p + sizeof D + sizeof Cam, mat, sizeof mat); }
    else      { memcpy(&D, p, sizeof D); memcpy(&Cam, p + sizeof D, sizeof Cam); memcpy(mat, p + sizeof D + sizeof Cam, sizeof mat); }
    return (int)(sizeof D + sizeof Cam + sizeof mat);
}
