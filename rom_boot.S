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

@ Wrapper/Bootloader for firmware.ewram
@ Wraps the EWRAM payload around a ROM (linked at 0x08000000) and boots it by
@ copying the payload into the EWRAM and executing it from there.

@ The layout is as follows:
@
@ The EWRAM payload is copied at 0x027C0000 (abusing ewram mirrors!).
@ Assets are copied at 0x08E00000 (last 1MB of ROM/SDRAM), compressed
@ Built-in patch DB is copied at 0x08E50000, uncompressed.
@ No IWRAM is initialized (that is the ewram-payload responsibility).

@ Incorporates NDS support, which similarly boots firmware.ewram but using
@ the ARM9 CPU. The ARM7 is left behind waiting for instructions to boot an
@ NDS file. In this mode only basic NDS boot functionality is used.

#define GBA_SWIDTH    240
#define GBA_SHEIGHT   160
#define NDS_SWIDTH    256
#define NDS_SHEIGHT   192

#define NDS_WRAM_MIRROR  0x06000000     /* Temp WRAM storage area (using VRAM-D) */
#define BOOTMIRROR_ADDR  0x023FEC00     /* Bootloader relocation (NDS mode) */
#define BOOTMIRROR_ITCM  0x00000000     /* Bootloader relocation for the ARM9 */

/* Keep stacks below 0x023FFC80 (DS personal data) */
#define BOOTNDS_SP7_SVC  0x023FFC80     /* From 0x023FFC40 to 0x023FFC80 */
#define BOOTNDS_SP7_SYS  0x023FFC40     /* From 0x023FFC00 to 0x023FFC40 */
#define BOOTNDS_SP9_SVC  0x023FFC00     /* From 0x023FFBC0 to 0x023FFC00 */
#define BOOTNDS_SP9_IRQ  0x023FFBC0     /* From 0x023FFB80 to 0x023FFBC0 */
#define BOOTNDS_SP9_SYS  0x023FFB80     /* From 0x023FF800 to 0x023FFB80 */

#define FWPAYLOAD_ADDR   0x027C0000

#define NDS_HEADER_ADDR  0x027FFE00
#define WRAM_BOOTM_ADDR  0x03800000     /* WRAM were boot code is copied */
#define GAMEPAK_BASEADDR 0x08000000

#define ASSETS_ADDR      0x08E00000     @ Where assets (emu/menu) live (320KiB)
#define PATCH_DB_ADDR    0x08E50000     @ Where patch db lives (192KiB)
#define FONT_BASE_ADDR   0x08E80000     @ Unpacked font glyph database (1.5MiB)
#define SCRATCH_ADDR     0x08000000     @ Uses this temp area for font decompression

#define REG_IO_BASE      0x04000000
#define REG_DISPCNT      0x04000000
#define REG_VCOUNT       0x04000006
#define REG_BG2CNT       0x0400000C
#define REG_BG2PA        0x04000020
#define REG_BG2PB        0x04000022
#define REG_BG2PC        0x04000024
#define REG_BG2PD        0x04000026
#define REG_BG2X         0x04000028
#define REG_BG2Y         0x0400002C

#define REG_WRAMCNT      0x04000247
#define REG_EXMEMCNT     0x04000204
#define REG_IME          0x04000208
#define REG_DISPCNT_A    0x04000000
#define REG_DISPCNT_B    0x04001000
#define REG_POWERCNT     0x04000304
#define REG_VRAMCNT_ABCD 0x04000240
#define REG_SPICNT       0x040001C0
#define REG_SPIDATA      0x040001C2

#define REG_IPCSYNC      0x04000180
#define NDS_USER_FLAGS   0x027FFCE4     /* DS personal data flags (bit 3 = GBA bottom screen) */
#define BOOTMODE_SHARE   0x027FFE20     /* Scratch word to pass r12 (flash/SDRAM mode) to ARM9 */

#define ROUND_UP2(x, a) ( (((x) + (a) - 1) & (~(a - 1))) )

@ Waits on IPCSYNC and sleeps a few microseconds every time before checking.
#define WAIT_SYNC(value, wcnt)  \
  mov r4, $(value);             \
  mov r5, $(wcnt);              \
  bl wait_sync_fn

#define SET_SYNC(value)         \
  mov r1, $(value << 8);        \
  bl set_sync_fn


@ This is mainly to allow for easy ROM manipulation without having to worry
@ about mappings having custom handlers in IWRAM.

.section    .text, "ax"
.globl _start
.globl _main_end
.globl _end_bootloader
.globl assets_start
.globl assets_end
.globl patches_start
.globl patches_end
.cpu        arm7tdmi

.arm

_start:
  b entry_point

  @ Nintendo Logo Character Data
  .byte 0x24,0xFF,0xAE,0x51,0x69,0x9A,0xA2,0x21,0x3D,0x84,0x82,0x0A,0x84,0xE4,0x09,0xAD
  .byte 0x11,0x24,0x8B,0x98,0xC0,0x81,0x7F,0x21,0xA3,0x52,0xBE,0x19,0x93,0x09,0xCE,0x20
  .byte 0x10,0x46,0x4A,0x4A,0xF8,0x27,0x31,0xEC,0x58,0xC7,0xE8,0x33,0x82,0xE3,0xCE,0xBF
  .byte 0x85,0xF4,0xDF,0x94,0xCE,0x4B,0x09,0xC1,0x94,0x56,0x8A,0xC0,0x13,0x72,0xA7,0xFC
  .byte 0x9F,0x84,0x4D,0x73,0xA3,0xCA,0x9A,0x61,0x58,0x97,0xA3,0x27,0xFC,0x03,0x98,0x76
  .byte 0x23,0x1D,0xC7,0x61,0x03,0x04,0xAE,0x56,0xBF,0x38,0x84,0x00,0x40,0xA7,0x0E,0xFD
  .byte 0xFF,0x52,0xFE,0x03,0x6F,0x95,0x30,0xF1,0x97,0xFB,0xC0,0x85,0x60,0xD6,0x80,0x25
  .byte 0xA9,0x63,0xBE,0x03,0x01,0x4E,0x38,0xE2,0xF9,0xA2,0x34,0xFF,0xBB,0x3E,0x03,0x44
  .byte 0x78,0x00,0x90,0xCB,0x88,0x11,0x3A,0x94,0x65,0xC0,0x7C,0x63,0x87,0xF0,0x3C,0xAF
  .byte 0xD6,0x25,0xE4,0x8B,0x38,0x0A,0xAC,0x72,0x21,0xD4,0xF8,0x07

  @ Game Title (80000A0h): SUPERFW
  .byte   0x53,0x55,0x50,0x45,0x52,0x46,0x57,0x00,0x00,0x00,0x00,0x00

  @ Game Code (80000ACh)
  .byte   0x50,0x41,0x53,0x53

  @ Maker Code (80000B0h)
  .byte   0x44,0x44

  @ Fixed Value (80000B2h)
  .byte   0x96

  @ Main Unit Code (80000B3h)
  .byte   0x00

  @ Device Type (80000B4h)
  .byte   0x00

  @ Unused Data (7Byte) (80000B5h)
  .byte   0x00,0x00,0x00,0x00,0x00,0x00,0x00

  @ Software Version No (80000BCh)
  .byte   0x5F

  @ Complement Check (80000BDh)
  .byte   0x00

  @ Checksum (80000BEh)
  .byte   0x00,0x00

entry_point:
  b main                       @ Must be valid code (for passme...)
  .word VERSION_WORD           @ Version (as a 32 bit word)
  .word VERSION_SLUG_WORD      @ Commit ID as 32 bits
  .word 0                      @ 32 bit firmware file size (patched)
  .ascii FW_FLAVOUR; .balign 4 @ Device variant
  .ascii "WRLD"                @ Firmware variant (no variants atm.)
  .word 0                      @ Unused
  .word 0                      @ Unused
  .fill 16, 1, 0               @ 16 byte hash (patched)
  .asciz "SUPERFW~DAVIDGF"     @ Name/author

main:
  @ Basic GBA+NDS common HW initialization
  mov r1, $0x04000000
  strb r1, [r1, #0x208]        @ Disable interrupts!

  @ Copy the boot code to IWRAM so we can properly page flash and sdram as required.
  @ We copy 1KB first (since the mapping can be borked after that).
  @ On NDS it is copied to the ARM7-WRAM (on GBA we just abuse mirroring)
  @ Do not use pool loads in this first KiB!
  mov r0, $GAMEPAK_BASEADDR
  mov r1, $WRAM_BOOTM_ADDR
  mov r2, $(1024 / 4 / 4)
  1:
    ldmia r0!, {r4, r5, r6, r7}
    stmia r1!, {r4, r5, r6, r7}
    subs r2, $1
    bne 1b

  @ Resume execution at IWRAM, do the re-offset trick.
  mov r1, $(GAMEPAK_BASEADDR - WRAM_BOOTM_ADDR)
  sub pc, pc, r1
  nop

  @ When using bigger flashes, map the flash mirrored N times.
  #ifdef SUPERCHIS_IO
  mov r0, $0x0A000000
  mov r1, $0x5A
  orr r1, $0xA500
  mov r2, $8
  mov r3, $0x100
1:
    strh r1, [r0, #-2]
    strh r1, [r0, #-2]
    strh r3, [r0, #-2]
    subs r2, $1
    bne 1b
  #endif

  @ Figure out whether this payload is running on FW flash or on SDRAM.
  @ Place the mode (0x4 for flash or 0x5 for sdram) in r12
  mov r0, $GAMEPAK_BASEADDR
  mov r1, $(32 / 4 - 1)  @ Number of blocks to check
  mov r12, $0x4          @ Assume booting from flash
  ldmia r0, {r2-r5}

  1:
    add r0, $(4*1024*1024)   @ Use 4MiB blocks (compatible with bigger flash)
    ldmia r0, {r6-r9}        @ Compare the first 16 bytes of each block block.
    cmp   r2, r6
    cmpeq r3, r7
    cmpeq r4, r8
    cmpeq r5, r9
    movne r12, $0x5          @ Running from SDRAM, set flag.

    subs r1, $1
    bne 1b

  @ Unconditionally set the guessed mode, to ensure the map is not bonkers
  @ (like in the Flash case when WE=0, I suspect a CPLD bug)
  mov r0, $0x0A000000
  mov r1, $0x5A
  orr r1, $0xA500
  strh r1, [r0, #-2]
  strh r1, [r0, #-2]
  strh r12, [r0, #-2]
  strh r12, [r0, #-2]

  @ Now proceed to copy the full bootloader into IWRAM, not just the first KB.
  mov r0, $GAMEPAK_BASEADDR
  mov r1, $WRAM_BOOTM_ADDR
  mov r2, $(2048 / 4 / 4)     @ Fixed 3KB bootloader size.
  @ Skip the already copied 1024 bytes
  add r0, $1024
  add r1, $1024
  1:
    ldmia r0!, {r4, r5, r6, r7}
    stmia r1!, {r4, r5, r6, r7}
    subs r2, $1
    bne 1b

_main_end:

  @ Check if we are running on GBA or NDS, since the startup changes significantly.
  @ EWRAM (at 0x02000000) is 256KiB on GBA but 4MB on DS, (ab)use mirroring.
  @ Check if mem[0x02000000] == mem[0x02040000].
  mov r0, $0x02000000
  add r1, r0, $(256*1024)
  str r0, [r0]           @ these two positions should be the same in GBA
  str r1, [r1]           @ on NDS these are two different memory positions tho.

  ldr r0, [r0]
  ldr r1, [r1]
  cmp r0, r1
  bne nds_boot_detected  @ They are different, therefore we have an NDS device


  @ Initialize the GBA screen and display the logo while we boot/unpack

  @ Disable GBA screen for now
  mov r8, $REG_DISPCNT
  mov r3, $0x80
  strh r3, [r8]
  @ Clear the screen to zero (background color)
  mov r0, $0x8
  swi 0x10000
  @ Draw boot logo (GBA 240x160)
  ldr r1, =(0x06000000 + (GBA_SWIDTH-31*4)/2 + ((GBA_SHEIGHT-7*4)/2) * GBA_SWIDTH)
  mov r6, $GBA_SWIDTH
  bl draw_boot_logo

  @ Setup BG2 regs, ensure it has some sensible state
  mov r1, $0      @ Base block, palette mode, etc
  strh r1, [r8, #(REG_BG2CNT - REG_IO_BASE)]

  bl setup_bg2_regs

  @ Enable screen again. Bitmap 8bit mode
  ldr r1, =0x0404    // Mode 4, BG2 enabled
  strh r1, [r8]

  @ Unpack fonts, patch DB, emulator assets, and EWRAM firmware.
  bl unpack_all_assets

  @ Proceed to launch/boot the actual firmware!
  @ Reset to EWRAM using SoftReset
  mov r0, $0x04000000
  mov r1, $1
  strb r1, [r0, #-6]   @ Flag stored at 0x03007FFA
  swi 0x0              @ Reset to RAM

@ Shared asset & firmware unpacker (used by both GBA and NDS ARM9).
@ Expects r12 = boot source mode (0x4 flash, 0x5 SDRAM).
unpack_all_assets:
  push {lr}

  @ Uncompress/extract the font glyphs. This supports any size.
  ldr r0, =font_start
  #if defined(COMPRESS_FONTS)
    mov r2, $((font_end - font_start + 2047) / 2048)
    mov r1, $SCRATCH_ADDR
    bl sdram_copy                      @ Copy compressed fonts to scratch area.
    mov r0, $0x5
    bl set_sd_mode                     @ Map SDRAM so we can unpack it.
    mov r0, $SCRATCH_ADDR
    ldr r1, =FONT_BASE_ADDR
    bl apunpack16                      @ Unpack font assets
  #else
    mov r2, $(((font_end - font_start + 8191) / 8192) * 4)
    ldr r1, =FONT_BASE_ADDR
    bl sdram_copy                      @ Copy fonts directly (no unpacking)
  #endif

  @ Uncompress the patch database. The uncompressed payload must be < 256KiB!
  #if defined(COMPRESS_PATCHES)
    mov r0, r12
    bl set_sd_mode                     @ Switch to source map
    ldr r1, =patches_start
    mov r0, $0x02000000
    bl upkr_unpack                     @ Decompress to EWRAM
    add r4, r0, $3
    mov r0, $0x5
    bl set_sd_mode                     @ Switch to SDRAM map
    mov r0, $0x02000000
    ldr r1, =PATCH_DB_ADDR
    lsr r2, r4, $2                     @ Number of words to copy
    swi 0x0C0000                       @ Copy decompressed data to SDRAM
  #else
    ldr r0, =patches_start
    ldr r1, =PATCH_DB_ADDR
    mov r2, $((patches_end - patches_start + 2047) / 2048)
    bl sdram_copy                      @ Copy patches directly
  #endif

  @ Go ahead and copy assets to SDRAM locations.
  ldr r0, =assets_start
  mov r1, $ASSETS_ADDR
  mov r2, $((assets_end - assets_start + 2047) / 2048)
  bl sdram_copy

  @ Now we can proceed to unpack the firmware to EWRAM (sdram_copy already restored r12 mode)
  #if defined(COMPRESS_FIRMWARE)
    ldr r0, =FWPAYLOAD_ADDR
    ldr r1, =payload_ewram
    bl upkr_unpack
  #else
    ldr r0, =payload_ewram
    ldr r1, =FWPAYLOAD_ADDR
    mov r2, $(ROUND_UP2(((payload_ewram_end - payload_ewram) / 4), 256))
    swi 0x0C0000
  #endif

  pop {pc}

boot_logo:
  .byte 0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x22,0x22,0x22,0x22,0x22,0x20
  .byte 0x33,0x11,0x31,0x31,0x31,0x13,0x31,0x13,0x11,0x33,0x21,0x11,0x21,0x22,0x21,0x20
  .byte 0x31,0x33,0x31,0x31,0x31,0x31,0x31,0x33,0x13,0x13,0x21,0x22,0x21,0x22,0x21,0x20
  .byte 0x31,0x11,0x31,0x31,0x31,0x31,0x31,0x13,0x13,0x13,0x21,0x12,0x21,0x21,0x21,0x20
  .byte 0x33,0x31,0x31,0x31,0x31,0x13,0x31,0x33,0x11,0x33,0x21,0x22,0x21,0x21,0x21,0x20
  .byte 0x31,0x13,0x33,0x11,0x31,0x33,0x31,0x13,0x13,0x13,0x21,0x22,0x22,0x12,0x12,0x20
  .byte 0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x22,0x22,0x22,0x22,0x22,0x20
  .balign 4

boot_logo_pal:
  .hword 0xffff,0x7fff,0x0013,0x0000
  .balign 4

@ Shared 4x-scaled boot logo renderer.
@ r1 = top-left VRAM addr, r6 = row stride (240 or 256). Preserves r8, r12.
draw_boot_logo:
  push {r4-r9, lr}
  adr r0, boot_logo_pal
  mov r2, $0x05000000
  ldm r0, {r3-r4}
  stm r2, {r3-r4}

  adr r0, boot_logo
  add r7, r6, r6           @ 2 * stride
  add r8, r7, r6           @ 3 * stride
  add r9, r8, r6           @ 4 * stride
  sub r9, r9, $128         @ 4 * stride - 32*4
  mov r3, $7
1:
  mov r2, $16
2:
    ldrb r4, [r0], #1
    mov r5, r4, lsr #4
    bl draw_logo_px4
    and r5, r4, $0xF
    bl draw_logo_px4
    subs r2, $1
    bne 2b
  add r1, r1, r9
  subs r3, $1
  bne 1b
  pop {r4-r9, pc}

draw_logo_px4:
  orr r5, r5, lsl #8
  orr r5, r5, lsl #16
  str r5, [r1, r8]
  str r5, [r1, r7]
  str r5, [r1, r6]
  str r5, [r1], #4
  bx lr

@ Copies data from the SDRAM/Flash to the desired SDRAM address
@ Uses IWRAM as a buffer (2KiB chunks)
@ r0: source address
@ r1: dest address
@ r2: number of 2KiB blocks to copy
sdram_copy:
  @ Go ahead and copy assets to SDRAM locations. We use IWRAM as tmp buffer.
  mov r4, r1
  mov r5, r2
  mov r6, r0
  ldr r8, =0x03004000   @ Use offset 16KiB-18KiB
  mov r9, lr
  1:
    mov r0, r12
    bl set_sd_mode           @ Map source (FW/SDRAM)

    @ Copy 2KiB to IWRAM.
    mov r0, r6               @ Source addr
    mov r1, r8               @ Dest addr
    mov r2, $(2048 / 4)      @ Word count
    swi 0x0C0000
    add r6, $2048

    mov r0, $0x5
    bl set_sd_mode           @ Map SDRAM to copy data to.

    @ Copy 2KiB from IWRAM.
    mov r0, r8               @ Source addr
    mov r1, r4               @ Dest addr
    mov r2, $(2048 / 4)      @ Word count
    swi 0x0C0000
    add r4, $2048

    subs r5, $1
    bne 1b

  @ Map source again (FW/SDRAM)
  mov r0, r12
  bl set_sd_mode
  bx r9

@ Sets the Supercard map mode
@ r0: mode
set_sd_mode:
  mov r1, $0x0A000000
  ldr r2, =0xA55A
  strh r2, [r1, #-2]
  strh r2, [r1, #-2]
  strh r0, [r1, #-2]
  strh r0, [r1, #-2]
  bx lr


@ NDS boot codepath
nds_boot_detected:
  mov r0, $REG_IO_BASE
  mov r1, $0
  str r1, [r0, #(REG_IPCSYNC - REG_IO_BASE)]

  @ We do not use the stack in this codepath, except for the BIOS calls
  msr cpsr, #0x13          @ SVC Mode
  ldr r0, =(BOOTNDS_SP7_SVC)
  mov sp, r0
  msr cpsr, #0x1F          @ System Mode
  sub sp, r0, $(BOOTNDS_SP7_SVC - BOOTNDS_SP7_SYS)

  @ We are currently running on the ARM7 on ARM7-WRAM, prepare to enable ARM9.
  @ Copy the boot rom to main ram (only place where ARM9 can boot).
  mov r0, $GAMEPAK_BASEADDR
  ldr r1, =BOOTMIRROR_ADDR
  mov r2, $(((_end_bootloader - _start + 15) / 16) * 4)   @ Round it up to fit
  swi 0x0C0000

  @ Move ARM7 execution back to main RAM as well, since the payload will use WRAM.
  adr r0, arm7_bootaddr
  ldr r1, =(WRAM_BOOTM_ADDR - BOOTMIRROR_ADDR)
  sub r0, r0, r1
  bx r0

arm7_bootaddr:
  @ Save detected boot source mode (0x4 flash / 0x5 SDRAM) for ARM9
  @ and unblock ARM9 by writing arm9_bootaddr to 0x027FFE24 (BOOTMODE_SHARE + 4).
  ldr r4, =BOOTMODE_SHARE
  str r12, [r4]

  @ Turn on only the firmware-selected GBA screen backlight (bit 3 of NDS_USER_FLAGS:
  @ 0 = top screen -> PM 0x09, 1 = bottom screen -> PM 0x05) and turn off the other.
  ldr r0, =NDS_USER_FLAGS
  ldrh r0, [r0]
  tst r0, $0x08
  moveq r3, $0x09
  movne r3, $0x05
  bl arm7_set_pm_reg0

  adr r0, arm9_bootaddr
  str r0, [r4, #4]           @ 0x027FFE24: ARM9 boot address

  @ The arm9 should be up and running, we block here until we hear from it.
  @ Command 0x5: Launch loaded NDS binary (built-in fallback loader).
  @ Command 0x8: Switch hardware into GBA mode (via CustomHalt SWI 0x1F).
  @ Command 0x9: Launch Pico Loader ARM7 at *(uint32_t *)0x06000000.
  @ Command 0xA: Call ARM7 helper fn pointer at BOOTMODE_SHARE (0x027FFE20).
arm7_wait_cmd:
  mov r0, $4096              @ Slow wait, do not starve the ARM9
  swi 0x00030000
  mov r0, $REG_IO_BASE
  ldr r1, [r0, #(REG_IPCSYNC - REG_IO_BASE)]
  and r1, $0xF
  cmp r1, $0x5
  beq arm7_nds_launch
  cmp r1, $0x9
  beq arm7_pico_launch
  cmp r1, $0xA
  bne 1f
  ldr r0, [r4]               @ Load fn pointer from BOOTMODE_SHARE
  cmp r0, $0
  movne lr, pc
  bxne r0                    @ Callee preserves r4 (AAPCS)
  mov r0, $0
  str r0, [r4]               @ Clear slot to signal completion to ARM9
  b arm7_wait_cmd
1:
  cmp r1, $0x8
  bne arm7_wait_cmd

arm7_gba_launch:
  @ Acknowledge GBA mode switch so ARM9 can halt cleanly.
  @ ARM7 IRQs were disabled at boot; PM reg 0 is already set for the GBA screen.
  SET_SYNC(0x8)
  mov r0, $0x4000
  swi 0x00030000

  @ Wait for VCOUNT == 200 before entering GBA mode.
  mov r0, $REG_IO_BASE
1:
  ldrh r1, [r0, #(REG_VCOUNT - REG_IO_BASE)]
  cmp r1, $200
  bne 1b

  @ Switch into GBA hardware mode via CustomHalt(0x40)
  mov r2, $0x40
  swi 0x1F0000

arm7_pico_launch:
  @ Restore both backlights, ack ARM9, and jump to Pico Loader ARM7 entryPoint.
  mov r3, $0x0D              @ Sound amp + both backlights ON
  bl arm7_set_pm_reg0
  SET_SYNC(0x6)
  mov r0, $0x06000000
  ldr pc, [r0]

@ Write r3 to Power Management IC register 0 (PM_CONTROL) via SPI.
arm7_set_pm_reg0:
  mov r0, $REG_IO_BASE
  add r0, $(REG_SPICNT - REG_IO_BASE)
  mov r1, $0x8800
  orr r1, $0x0002            @ Enable SPI, PM device (0), 1MHz, hold CS
  mov r2, $0x00              @ Write PM register 0 (PM_CONTROL)
  mov r12, lr
  bl 1f
  bic r1, $0x0800            @ Release CS after data byte (0x8002)
  mov r2, r3
  mov lr, r12
1:
  strh r1, [r0]
  strh r2, [r0, #(REG_SPIDATA - REG_SPICNT)]
2:
  ldrh r2, [r0]
  tst r2, $0x80
  bne 2b
  bx lr

arm7_nds_launch:
  SET_SYNC(0x6)              @ Reply with flag 0x6

  WAIT_SYNC(0x7, 512)        @ Waits for ARM9 to be mostly ready to launch

  @ Get ready to launch binary. All WRAM was mapped back to ARM7 at this point.

  @ Check the NDS header, see if we need to copy data to WRAM
  ldr r0, =NDS_HEADER_ADDR
  ldr r1, [r0, #56]            @ Load addr
  lsr r2, r1, $24              @ Get top address byte
  cmp r2, $3                   @ Check if it's in WRAM
  bne 1f

    ldr r0, [r0, #60]            @ Load size
    ldr r2, =NDS_WRAM_MIRROR     @ ARM9 placed the data here!
    2:
      ldm r2!, {r3-r10}
      stm r1!, {r3-r10}          @ Copy the data into the final addr
      subs r0, $32
      bgt 2b
  1:

  @ Restore both backlights before booting NDS homebrew.
  mov r3, $0x0D
  bl arm7_set_pm_reg0

  @ We are ready with the setup, signal so
  SET_SYNC(0xF)              @ Reply we are ready.

  @ Final wait before reset. Make it a tight loop to avoid missing it.
  WAIT_SYNC(0xF, 4)

  @ Reset now!
  swi 0x0

@ Shared IPCSYNC write/wait helpers.
set_sync_fn:
  mov r0, $REG_IO_BASE
  str r1, [r0, #(REG_IPCSYNC - REG_IO_BASE)]
  bx lr

@ r4 = expected value, r5 = WaitByLoop count.
wait_sync_fn:
  mov r0, r5
  swi 0x00030000
  mov r0, $REG_IO_BASE
  ldr r1, [r0, #(REG_IPCSYNC - REG_IO_BASE)]
  and r1, $0xF
  cmp r1, r4
  bne wait_sync_fn
  bx lr


arm9_bootaddr:
  @ Here is where the arm9 execution begins! Running from main RAM.

  @ Disable interrupts and clear REG_IPCSYNC
  mov r1, $REG_IO_BASE
  mov r0, $0
  strb r0, [r1, #(REG_IME - REG_IO_BASE)]
  str  r0, [r1, #(REG_IPCSYNC - REG_IO_BASE)]

  @ Setup ITCM as 16KB memory at 0x0
  mov r0, $0x0A
  mcr p15, 0, r0, c9, c1, 1
  @ Point DTCM base to 0x03004000 (with DTCM disabled) so NDS9 BIOS IRQ
  @ vector [DTCM_base + 0x3FFC] resolves to 0x03007FFC, matching GBA!
  ldr r0, =0x03004000
  mcr 15, 0, r0, cr9, cr1, 0

  @ Disable MMU and DTCM, enable ITCM
  ldr r0, =0x00042070
  mcr 15, 0, r0, cr1, cr0, 0

  // Setup IRQ, SVC and System stack pointers
  // We use stack, and the passme setup is quite inconsistent.
  ldr r0, =(BOOTNDS_SP9_SVC)
  msr cpsr, #0x13          @ SVC Mode
  mov sp, r0
  msr cpsr, #0x12          @ IRQ Mode
  sub sp, r0, $(BOOTNDS_SP9_SVC - BOOTNDS_SP9_IRQ)
  msr cpsr, #0x1F          @ System Mode
  sub sp, r0, $(BOOTNDS_SP9_SVC - BOOTNDS_SP9_SYS)

  @ Copy and resume from ITCM
  ldr r0, =BOOTMIRROR_ADDR
  mov r1, $BOOTMIRROR_ITCM
  mov r2, $(((_end_bootloader - _start + 15) / 16) * 4)   @ Round it up to fit
  swi 0x0C0000

  adr r0, arm9_bootaddr_itcm
  #if BOOTMIRROR_ITCM == 0
  ldr r1, =BOOTMIRROR_ADDR
  #else
  ldr r1, =(BOOTMIRROR_ADDR - BOOTMIRROR_ITCM)
  #endif
  sub r0, r0, r1
  bx r0

arm9_bootaddr_itcm:
  mov r0, $REG_IO_BASE
  mov r1, $0
  add r3, r0, $0x200
  strb r1, [r3, #(REG_WRAMCNT - (REG_IO_BASE + 0x200))]   @ Map all shared-WRAM to ARM9
  strh r1, [r3, #(REG_EXMEMCNT - (REG_IO_BASE + 0x200))]  @ Map slot2 to ARM9
  add r2, r0, $(REG_DISPCNT_B - REG_IO_BASE)
  str  r1, [r2]            @ Disable screen B

  ldr r2, =NDS_USER_FLAGS  @ Select screen per NDS firmware GBA setting
  ldrh r2, [r2]
  tst r2, $0x08
  mov r1, $0x0003          @ Bottom screen
  orreq r1, $0x8000        @ Top screen (0x8003)
  add r2, r0, $0x300
  strh r1, [r2, #(REG_POWERCNT - (REG_IO_BASE + 0x300))]

  @ Enable LCD with the right bits/config to display the logo
  ldr r1, =0x00010405      @ Enable mode 5, enable BG2
  str r1, [r0, #(REG_DISPCNT_A - REG_IO_BASE)]

  @ Setup BG2 mode, 8-bit indexed color mode
  mov r1, $0x4000
  orr r1, $0x0080
  strh r1, [r0, #(REG_BG2CNT - REG_IO_BASE)]

  @ Enable VRAM-A (BG) and VRAM-D (LCDC), disable others
  ldr r1, =0x80000081
  str r1, [r3, #(REG_VRAMCNT_ABCD - (REG_IO_BASE + 0x200))]

  @ Setup bitmap offset regs
  bl setup_bg2_regs

  @ Init LCD logo with the logo on the selected screen, using 8 bit bitmap mode.
  mov r0, $0x06000000
  mov r1, $(NDS_SWIDTH * NDS_SHEIGHT)    @ Clear the first 48KB or so.
  mov r2, $0
  1:
    str r2, [r0], #4
    subs r1, $4
    bne 1b
  @ Draw boot logo (NDS 256x192)
  ldr r1, =(0x06000000 + (NDS_SWIDTH-31*4)/2 + ((NDS_SHEIGHT-7*4)/2) * NDS_SWIDTH)
  mov r6, $NDS_SWIDTH
  bl draw_boot_logo

  @ Retrieve boot source mode (flash vs SDRAM) saved by ARM7 and unpack all
  @ assets (fonts, patch DB, emulators) + EWRAM firmware.
  ldr r0, =BOOTMODE_SHARE
  ldr r12, [r0]
  bl unpack_all_assets

  @ NDS soft-reset to run EWRAM payload
  ldr r0, =FWPAYLOAD_ADDR
  ldr r1, =BOOTMODE_SHARE
  str r0, [r1, #4]           @ 0x027FFE24: ARM9 boot address
  swi 0x0                    @ Reset to RAM (ewram payload)


setup_bg2_regs:
  @ Setup bitmap offset regs (PA=0x100, PB=0, PC=0, PD=0x100, X=0, Y=0)
  mov r0, $REG_IO_BASE
  mov r1, $0x0100
  mov r2, $0x01000000
  mov r3, $0
  str r1, [r0, #(REG_BG2PA - REG_IO_BASE)]
  str r2, [r0, #(REG_BG2PC - REG_IO_BASE)]
  str r3, [r0, #(REG_BG2X  - REG_IO_BASE)]
  str r3, [r0, #(REG_BG2Y  - REG_IO_BASE)]
  bx lr

@ Include decompression routines only when compressed payloads are enabled.
#if defined(COMPRESS_FONTS)
#define _APPACK_HWORD_VERSION
#include "src/unpack.S"
#endif

#if defined(COMPRESS_PATCHES) || defined(COMPRESS_FIRMWARE)
#include "src/upkrunpack.S"
#endif

@ Place constants here.
.pool

_end_bootloader:

@ apack compressed assets!
payload_ewram:
  #if defined(COMPRESS_FIRMWARE)
    .incbin "firmware.ewram.gba.comp"
  #else
    .incbin "firmware.ewram.gba"
  #endif
  .balign 4
payload_ewram_end:

patches_start:
  #if defined(COMPRESS_PATCHES)
    .incbin "res/patches.db.comp"
  #else
    .incbin "res/patches.db"
  #endif
  .balign 4
patches_end:

font_start:
  #if defined(COMPRESS_FONTS)
    .incbin "res/fonts.pack.comp"
  #elif defined(FONTS_EXT)
    .incbin "res/fonts-ext.pack"
  #else
    .incbin "res/fonts.pack"
  #endif
  .balign 4
font_end:

assets_start:
  #ifdef BUNDLE_GBC_EMULATOR
  .ascii "GCEM"                                        @ GB/C emulator (GoombaColor)
  .word (goomba_emu_end - goomba_emu_start)            @ Payload size
  goomba_emu_start:
    .incbin "emu/jagoombacolor_v0.5.gba.comp"
  goomba_emu_end:
  .balign 4
  #endif

  #ifdef BUNDLE_OTHER_EMULATOR
  .ascii "PNES"
  .word (pocketnes_emu_end - pocketnes_emu_start)
  pocketnes_emu_start:
    .incbin "emu/pocketnes_20130701.gba.comp"
  pocketnes_emu_end:
  .balign 4

  .ascii "WASA"
  .word (wasabi_emu_end - wasabi_emu_start)
  wasabi_emu_start:
    .incbin "emu/wasabigba_v0.2.4.gba.comp"
  wasabi_emu_end:
  .balign 4

  .ascii "NGPG"
  .word (ngpgba_emu_end - ngpgba_emu_start)
  ngpgba_emu_start:
    .incbin "emu/NGPGBA_v0.5.7.gba.comp"
  ngpgba_emu_end:
  .balign 4

  .ascii "PCEA"
  .word (pceadv_emu_end - pceadv_emu_start)
  pceadv_emu_start:
    .incbin "emu/pceadvance-v7.5-scptch.gba.comp"
  pceadv_emu_end:
  .balign 4

  .ascii "SMSA"
  .word (smsadv_emu_end - smsadv_emu_start)
  smsadv_emu_start:
    .incbin "emu/smsadvance-v2.5-scptch.gba.comp"
  smsadv_emu_end:
  .balign 4
  #endif

  .word 0               @ End of asset list
  .word 0
assets_end:

#if defined(SUPPORT_NORGAMES)
  // We place a mirror copy of the DirSave payload so it can be used by NOR games.
  .org 0x00190000
  .incbin "directsave.payload"

  // The IGM trampoline handles IRQs and switches to SDRAM-IGM
  .org 0x00198000
  .incbin "ingame_trampoline.payload"
#endif


