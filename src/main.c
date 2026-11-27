/*
 * Copyright © 2026 Yuichiro Nakada / Project sfc
 */
/* main.c - front-end glue.
 *  - Emscripten: small helper exports used by web/index.html
 *  - native:     headless runner, `sfc rom.sfc frames out.ppm [hexpad from to]...`
 *                (useful for testing without a display) */
#include "sfc.h"

static s16 audio_buf[2048 * 2];

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
/* Fills an internal buffer with up to 2048 stereo frames; returns count. */
EMSCRIPTEN_KEEPALIVE int sfc_audio_pop(void) { return sfc_audio_read(audio_buf, 2048); }
EMSCRIPTEN_KEEPALIVE s16 *sfc_audio_ptr(void) { return audio_buf; }
EMSCRIPTEN_KEEPALIVE u8 *sfc_alloc(u32 n) { extern void *malloc(size_t); return (u8 *)malloc(n); }
EMSCRIPTEN_KEEPALIVE void sfc_free(void *p) { extern void free(void *); free(p); }
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Loads the DSP firmware the cartridge needs: $SFC_FIRMWARE, else <name>.rom beside the ROM. */
static void load_firmware(const char *rom_path)
{
    const char *name = sfc_firmware_name();
    char path[1024];
    if (!name) return;
    const char *env = getenv("SFC_FIRMWARE");
    if (env) snprintf(path, sizeof path, "%s", env);
    else {
        const char *slash = strrchr(rom_path, '/');
        snprintf(path, sizeof path, "%.*s%s", slash ? (int)(slash - rom_path + 1) : 0, rom_path, name);
    }
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "note: this cartridge needs %s (not found at %s)\n", name, path); return; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *b = malloc(n);
    if (b && fread(b, 1, n, f) == (size_t)n) sfc_set_firmware(b, (u32)n);
    free(b); fclose(f);
}

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: %s rom frames out.ppm [hexpad from to]...\n", argv[0]); return 1; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *buf = malloc(n);
    if (fread(buf, 1, n, f) != (size_t)n) return 1;
    fclose(f);
    if (sfc_load(buf, n)) { fprintf(stderr, "bad rom\n"); return 1; }
    free(buf);
    load_firmware(argv[1]);
    sfc_reset();
    if (sfc_firmware_name() && !sfc_chip_ok()) fprintf(stderr, "warning: coprocessor firmware missing, expect a broken game\n");
    printf("title: '%s'  %s  rom=%uK sram=%uK\n", sfc_title(), sfc_is_pal() ? "PAL" : "NTSC",
           S.cart.rom_size >> 10, S.cart.sram_size >> 10);
    int frames = atoi(argv[2]);
    long audio_total = 0;
    for (int i = 0; i < frames; i++) {
        unsigned pad = 0;
        for (int k = 4; k + 2 < argc; k += 3)
            if (i >= atoi(argv[k + 1]) && i < atoi(argv[k + 2])) pad |= strtoul(argv[k], 0, 16);
        sfc_set_pad(0, pad);
        sfc_run_frame();
        audio_total += sfc_audio_read(audio_buf, 2048);
    }
    int w = sfc_width(), h = sfc_height();
    const u32 *fb = sfc_framebuffer();
    f = fopen(argv[3], "wb");
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) { u8 p[3] = { fb[i] & 255, (fb[i] >> 8) & 255, (fb[i] >> 16) & 255 }; fwrite(p, 1, 3, f); }
    fclose(f);
    printf("frames=%d audio=%ld  pc=%02X:%04X\n", frames, audio_total, S.cpu.pb, S.cpu.pc);
    return 0;
}
#endif
