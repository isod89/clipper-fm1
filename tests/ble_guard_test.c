/* SPDX-License-Identifier: GPL-3.0-only */
/* The radio's calibration is never writable (hal/fm1_flash.h FL_TRIM, FELUCCA_BLE): every 4 KiB sector and every
 * byte range touching 0xE7000..0xE9FFF is refused by both guards (FL_STORE_OK: storage.c's st_*; FL_RANGE_OK: the
 * RAM driver's), the BLE unit's place (FL_BX) is writable by the driver only, and the rest of the map is as before.
 *   cc -DFELUCCA_BLE=1 -Ifirmware/hal tests/ble_guard_test.c (and again with -DFELUCCA_BLE=0) */
#include <stdio.h>
#include <stdint.h>
#include "fm1_flash_map.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

int main(void)
{
    uint32_t off, n;
    static const uint32_t lens[] = {1u, 2u, 255u, 256u, 0x1000u, 0x3000u, 0x14000u};
    for (off = 0xE0000u; off < 0x100000u; off += 0x100u)        /* (the region, 256-byte steps, many lengths) */
        for (n = 0; n < sizeof lens / sizeof lens[0]; n++) {
            uint32_t len = lens[n], touches = off < FL_TRIM_HI && off + len > FL_TRIM_LO;
            if (FELUCCA_BLE && touches) {
                CHECK(!FL_STORE_OK(off, len), "store guard lets %#x+%#x through (calibration)", off, len);
                CHECK(!FL_RANGE_OK(off, len), "driver guard lets %#x+%#x through (calibration)", off, len);
            }
            if (FELUCCA_BLE && FL_IN(off, len, FL_BX_LO, FL_BX_HI)) {
                CHECK(!FL_STORE_OK(off, len), "the store may write the BLE unit at %#x+%#x", off, len);
                CHECK(FL_RANGE_OK(off, len), "the driver refuses the BLE unit at %#x+%#x", off, len);
            }
            if (FL_IN(off, len, FL_OTA_LO, FL_OTA_HI) || FL_IN(off, len, FL_FM6_LO, FL_FM6_HI) ||
                FL_IN(off, len, FL_GLOB_LO, FL_GLOB_HI))
                CHECK(FL_RANGE_OK(off, len), "the driver refuses %#x+%#x (unchanged regions)", off, len);
            if (!FELUCCA_BLE && FL_IN(off, len, FL_USR4_LO, FL_USR4_HI))
                CHECK(FL_STORE_OK(off, len), "USR4 not writable without BLE at %#x+%#x", off, len);
        }
    CHECK(!FL_RANGE_OK(0xE8000u, 0x1000u) == !!FELUCCA_BLE, "0xE8000's sector");
    CHECK(!FL_RANGE_OK(0xFFFFF000u, 0x2000u), "a wrapped range");
    CHECK(FL_RANGE_OK(0x97000u, 0x1000u) && FL_STORE_OK(0xFC000u, 0x1000u), "the main store");
    printf("ble_guard_test (FELUCCA_BLE=%d): %s\n", FELUCCA_BLE, fails ? "FAILED" : "ok");
    return fails != 0;
}
