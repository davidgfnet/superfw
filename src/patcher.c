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

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "compiler.h"
#include "gbahw.h"
#include "fatfs/ff.h"
#include "common.h"
#include "patches.h"
#include "patchengine.h"

#pragma GCC optimize ("Os")

typedef struct {
  uint32_t signature;    // "PTDB" in ASCII
  uint32_t dbversion;    // Format version
  uint32_t patchcnt;     // Patch count
  uint32_t idxcnt;       // Number of main index entries
  char date[8];          // Creating date (ASCII encoded)
  char version[8];       // DB version (ASCII encoded)
  char creator[32];      // DB author/creator (ASCII encoded)
} t_db_header;

// The index contains an array of t_db_idx1. Once a matching one is found, we
// iterate over t_db_idx2, find the second part of the match. We keep a count
// which is the patch "offset" in the data blob.

typedef struct {
  uint8_t code0, code1;   // First two game code chars
  uint8_t version;        // Game version
  uint8_t count;          // Number of games in this group
} t_db_idx1;

typedef struct {
  uint8_t code2, code3;  // Last two game code chars
} t_db_idx2;

// Finds the game's position number, returns -1 if not found.
static int lookup_pos(const uint8_t *gcode, const t_db_idx1 *idx1,
                      unsigned numindx, const t_db_idx2 *idx2) {
  unsigned pos = 0;
  for (unsigned g = 0; g < numindx; g++) {
    const t_db_idx1 *grp = &idx1[g];
    if (grp->code0 == gcode[0] && grp->code1 == gcode[1] && grp->version == gcode[4]) {
      for (unsigned i = pos; i < pos + grp->count; i++)
        if (idx2[i].code2 == gcode[2] && idx2[i].code3 == gcode[3])
          return i;
    }
    pos += grp->count;
  }
  return -1;
}

// Number of opcodes in patch, encoded in the header.
static inline unsigned pheader_numops(uint32_t pheader) {
  return ((pheader >>  0) & 0xFF) +
         ((pheader >>  8) & 0x1F) +
         ((pheader >> 16) & 0xFF);
}

static inline unsigned pheader2_numops(uint32_t pheader2) {
  return ((pheader2 >>  0) & 0xFF) +
         ((pheader2 >>  8) & 0xFF);
}

// Same as above but we account for header size and hole words.
static inline unsigned pheader_blocksize(uint32_t pheader, uint32_t pheader2) {
  unsigned ret = 1 + pheader_numops(pheader);
  if (pheader & 0x80000000)
    ret++;
  if (pheader & 0x40000000)
    ret += 1 + pheader2_numops(pheader2);
  return ret;
}

void patchmem_dbinfo(const uint8_t *dbptr, uint32_t *pcnt, char *version, char *date, char *creator) {
  const t_db_header *dbh = (t_db_header*)dbptr;
  *pcnt = dbh->patchcnt;
  memcpy(date, dbh->date, sizeof(dbh->date));
  memcpy(version, dbh->version, sizeof(dbh->version));
  memcpy(creator, dbh->creator, sizeof(dbh->creator));
}

// Routines to lookup patches from the patch database in memory
bool patchmem_lookup(const uint8_t *gamecode, const uint8_t *dbptr, t_patch *pdata) {
  const t_db_header *dbh = (t_db_header*)dbptr;
  if (dbh->signature != 0x31424450 ||      // PTDB signature mismatch
      dbh->dbversion != 0x00030000)        // Version check
    return false;

  // Skip header and program block, the index follows.
  const t_db_idx1 *idx1 = (t_db_idx1*)&dbptr[1024];
  const t_db_idx2 *idx2 = (t_db_idx2*)&idx1[dbh->idxcnt];
  // Patch blocks follow the index (word aligned).
  const uintptr_t pbase = (uintptr_t)&idx2[dbh->patchcnt];
  const uint32_t *p = (uint32_t*)((pbase + 3) & ~(uintptr_t)3);

  // Load programs as well
  int pgn = 0;
  const uint8_t *pgrpage = &dbptr[512];
  for (int i = 0; i < MAX_PATCH_PRG; i++)
    pdata->prgs[i].length = 0;
  for (int i = 0; i < 512 && pgn < MAX_PATCH_PRG; i++) {
    unsigned cnt = pgrpage[i];
    if (!cnt)
      break;

    if (cnt > sizeof(pdata->prgs[pgn].data))
      return false;

    pdata->prgs[pgn].length = cnt;
    memcpy(pdata->prgs[pgn++].data, &pgrpage[i+1], cnt);
    i += cnt;
  }

  // Look up in index and get the position.
  int pos = lookup_pos(gamecode, idx1, dbh->idxcnt, idx2);
  if (pos < 0)
    return false;

  // Walk the data blocks until we reach the patch data.
  while (pos--)
    p += pheader_blocksize(p[0], p[1]);

  const uint32_t pheader = *p++;
  const uint32_t pheader2 = (pheader & 0x40000000) ? *p++ : 0;

  pdata->wcnt_ops = (pheader >>  0) & 0xFF;
  pdata->save_ops = (pheader >>  8) & 0x1F;    // Only 5 bits
  pdata->irqh_ops = (pheader >> 16) & 0xFF;
  pdata->save_mode = (pheader >> 13) & 0x7;    // 3 bits

  pdata->rtc_ops =  (pheader2 >> 0) & 0xFF;
  pdata->prot_ops = (pheader2 >> 8) & 0xFF;

  const unsigned numops = pheader_numops(pheader) + pheader2_numops(pheader2);
  if (numops > MAX_PATCH_OPS)
    return false;

  if (pheader & 0x80000000) {
    // Hole/Trailing space information, placed in the last op
    pdata->hole_addr = (p[numops] >> 16) << 10;   // In KiB chunks
    pdata->hole_size = (p[numops] & 0xFFFF) << 10;
  } else {
    pdata->hole_addr = 0;
    pdata->hole_size = 0;
  }

  // Copy patch words
  memcpy(&pdata->op[0], p, numops * sizeof(uint32_t));

  return true;
}

// Write a byte to a buffer ensuring that only 16 bit accesses are performed.
static void write_mem8(uint8_t *mem, uint8_t bytedata) {
  uintptr_t ptraddr = (uintptr_t)mem;
  volatile uint16_t *aptr = (uint16_t*)(ptraddr & ~1U);
  unsigned sha = (ptraddr & 1) ? 8 : 0;
  uint16_t data = *aptr & (~(0xFF << sha));
  data |= (bytedata << sha);
  *aptr = data;
}

static void write_mem16(uint8_t *mem, uint16_t worddata) {
  write_mem8(mem + 0, worddata >>  0);
  write_mem8(mem + 1, worddata >>  8);
}

static void write_mem32(uint8_t *mem, uint32_t worddata) {
  write_mem8(mem + 0, worddata >>  0);
  write_mem8(mem + 1, worddata >>  8);
  write_mem8(mem + 2, worddata >> 16);
  write_mem8(mem + 3, worddata >> 24);
}

static void copy_func16(uint8_t *buffer, unsigned bufsize, uint32_t baseaddr,
                        uint32_t addr, const uint16_t *fnptr, unsigned size) {
  volatile uint16_t *buf16 = (uint16_t*)buffer;
  fnptr = (uint16_t*)(((uintptr_t)fnptr) & ~1U);           // Clear thumb addr bit for the symbol
  for (unsigned i = 0; i < size; i += 2)
    if (addr + i >= baseaddr && addr + i < baseaddr + bufsize)
      buf16[(addr + i - baseaddr) / 2] = fnptr[i / 2];
}

// Flashing/Eeprom routines flavours:
typedef struct {
  void *ptr;
  const uint32_t *size;
} f_func_info;

typedef struct {
  f_func_info eeprom_fncs[2];    // read and write
  f_func_info flash_fncs[5];     // read, erase-device, erase-sector, write-sector, write-byte
} t_psave_funcs;

typedef struct {
  uint32_t dspayload_addr;
  const t_psave_funcs *sfns;
} t_psave_info;

static const t_psave_funcs psram_conversion_64k = {
  {
    { patch_eeprom_read_sram64k,        &patch_eeprom_read_sram64k_size },
    { patch_eeprom_write_sram64k,       &patch_eeprom_write_sram64k_size },
  },
  {
    { patch_flash_read_sram64k,         &patch_flash_read_sram64k_size },
    { patch_flash_erase_device_sram64k, &patch_flash_erase_device_sram64k_size },
    { patch_flash_erase_sector_sram64k, &patch_flash_erase_sector_sram64k_size },
    { patch_flash_write_sector_sram64k, &patch_flash_write_sector_sram64k_size },
    { patch_flash_write_byte_sram64k,   &patch_flash_write_byte_sram64k_size },
  },
};

static const t_psave_funcs psram_conversion_128k = {
  {
    { patch_eeprom_read_sram64k,        &patch_eeprom_read_sram64k_size },
    { patch_eeprom_write_sram64k,       &patch_eeprom_write_sram64k_size },
  },
  {
    { patch_flash_read_sram128k,         &patch_flash_read_sram128k_size },
    { patch_flash_erase_device_sram128k, &patch_flash_erase_device_sram128k_size },
    { patch_flash_erase_sector_sram128k, &patch_flash_erase_sector_sram128k_size },
    { patch_flash_write_sector_sram128k, &patch_flash_write_sector_sram128k_size },
    { patch_flash_write_byte_sram128k,   &patch_flash_write_byte_sram128k_size },
  },
};

static const t_psave_funcs pdirectsave = {
  {
    { patch_eeprom_read_directsave,        &patch_eeprom_read_directsave_size },
    { patch_eeprom_write_directsave,       &patch_eeprom_write_directsave_size },
  },
  {
    { patch_flash_read_directsave,         &patch_flash_read_directsave_size },
    { patch_flash_erase_device_directsave, &patch_flash_erase_device_directsave_size },
    { patch_flash_erase_sector_directsave, &patch_flash_erase_sector_directsave_size },
    { patch_flash_write_sector_directsave, &patch_flash_write_sector_directsave_size },
    { patch_flash_write_byte_directsave,   &patch_flash_write_byte_directsave_size },
  },
};

static const struct {
  const uint16_t *ptr;
  const uint32_t *size;
} rtc_fncs[] = {
  { patch_rtc_probe,       &patch_rtc_probe_size },
  { patch_rtc_reset,       &patch_rtc_reset_size },
  { patch_rtc_getstatus,   &patch_rtc_getstatus_size },
  { patch_rtc_gettimedate, &patch_rtc_gettimedate_size },
  { patch_rtc_setdatetime, &patch_rtc_setdatetime_size },
  { patch_rtc_settime,     &patch_rtc_settime_size },
};


// Flash patching functions per-mode.

#define FN_THUMB_RET0     0x47702000
#define FN_THUMB_RET1     0x47702001
#define FN_ARM_RET0       0xe3a00000
#define FN_ARM_RET1       0xe3a00001
#define FN_ARM_RETBX      0xe12fff1e

void apply_patch_ops(
  // Where the ROM has been loaded.
  uint8_t *buffer, unsigned bufsize,
  // What base address this ROM has.
  uint32_t baseaddr,
  // Patch to apply
  const uint32_t *ops, unsigned pcount,
  const t_patch_prog *prgs, const t_psave_info *psi
) {
  for (unsigned i = 0; i < pcount; i++) {
    uint32_t opc = ops[i] >> 28;
    uint32_t arg = (ops[i] >> 25) & 7;
    uint32_t moff = ops[i] & 0x1FFFFFF;

    switch (opc) {
    case 0x0:
      // Patch a full program into an address.
      for (unsigned j = 0; j < prgs[arg].length; j++)
        if (moff + j >= baseaddr && moff + j < baseaddr + bufsize)
          write_mem8(&buffer[moff + j - baseaddr], prgs[arg].data[j]);
      break;
    case 0x1:   // Patch Thumb instruction
      if (moff >= baseaddr && moff < baseaddr + bufsize)
        write_mem16(&buffer[moff - baseaddr], 0x46C0);   // mov r8, r8
      break;
    case 0x2:   // Patch ARM instruction
      if (moff >= baseaddr && moff < baseaddr + bufsize)
        write_mem32(&buffer[moff - baseaddr], 0xE1A00000);   // mov r0, r0
      break;
    case 0x3:   // Write N bytes to address
      for (unsigned j = 0; j < arg + 1; j++)
        if (moff + j >= baseaddr && moff + j < baseaddr + bufsize)
          write_mem8(&buffer[moff + j - baseaddr], ops[i + 1 + (j / 4)] >> ((j & 3) * 8));
      i += (arg + 1 + 3) / 4;
      break;
    case 0x4:   // Write N words to address
      for (unsigned j = 0; j < arg + 1; j++, i++)
        if (moff + j * 4 >= baseaddr && moff + j * 4 < baseaddr + bufsize)
          write_mem32(&buffer[moff + j * 4 - baseaddr], ops[i + 1]);
      break;
    case 0x5:   // Patch function with a dummy one
      switch (arg) {
        case 0:
        case 1:
          if (moff >= baseaddr && moff < baseaddr + bufsize)
            write_mem32(&buffer[moff - baseaddr], arg ? FN_THUMB_RET1 : FN_THUMB_RET0);
          break;
        case 4:
        case 5:
          if (moff >= baseaddr && moff < baseaddr + bufsize)
            write_mem32(&buffer[moff - baseaddr], (arg == 5) ? FN_ARM_RET1 : FN_ARM_RET0);
          if (moff + 4 >= baseaddr && moff + 4 < baseaddr + bufsize)
            write_mem32(&buffer[moff + 4 - baseaddr], FN_ARM_RETBX);
          break;
      };
      break;

    case 0x7:    // RTC handlers
      if (arg < ARRAY_SIZE(rtc_fncs))
        copy_func16(buffer, bufsize, baseaddr, moff, rtc_fncs[arg].ptr, *rtc_fncs[arg].size);
      break;

    case 0x8:    // EEPROM memory handlers
      if (arg < ARRAY_SIZE(psi->sfns->eeprom_fncs)) {
        unsigned fnsz = *psi->sfns->eeprom_fncs[arg].size;
        copy_func16(buffer, bufsize, baseaddr, moff, psi->sfns->eeprom_fncs[arg].ptr, fnsz);
        if (moff + fnsz >= baseaddr && moff + fnsz < baseaddr + bufsize)
          write_mem32(&buffer[moff + fnsz - baseaddr], psi->dspayload_addr);
        break;
      }
      break;

    case 0x9:    // FLASH memory handlers
      if (arg < ARRAY_SIZE(psi->sfns->flash_fncs)) {
        unsigned fnsz = *psi->sfns->flash_fncs[arg].size;
        copy_func16(buffer, bufsize, baseaddr, moff, psi->sfns->flash_fncs[arg].ptr, fnsz);
        if (moff + fnsz >= baseaddr && moff + fnsz < baseaddr + bufsize)
          write_mem32(&buffer[moff + fnsz - baseaddr], psi->dspayload_addr);
      }
    };
  }
}


// Applies a patch directly into the ROM memory. The ROM can be a partial image
// (i.e. half a ROM or similar) but it should always be 4byte aligned (size too).
// Assuming we do at least 512 byte blocks or so too.
bool patch_apply_rom(
  // Where the ROM has been loaded.
  uint8_t *buffer, unsigned bufsize,
  // What base address this ROM has.
  uint32_t baseaddr,
  // Patching options
  bool patch_waitcnt,
  const t_patch *pdata,
  bool patch_rtc,
  uint32_t igmenu_addr,
  uint32_t ds_addr
) {
  const uint32_t *ops = &pdata->op[0];
  // Save patch routines vary depending on whether DirectSave is enabled or not.
  const t_psave_info psi = {
    .dspayload_addr = ds_addr,
    .sfns = ds_addr                                ? &pdirectsave :
            pdata->save_mode == SaveTypeFlash1024K ? &psram_conversion_128k
                                                   : &psram_conversion_64k
  };

  // Apply the WAIT CNT patches
  if (patch_waitcnt)
    apply_patch_ops(buffer, bufsize, baseaddr, ops, pdata->wcnt_ops, pdata->prgs, &psi);
  ops += pdata->wcnt_ops;

  // Apply save patches
  apply_patch_ops(buffer, bufsize, baseaddr, ops, pdata->save_ops, pdata->prgs, &psi);
  ops += pdata->save_ops;

  // Apply optional patches, they are placed right after.
  if (igmenu_addr) {
    apply_patch_ops(buffer, bufsize, baseaddr, ops, pdata->irqh_ops, pdata->prgs, &psi);

    // Need to patch the header with some entrypoint detour.
    if (baseaddr == 0x0) {
      uint32_t ibranch = *(uint32_t*)buffer;
      uint32_t boot_addr = ((ibranch & 0xFFFFFF) << 2) + 8 + GBA_ROM_BASE;

      // Calculate the branch from 0x08000000 to igmenu_addr
      unsigned brop = 0xEA000000 | ((igmenu_addr - GBA_ROM_BASE - 8) >> 2);

      // Patch the first instruction with the branch opcode
      write_mem32(&buffer[0], brop);
      // Patch offset 0xB8 (unused header bits) with the real boot addr.
      write_mem32(&buffer[0xB8], boot_addr);
    }
  }
  ops += pdata->irqh_ops;

  // Apply RTC patches
  if (patch_rtc)
    apply_patch_ops(buffer, bufsize, baseaddr, ops, pdata->rtc_ops, pdata->prgs, &psi);
  ops += pdata->rtc_ops;

  // Apply Anti-Copy/Emu patches unconditionally
  apply_patch_ops(buffer, bufsize, baseaddr, ops, pdata->prot_ops, pdata->prgs, &psi);

  return true;
}

// Applies a payload to the ROM memory.
void payload_apply_rom(
  // Where the ROM has been loaded.
  uint8_t *buffer, unsigned bufsize,
  // What base address this ROM has.
  uint32_t baseaddr,
  // Patch buffer to apply and its offset.
  const uint8_t *payload, unsigned payload_size,
  uint32_t payload_offset
) {
  // Optimize away the copy call if this can't possibly overlap.
  if (payload_offset > baseaddr + bufsize)
    return;
  if (baseaddr > payload_offset + payload_size)
    return;

  copy_func16(buffer, bufsize, baseaddr, payload_offset, (uint16_t*)payload, payload_size);
}

