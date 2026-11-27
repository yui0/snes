/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* apu.c - SPC700 CPU + S-DSP (BRR, ADSR/GAIN, gaussian interpolation, echo) */
#include "sfc.h"
#include <string.h>

#define A_ (S.apu)

static const short gauss_tab[512] = {
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2,
  2, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 9, 10, 10, 10, 11,
  11, 11, 12, 12, 13, 13, 14, 14, 15, 15, 15, 16, 16, 17, 17, 18, 19, 19, 20, 20, 21, 21, 22, 23, 23,
  24, 24, 25, 26, 27, 27, 28, 29, 29, 30, 31, 32, 32, 33, 34, 35, 36, 36, 37, 38, 39, 40, 41, 42, 43,
  44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 58, 59, 60, 61, 62, 64, 65, 66, 67, 69, 70, 71,
  73, 74, 76, 77, 78, 80, 81, 83, 84, 86, 87, 89, 90, 92, 94, 95, 97, 99, 100, 102, 104, 106, 107,
  109, 111, 113, 115, 117, 118, 120, 122, 124, 126, 128, 130, 132, 134, 137, 139, 141, 143, 145, 147,
  150, 152, 154, 156, 159, 161, 163, 166, 168, 171, 173, 175, 178, 180, 183, 186, 188, 191, 193, 196,
  199, 201, 204, 207, 210, 212, 215, 218, 221, 224, 227, 230, 233, 236, 239, 242, 245, 248, 251, 254,
  257, 260, 263, 267, 270, 273, 276, 280, 283, 286, 290, 293, 297, 300, 304, 307, 311, 314, 318, 321,
  325, 328, 332, 336, 339, 343, 347, 351, 354, 358, 362, 366, 370, 374, 378, 381, 385, 389, 393, 397,
  401, 405, 410, 414, 418, 422, 426, 430, 434, 439, 443, 447, 451, 456, 460, 464, 469, 473, 477, 482,
  486, 491, 495, 499, 504, 508, 513, 517, 522, 527, 531, 536, 540, 545, 550, 554, 559, 563, 568, 573,
  577, 582, 587, 592, 596, 601, 606, 611, 615, 620, 625, 630, 635, 640, 644, 649, 654, 659, 664, 669,
  674, 678, 683, 688, 693, 698, 703, 708, 713, 718, 723, 728, 732, 737, 742, 747, 752, 757, 762, 767,
  772, 777, 782, 787, 792, 797, 802, 806, 811, 816, 821, 826, 831, 836, 841, 846, 851, 855, 860, 865,
  870, 875, 880, 884, 889, 894, 899, 904, 908, 913, 918, 923, 927, 932, 937, 941, 946, 951, 955, 960,
  965, 969, 974, 978, 983, 988, 992, 997, 1001, 1005, 1010, 1014, 1019, 1023, 1027, 1032, 1036, 1040,
  1045, 1049, 1053, 1057, 1061, 1066, 1070, 1074, 1078, 1082, 1086, 1090, 1094, 1098, 1102, 1106,
  1109, 1113, 1117, 1121, 1125, 1128, 1132, 1136, 1139, 1143, 1146, 1150, 1153, 1157, 1160, 1164,
  1167, 1170, 1174, 1177, 1180, 1183, 1186, 1190, 1193, 1196, 1199, 1202, 1205, 1207, 1210, 1213,
  1216, 1219, 1221, 1224, 1227, 1229, 1232, 1234, 1237, 1239, 1241, 1244, 1246, 1248, 1251, 1253,
  1255, 1257, 1259, 1261, 1263, 1265, 1267, 1269, 1270, 1272, 1274, 1275, 1277, 1279, 1280, 1282,
  1283, 1284, 1286, 1287, 1288, 1290, 1291, 1292, 1293, 1294, 1295, 1296, 1297, 1297, 1298, 1299,
  1300, 1300, 1301, 1302, 1302, 1303, 1303, 1303, 1304, 1304, 1304, 1304, 1304, 1305, 1305,
};

static const u8 ipl_rom[64] = {
    0xCD,0xEF,0xBD,0xE8,0x00,0xC6,0x1D,0xD0,0xFC,0x8F,0xAA,0xF4,0x8F,0xBB,0xF5,0x78,
    0xCC,0xF4,0xD0,0xFB,0x2F,0x19,0xEB,0xF4,0xD0,0xFC,0x7E,0xF4,0xD0,0x0B,0xE4,0xF5,
    0xCB,0xF4,0xD7,0x00,0xFC,0xD0,0xF3,0xAB,0x01,0x10,0xEF,0x7E,0xF4,0x10,0xEB,0xBA,
    0xF6,0xDA,0x00,0xBA,0xF4,0xC4,0xF4,0xDD,0x5D,0xD0,0xDB,0x1F,0x00,0x00,0xC0,0xFF,
};

static const u8 spc_cyc[256] = {
    2,8,4,5,3,4,3,6,2,6,5,4,5,4,6,8,  2,8,4,5,4,5,5,6,5,5,6,5,2,2,4,6,
    2,8,4,5,3,4,3,6,2,6,5,4,5,4,5,4,  2,8,4,5,4,5,5,6,5,5,6,5,2,2,3,8,
    2,8,4,5,3,4,3,6,2,6,4,4,5,4,6,6,  2,8,4,5,4,5,5,6,5,5,4,5,2,2,4,3,
    2,8,4,5,3,4,3,6,2,6,4,4,5,4,5,5,  2,8,4,5,4,5,5,6,5,5,5,5,2,2,3,6,
    2,8,4,5,3,4,3,6,2,6,5,4,5,2,4,5,  2,8,4,5,4,5,5,6,5,5,5,5,2,2,12,5,
    3,8,4,5,3,4,3,6,2,6,4,4,5,2,4,4,  2,8,4,5,4,5,5,6,5,5,5,5,2,2,3,4,
    3,8,4,5,4,5,4,7,2,5,6,4,5,2,4,9,  2,8,4,5,5,6,6,7,4,5,4,5,2,2,6,3,
    2,8,4,5,3,4,3,6,2,4,5,3,4,3,4,3,  2,8,4,5,4,5,5,6,3,4,5,4,2,2,4,3,
};

/* ------------------------------------------------------------ DSP */
static const u16 rate_period[32] = {
    0, 2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256, 192, 160, 128, 96, 80,
    64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1
};

static inline int clamp16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

static inline int rate_hit(int rate)
{
    if (!rate) return 0;
    return (A_.counter % rate_period[rate]) == 0;
}

static void brr_decode(Voice *v, int vi)
{
    /* decode block at v->brr_addr into blk (stored in brr_buf[0..15]); tracks p1/p2 */
    u8 *r = &A_.ram[v->brr_addr];
    u8 hdr = r[0];
    int range = hdr >> 4, filter = (hdr >> 2) & 3;
    int p1 = v->brr_buf[17] >> 1, p2 = v->brr_buf[16] >> 1;   /* previous 15-bit samples */
    for (int i = 0; i < 16; i++) {
        int n = r[1 + (i >> 1)];
        n = (i & 1) ? (n & 0xF) : (n >> 4);
        if (n >= 8) n -= 16;
        int s;
        if (range <= 12) s = (n << range) >> 1;
        else s = (n < 0) ? -2048 : 0;
        switch (filter) {
        case 1: s += p1 + ((-p1) >> 4); break;
        case 2: s += (p1 << 1) + ((-(p1 * 3)) >> 5) - p2 + (p2 >> 4); break;
        case 3: s += (p1 << 1) + ((-(p1 * 13)) >> 6) - p2 + ((p2 * 3) >> 4); break;
        }
        s = clamp16(s);
        s = (s16)(s * 2);
        v->brr_buf[i] = s;
        p2 = p1; p1 = s >> 1;
    }
    v->brr_buf[16] = v->brr_buf[14];   /* keep last two for next block's filter */
    v->brr_buf[17] = v->brr_buf[15];
    (void)vi;
}

static void voice_next_block(Voice *v, int vi)
{
    u16 dir = A_.regs[0x5D] << 8;
    int srcn = A_.regs[vi * 16 + 4];
    u8 hdr = A_.ram[v->brr_addr];
    if (v->brr_off == 0) {
        /* first block */
    } else {
        /* advance to the next block */
        if (hdr & 1) {                       /* end flag */
            A_.regs[0x7C] |= 1 << vi;
            if (hdr & 2) {                   /* loop */
                u16 la = dir + srcn * 4 + 2;
                v->brr_addr = A_.ram[la] | (A_.ram[(la + 1) & 0xFFFF] << 8);
            } else {
                v->env_mode = 3; v->env = 0; v->on = 0;
                return;
            }
        } else v->brr_addr += 9;
    }
    v->brr_off = 1;
    brr_decode(v, vi);
    v->start_flag = 1;
}

static void voice_key_on(Voice *v, int vi)
{
    u16 dir = A_.regs[0x5D] << 8;
    int srcn = A_.regs[vi * 16 + 4];
    u16 sa = dir + srcn * 4;
    v->brr_addr = A_.ram[sa] | (A_.ram[(sa + 1) & 0xFFFF] << 8);
    v->brr_off = 0;
    memset(v->brr_buf, 0, sizeof v->brr_buf);
    v->brr_pos = 0;
    v->interp_pos = 0;
    v->env = 0; v->env_mode = 0; v->on = 1; v->kon_delay = 5;
    A_.regs[0x7C] &= ~(1 << vi);
    voice_next_block(v, vi);
    v->brr_pos = 0;
    v->last_s = 0;
    v->hist[0] = v->hist[1] = v->hist[2] = v->hist[3] = 0;
}

static void env_update(Voice *v, int vi)
{
    u8 a1 = A_.regs[vi * 16 + 5], a2 = A_.regs[vi * 16 + 6], gain = A_.regs[vi * 16 + 7];
    if (v->env_mode == 3) {                  /* release */
        v->env -= 8; if (v->env < 0) v->env = 0;
        return;
    }
    int rate;
    if (a1 & 0x80) {
        switch (v->env_mode) {
        case 0:
            rate = (a1 & 15) * 2 + 1;
            if (rate_hit(rate)) {
                v->env += (rate == 31) ? 1024 : 32;
                if (v->env > 0x7FF) v->env = 0x7FF;
            }
            if (v->env >= 0x7E0) v->env_mode = 1;
            return;
        case 1:
            rate = ((a1 >> 4) & 7) * 2 + 16;
            if (rate_hit(rate)) v->env -= ((v->env - 1) >> 8) + 1;
            if (v->env < 0) v->env = 0;
            if ((v->env >> 8) == (a2 >> 5)) v->env_mode = 2;
            return;
        default:
            rate = a2 & 31;
            if (rate_hit(rate)) v->env -= ((v->env - 1) >> 8) + 1;
            if (v->env < 0) v->env = 0;
            return;
        }
    }
    if (!(gain & 0x80)) { v->env = (gain & 0x7F) << 4; return; }
    rate = gain & 31;
    if (!rate_hit(rate)) return;
    switch ((gain >> 5) & 3) {
    case 0: v->env -= 32; break;
    case 1: v->env -= ((v->env - 1) >> 8) + 1; break;
    case 2: v->env += 32; break;
    default: v->env += (v->env < 0x600) ? 32 : 8; break;
    }
    if (v->env < 0) v->env = 0;
    if (v->env > 0x7FF) v->env = 0x7FF;
}

static void dsp_sample(void)
{
    u8 *R = A_.regs;
    int flg = R[0x6C];
    A_.counter = (A_.counter + 1) % 30720;

    int sum_l = 0, sum_r = 0, echo_l = 0, echo_r = 0;
    int prev_out = 0;
    u8 kon = A_.kon_latch; A_.kon_latch = 0;
    for (int i = 0; i < 8; i++) {
        Voice *v = &A_.v[i];
        u8 *vr = &R[i * 16];
        if (flg & 0x80) { v->env_mode = 3; v->env = 0; }
        if (kon & (1 << i)) voice_key_on(v, i);
        if (R[0x5C] & (1 << i)) v->env_mode = 3;
        int out = 0;
        if (v->on || v->env) {
            if (v->kon_delay) {
                v->kon_delay--;
            } else {
                env_update(v, i);
                int pitch = vr[2] | ((vr[3] & 0x3F) << 8);
                if ((R[0x2D] & (1 << i)) && i > 0) pitch += ((prev_out >> 5) * pitch) >> 10;
                if (pitch > 0x3FFF) pitch = 0x3FFF;
                if (v->on) {
                    v->interp_pos += pitch;
                    while (v->interp_pos >= 0x1000) {
                        v->interp_pos -= 0x1000;
                        if (v->brr_pos >= 16) {
                            v->brr_pos = 0;
                            voice_next_block(v, i);
                            if (!v->on) break;
                        }
                        v->hist[0] = v->hist[1]; v->hist[1] = v->hist[2]; v->hist[2] = v->hist[3];
                        v->hist[3] = v->brr_buf[v->brr_pos++];
                    }
                }
                int pos = (v->interp_pos >> 4) & 0xFF;
                int o = (gauss_tab[255 - pos] * v->hist[0]) >> 11;
                o += (gauss_tab[511 - pos] * v->hist[1]) >> 11;
                o += (gauss_tab[256 + pos] * v->hist[2]) >> 11;
                o = (s16)o;
                o += (gauss_tab[pos] * v->hist[3]) >> 11;
                o = clamp16(o) & ~1;
                if (R[0x3D] & (1 << i)) o = (s16)(A_.noise * 2);
                out = (o * v->env) >> 11;
            }
        }
        prev_out = out;
        R[i * 16 + 8] = v->env >> 4;
        R[i * 16 + 9] = out >> 8;
        int l = (out * (s8)vr[0]) >> 7, r = (out * (s8)vr[1]) >> 7;
        sum_l = clamp16(sum_l + l); sum_r = clamp16(sum_r + r);
        if (R[0x4D] & (1 << i)) { echo_l = clamp16(echo_l + l); echo_r = clamp16(echo_r + r); }
    }

    /* noise */
    {
        int nr = R[0x6C] & 31;
        if (rate_hit(nr)) {
            int fb = (A_.noise ^ (A_.noise >> 1)) & 1;
            A_.noise = (A_.noise >> 1) | (fb << 14);
            A_.noise = (s16)(A_.noise << 1) >> 1;   /* keep 15 bit */
        }
    }

    /* echo */
    u16 ebase = R[0x6D] << 8;
    u16 eaddr = ebase + A_.echo_pos;
    int el = (s16)(A_.ram[eaddr] | (A_.ram[(eaddr + 1) & 0xFFFF] << 8));
    int er = (s16)(A_.ram[(eaddr + 2) & 0xFFFF] | (A_.ram[(eaddr + 3) & 0xFFFF] << 8));
    A_.echo_hist_l[A_.echo_hist_pos] = el >> 1;
    A_.echo_hist_r[A_.echo_hist_pos] = er >> 1;
    A_.echo_hist_pos = (A_.echo_hist_pos + 1) & 7;
    int fl = 0, fr = 0;
    for (int k = 0; k < 8; k++) {
        int idx = (A_.echo_hist_pos + k) & 7;     /* k=0 oldest, 7 newest */
        int c = (s8)R[0x0F + k * 0x10];
        if (k < 7) { fl += (A_.echo_hist_l[idx] * c) >> 6; fr += (A_.echo_hist_r[idx] * c) >> 6; }
        else {
            fl = (s16)fl; fr = (s16)fr;
            fl += (A_.echo_hist_l[idx] * c) >> 6; fr += (A_.echo_hist_r[idx] * c) >> 6;
        }
    }
    fl = clamp16(fl) & ~1; fr = clamp16(fr) & ~1;

    int out_l = clamp16((sum_l * (s8)R[0x0C]) >> 7);
    int out_r = clamp16((sum_r * (s8)R[0x1C]) >> 7);
    out_l = clamp16(out_l + ((fl * (s8)R[0x2C]) >> 7));
    out_r = clamp16(out_r + ((fr * (s8)R[0x3C]) >> 7));

    if (!(flg & 0x20)) {
        int wl = clamp16(echo_l + ((fl * (s8)R[0x0D]) >> 7)) & ~1;
        int wr = clamp16(echo_r + ((fr * (s8)R[0x0D]) >> 7)) & ~1;
        A_.ram[eaddr] = wl; A_.ram[(eaddr + 1) & 0xFFFF] = wl >> 8;
        A_.ram[(eaddr + 2) & 0xFFFF] = wr; A_.ram[(eaddr + 3) & 0xFFFF] = wr >> 8;
    }
    A_.echo_pos += 4;
    if (A_.echo_pos >= A_.echo_len) {
        A_.echo_pos = 0;
        A_.echo_len = (R[0x7D] & 15) * 2048;
        if (!A_.echo_len) A_.echo_len = 4;
    }

    if (flg & 0x40) out_l = out_r = 0;
    int w = A_.audio_w & 8191;
    A_.audio[w * 2] = out_l;
    A_.audio[w * 2 + 1] = out_r;
    A_.audio_w++;
}

/* ------------------------------------------------------------ SPC700 memory */
static u8 io_read(u16 a)
{
    switch (a) {
    case 0xF2: return A_.dsp_addr;
    case 0xF3: return A_.regs[A_.dsp_addr & 0x7F];
    case 0xF4: case 0xF5: case 0xF6: case 0xF7: return A_.port_in[a - 0xF4];
    case 0xF8: return A_.ram_f8;
    case 0xF9: return A_.ram_f9;
    case 0xFD: case 0xFE: case 0xFF: { u8 v = A_.t_out[a - 0xFD]; A_.t_out[a - 0xFD] = 0; return v; }
    }
    return 0;
}

static inline u8 rd(u16 a)
{
    if (a >= 0xF0 && a < 0x100) return io_read(a);
    if (a >= 0xFFC0 && (A_.ctrl & 0x80)) return ipl_rom[a - 0xFFC0];
    return A_.ram[a];
}

static void io_write(u16 a, u8 v)
{
    switch (a) {
    case 0xF1:
        for (int i = 0; i < 3; i++) {
            int en = (v >> i) & 1;
            if (en && !A_.t_en[i]) { A_.t_cnt[i] = 0; A_.t_out[i] = 0; }
            A_.t_en[i] = en;
        }
        if (v & 0x10) { A_.port_in[0] = A_.port_in[1] = 0; }
        if (v & 0x20) { A_.port_in[2] = A_.port_in[3] = 0; }
        A_.ctrl = v;
        break;
    case 0xF2: A_.dsp_addr = v; break;
    case 0xF3:
        if (A_.dsp_addr < 0x80) {
            if (A_.dsp_addr == 0x4C) A_.kon_latch |= v;
            if (A_.dsp_addr == 0x7C) { A_.regs[0x7C] = 0; break; }
            A_.regs[A_.dsp_addr] = v;
        }
        break;
    case 0xF4: case 0xF5: case 0xF6: case 0xF7: A_.port_out[a - 0xF4] = v; break;
    case 0xF8: A_.ram_f8 = v; break;
    case 0xF9: A_.ram_f9 = v; break;
    case 0xFA: case 0xFB: case 0xFC: A_.t_target[a - 0xFA] = v; break;
    }
}

static inline void wr(u16 a, u8 v)
{
    if (a >= 0xF0 && a < 0x100) io_write(a, v);
    A_.ram[a] = v;
}

/* ------------------------------------------------------------ SPC700 core */
#define PSW_N 0x80
#define PSW_V 0x40
#define PSW_P 0x20
#define PSW_B 0x10
#define PSW_H 0x08
#define PSW_I 0x04
#define PSW_Z 0x02
#define PSW_C 0x01

#define PC A_.pc
#define RA A_.a
#define RX A_.x
#define RY A_.y
#define SP A_.sp
#define PS A_.psw

static inline u8 f8(void) { return rd(PC++); }
static inline u16 f16(void) { u8 l = f8(); return l | (f8() << 8); }
static inline u16 dpa(u8 o) { return ((PS & PSW_P) ? 0x100 : 0) | o; }
static inline u16 rd16dp(u8 o) { return rd(dpa(o)) | (rd(dpa((u8)(o + 1))) << 8); }
static inline void push(u8 v) { A_.ram[0x100 | SP] = v; SP--; }
static inline u8 pop(void) { SP++; return A_.ram[0x100 | SP]; }

static inline void setnz(u8 v) { PS = (PS & ~(PSW_N | PSW_Z)) | (v & 0x80) | (v ? 0 : PSW_Z); }
static inline void setf(int f, int c) { if (c) PS |= f; else PS &= ~f; }

static u8 alu(int k, u8 a, u8 b)
{
    int r;
    switch (k) {
    case 0: r = a | b; setnz(r); return r;
    case 1: r = a & b; setnz(r); return r;
    case 2: r = a ^ b; setnz(r); return r;
    case 3: r = a - b; setf(PSW_C, a >= b); setnz(r); return a;
    case 4: {
        int c = PS & PSW_C; r = a + b + c;
        setf(PSW_C, r > 0xFF); setf(PSW_H, ((a & 15) + (b & 15) + c) > 15);
        setf(PSW_V, (~(a ^ b) & (a ^ r)) & 0x80); setnz(r); return r;
    }
    default: {
        int c = PS & PSW_C; int nb = (u8)~b; r = a + nb + c;
        setf(PSW_C, r > 0xFF); setf(PSW_H, ((a & 15) + (nb & 15) + c) > 15);
        setf(PSW_V, (~(a ^ nb) & (a ^ r)) & 0x80); setnz(r); return r;
    }
    }
}

static u8 shiftop(int k, u8 v)   /* 0 ASL 1 ROL 2 LSR 3 ROR */
{
    int c = PS & PSW_C, r;
    switch (k) {
    case 0: setf(PSW_C, v & 0x80); r = v << 1; break;
    case 1: setf(PSW_C, v & 0x80); r = (v << 1) | c; break;
    case 2: setf(PSW_C, v & 1); r = v >> 1; break;
    default: setf(PSW_C, v & 1); r = (v >> 1) | (c << 7); break;
    }
    setnz(r);
    return r;
}

static void tcall(int n)
{
    push(PC >> 8); push(PC);
    u16 vec = 0xFFDE - n * 2;
    PC = rd(vec) | (rd(vec + 1) << 8);
}

static int spc_step(void)
{
    u8 op = f8();
    int cyc = spc_cyc[op];
    int lo = op & 0x1F;

    /* regular ALU group: OR AND EOR CMP ADC SBC */
    if ((op >> 5) <= 5 && ((lo >= 4 && lo <= 9) || (lo >= 0x14 && lo <= 0x19))) {
        int k = op >> 5;
        u16 ea; u8 src;
        switch (lo) {
        case 0x04: RA = alu(k, RA, rd(dpa(f8()))); return cyc;
        case 0x05: RA = alu(k, RA, rd(f16())); return cyc;
        case 0x06: RA = alu(k, RA, rd(dpa(RX))); return cyc;
        case 0x07: { u8 o = f8() + RX; u16 p = rd16dp(o); RA = alu(k, RA, rd(p)); return cyc; }
        case 0x08: RA = alu(k, RA, f8()); return cyc;
        case 0x09: src = rd(dpa(f8())); ea = dpa(f8()); { u8 r = alu(k, rd(ea), src); if (k != 3) wr(ea, r); } return cyc;
        case 0x14: RA = alu(k, RA, rd(dpa((u8)(f8() + RX)))); return cyc;
        case 0x15: RA = alu(k, RA, rd(f16() + RX)); return cyc;
        case 0x16: RA = alu(k, RA, rd(f16() + RY)); return cyc;
        case 0x17: { u8 o = f8(); u16 p = rd16dp(o) + RY; RA = alu(k, RA, rd(p)); return cyc; }
        case 0x18: src = f8(); ea = dpa(f8()); { u8 r = alu(k, rd(ea), src); if (k != 3) wr(ea, r); } return cyc;
        default:   /* 0x19 */ ea = dpa(RX); src = rd(dpa(RY)); { u8 r = alu(k, rd(ea), src); if (k != 3) wr(ea, r); } return cyc;
        }
    }

    switch (op) {
    case 0x00: break;
    case 0x0D: push(PS); break;
    case 0x2D: push(RA); break;
    case 0x4D: push(RX); break;
    case 0x6D: push(RY); break;
    case 0x8E: PS = pop(); break;
    case 0xAE: RA = pop(); break;
    case 0xCE: RX = pop(); break;
    case 0xEE: RY = pop(); break;
    case 0x20: PS &= ~PSW_P; break;
    case 0x40: PS |= PSW_P; break;
    case 0x60: PS &= ~PSW_C; break;
    case 0x80: PS |= PSW_C; break;
    case 0xA0: PS |= PSW_I; break;
    case 0xC0: PS &= ~PSW_I; break;
    case 0xE0: PS &= ~(PSW_V | PSW_H); break;
    case 0xED: PS ^= PSW_C; break;

    /* MOV A,... */
    case 0xE8: RA = f8(); setnz(RA); break;
    case 0xE6: RA = rd(dpa(RX)); setnz(RA); break;
    case 0xBF: RA = rd(dpa(RX)); RX++; setnz(RA); break;
    case 0xE4: RA = rd(dpa(f8())); setnz(RA); break;
    case 0xF4: RA = rd(dpa((u8)(f8() + RX))); setnz(RA); break;
    case 0xE5: RA = rd(f16()); setnz(RA); break;
    case 0xF5: RA = rd(f16() + RX); setnz(RA); break;
    case 0xF6: RA = rd(f16() + RY); setnz(RA); break;
    case 0xE7: { u8 o = f8() + RX; RA = rd(rd16dp(o)); setnz(RA); break; }
    case 0xF7: { u8 o = f8(); RA = rd(rd16dp(o) + RY); setnz(RA); break; }
    /* MOV X/Y */
    case 0xCD: RX = f8(); setnz(RX); break;
    case 0xF8: RX = rd(dpa(f8())); setnz(RX); break;
    case 0xF9: RX = rd(dpa((u8)(f8() + RY))); setnz(RX); break;
    case 0xE9: RX = rd(f16()); setnz(RX); break;
    case 0x8D: RY = f8(); setnz(RY); break;
    case 0xEB: RY = rd(dpa(f8())); setnz(RY); break;
    case 0xFB: RY = rd(dpa((u8)(f8() + RX))); setnz(RY); break;
    case 0xEC: RY = rd(f16()); setnz(RY); break;
    /* MOV stores */
    case 0xC4: wr(dpa(f8()), RA); break;
    case 0xD4: wr(dpa((u8)(f8() + RX)), RA); break;
    case 0xC5: wr(f16(), RA); break;
    case 0xD5: wr(f16() + RX, RA); break;
    case 0xD6: wr(f16() + RY, RA); break;
    case 0xC6: wr(dpa(RX), RA); break;
    case 0xAF: wr(dpa(RX), RA); RX++; break;
    case 0xC7: { u8 o = f8() + RX; wr(rd16dp(o), RA); break; }
    case 0xD7: { u8 o = f8(); wr(rd16dp(o) + RY, RA); break; }
    case 0xD8: wr(dpa(f8()), RX); break;
    case 0xD9: wr(dpa((u8)(f8() + RY)), RX); break;
    case 0xC9: wr(f16(), RX); break;
    case 0xCB: wr(dpa(f8()), RY); break;
    case 0xDB: wr(dpa((u8)(f8() + RX)), RY); break;
    case 0xCC: wr(f16(), RY); break;
    case 0x8F: { u8 i = f8(); wr(dpa(f8()), i); break; }
    case 0xFA: { u8 v = rd(dpa(f8())); wr(dpa(f8()), v); break; }
    /* register moves */
    case 0x7D: RA = RX; setnz(RA); break;
    case 0xDD: RA = RY; setnz(RA); break;
    case 0x5D: RX = RA; setnz(RX); break;
    case 0xFD: RY = RA; setnz(RY); break;
    case 0x9D: RX = SP; setnz(RX); break;
    case 0xBD: SP = RX; break;
    case 0xBA: { u8 o = f8(); u16 v = rd16dp(o); RA = v; RY = v >> 8;
                 setf(PSW_N, v & 0x8000); setf(PSW_Z, !v); break; }
    case 0xDA: { u8 o = f8(); wr(dpa(o), RA); wr(dpa((u8)(o + 1)), RY); break; }
    /* INC / DEC */
    case 0xBC: RA++; setnz(RA); break;
    case 0x3D: RX++; setnz(RX); break;
    case 0xFC: RY++; setnz(RY); break;
    case 0x9C: RA--; setnz(RA); break;
    case 0x1D: RX--; setnz(RX); break;
    case 0xDC: RY--; setnz(RY); break;
    case 0xAB: { u16 a = dpa(f8()); u8 v = rd(a) + 1; wr(a, v); setnz(v); break; }
    case 0xBB: { u16 a = dpa((u8)(f8() + RX)); u8 v = rd(a) + 1; wr(a, v); setnz(v); break; }
    case 0xAC: { u16 a = f16(); u8 v = rd(a) + 1; wr(a, v); setnz(v); break; }
    case 0x8B: { u16 a = dpa(f8()); u8 v = rd(a) - 1; wr(a, v); setnz(v); break; }
    case 0x9B: { u16 a = dpa((u8)(f8() + RX)); u8 v = rd(a) - 1; wr(a, v); setnz(v); break; }
    case 0x8C: { u16 a = f16(); u8 v = rd(a) - 1; wr(a, v); setnz(v); break; }
    /* shifts */
    case 0x1C: RA = shiftop(0, RA); break;
    case 0x3C: RA = shiftop(1, RA); break;
    case 0x5C: RA = shiftop(2, RA); break;
    case 0x7C: RA = shiftop(3, RA); break;
    case 0x0B: case 0x2B: case 0x4B: case 0x6B: { u16 a = dpa(f8()); wr(a, shiftop(op >> 5, rd(a))); break; }
    case 0x1B: case 0x3B: case 0x5B: case 0x7B: { u16 a = dpa((u8)(f8() + RX)); wr(a, shiftop(op >> 5, rd(a))); break; }
    case 0x0C: case 0x2C: case 0x4C: case 0x6C: { u16 a = f16(); wr(a, shiftop(op >> 5, rd(a))); break; }
    case 0x9F: RA = (RA >> 4) | (RA << 4); setnz(RA); break;
    /* 16-bit ops */
    case 0x3A: case 0x1A: {
        u8 o = f8(); u16 v = rd16dp(o) + (op == 0x3A ? 1 : -1);
        wr(dpa(o), v); wr(dpa((u8)(o + 1)), v >> 8);
        setf(PSW_N, v & 0x8000); setf(PSW_Z, !v); break; }
    case 0x7A: {
        u8 o = f8(); u32 ya = RA | (RY << 8), m = rd16dp(o), r = ya + m;
        setf(PSW_C, r > 0xFFFF); setf(PSW_V, (~(ya ^ m) & (ya ^ r)) & 0x8000);
        setf(PSW_H, ((ya & 0xFFF) + (m & 0xFFF)) > 0xFFF);
        RA = r; RY = r >> 8; setf(PSW_N, r & 0x8000); setf(PSW_Z, !(r & 0xFFFF)); break; }
    case 0x9A: {
        u8 o = f8(); u32 ya = RA | (RY << 8), m = rd16dp(o), r = ya - m;
        setf(PSW_C, ya >= m); setf(PSW_V, ((ya ^ m) & (ya ^ r)) & 0x8000);
        setf(PSW_H, (ya & 0xFFF) >= (m & 0xFFF));
        RA = r; RY = r >> 8; setf(PSW_N, r & 0x8000); setf(PSW_Z, !(r & 0xFFFF)); break; }
    case 0x5A: {
        u8 o = f8(); u32 ya = RA | (RY << 8), m = rd16dp(o), r = ya - m;
        setf(PSW_C, ya >= m); setf(PSW_N, r & 0x8000); setf(PSW_Z, !(r & 0xFFFF)); break; }
    case 0xCF: { u16 r = RY * RA; RA = r; RY = r >> 8; setnz(RY); break; }
    case 0x9E: {
        u32 ya = RA | (RY << 8);
        setf(PSW_H, (RY & 15) >= (RX & 15)); setf(PSW_V, RY >= RX);
        if (RY < (RX << 1)) { if (RX) { RA = ya / RX; RY = ya % RX; } else { RA = 0xFF; RY = RA; } }
        else { u32 d = ya - (RX << 9), m = 256 - RX; RA = 255 - d / m; RY = RX + d % m; }
        setnz(RA); break; }
    case 0xDF:
        if ((PS & PSW_C) || RA > 0x99) { RA += 0x60; PS |= PSW_C; }
        if ((PS & PSW_H) || (RA & 15) > 9) RA += 6;
        setnz(RA); break;
    case 0xBE:
        if (!(PS & PSW_C) || RA > 0x99) { RA -= 0x60; PS &= ~PSW_C; }
        if (!(PS & PSW_H) || (RA & 15) > 9) RA -= 6;
        setnz(RA); break;
    /* CMP X/Y */
    case 0xC8: { u8 b = f8(); setf(PSW_C, RX >= b); setnz(RX - b); break; }
    case 0x3E: { u8 b = rd(dpa(f8())); setf(PSW_C, RX >= b); setnz(RX - b); break; }
    case 0x1E: { u8 b = rd(f16()); setf(PSW_C, RX >= b); setnz(RX - b); break; }
    case 0xAD: { u8 b = f8(); setf(PSW_C, RY >= b); setnz(RY - b); break; }
    case 0x7E: { u8 b = rd(dpa(f8())); setf(PSW_C, RY >= b); setnz(RY - b); break; }
    case 0x5E: { u8 b = rd(f16()); setf(PSW_C, RY >= b); setnz(RY - b); break; }
    /* branches */
    case 0x10: case 0x30: case 0x50: case 0x70: case 0x90: case 0xB0: case 0xD0: case 0xF0: {
        s8 o = f8(); int t;
        switch (op) {
        case 0x10: t = !(PS & PSW_N); break; case 0x30: t = PS & PSW_N; break;
        case 0x50: t = !(PS & PSW_V); break; case 0x70: t = PS & PSW_V; break;
        case 0x90: t = !(PS & PSW_C); break; case 0xB0: t = PS & PSW_C; break;
        case 0xD0: t = !(PS & PSW_Z); break; default: t = PS & PSW_Z; break;
        }
        if (t) { PC += o; cyc += 2; }
        break; }
    case 0x2F: { s8 o = f8(); PC += o; break; }
    case 0x03: case 0x23: case 0x43: case 0x63: case 0x83: case 0xA3: case 0xC3: case 0xE3:
    case 0x13: case 0x33: case 0x53: case 0x73: case 0x93: case 0xB3: case 0xD3: case 0xF3: {
        u8 v = rd(dpa(f8())); s8 o = f8();
        int bit = (v >> (op >> 5)) & 1;
        if ((op & 0x10) ? !bit : bit) { PC += o; cyc += 2; }
        break; }
    case 0x02: case 0x22: case 0x42: case 0x62: case 0x82: case 0xA2: case 0xC2: case 0xE2: {
        u16 a = dpa(f8()); wr(a, rd(a) | (1 << (op >> 5))); break; }
    case 0x12: case 0x32: case 0x52: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2: {
        u16 a = dpa(f8()); wr(a, rd(a) & ~(1 << (op >> 5))); break; }
    case 0x2E: { u8 b = rd(dpa(f8())); s8 o = f8(); if (RA != b) { PC += o; cyc += 2; } break; }
    case 0xDE: { u8 b = rd(dpa((u8)(f8() + RX))); s8 o = f8(); if (RA != b) { PC += o; cyc += 2; } break; }
    case 0x6E: { u16 a = dpa(f8()); s8 o = f8(); u8 v = rd(a) - 1; wr(a, v); if (v) { PC += o; cyc += 2; } break; }
    case 0xFE: { s8 o = f8(); RY--; if (RY) { PC += o; cyc += 2; } break; }
    /* jumps / calls */
    case 0x5F: PC = f16(); break;
    case 0x1F: { u16 a = f16() + RX; PC = rd(a) | (rd(a + 1) << 8); break; }
    case 0x3F: { u16 t = f16(); push(PC >> 8); push(PC); PC = t; break; }
    case 0x4F: { u8 o = f8(); push(PC >> 8); push(PC); PC = 0xFF00 | o; break; }
    case 0x6F: { u8 l = pop(); PC = l | (pop() << 8); break; }
    case 0x7F: { PS = pop(); u8 l = pop(); PC = l | (pop() << 8); break; }
    case 0x0F: { push(PC >> 8); push(PC); push(PS); PS |= PSW_B; PS &= ~PSW_I; PC = rd(0xFFDE) | (rd(0xFFDF) << 8); break; }
    case 0x01: case 0x11: case 0x21: case 0x31: case 0x41: case 0x51: case 0x61: case 0x71:
    case 0x81: case 0x91: case 0xA1: case 0xB1: case 0xC1: case 0xD1: case 0xE1: case 0xF1:
        tcall(op >> 4); break;
    /* bit / memory-bit */
    case 0x0A: case 0x2A: case 0x4A: case 0x6A: case 0x8A: case 0xAA: case 0xCA: case 0xEA: {
        u16 w = f16(); u16 a = w & 0x1FFF; int bit = w >> 13;
        int m = (rd(a) >> bit) & 1, c = PS & PSW_C;
        switch (op) {
        case 0x0A: if (m) PS |= PSW_C; break;
        case 0x2A: if (!m) PS |= PSW_C; break;
        case 0x4A: if (!m) PS &= ~PSW_C; break;
        case 0x6A: if (m) PS &= ~PSW_C; break;
        case 0x8A: setf(PSW_C, c ^ m); break;
        case 0xAA: setf(PSW_C, m); break;
        case 0xCA: wr(a, (rd(a) & ~(1 << bit)) | (c << bit)); break;
        default:   wr(a, rd(a) ^ (1 << bit)); break;
        }
        break; }
    case 0x0E: { u16 a = f16(); u8 v = rd(a); setnz(RA - v); wr(a, v | RA); break; }
    case 0x4E: { u16 a = f16(); u8 v = rd(a); setnz(RA - v); wr(a, v & ~RA); break; }
    case 0xEF: case 0xFF: A_.stopped = 1; PC--; break;
    default: break;
    }
    return cyc;
}

/* ------------------------------------------------------------ system glue */
void apu_reset(void)
{
    memset(&A_, 0, sizeof A_);
    memset(A_.ram, 0, sizeof A_.ram);
    A_.pc = 0xFFC0; A_.sp = 0xEF; A_.psw = 0x02;
    A_.ctrl = 0x80;
    A_.regs[0x6C] = 0xE0;
    A_.noise = 0x4000;
    A_.echo_len = 4;
    A_.dsp_div = 32;
    for (int i = 0; i < 3; i++) A_.t_target[i] = 0;
}

u8 apu_port_read(int i) { return A_.port_out[i & 3]; }
void apu_port_write(int i, u8 v) { A_.port_in[i & 3] = v; }

static inline void timers_tick(int c)
{
    for (int i = 0; i < 3; i++) {
        A_.t_div_cnt[i] += c;
        int period = (i == 2) ? 16 : 128;
        while (A_.t_div_cnt[i] >= period) {
            A_.t_div_cnt[i] -= period;
            if (!A_.t_en[i]) continue;
            if (++A_.t_cnt[i] == (A_.t_target[i] ? A_.t_target[i] : 256)) {
                A_.t_cnt[i] = 0;
                A_.t_out[i] = (A_.t_out[i] + 1) & 15;
            }
        }
    }
}

void apu_run(int master_clocks)
{
    A_.clk_acc += (u64)master_clocks * 1024000u;
    s32 n = (s32)(A_.clk_acc / MASTER_HZ);
    A_.clk_acc %= MASTER_HZ;
    A_.cycles += n;
    while (A_.cycles > 0) {
        int c = A_.stopped ? 2 : spc_step();
        A_.cycles -= c;
        timers_tick(c);
        A_.dsp_div -= c;
        while (A_.dsp_div <= 0) { dsp_sample(); A_.dsp_div += 32; }
    }
}
