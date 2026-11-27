/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc

 * Public API is at the bottom of this file. Everything else is internal
 * and shared between the cpu / bus / ppu / apu translation units.
 */

#ifndef SFC_CORE_H
#define SFC_CORE_H

#include <stdint.h>
#include <stddef.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef uint64_t u64;
typedef int64_t  s64;

#define MASTER_HZ     21477272
#define LINE_CLOCKS   1364
#define LINES_NTSC    262
#define LINES_PAL     312
#define FB_W         256
#define FB_H         239
#define AUDIO_RATE    32000

/* ---------------------------------------------------------------- cart */
typedef struct {
    u8  *rom;           /* ROM data without copier header */
    u32  rom_size;
    u32  rom_mask;      /* mask for power-of-two wrap */
    u8  *sram;
    u32  sram_size;
    u32  sram_mask;
    int  hirom;
    int  pal;
    int  fastrom;
    int  dsp1, gsu, sdd1, obc1, c4, sa1;
    int  dsp2, dsp3, dsp4, st010, st011, spc7110;   /* coprocessor present */
    int  coproc;                  /* any of the above */
    u8   type;          /* header cartridge type byte ($FFD6) */
    char title[22];
} Cart;

/* ---------------------------------------------------------------- cpu */
typedef struct {
    u16 pc, a, x, y, s, d;
    u8  db, pb, p, e;
    int wai, stp;
    int nmi_pending, irq_line;
} CPU;

/* ---------------------------------------------------------------- spc/dsp */
typedef struct {
    s16 brr_buf[18];       /* 16 decoded samples + last two (filter history) */
    s16 hist[4];           /* interpolation history, oldest first */
    int brr_pos;           /* position in decoded stream (in samples) */
    u16 brr_addr;
    int brr_off;           /* byte offset within block (1..8) */
    int interp_pos;        /* 12-bit fractional position */
    int env_mode;          /* 0 attack 1 decay 2 sustain 3 release */
    int env;
    int hidden_env;
    int kon_delay;
    int out_l, out_r;
    int on;
    int last_s;            /* last sample (for outx) */
    int start_flag;
} Voice;

typedef struct {
    u8  ram[65536];
    u8  regs[128];         /* DSP registers */
    u8  port_in[4];        /* CPU -> SPC ($F4-$F7) */
    u8  port_out[4];       /* SPC -> CPU */
    u8  ctrl;              /* $F1 */
    u8  dsp_addr;          /* $F2 */
    u8  ram_f8, ram_f9;
    u8  t_target[3];
    u8  t_div[3];
    u8  t_out[3];
    u8  t_en[3];
    int t_cnt[3];
    u16 pc;
    u8  a, x, y, sp, psw;
    int stopped;
    s32 cycles;            /* signed debt: >0 means ahead */
    u64 clk_acc;           /* fractional master-clock accumulator */
    int dsp_div;           /* SPC cycles until next DSP sample */
    int t_div_cnt[3];

    Voice v[8];
    int  mainvol_l, mainvol_r, echovol_l, echovol_r;
    int  noise;            /* LFSR value */
    u32  counter;          /* global rate counter */
    int  echo_pos, echo_len;
    s16  echo_hist_l[8], echo_hist_r[8];
    int  echo_hist_pos;
    int  kon_latch, koff_latch;
    int  out_l, out_r;

    s16 audio[8192 * 2];   /* ring of generated samples */
    int audio_w;           /* write index in sample pairs (not wrapped) */
    int audio_r;
} APU;

/* ---------------------------------------------------------------- ppu */
typedef struct {
    u8  vram[65536];
    u16 cgram[256];
    u8  oam[544];

    u8  inidisp, obsel, bgmode, mosaic;
    u8  bgsc[4], bgnba[2];
    u16 hofs[4], vofs[4];
    u8  bgofs_latch, m7_latch;
    u8  vmain; u16 vmadd, vram_latch;
    u8  m7sel; s16 m7a, m7b, m7c, m7d, m7x, m7y; s16 m7hofs, m7vofs;
    u8  cgadd, cg_latch, cg_hi;
    u8  w12sel, w34sel, wobjsel, wh[4], wbglog, wobjlog;
    u8  tm, ts, tmw, tsw;
    u8  cgwsel, cgadsub; u16 fixed_r, fixed_g, fixed_b;
    u8  setini;
    u16 oamadd, oam_reload; u8 oam_latch;
    u8  oam_priority;
    u32 mpy;
    u8  ppu1_open, ppu2_open;
    u16 hcnt, vcnt; u8 hlatch_hi, vlatch_hi, latched;
    u8  stat78_flip;
    int overscan_frame;     /* latched at vblank */
    u32 fb[FB_W * FB_H];  /* RGBA (little endian: A<<24|B<<16|G<<8|R) */
    int fb_h;

    /* per-line scratch */
    u16 lc[5][256];        /* layer colour (15-bit) */
    u8  lp[5][256];        /* layer priority (0 = transparent) */
} PPU;

/* ---------------------------------------------------------------- bus/system */
typedef struct {
    u8  wram[131072];

    CPU cpu;
    PPU ppu;
    APU apu;
    Cart cart;

    /* timing */
    int hc;                /* master clocks into current line */
    int vc;                /* current scanline */
    int lines;             /* lines per frame */
    int frame;
    int frame_done;
    int vis_lines;         /* 224 or 239, latched */
    int irq_h_done;
    u8  last_bus;
    int fast_clk;          /* 6 when MEMSEL fastrom */

    /* cpu io */
    u8  nmitimen, wrio, rdnmi, timeup, hvbjoy;
    u16 htime, vtime;
    u8  wrmpya, wrmpyb; u16 wrdiv; u8 wrdivb;
    u16 rddiv, rdmpy;
    u8  memsel;
    u8  mdmaen, hdmaen;
    u16 joy_auto[4];
    u16 pad[4];            /* current buttons, SNES bit layout */
    u16 joy_shift[2];
    u8  joy_strobe;
    int joy_busy;
    u32 wmadd;

    struct {
        u8 ctrl, dest, bank_a, ibank, hbank;
        u16 src, size, hsrc;
        u8 hline, hdone, hdo, hrepeat;
        u8 unused;
        u16 haddr;
    } dma[8];
    int hdma_active[8];
} SNES;

extern SNES S;

/* cpu.c */
void cpu_reset(void);
void cpu_step(void);          /* executes one instruction (or idles) */

/* bus.c */
u8   bus_read(u32 addr);
void bus_write(u32 addr, u8 v);
u8   bus_peek(u32 addr);
void bus_tick(int clocks);
void bus_reset(void);

/* ppu.c */
void ppu_reset(void);
u8   ppu_read(u32 reg);
void ppu_write(u32 reg, u8 v);
void ppu_render_line(int y);
void ppu_latch_counters(void);
void ppu_frame_start(void);

/* apu.c */
void apu_reset(void);
void apu_run(int master_clocks);
u8   apu_port_read(int i);
void apu_port_write(int i, u8 v);

/* chip.c (coprocessors) */
void chip_reset(void);
void chip_run(int clocks);
/* upd77.c: NEC uPD77C25/96050 core (DSP-1/2/3/4, ST010/011) */
void upd77_reset(void);
void upd77_run(int clocks);
int  upd77_active(void);
int  upd77_read(u32 addr, u8 *v);
int  upd77_write(u32 addr, u8 v);
int  upd77_state(u8 *p, int save);
/* dsp1.c: built-in DSP-1 maths, used when no firmware has been supplied */
void dsp1_hle_reset(void);
int  dsp1_hle_read(u32 addr, u8 *v);
int  dsp1_hle_write(u32 addr, u8 v);
int  dsp1_hle_state(u8 *p, int save);
/* cx4.c, sdd1.c */
void cx4_reset(void);
int  cx4_read(u32 addr, u8 *v);
int  cx4_write(u32 addr, u8 v);
int  cx4_state(u8 *p, int save);
void sdd1_reset(void);
int  sdd1_read(u32 addr, u8 *v);
int  sdd1_write(u32 addr, u8 v);
int  sdd1_state(u8 *p, int save);
int  sa1_read(u32 addr, u8 *v);
int  sa1_write(u32 addr, u8 v);
void sa1_run(int clocks);
void sa1_reset(void);
int  sa1_state(u8 *p, int save);
int  chip_state(u8 *p, int save);
int  sdd1_dma_begin(int ch, u32 addr);
u8   sdd1_byte(void);
int  chip_read(u32 addr, u8 *v);
int  chip_write(u32 addr, u8 v);

/* sfc.c: cartridge */
int  cart_load(const u8 *data, u32 size);
void cart_free(void);
u8   cart_read(u32 addr, int *handled);
int  cart_write(u32 addr, u8 v);

/* ---------------------------------------------------------------- public API */
int  sfc_load(const u8 *data, u32 size);   /* returns 0 on success */
void sfc_reset(void);
void sfc_run_frame(void);                  /* runs until one frame is complete */
const u32 *sfc_framebuffer(void);          /* 256 x sfc_height() RGBA pixels */
int  sfc_width(void);
int  sfc_height(void);
void sfc_set_pad(int port, unsigned buttons);
/* audio: pops up to max stereo frames into out (interleaved L,R int16) */
int  sfc_audio_read(s16 *out, int max_frames);
u8  *sfc_sram(void);
u32  sfc_sram_size(void);
const char *sfc_title(void);
int  sfc_is_pal(void);
int  sfc_chip_ok(void);                    /* 1 when the cartridge's coprocessor is emulated */
int  sfc_chip(void);
/* NEC-DSP based carts (DSP-1/2/3/4, ST010/011) run the chip's own firmware, which is not
 * distributed with sfc. sfc_firmware_name() gives the file the loaded cartridge needs (or NULL);
 * pass its contents to sfc_set_firmware() and call sfc_reset(). Layout: program ROM (3 bytes per
 * word, little endian) followed by data ROM (2 bytes per word): 0x2000 bytes for uPD77C25 chips,
 * 0xD000 for the uPD96050 chips (ST010/ST011). */
void sfc_set_firmware(const u8 *data, u32 size);
const char *sfc_firmware_name(void);
int  sfc_firmware_loaded(void);
u32  sfc_state_size(void);                 /* bytes needed for a save state */
int  sfc_state_save(u8 *buf);              /* returns bytes written, 0 on error */
int  sfc_state_load(const u8 *buf, u32 size);   /* returns 0 on success */                       /* coprocessor id: 0 none, 1 DSP, 2 SuperFX, 3 OBC1, 4 SA-1, 5 S-DD1, 6 other */

/* joypad bit layout (matches $4218/$4219 auto-read) */
#define PAD_B      0x8000
#define PAD_Y      0x4000
#define PAD_SELECT 0x2000
#define PAD_START  0x1000
#define PAD_UP     0x0800
#define PAD_DOWN   0x0400
#define PAD_LEFT   0x0200
#define PAD_RIGHT  0x0100
#define PAD_A      0x0080
#define PAD_X      0x0040
#define PAD_L      0x0020
#define PAD_R      0x0010

#endif
