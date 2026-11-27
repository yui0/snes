# Copyright © 2026 Yuichiro Nakada / Project sfc  (MIT License)
# sfc - portable SNES emulator (pure C99)
#   make          native headless runner (build/sfc)
#   make test     coprocessor-core self-test
#   make web      WebAssembly build -> web/sfc.js (wasm embedded, opens from file://)
# emscripten: activate emsdk first (source emsdk_env.sh)
SRC = src/sfc.c src/cpu.c src/ppu.c src/apu.c src/chip.c src/upd77.c src/dsp1.c src/cx4.c src/sdd1.c src/sa1.c src/main.c
CFLAGS ?= -O2 -std=c99 -Wall

build/sfc: $(SRC) src/sfc.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

web: web/sfc.js
web/sfc.js: $(SRC) src/sfc.h
	emcc -O3 -std=c99 -o $@ $(SRC) \
	  -sSINGLE_FILE=1 -sMODULARIZE=1 -sEXPORT_NAME=SfcModule -sALLOW_MEMORY_GROWTH=1 \
	  -sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAP16,HEAPU32,UTF8ToString \
	  -sEXPORTED_FUNCTIONS=_sfc_load,_sfc_reset,_sfc_run_frame,_sfc_framebuffer,_sfc_width,_sfc_height,_sfc_set_pad,_sfc_sram,_sfc_sram_size,_sfc_title,_sfc_chip,_sfc_state_size,_sfc_state_save,_sfc_state_load,_sfc_chip_ok,_sfc_is_pal,_sfc_audio_pop,_sfc_audio_ptr,_sfc_alloc,_sfc_free,_sfc_set_firmware,_sfc_firmware_name,_sfc_firmware_loaded

test: test/upd77_test.c src/upd77.c src/sfc.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o build/upd77_test test/upd77_test.c src/upd77.c -lm
	build/upd77_test

clean:
	rm -rf build web/sfc.js
.PHONY: web clean test
