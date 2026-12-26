/*
** Jo Engine on PC: a model file (.JOM) put in the order of this CPU.
**
** jo uses the data of the file as they are, as structures: their numbers have their high byte first, as the
** SH-2 has them. Here they're swapped once, in place, before jo reads them. Not the names, nor what's in bytes.
** Once: the byte 6 of the file, always 0 (jo_model.py), says that it's done.
** What each chunk holds: jo/model.h (the structures "the same layout as the file"), Compiler/COMMON/jo_model.py.
*/
#include "../jo/pc.h"
#include "pc_internal.h"
#include <string.h>

#define HEADER  24      // "JOM1", the version (jo reads its bytes), the center and the radius (4 x 32 bits)
#define SHORT_AT(P)     (*(const unsigned short *)(P))
#define WORD_AT(P)      (*(const unsigned int *)(P))

/* A number of the file, not swapped yet */
static unsigned int     file_word(const unsigned char *p)
{
    return ((unsigned int)p[0] << 24 | (unsigned int)p[1] << 16 | (unsigned int)p[2] << 8 | p[3]);
}

/* The count of a chunk, 0 if there's none (before anything's swapped) */
static unsigned int     count_of(const unsigned char *data, const unsigned int size, const char *tag)
{
    unsigned int        at;

    for (at = HEADER; at + 12 <= size && memcmp(data + at, "END ", 4) != 0; at += 8 + file_word(data + at + 4))
    {
        if (file_word(data + at + 4) > size - at - 8)
            break;
        if (memcmp(data + at, tag, 4) == 0)
            return (file_word(data + at + 8));
    }
    return (0);
}

/* A texture of a "TIMG" chunk: its header, after its name (width, height, format, 0) */
void                    __jo_pc_model_texture_header(unsigned char *entry)
{
    __jo_pc_swap16(entry + 16, 4);
}

/* Its pixels: RGB, or (format 1) a table of 16 colors, then 4 bits a pixel: bytes, as they are */
void                    __jo_pc_model_texture_pixels(const unsigned char *entry, void *pixels, const unsigned int size)
{
    __jo_pc_swap16(pixels, SHORT_AT(entry + 20) == 1 ? 16 : size / 2);
}

/* n records of `bytes` bytes. In each, from its byte `skip` (what's before: a name, bytes): `shorts` values of 16 bits,
   then `words` of 32 bits */
static void             records(unsigned char *p, unsigned int n, const unsigned int bytes, const unsigned int skip,
                                const unsigned int shorts, const unsigned int words)
{
    for (; n > 0; --n, p += bytes)
    {
        __jo_pc_swap16(p + skip, shorts);
        __jo_pc_swap32(p + skip + shorts * 2, words);
    }
}

/* The keys of the animations, or the frames of the vertex animations: `stride` bytes each, `words` values of 32 bits,
   then `shorts` of 16 bits (then bytes). headers: theirs, swapped already (28 bytes each: how many keys, where) */
static void             keys(unsigned char *chunk, const unsigned int size, const unsigned char *headers, const unsigned int count,
                             const unsigned int words, const unsigned int shorts, const unsigned int stride)
{
    unsigned int        i;
    unsigned int        k;

    for (i = 0; i < count; ++i, headers += 28)
    {
        const unsigned int      n = SHORT_AT(headers + 16);
        const unsigned int      offset = WORD_AT(headers + 24);

        if (stride == 0 || offset > size || n > (size - offset) / stride)
            return; // (a wrong file: jo refuses it)
        for (k = 0; k < n; ++k)
        {
            __jo_pc_swap32(chunk + offset + k * stride, words);
            __jo_pc_swap16(chunk + offset + k * stride + words * 4, shorts);
        }
    }
}

/* The textures in the file */
static void             textures(unsigned char *entry, const unsigned char *end, unsigned int n)
{
    unsigned int        bytes;

    for (; n > 0 && entry + 24 <= end; --n, entry += 24 + bytes)
    {
        __jo_pc_model_texture_header(entry);
        bytes = (unsigned int)SHORT_AT(entry + 16) * SHORT_AT(entry + 18);
        bytes = ((SHORT_AT(entry + 20) == 1 ? 32 + bytes / 2 : bytes * 2) + 3) & ~3u;
        if (bytes > (unsigned int)(end - (entry + 24)))
            return;
        __jo_pc_model_texture_pixels(entry, entry + 24, bytes);
    }
}

/* The numbers of a model file in this computer's order, block by block. The textures are done as they're read (below) */
void                    __jo_pc_model(unsigned char *data, const unsigned int size)
{
    const unsigned int  points = size >= HEADER ? count_of(data, size, "PNTS") : 0;
    const unsigned int  polygons = size >= HEADER ? count_of(data, size, "QUAD") : 0;
    const unsigned int  bones = size >= HEADER ? count_of(data, size, "BONE") : 0;
    unsigned int        at;
    unsigned int        chunk;
    unsigned int        n;
    unsigned char       *p;

#define IS(TAG)         (memcmp(p, (TAG), 4) == 0)
#define FITS(BYTES)     (n <= (chunk - 4) / (BYTES))
    if (size < HEADER || memcmp(data, "JOM1", 4) != 0 || data[6] != 0)
        return;
    data[6] = 1;
    __jo_pc_swap32(data + 8, 4);
    for (at = HEADER; at + 8 <= size; at += 8 + chunk)
    {
        p = data + at;
        chunk = file_word(p + 4);
        __jo_pc_swap32(p + 4, 1);
        if (IS("END ") || (chunk & 3) || chunk > size - at - 8)
            return;
        if (chunk < 4)
            continue;
        n = file_word(p + 8);
        __jo_pc_swap32(p + 8, 1);
        if ((IS("PNTS") || IS("NTAB") || IS("VCOL")) && FITS(12))
            __jo_pc_swap32(p + 12, n * 3);
        else if (IS("QUAD") && FITS(20))
        {
            unsigned int        i;

            for (i = 0; i < n; ++i)
            {
                __jo_pc_swap32(p + 12 + i * 20, 3);         // the normal
                __jo_pc_swap16(p + 12 + i * 20 + 12, 4);    // the vertices
            }
        }
        else if (IS("QMAT") || IS("MLUT") || IS("CNRM") || IS("MPAL") || IS("GOUR"))
            __jo_pc_swap16(p + 12, (chunk - 4) / 2);
        else if (IS("MATL") && FITS(32))
            records(p + 12, n, 32, 20, 2, 2);               // (after its name and its color)
        else if (IS("GRUP") && FITS(24))
            records(p + 12, n, 24, 16, 4, 0);
        else if (IS("BONE") && FITS(32))
            records(p + 12, n, 32, 16, 2, 3);
        else if (IS("SKIN") && FITS(8))
        {
            records(p + 12, n, 8, 0, 1, 0);                 // the point, then its 2 bones (bytes)
            records(p + 12, n, 8, 4, 2, 0);                 // the weight
        }
        else if (IS("ANIM") && FITS(28))
        {
            records(p + 12, n, 28, 16, 4, 1);
            keys(p + 8, chunk, p + 12, n, 3, bones * 3, (12 + bones * 6 + 3) & ~3u);
        }
        else if (IS("MRPH") && chunk >= 8 && n <= (chunk - 8) / 28)
        {
            __jo_pc_swap16(p + 12, 2);                      // the shift, the flags (1: with normals, bytes)
            records(p + 16, n, 28, 16, 4, 1);
            keys(p + 8, chunk, p + 16, n, 0, points * 3,
                 (points * 6 + ((SHORT_AT(p + 14) & 1) ? polygons : 0) + 3) & ~3u);
        }
        else if (IS("TIMG"))
            textures(p + 12, p + 8 + chunk, n);
    }
#undef IS
#undef FITS
}
