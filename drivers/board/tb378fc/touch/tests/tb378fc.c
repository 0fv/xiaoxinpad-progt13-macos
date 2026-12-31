/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Build with the pinned upstream drivers/common/touch and
 * drivers/board/erhai/touch/tests include paths for the SPI pin model. */
#include "controller.h"
#include "../Nt36536Protocol.h"

static struct touch_spi bus;
static uint8_t image[253952];
static inline void touch_delay_us(unsigned us) { bus.select_held = bus.select_out && us >= 2; }
static inline void touch_sleep_ms(unsigned ms) { bus.slept_ms += ms; }

int main(void)
{
    bus = chip();
    bus.trim[2] = 0; /* TB378FC observed 15 0e 00 23 65 03 */
    struct nt36536_trim trim;
    struct touch_spi_levels levels = {0};
    struct nt36536_reply reply;
    assert(nt36536_read_trim(&bus, &trim, &levels));
    for (unsigned i = 0; i < sizeof(image); ++i) image[i] = (uint8_t)((i * 2654435761u) >> 13);
    assert(!nt36536_load(&bus, image, &reply));
    assert(bus.boot_ready && bus.uploaded == 0x1ea1c + 0x15960 + 512);
    assert(!memcmp(sram, image + 0x250, 0x1ea1c));
    assert(!memcmp(sram + 0x100000, image + 0x22000, 0x15960));
    assert(!memcmp(sram + 0x115960, image, 512));
    const uint8_t regs[2][12] = {
        {0,0,0,0, 0x1b,0xea,1,0, 0xec,0x4e,1,0xcb},
        {0,0,0x10,0, 0x5f,0x59,1,0, 0x2d,0xbb,0x1e,0x7c}
    };
    assert(!memcmp(bus.crc, regs, sizeof(regs)));
    uint8_t frame[NT36536_TOUCH_BYTES] = {0};
    struct nt36536_contact c[NT36536_MAX_CONTACTS];
    put(frame, 0, 1, 1, 2189, 0, 1);
    put(frame, 1, 2, 2, 0, 3503, 1);
    put(frame, 2, 3, 1, 2190, 3504, 1);
    seal(frame);
    assert(nt36536_touch_checksum_ok(frame));
    assert(nt36536_contacts(frame, 1, 2190, 3504, c) == 2);
    assert(c[0].x == 0 && c[0].y == 0);
    assert(c[1].x == 3503 && c[1].y == 2189);
    return 0;
}
