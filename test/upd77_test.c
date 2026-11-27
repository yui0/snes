/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* Self-test of the uPD77C25 core: assembles a tiny program, runs it and talks to it through
 * the same data/status registers a cartridge uses. No real firmware is involved.
 *   make test */
#include <stdio.h>
#include <string.h>
#include "../src/sfc.h"

SNES S;

#define OP(psel, alu, asl, src, dst) (((psel) << 20) | ((alu) << 16) | ((asl) << 15) | ((src) << 4) | (dst))
#define LD(imm, dst)  ((3u << 22) | ((imm) << 6) | (dst))
#define JP(b, na)     ((2u << 22) | ((b) << 13) | ((na) << 2))
enum { A = 1, DR = 6, K = 10, L = 13, MEM = 15 };            /* destinations */
enum { S_A = 1, S_SGN = 7, S_DR = 8, S_MEM = 15 };           /* sources */
#define WAIT_RQM(at) JP(0xBE, at)                            /* loop while the host has not served RQM */

static const u32 program[] = {
    LD(0, DR),                      /* 0  announce ready */
    WAIT_RQM(1),                    /* 1 */
    OP(0, 0, 0, S_DR, A),           /* 2  A = first word */
    WAIT_RQM(3),                    /* 3 */
    OP(1, 5, 0, S_DR, 0),           /* 4  A += second word */
    OP(0, 0, 0, S_A, DR),           /* 5  DR = A */
    WAIT_RQM(6),                    /* 6 */
    LD(0x4000, K), LD(0x4000, L),   /* 7, 8 */
    OP(0, 0, 0, 0, 0),              /* 9  let the multiplier settle */
    LD(0, A),                       /* 10 */
    OP(2, 1, 0, 0, 0),              /* 11 A |= M (high word of K*L*2) */
    OP(0, 0, 0, S_A, DR),           /* 12 */
    WAIT_RQM(13),                   /* 13 */
    LD(0x0123, MEM),                /* 14 */
    OP(0, 0, 0, S_MEM, A),          /* 15 */
    OP(0, 15, 0, 0, 0),             /* 16 A = swap bytes */
    OP(0, 0, 0, S_A, DR),           /* 17 */
    WAIT_RQM(18),                   /* 18 */
    LD(0x7FFF, A),                  /* 19 */
    OP(0, 9, 0, 0, 0),              /* 20 A++ (overflows) */
    OP(0, 0, 0, S_SGN, DR),         /* 21 saturation value */
    WAIT_RQM(22),                   /* 22 */
    JP(0x100, 0),                   /* 23 */
};

#define DRA 0x308000
#define SRA 0x30C000
static void settle(void) { for (int i = 0; i < 2000; i++) upd77_run(30); }
static u8 rd(u32 a) { u8 v = 0; upd77_read(a, &v); return v; }
static int send(unsigned w) { settle(); if (!(rd(SRA) & 0x80)) return -1; upd77_write(DRA, w & 255); upd77_write(DRA, w >> 8); return 0; }
static int recv(void) { settle(); if (!(rd(SRA) & 0x80)) return -1; int lo = rd(DRA); return lo | rd(DRA) << 8; }

static int failures;
static void check(const char *what, int got, int want)
{
    int ok = got == want;
    printf("%-10s %04x %s\n", what, got & 0xFFFF, ok ? "ok" : "FAIL");
    failures += !ok;
}

int main(void)
{
    static u8 fw[0x2000];
    for (unsigned i = 0; i < sizeof program / sizeof *program; i++) {
        fw[i * 3] = program[i]; fw[i * 3 + 1] = program[i] >> 8; fw[i * 3 + 2] = program[i] >> 16;
    }
    sfc_set_firmware(fw, sizeof fw);
    S.cart.dsp1 = 1; S.cart.rom_size = 0x80000;
    upd77_reset();
    if (!upd77_active()) { puts("core inactive"); return 1; }
    send(0x1234); send(0x1111);
    check("add", recv(), 0x2345);
    check("multiply", recv(), 0x2000);
    check("xchg", recv(), 0x2301);
    check("saturate", recv(), 0x7FFF);
    return failures != 0;
}
