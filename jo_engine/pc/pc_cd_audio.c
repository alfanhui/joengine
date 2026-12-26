/** @file pc_cd_audio.c
 *  @brief The music tracks of the CD (jo_audio_play_cd_track()): read from the files beside the disc image.
 *
 *  A CD has a data track, the game's files, then the music, one track each. An image of it is made of several files, and a
 *  small text, the cue sheet, says what's where: game.cue beside game.iso. The same as for an emulator or a burnt disc:
 *  jo's JoEngineCueMaker writes it. Two sorts of tracks in it, and both are read here:
 *    FILE "MUSIC.WAV" WAVE       a sound file for a track
 *    FILE "game.bin" BINARY      the whole CD in a file: each sector has 2352 bytes, 1/75 of a second of sound
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc_internal.h"

#define SECTOR          2352            // 588 samples of 16 bits, left and right
#define FIRST_FAD       150             // (a place on a CD is counted from 2 seconds before its first sector)
#define MOST_TRACKS     99

typedef struct { char *file; long at; unsigned int sectors, fad; } track;

static track            tracks[MOST_TRACKS + 1];
static int              track_count = 0;

static FILE             *playing = NULL;
static int              now, first, last, left;     // tracks; left: times to play them again
static unsigned int     sector;                     // in the track
static unsigned int     byte;                       // in the sector
static unsigned char    data[SECTOR];

/* Where the samples of a WAV start, and how many bytes they are */
static bool             find_samples(FILE *f, long *at, unsigned int *bytes)
{
    unsigned char       h[8];

    if (fseek(f, 12, SEEK_SET) != 0)
        return false;
    while (fread(h, 1, 8, f) == 8)
    {
        const unsigned int size = h[4] | (unsigned int)h[5] << 8 | (unsigned int)h[6] << 16 | (unsigned int)h[7] << 24;

        if (memcmp(h, "data", 4) == 0)
        {
            *at = ftell(f);
            *bytes = size;
            return true;
        }
        if (fseek(f, (long)(size + (size & 1)), SEEK_CUR) != 0)
            return false;
    }
    return false;
}

/* The end of a track that goes to the end of its file */
static void             measure(track *t, bool wave)
{
    FILE                *f = t->file != NULL ? pc_file_open(t->file, "rb") : NULL;
    unsigned int        bytes = 0;

    if (f == NULL)
        return;
    if (!wave)
    {
        fseek(f, 0, SEEK_END);
        bytes = (unsigned int)(ftell(f) - t->at);
    }
    else if (!find_samples(f, &t->at, &bytes))
        bytes = 0;
    t->sectors = bytes / SECTOR;
    fclose(f);
}

void                    pc_cd_open(const char *image)
{
    char                name[PC_PATH], line[600], folder[PC_PATH] = "", file[PC_PATH + 600] = "";
    bool                wave = false, audio = false;
    int                 number = 0;
    unsigned int        fad = FIRST_FAD;
    const size_t        length = strlen(image);
    FILE                *cue;

    if (length < 4 || length >= sizeof(name))
        return;
    memcpy(name, image, length + 1);
    memcpy(name + length - 4, ".cue", 4);
    if ((cue = pc_file_open(name, "r")) == NULL)
        return;     // (no music on this disc)
    for (size_t i = length; i-- > 0;)
        if (name[i] == '/' || name[i] == '\\')
        {
            memcpy(folder, name, i + 1);
            folder[i + 1] = 0;
            break;
        }
    while (fgets(line, sizeof(line), cue) != NULL)
    {
        char            *text = line + strspn(line, " \t"), *quote, *end;
        int             m, s, f, kind;

        if (strncmp(text, "FILE", 4) == 0 && (quote = strchr(text, '"')) != NULL && (end = strchr(quote + 1, '"')) != NULL)
        {
            *end = 0;
            snprintf(file, sizeof(file), "%s%s", folder, quote + 1);
            wave = strstr(end + 1, "WAVE") != NULL;
        }
        else if (sscanf(text, "TRACK %d", &number) == 1)
        {
            audio = strstr(text, "AUDIO") != NULL;
            if (number < 1 || number > MOST_TRACKS)
                break;
        }
        else if (audio && sscanf(text, "INDEX %d %d:%d:%d", &kind, &m, &s, &f) == 4 && kind == 1)
        {
            track       *t = &tracks[number];

            t->file = malloc(strlen(file) + 1);
            if (t->file == NULL)
                break;
            strcpy(t->file, file);
            t->at = wave ? 0 : (long)((m * 60 + s) * 75 + f) * SECTOR;
            /* The one before ended there, in the same file */
            if (number > 1 && !wave && t[-1].file != NULL && strcmp(t[-1].file, file) == 0)
                t[-1].sectors = (unsigned int)((t->at - t[-1].at) / SECTOR);
            measure(t, wave);
            track_count = number;
        }
    }
    fclose(cue);
    for (int i = 2; i <= track_count; ++i)
    {
        tracks[i].fad = fad;
        fad += tracks[i].sectors;
    }
}

/* (the sound card's lock is held) */
static bool             go_to(int t, unsigned int s)
{
    if (playing != NULL)
        fclose(playing);
    playing = t >= 1 && t <= track_count && tracks[t].sectors > 0 ? pc_file_open(tracks[t].file, "rb") : NULL;
    now = t;
    sector = s;
    byte = SECTOR;
    return playing != NULL && fseek(playing, tracks[t].at + (long)s * SECTOR, SEEK_SET) == 0;
}

static void             stop(void)
{
    if (playing != NULL)
        fclose(playing);
    playing = NULL;
}

void                    __jo_pc_cd_play(int from, int to, unsigned int fad, int repeat)
{
    pc_audio_lock();
    first = from;
    last = to;
    left = repeat;
    if (fad == 0)
        go_to(from, 0);
    else        // (from the place where it was paused)
        for (int t = from; t <= to && t <= track_count; ++t)
            if (fad >= tracks[t].fad && fad < tracks[t].fad + tracks[t].sectors)
                go_to(t, fad - tracks[t].fad);
    pc_audio_unlock();
}

void                    __jo_pc_cd_pause(void)
{
    pc_audio_lock();
    stop();
    pc_audio_unlock();
}

_Bool                   __jo_pc_cd_playing(unsigned int *fad)
{
    bool                yes;

    pc_audio_lock();
    yes = playing != NULL;
    if (fad != NULL && now >= 1 && now <= track_count)
        *fad = tracks[now].fad + sector;
    pc_audio_unlock();
    return yes;
}

/* The next samples (the lock is held). false: no music now */
_Bool                   pc_cd_audio(short *out, int count)
{
    if (playing == NULL)
        return false;
    for (int i = 0; i < count; ++i)
    {
        if (byte == SECTOR && playing != NULL)
        {
            if (sector >= tracks[now].sectors)      // the next track, or the first one again
            {
                if (now < last)
                    go_to(now + 1, 0);
                else if (left != 0)
                {
                    left -= left != 15;             // (15: for ever)
                    go_to(first, 0);
                }
                else
                    stop();
            }
            if (playing != NULL)
            {
                const size_t n = fread(data, 1, SECTOR, playing);

                memset(data + n, 0, SECTOR - n);
                ++sector;
                byte = 0;
            }
        }
        if (playing == NULL)
        {
            out[i * 2] = out[i * 2 + 1] = 0;
            continue;
        }
        out[i * 2] = (short)(data[byte] | data[byte + 1] << 8);
        out[i * 2 + 1] = (short)(data[byte + 2] | data[byte + 3] << 8);
        byte += 4;
    }
    return true;
}
