/*
** Jo Engine on PC: a level file (.JOL) put in the order of this CPU.
**
** As for the models (pc_model.c): jo reads the sections of the file as structures, their numbers have their high byte
** first. They're swapped once, in place, when the file is loaded. What each section holds isn't written here: it comes
** from the schema of the format (Compiler/COMMON/jo_level/schema.py), by way of pc_level_swap.h (jo_level gen makes it).
*/
#include "../jo/pc.h"
#include <string.h>

/* A section: the types of the fields of its header and of its records, in their order (1, 2 or 4 bytes each, aligned on its
   size as in a structure), then its arrays */
typedef struct { unsigned char at, bytes, count_at, count_bytes, squared; } array;  // in the header: where its offset and its count are
typedef struct { char id[5]; const char *header, *record; array arrays[4]; } section;

#include "pc_level_swap.h"

#define HEADER          16
#define ENTRY           24

static unsigned int     word(const unsigned char *p) { return *(const unsigned int *)p; }
static unsigned int     half(const unsigned char *p) { return *(const unsigned short *)p; }

/* The fields of a header or of a record of this size (an older file: shorter than the engine's, the last ones aren't there) */
static void             fields(unsigned char *p, const char *types, const unsigned int size)
{
    unsigned int        at = 0;

    for (; *types; ++types)
    {
        const unsigned int bytes = (unsigned int)(*types - '0');

        at = (at + bytes - 1) & ~(bytes - 1);
        if (at + bytes > size)
            return;
        if (bytes == 2)
            __jo_pc_swap16(p + at, 1);
        else if (bytes == 4)
            __jo_pc_swap32(p + at, 1);
        at += bytes;
    }
}

/* The numbers of a level file in this computer's order, section by section, from the table that gen.py writes */
void                    __jo_pc_level(unsigned char *data, const unsigned int size)
{
    unsigned int        n;

    if (size < HEADER || memcmp(data, "JOLV", 4) != 0)
        return;
    fields(data, FILE_FIELDS, HEADER);
    for (n = 0; n < word(data + 12) && HEADER + (n + 1) * ENTRY <= size; ++n)
    {
        unsigned char           *e = data + HEADER + n * ENTRY, *p;
        const section           *s;
        char                    id[4];
        unsigned int            bytes, header, record;

        memcpy(id, e, 4);
        fields(e, ENTRY_FIELDS, ENTRY);
        if (word(e + 8) > size || word(e + 12) > size - word(e + 8))
            return;     // (a damaged file: jo refuses it)
        p = data + word(e + 8);
        bytes = word(e + 12);
        header = half(e + 16);
        record = half(e + 18);
        for (s = sections; s->id[0] && memcmp(s->id, id, 4) != 0; ++s)
            ;
        if (!s->id[0] || header > bytes)
            continue;
        fields(p, s->header, header);
        for (unsigned int i = 0; record != 0 && i < word(e + 20) && header + (i + 1) * record <= bytes; ++i)
            fields(p + header + i * record, s->record, record);
        for (const array *a = s->arrays; a->bytes && a->at + 4u <= header && a->count_at + (unsigned int)a->count_bytes <= header; ++a)
        {
            const unsigned int  from = word(p + a->at), once = a->count_bytes == 2 ? half(p + a->count_at) : word(p + a->count_at);
            const unsigned long long count = a->squared ? (unsigned long long)once * once : once;

            if (from > bytes || count > (bytes - from) / a->bytes)
                continue;
            if (a->bytes == 2)
                __jo_pc_swap16(p + from, (unsigned int)count);
            else
                __jo_pc_swap32(p + from, (unsigned int)count);
        }
    }
}
