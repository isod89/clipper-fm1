/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The FM-1 flash map at runtime and where the RAM driver may write (fm1_flash.h): plain macros, so a host test
 * can check the guards (tests/ble_guard_test.c) without the driver. */
#pragma once
#include <stdint.h>

#ifndef FELUCCA_BLE
#define FELUCCA_BLE 0                              /* (felucca.c) the BLE-MIDI central, ble/bx.h */
#endif
#define FL_DATA_LO      0x00097000u                /* Felucca main store */
#define FL_DATA_HI      0x000E0000u
#define FL_GLOB_LO      0x000FC000u                /* Felucca superblock / globals */
#define FL_GLOB_HI      0x000FF000u
#define FL_OTA_LO       0x000E0000u                /* M-UPGRADE loader staging, ota.c */
#define FL_OTA_HI       0x000E5000u
#define FL_FM6_LO       0x000E5000u                /* the FM6 patch bank (fm6_bank.c), A / B sectors; SLOOP 2.4 */
#define FL_FM6_HI       0x000E7000u
#define FL_USR4_LO      0x000E7000u                /* the user sample slot USR4 (eng_sample.c), 80 KiB; SLOOP 2.4 */
#define FL_USR4_HI      0x000FB000u                /* (0xFB000..0xFBFFF stays free) */
/* (BLE) stock's radio calibration: its "VM" at 0xE8000 (the RF records 106 107 108 187, read by the BLE stack,
 * ble/ble_vm.c), BTIF at 0xE9000, 0xE7000 the stack's other candidate. It is the FM-1's own and cannot be made
 * again: a FELUCCA_BLE build never erases or programs it (USR4 lies over it: not writable there) */
#define FL_TRIM_LO      0x000E7000u
#define FL_TRIM_HI      0x000EA000u
/* (BLE) the BLE-MIDI unit (ble/bx.h): its own place in the plain window, after the calibration */
#define FL_BX_LO        0x000EA000u
#define FL_BX_HI        0x000F9000u
/* [off, off + n) inside [lo, hi), without wrapping: off + n can overflow, and
 * the 1 MiB part ignores the high address bits, so a wrapped range lands low. */
#define FL_IN(off, n, lo, hi) ((uint32_t)(off) >= (lo) && (uint32_t)(off) <= (hi) && \
                               (uint32_t)(n) <= (hi) - (uint32_t)(off))
/* Felucca's own store (projects, user samples; settings; the FM6 bank) */
#if FELUCCA_BLE                                    /* (BLE) without USR4: it lies over the calibration and the unit */
#define FL_STORE_OK(off, n) (FL_IN(off, n, FL_DATA_LO, FL_DATA_HI) || FL_IN(off, n, FL_GLOB_LO, FL_GLOB_HI) || \
                             FL_IN(off, n, FL_FM6_LO, FL_FM6_HI))
#else
#define FL_STORE_OK(off, n) (FL_IN(off, n, FL_DATA_LO, FL_DATA_HI) || FL_IN(off, n, FL_GLOB_LO, FL_GLOB_HI) || \
                             FL_IN(off, n, FL_FM6_LO, FL_FM6_HI) || FL_IN(off, n, FL_USR4_LO, FL_USR4_HI))
#endif
/* Where the RAM driver may erase / program. The app build allows only its own
 * data regions; the update loader (firmware/loader) defines its own window. */
#ifndef FL_RANGE_OK
#if FELUCCA_BLE
#define FL_RANGE_OK(off, n) (FL_STORE_OK(off, n) || FL_IN(off, n, FL_OTA_LO, FL_OTA_HI) || FL_IN(off, n, FL_BX_LO, FL_BX_HI))
#else
#define FL_RANGE_OK(off, n) (FL_STORE_OK(off, n) || FL_IN(off, n, FL_OTA_LO, FL_OTA_HI))
#endif
#endif
typedef char fl_trim_apart[FL_TRIM_HI <= FL_BX_LO && FL_OTA_HI <= FL_TRIM_LO && FL_FM6_HI <= FL_TRIM_LO ? 1 : -1];
