/** @file pc_vdp1.c
 *  @brief The VDP1 in software: reads the command table jo wrote in its VRAM and draws it.
 *
 *  Drawn the way the chip does: a quad A B C D is a fan of lines, each from a point of the edge A-D to the point
 *  opposite on the edge B-C, one texture row per line. That's why its textures bend as they do, and it's kept: the
 *  game is made for that look. A second pixel is drawn at each diagonal step of a line (the chip's own anti-aliasing),
 *  so neighbouring lines leave no hole.
 *
 *  In the modes of 640 and 704 dots its pixels are bytes, numbers of color only: no gouraud, no half transparency.
 *
 *  Not done: the time the chip takes.
 */
#include <stdio.h>
#include <string.h>
#include "pc_internal.h"

#define VRAM            ((const unsigned char *)0x25C00000)
#define VRAM_MASK       0x7FFFFu

/* The command, as jo's jo_vdp1_command on a PC: each pair of 16 bits fields is swapped (jo writes them two by two, as one
   word with the first in its high half) */
typedef struct
{
    unsigned short      link, ctrl;
    unsigned short      colr, pmod;
    unsigned short      size, srca;
    short               p[4][2];        // y, x of A, B, C, D
    unsigned short      reserved, grda;
} command;

typedef struct { int left, top, right, bottom; } rectangle;

typedef struct
{
    const command       *c;
    int                 width, height;  // of the texture; 0: none
    unsigned int        texture;
    int                 gouraud[4][3];  // red, green, blue of A, B, C, D
    int                 shaded;
} drawing;

_Bool                   pc_vdp1_trace = 0;     // the commands written on the console (--trace V)
static pc_vdp1_frame    *frame;
static int              frame_lines;
static rectangle        system_clip, user_clip;
static int              origin_x, origin_y;
static struct { int commands, polygons, textured, lines, clipped, unknown; } count;

static int              max(int a, int b) { return a > b ? a : b; }
static int              absolute(int a) { return a < 0 ? -a : a; }

static unsigned short   vram16(unsigned int at)
{
    return *(const unsigned short *)(VRAM + (at & VRAM_MASK & ~1u));
}

/* A texel's color. Returns 0 when it isn't drawn */
static int              texel(const drawing *d, int u, int v, unsigned short *color)
{
    const unsigned int  pmod = d->c->pmod, i = (unsigned int)(v * d->width + u);
    const int           transparent = !(pmod & 0x40);   // SPD
    const int           end_codes = !(pmod & 0x80);     // ECD
    unsigned int        t;

    switch ((pmod >> 3) & 7)
    {
    case 0: // 16 colors, a bank
    case 1: // 16 colors, a table
        t = VRAM[(d->texture + (i >> 1)) & VRAM_MASK];
        t = (i & 1) ? t & 15 : t >> 4;
        if ((transparent && t == 0) || (end_codes && t == 15))
            return 0;
        *color = ((pmod >> 3) & 7) == 0 ? (unsigned short)((d->c->colr & 0xFFF0) | t) : vram16(d->c->colr * 8u + t * 2);
        return 1;
    case 2: // 64, 128 and 256 colors, a bank
    case 3:
    case 4:
        t = VRAM[(d->texture + i) & VRAM_MASK];
        if ((transparent && t == 0) || (end_codes && t == 255))
            return 0;
        t &= ((pmod >> 3) & 7) == 2 ? 63 : ((pmod >> 3) & 7) == 3 ? 127 : 255;
        *color = (unsigned short)((d->c->colr & (((pmod >> 3) & 7) == 2 ? 0xFFC0 : ((pmod >> 3) & 7) == 3 ? 0xFF80 : 0xFF00)) | t);
        return 1;
    default: // RGB
        t = vram16(d->texture + i * 2);
        if ((transparent && !(t & 0xC000)) || (end_codes && t == 0x7FFF))
            return 0;
        *color = (unsigned short)t;
        return 1;
    }
}

/* A pixel in the frame buffer, if nothing cuts it out: the clippings, then the mesh (one pixel in two). PMOD, the draw mode
   of the command, says how: the gouraud adds the shade's distance from 16 to each part of the color, then the pixel is
   written as it is, darkened, or mixed half and half with what's there */
static void             plot(const drawing *d, int x, int y, unsigned short color, const int shade[3])
{
    const unsigned int  pmod = d->c->pmod;
    unsigned short      *to;

    if (x < 0 || y < 0 || x > system_clip.right || y > system_clip.bottom || x >= frame->stride || y >= frame_lines)
        return;
    if (pmod & 0x400)   // the user's rectangle: inside it, or outside
    {
        const int inside = x >= user_clip.left && x <= user_clip.right && y >= user_clip.top && y <= user_clip.bottom;

        if (inside == ((pmod & 0x200) != 0))
            return;
    }
    if ((pmod & 0x100) && ((x ^ y) & 1))    // mesh
        return;
    to = &frame->pixels[y * frame->stride + x];
    if (frame->bytes)
    {
        *to = color & 255;
        return;
    }
    if (pmod & 0x8000)  // only the top bit of what's there: a mark for the VDP2 (a shadow, a window)
    {
        *to |= 0x8000;
        return;
    }
    if (d->shaded && (color & 0x8000))
    {
        unsigned short lit = 0x8000;

        for (int k = 0; k < 3; ++k)
        {
            int v = ((color >> (5 * k)) & 31) + (shade[k] >> 16) - 16;

            lit |= (unsigned short)((v < 0 ? 0 : v > 31 ? 31 : v) << (5 * k));
        }
        color = lit;
    }
    switch (pmod & 3)
    {
    case 1: // shadow: what's there, half as bright
        if (*to & 0x8000)
            *to = (unsigned short)(((*to >> 1) & 0x3DEF) | 0x8000);
        return;
    case 2: // half luminance
        *to = (color & 0x8000) ? (unsigned short)(((color >> 1) & 0x3DEF) | 0x8000) : color;
        return;
    case 3: // half transparent, over what's drawn already
        if ((*to & 0x8000) && (color & 0x8000))
            color = (unsigned short)((((color & 0x7BDE) >> 1) + ((*to & 0x7BDE) >> 1)) | 0x8000);
        break;
    }
    *to = color;
}

/* A line of a quad (or of a polyline). v: its texture row, -1: a plain color */
static void             line(const drawing *d, int x0, int y0, int x1, int y1, int v, const int from[3], const int to[3])
{
    const int   dx = absolute(x1 - x0), dy = absolute(y1 - y0), n = max(dx, dy);
    const int   sx = x1 < x0 ? -1 : 1, sy = y1 < y0 ? -1 : 1;
    const int   flip = (d->c->ctrl >> 4) & 1;
    int         error = 2 * (dx > dy ? dy : dx) - n, x = x0, y = y0;
    int         shade[3], step[3];

    ++count.lines;
    for (int k = 0; k < 3; ++k)
    {
        shade[k] = from[k];
        step[k] = n > 0 ? (to[k] - from[k]) / n : 0;
    }
    for (int i = 0; i <= n; ++i)
    {
        unsigned short  color = d->c->colr;
        int             drawn = 1;

        if (v >= 0)
        {
            int u = (int)(((long long)i * 2 + 1) * d->width / (2 * (n + 1)));

            drawn = texel(d, flip ? d->width - 1 - u : u, v, &color);
        }
        if (drawn)
            plot(d, x, y, color, shade);
        if (i == n)
            break;
        if (error >= 0 && dx != dy)
        {
            /* A diagonal step: its corner too. On the same side for a flat line and a steep one: between two lines of a
               polygon, one a little under 45 degrees and the next a little over, a hole is left otherwise */
            if (sx == sy) x += sx; else y += sy;
            if (drawn)
                plot(d, x, y, color, shade);
            if (sx == sy) y += sy; else x += sx;
            error -= 2 * n;
        }
        else if (dx == dy)
        {
            if (sx == sy) x += sx; else y += sy;
            if (drawn)
                plot(d, x, y, color, shade);
            if (sx == sy) y += sy; else x += sx;
        }
        else if (dx > dy)
            x += sx;
        else
            y += sy;
        error += 2 * (dx > dy ? dy : dx);
        for (int k = 0; k < 3; ++k)
            shade[k] += step[k];
    }
}

static int              between(int a, int b, int i, int n)
{
    /* a to b in n steps, rounded to the nearest */
    const long long t = (long long)(b - a) * i * 2;

    return n == 0 ? a : a + (int)((t + (t < 0 ? -n : n)) / (2 * n));
}

/* A quad as the chip makes it: lines from the edge A-D to the edge B-C, one row of the texture each. Where the quad is taller
   than its texture a row is drawn many times, where it's smaller some are skipped */
static void             quad(const drawing *d, int q[4][2])
{
    int         n = 0, left = q[0][0], right = left, top = q[0][1], bottom = top;
    const int   flip = (d->c->ctrl >> 5) & 1;

    for (int k = 0; k < 4; ++k)
    {
        left = q[k][0] < left ? q[k][0] : left;
        right = max(right, q[k][0]);
        top = q[k][1] < top ? q[k][1] : top;
        bottom = max(bottom, q[k][1]);
    }
    if (right < 0 || bottom < 0 || left > system_clip.right || top > system_clip.bottom)
    {
        ++count.clipped;
        return;
    }
    /* As many lines as the longest step along the two edges the lines go between */
    n = max(max(absolute(q[3][0] - q[0][0]), absolute(q[3][1] - q[0][1])), max(absolute(q[2][0] - q[1][0]), absolute(q[2][1] - q[1][1])));
    for (int i = 0; i <= n; ++i)
    {
        int from[3], to[3], v = -1;

        for (int k = 0; k < 3; ++k)
        {
            from[k] = between(d->gouraud[0][k] << 16, d->gouraud[3][k] << 16, i, n);
            to[k] = between(d->gouraud[1][k] << 16, d->gouraud[2][k] << 16, i, n);
        }
        if (d->width > 0)
        {
            v = (int)(((long long)i * 2 + 1) * d->height / (2 * (n + 1)));
            v = flip ? d->height - 1 - v : v;
        }
        line(d, between(q[0][0], q[3][0], i, n), between(q[0][1], q[3][1], i, n), between(q[1][0], q[2][0], i, n),
             between(q[1][1], q[2][1], i, n), v, from, to);
    }
}

/* A command that draws. All of them end as 4 corners, A B C D: a sprite's are found from its size, or from its zoom point */
static void             draw_command(const command *c, int type)
{
    drawing     d = {.c = c};
    int         q[4][2];

    for (int k = 0; k < 4; ++k)
    {
        q[k][0] = c->p[k][1] + origin_x;
        q[k][1] = c->p[k][0] + origin_y;
    }
    d.shaded = (c->pmod & 4) != 0;
    if (d.shaded)
        for (int k = 0; k < 4; ++k)
        {
            const unsigned short g = vram16(c->grda * 8u + (unsigned int)k * 2);

            d.gouraud[k][0] = g & 31;
            d.gouraud[k][1] = (g >> 5) & 31;
            d.gouraud[k][2] = (g >> 10) & 31;
        }
    if (type < 4)
    {
        d.width = ((c->size >> 8) & 63) * 8;
        d.height = c->size & 255;
        d.texture = c->srca * 8u;
        if (d.width == 0 || d.height == 0)
            return;
        ++count.textured;
    }
    else
        ++count.polygons;
    if (type == 0)      // a normal sprite: A, and its texture's size
    {
        q[1][0] = q[2][0] = q[0][0] + d.width - 1;
        q[1][1] = q[0][1];
        q[2][1] = q[3][1] = q[0][1] + d.height - 1;
        q[3][0] = q[0][0];
    }
    else if (type == 1) // a scaled one: A and C, or a zoom point and its size on the screen
    {
        const int zoom = (c->ctrl >> 8) & 15;

        if (zoom != 0)
        {
            const int w = c->p[1][1], h = c->p[1][0];
            const int x = q[0][0] - ((zoom & 3) == 2 ? w / 2 : (zoom & 3) == 3 ? w : 0);
            const int y = q[0][1] - ((zoom >> 2) == 2 ? h / 2 : (zoom >> 2) == 3 ? h : 0);

            q[0][0] = x;
            q[0][1] = y;
            q[2][0] = x + w;
            q[2][1] = y + h;
        }
        q[1][0] = q[2][0];
        q[1][1] = q[0][1];
        q[3][0] = q[0][0];
        q[3][1] = q[2][1];
    }
    if (type >= 5)      // a polyline (its 4 edges) or a line
    {
        for (int k = 0; k < (type == 6 ? 1 : 4); ++k)
        {
            int from[3], to[3];

            for (int i = 0; i < 3; ++i)
            {
                from[i] = d.gouraud[k][i] << 16;
                to[i] = d.gouraud[(k + 1) & 3][i] << 16;
            }
            line(&d, q[k][0], q[k][1], q[(k + 1) & 3][0], q[(k + 1) & 3][1], -1, from, to);
        }
        return;
    }
    quad(&d, q);
}

/* A whole frame: the command table read from its start, from jump to jump, until the end mark. The commands that draw nothing
   set the clippings and the place of 0, 0 for the next ones */
void                    pc_vdp1_draw(pc_vdp1_frame *to)
{
    const _Bool  bytes = *(volatile unsigned short *)0x25D00000ull & 1, dense = (*(volatile unsigned short *)0x25D00002ull >> 3) & 1;
    const int    stride = bytes ? 1024 : 512;
    unsigned int at = 0, back = 0;

    frame = to;
    frame_lines = dense ? 512 : 256;
    /* What's on the screen is emptied; what's beside it stays, as on the chip, unless the mode has changed */
    if (to->stride != stride || to->bytes != bytes || to->dense != dense)
        memset(to->pixels, 0, sizeof(to->pixels));
    to->stride = stride;
    to->bytes = bytes;
    to->dense = dense;
    to->turned = !bytes && (*(volatile unsigned short *)0x25D00000ull & 2);
    for (int y = 0; y < frame_lines; ++y)
        memset(to->pixels + y * stride, 0, (size_t)(pc_mode.width < stride ? pc_mode.width : stride) * sizeof(to->pixels[0]));
    memset(&count, 0, sizeof(count));
    system_clip = (rectangle){0, 0, pc_mode.width - 1, frame_lines - 1};
    user_clip = system_clip;
    origin_x = origin_y = 0;
    /* (a limit: a table whose jumps go round would never end) */
    for (int n = 0; n < 16384; ++n)
    {
        const command       *c = (const command *)(VRAM + (at & VRAM_MASK));
        const unsigned int  next = at + 32;

        if (c->ctrl & 0x8000)
            break;
        if (!(c->ctrl & 0x4000))    // (0x4000: the command itself is skipped, its jump isn't)
        {
            const int type = c->ctrl & 15;

            ++count.commands;
            if (pc_vdp1_trace)
                fprintf(stderr, "%05X %04X link %04X pmod %04X colr %04X srca %04X size %04X  %d,%d %d,%d %d,%d %d,%d  grda %04X\n", at, c->ctrl,
                        c->link, c->pmod, c->colr, c->srca, c->size, c->p[0][1], c->p[0][0], c->p[1][1], c->p[1][0], c->p[2][1], c->p[2][0],
                        c->p[3][1], c->p[3][0], c->grda);
            if (type <= 7)
                draw_command(c, type == 3 ? 2 : type == 7 ? 5 : type);
            else if (type == 8 || type == 11)
                user_clip = (rectangle){c->p[0][1], c->p[0][0], c->p[2][1], c->p[2][0]};
            else if (type == 9)
                system_clip = (rectangle){0, 0, c->p[2][1], c->p[2][0]};
            else if (type == 10)
            {
                origin_x = c->p[0][1];
                origin_y = c->p[0][0];
            }
            else
                ++count.unknown;
        }
        switch ((c->ctrl >> 12) & 3)
        {
        case 0: at = next; break;
        case 1: at = c->link * 8u; break;
        case 2: back = next; at = c->link * 8u; break;
        case 3: at = back; break;
        }
    }
}

const char              *pc_vdp1_report(void)
{
    static char text[160];

    snprintf(text, sizeof(text), "%d commands, %d plain polygons, %d textured, %d lines, %d off the screen, %d unknown", count.commands,
             count.polygons, count.textured, count.lines, count.clipped, count.unknown);
    return text;
}
