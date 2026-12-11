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

#define GBA_SCREEN_WIDTH    240
#define GBA_SCREEN_HEIGHT   160

#define NDS_SCREEN_WIDTH    256
#define NDS_SCREEN_HEIGHT   192

#if defined(SUPPORT_GBA) && defined(SUPPORT_NDS)
  extern bool isgba;
  #define SCREEN_WIDTH      (isgba ? GBA_SCREEN_WIDTH : NDS_SCREEN_WIDTH)
  #define SCREEN_HEIGHT     (isgba ? GBA_SCREEN_HEIGHT : NDS_SCREEN_HEIGHT)
#elif defined(SUPPORT_NDS)
  #define SCREEN_WIDTH      NDS_SCREEN_WIDTH
  #define SCREEN_HEIGHT     NDS_SCREEN_HEIGHT
#else
  #define SCREEN_WIDTH      GBA_SCREEN_WIDTH
  #define SCREEN_HEIGHT     GBA_SCREEN_HEIGHT
#endif

#define KEY_BUTTA        0x0001
#define KEY_BUTTB        0x0002
#define KEY_BUTTSEL      0x0004
#define KEY_BUTTSTA      0x0008
#define KEY_BUTTRIGHT    0x0010
#define KEY_BUTTLEFT     0x0020
#define KEY_BUTTUP       0x0040
#define KEY_BUTTDOWN     0x0080
#define KEY_BUTTR        0x0100
#define KEY_BUTTL        0x0200

#define DISPSTAT_VBLANK      0x0001
#define DISPSTAT_HBLANK      0x0002
#define DISPSTAT_VBLANK_IRQ  0x0008

#define DMA_ENABLE       0x8000
#define DMA_TRANSFER32   0x0400
#define DMA_DST_INC      0x0000
#define DMA_DST_DEC      0x0020
#define DMA_DST_FIXED    0x0040
#define DMA_SRC_INC      0x0000
#define DMA_SRC_DEC      0x0080
#define DMA_SRC_FIXED    0x0100

#define REG_IE           (*((volatile uint16_t *) 0x04000200))
#define REG_IF           (*((volatile uint16_t *) 0x04000202))
#define REG_IME          (*((volatile uint16_t *) 0x04000208))
#define REG_WAITCNT      (*((volatile uint16_t *) 0x04000204))
#define REG_EXMEMCNT     (*((volatile uint16_t *) 0x04000204))   // NDS ARM9

// Memory timings used by the firmware. WS0 (0x08000000) must remain slow
// (4/2) for SDRAM, WS1 (0x0A000000) is fast (2/1) for the SD interface.
// The FAST variants speed up WS0 to 2/1, only usable while NOR is mapped.
#define WAITCNT_DEFAULT  0x40C0   // Prefetch, WS0 4/2, WS1 2/1
#define WAITCNT_FAST    0x40D8   // Prefetch, WS0 2/1, WS1 2/1
// On NDS the ROM timing bits (2-4) match the GBA WS0 bits, in 33MHz cycles.
// Slot-2 must remain mapped to the ARM9 (bit 7 clear).
#define EXMEMCNT_DEFAULT 0x0000   // SRAM 10, ROM 10/6 cycles (same as 4/2 GBA)
#define EXMEMCNT_FAST   0x0018   // SRAM 10, ROM  6/4 cycles (same as 2/1 GBA)
#define REG_NDS_IE       (*((volatile uint32_t *) 0x04000210))
#define REG_NDS_IF       (*((volatile uint32_t *) 0x04000214))
#define REG_MEMCTRL      (*((volatile uint16_t *) 0x04000800))
#define REG_SIOCNT       (*((volatile uint16_t *) 0x04000128))
#define REG_RCNT         (*((volatile uint16_t *) 0x04000134))
#define REG_SIODATA8     (*((volatile uint16_t *) 0x0400012A))

#define REG_DISPCNT      (*((volatile uint16_t *) 0x04000000))
#define REG_NDS_DISPCNT  (*((volatile uint32_t *) 0x04000000))
#define REG_NDS_DISPCNT_B (*((volatile uint32_t *) 0x04001000))
#define REG_NDS_POWERCNT (*((volatile uint16_t *) 0x04000304))
#define REG_NDS_VRAMCNT_A (*((volatile uint8_t *) 0x04000240))
#define REG_NDS_VRAMCNT_ABCD (*((volatile uint32_t *) 0x04000240))
#define REG_DISPSTAT     (*((volatile uint16_t *) 0x04000004))
#define REG_VCOUNT       (*((volatile uint16_t *) 0x04000006))
#define REG_BGxCNT(n)    (*((volatile uint16_t *)(0x04000008 + 2*(n))))
#define REG_BLDCNT       (*((volatile uint16_t *) 0x04000050))
#define REG_BLDALPHA     (*((volatile uint16_t *) 0x04000052))
#define REG_BLDY         (*((volatile uint16_t *) 0x04000054))
#define REG_BGxHOFS(n)   (*((volatile uint16_t *)(0x04000010 + 4*(n))))
#define REG_BGxVOFS(n)   (*((volatile uint16_t *)(0x04000012 + 4*(n))))
#define REG_BG2PA        (*((volatile uint16_t *) 0x04000020))
#define REG_BG2PB        (*((volatile uint16_t *) 0x04000022))
#define REG_BG2PC        (*((volatile uint16_t *) 0x04000024))
#define REG_BG2PD        (*((volatile uint16_t *) 0x04000026))
#define REG_WIN0H        (*((volatile uint16_t *) 0x04000040))
#define REG_WIN0V        (*((volatile uint16_t *) 0x04000044))
#define REG_WININ        (*((volatile uint16_t *) 0x04000048))
#define REG_WINOUT       (*((volatile uint16_t *) 0x0400004A))

#define REG_BG2X         (*((volatile uint32_t *) 0x04000028))
#define REG_BG2Y         (*((volatile uint32_t *) 0x0400002C))

#define REG_KEYINPUT     (*((volatile uint16_t *) 0x04000130))

#define DMA_SAD(n)       (*(((volatile uint32_t *)(0x040000B0) + (n) * 3)))
#define DMA_DAD(n)       (*(((volatile uint32_t *)(0x040000B4) + (n) * 3)))
#define DMA_CTL(n)       (*(((volatile uint32_t *)(0x040000B8) + (n) * 3)))

#define MEM_PALETTE_SIZE (1024)
#define MEM_PALETTE      (((volatile uint16_t *) 0x05000000))

#define MEM_VRAM_SIZE    (96*1024)
#define MEM_VRAM         (((volatile uint16_t *) 0x06000000))
#define MEM_VRAM_U8      (((volatile  uint8_t *) 0x06000000))
#define MEM_VRAM_OBJS    (((volatile  uint8_t *) 0x06014000))
#define MEM_VRAM_OBJS_NDS (((volatile uint8_t *) 0x06400000))
#define MEM_VRAM_BG3(n)  (((volatile uint16_t *)(0x06000000 + 38400*(n))))

#define MEM_OAM          (((volatile uint16_t *) 0x07000000))

// Not really a reg, but handle it like one
#define REG_IRQ_HANDLER_ADDR      (*((volatile uint32_t *) 0x03007FFC))
#define REG_NDS_USER_FLAGS        (*((volatile uint16_t *) 0x027FFCE4))

#define dup8(v)  ( (v) | ((v) << 8) )
#define dup16(v) ( (v) | ((v) << 16) )

void dma_memset16(volatile void *ptr, uint16_t value, uint16_t count);
void dma_memcpy16(volatile void *dst, const void *src, uint16_t count);
void dma_memcpy32(volatile void *dst, const void *src, uint16_t count);


