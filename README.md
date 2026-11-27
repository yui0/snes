# sfc

### A portable Super Nintendo emulator in pure C99. Runs natively and in your browser.

No dependencies, no OS calls in the core. Cartridge coprocessors included.

[![License: MIT](https://img.shields.io/badge/license-MIT-5b5bd6.svg)](LICENSE)
[![Language](https://img.shields.io/badge/C-C99-20232a.svg)](#build)
[![Target](https://img.shields.io/badge/target-native%20%7C%20WebAssembly-20232a.svg)](#build)

[Build](#build) · [Usage](#usage) · [Screenshots](#screenshots) · [Compatibility](#compatibility) · [Embedding](#embedding-the-core) · [日本語](README.ja.md)

**sfc is a Super Famicom / SNES emulator written as a single portable C99 core.**
It emulates the 65816 CPU, the S-PPU (modes 0–7), the SPC700 + S-DSP, DMA/HDMA and the
common cartridge coprocessors. The same sources build as a headless native runner or as a
WebAssembly module that powers a self-contained browser player (`web/index.html`).

> [!IMPORTANT]
> **Experimental software.** sfc is not cycle-exact. Some titles run well; others show graphical
> or timing glitches. Hi-res modes 5/6 are drawn at 256 pixels wide (an approximation).
> sfc contains **no ROMs and no BIOS**. Bring your own legally obtained dumps.

<p align="center">
  <img src="shots/f-zero-race.png" width="48%" alt="F-Zero: the blue car racing on a Mode 7 track with the HUD and course map">
  &nbsp;
  <img src="shots/super-mario-world.png" width="48%" alt="Super Mario World: the Dinosaur Land intro message box, shown twice side by side">
</p>

<p align="center"><sub>F-Zero (Mode 7) · Super Mario World. All screenshots are real sfc output.</sub></p>

## Features

| Feature | What it does |
|---|---|
| **Pure C99 core** | No OS dependencies; a handful of `.c` files and one header (`src/sfc.h`). |
| **CPU** | Ricoh 5A22 / WDC 65816, with the core reused as a template for the SA-1's second CPU. |
| **Video** | PPU1/2 scanline renderer: BG modes 0–7, sprites, windows, colour math, mosaic, offset-per-tile. NTSC and PAL. |
| **Audio** | SPC700 and S-DSP: BRR, ADSR/GAIN, gaussian interpolation, echo. 32 kHz stereo output. The SPC700 is brought up to date whenever the CPU touches the APU ports, which timing-sensitive sound drivers (Star Ocean) need. |
| **Cartridges** | LoROM, HiROM, ExHiROM; battery SRAM; copier headers are stripped. |
| **Coprocessors** | SuperFX (GSU), SA-1, S-DD1, OBC-1, Cx4 (C4) and a built-in DSP-1 are included; DSP-1 (optionally), DSP-2/3/4 and ST010/ST011 through a uPD77C25 / uPD96050 core that runs the chip's own firmware (see [Coprocessor firmware](#coprocessor-firmware)). |
| **Save states** | `sfc_state_save` / `sfc_state_load`, four slots in the web player. |
| **Web player** | Single-file WebAssembly build that opens from `file://`; keyboard, gamepad and touch controls, SRAM kept in `localStorage`. ROMs never leave the device. |

## Build

```bash
make            # native headless runner -> build/sfc
make web        # WebAssembly -> web/sfc.js (wasm embedded in the JS)
make test       # self-test of the DSP core
make clean
```

Native: any C99 compiler and `libm`. Web: [Emscripten](https://emscripten.org/); activate
`emsdk` first (`source emsdk_env.sh`). `web/sfc.js` is committed, so the web player works
without Emscripten installed.

## Usage

### Web player

Open `web/index.html` in a browser (no server needed) and drop a `.sfc` / `.smc` file on it.

| Input | Key |
|---|---|
| D-pad | Arrow keys |
| A / B | X / Z |
| X / Y | S / A |
| L / R | Q / W |
| START / SELECT | Enter / Shift |
| Save / load state | F5 / F7 (slot is selectable) |

A standard-mapping gamepad and an on-screen touch pad (coarse-pointer devices) are supported.

### Headless runner

```bash
build/sfc rom.sfc 600 out.ppm                       # run 600 frames, write the last frame
build/sfc rom.sfc 600 out.ppm 1000 120 130          # hold pad bits 0x1000 (START) for frames 120-129
```

The pad argument is a hex mask in the `$4218/$4219` auto-read layout (`PAD_*` in `src/sfc.h`);
it prints the title, region, ROM/SRAM size, audio samples produced and the final PC.
Useful for regression tests without a display.

## Screenshots

<p align="center">
  <img src="shots/f-zero-title.png" width="30%" alt="F-Zero title screen with GRAND PRIX and PRACTICE">
  &nbsp;
  <img src="shots/menus.png" width="62%" alt="Three menu screens: a name-entry keyboard, a file select panel and a Japanese name-select panel">
</p>

<p align="center">
  <img src="shots/super-bomberman-5-title.png" width="30%" alt="Super Bomberman 5 title screen">
  &nbsp;
  <img src="shots/super-bomberman-5-map.png" width="30%" alt="Super Bomberman 5 world map, Zone 1">
  &nbsp;
  <img src="shots/sailor-moon-title.png" width="30%" alt="Bishoujo Senshi Sailor Moon R title screen">
</p>

<p align="center">
  <img src="shots/sailor-moon-select.png" width="30%" alt="Sailor Moon R character artwork">
  &nbsp;
  <img src="shots/slayers-field.png" width="30%" alt="Slayers: field map with a dialogue box">
</p>

<p align="center">
  <img src="shots/mega-man-x3-stage.png" width="30%" alt="Mega Man X3: the highway stage with a helicopter enemy, drawn with the Cx4 chip enabled">
  &nbsp;
  <img src="shots/donkey-kong-country-map.png" width="30%" alt="Donkey Kong Country world map, Kongo Jungle">
  &nbsp;
  <img src="shots/donkey-kong-country-2-ship.png" width="30%" alt="Donkey Kong Country 2: pirate ship stage">
</p>

<p align="center">
  <img src="shots/zelda-alttp-player-select.png" width="30%" alt="The Legend of Zelda: A Link to the Past, player select screen">
  &nbsp;
  <img src="shots/super-mario-kart-race.png" width="30%" alt="Super Mario Kart two-player split-screen race on Mode 7 tracks">
  &nbsp;
  <img src="shots/star-ocean-opening.png" width="30%" alt="Star Ocean opening scene aboard the starship, with subtitles">
</p>

<p align="center">
  <img src="shots/continue-screens.png" width="48%" alt="A dark castle scene next to a Continue / Exit menu">
  &nbsp;
  <img src="shots/mixed-screens.png" width="40%" alt="Mixed screens: an explosion sprite, a Continue / Exit menu, a SimCity tutorial window and a copyright warning">
</p>

## Compatibility

Results describe what was observed on particular builds, not a guarantee.

| Area | Status |
|---|---|
| Plain LoROM / HiROM games | Run; timing is scanline-accurate rather than cycle-exact. Checked: Super Bomberman 4/5, Sailor Moon R, Slayers, Donkey Kong Country 1/2 (to the first stage), Zelda: A Link to the Past (file select), Super Mario All-Stars + World (gameplay), F-Zero, Super Mario World. |
| Mode 7 | Rendered (F-Zero). |
| DSP-1 | Built-in maths (`src/dsp1.c`), no firmware needed. Super Mario Kart: menus, split-screen race and Mode 7 tracks render. Results differ from the real chip by a few LSB (typically under 2% on projected positions). With `dsp1.rom` supplied the real firmware runs instead. |
| DSP-2/3/4, ST010/ST011 | Core written and unit-tested; **needs the chip's firmware** (`dsp2.rom`, …). Not yet checked against real firmware or games. |
| Cx4 | Mega Man X3 boots and reaches in-stage gameplay with the new implementation; output is identical to the previous implementation over 3000 frames. |
| S-DD1 | Star Ocean (Japan) runs through the logos and the opening scene aboard the starship (S-DD1 graphics and sound-driver data). Decoder also matched an independent one on 213 random streams. |
| SuperFX, SA-1, OBC-1 | Implemented; not re-tested here. `sfc_chip_ok()` reports whether the cartridge's chip is supported. |
| SPC7110 | Detected, **not** emulated (`sfc_chip_ok()` returns 0). |
| Hi-res (modes 5/6), interlace | Drawn at 256 px wide. |

## Coprocessor firmware

DSP-1/2/3/4 and the Seta ST010/ST011 are NEC signal processors running a program stored in the chip.
sfc emulates the processor itself (`src/upd77.c`) and executes that program, so it needs a dump of it.
**Firmware is not included**; dump it from a cartridge you own.

| Cartridge chip | File | Size |
|---|---|---|
| DSP-1 / 1A / 1B | `dsp1.rom` (optional) | 0x2000 |
| DSP-2 | `dsp2.rom` | 0x2000 |
| DSP-3 | `dsp3.rom` | 0x2000 |
| DSP-4 | `dsp4.rom` | 0x2000 |
| ST010 | `st010.rom` | 0xD000 or more |
| ST011 | `st011.rom` | 0xD000 or more |

Layout: program ROM at 3 bytes per word (little endian), then data ROM at 2 bytes per word.
The headless runner looks for `<name>.rom` beside the ROM, or in `$SFC_FIRMWARE`. In the web player,
drop the `.rom` together with the game. Without firmware DSP-1 games use the built-in maths; the other chips do not answer and their games will not run correctly.

## Embedding the core

The whole API is at the bottom of `src/sfc.h`:

```c
#include "sfc.h"

sfc_load(rom_bytes, rom_size);        /* 0 on success */
sfc_reset();
for (;;) {
    sfc_set_pad(0, PAD_A | PAD_RIGHT);
    sfc_run_frame();                  /* one frame */
    const u32 *fb = sfc_framebuffer();/* 256 x sfc_height() RGBA */
    s16 pcm[2048 * 2];
    int n = sfc_audio_read(pcm, 2048);/* interleaved L,R, 32 kHz */
}
```

Also: `sfc_sram()` / `sfc_sram_size()` for battery saves, `sfc_state_size()` /
`sfc_state_save()` / `sfc_state_load()` for save states, `sfc_title()`, `sfc_is_pal()`.
Link every file in `src/` except `main.c` (which is front-end glue). For NEC-DSP cartridges call
`sfc_firmware_name()` after `sfc_load()` and pass the file to `sfc_set_firmware()` before `sfc_reset()`.

## Repository map

| Path | Role |
|---|---|
| `src/sfc.c`, `src/sfc.h` | Cartridge loading, memory bus, CPU I/O registers, DMA/HDMA, timing, public API |
| `src/cpu.c` | 65816 core (also instantiated as a template by `sa1.c`) |
| `src/ppu.c` | Registers and scanline renderer |
| `src/apu.c` | SPC700 and S-DSP |
| `src/chip.c`, `src/sa1.c` | SuperFX, OBC-1, chip dispatch · SA-1 |
| `src/upd77.c` | uPD77C25 / uPD96050 core and cartridge mapping for DSP-1/2/3/4 and ST010/011 |
| `src/sdd1.c`, `src/cx4.c` | S-DD1 decompressor and mapper · Cx4 sprite / bitmap / wireframe chip |
| `test/` | Self-test of the DSP core (`make test`) |
| `src/main.c` | Headless runner and Emscripten helper exports |
| `web/` | Browser player (`index.html`) and the generated WebAssembly bundle (`sfc.js`) |

## Acknowledgements

The coprocessor modules (`upd77.c`, `dsp1.c`, `sdd1.c`, `cx4.c`) are independent implementations written
for this project from public hardware documentation and observed chip behaviour. Hardware-defined
constants (the S-DD1 state table, the Cx4 immediate-ROM values) are reproduced as facts about the chips.

"Super Nintendo", "Super Famicom" and game titles are trademarks of their respective owners.
This project is not affiliated with or endorsed by Nintendo.

## License

[MIT](LICENSE). Copyright © 2026 Yuichiro Nakada / Project sfc.

**Contributions and reproducible reports are welcome.** Please include the title, region, coprocessor,
the last good screen and, if possible, a captured frame.
