/* Full-screen power-on logo.
 *
 * Stock boot (0xC006270C) calls FUN_c00a8c14, which draws the 240x30 KENWOOD strip at y=75 through the
 * synchronous 16-bpp blit c0079056 -> c00b2768 (LCD window + bottom-up row copy, c00b2b76), and then sets the
 * backlight (c00a8c7a). The Makefile retargets that one BL (0xC006270E) here. We unpack a 240x180 image in strips and
 * send each with the same blit: the framebuffer is not touched, and the stock strip routine is left as is.
 *
 * LOGO_BIN is made by tools/boot_logo.py --full, all little-endian: u16 number of colours (1..256), that many RGB565
 * colours, then the pixels' colour numbers, rows stored bottom-up, packed: a byte c < 128: c + 1 numbers follow; c >= 128:
 * the next number c - 125 times (3..130). Uncompressed it would take 86400 of the 196608 bytes our code has.
 */
#include <stdint.h>

#ifndef LOGO_BIN
#error "LOGO_BIN (tools/boot_logo.py --full output) not given"
#endif

__asm__(".section .rodata.logo,\"a\"\n"
        "    .balign 4\n"
        "    .global logo_pk\n"
        "logo_pk:\n"
        "    .incbin \"" LOGO_BIN "\"\n"
        "    .previous\n");
extern const uint8_t logo_pk[];

/* c0079056(desc, rect): copies 16 bytes of desc and the 8-byte rect, then calls c00b2768 */
struct blit16 {
    const uint16_t *px;         /* source; row (height-1) is sent first */
    uint16_t stride, height;    /* in pixels */
    uint16_t sx, sy;            /* unused by the 16-bpp path (stock: 0, y) */
    uint8_t invert, pad[3];     /* invert != 0 XORs pixels on the bus */
};
struct lcd_rect { uint16_t x, y, w, h; };

#ifndef LCD_BLIT16                                      /* src/test/logo_test.c brings its own */
_Static_assert(sizeof(struct blit16) == 16, "blit16 layout");
#define LCD_BLIT16 ((int (*)(const struct blit16 *, const struct lcd_rect *))0xC0079057u)
#endif

#define STRIP 10u                                       /* rows a time; 180 is a multiple */
static uint16_t strip[STRIP * 240u];

void boot_logo(void)
{
    const uint8_t *pal = logo_pk + 2, *p = pal + 2u * (logo_pk[0] | (unsigned)logo_pk[1] << 8);
    struct blit16 d = { strip, 240, STRIP, 0, 0, 0, { 0, 0, 0 } };
    struct lcd_rect r = { 0, 180, 240, STRIP };
    unsigned n = 0, run = 0, i, k;                      /* n numbers left of the token; run: they are all the same */
    while (r.y) {
        for (i = 0; i < STRIP * 240u; i++) {
            if (!n) { k = *p++; run = k >= 128u; n = run ? k - 125u : k + 1u; }
            k = 2u * *p;
            strip[i] = (uint16_t)(pal[k] | pal[k + 1u] << 8);
            if (!--n || !run) p++;
        }
        r.y = (uint16_t)(r.y - STRIP);                  /* the stored rows begin at the bottom of the screen */
        LCD_BLIT16(&d, &r);
    }
}
