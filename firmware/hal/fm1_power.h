/* SPDX-License-Identifier: GPL-3.0-only */
/* FM-1 power HAL: the rest of M-VAVE's own supply start-up (beyond VDC14 / SYSVDD, fm1_sys.h fm1_supplies_stock),
 * which the radio needs (FELUCCA_BLE: bt_midi.c, before BX first starts the radio).
 *
 * The boot loaders leave the 1.3 V rail on its linear regulator (P3_ANA_CON0 bit 2 LDO13_EN) with the DC-DC (bit 3
 * DCDC13_EN) off, the radio's DC-DC unconfigured (P3_ANA_CON7 / CON8 0) and the wireless I/O rail (P3_ANA_CON5 [5:4]
 * VDDIOW) low. The P33 keeps them across a warm reset and loses them at power-off. 2026-12-04, BX's first hardware
 * runs: with none of this the scan ran and received nothing; with felucca-bsp's set (CON5 [5:4] left 0, WLDO12_AUTO
 * 0xC0) it still received nothing, while Optimist 0.5, with the sequence below, connected to a Mac on the same unit.
 *
 * The sequence is Optimist's fm1_supply_stock (w0ts/optimist v0.5 hal/fm1_supply.h, GPL-3.0-only; from Melodee 1.3.6
 * hal/fm1_power.h, keremimo/melodee 7a51700, after the stock application FM-1_015 app_core 0x02004F90..0x0200509A;
 * the SDK p33.h names): LDO13 on, DCDC13 on, LDO13 off (100 us apart: the rail never drops), CON1 = 0x20
 * (MAIN_VDD_LOAD_EN), CON5 = 0x74 (VDDIO_HD_SEL 1, VDDIOW 3 = 3.2 V, VDDIOM 4 = 3.2 V), CON6 VD14_HD_SEL 1, CON7 = 0xA5
 * / CON8 = 0x96 (the BT DC-DC), CON9 SYSVDD_VOL_HD_SEL 1, then CON0 RC_250k_EN, P3_ANA_KEEP [5:0] cleared, CON2
 * VDDOK_DIS, P3_VLD_KEEP bit 5 cleared, and 1 ms to settle. VDC14 / SYSVDD are raised at boot already (main.c). Call
 * with interrupts off (as every P33 access, fm1_sys.h), core 1 not running.
 * -> 0 when the read-back is right, else FM1_PWR_* bits; a P33 transfer that times out stops it there. */
#pragma once
#include <stdint.h>
#include "fm1_sys.h"
#include "fm1_time.h"

#define FM1_P3_ANA_CON0 0x00u                   /* bit 2 LDO13_EN, bit 3 DCDC13_EN, bit 7 RC_250k_EN */
#define FM1_P3_ANA_CON5 0x05u                   /* [3:0] VDDIOM, [5:4] VDDIOW, [6] VDDIO_HD_SEL */
#define FM1_P3_ANA_CON7 0x07u                   /* the radio's DC-DC: bias, duty, oscillator */
#define FM1_P3_ANA_CON8 0x08u                   /* ... V2I, current sense, comparator, zero, ramp */

#define FM1_PWR_TIMEOUT 1u
#define FM1_PWR_MODE 2u                         /* the rail not on the DC-DC with the regulator off */
#define FM1_PWR_TUNE 4u                         /* CON5 / CON7 / CON8 not as written */

static void fm1_p33_rmw(uint32_t reg, uint8_t clr, uint8_t set)
{
    fm1_p33_write(reg, (uint8_t)((fm1_p33_read(reg) & ~clr) | set));
}

static uint32_t fm1_power_stock(void)
{
    static const struct { uint8_t reg, clr, set, wait; } STEP[] = {
        {0x00u, 0x00u, 0x04u, 1u}, {0x00u, 0x00u, 0x08u, 1u}, {0x00u, 0x04u, 0x00u, 1u},   /* LDO13 on, DCDC13 on, LDO13 off */
        {0x01u, 0xFFu, 0x20u, 0u}, {0x05u, 0xFFu, 0x74u, 0u}, {0x06u, 0x18u, 0x08u, 0u},
        {0x07u, 0xFFu, 0xA5u, 0u}, {0x08u, 0xFFu, 0x96u, 0u}, {0x09u, 0x00u, 0x10u, 0u},
        {0x00u, 0x00u, 0x80u, 0u}, {0x16u, 0x3Fu, 0x00u, 0u}, {0x02u, 0x00u, 0x40u, 0u}, {0x17u, 0x20u, 0x00u, 0u},
    };
    uint32_t i, t0 = fm1_p33_timeouts, err = 0;
    for (i = 0; i < sizeof STEP / sizeof STEP[0]; i++) {
        fm1_p33_rmw(STEP[i].reg, STEP[i].clr, STEP[i].set);
        if (STEP[i].wait)
            fm1_delay_us(100);
        if (fm1_p33_timeouts != t0)
            return FM1_PWR_TIMEOUT;                     /* (stop: no field written from a failed read) */
    }
    fm1_delay_us(1000);
    if ((fm1_p33_read(FM1_P3_ANA_CON0) & 0x0Cu) != 0x08u)
        err |= FM1_PWR_MODE;
    if (fm1_p33_read(FM1_P3_ANA_CON5) != 0x74u || fm1_p33_read(FM1_P3_ANA_CON7) != 0xA5u ||
        fm1_p33_read(FM1_P3_ANA_CON8) != 0x96u)
        err |= FM1_PWR_TUNE;
    if (fm1_p33_timeouts != t0)
        err |= FM1_PWR_TIMEOUT;
    return err;
}
