/** @file pc_machine.c
 *  @brief The Saturn's memory map, VBLANK, DMA, disc and pad (see jo/pc.h)
 *
 *  Options of the program (all of them optional):
 *    --disc FILE        the disc image (default: game.iso beside the program, else in the current folder)
 *    --press V:KEY:N    KEY held for N VBLANKs from the VBLANK V (KEY: UP DOWN LEFT RIGHT A B C X Y Z L R START;
 *                       or UNPLUG: no pad for N VBLANKs, or RUMBLE: it shakes for N VBLANKs. With a 2 before,
 *                       2A, 2UNPLUG...: the second player's)
 *    --saves DIR        the folder of the saves (default: the system's, pc_system_saves(); with --hidden: none, they're
 *                       forgotten at the end)
 *    --shot V:FILE.bmp  the picture of the VBLANK V, written in FILE
 *    --trace V          the VDP1 commands and the VDP2 registers of the VBLANK V, on the console
 *    --wav FILE         the sound written in FILE (and not heard)
 *    --timing           how even the frames were, on the console at the end
 *    --only SCREENS     draw only these screens: S (the sprites, VDP1), R (RBG0), 0 1 2 3 (NBG0 to 3)
 *    --frames N         stop after N VBLANKs
 *    --full-screen      starts in full screen (Alt + Enter or F11 to change)
 *    --hidden           no window and no wait: as fast as it goes, the same pictures at each run
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../jo/pc.h"
#include "pc_internal.h"

__jo_pc_divider_unit    __jo_pc_divider = {1, 0, 0};

/* The symbols of the linker script of the Saturn (jo.linker) that the game or the engine names */
unsigned int            _etext, _bend, _jo_work_start, _jo_work_end;

volatile unsigned int   pc_vblanks = 0;
static FILE             *disc = NULL;
static bool             hidden = false;
static bool             start_full = false; // --full-screen
static unsigned int     last_vblank = 0;    // --frames
static unsigned int     trace_vblank = 0;   // --trace
static const char       *only = NULL;       // --only
static bool             to_wav = false;     // --wav
static struct { unsigned int at; const char *file; } shots[1024];
static int              shot_count = 0;
static struct { unsigned int from, to; unsigned short key; int player; } presses[256];
#define UNPLUG          1               // --press's: bits that aren't buttons
#define RUMBLE          2
static const char       *saves = NULL;      // --saves
static int              press_count = 0;
static pc_players       players = {{{PC_KEYBOARD, 0, 0, 0}, {PC_KEYBOARD, 0, 0, 0}}, 0};

/* The Saturn's memories, at their addresses. Plain memory is enough for the registers: jo reads back what it wrote, and
   the few that the hardware changes are set below (hardware_status) */
static const struct { unsigned int address, size; const char *name; } map[] = {
    {0x06000000, 0x100000, "high Work RAM"},
    {0x08200000, 0x100000, "low Work RAM (0x00200000 on the Saturn)"},
    {0x20100000, 0x010000, "SMPC"},
    {0x21000000, 0x010000, "slave CPU wake-up"},
    {0x25890000, 0x010000, "CD block"},
    {0x25A00000, 0x110000, "sound RAM and SCSP"},
    {0x25C00000, 0x110000, "VDP1 VRAM, frame buffer, registers"},
    {0x25E00000, 0x190000, "VDP2 VRAM, color RAM, registers"},
    {0x25FE0000, 0x010000, "SCU"},
    {0xC0000000, 0x010000, "SH-2 cache, used as memory"},
    {0xFFFF0000, 0x010000, "SH-2 registers"},
};

static void             fail(const char *what, const char *detail)
{
    char                text[PC_PATH + 100];

    snprintf(text, sizeof(text), "%s: %s", what, detail);
    fprintf(stderr, "PC: %s\n", text);
    if (!hidden)        // (started from Steam or a folder: nobody sees the line above)
        pc_window_error(text);
    exit(1);
}

static unsigned short   key_bit(const char *name, size_t n)
{
    static const struct { const char *name; unsigned short bit; } keys[] = {
        {"RIGHT", PC_PAD_RIGHT}, {"LEFT", PC_PAD_LEFT}, {"DOWN", PC_PAD_DOWN}, {"UP", PC_PAD_UP}, {"START", PC_PAD_START},
        {"A", PC_PAD_A}, {"C", PC_PAD_C}, {"B", PC_PAD_B}, {"R", PC_PAD_R}, {"X", PC_PAD_X}, {"Y", PC_PAD_Y}, {"Z", PC_PAD_Z},
        {"L", PC_PAD_L}, {"UNPLUG", UNPLUG}, {"RUMBLE", RUMBLE}};

    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
        if (strlen(keys[i].name) == n && strncmp(keys[i].name, name, n) == 0)
            return keys[i].bit;
    fail("unknown key", name);
    return 0;
}

/* The command line (the list is at the top of this file) */
static void             read_options(int argc, char **argv, const char **disc_name)
{
    for (int i = 1; i < argc; ++i)
    {
        const char *option = argv[i], *value = i + 1 < argc ? argv[i + 1] : NULL;

        if (strcmp(option, "--hidden") == 0)
        {
            hidden = true;
            continue;
        }
        if (strcmp(option, "--full-screen") == 0)
        {
            start_full = true;
            continue;
        }
        if (strcmp(option, "--timing") == 0)
        {
            atexit(pc_frame_timing);
            continue;
        }
        if (value == NULL)
            fail("option without its value, or unknown", option);
        ++i;
        if (strcmp(option, "--disc") == 0)
            *disc_name = value;
        else if (strcmp(option, "--saves") == 0)
            saves = value;
        else if (strcmp(option, "--frames") == 0)
            last_vblank = (unsigned int)atoi(value);
        else if (strcmp(option, "--wav") == 0)
        {
            if (!pc_wav_open(value))
                fail("can't write", value);
            to_wav = true;
        }
        else if (strcmp(option, "--only") == 0)
            only = value;
        else if (strcmp(option, "--trace") == 0)
            trace_vblank = (unsigned int)atoi(value);
        else if (strcmp(option, "--shot") == 0 && shot_count < 1024 && strchr(value, ':'))
        {
            shots[shot_count].at = (unsigned int)atoi(value);
            shots[shot_count++].file = strchr(value, ':') + 1;
        }
        else if (strcmp(option, "--press") == 0 && press_count < 256 && strchr(value, ':'))
        {
            const char *name = strchr(value, ':') + 1, *held = strchr(name, ':');

            if (held == NULL)
                fail("--press V:KEY:N", value);
            presses[press_count].player = *name == '2';
            name += *name == '2';
            presses[press_count].from = (unsigned int)atoi(value);
            presses[press_count].to = presses[press_count].from + (unsigned int)atoi(held + 1);
            presses[press_count++].key = key_bit(name, (size_t)(held - name));
        }
        else
            fail("unknown option", option);
    }
}

/* What the hardware would answer. The VDP1 here draws a whole table during the VBLANK: it has always finished */
static void             hardware_status(void)
{
    *(volatile unsigned short *)0x25D00010 = 3;                                     // EDSR: ended, now and before
    *(volatile unsigned short *)0x25F8000A = PC_HEIGHT;                             // VCNT: the first line of the VBLANK
    *(volatile unsigned char *)0x20100063 = 0;                                      // SMPC: not busy
}

/* The Saturn's memories. Before all the rest: the constructors of a C++ game's global objects run before main(), and allocate */
static const char       *taken = NULL;      // the one that couldn't be there

void                    pc_machine_memories(void)
{
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
        if (!pc_system_map(map[i].address, map[i].size))
            taken = map[i].name;
}

/* Before main() (pc_system.c calls it): the options, the disc */
void                    pc_machine_start(int argc, char **argv)
{
    const char  *disc_name = NULL;
    char        folder[PC_PATH] = "", beside[PC_PATH];
    int         on_stack;

    setvbuf(stderr, NULL, _IONBF, 0);
    for (int i = 1; i < argc; ++i)      // (known first: an error in a hidden run opens no box, that would wait for a click)
        hidden |= strcmp(argv[i], "--hidden") == 0;
    /* jo keeps addresses in 32 bits: the program (its link options) and its stack must be in the same 4 GB */
    if ((unsigned long long)&on_stack >> 32 != PC_WINDOW || (unsigned long long)&pc_vblanks >> 32 != PC_WINDOW)
        fail("linked wrong", "the program or its stack isn't where jo's addresses can reach");
    if (taken != NULL)
        fail("this memory is taken", taken);
    read_options(argc, argv, &disc_name);
    if (saves != NULL || !hidden)
        pc_system_saves(saves, folder);
    pc_backup_open(folder);
    if (disc_name != NULL)
        disc = fopen(disc_name, "rb");
    else
    {
        /* Beside the program: Steam, or a shortcut, can start it from any folder */
        pc_system_beside("game.iso", beside);
        disc_name = beside;
        disc = pc_file_open(beside, "rb");
        if (disc == NULL)
            disc = fopen("game.iso", "rb");
    }
    if (disc == NULL)
        fail("The game's disc image is missing", disc_name);
    pc_cd_open(disc_name);
    hardware_status();
    if (!hidden && !to_wav)
        pc_audio_open();
    if (!hidden)
    {
        pc_window_open();
        if (start_full)
            pc_window_set_full(true);
    }
    else
        pc_system_watch();
}

/* The handlers that jo put in the vector table (jo_core_get_vbr() gives the start of the high Work RAM) */
static void             interrupt(unsigned int vector)
{
    const unsigned int  handler = ((volatile unsigned int *)0x06000000)[vector];

    if (handler != 0)
        ((void (*)(void))(unsigned long long)handler)();
}

/* The SCU's DMA that starts at each HBLANK (the floor's fog changes a register for each line with it). The registers of a
   level: read address, write address, bytes, steps, enable, mode. Direct transfers, 32 bits read, 2 x 16 bits written */
void                    pc_hblank(void)
{
    for (int level = 0; level < 3; ++level)
    {
        volatile unsigned int *r = (volatile unsigned int *)(0x25FE0000 + 0x20ull * (unsigned int)level);
        unsigned int from = r[0], to = r[1];

        if (!(r[4] & 0x100) || (r[5] & 7) != 2 || (r[5] & (1 << 24)))
            continue;
        if (to < 0x06000000)    // a physical address of the VDPs
            to |= 0x20000000;
        for (unsigned int n = r[2]; n >= 4; n -= 4, from += 4, to += 4)
        {
            const unsigned int v = *(const unsigned int *)(unsigned long long)from;

            *(volatile unsigned short *)(unsigned long long)to = (unsigned short)(v >> 16);
            *(volatile unsigned short *)(to + 2ull) = (unsigned short)v;
        }
        if (r[5] & (1 << 16))
            r[0] = from;
        if (r[5] & (1 << 8))
            r[1] = to;
    }
}

/* A transfer between the memories: what's 16 bits stays so (the pixels) */
static void             copy(unsigned int to, unsigned int from, unsigned int bytes)
{
    if (to < 0x06000000)        // (a physical address of the VDPs)
        to |= 0x20000000;
    if (from < 0x06000000)
        from |= 0x20000000;
    memcpy((void *)(size_t)to, (const void *)(size_t)from, bytes);
}

/* The DMA that starts when the VDP1 has finished its drawing: jo takes a part of the frame buffer with it (an image, the
   transparent layer) */
static void             sprite_end(void)
{
    for (unsigned int level = 0; level < 2; ++level)
    {
        volatile unsigned int *r = (volatile unsigned int *)(size_t)(0x25FE0000 + 0x20 * level);

        if ((r[4] & 0x100) && (r[5] & 7) == 6 && (r[5] & (1 << 24)))
            __jo_pc_scu_dma((const unsigned int *)(size_t)r[1]);
    }
}

/* The VDP1's 2 frame buffers: one is shown while the other is drawn. jo asks for the change (FBCR: 3), or lets them change
   at each VBLANK (0). What a table draws is shown from the next change: the VDP2 changes with it, so it matters. The one
   drawn is where the CPU sees it too (not the pixels of 8 bits: nobody reads them) */
static const pc_vdp1_frame *vdp1_frame(void)
{
    static pc_vdp1_frame    buffers[2];
    static int              shown = 0;
    volatile unsigned short *fbcr = (volatile unsigned short *)0x25D00002;

    if ((*fbcr & 3) == 3 || (*fbcr & 3) == 0)
    {
        if (*fbcr & 1)
            *fbcr = 2;          // (done, once)
        shown ^= 1;
        pc_vdp1_draw(&buffers[shown ^ 1]);
        if (!buffers[shown ^ 1].bytes && !buffers[shown ^ 1].dense)
            memcpy((void *)0x25C80000ull, buffers[shown ^ 1].pixels, 512 * 256 * 2);
        sprite_end();
    }
    return &buffers[shown];
}

/* All that happens in 1/60 s, in the Saturn's order: the interrupts (the game's work is given to the VDP1), the VDP1's drawing,
   then the picture. jo comes here from each loop that waits for the hardware: nothing moves in between */
void                    __jo_pc_wait_vblank(void)
{
    static unsigned int picture[PC_MOST_WIDTH * PC_MOST_HEIGHT];
    const pc_vdp1_frame *sprites;

    ++pc_vblanks;
    if (!hidden)
        pc_frame_wait();
    interrupt(0x40);        // VBLANK-IN: jo gives the last command table to the VDP1
    interrupt(0x41);        // VBLANK-OUT
    pc_vdp1_trace = trace_vblank != 0 && pc_vblanks == trace_vblank;
    pc_vdp2_mode();
    sprites = vdp1_frame();
    if (pc_vdp1_trace)
        pc_vdp2_trace();
    /* The lines of the VBLANK left, then the picture: 263 lines (NTSC) */
    for (int i = PC_HEIGHT; i < 263; ++i)
        pc_hblank();
    pc_vdp2_draw(sprites, picture, only);
    pc_wav_vblank();
    hardware_status();
    if (!hidden && !pc_window_show(picture, pc_mode.width, pc_mode.height))
        exit(0);
    for (int i = 0; i < shot_count; ++i)
        if (shots[i].at == pc_vblanks)
        {
            pc_write_bmp(shots[i].file, picture, pc_mode.width, pc_mode.height);
            fprintf(stderr, "PC: VBLANK %u: %s, %s\n", pc_vblanks, shots[i].file, pc_vdp1_report());
        }
    if (last_vblank != 0 && pc_vblanks >= last_vblank)
        exit(0);
}

/* 26.87 MHz / 32: 13994 ticks a VBLANK (28.64 MHz in the modes of 352 and 704 dots: 14912). Between two of them, the time
   that has really passed on this computer: what jo's profiler shows. In a hidden run it stays at the VBLANK's: the same at
   each run */
unsigned short          __jo_pc_frc(void)
{
    static unsigned int counted = 0, at = 0;    // (the ticks up to the last VBLANK)
    const unsigned int  ticks = *(volatile unsigned int *)0x06000324ull ? 14912 : 13994;
    double              since;

    at += (pc_vblanks - counted) * ticks;
    counted = pc_vblanks;
    if (hidden)
        return (unsigned short)at;
    since = (pc_milliseconds() - pc_frame_started()) * PC_VBLANKS_A_SECOND / 1000;
    return (unsigned short)(at + (since <= 0 ? 0 : since >= 1 ? ticks - 1 : (unsigned int)(since * ticks)));
}

void                    __jo_pc_scu_dma(const unsigned int *t)
{
    for (;; t += 3)
    {
        const unsigned int source = t[2] & 0x7FFFFFFFu;     // (the top bit: the last transfer)

        copy(t[1], source, t[0]);
        if (t[2] & 0x80000000u)
            return;
    }
}

/* (the registers of a level: read address, write address (or a table's), bytes, the step, start, the mode) */
void                    __jo_pc_scu_dma_started(int level)
{
    const volatile unsigned int *r = (const volatile unsigned int *)(size_t)(0x25FE0000 + 0x20 * (unsigned int)level);

    if (r[5] & 1u << 24)
        __jo_pc_scu_dma((const unsigned int *)(size_t)r[1]);
    else
        copy(r[1], r[0], r[2]);
}

_Bool                   __jo_pc_read_sectors(unsigned int sector, void *buffer, unsigned int bytes)
{
    size_t n;

    if (fseek(disc, (long)sector * 2048, SEEK_SET) != 0)
        return false;
    n = fread(buffer, 1, bytes, disc);
    memset((char *)buffer + n, 0, bytes - n);
    return n > 0 || bytes == 0;
}

void                    __jo_pc_set_player_count(int count)
{
    pc_players_count(&players, count);
}

void                    __jo_pc_pads(unsigned short buttons[2], _Bool there[2])
{
    if (!hidden)
        pc_window_keys(&players);
    for (int p = 0; p < 2; ++p)
    {
        unsigned short  pressed = pc_pad_possible(players.player[p].pressed);

        /* (hidden, nobody can press anything to join: the second player is there as soon as the game asks for two) */
        there[p] = hidden ? p == 0 || players.two : pc_players_there(&players, p);
        for (int i = 0; i < press_count; ++i)
            if (presses[i].player == p && pc_vblanks >= presses[i].from && pc_vblanks < presses[i].to)
                pressed |= presses[i].key;
        if (pressed & UNPLUG)
            there[p] = false;
        if (pressed & RUMBLE)
            __jo_pc_rumble(p, 255, 255, 1);
        buttons[p] = (unsigned short)~(pressed & ~(UNPLUG | RUMBLE));
    }
}

_Bool                   __jo_pc_has_rumble(int player)
{
    return !hidden && pc_players_there(&players, player) && pc_gamepad_shakes(players.player[player].who);
}

/* A run with no window: the Saturn's letters, so its pictures are the same on any system. Steam says when it's on a Steam
   Deck (it shows its buttons to the game as an Xbox gamepad's, but L1 R1 L2 R2 is what's printed on them) */
const char              *__jo_pc_key_name(int player, unsigned short key)
{
    const char          *deck = getenv("SteamDeck");
    pc_names            names = hidden ? PC_NAMES_SATURN : pc_gamepad_names(players.player[player].who);

    if (names == PC_NAMES_XBOX && deck != NULL && deck[0] == '1')
        names = PC_NAMES_L1_R1;
    return pc_key_name(key, names);
}

_Bool                   __jo_pc_has_full_screen(void)
{
    return !hidden;
}

_Bool                   __jo_pc_is_full_screen(void)
{
    return !hidden && pc_window_is_full();
}

void                    __jo_pc_set_full_screen(_Bool full)
{
    if (!hidden)
        pc_window_set_full(full);
}

_Bool                   __jo_pc_can_quit(void)
{
    return !hidden;
}

/* (as when the window's closed: what atexit() was given is done, the gamepad's motors stopped) */
void                    __jo_pc_quit(void)
{
    exit(0);
}

/* (hidden: always the same moment, as jo's random numbers start from it) */
void                    __jo_pc_clock(unsigned char clock[7])
{
    int                 t[7] = {2026, 1, 1, 4, 12, 0, 0};   // year, month, day, day of the week, hour, minute, second

    if (!hidden)
        pc_system_clock(t);
#define BCD(N) ((unsigned char)(((N) / 10 % 10) << 4 | (N) % 10))
    clock[0] = BCD(t[0] / 100);
    clock[1] = BCD(t[0]);
    clock[2] = (unsigned char)(t[3] << 4 | t[1]);
    clock[3] = BCD(t[2]);
    clock[4] = BCD(t[4]);
    clock[5] = BCD(t[5]);
    clock[6] = BCD(t[6]);
}

void                    __jo_pc_log(const char *message, const char *function)
{
    fprintf(stderr, "JO ERROR (VBLANK %u, %s): %s\n", pc_vblanks, function ? function : "?", message);
}

void                    __jo_pc_swap16(void *data, unsigned int count)
{
    unsigned char *p = data;

    for (; count > 0; --count, p += 2)
    {
        const unsigned char high = p[0];

        p[0] = p[1];
        p[1] = high;
    }
}

void                    __jo_pc_swap32(void *data, unsigned int count)
{
    unsigned char *p = data;

    for (; count > 0; --count, p += 4)
    {
        const unsigned char a = p[0], b = p[1];

        p[0] = p[3];
        p[1] = p[2];
        p[2] = b;
        p[3] = a;
    }
}
