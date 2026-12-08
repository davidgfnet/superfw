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

// Minimal NDS loader functionality.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "gbahw.h"
#include "util.h"
#include "crc.h"
#include "dldi_patcher.h"
#include "fatfs/ff.h"

#pragma GCC optimize ("Os")

// This is used to validate the NDS header and ensure we do not overwrite
// random places in RAM and cause some funny business.

#define NDS_HEADER_ADDR        0x027FFE00
#define MAINRAM_TMP_WRAM7_ADDR 0x02000000   // Use main RAM (top)
#define MAINRAM_TMP_VRAM_ADDR  0x06860000   // Use VRAM bank D, already enabled

#define MAINRAM_MAX_PAYLOAD    0x003BFE00   // (That's 4MB minus 256KB and 512bytes)
#define MAINRAM_MIN_ADDR       0x02000000
#define MAINRAM_MAX_ADDR       (MAINRAM_MIN_ADDR + MAINRAM_MAX_PAYLOAD)

#define WRAM_MAX_PAYLOAD       0x00018000   // (We *could* have up to 64+32KiB)
#define WRAM_MIN_ADDR          0x037F8000   // (That's 32KiB before the WRAM-ARM7)
#define WRAM_MAX_ADDR          0x03810000   // (WRAM-ARM7 is 64KiB big)

typedef struct {
  char gtitle[12];             // Game title (ASCII)
  char gcode[4];               // Game code (usually ASCII)
  char gmaker[2];              // Game maker (usually ASCII)
  uint8_t unit_code;           // 0 for NDS, 2 for NDS&DSi, 3 for DSi
  uint8_t enc_seed;            // Encryption seed selector
  uint8_t devsize;             // Device size (cart capacity)
  uint8_t pad[8];              // Usually zero filled
  uint8_t region;              // Region code
  uint8_t version;             // Game version?
  uint8_t autostart;           // Skips some boot screen

  uint32_t arm9_rom_offset;    // Offset (expressed in bytes) into the ROM file.
  uint32_t arm9_entrypoint;    // Address (Main RAM) to start the ARM9 CPU.
  uint32_t arm9_load_addr;     // Address (Main RAM) where the payload is loaded.
  uint32_t arm9_load_size;     // Size to load from ROM to RAM.

  uint32_t arm7_rom_offset;    // Offset (expressed in bytes) into the ROM file.
  uint32_t arm7_entrypoint;    // Address (Main RAM/WRAM) to start the ARM7 CPU.
  uint32_t arm7_load_addr;     // Address (Main RAM/WRAM) where the payload is loaded.
  uint32_t arm7_load_size;     // Size to load from ROM to RAM.

  uint32_t fnt_offset, fnt_size;
  uint32_t fat_offset, fat_size;

  uint32_t arm9_overlay_offset, arm9_overlay_size;
  uint32_t arm7_overlay_offset, arm7_overlay_size;

  uint32_t port_a, port_b;

  uint32_t icon_offset;
  uint16_t secure_area_checksum, secure_area_delay;

  uint32_t arm9_load_hook, arm7_load_hook;
  uint32_t secure_area_disable[2];

  uint32_t total_rom_size, header_size;
  uint32_t unknown[3];
  uint16_t nand_eorom, nand_startrw;

  uint8_t reserved[40];

  uint8_t logo[156];
  uint16_t logo_checksum, header_checksum;

  uint32_t debug[3];

  uint8_t tail[148];
} t_nds_header;

_Static_assert(sizeof(t_nds_header) == 512, "NDS header is 512 bytes long");

bool validate_nds_header(const t_nds_header *header) {
  if (header->logo_checksum != 0xCF56)
    return false;

  // Calculate header CRC16.
  uint16_t ccrc = ds_crc16((uint8_t*)header, 0x15E);
  return (ccrc == header->header_checksum);
}

#define NDS_BANNER_ICON_OFF   0x020
#define NDS_BANNER_PAL_OFF    0x220
#define NDS_BANNER_TITLE_OFF  0x240
#define NDS_BANNER_V1_SIZE    0x840
#define NDS_BANNER_V2_SIZE    0x940
#define NDS_BANNER_V3_SIZE    0xA40

static unsigned nds_banner_lang_idx(uint16_t lang_code, uint8_t ver_lo, uint32_t icon_off, uint32_t fs) {
  switch (lang_code) {
  case ('f' | ('r' << 8)): return 2;  // French
  case ('d' | ('e' << 8)): return 3;  // German
  case ('i' | ('t' << 8)): return 4;  // Italian
  case ('e' | ('s' << 8)): return 5;  // Spanish
  case ('z' | ('h' << 8)):
    if (ver_lo >= 2 && fs >= NDS_BANNER_V2_SIZE && icon_off <= fs - NDS_BANNER_V2_SIZE)
      return 6;  // Chinese
    return 1;
  case ('k' | ('o' << 8)):
    if (ver_lo >= 3 && fs >= NDS_BANNER_V3_SIZE && icon_off <= fs - NDS_BANNER_V3_SIZE)
      return 7;  // Korean
    return 1;
  default:
    return 1;  // English
  }
}

static bool read_nds_banner_title(FIL *fd, uint32_t icon_off, unsigned lang_idx, uint16_t out[128]) {
  UINT rdbytes = 0;
  if (f_lseek(fd, icon_off + NDS_BANNER_TITLE_OFF + lang_idx * 0x100) != FR_OK)
    return false;
  if (f_read(fd, out, 256, &rdbytes) != FR_OK || rdbytes != 256)
    return false;
  return out[0] != 0;
}

unsigned preload_nds_rom(const char *filename, uint32_t fs, uint16_t lang_code, t_nds_rom_info *info) {
  FIL fd;
  if (f_open(&fd, filename, FA_READ) != FR_OK)
    return ERR_FILE_ACCESS;

  t_nds_header hdr;
  UINT rdbytes = 0;
  if (f_read(&fd, &hdr, sizeof(hdr), &rdbytes) != FR_OK || rdbytes != sizeof(hdr)) {
    f_close(&fd);
    return ERR_FILE_ACCESS;
  }

  memset(info, 0, sizeof(*info));
  memcpy(info->gcode, hdr.gcode, sizeof(info->gcode));
  info->version = hdr.version;

  // Read banner icon and localized title if present.
  if (fs >= NDS_BANNER_V1_SIZE &&
      hdr.icon_offset >= sizeof(t_nds_header) &&
      hdr.icon_offset <= fs - NDS_BANNER_V1_SIZE) {
    uint16_t bver = 0;
    if (f_lseek(&fd, hdr.icon_offset) == FR_OK &&
        f_read(&fd, &bver, sizeof(bver), &rdbytes) == FR_OK && rdbytes == sizeof(bver) &&
        (bver == 0x0001 || bver == 0x0002 || bver == 0x0003 || bver == 0x0103) &&
        f_lseek(&fd, hdr.icon_offset + NDS_BANNER_ICON_OFF) == FR_OK &&
        f_read(&fd, info->icon_tiles, sizeof(info->icon_tiles), &rdbytes) == FR_OK &&
        rdbytes == sizeof(info->icon_tiles) &&
        f_read(&fd, info->icon_pal, sizeof(info->icon_pal), &rdbytes) == FR_OK &&
        rdbytes == sizeof(info->icon_pal)) {
      unsigned lidx = nds_banner_lang_idx(lang_code, bver & 0xFF, hdr.icon_offset, fs);
      if (!read_nds_banner_title(&fd, hdr.icon_offset, lidx, info->banner_title) &&
          !(lidx != 1 && read_nds_banner_title(&fd, hdr.icon_offset, 1, info->banner_title)) &&
          !read_nds_banner_title(&fd, hdr.icon_offset, 0, info->banner_title))
        info->banner_title[0] = 0;
      info->has_banner = true;
    }
  }

  f_close(&fd);
  return 0;
}

// Loads an NDS file by:
//  - Loading its header (to main RAM) from disk and parsing it.
//  - Loading ARM9 & ARM7 code sections to main RAM
//  - Patching the provided DLDI driver (if any)
// Returns error if the NDS file doesn't exist, looks invalid in any way, etc.

unsigned load_nds(const char *filename, const void *dldi_driver) {
  FIL fd;
  FRESULT res = f_open(&fd, filename, FA_READ);
  if (res != FR_OK)
    return ERR_FILE_ACCESS;

  // Read header directly to its RAM destination.
  t_nds_header *hdr = (t_nds_header*)NDS_HEADER_ADDR;
  UINT rdbytes;
  if (FR_OK != f_read(&fd, hdr, sizeof(*hdr), &rdbytes) || rdbytes != sizeof(*hdr))
    return ERR_FILE_ACCESS;

  // Disable header check, many homebrew do not follow the header format.
  // if (!validate_nds_header(hdr))
  //   return ERR_NDS_BADHEADER;

  // Proceed to sanity check the header code fields.
  bool arm7_on_wram = (hdr->arm7_entrypoint >> 24) == 3;

  const t_dldi_driver *driver = (t_dldi_driver*)dldi_driver;
  const unsigned driver_size = (1 << driver->h.req_size);

  // ARM9 size, addresses and entrypoint
  if (hdr->arm9_load_size > MAINRAM_MAX_PAYLOAD)
    return ERR_NDS_TOO_BIG;
  if (hdr->arm9_load_addr < MAINRAM_MIN_ADDR ||
      hdr->arm9_load_addr + hdr->arm9_load_size >= MAINRAM_MAX_ADDR)
    return ERR_NDS_BAD_ADDRS;
  if (hdr->arm9_entrypoint < hdr->arm9_load_addr ||
      hdr->arm9_entrypoint > hdr->arm9_load_addr + hdr->arm9_load_size)
    return ERR_NDS_BAD_ENTRYP;

  // ARM7 size, addresses and entrypoint
  if (arm7_on_wram) {
    if (hdr->arm7_load_size > WRAM_MAX_PAYLOAD)
      return ERR_NDS_TOO_BIG;
    if (hdr->arm7_load_addr < WRAM_MIN_ADDR ||
        hdr->arm7_load_addr + hdr->arm7_load_size >= WRAM_MAX_ADDR)
      return ERR_NDS_BAD_ADDRS;
  } else {
    if (hdr->arm7_load_size > MAINRAM_MAX_PAYLOAD)
      return ERR_NDS_TOO_BIG;
    if (hdr->arm7_load_addr < MAINRAM_MIN_ADDR ||
        hdr->arm7_load_addr + hdr->arm7_load_size >= MAINRAM_MAX_ADDR)
      return ERR_NDS_BAD_ADDRS;
  }
  if (hdr->arm7_entrypoint < hdr->arm7_load_addr ||
      hdr->arm7_entrypoint > hdr->arm7_load_addr + hdr->arm7_load_size)
    return ERR_NDS_BAD_ENTRYP;

  // Clear the main memory areas where payload can be loaded.
  memset32((void*)MAINRAM_MIN_ADDR,       0, MAINRAM_MAX_PAYLOAD);

  // Process the arm7 payload first. We load and patch it.

  // If the arm7 payload goes into the ARM7-WRAM, copy it temporarily at the
  // begining of the main ram, then move it to VRAM-D. The ARM7 knows how to copy it if needed.
  uint8_t *arm7_addr = arm7_on_wram ? (uint8_t*)((uintptr_t)MAINRAM_TMP_WRAM7_ADDR) :
                                      (uint8_t*)((uintptr_t)hdr->arm7_load_addr);
  if (FR_OK != f_lseek(&fd, hdr->arm7_rom_offset))
    return ERR_FILE_ACCESS;
  if (FR_OK != f_read(&fd, arm7_addr, hdr->arm7_load_size, &rdbytes) ||
                      rdbytes != hdr->arm7_load_size)
    return ERR_FILE_ACCESS;

  if (dldi_driver) {
    int offset = 0;
    while (offset < hdr->arm7_load_size) {
      int next_offset = dldi_stub_find(&arm7_addr[offset], hdr->arm7_load_size - offset);
      if (next_offset < 0)
        break;
      offset += next_offset;

      t_dldi_header *dldi_stub = (t_dldi_header*)&arm7_addr[offset];
      if (dldi_stub_validate(dldi_stub, driver_size))
        dldi_stub_patch((t_dldi_driver*)dldi_stub, driver);
      offset += 4;
    }
  }

  // If we used a temporary address for the ARM7 payload, move it now to its VRAM buffer
  if (arm7_on_wram)
    memcpy32((void*)MAINRAM_TMP_VRAM_ADDR, (void*)MAINRAM_TMP_WRAM7_ADDR, hdr->arm7_load_size);

  // Proceed to load the arm9 payload now
  uint8_t *arm9_addr = (uint8_t*)((uintptr_t)hdr->arm9_load_addr);
  if (FR_OK != f_lseek(&fd, hdr->arm9_rom_offset))
    return ERR_FILE_ACCESS;
  if (FR_OK != f_read(&fd, arm9_addr, hdr->arm9_load_size, &rdbytes) ||
                      rdbytes != hdr->arm9_load_size)
    return ERR_FILE_ACCESS;

  f_close(&fd);

  if (dldi_driver) {
    // Find patching points in the ARM9 payload
    int offset = 0;
    while (offset < hdr->arm9_load_size) {
      int next_offset = dldi_stub_find(&arm9_addr[offset], hdr->arm9_load_size - offset);
      if (next_offset < 0)
        break;
      offset += next_offset;

      t_dldi_header *dldi_stub = (t_dldi_header*)&arm9_addr[offset];
      if (dldi_stub_validate(dldi_stub, driver_size))
        dldi_stub_patch((t_dldi_driver*)dldi_stub, driver);
      offset += 4;
    }
  }

  return 0;
}

// Pico Loader (.nds) stage-2 launcher (used when /_pico/ binaries are present)

#define PICO_LOADER9_PATH     "/_pico/picoLoader9.bin"
#define PICO_LOADER7_PATH     "/_pico/picoLoader7.bin"
#define NDS_SAVES_DIR         "/SAVER"
#define NDS_ARM7_ENTRY_ADDR   0x027FFE34
#define PICO_LOADER9_ADDR     0x06800000
#define PICO_LOADER7_ADDR     0x06840000
#define PICO_DLDI_ADDR        0x02000000
#define PICO_MAX_BIN_SIZE     (256 * 1024)
#define PICO_MAX_DLDI_SIZE    (16 * 1024)
#define PLOAD_BOOT_DRIVE_DLDI 0

typedef struct {
  void *entryPoint;
  void *dldiDriver;
  uint16_t bootDrive;
  uint16_t apiVersion;
  struct {
    char romPath[256];
    char savePath[256];
    uint32_t argumentsLength;
    char arguments[256];
  } loadParams;
  struct { char launcherPath[256]; } v2;
  struct { const void *cheats; } v3;
} t_pload_header7;

_Static_assert(sizeof(t_pload_header7) == 1044, "pload_header7_t size mismatch");

static bool stream_file_to_vram(FIL *fd, uint32_t vram_addr) {
  uint32_t buf[1024];  // 4KiB 32-bit aligned buffer (VRAM rejects byte writes)
  uint8_t *dst = (uint8_t *)vram_addr;
  UINT rdbytes = 0;

  while (1) {
    if (f_read(fd, buf, sizeof(buf), &rdbytes) != FR_OK)
      return false;
    if (!rdbytes)
      break;
    unsigned aligned = (rdbytes + 3) & ~3U;
    if (aligned > rdbytes)
      memset((uint8_t *)buf + rdbytes, 0, aligned - rdbytes);
    memcpy32(dst, buf, aligned);
    dst += aligned;
  }
  return true;
}

static const void *load_external_dldi(const void *fallback_dldi) {
  FIL fd;
  if (f_open(&fd, DLDI_FILEPATH, FA_READ) != FR_OK)
    return fallback_dldi;

  FSIZE_t fsz = f_size(&fd);
  if (fsz < sizeof(t_dldi_header) || fsz > PICO_MAX_DLDI_SIZE) {
    f_close(&fd);
    return fallback_dldi;
  }

  memset32((void *)PICO_DLDI_ADDR, 0, PICO_MAX_DLDI_SIZE);
  UINT rdbytes = 0;
  bool ok = (f_read(&fd, (void *)PICO_DLDI_ADDR, (UINT)fsz, &rdbytes) == FR_OK) &&
            (rdbytes == (UINT)fsz);
  f_close(&fd);
  if (!ok)
    return fallback_dldi;

  const t_dldi_header *h = (const t_dldi_header *)PICO_DLDI_ADDR;
  if (h->magic != 0xBF8DA5ED ||
      h->signature[0] != 0x69684320 || h->signature[1] != 0x006d6873 ||
      h->version != 0x01 || h->req_size > 14)
    return fallback_dldi;

  return (const void *)PICO_DLDI_ADDR;
}

unsigned load_pico_nds(const char *filename, const void *dldi_driver) {
  FIL fd9, fd7;
  if (f_open(&fd9, PICO_LOADER9_PATH, FA_READ) != FR_OK)
    return ERR_FILE_ACCESS;
  if (f_open(&fd7, PICO_LOADER7_PATH, FA_READ) != FR_OK) {
    f_close(&fd9);
    return ERR_FILE_ACCESS;
  }
  if (f_size(&fd9) == 0 || f_size(&fd9) > PICO_MAX_BIN_SIZE ||
      f_size(&fd7) < sizeof(t_pload_header7) || f_size(&fd7) > PICO_MAX_BIN_SIZE) {
    f_close(&fd9);
    f_close(&fd7);
    return ERR_NDS_TOO_BIG;
  }

  REG_NDS_DISPCNT = 0;
  REG_NDS_DISPCNT_B = 0;
  REG_NDS_VRAMCNT_ABCD = 0x80808080;

  bool ok = stream_file_to_vram(&fd9, PICO_LOADER9_ADDR) &&
            stream_file_to_vram(&fd7, PICO_LOADER7_ADDR);
  f_close(&fd9);
  f_close(&fd7);
  if (!ok)
    return ERR_FILE_ACCESS;

  // Prefer external DLDI from /.superfw/scsd.dldi; fall back to built-in DLDI.
  const void *pico_dldi = load_external_dldi(dldi_driver);

  // Ensure NDS saves directory exists.
  f_mkdir(NDS_SAVES_DIR);

  t_pload_header7 hdr;
  memcpy32(&hdr, (const void *)PICO_LOADER7_ADDR, sizeof(hdr));
  hdr.dldiDriver = (void *)pico_dldi;
  hdr.bootDrive = PLOAD_BOOT_DRIVE_DLDI;
  memset(&hdr.loadParams, 0, sizeof(hdr.loadParams));
  strbcpy(hdr.loadParams.romPath, filename, sizeof(hdr.loadParams.romPath));
  const char *base = file_basename(filename);
  if (strlen(NDS_SAVES_DIR "/") + strlen(base) + 5 < sizeof(hdr.loadParams.savePath)) {
    strcpy(hdr.loadParams.savePath, NDS_SAVES_DIR "/");
    strcat(hdr.loadParams.savePath, base);
    replace_extension(hdr.loadParams.savePath, ".sav");
  }
  if (hdr.apiVersion >= 2)
    memset(&hdr.v2, 0, sizeof(hdr.v2));
  if (hdr.apiVersion >= 3)
    hdr.v3.cheats = NULL;
  memcpy32((void *)PICO_LOADER7_ADDR, &hdr, sizeof(hdr));

  // Clear stale ARM7 entry address in the NDS header before launching Pico Loader.
  *(volatile uint32_t *)NDS_ARM7_ENTRY_ADDR = 0;
  return 0;
}

