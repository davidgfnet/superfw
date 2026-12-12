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

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "common.h"
#include "gbahw.h"
#include "util.h"
#include "fatfs/ff.h"

// GBA 256x192 15/16/24-bit BMP border loader (NDS mode)

#define BORDERS_DIR          SUPERFW_DIR "/borders/"
#define BORDER_DEFAULT_PATH  BORDERS_DIR "default.bmp"
#define VRAM_LCDC_A_ADDR     0x06800000

static inline uint16_t rgb555_to_bgr555(uint16_t p) {
  return 0x8000 | ((p & 0x001F) << 10) | (p & 0x03E0) | ((p >> 10) & 0x001F);
}

static inline uint16_t rgb565_to_bgr555(uint16_t p) {
  return 0x8000 | ((p & 0x001F) << 10) | (((p >> 6) & 0x001F) << 5) | ((p >> 11) & 0x001F);
}

static bool load_bmp_border_file(const char *path) {
  FIL fd;
  if (f_open(&fd, path, FA_READ) != FR_OK)
    return false;

  bool ok = false;
  uint8_t hdr[66];
  UINT rdbytes = 0;
  if (f_read(&fd, hdr, sizeof(hdr), &rdbytes) != FR_OK || rdbytes < 54 ||
      hdr[0] != 'B' || hdr[1] != 'M')
    goto out;

  uint32_t data_off, compression;
  int32_t width, height;
  uint16_t bpp;
  memcpy(&data_off,    &hdr[10], 4);
  memcpy(&width,       &hdr[18], 4);
  memcpy(&height,      &hdr[22], 4);
  memcpy(&bpp,         &hdr[28], 2);
  memcpy(&compression, &hdr[30], 4);

  bool top_down = (height == -NDS_SCREEN_HEIGHT);
  if (width != NDS_SCREEN_WIDTH || (!top_down && height != NDS_SCREEN_HEIGHT) ||
      (bpp != 15 && bpp != 16 && bpp != 24))
    goto out;

  enum { FMT_RGB555, FMT_RGB565, FMT_BGR555, FMT_BGR888 } fmt =
      (bpp == 24) ? FMT_BGR888 : FMT_RGB555;
  if (bpp != 24 && compression == 3 && rdbytes >= 66) {
    uint32_t rmask, gmask, bmask;
    memcpy(&rmask, &hdr[54], 4);
    memcpy(&gmask, &hdr[58], 4);
    memcpy(&bmask, &hdr[62], 4);
    if (rmask == 0xF800 && gmask == 0x07E0 && bmask == 0x001F)
      fmt = FMT_RGB565;
    else if (rmask == 0x001F && gmask == 0x03E0 && bmask == 0x7C00)
      fmt = FMT_BGR555;
  } else if (compression != 0) {
    goto out;
  }

  if (f_lseek(&fd, data_off) != FR_OK)
    goto out;

  REG_NDS_DISPCNT = 0;
  REG_NDS_VRAMCNT_A = 0x80;

  volatile uint16_t *vram = (volatile uint16_t *)VRAM_LCDC_A_ADDR;
  uint16_t row[NDS_SCREEN_WIDTH];
  uint8_t raw24[NDS_SCREEN_WIDTH * 3];
  for (unsigned y = 0; y < NDS_SCREEN_HEIGHT; y++) {
    if (fmt == FMT_BGR888) {
      if (f_read(&fd, raw24, sizeof(raw24), &rdbytes) != FR_OK || rdbytes != sizeof(raw24))
        goto out;
      for (unsigned x = 0; x < NDS_SCREEN_WIDTH; x++)
        row[x] = 0x8000 | ((raw24[x * 3] >> 3) << 10) | ((raw24[x * 3 + 1] >> 3) << 5) | (raw24[x * 3 + 2] >> 3);
    } else {
      if (f_read(&fd, row, sizeof(row), &rdbytes) != FR_OK || rdbytes != sizeof(row))
        goto out;
      for (unsigned x = 0; x < NDS_SCREEN_WIDTH; x++)
        row[x] = (fmt == FMT_RGB565) ? rgb565_to_bgr555(row[x]) :
                 (fmt == FMT_RGB555) ? rgb555_to_bgr555(row[x]) : (row[x] | 0x8000);
    }
    unsigned dst_y = top_down ? y : (NDS_SCREEN_HEIGHT - 1 - y);
    memcpy32((void *)&vram[dst_y * NDS_SCREEN_WIDTH], row, sizeof(row));
  }
  ok = true;

out:
  f_close(&fd);
  return ok;
}

bool load_gba_border(const char *romfn) {
  if (romfn && romfn[0]) {
    char path[MAX_FN_LEN];
    const char *base = file_basename(romfn);
    if (strlen(BORDERS_DIR) + strlen(base) + 5 < sizeof(path)) {
      strcpy(path, BORDERS_DIR);
      strcat(path, base);
      replace_extension(path, ".bmp");
      if (load_bmp_border_file(path))
        return true;
    }
  }
  return load_bmp_border_file(BORDER_DEFAULT_PATH);
}
