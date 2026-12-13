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

#ifndef _SUPERCARD_DRIVER_H_
#define _SUPERCARD_DRIVER_H_

#include <stdint.h>
#include <stdbool.h>

#define MAPPED_FIRMWARE      0
#define MAPPED_SDRAM         1

// Generic supercard function to change mapping mode
void write_supercard_mode(uint16_t modebits);
void set_supercard_mode(unsigned mapped_area, bool write_access, bool sdcard_interface);

void sram_superchis_bank(unsigned bankn);
void set_superchis_normap(const uint8_t *blks);
void reset_superchis_normap();


#endif

