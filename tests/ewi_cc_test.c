/* SPDX-License-Identifier: GPL-3.0-only */
/* GLO > MIDI 2 > EWICC (the CC an EWI's breath comes on: CC 2, CC 7, CC 11 or ALL) kept with the settings, on
 * tests/editor_host.c's simulated flash: saved, then read back at a power-on (persist_boot); it lives in bits 5..6 of
 * IN CH's byte of the settings' side record (project.c clip_side_t mch), so the record keeps its size, and a record
 * of before (those bits 0) reads as CC 2. Exit status: the number of failed checks.
 * Build as tests/editor_fuzz.sh builds editor_fuzz.c (CLIPPER_SYNTH=1). */
#include "fm1_flash_id.h"                      /* (FL_JEDEC_OK for project.c: editor_host.c fakes fm1_flash.h) */
#include "editor_host.c"

static int bad;
static void check(int ok, const char *what) { printf("ewi_cc: %-90s %s\n", what, ok ? "ok" : "FAIL"); bad += !ok; }

int main(void)
{
    static const uint8_t CC[4][2] = {{0, 0}, {1, 16}, {2, 1}, {3, 9}};   /* EWICC, IN CH */
    side2_t sd;
    uint32_t k;
    harness_init();
    check(flash_ok && midi_breath_cc == 0u && !midi_breath, "a blank flash: EWICC CC 2, EWI OFF");
    for (k = 0; k < 4u; k++) {
        midi_breath = 1u + k % 2u, midi_breath_cc = CC[k][0], midi_in_ch = CC[k][1];
        settings_save();
        midi_breath = midi_breath_cc = midi_in_ch = 0;
        persist_boot();                                 /* (a power-on) */
        check(midi_breath == 1u + k % 2u && midi_breath_cc == CC[k][0] && midi_in_ch == CC[k][1],
              k == 0u ? "saved and read back: CC 2 (OMNI)" : k == 1u ? "saved and read back: CC 7 (IN CH 16)" :
              k == 2u ? "saved and read back: CC 11 (IN CH 1)" : "saved and read back: ALL (IN CH 9)");
    }
    side_fill(&sd);
    check(sd.a.mch == (9u | 3u << 5) && sizeof sd.a == 44u, "the side record: IN CH bits 0..4, EWICC bits 5..6, 44 bytes");
    sd.a.mch = 5u;                                      /* (a record of before: no EWICC bits) */
    sd.a.crc = st_crc32(&sd.a, sizeof sd.a - 4u);
    side_take(&sd);
    check(midi_breath_cc == 0u && midi_in_ch == 5u, "a record of before: EWICC CC 2, its IN CH kept");
    printf("ewi_cc: %d failed\n", bad);
    return bad;
}
