/** @file pc_vdp2.c
 *  @brief The VDP2 in software: reads its registers and its memory, and makes the picture of the TV, line by line.
 *
 *  The VDP2 has no picture in memory. For each pixel it asks each of its screens for a color:
 *    NBG0 to NBG3: maps of cells, or bitmaps, scrolled and zoomed (a text, a sky)
 *    RBG0: a map seen through a rotation, with a coefficient per pixel for the perspective (the floor and the sky)
 *    RBG1: a second one, with the registers of NBG0. It takes its place, and with RBG0 the one of the 3 others too
 *    the sprites: the frame buffer of the VDP1
 *    the back screen: one color, under all
 *  The screen with the highest priority wins; it can be mixed with the next one (or with the "line color", the floor's
 *  fog), then a color offset is added (the fades and the flashes).
 *
 *  In the VRAM of a PC the pixels are bytes, in the Saturn's order, and the entries of the maps are 16 bits values in the
 *  PC's order: jo writes them so (JO_PIXELS32() in jo/pc.h for the words of 4 pixels).
 *
 *  Not done: the VRAM access cycles (a screen the Saturn has no time to read is shown here), the parameters of a rotation
 *  changed between two lines (RPRCTL).
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "pc_internal.h"

#define VRAM            ((const unsigned char *)0x25E00000)
#define VRAM_MASK       0x7FFFFu
#define COLOR_RAM       ((const unsigned short *)0x25F00000)
#define REG(OFFSET)     (*(const volatile unsigned short *)(size_t)(0x25F80000 + (OFFSET)))

/* In the order that decides between equal priorities; `bit`: their place in the registers of 1 bit per screen */
enum { SPRITE, RBG0, NBG0, NBG1, NBG2, NBG3, BACK, SCREENS };
static const char       *const letters = "SR0123B";

/* line: the color of the line screen that a coefficient asks for this dot, + 128 (0: the line's own) */
typedef struct { unsigned int color; unsigned char priority, blend, ratio, shadow, rgb, line; } dot;
enum { UNDER = 1, ITSELF };     // what a shadow darkens
static dot              lines[BACK][PC_MOST_WIDTH];
pc_screen_mode          pc_mode = {PC_WIDTH, PC_HEIGHT, 0, 0};

/* What a screen shows: a map of cells, or a bitmap */
typedef struct
{
    int                 colors;         // 0: 16, 1: 256, 2: 2048, 3: 32768, 4: 16 millions
    int                 bitmap, width, height;
    unsigned int        base;           // of the bitmap
    int                 big;            // characters of 2 x 2 cells
    unsigned int        pattern;        // PNCN: the entries of the map
    int                 pages_x, pages_y, side;     // a plane: 1 or 2 pages each way; the map: side x side planes
    unsigned int        planes[16];
    unsigned int        palette;        // of the bitmap
    unsigned int        offset;         // first color in the color RAM
    int                 opaque;         // the color 0 is drawn
} screen;

typedef struct { unsigned int color; int code, special_priority, special_blend, msb, rgb; } texel;

static unsigned int     vram16(unsigned int at) { return *(const unsigned short *)(VRAM + (at & VRAM_MASK & ~1u)); }
static unsigned int     vram32(unsigned int at) { return *(const unsigned int *)(VRAM + (at & VRAM_MASK & ~3u)); }

/* The registers of 32 bits are written in 2 halves, the high one first */
static unsigned int     reg32(unsigned int offset) { return (unsigned int)REG(offset) << 16 | REG(offset + 2); }

/* n bits with a sign */
static int              extend(unsigned int v, int bits) { return (int)(v << (32 - bits)) >> (32 - bits); }

static unsigned int     rgb555(unsigned int c)
{
    return (c & 31) << 19 | ((c >> 5) & 31) << 11 | ((c >> 10) & 31) << 3;
}

/* The color RAM as 0xRRGGBB, and the top bit of each: worked out once a picture (asked for several times a pixel) */
static unsigned int     colors[2048];
static unsigned char    color_msb[2048];

/* The color RAM, once a picture: 1024 or 2048 colors of 15 bits, or 1024 of 24 bits (CRMD) */
static void             read_color_ram(void)
{
    const int           mode = (REG(0x0E) >> 12) & 3;

    for (unsigned int i = 0; i < 2048; ++i)
        if (mode >= 2)
        {
            const unsigned int c = ((const unsigned int *)COLOR_RAM)[i & 0x3FF];

            color_msb[i] = (unsigned char)(c >> 31);
            colors[i] = (c & 255) << 16 | (c & 0xFF00) | ((c >> 16) & 255);
        }
        else
        {
            const unsigned int c = COLOR_RAM[i & (mode == 1 ? 0x7FF : 0x3FF)];

            color_msb[i] = (unsigned char)(c >> 15);
            colors[i] = rgb555(c);
        }
}

static unsigned int     color_ram(unsigned int index, int *msb)
{
    *msb = color_msb[index & 0x7FF];
    return colors[index & 0x7FF];
}

/* The pixel n of the pixels at `at`. False: transparent */
static int              pixel(const screen *s, unsigned int at, unsigned int n, unsigned int palette, texel *t)
{
    unsigned int        c;

    t->rgb = s->colors > 2;
    switch (s->colors)
    {
    case 4:
        c = vram32(at + n * 4);
        t->code = (int)(c & 15);
        t->msb = (int)(c >> 31);
        t->color = (c & 255) << 16 | (c & 0xFF00) | ((c >> 16) & 255);
        return t->msb || s->opaque;
    case 0:
        c = VRAM[(at + (n >> 1)) & VRAM_MASK];
        c = (n & 1) ? c & 15 : c >> 4;
        t->code = (int)c;
        t->color = color_ram(s->offset + palette * 16 + c, &t->msb);
        return c != 0 || s->opaque;
    case 1:
        c = VRAM[(at + n) & VRAM_MASK];
        t->code = (int)c;
        t->color = color_ram(s->offset + (palette >> 4) * 256 + c, &t->msb);
        return c != 0 || s->opaque;
    case 2:
        c = vram16(at + n * 2) & 0x7FF;
        t->code = (int)c;
        t->color = color_ram(s->offset + c, &t->msb);
        return c != 0 || s->opaque;
    default:
        c = vram16(at + n * 2);
        t->code = (int)c;
        t->msb = (int)(c >> 15);
        t->color = rgb555(c);
        return t->msb || s->opaque;
    }
}

/* An entry of the map (or the character repeated out of a rotation map): its pixel x, y */
static int              character(const screen *s, unsigned int entry, unsigned int second, int x, int y, texel *t)
{
    static const unsigned int cell_bytes[5] = {32, 64, 128, 128, 256};
    unsigned int        number, palette, flips;

    if (s->pattern & 0x8000)    // 1 word: some of its bits are in PNCN
    {
        const unsigned int extra = s->pattern & 31;

        if (s->pattern & 0x4000)    // 12 bits of character, no flip
        {
            flips = 0;
            number = s->big ? (entry & 0xFFF) << 2 | (extra & 3) | (extra & 16) << 10 : (entry & 0xFFF) | (extra & 28) << 10;
        }
        else
        {
            flips = (entry >> 10) & 3;
            number = s->big ? (entry & 0x3FF) << 2 | (extra & 3) | (extra & 28) << 10 : (entry & 0x3FF) | extra << 10;
        }
        palette = s->colors == 0 ? (entry >> 12) | ((s->pattern >> 5) & 7) << 4 : ((entry >> 12) & 7) << 4;
        t->special_priority = (s->pattern >> 9) & 1;
        t->special_blend = (s->pattern >> 8) & 1;
    }
    else
    {
        flips = entry >> 14;
        palette = entry & 127;
        number = second & 0x7FFF;
        t->special_priority = (entry >> 13) & 1;
        t->special_blend = (entry >> 12) & 1;
    }
    if (flips & 1)
        x = (s->big ? 15 : 7) - x;
    if (flips & 2)
        y = (s->big ? 15 : 7) - y;
    return pixel(s, number * 32 + (unsigned int)((y >> 3) * 2 + (x >> 3)) * cell_bytes[s->colors], (unsigned int)((y & 7) * 8 + (x & 7)),
                 palette, t);
}

/* The dot x, y of a screen. In a map, from the biggest to the smallest: the plane, its page, the character in the page (an
   entry of 1 or 2 words), then the dot in the character */
static int              fetch(const screen *s, int x, int y, texel *t)
{
    int                 plane, page, shift, cells;
    unsigned int        at;

    if (s->bitmap)
    {
        t->special_priority = t->special_blend = 0;
        return pixel(s, s->base, (unsigned int)((y & (s->height - 1)) * s->width + (x & (s->width - 1))), s->palette, t);
    }
    /* (all the sizes are powers of 2) */
    x &= 512 * s->pages_x * s->side - 1;
    y &= 512 * s->pages_y * s->side - 1;
    plane = (y >> (9 + (s->pages_y >> 1))) * s->side + (x >> (9 + (s->pages_x >> 1)));
    page = ((y >> 9) & (s->pages_y - 1)) * s->pages_x + ((x >> 9) & (s->pages_x - 1));
    shift = s->big ? 4 : 3;
    cells = 512 >> shift;
    at = (unsigned int)(page * cells * cells + ((y & 511) >> shift) * cells + ((x & 511) >> shift));
    at = s->planes[plane] + at * ((s->pattern & 0x8000) ? 2 : 4);
    return character(s, vram16(at), vram16(at + 2), x & ((1 << shift) - 1), y & ((1 << shift) - 1), t);
}

/* The planes of a map: their numbers count pages (the low bits are ignored in the planes of 2 or 4 pages) */
static void             set_planes(screen *s, unsigned int size, unsigned int maps, int count, unsigned int high)
{
    const unsigned int  page = (s->big ? 1024u : 4096u) * ((s->pattern & 0x8000) ? 2 : 4);

    s->pages_x = (size & 1) + 1;
    s->pages_y = (size >> 1 & 1) + 1;
    s->side = count == 16 ? 4 : 2;
    for (int i = 0; i < count; ++i)
    {
        const unsigned int number = ((REG(maps + (unsigned int)(i & ~1)) >> (i & 1 ? 8 : 0)) & 63) | high << 6;

        s->planes[i] = (number & ~(unsigned int)(s->pages_x * s->pages_y - 1)) * page;
    }
}

/* The windows on this line: from where to where. A rectangle, or a table with the two ends for each line (a circle) */
static struct { int left, right; } windows[2];
static unsigned char    sprite_window[PC_MOST_WIDTH];   // the third one: the shape of the sprites that have a mark

/* (a window that isn't on this line ends before it starts) */
static void             set_windows(int y)
{
    for (unsigned int w = 0; w < 2; ++w)
    {
        const unsigned int      at = 0xC0 + 8 * w, table = reg32(0xD8 + 4 * w);
        const bool              by_line = table >> 31;
        const unsigned int      ends = ((table & 0x7FFFE) << 1) + (unsigned int)y * 4;
        const unsigned int      left = by_line ? vram16(ends) : REG(at), right = by_line ? vram16(ends + 2) : REG(at + 4);

        windows[w].left = (int)(left & 0x3FF) >> !pc_mode.fine;     // (in half dots)
        windows[w].right = (int)(right & 0x3FF) >> !pc_mode.fine;
        if (y < (REG(at + 2) & 0x1FF) || y > (REG(at + 6) & 0x1FF))
            windows[w].right = -1;
    }
}

/* True where this screen is cut out */
static int              cut_by_window(unsigned int control, int x)
{
    int                 any = 0, all = 1;

    if (!(control & 0x2A))      // no window for this screen
        return 0;
    for (int w = 0; w < 3; ++w)
        if (control & (2u << (2 * w)))
        {
            const int inside = w == 2 ? sprite_window[x] : x >= windows[w].left && x <= windows[w].right;
            const int out = (control & (1u << (2 * w))) ? !inside : inside;

            any |= out;
            all &= out;
        }
    return (control & 0x80) ? all : any;
}

/* The size of the mosaic's squares for a screen (1: none) */
static int              mosaic_width(int bit) { return (REG(0x22) >> bit) & 1 ? ((REG(0x22) >> 8) & 15) + 1 : 1; }
static int              mosaic_height(int bit) { return ((REG(0x22) >> bit) & 1 ? (REG(0x22) >> 12) + 1 : 1) << pc_mode.interlace; }

/* A dot of a scroll screen, with its special functions. bit: NBG0 to 3: 0 to 3, RBG0: 4 */
static void             put(dot *d, const texel *t, int bit, int priority, int ratio)
{
    const int           special = (REG(0xEA) >> (2 * bit)) & 3, blend = (REG(0xEE) >> (2 * bit)) & 3;
    const unsigned int  codes = REG(0x26) >> ((REG(0x24) >> bit) & 1 ? 8 : 0);
    const int           code = (int)(codes >> ((t->code & 15) >> 1)) & 1;

    if (special != 0)
        priority = (priority & 6) | (t->special_priority && (special == 1 || code));
    d->color = t->color;
    d->rgb = (unsigned char)t->rgb;
    d->priority = (unsigned char)priority;
    d->ratio = (unsigned char)ratio;
    d->blend = ((REG(0xEC) >> bit) & 1) &&
               (blend == 0 || (blend == 1 && t->special_blend) || (blend == 2 && t->special_blend && code) || (blend == 3 && t->msb));
}

/* A line of NBG0 to 3: where it starts in the map (its scroll, its table by line), then a step for each dot (its zoom) */
static void             draw_nbg(int n, int y)
{
    dot                 *const line = lines[NBG0 + n];
    const unsigned int  control = n < 2 ? REG(0x28) >> (8 * n) : REG(0x2A) >> (4 * (n - 2));
    const int           priority = (REG(0xF8 + 2 * (n >> 1)) >> (8 * (n & 1))) & 7;
    const int           ratio = (REG(0x108 + 2 * (n >> 1)) >> (8 * (n & 1))) & 31;
    const unsigned int  window = REG(0xD0 + 2 * (n >> 1)) >> (8 * (n & 1));
    screen              s = {0};
    const int           wide = mosaic_width(n), high = mosaic_height(n);
    int                 x0, y0, step_x = 0x10000, step_y = 0x10000, shown = 0, cell = 0, moved = 0;
    unsigned int        columns = 0, apart = 0;     // a scroll for each column of 8 dots: where the table is, 0: none
    texel               t;

    if (priority == 0 || !((REG(0x20) >> n) & 1))
        return;
    if (high > 1)
        y -= y % high;
    s.opaque = (REG(0x20) >> (8 + n)) & 1;
    s.offset = ((REG(0xE4) >> (4 * n)) & 7) * 256;
    s.big = control & 1;
    s.colors = n < 2 ? (control >> 4) & 7 : (control >> 1) & 1;
    if (n < 2 && (control & 2))
    {
        s.bitmap = 1;
        s.width = (control & 8) ? 1024 : 512;
        s.height = (control & 4) ? 512 : 256;
        s.base = ((REG(0x3C) >> (4 * n)) & 7) * 0x20000u;
        s.palette = ((REG(0x2C) >> (8 * n)) & 7) << 4;
    }
    else
    {
        s.pattern = REG(0x30 + 2 * n);
        set_planes(&s, (REG(0x3A) >> (2 * n)) & 3, 0x40 + 4 * (unsigned int)n, 4, (REG(0x3C) >> (4 * n)) & 7);
    }
    if (n < 2)
    {
        const unsigned int at = 0x70 + 16 * (unsigned int)n, scroll = REG(0x9A) >> (8 * n);

        x0 = (int)((REG(at) & 0x7FFu) << 16 | (REG(at + 2) & 0xFF00));
        y0 = (int)((REG(at + 4) & 0x7FFu) << 16 | (REG(at + 6) & 0xFF00));
        step_x = (int)((REG(at + 8) & 7u) << 16 | (REG(at + 10) & 0xFF00));
        step_y = (int)((REG(at + 12) & 7u) << 16 | (REG(at + 14) & 0xFF00));
        y0 += step_y * y;
        if (scroll & 1)         // (both screens: their entries in turn)
        {
            apart = (REG(0x9A) & 0x101) == 0x101 ? 8 : 4;
            columns = ((reg32(0x9C) & 0x7FFFE) << 1) + (n == 1 && apart == 8 ? 4 : 0);
        }
        if (scroll & 0x0E)      // a table: for each line (or each 2, 4 or 8 lines) its own scroll and zoom
        {
            const unsigned int entries = ((scroll >> 1) & 1) + ((scroll >> 2) & 1) + ((scroll >> 3) & 1);
            unsigned int from = ((reg32(0xA0 + 4 * (unsigned int)n) & 0x7FFFE) << 1) + (unsigned int)(y >> ((scroll >> 4) & 3)) * entries * 4;

            if (scroll & 2)
                x0 += (int)(vram32(from) & 0x07FFFF00), from += 4;
            if (scroll & 4)
                y0 = (int)((REG(at + 4) & 0x7FFu) << 16) + (int)(vram32(from) & 0x07FFFF00), from += 4;
            if (scroll & 8)
                step_x = (int)(vram32(from) & 0x0007FF00);
        }
    }
    else
    {
        x0 = (REG(0x90 + 4 * (n - 2)) & 0x7FF) << 16;
        y0 = ((REG(0x92 + 4 * (n - 2)) & 0x7FF) + y) << 16;
    }
    for (int x = 0; x < pc_mode.width; ++x, x0 += step_x)
    {
        /* (the chip reads the line of a cell once, as the picture enters it: with a zoom, that's when the scroll changes,
           not every 8 dots of the TV) */
        if (apart != 0 && (x == 0 || x0 >> 19 != cell))
        {
            cell = x0 >> 19;
            moved = (int)(vram32(columns + (unsigned int)((x + 7) >> 3) * apart) & 0x07FFFF00);
        }
        if (wide == 1 || x % wide == 0)     // (else the square's first dot again)
        {
            if (wide == 1 && cut_by_window(window, x))
                continue;
            shown = fetch(&s, x0 >> 16, (y0 + moved) >> 16, &t);
        }
        if (shown && (wide == 1 || !cut_by_window(window, x)))
            put(&line[x], &t, n, priority, ratio);
    }
}

/* One of the 2 rotations of RBG0, for a line. All in 16.16; the products on 64 bits */
typedef struct
{
    screen              s;
    int                 enabled, over;  // over: what's out of the map
    unsigned int        over_character;
    int                 kx, ky, coefficients, mode, words, colored;    // colored: a coefficient has a line color too
    long long           xsp, ysp, dx, dy, xp, yp;
    unsigned int        ka, table;
    int                 dka;
} rotation;

/* The map of a rotation: its planes (PLSZ, MPxxRx, MPOFR), and what each entry holds */
static void             set_rotation_map(rotation *r, int b, unsigned int pattern)
{
    r->s.pattern = pattern;
    set_planes(&r->s, (REG(0x3A) >> (b ? 12 : 8)) & 3, b ? 0x60 : 0x50, 16, (REG(0x3E) >> (4 * b)) & 7);
}

/* What's the same for a whole line of a rotation: its map, and the parameters that jo wrote in the VRAM (0x60 bytes, A then
   B). The manual's formula: the start of the line is turned by the matrix (xsp, ysp), each dot adds a step (dx, dy), and the
   coefficient of the dot multiplies it all: far away on a floor, one dot of the TV crosses more of the map */
static void             set_rotation(rotation *r, int b, int y)
{
    const unsigned int  p = ((reg32(0xBC) & 0x7FFFE) << 1 & ~0xFFu) + (b ? 0x80 : 0);
    const unsigned int  control = REG(0xB4) >> (8 * b), size = REG(0x3A) >> (b ? 12 : 8);
    long long           m[6];
    long long           sx, sy, sz;
    int                 view[3], center[3];

    memset(r, 0, sizeof(*r));
    r->s.colors = (REG(0x2A) >> 12) & 7;
    r->s.big = (REG(0x2A) >> 8) & 1;
    r->s.opaque = (REG(0x20) >> 12) & 1;
    r->s.offset = (REG(0xE6) & 7) * 256;
    if (REG(0x2A) & 0x200)
    {
        r->s.bitmap = 1;
        r->s.width = 512;
        r->s.height = (REG(0x2A) & 0x400) ? 512 : 256;
        r->s.base = ((REG(0x3E) >> (4 * b)) & 7) * 0x20000u;
        r->s.palette = (REG(0x2E) & 7) << 4;
    }
    else
        set_rotation_map(r, b, REG(0x38));
    r->over = (size >> 2) & 3;
    r->over_character = REG(0xB8 + 2 * b);
    for (int i = 0; i < 6; ++i)
        m[i] = extend(vram32(p + 0x1C + 4 * (unsigned int)i), 20) & ~63;
    for (int i = 0; i < 3; ++i)
    {
        view[i] = extend(vram16(p + 0x34 + 2 * (unsigned int)i), 14);
        center[i] = extend(vram16(p + 0x3C + 2 * (unsigned int)i), 14);
    }
    /* The start of the line in the space of the screen, from the point of view */
    sx = (long long)(extend(vram32(p), 29) & ~63) + (long long)(extend(vram32(p + 0x0C), 19) & ~63) * y - ((long long)view[0] << 16);
    sy = (long long)(extend(vram32(p + 4), 29) & ~63) + (long long)(extend(vram32(p + 0x10), 19) & ~63) * y - ((long long)view[1] << 16);
    sz = (long long)(extend(vram32(p + 8), 29) & ~63) - ((long long)view[2] << 16);
    r->xsp = (m[0] * sx + m[1] * sy + m[2] * sz) >> 16;
    r->ysp = (m[3] * sx + m[4] * sy + m[5] * sz) >> 16;
    r->xp = m[0] * (view[0] - center[0]) + m[1] * (view[1] - center[1]) + m[2] * (view[2] - center[2]) + ((long long)center[0] << 16) +
            (extend(vram32(p + 0x44), 30) & ~63);
    r->yp = m[3] * (view[0] - center[0]) + m[4] * (view[1] - center[1]) + m[5] * (view[2] - center[2]) + ((long long)center[1] << 16) +
            (extend(vram32(p + 0x48), 30) & ~63);
    sx = extend(vram32(p + 0x14), 19) & ~63;
    sy = extend(vram32(p + 0x18), 19) & ~63;
    r->dx = (m[0] * sx + m[1] * sy) >> 16;
    r->dy = (m[3] * sx + m[4] * sy) >> 16;
    r->kx = extend(vram32(p + 0x4C), 24);
    r->ky = extend(vram32(p + 0x50), 24);
    r->coefficients = control & 1;
    r->words = (control & 2) ? 1 : 2;
    r->mode = (control >> 2) & 3;
    r->colored = r->coefficients && r->words == 2 && (control & 0x10);
    r->table = ((REG(0xB6) >> (8 * b)) & 7) * 0x10000u;
    r->ka = vram32(p + 0x54) + (unsigned int)((extend(vram32(p + 0x58), 26) & ~63) * y);
    r->dka = extend(vram32(p + 0x5C), 26) & ~63;
}

/* The dot x. -1: the coefficient says transparent, 0: nothing there. line: see dot */
static int              rotated(const rotation *r, int x, texel *t, unsigned char *line)
{
    long long           kx = r->kx, ky = r->ky, xp = r->xp, px, py;
    int                 u, v, width, height;

    *line = 0;
    if (r->coefficients)
    {
        const unsigned int entry = r->table + ((r->ka + (unsigned int)(r->dka * x)) >> 16);
        unsigned int k;
        int value;

        if (r->words == 2)
        {
            k = vram32(entry * 4);
            value = extend(k, 24);
        }
        else
        {
            k = vram16(entry * 2) << 16;
            value = extend(k >> 16, 15) << 6;
        }
        if (k & 0x80000000u)
            return -1;
        if (r->colored)
            *line = (unsigned char)(k >> 24 | 0x80);
        if (r->mode == 0)
            kx = ky = value;
        else if (r->mode == 1)
            kx = value;
        else if (r->mode == 2)
            ky = value;
        else
            xp = (long long)value << 8;
    }
    px = ((kx * (r->xsp + r->dx * x)) >> 16) + xp;
    py = ((ky * (r->ysp + r->dy * x)) >> 16) + r->yp;
    u = (int)(px >> 16);
    v = (int)(py >> 16);
    if (r->over != 0)
    {
        width = r->over == 3 ? 512 : r->s.bitmap ? r->s.width : 2048 * r->s.pages_x;
        height = r->over == 3 ? 512 : r->s.bitmap ? r->s.height : 2048 * r->s.pages_y;
        if (u < 0 || v < 0 || u >= width || v >= height)
            return r->over == 1 && !r->s.bitmap
                       ? character(&r->s, r->over_character, 0, u & (r->s.big ? 15 : 7), v & (r->s.big ? 15 : 7), t)
                       : 0;
    }
    return fetch(&r->s, u, v, t);
}

/* A line of RBG0. Its two rotations can share it: by a window, or B where A's coefficient says there's nothing */
static void             draw_rbg0(int y)
{
    static rotation     r[2];
    const int           priority = REG(0xFC) & 7, which = REG(0x20) & 0x20 ? 0 : REG(0xB0) & 3;  // (with RBG1: A)
    const int           ratio = REG(0x10C) & 31;
    const unsigned int  window = REG(0xD4);
    const int           wide = mosaic_width(4);
    int                 shown = 0;
    unsigned char       colored = 0;
    texel               t;

    if (priority == 0 || !(REG(0x20) & 0x10))
        return;
    /* (it's as coarse in all the modes: its dots are 2 wide in the fine ones, and 2 lines high with the interlace) */
    y >>= pc_mode.interlace;
    set_rotation(&r[0], 0, y);
    set_rotation(&r[1], 1, y);
    for (int x = 0; x < pc_mode.width; ++x)
    {
        const int at = x >> pc_mode.fine;
        const bool again = (pc_mode.fine && (x & 1)) || (wide > 1 && at % wide != 0);   // the dot before, seen again

        if (wide == 1 && !pc_mode.fine && cut_by_window(window, x))
            continue;
        if (!again)
        {
            if (which == 3)     // by the window of the rotations
                shown = rotated(&r[cut_by_window(REG(0xD6), x) ? 1 : 0], at, &t, &colored);
            else
            {
                shown = rotated(&r[which & 1], at, &t, &colored);
                if (shown < 0 && which == 2)    // the sky, where the floor's coefficient says it has ended
                    shown = rotated(&r[1], at, &t, &colored);
            }
        }
        if (shown > 0 && ((wide == 1 && !pc_mode.fine) || !cut_by_window(window, x)))
        {
            put(&lines[RBG0][x], &t, 4, priority, ratio);
            lines[RBG0][x].line = colored;
        }
    }
}

/* A line of RBG1: the rotation B, and for all the rest (colors, priority, window...) the registers of NBG0 */
static void             draw_rbg1(int y)
{
    static rotation     r;
    const int           priority = REG(0xF8) & 7, ratio = REG(0x108) & 31;
    unsigned char       colored = 0;
    texel               t;

    if (priority == 0)
        return;
    set_rotation(&r, 1, y >> pc_mode.interlace);
    r.s.bitmap = 0;     // (RBG1 has no bitmap)
    r.s.colors = (REG(0x28) >> 4) & 7;
    r.s.big = REG(0x28) & 1;
    r.s.opaque = (REG(0x20) >> 8) & 1;
    r.s.offset = (REG(0xE4) & 7) * 256;
    set_rotation_map(&r, 1, REG(0x30));
    for (int x = 0; x < pc_mode.width; ++x)
        if (!cut_by_window(REG(0xD0), x) && rotated(&r, x >> pc_mode.fine, &t, &colored) > 0)
        {
            put(&lines[NBG0][x], &t, 0, priority, ratio);
            lines[NBG0][x].line = colored;
        }
}

/* The frame buffer read with the rotation A (TVMR), for a line: the whole image of the VDP1 turns */
static void             turn_sprites(const pc_vdp1_frame *f, int y, unsigned short *to)
{
    const unsigned int  p = (reg32(0xBC) & 0x7FFFE) << 1 & ~0xFFu;
    const int           dx = extend(vram32(p + 0x14), 19) & ~63, dy = extend(vram32(p + 0x18), 19) & ~63;
    long long           u = (long long)(extend(vram32(p), 29) & ~63) + (long long)(extend(vram32(p + 0x0C), 19) & ~63) * y;
    long long           v = (long long)(extend(vram32(p + 4), 29) & ~63) + (long long)(extend(vram32(p + 0x10), 19) & ~63) * y;

    for (int x = 0; x < pc_mode.width; ++x, u += dx, v += dy)
        to[x] = u < 0 || v < 0 || u >> 16 >= 512 || v >> 16 >= 256 ? 0 : f->pixels[(v >> 16) * f->stride + (u >> 16)];
}

/* A line of the VDP1's frame buffer: a color, or a number with a priority and a ratio in its high bits (SPCTL's type; 8 to
   15: the pixels of 8 bits, where these bits can be some of the color's too) */
static void             draw_sprites(const pc_vdp1_frame *f, int y)
{
    static const struct { unsigned char priority_at, priority_bits, ratio_at, ratio_bits, color_bits; } types[16] = {
        {14, 3, 11, 7, 11}, {13, 7, 11, 3, 11}, {14, 1, 11, 7, 11}, {13, 3, 11, 3, 11},
        {13, 3, 10, 7, 10}, {12, 7, 11, 1, 11}, {12, 7, 10, 3, 10}, {12, 7, 9, 7, 9},
        {7, 1, 0, 0, 7}, {7, 1, 6, 1, 6}, {6, 3, 0, 0, 6}, {0, 0, 6, 3, 6},
        {7, 1, 0, 0, 8}, {7, 1, 6, 1, 8}, {6, 3, 0, 0, 8}, {0, 0, 6, 3, 8}};
    const unsigned int  control = REG(0xE0), window = REG(0xD4) >> 8;
    const int           type = control & 15, limit = (control >> 8) & 7, rule = (control >> 12) & 3;
    const unsigned short *from = f->pixels + (pc_mode.interlace && !f->dense ? y >> 1 : y) * f->stride;
    const int           twice = pc_mode.fine && !f->bytes && !f->turned;
    unsigned short      turned[PC_MOST_WIDTH];
    const bool          mixed = control & 0x20, marks = control & 0x10; // RGB pixels too, or the top bit: the window's shape

    if (f->turned)
    {
        turn_sprites(f, y >> pc_mode.interlace, turned);
        from = turned;
    }
    for (int x = 0; x < pc_mode.width; ++x)
    {
        dot                 *d = &lines[SPRITE][x];
        const unsigned int  p = from[x >> twice];
        int                 which = 0, ratio = 0, msb = 1;

        if (marks && !mixed)
            sprite_window[x] = p >> 15;
        if (p == 0 || cut_by_window(window, x))
            continue;
        if ((p & 0x8000) && mixed)
        {
            d->color = rgb555(p);
            d->rgb = 1;
        }
        else
        {
            const unsigned int mask = (1u << types[type].color_bits) - 1;
            const bool marked = (p & 0x8000) && !marks && type >= 2 && type < 8;    // the top bit: a shadow

            which = (p >> types[type].priority_at) & types[type].priority_bits;
            ratio = (p >> types[type].ratio_at) & types[type].ratio_bits;
            if ((p & mask) == 0 && !(marked && (REG(0xE2) & 0x100)))
                continue;
            d->shadow = (p & mask) == mask - 1 || (p & mask) == 0 ? UNDER : marked ? ITSELF : 0;
            d->color = color_ram(((REG(0xE6) >> 4) & 7) * 256u + (p & mask), &msb);
        }
        d->priority = (REG(0xF0 + (which & ~1)) >> (8 * (which & 1))) & 7;
        d->ratio = (REG(0x100 + (ratio & ~1)) >> (8 * (ratio & 1))) & 31;
        d->blend = (REG(0xEC) & 0x40) && (rule == 0 ? d->priority <= limit : rule == 1 ? d->priority == limit :
                                          rule == 2 ? d->priority >= limit : msb);
    }
}

/* Two colors as one: added, or a part of each (ratio: 0, nearly all of the top one, to 31, all of the one under) */
static unsigned int     mix(unsigned int top, unsigned int under, int ratio, int add)
{
    unsigned int        out = 0;

    for (int k = 0; k < 24; k += 8)
    {
        const unsigned int a = (top >> k) & 255, b = (under >> k) & 255;
        const unsigned int c = add ? a + b : (a * (unsigned int)(31 - ratio) + b * (unsigned int)(ratio + 1)) >> 5;

        out |= (c > 255 ? 255 : c) << k;
    }
    return out;
}

/* What's under a screen that lets it through, when two more are mixed under it (EXCCEN: 3 or 4 at once) */
static unsigned int     mix_under(const dot *next, const dot *third, bool line, unsigned int line_color)
{
    const bool          all = ((REG(0x0E) >> 12) & 3) == 0; // (the other modes of the color RAM: RGB dots only)
    unsigned int        c = next->color;

    if (next->blend && (all || third->rgb))
        c = mix(c, third->color, 15, 0);
    if (!line)
        return c;
    return (REG(0xEC) & 0x20) && (all || next->rgb) ? mix(line_color, c, 15, 0) : line_color;
}

/* A screen blurred sideways: each dot with the two on its left */
static unsigned int     blurred(int i, int x, unsigned int color)
{
    const unsigned int  one = x > 0 && lines[i][x - 1].priority ? lines[i][x - 1].color : color;
    const unsigned int  two = x > 1 && lines[i][x - 2].priority ? lines[i][x - 2].color : one;

    return mix(color, mix(one, two, 15, 0), 15, 0);
}

void                    pc_vdp2_mode(void)
{
    static const int    widths[4] = {320, 352, 640, 704};
    const unsigned int  mode = REG(0);

    pc_mode.width = widths[mode & 3];
    pc_mode.fine = (mode >> 1) & 1;
    pc_mode.interlace = ((mode >> 6) & 3) == 3;
    pc_mode.height = (((mode >> 4) & 3) == 2 ? 256 : 240) << pc_mode.interlace;     // (224 lines: the first ones of 240)
}

/* The picture. For each line: its registers, a line of each screen that's on, then for each dot the two highest priorities,
   and what's done with them: shadow, mix, offset. only: the letters of the screens to show (--only), NULL: all */
void                    pc_vdp2_draw(const pc_vdp1_frame *sprites, unsigned int *picture, const char *only)
{
    /* The place of a screen in the registers of a bit per screen: LNCLEN, CLOFEN, SDCTL */
    static const unsigned char color_bit[SCREENS] = {6, 4, 0, 1, 2, 3, 5}, line_bit[SCREENS] = {5, 4, 0, 1, 2, 3, 7};
    static const signed char blur_screen[8] = {SPRITE, RBG0, NBG0, -1, NBG1, NBG2, NBG3, -1};
    int                 msb;

    read_color_ram();
    memset(sprite_window, 0, sizeof(sprite_window));
    for (int y = 0; y < pc_mode.height; ++y, picture += pc_mode.width)
    {
        /* All that's the same for the whole line is read here, once (the DMA can change it between two lines) */
        const unsigned int  back = (reg32(0xAC) & 0x7FFFF) * 2 + ((REG(0xAC) & 0x8000) ? (unsigned int)y * 2 : 0);
        const unsigned int  inserted = (reg32(0xA8) & 0x7FFFF) * 2 + ((REG(0xA8) & 0x8000) ? (unsigned int)y * 2 : 0);
        const unsigned int  line_base = vram16(inserted) & 0x780, line_color = color_ram(vram16(inserted) & 0x7FF, &msb);
        const bool          both = (REG(0x20) & 0x30) == 0x30;      // RBG0 and RBG1: nothing left for the other screens
        const unsigned int  blend = REG(0xEC), with_line = REG(0xE8), line_ratio = REG(0x10E), shadowed = REG(0xE2);
        const unsigned int  no_blend = REG(0xD6) >> 8;      // the window where nothing is mixed
        const bool          extended = (blend & 0x400) && !pc_mode.fine;
        const int           blur = (blend & 0x8000) && !pc_mode.fine ? blur_screen[(blend >> 12) & 7] : -1;
        const dot           back_dot = {.color = rgb555(vram16(back)), .rgb = 1};
        int                 offsets[SCREENS][3], offset_on[SCREENS], shown[SCREENS], count = 0;

        if (!(REG(0) & 0x8000))     // the display is off
        {
            memset(picture, 0, (size_t)pc_mode.width * sizeof(*picture));
            if (!pc_mode.interlace || (y & 1))
                pc_hblank();
            continue;
        }
        set_windows(y);
        for (int i = 0; i < SCREENS; ++i)
        {
            const unsigned int at = 0x114 + ((REG(0x112) >> color_bit[i]) & 1 ? 6 : 0);

            offset_on[i] = (REG(0x110) >> color_bit[i]) & 1;
            for (unsigned int k = 0; k < 3; ++k)            // red, green, blue
                offsets[i][k] = extend(REG(at + 2 * k), 9);
        }
        /* The screens that are on, in their order: the others cost nothing */
        for (int i = 0; i < BACK; ++i)
        {
            const int on = i == SPRITE ? 1 : i == RBG0 ? (REG(0x20) >> 4) & 1 : (REG(0x20) >> (i - NBG0)) & 1;

            if ((!on && !(i == NBG0 && (REG(0x20) & 0x20))) || (both && i > NBG0) || (only && !strchr(only, letters[i])))
                continue;
            memset(lines[i], 0, (size_t)pc_mode.width * sizeof(lines[i][0]));
            shown[count++] = i;
            if (i == SPRITE)
                draw_sprites(sprites, y);
            else if (i == RBG0)
                draw_rbg0(y);
            else if (i == NBG0 && (REG(0x20) & 0x20))
                draw_rbg1(y);
            else
                draw_nbg(i - NBG0, y);
        }
        for (int x = 0; x < pc_mode.width; ++x)
        {
            const dot       *best_dot = &back_dot, *next_dot = &back_dot;
            int             best = BACK, next = BACK, shadow = 0;
            unsigned int    color;

            /* (with equal priorities, the first screen of the list wins; priority 0: nothing there, as the back) */
            for (int n = 0; n < count; ++n)
            {
                const dot   *d = &lines[shown[n]][x];

                if (d->priority > best_dot->priority)
                {
                    next = best, next_dot = best_dot;
                    best = shown[n], best_dot = d;
                }
                else if (d->priority > next_dot->priority)
                    next = shown[n], next_dot = d;
            }
            if (best_dot->shadow == UNDER)      // not a color: what's under is half as bright
            {
                best = next, best_dot = next_dot;
                next = BACK, next_dot = &back_dot;
                shadow = (shadowed >> color_bit[best]) & 1;
            }
            else if (best_dot->shadow == ITSELF)
                shadow = 1;
            color = best_dot->color;
            if (best == blur && best_dot->blend)
                color = blurred(best, x, color);
            if (best_dot->blend && !cut_by_window(no_blend, x))
            {
                const int line = (with_line >> line_bit[best]) & 1;
                const int ratio = !(blend & 0x200) ? best_dot->ratio : line ? line_ratio & 31 :
                                  next == BACK ? (line_ratio >> 8) & 31 : next_dot->ratio;
                const unsigned int inserted_color = line && best_dot->line ? color_ram(line_base | (best_dot->line & 127), &msb) : line_color;
                unsigned int under = line ? inserted_color : next_dot->color;

                if (extended)
                {
                    const dot *third = &back_dot;

                    for (int n = 0; n < count; ++n)
                        if (shown[n] != best && shown[n] != next && lines[shown[n]][x].priority > third->priority)
                            third = &lines[shown[n]][x];
                    under = mix_under(next_dot, third, line, inserted_color);
                }
                else if (next == blur && !line)
                    under = blurred(next, x, under);
                color = mix(color, under, ratio, blend & 0x100);
            }
            if (offset_on[best])        // the color offset A or B
            {
                unsigned int out = 0;

                for (unsigned int k = 0; k < 3; ++k)
                {
                    const int c = (int)((color >> (16 - 8 * k)) & 255) + offsets[best][k];

                    out = out << 8 | (unsigned int)(c < 0 ? 0 : c > 255 ? 255 : c);
                }
                color = out;
            }
            picture[x] = shadow ? (color >> 1) & 0x7F7F7F : color;
        }
        if (!pc_mode.interlace || (y & 1))      // (a line of the TV is 2 of the picture: one each time)
            pc_hblank();
    }
}

void                    pc_vdp2_trace(void)
{
    fprintf(stderr, "VDP2:");
    for (unsigned int i = 0; i < 0x120; i += 2)
        fprintf(stderr, "%s%04X", i % 32 == 0 ? "\n  " : " ", REG(i));
    fprintf(stderr, "\n");
}
