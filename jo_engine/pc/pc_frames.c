/** @file pc_frames.c
 *  @brief The rhythm of the frames, --timing, the pictures written on the disk, and jo's calls for the rumble (any system)
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "pc_internal.h"

static void             wait_until(double when)
{
    double              left;

    while ((left = when - pc_milliseconds()) > 0)
        if (left > 2)
            pc_sleep_1ms();
}

/* --timing: the milliseconds from a frame to the next, and those of work in it */
#define TIMED           36000
static float            gaps[TIMED], work[TIMED];
static int              timed = 0;

/* The next frame. On a screen of about 60 Hz, when the screen has just been refreshed: each picture is then shown once. With
   a clock of our own, however exact, the two drift apart, and now and then a picture is shown twice or never (a judder). On
   another screen (144 Hz...), our clock: the game must run at 60 */
static double           last = 0;       // when the last one started

double                  pc_frame_started(void)
{
    return last;
}

void                    pc_frame_wait(void)
{
    static int          follow = -1;
    const double        asked = pc_milliseconds();
    double              now;

    if (follow < 0)
    {
        follow = pc_window_is_60hz();
        last = asked;
    }
    if (follow)
    {
        pc_window_wait_screen();
        now = pc_milliseconds();
        if (now - last < 13)    // (it didn't wait: another way of showing windows)
            wait_until(last + 1000.0 / 60);
        now = pc_milliseconds();
    }
    else
    {
        wait_until(last + 1000.0 / 60);
        now = pc_milliseconds();
        if (now - (last + 1000.0 / 60) < 4)     // (a little late: the next one is on time all the same)
            now = last + 1000.0 / 60;
    }
    if (timed < TIMED)
    {
        gaps[timed] = (float)(now - last);
        work[timed++] = (float)(asked - last);
    }
    last = now;
}

static int              by_size(const void *a, const void *b)
{
    const float         x = *(const float *)a, y = *(const float *)b;

    return x < y ? -1 : x > y;
}

/* --timing. Uneven: a frame shown for more or less than one turn of a screen of 60 Hz */
void                    pc_frame_timing(void)
{
    int                 uneven = 0;

    if (timed < 100)
        return;
    for (int i = 0; i < timed; ++i)
        uneven += gaps[i] < 13 || gaps[i] > 20;
    qsort(gaps, (size_t)timed, sizeof(*gaps), by_size);
    qsort(work, (size_t)timed, sizeof(*work), by_size);
    fprintf(stderr, "PC: %d frames, %d uneven (under 13 or over 20 ms). From one to the next: %.2f ms, 1 in 100 over %.2f, "
            "longest %.2f. Work: %.2f, 1 in 100 over %.2f, longest %.2f\n", timed, uneven, gaps[timed / 2],
            gaps[timed - 1 - timed / 100], gaps[timed - 1], work[timed / 2], work[timed - 1 - timed / 100], work[timed - 1]);
}

void                    pc_write_bmp(const char *file, const unsigned int *picture, int width, int height)
{
    /* The two headers of a .bmp, 54 bytes as 16 bits values: its size, where the picture starts, then the picture's width,
       height (less than 0: from the top) and bits a pixel */
    const unsigned int  bytes = (unsigned int)(width * height) * 4, size = 54 + bytes, down = (unsigned int)-height;
    const unsigned short head[27] = {0x4D42, (unsigned short)size, (unsigned short)(size >> 16), 0, 0, 54, 0, 40, 0,
                                     (unsigned short)width, 0, (unsigned short)down, (unsigned short)(down >> 16), 1, 32};
    FILE                *f = fopen(file, "wb");

    if (f == NULL)
    {
        fprintf(stderr, "PC: can't write %s\n", file);
        return;
    }
    fwrite(head, sizeof(head), 1, f);
    fwrite(picture, 1, bytes, f);
    fclose(f);
}

_Bool                   __jo_pc_has_rumble(int player);     // (jo/pc.h. In pc_machine.c, which knows the players)
static pc_rumble        rumble[2];      // each player's

void                    pc_rumble_now(unsigned int speeds[2])
{
    speeds[0] = pc_rumble_step(&rumble[0]);
    speeds[1] = pc_rumble_step(&rumble[1]);
}

_Bool                   __jo_pc_rumble(int player, int strong, int weak, int vblanks)
{
    pc_rumble_ask(&rumble[player], strong, weak, vblanks);
    return __jo_pc_has_rumble(player);
}
