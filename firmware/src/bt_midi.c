/* SPDX-License-Identifier: GPL-3.0-only */
/* GLO > BT (FELUCCA_BLE): the app's side of BX, the BLE-MIDI central (ble/bx.h), so a BLE-MIDI controller (an EWI: the
 * ENO M2's "ENO-MIDI") plays the FM-1 without a computer. Its MIDI goes into the USB-MIDI ring (usb.c midi_in_event),
 * so EWI, EWICC, IN CH and the rest apply to it as to USB's.
 *   BT     OFF / ON / NEW. Always OFF at power-on (not kept): ON is a choice made each time, so a radio start-up that
 *          went wrong can never stop the FM-1 starting. ON scans and connects to the device used last (LAST, kept
 *          until power-off), else to the first BLE-MIDI device heard; NEW forgets LAST.
 *   STATE  NO BX (BX not installed, or of another build: tools/bx_install.py), 2CORE (the second core runs: the radio
 *          and two cores together crashed on FM-1s whose supplies were not set as stock's, fm1-dock cpu1.c; switch
 *          MENU > SYS > 2ND CORE OFF and restart), NOCAL (no stored radio calibration: never started), HELD (this
 *          boot follows a failed one), SCAN, CONN, READY, PAIR (the device asks for pairing, which BX does not do).
 * BX is only called through its header at BX_XIP, once its magic, ABI, size, CRC and build hold (bt_bx). Nothing of
 * BX runs before BT is first switched ON; from then until power-off its two interrupts are attached. */
#include "ble/bx.h"
#include "fm1_power.h"

#ifndef FELUCCA_BUILD_ID
#define FELUCCA_BUILD_ID 0u
#endif
enum { BT_NOBX = BX_S_N, BT_2CORE, BT_POWER, BT_ST_N };
_Static_assert(BT_ST_N == 10, "ui_synth.c N_BTST");
/* bt_mode (ui_synth.c): GLO > BT, BX_OFF / BX_ON / BX_NEW (never kept) */
static uint8_t bt_started;                      /* BX's init ran this boot (its vectors attached) */
static uint8_t bt_kept[BX_KEPT];                /* LAST, until power-off */
static const bx_api_t *bt_api;                  /* BX once checked, else 0 */
static uint32_t bt_power_err;                   /* fm1_power_stock's read-back (FM1_PWR_*): the radio never started */

static uint32_t bt_crc(const uint8_t *p, uint32_t n)   /* zlib's CRC-32 (storage.c's) */
{
    return st_crc32(p, n);
}

static uint8_t bt_checked;                      /* BX's header checked (again after an install: bt_recheck) */
static void bt_recheck(void)
{
    if (!bt_started)
        bt_checked = 0, bt_api = 0;
}
static const bx_api_t *bt_bx(void)              /* BX's header, checked once -> 0 none or not this build's */
{
    const bx_api_t *h = (const bx_api_t *)BX_XIP;
    if (bt_checked)
        return bt_api;
    bt_checked = 1;
    if (!flash_ok || h->magic != BX_MAGIC || h->abi != BX_ABI || h->build != FELUCCA_BUILD_ID ||
        h->size < sizeof *h || h->size > BX_SIZE ||
        bt_crc((const uint8_t *)BX_XIP + 16u, h->size - 16u) != h->crc)
        return 0;
    bt_api = h;
    return bt_api;
}

static int bt_flash_read(uint32_t off, void *dst, uint32_t n) { return st_read(off, dst, n); }
static int bt_midi_in(uint32_t pkt)             /* TIMER5 (BX's poll): as a USB packet */
{
    if (mi_w - mi_r >= MQ)
        return 0;
    midi_in_event(pkt);
    return 1;
}
static const bx_host_t bt_host = {bt_flash_read, bt_midi_in, &fm1_ms};

static uint32_t bt_state(void)
{
    if (!bt_mode)
        return BX_S_OFF;
    if (!bt_bx())
        return BT_NOBX;
    if (!bt_started)
        return bt_power_err ? BT_POWER : BT_2CORE;
    return bt_api->state();
}

static void bt_set(uint32_t mode)               /* the main loop (the knob) */
{
    bt_mode = (uint8_t)(mode <= BX_NEW ? mode : BX_OFF);
    if (!bt_bx())
        return;
    if (!bt_started) {
        if (!bt_mode)
            return;
#if FELUCCA_CPU1
        if (cpu1_state == CPU1_OK)
            return;                             /* (2CORE: never with the second core running) */
#endif
        if (bt_power_err)
            return;                             /* (POWER: the supply set-up did not read back; until power-off) */
        fm1_irq_off();
        bt_power_err = fm1_power_stock();       /* the radio's supplies as M-VAVE's firmware sets them (fm1_power.h): without
                                                 * them BX's scan ran on an FM-1 and received nothing. Here, not at boot: a
                                                 * fault in it can only follow BT ON, which is OFF at every power-on */
        fm1_irq_on();
        if (bt_power_err)
            return;
        fm1_guard_pc_to(BX_XIP + BX_SIZE - 1u); /* BX runs from XIP above _etext: the PC limit set at boot (fm1_guard.h,
                                                 * the app's code only) trapped its first instruction (FELUCCA CRASH vec 1,
                                                 * DBG 0x1000, PC in BX). Until power-off: the second core never resets
                                                 * the guard with BT on (2CORE above) */
        fm1_guard_unlock_top();                 /* BX attaches its two vectors: the write limit over the vector table
                                                 * (fm1_guard.h, locked at boot) faulted fm1-dock's HX (dock.c ble_start) */
        bt_api->init(&bt_host, bt_kept, bootguard.failed);
        fm1_guard_lock_top();                   /* (bx_init masks the interrupts around the attach itself) */
        bt_started = 1;
    }
    bt_api->set(bt_mode);
    if (bt_mode == BX_NEW)
        bt_mode = BX_ON;
}

static void bt_main(void)                       /* the main loop */
{
    if (!bt_started)
        return;
    bt_api->main();
    (void)bt_api->kept(bt_kept);                /* (LAST until power-off: not saved) */
}

static void bt_poll(void)                       /* TIMER5, 2 kHz */
{
    if (bt_started)
        bt_api->poll();
}

static int bt_flash_busy(void)                  /* BX's flash may not be written now (bx_install: BX_BEGIN) */
{
    return bt_started;
}
