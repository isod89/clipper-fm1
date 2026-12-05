/* SPDX-License-Identifier: GPL-3.0-only */
/* FM-1 power HAL: the rest of M-VAVE's own power setup (beyond VDC14 / SYSVDD, fm1_sys.h fm1_supplies_stock), which
 * the radio needs (FELUCCA_BLE: bt_midi.c, before BX first starts the radio).
 *
 * The boot loaders leave the 1.3 V rail on its linear regulator (P3_ANA_CON0 bit 2 LDO13_EN) with the DC-DC
 * (bit 3 DCDC13_EN) off and the radio's DC-DC unconfigured (P3_ANA_CON7 / CON8 0) and its 1.2 V regulator manual
 * (P3_WLDO12_AUTO 0). M-VAVE's firmware (V15, __hw_power_init) moves the rail onto the DC-DC and sets those. The P33
 * keeps them across a warm reset and loses them at power-off, so a radio that works after stock ran fails after a
 * power cycle. Seen elsewhere: radio calibration hanging on the regulator (typhoon_fm1 notes/01-bluetooth-start-power.md),
 * a WiFi scan hearing next to nothing (felucca-bsp chip/fm1_sys.h fm1_power_stock, a449b48); here (2026-12-04, BX's
 * first hardware run, no power setup): the scan ran but received nothing.
 *
 * Register values and order as felucca-bsp's fm1_power_stock (the SDK's: the regulator on, 1 ms, the DC-DC on, 1 ms,
 * the regulator off, 1 ms; then the tuning), the SDK's asm/p33.h names. Not taken: the sleep path's settings and
 * stock's low-voltage detector. Call with interrupts off (as every P33 access, fm1_sys.h), core 1 not running.
 * -> 0 when the read-back is right, else FM1_PWR_* bits; a P33 transfer that times out stops it there. */
#pragma once
#include <stdint.h>
#include "fm1_sys.h"
#include "fm1_time.h"

#define FM1_P3_ANA_CON0 0x00u                   /* bit 2 LDO13_EN, bit 3 DCDC13_EN, bit 7 RC_250k_EN */
#define FM1_P3_ANA_CON1 0x01u
#define FM1_P3_ANA_CON2 0x02u                   /* bit 6 VDDOK_DIS */
#define FM1_P3_ANA_CON5 0x05u                   /* [3:0] VDDIOM, [5:4] VDDIOW, [7:6] VDDIO drive */
#define FM1_P3_ANA_CON7 0x07u                   /* the radio's DC-DC: bias, duty, oscillator */
#define FM1_P3_ANA_CON8 0x08u                   /* ... V2I, current sense, comparator, zero, ramp */
#define FM1_P3_ANA_KEEP 0x16u
#define FM1_P3_WLDO12_AUTO 0x74u                /* the radio's 1.2 V regulator */

#define FM1_PWR_TIMEOUT 1u
#define FM1_PWR_MODE 2u                         /* the rail not on the DC-DC with the regulator off */
#define FM1_PWR_TUNE 4u                         /* CON7 / CON8 / WLDO12_AUTO not as written */

static uint32_t fm1_power_stock(void)
{
    uint32_t t0 = fm1_p33_timeouts, err = 0;
    if (!(fm1_p33_read(FM1_P3_ANA_CON0) & 0x08u)) {
        fm1_p33_or(FM1_P3_ANA_CON0, 0x04u);             /* the regulator on (it is) */
        fm1_delay_us(1000);
        fm1_p33_or(FM1_P3_ANA_CON0, 0x08u);             /* the DC-DC on beside it */
        fm1_delay_us(1000);
        if (fm1_p33_timeouts != t0)
            return FM1_PWR_TIMEOUT;                     /* (the regulator stays on: never the rail off) */
        fm1_p33_and(FM1_P3_ANA_CON0, (uint8_t)~0x04u);  /* then the regulator off: the rail never drops */
        fm1_delay_us(1000);
    }
    if (fm1_p33_timeouts != t0)
        return FM1_PWR_TIMEOUT;
    fm1_p33_write(FM1_P3_ANA_CON1, 0x20u);
    fm1_p33_write(FM1_P3_ANA_CON7, 0xA5u);
    fm1_p33_write(FM1_P3_ANA_CON8, 0x96u);
    fm1_p33_write(FM1_P3_ANA_CON5, (uint8_t)((fm1_p33_read(FM1_P3_ANA_CON5) & 0xC0u) | 4u));   /* VDDIOM 4 (3.2 V) */
    fm1_p33_or(FM1_P3_ANA_CON0, 0x80u);
    fm1_p33_and(FM1_P3_ANA_KEEP, 0xC0u);
    fm1_p33_or(FM1_P3_ANA_CON2, 0x40u);
    fm1_p33_write(FM1_P3_WLDO12_AUTO, 0xC0u);
    if ((fm1_p33_read(FM1_P3_ANA_CON0) & 0x0Cu) != 0x08u)
        err |= FM1_PWR_MODE;
    if (fm1_p33_read(FM1_P3_ANA_CON7) != 0xA5u || fm1_p33_read(FM1_P3_ANA_CON8) != 0x96u ||
        fm1_p33_read(FM1_P3_WLDO12_AUTO) != 0xC0u)
        err |= FM1_PWR_TUNE;
    if (fm1_p33_timeouts != t0)
        err |= FM1_PWR_TIMEOUT;
    return err;
}
