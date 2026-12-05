/* SPDX-License-Identifier: GPL-3.0-only */
/* BX: Clipper's BLE-MIDI central (FELUCCA_BLE), a unit of its own at a fixed place in the flash (FL_BX, 0xEA000, in
 * the plain window), after fm1-dock's HX (firmware/src/ble/hx.c there). The stack is Optimist's (w0ts/optimist,
 * firmware/src/ble/, GPL-3.0-only OR MPL-2.0) at BLE_CENTRAL level 3: scan, connect out, GATT client, BLE-MIDI in; no
 * pairing. It does not fit the app slot, so it is linked with the app (one ELF, one build) but placed apart, and
 * installed apart (the editor's BX_* SysEx, tools/bx_install.py).
 *
 * The app (bt_midi.c) calls BX only through the header at BX_XIP, and only when its magic, ABI, size, CRC and build
 * all hold: a BX of another build has other RAM addresses and is never called. BX calls the app's code directly
 * (the same build), never the other way but through the header.
 *
 *   init(host, kept, failed)  once, the first time BT is switched ON (never at boot), interrupts on: BX's .data, the
 *                             radio's stored trims (stock's VM, read only), the two BLE vectors (masked). failed: this
 *                             boot follows a failed one: the radio is never started (BX_S_HELD).
 *   set(mode)                 the main loop: BX_OFF; BX_ON scans and connects to LAST (kept), else to the first
 *                             BLE-MIDI device heard; BX_NEW forgets LAST and takes the first one heard
 *   main()                    the main loop: the scan reports, the connection's steps
 *   poll()                    TIMER5, 2 kHz: BLE-MIDI in -> host->midi_in
 *   state()                   BX_S_*
 *   name(buf)                 the device connected or being connected to (empty: none)
 *   kept(rec)                 -> 1 when rec (LAST, kept with the settings by the app) changed and should be saved
 *   stop()                    before the flash under BX is written: the link and the interrupts off for good
 */
#ifndef BX_H
#define BX_H
#include <stdint.h>

#define BX_MAGIC 0x31584243u                    /* "CBX1" */
#define BX_ABI 1u
#define BX_AT 0xEA000u                          /* flash (fm1_flash_map.h FL_BX_LO) */
#define BX_SIZE 0xF000u                         /* (to FL_BX_HI) */
#define BX_XIP (0x02000000u + BX_AT - 0x4000u)
#define BX_KEPT 16u                             /* LAST: [0..5] address, [6] random, [7] BX_KEPT_MARK, [8..15] 0 */
#define BX_KEPT_MARK 0xB5u
#define BX_NAME 17u                             /* (Optimist's BLE_NAME_MAX + 1) */
#ifndef BX_IRQ_PRIO
#define BX_IRQ_PRIO 2u                          /* the two BLE interrupts below the audio (3) and TIMER5 (4): stock's and Optimist's (ble_hw_wl82.c); 5 (fm1-dock's) on 2026-12-04 received nothing */
#endif

enum { BX_OFF = 0, BX_ON = 1, BX_NEW = 2 };
enum {
    BX_S_OFF = 0,                               /* BT OFF */
    BX_S_NOCAL = 1,                             /* (unused since BX measures the radio's calibration itself; kept for the ABI) */
    BX_S_HELD = 2,                              /* ON, this boot follows a failed one: not started */
    BX_S_SCAN = 3,                              /* looking for a BLE-MIDI device */
    BX_S_CONN = 4,                              /* connecting, finding its MIDI characteristic */
    BX_S_READY = 5,                             /* its MIDI comes in */
    BX_S_FAIL = 6,                              /* it asks for pairing (level 3 does not pair): BX_NEW, or another */
    BX_S_N = 7
};

typedef struct {
    int (*flash_read)(uint32_t off, void *dst, uint32_t n);   /* SPI, as stored -> 0 ok */
    int (*midi_in)(uint32_t pkt);               /* TIMER5: a USB-MIDI event packet into the app's ring -> 1 taken */
    volatile uint32_t *ms;                      /* the app's millisecond counter */
} bx_host_t;

typedef struct {
    uint32_t magic, size, crc, abi;             /* crc: CRC-32 (zlib's) of the image from byte 16 to size */
    uint32_t build;                             /* FELUCCA_BUILD_ID of the build it came from (the app's own) */
    uint32_t (*init)(const bx_host_t *h, const uint8_t kept[BX_KEPT], uint32_t failed);
    void (*set)(uint32_t mode);
    void (*main)(void);
    void (*poll)(void);
    uint32_t (*state)(void);
    void (*name)(char buf[BX_NAME]);
    int (*kept)(uint8_t rec[BX_KEPT]);
    void (*stop)(void);
} bx_api_t;
#endif
