/* SPDX-License-Identifier: GPL-3.0-only */
/* Editor SysEx (FELUCCA_BLE): installing BX, the BLE-MIDI central (ble/bx.h, bt_midi.c), into its own flash, FL_BX
 * (0xEA000..0xF8FFF), from the build's build/bx.bin (tools/bx_install.py). Only there: the RAM driver's guard
 * (fm1_flash_map.h FL_RANGE_OK) allows FL_BX and never the radio's calibration below it.
 *   100 BX_BEGIN  size (3 x 7 bit)                -> rc: the sectors for size erased
 *   101 BX_WRITE  off (3 x 7 bit), pack7 data     -> off (3 x 7 bit), rc: 256 bytes at most, off a multiple of 256, in
 *                                                    order after BEGIN
 *   102 BX_END                                    -> rc: 0 the header and CRC hold for this build (BT can use it)
 * rc: 0 ok, 1 arguments, 2 erase, 3 program, 4 no BEGIN, 5 not a BX of this build, 6 BT was on this boot (BX's
 * interrupts are attached: power off and on first). */
#ifndef UI_SMALL
#define UI_SMALL
#endif
enum { ED_BX_BEGIN = 100, ED_BX_WRITE, ED_BX_END };
static uint32_t ed_bx_size;                        /* BEGIN's size; 0: none open */

UI_SMALL static uint32_t ed_bx_u21(const uint8_t *a) { return (uint32_t)a[0] | (uint32_t)a[1] << 7 | (uint32_t)a[2] << 14; }

UI_SMALL static int ed_bx_handle(uint32_t cmd, const uint8_t *a, uint32_t n)
{
    uint32_t rc = 0, off = 0, len, i, took;
    switch (cmd) {
    case ED_BX_BEGIN:
        ed_bx_size = 0;
        if (n != 3u || !flash_ok || ed_bx_u21(a) < sizeof(bx_api_t) || ed_bx_u21(a) > BX_SIZE)
            rc = 1;
        else if (bt_flash_busy())
            rc = 6;
        else {
            for (i = 0; i < ed_bx_u21(a) && !rc; i += 0x1000u) {
                rc = fl_erase4k_quiet(BX_AT + i, &took) ? 2u : 0u;
                fm1_wdt_feed();
            }
            if (!rc)
                ed_bx_size = ed_bx_u21(a);
        }
        bt_recheck();
        ed_b(rc);
        return 1;
    case ED_BX_WRITE:
        if (n < 4u)
            return 0;
        off = ed_bx_u21(a);
        len = ed_unpack7(a + 3, n - 3u, ed_smp_buf, 256u);
        if (!ed_bx_size)
            rc = 4;
        else if ((off & 0xFFu) || !len || off + len > ed_bx_size)
            rc = 1;
        else if (bt_flash_busy())
            rc = 6;
        else if (fl_write(BX_AT + off, ed_smp_buf, len))
            rc = 3;
        ed_b(off);
        ed_b(off >> 7);
        ed_b(off >> 14);
        ed_b(rc);
        return 1;
    case ED_BX_END:
        fm1_irq_off();
        fl_inval(BX_AT, BX_SIZE);                  /* (the XIP cache: the header and code just written) */
        fm1_irq_on();
        bt_recheck();
        rc = !ed_bx_size ? 4u : bt_bx() ? 0u : 5u;
        ed_bx_size = 0;
        ed_b(rc);
        return 1;
    default:
        return 0;
    }
}
