/*
 * Copyright (C) 2026 David Guillen Fandos <david@davidgf.net>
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

#include "gbahw.h"
#include "supercard_driver.h"

#if defined(SUPPORT_GBA) && defined(SUPPORT_NDS)
extern bool isgba;
#endif

#define REG_SC_MODE_REG_ADDR     0x09FFFFFE
#define MODESWITCH_MAGIC         0xA55A

void write_supercard_mode(uint16_t modebits) {
  // Write magic value and then the mode value (twice) to trigger the mode change.
  // Using asm to ensure we place a proper memory barrier.
  asm volatile (
    "strh %1, [%0]\n"
    "strh %1, [%0]\n"
    "strh %2, [%0]\n"
    "strh %2, [%0]\n"
    :: "l"(REG_SC_MODE_REG_ADDR),
       "l"(MODESWITCH_MAGIC),
       "l"(modebits)
    : "memory");
}

static void push_superchis_normap(uint8_t value) {
  asm volatile (
    "strh %1, [%0]\n"
    "strh %1, [%0]\n"
    "strh %2, [%0]\n"
    :: "l"(REG_SC_MODE_REG_ADDR),
       "l"(MODESWITCH_MAGIC),
       "l"((unsigned int)(0x100 | value))
    : "memory");
}

void set_superchis_normap(const uint8_t *blks) {
  for (unsigned i = 0; i < 8; i++)
    push_superchis_normap(blks[i]);
}

void reset_superchis_normap() {
  // Clears the map to zero (mirrored flash base)
  for (unsigned i = 0; i < 8; i++)
    push_superchis_normap(0);
}

void sram_superchis_bank(unsigned bankn) {
  write_supercard_mode(0x70 | ((bankn & 1) << 3));
}

void set_supercard_mode(unsigned mapped_area, bool write_access, bool sdcard_interface) {
  // Bit0: Controls SDRAM vs internal Flash mapping
  // Bit1: Controls whether the SD card interface is mapped into the ROM addresspace.
  // Bit2: Controls read-only/write access. Doubles as SRAM bank selector!
  // Bit3: In SuperChis this controls the SRAM bank selector (always zero here).
  uint16_t value = mapped_area | (sdcard_interface ? 0x2 : 0x0) | (write_access ? 0x4 : 0x0);

  // SDRAM cannot tolerate NOR timings. The mode-register transaction itself
  // must also use slow timings while SDRAM is still mapped.
  if (mapped_area == MAPPED_SDRAM) {
    #if defined(SUPPORT_GBA) && defined(SUPPORT_NDS)
    if (isgba)
      REG_WAITCNT = WAITCNT_DEFAULT;
    else
      REG_EXMEMCNT = EXMEMCNT_DEFAULT;
    #elif defined(SUPPORT_NDS)
    REG_EXMEMCNT = EXMEMCNT_DEFAULT;
    #else
    REG_WAITCNT = WAITCNT_DEFAULT;
    #endif
  }

  #ifdef SUPERCARD_LITE_IO
  if (mapped_area == MAPPED_FIRMWARE && write_access && !sdcard_interface)
    write_supercard_mode(0x1510);
  else
  #endif
    write_supercard_mode(value);

  // NOR can use faster timings, but only after it has replaced SDRAM.
  if (mapped_area == MAPPED_FIRMWARE) {
    #if defined(SUPPORT_GBA) && defined(SUPPORT_NDS)
    if (isgba)
      REG_WAITCNT = WAITCNT_FAST;
    else
      REG_EXMEMCNT = EXMEMCNT_FAST;
    #elif defined(SUPPORT_NDS)
    REG_EXMEMCNT = EXMEMCNT_FAST;
    #else
    REG_WAITCNT = WAITCNT_FAST;
    #endif
  }
}
