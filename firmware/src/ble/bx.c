/* SPDX-License-Identifier: GPL-3.0-only */
/* BX (bx.h): Optimist's BLE stack as fm1-base 03094bd carries it (ble_stack.c, ble_vm.c) as a BLE-MIDI central, and the glue around it,
 * after fm1-dock's hx.c (the unit, its header, the rings) and Optimist's io/midi/midi_ble.c, ble_devices.c and
 * ble_connect.c (the scan, connecting out), cut down to what an EWI needs:
 *   ON    the radio started (once per boot, its calibration measured then, never on a boot after a failed one), the scan
 *         on: the BLE-MIDI devices heard go into Optimist's scan table. LAST (kept by the app with its settings) is
 *         connected to when heard; with no LAST, the first BLE-MIDI device heard, which becomes LAST once its MIDI
 *         comes in. A link not made in BX_TRY_MS, or lost, goes back to the scan; it is tried again when heard.
 *   NEW   LAST forgotten, then as ON.
 *   in    the stack decodes the peripheral's notifications, in the BLE interrupts, into USB-MIDI event packets (channel
 *         messages only): in_q until TIMER5 (poll) hands them to the app's MIDI ring, where seq.c plays them as USB's
 *         (EWI, EWICC). No timing: they play when they arrive. Nothing goes out.
 *   OFF   the link left (the notes it had on ended), the scan stopped; the radio stays up until power-off.
 * Level 3 (BLE_CENTRAL 3) does not pair: a peripheral that asks for it ends as BX_S_FAIL until OFF / NEW.
 * The FM-1 is never visible to others (no advertising while ON: the scan or the link has the radio). */
#define BLE_API static
#define BLE_CENTRAL 3
#define BLE_DEVICE_NAME "CLIPPER-"
#define FM1_IRQ_UNIT 1                          /* hal/fm1_irq.h: registers and attach only (the app has the rest) */
#ifndef RING_PUBLISH
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#endif
#include "bx.h"
#define BLE_HW_IRQ_PRIO BX_IRQ_PRIO             /* (ble_hw_wl82.c; bx.h: 2, below the audio) */
#ifndef BLE_DIAG
#define BLE_DIAG 0                              /* (ble_diag.h: the console's blell counters; Clipper has no blell) */
#endif
#include "ble_stack.c"
#include "ble_vm.c"

#ifndef FELUCCA_BUILD_ID
#define FELUCCA_BUILD_ID 0u
#endif
#define BMQ 64u
#define BX_TRY_MS 3000u                         /* initiating to a device heard: given up after this (it went away) */
#define BX_AGE_MS 1000u
static const bx_host_t *host;
static uint32_t in_q[BMQ];
static volatile uint32_t in_w, in_r;
static volatile uint8_t release, was_conn;
static uint8_t mode, up, rf_src, held_boot, kept_new, failed_pair, have_name;
static uint8_t held[16][16];                    /* the notes the peripheral has on: bit per note, per channel (TIMER5's) */
static uint8_t kept[BX_KEPT];
static uint8_t tgt[7];                          /* the device being connected to: address, random */
static char tgt_name[BX_NAME];
static uint32_t try_ms, age_ms;
static struct ble_scan_tab found;

/* ---- the stack's side (the BLE interrupts, or the main loop with them held) */
BLE_API void ble_app_state(void)
{
    uint8_t c = (uint8_t)ble_connected();
    if (was_conn && !c)
        release = 1;
    was_conn = c;
}
BLE_API int ble_app_midi_peek(uint32_t *pkt, uint32_t *t_ms)
{
    (void)pkt, (void)t_ms;
    return 0;                                   /* nothing goes out */
}
BLE_API void ble_app_midi_pop(void) {}
BLE_API void ble_app_midi_in(uint32_t pkt, uint16_t ts, uint16_t last_ts)
{
    uint32_t cin = pkt & 15u;
    (void)ts, (void)last_ts;
    if (!mode || cin < 8u || cin > 0xEu || in_w - in_r >= BMQ)
        return;                                 /* channel messages only */
    in_q[in_w % BMQ] = pkt;
    RING_PUBLISH();
    in_w++;
}

/* ---- TIMER5 */
static void note_seen(uint32_t pkt)
{
    uint32_t st = (pkt >> 8) & 0xF0u, ch = (pkt >> 8) & 15u, n = (pkt >> 16) & 0x7Fu;
    if (st == 0x90u && ((pkt >> 24) & 0x7Fu))
        held[ch][n >> 3] |= (uint8_t)(1u << (n & 7u));
    else if (st == 0x80u || st == 0x90u)
        held[ch][n >> 3] &= (uint8_t)~(1u << (n & 7u));
}
static void notes_end(void)                     /* a note-off for each note left on (the next tick if the ring is full) */
{
    uint32_t ch, n, left = 0;
    for (ch = 0; ch < 16u; ch++)
        for (n = 0; n < 128u; n++) {
            if (!(held[ch][n >> 3] & (1u << (n & 7u))))
                continue;
            if (host->midi_in(8u | (0x80u | ch) << 8 | n << 16))
                held[ch][n >> 3] &= (uint8_t)~(1u << (n & 7u));
            else
                left = 1;
        }
    if (!left)
        release = 0;
}
static void bx_poll(void)
{
    while (in_r != in_w) {
        RING_PUBLISH();
        if (!host->midi_in(in_q[in_r % BMQ]))
            return;                             /* the app's ring is full: the next tick */
        note_seen(in_q[in_r % BMQ]);
        RING_PUBLISH();
        in_r++;
    }
    if (release)
        notes_end();
}

/* ---- the main loop */
#if !BLE_HW_WL82                                /* (the host tests: the stand-in driver) */
static void fm1_ble_irqs_hold(int on) { (void)on; }
#endif

static int radio_start(void)                    /* the first ON -> 1 up */
{
    /* fm1-base's start-up (device/bt_own.c, 03094bd: the one that connected the ENO on this FM-1, 2026-12-04): fixed
     * 106 / 107 trims and the radio's own calibration measured at start-up (hal/fm1_rf_cal.h, fm1_rf_cal_on), not the
     * stored VM record: with the VM's, BX's VCO search ended at band 63 and the radio received nothing */
    static const struct ble_rf_trims own = {{0x0B, 0x0B}, {1, 7, 4, 7, 11, 1, 7}, {0}, {0}};
    uint8_t a[6], rnd;
    if (up)
        return 1;
    if (held_boot)
        return 0;
    rf_src = BLE_RF_FROM_VM;                    /* (the radio's own calibration: never NOCAL) */
    rnd = ble_hw_addr(a);                       /* (a random static address each boot: nobody connects to us) */
    ble_init(a, rnd);
#if BLE_HW_WL82
    fm1_rf_cal_on = 1;
    ble_hw_wl82_start(&own);
#else
    (void)own;
#endif
    up = 1;
    return 1;
}

static int same_addr(const uint8_t *a, const uint8_t *b)
{
    uint32_t i;
    for (i = 0; i < 6u; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void scan_on(void)                       /* the BLE interrupts held by the caller */
{
    ble_ll_scan(1);
    ble_enable(1);
}

static void try_connect(const struct ble_found *f)
{
    struct ble_peer p;
    uint32_t i;
    ble_zero((uint8_t *)&p, sizeof p);
    for (i = 0; i < 6u; i++)
        p.addr[i] = tgt[i] = f->addr[i];
    p.addr_rand = tgt[6] = f->addr_rand;
    for (i = 0; i < BX_NAME; i++)
        tgt_name[i] = f->name[i];
    have_name = 1;
    fm1_ble_irqs_hold(1);
    if (ble_central_connect(&p))
        try_ms = *host->ms;
    fm1_ble_irqs_hold(0);
}

static void bx_main(void)
{
    uint8_t pdu[40], idx[BLE_SCAN_N];
    uint16_t rssi;
    uint32_t k, n, now;
    uint8_t st;
    if (!up || !mode)
        return;
    now = *host->ms;
    for (k = 0; k < 16u && (n = ble_ll_scan_take(pdu, &rssi)) != 0; k++)
        ble_scan_add(&found, pdu, n, rssi, now);
    if (now - age_ms >= BX_AGE_MS) {
        age_ms = now;
        ble_scan_age(&found, now);
    }
    st = ble_central_state();
    if (st == BLE_CS_READY) {
        if (kept[7] != BX_KEPT_MARK || !same_addr(kept, tgt)) {   /* its MIDI came: it is LAST now */
            for (k = 0; k < 7u; k++)
                kept[k] = tgt[k];
            kept[7] = BX_KEPT_MARK;
            kept_new = 1;
        }
        return;
    }
    if (st != BLE_CS_IDLE) {                    /* connecting, or setting the link up */
        if (ble_ll_initiating() && now - try_ms > BX_TRY_MS) {
            fm1_ble_irqs_hold(1);
            ble_central_cancel();
            scan_on();
            fm1_ble_irqs_hold(0);
        }
        return;
    }
    if (ble_central_fail() == BLE_CF_NEED_PAIR) {
        failed_pair = 1;                        /* (level 3 does not pair: held until OFF / NEW) */
        return;
    }
    if (failed_pair)
        return;
    if (!ble_ll_scanning()) {
        fm1_ble_irqs_hold(1);
        scan_on();                              /* (a link ended, or an attempt was given up) */
        fm1_ble_irqs_hold(0);
        return;
    }
    n = ble_scan_list(&found, idx);
    for (k = 0; k < n; k++) {
        const struct ble_found *f = &found.e[idx[k]];
        if (kept[7] == BX_KEPT_MARK ? same_addr(f->addr, kept) : 1) {
            try_connect(f);                     /* LAST when heard; with none, the first BLE-MIDI device in the list */
            return;
        }
    }
}

static void bx_set(uint32_t want)
{
    if (want == BX_NEW) {
        kept[7] = 0;
        kept_new = 1;
        want = BX_ON;
    }
    want = want ? 1u : 0u;
    failed_pair = 0;
    if (want == mode)
        return;
    mode = (uint8_t)want;
    if (mode && !radio_start())
        return;                                 /* no trims, or a boot after a failed one: only the setting */
    if (!up)
        return;
    fm1_ble_irqs_hold(1);
    if (mode) {
        ble_scan_clear(&found);
        scan_on();
    } else {
        ble_central_cancel();
        ble_ll_scan(0);
        ble_enable(0);
        release = 1;
        have_name = 0;
    }
    fm1_ble_irqs_hold(0);
}

static uint32_t bx_state(void)
{
    uint8_t st;
    if (!mode)
        return BX_S_OFF;
    if (!up)
        return held_boot ? BX_S_HELD : BX_S_NOCAL;
    if (failed_pair)
        return BX_S_FAIL;
    st = ble_central_state();
    return st == BLE_CS_READY ? BX_S_READY : st != BLE_CS_IDLE ? BX_S_CONN : BX_S_SCAN;
}

static void bx_name(char buf[BX_NAME])
{
    uint32_t i;
    for (i = 0; i < BX_NAME; i++)
        buf[i] = have_name && mode ? tgt_name[i] : 0;
    buf[BX_NAME - 1u] = 0;
}

static int bx_kept(uint8_t rec[BX_KEPT])
{
    uint32_t i;
    if (!kept_new)
        return 0;
    kept_new = 0;
    for (i = 0; i < BX_KEPT; i++)
        rec[i] = kept[i];
    return 1;
}

static void bx_stop(void)                       /* before flash under BX is written: nothing of BX runs after it */
{
    fm1_ble_irqs_hold(1);
    mode = 0;
}

#if BLE_HW_WL82
extern uint32_t _bx_data_start[], _bx_data_end[], _bx_data_load[];
#define BX_SECTION __attribute__((section(".bx_head"), used))
#else
#define BX_SECTION                              /* (the host tests) */
#endif
static uint32_t bx_init(const bx_host_t *h, const uint8_t rec[BX_KEPT], uint32_t failed)
{
    uint32_t i;
#if BLE_HW_WL82
    uint32_t *d = _bx_data_start;
    const uint32_t *s = _bx_data_load;
    while (d < _bx_data_end)                    /* BX's .data: the app's start-up copies only its own */
        *d++ = *s++;
#endif
    host = h;
    for (i = 0; i < BX_KEPT; i++)
        kept[i] = rec[i];
    held_boot = (uint8_t)!ble_boot_radio(1, failed, 1);   /* (a boot after a failed one: the radio never starts) */
#if BLE_HW_WL82
    fm1_irq_off();
    ble_hw_wl82_attach();                       /* the two vectors, masked: no BLE / RF register written */
    fm1_irq_on();
#endif
    return BX_S_OFF;
}

BX_SECTION
const bx_api_t bx_head = {BX_MAGIC, 0, 0, BX_ABI, FELUCCA_BUILD_ID, bx_init, bx_set, bx_main, bx_poll, bx_state,
                          bx_name, bx_kept, bx_stop};
