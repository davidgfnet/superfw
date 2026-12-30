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

#ifndef _SUPERCARD_SD_DRV_H_
#define _SUPERCARD_SD_DRV_H_

#include <stdint.h>
#include <stdbool.h>

typedef struct {
  uint32_t block_cnt;        // Size (in 512byte blocks)
  uint16_t oemid;            // Product ID.
  uint8_t manufacturer;      // 8 bit ID
  char prodname[5];          // 5 ASCII chars for product name.
  uint8_t year, month;       // Manufacturing date
  bool sdhc;                 // Is SDHC (or SDSC otherwise)
} t_card_info;

// Full SD card init
unsigned sdcard_init(t_card_info *info);
unsigned sdcard_reinit();
void sdcard_side_init(bool _issdhc, uint16_t _rca);

bool sc_issdhc();
uint16_t sc_rca();
uint32_t sc_state();   // Serializes RCA/isSDHC

unsigned sdcard_read_blocks(uint8_t *buffer, uint32_t blocknum, unsigned blkcnt);
unsigned sdcard_write_blocks(const uint8_t *buffer, uint32_t blocknum, unsigned blkcnt);

#define SD_ERR_NO_STARTUP       1
#define SD_ERR_BAD_IDENT        2
#define SD_ERR_BAD_INIT         3
#define SD_ERR_BAD_CAP          4
#define SD_ERR_BAD_MODEXCH      5
#define SD_ERR_BAD_BUSSEL       6

#define SD_ERR_BADREAD          8
#define SD_ERR_BADWRITE         9
#define SD_ERR_READTIMEOUT     10
#define SD_ERR_WRITETIMEOUT    11

#endif

