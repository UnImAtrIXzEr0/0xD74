/* The power-on logo's unpacker (src/arm/logo.c) against tools/boot_logo.py: writes the screen as RGB565, top row first.
   logo_check in the Makefile compares it with the preview */
#include <stdio.h>
#define LCD_BLIT16 blit
struct blit16; struct lcd_rect;
static int blit(const struct blit16 *d, const struct lcd_rect *r);
#include "../arm/logo.c"
static uint16_t scr[180][240]; static int seen[180];
static int blit(const struct blit16 *d, const struct lcd_rect *r)
{
    int y, x;
    if (r->x || r->w != 240 || r->h != d->height || d->stride != 240 || d->invert || r->y + r->h > 180) { puts("FAIL: rectangle"); return 0; }
    for (y = 0; y < r->h; y++) for (seen[r->y + y]++, x = 0; x < 240; x++) scr[r->y + y][x] = d->px[(r->h - 1 - y) * 240 + x];
    return 0;
}
int main(int argc, char **argv)
{
    int y; FILE *f = argc > 1 ? fopen(argv[1], "wb") : 0;
    boot_logo();
    for (y = 0; y < 180; y++) if (seen[y] != 1) { printf("FAIL: row %d drawn %d times\n", y, seen[y]); return 1; }
    if (!f || fwrite(scr, 2, 180 * 240, f) != 180 * 240) return 1;
    return fclose(f);
}
