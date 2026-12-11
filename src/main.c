/*
 * Copyright (C) 2024 David Guillen Fandos <david@davidgf.net>
 *
 * This program is free software: you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.	 See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see
 * <http://www.gnu.org/licenses/>.
 */

#include <string.h>

#include "gbahw.h"
#include "settings.h"
#include "save.h"
#include "patchengine.h"
#include "supercard_driver.h"
#include "nanoprintf.h"
#include "fonts/font_render.h"
#include "common.h"
#include "fatfs/ff.h"
#include "flash.h"

// Global variables
FATFS sdfs;          // FatFS mounted filesystem
bool isgba = true;   // Has some alternative paths for NDS.
bool fastew = false; // EWRAM can be overclocked (from the look of it at least).
bool slowsd = true;  // Whether we use slow SD mirrors for SD operations.

t_flash_info flashinfo;
t_card_info sd_info;
t_patchdb_info pdbinfo;

void *font_base_addr = (void*)ROM_FONTBASE_U8;

static void wait_for_vblank() {
  if (REG_IME & 1) {
    unsigned cur = frame_count;
    while (frame_count == cur);
  } else {
    while (REG_DISPSTAT & DISPSTAT_VBLANK);
    while (!(REG_DISPSTAT & DISPSTAT_VBLANK));
  }
}

void setup_video() {
  if (!isgba) {
    // Stop both engines while reconfiguring VRAM and BG2.
    REG_NDS_DISPCNT = 0;
    REG_NDS_DISPCNT_B = 0;

    // VRAM-A: Engine A BG (128KiB @ 0x06000000, holds two 64KiB framebuffers)
    // VRAM-B: Engine A OBJ (128KiB @ 0x06400000, MST=2 -> 0x82)
    // VRAM-D: LCDC (128KiB @ 0x06860000, reserved for load_nds WRAM7 staging)
    REG_NDS_VRAMCNT_ABCD = 0x80008281;

    dma_memset16(MEM_VRAM, 0x0000, 32768);
    dma_memset16(&MEM_VRAM[32768], 0x0000, 32768);
    dma_memset16(MEM_PALETTE, 0x0000, MEM_PALETTE_SIZE / 2);
    dma_memset16(MEM_OAM, 0x0200, 512);

    // Native 256x192 viewport on Engine A.
    REG_BG2PA = 0x0100;
    REG_BG2PB = 0;
    REG_BG2PC = 0;
    REG_BG2PD = 0x0100;
    REG_BG2X = 0;
    REG_BG2Y = 0;
    REG_BGxCNT(2) = 0x4080;  // 256x256 8-bit extended bitmap, SBB 0, transparent overflow

    // Display Engine A on the firmware-selected GBA screen (bit 3: 0=top, 1=bottom); Engine B off.
    REG_NDS_POWERCNT = (REG_NDS_USER_FLAGS & 0x08) ? 0x0003 : 0x8003;

    // Enable Graphics Display, Mode 5, 1D OBJ (32B boundary), BG2 + OBJ.
    wait_for_vblank();
    REG_NDS_DISPCNT = 0x00011415;
    return;
  }

  // Stop screen, clear VRAM and palette RAM.
  REG_DISPCNT = 0x80;
  dma_memset16(MEM_VRAM, 0xffff, MEM_VRAM_SIZE / 2);
  dma_memset16(MEM_PALETTE, 0xffff, MEM_PALETTE_SIZE / 2);
  MEM_PALETTE[0] = 0x0;

  // Setup BG mode 4, with single buffering, enable display now!
  wait_for_vblank();
  REG_DISPCNT = 0x4 | 0x1400 | 0x40;
}

#define display_info_msg_fmt(msg, ...) {   \
  unsigned off = (SCREEN_HEIGHT - 32) * SCREEN_WIDTH + 16; \
  uint8_t *basept = (uint8_t*)&MEM_VRAM_U8[off]; \
  char buf[40];                       \
  npf_snprintf(buf, sizeof(buf), msg, __VA_ARGS__); \
  draw_text_idx8_bus16(buf, basept, SCREEN_WIDTH, 0x5); \
}

#define display_info_msg(msg) {   \
  unsigned off = (SCREEN_HEIGHT - 32) * SCREEN_WIDTH + 16; \
  uint8_t *basept = (uint8_t*)&MEM_VRAM_U8[off]; \
  draw_text_idx8_bus16(msg, basept, SCREEN_WIDTH, 0x5); \
}

#define display_info_clear() {   \
  unsigned off = (SCREEN_HEIGHT - 32) * SCREEN_WIDTH + 16; \
  uint8_t *basept = (uint8_t*)&MEM_VRAM_U8[off]; \
  dma_memset16(basept, 0x0000, 8 * SCREEN_WIDTH); \
}

#define fatal_init_error(msg, ...) {    \
  display_info_msg_fmt(msg, __VA_ARGS__);   \
  while(1);    /* Hang in here, not much to do! */ \
}

void init_sdcard_and_mount() {
  // Init the SD card hardware
  unsigned ret = sdcard_init(&sd_info);
  if (ret)
    fatal_init_error("Fatal SD card init err: %d", ret);

  // Attempt to mount the FAT/exFAT filesystem, see if it is valid!
  ret = f_mount(&sdfs, "0:", 1);
  if (ret)
    fatal_init_error("Cannot mount FATfs: %d", ret);
}

void check_pending_saves() {
  // Check if there's a pending save in the SRAM, and dump it.
  // TODO: add some key combo to skip this?
  if (FR_OK == f_stat(PENDING_SAVE_FILEPATH, NULL)) {
    display_info_msg("Writing previous savegame ...");

    unsigned ecode = flush_pending_sram();
    if (ecode == ERR_SAVE_FLUSH_WRITEFAIL) {
      // Display error messages briefly if any
      display_info_clear();
      display_info_msg("Failed to write savegame to SD!");
      wait_ms(4000);
    }

    // Delete the sentinel file unconditionally.
    f_unlink(PENDING_SAVE_FILEPATH);
  }
}

volatile unsigned frame_count = 0;

void irq_handler_fn() {
  // Clear all IRQs just in case
  if (isgba)
    REG_IF = 0xFFFF;
  else
    REG_NDS_IF = 0xFFFFFFFF;
  // Gets called on every V-blank IRQ.
  frame_count++;
}

uint32_t systime() {
  return (frame_count * 50) / 3;
}

static int main_ui() {
  // Setup (if enabled) the SIO in UART mode so we can log stuff.
  #ifdef ENABLE_UART_LOGGING
  if (isgba) {
    REG_RCNT   = 0x0000;
    REG_SIOCNT = 0x0000;
    REG_SIOCNT = 0x3583;  // UART MODE (115200bps)
  }
  #endif

  // Video is configured with the logo rendered on the screen.

  // Setup the ROM mapping to allow SD driver. Allow SDRAM usage (as buffer)
  set_supercard_mode(MAPPED_SDRAM, true, true);

  // This hangs on failure since it is fatal.
  init_sdcard_and_mount();

  // Check if we need to save SRAM before doing anything else.
  check_pending_saves();

  // Check if there's a pending SRAM test and perform it.
  int sram_tres = check_peding_sram_test();

  // Load settings files
  load_settings();

  // Load patchdb info.
  set_supercard_mode(MAPPED_SDRAM, true, false);
  memset(&pdbinfo, 0, sizeof(pdbinfo));
  patchmem_dbinfo((uint8_t*)ROM_PATCHDB_U8, &pdbinfo.patch_count, pdbinfo.version, pdbinfo.date, pdbinfo.creator);
  set_supercard_mode(MAPPED_SDRAM, true, true);

  // Configure video mode so we can render the menu.
  setup_video();

  // Setup the IRQ handler, we track V-Blank interrupt (to count frames)
  REG_DISPSTAT |= DISPSTAT_VBLANK_IRQ;
  REG_IRQ_HANDLER_ADDR = (uintptr_t)&gba_irq_handler;
  if (isgba) {
    REG_IF = 0xFFFF;
    REG_IE = 0x0001;
  } else {
    REG_NDS_IF = 0xFFFFFFFF;
    REG_NDS_IE = 0x0001;
  }
  REG_IME = 1;
  set_irq_enable(true);

  // Initialize menu, start displaying some UI to the user.
  menu_init(sram_tres);

  menu_render(1);
  menu_flip();

  unsigned prev_frame = frame_count;
  while (1) {
    uint16_t mkeys = get_keypress();
    if (mkeys)
      menu_keypress(mkeys);

    unsigned cframe = frame_count;
    menu_render(frame_count - prev_frame);

    wait_for_vblank();    // Avoid tearing.
    menu_flip();
    prev_frame = cframe;
  }

  return 0;
}

int main() {
  // Detect whether we are running on GBA or NDS.
  isgba = !running_on_nds();
  // Similarly detect if EWRAM seems overclockable (GBA but not micro).
  fastew = isgba ? test_fast_ewram() : false;

  // Take a look at what flash we have.
  flash_identify(&flashinfo);

  return main_ui();
}

