/* SPDX-License-Identifier: GPL-3.0-only */
/* BX (firmware/src/ble/bx.c) on the host, with Optimist's stand-in driver (no radio): the radio's start-up rules (no
 * stored trims: never started; a boot after a failed one: never started; trims: the scan), the VM only read, BLE-MIDI
 * in to the app's ring (channel messages only, a full ring waits), the notes left on ended when the link goes or BT
 * goes OFF, LAST kept and forgotten (NEW). The link itself is Optimist's ble_central_test (tests/ble_central_test.c).
 *   cc -Ifirmware/src/ble -Ifirmware/src -Ifirmware/hal tests/bx_test.c */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define FELUCCA_BLE_STUB 1
#define FELUCCA_BUILD_ID 0x12345678u
#include "../firmware/src/ble/bx.c"

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s (line %d)\n", what, __LINE__); fails++; } else printf("%-70s ok\n", what); } while (0)

static uint8_t flash[0x100000];
static uint32_t reads_outside, ring[256], nring, ring_full;
static volatile uint32_t ms;
static int f_read(uint32_t off, void *dst, uint32_t n)
{
    if (off + n > sizeof flash)
        return -1;
    if (off < 0xE7000u || off + n > 0xEA000u)
        reads_outside++;
    memcpy(dst, flash + off, n);
    return 0;
}
static int f_midi(uint32_t pkt)
{
    if (ring_full || nring >= 256u)
        return 0;
    ring[nring++] = pkt;
    return 1;
}
static const bx_host_t H = {f_read, f_midi, &ms};

/* a VM at 0xE8000 with the four RF records (ble_vm.h: [check][id lo][id hi | len lo << 4][len hi], data) */
static uint32_t put(uint32_t at, uint32_t id, const uint8_t *d, uint32_t len)
{
    uint8_t *p = flash + at;
    p[0] = (uint8_t)ble_crc16_xmodem(0, d, len);
    p[1] = (uint8_t)id;
    p[2] = (uint8_t)((id >> 8) & 15u) | (uint8_t)((len & 15u) << 4);
    p[3] = (uint8_t)(len >> 4);
    memcpy(p + 4, d, len);
    return at + 4u + len;
}
static void make_vm(void)
{
    uint8_t d[68];
    uint32_t at = 0xE8004u, c, i;
    memset(flash, 0xFF, sizeof flash);
    flash[0xE8000] = 0x55, flash[0xE8001] = 0xAA, flash[0xE8002] = 0xAA, flash[0xE8003] = 0x55;
    for (i = 0; i < 68u; i++)
        d[i] = (uint8_t)(i * 7u + 3u);
    at = put(at, 106u, d, 2);
    at = put(at, 107u, d, 7);
    at = put(at, 108u, d, 20);
    c = ble_crc16_xmodem(0, d, 64);
    d[64] = (uint8_t)c, d[65] = (uint8_t)(c >> 8), d[66] = d[67] = 0;
    put(at, 187u, d, 68);
}

int main(void)
{
    uint8_t kept0[BX_KEPT] = {0}, rec[BX_KEPT];
    char name[BX_NAME];
    uint8_t vm_before[0x3000];
    uint32_t i, n;

    /* no VM: ON never starts the radio */
    memset(flash, 0xFF, sizeof flash);
    CHECK(bx_head.init(&H, kept0, 0) == BX_S_OFF, "init: OFF");
    bx_head.set(BX_ON);
    CHECK(bx_head.state() == BX_S_NOCAL && !up, "no stored trims: NOCAL, the radio never started");
    bx_head.set(BX_OFF);
    CHECK(bx_head.state() == BX_S_OFF, "OFF");

    /* a boot after a failed one: never started, even with trims */
    make_vm();
    memset(&up, 0, sizeof up);
    bx_head.init(&H, kept0, 1);
    bx_head.set(BX_ON);
    CHECK(bx_head.state() == BX_S_HELD && !up, "a boot after a failed one: HELD, the radio never started");
    bx_head.set(BX_OFF);

    /* trims: the scan; the VM only read */
    memcpy(vm_before, flash + 0xE7000, sizeof vm_before);
    reads_outside = 0;
    bx_head.init(&H, kept0, 0);
    bx_head.set(BX_ON);
    CHECK(up && bx_head.state() == BX_S_SCAN, "stored trims: the radio up, scanning");
    CHECK(rf_src == BLE_RF_FROM_VM, "the trims from stock's VM at 0xE8000");
    CHECK(!memcmp(vm_before, flash + 0xE7000, sizeof vm_before) && !reads_outside,
          "the calibration only read, nothing else read");
    bx_head.name(name);
    CHECK(!name[0], "no device yet: no name");
    bx_head.main();
    CHECK(bx_head.state() == BX_S_SCAN, "nothing heard: still scanning");

    /* BLE-MIDI in: channel messages to the app's ring at TIMER5, the rest dropped */
    nring = 0;
    ble_app_midi_in(0x7F3C9009u, 0, 0);         /* note on 60 */
    ble_app_midi_in(0x400BB00Bu, 0, 0);          /* CC 11 */
    ble_app_midi_in(0x00F80Fu, 0, 0);           /* clock: dropped */
    ble_app_midi_in(0x00F004u, 0, 0);           /* SysEx: dropped */
    bx_head.poll();
    CHECK(nring == 2 && ring[0] == 0x7F3C9009u, "notes and CCs in, clock and SysEx not");
    ring_full = 1;
    ble_app_midi_in(0x7F3E9009u, 0, 0);
    bx_head.poll();
    CHECK(nring == 2, "the app's ring full: it waits");
    ring_full = 0;
    bx_head.poll();
    CHECK(nring == 3 && ring[2] == 0x7F3E9009u, "... and goes at the next tick");

    /* the link gone: the notes it left on end */
    was_conn = 1;
    ble_app_state();                            /* (the stand-in: not connected) */
    nring = 0;
    bx_head.poll();
    for (n = 0, i = 0; i < nring; i++)
        n += (ring[i] & 0xF0FFu) == 0x8008u;
    CHECK(nring == 2 && n == 2, "link lost: a note-off for each of its 2 notes");
    nring = 0;
    bx_head.poll();
    CHECK(nring == 0, "... once");

    /* LAST: kept when its MIDI came, forgotten by NEW */
    memcpy(tgt, "\x11\x22\x33\x44\x55\x66\x01", 7);
    kept[7] = BX_KEPT_MARK, memcpy(kept, tgt, 7);
    CHECK(!bx_head.kept(rec), "nothing new to keep");
    bx_head.set(BX_NEW);
    CHECK(bx_head.kept(rec) && rec[7] != BX_KEPT_MARK, "NEW: LAST forgotten, to be saved");
    CHECK(bx_head.state() == BX_S_SCAN, "NEW: scanning");

    /* OFF: notes ended, no name */
    ble_app_midi_in(0x7F409009u, 0, 0);
    bx_head.poll();
    bx_head.set(BX_OFF);
    nring = 0;
    bx_head.poll();
    CHECK(nring == 1 && ring[0] == 0x00408008u, "OFF: the note left on ended");
    ble_app_midi_in(0x7F409009u, 0, 0);
    bx_head.poll();
    CHECK(nring == 1, "OFF: nothing more comes in");
    CHECK(bx_head.state() == BX_S_OFF, "OFF");

    CHECK(bx_head.magic == BX_MAGIC && bx_head.abi == BX_ABI && bx_head.build == 0x12345678u, "the header");
    printf("bx_test: %s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
