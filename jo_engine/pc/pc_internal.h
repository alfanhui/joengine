/** @file pc_internal.h
 *  @brief Between the files of pc/ (nothing of jo here: they don't include its headers)
 */
#ifndef PC_INTERNAL_H
#define PC_INTERNAL_H

#include <stddef.h>
#include <stdio.h>

/* Which 4 GB everything jo can point at is in: the stack, the Saturn's memories, the program. 0: the lowest, where the upper
   half of an address is 0, as jo's 32 bits have it. A Mac's Apple processor has nothing there: a window further up (0x150, which
   Macs leave free), and the upper half is put back as the program is compiled (Compiler/COMMON/jo_pc_addresses.py). The program
   is elsewhere then, and only looks to jo as if it were there */
#ifndef PC_WINDOW
# define PC_WINDOW  0
#endif

#define PC_WIDTH    320     // the usual picture, and the shape of the TV: 4 wide, 3 high, whatever the picture
#define PC_HEIGHT   240     // (a game's screen: 224 or 240 lines, the first ones)
#define PC_MOST_WIDTH   704
#define PC_MOST_HEIGHT  512

/* The screen mode the game has set (TVMD), looked at at each VBLANK. fine: 640 or 704 dots. interlace: 448 or 480 lines,
   which a TV shows in two halves, one a VBLANK; here the whole picture is drawn each time: nothing flickers */
typedef struct { int width, height; _Bool fine, interlace; } pc_screen_mode;
extern pc_screen_mode   pc_mode;

/* The window's title (Compiler/COMMON/jo_pc_build.sh writes it: the makefile's JO_PC_TITLE) */
extern const char       pc_title[];

/* pc_vdp1.c: draws the command table that starts at VDP1's address 0 in a frame buffer. A pixel: 0x8000 | BGR 5:5:5, a number
   of color for the VDP2, or 0: nothing drawn. The buffer is wider than the screen (jo draws beside it what it wants as an
   image). bytes: 1024 pixels wide, a byte each (the fine modes). dense: all the lines of an interlaced picture, that the
   chip draws in 2 times */
typedef struct { unsigned short pixels[1024 * 512]; int stride; _Bool bytes, dense, turned; } pc_vdp1_frame;
void                    pc_vdp1_draw(pc_vdp1_frame *to);
const char              *pc_vdp1_report(void);
extern _Bool            pc_vdp1_trace;

/* pc_vdp2.c: the picture of the TV, 0xRRGGBB a pixel, pc_mode.width x pc_mode.height of them. only: the screens to draw, of
   "SR0123" (NULL: all) */
void                    pc_vdp2_mode(void);     // reads pc_mode
void                    pc_vdp2_draw(const pc_vdp1_frame *sprites, unsigned int *picture, const char *only);
void                    pc_vdp2_trace(void);

/* pc_machine.c: the Saturn's memories (before all the rest), the start (before main()), the VBLANKs since then, the end of a line of the TV (the DMA that starts there) */
void                    pc_machine_memories(void);
void                    pc_machine_start(int argc, char **argv);
extern volatile unsigned int pc_vblanks;
void                    pc_hblank(void);

/* pc_sound.c: the next samples of the sound chip, left and right */
#define PC_SOUND_RATE   44100
void                    pc_sound_render(short *out, int count);
/* (these ones with the sound card's lock held) */
void                    pc_sound_keys(void);
typedef void            (*pc_sound_clock)(int samples);
extern pc_sound_clock   pc_sound_driver;        // NULL without jo's driver for the 68000. pc_sound_driver.c
_Bool                   pc_sound_dsp(float (*in)[16], float (*out)[2], int count);     // pc_sound_dsp.c
/* pc_cd_audio.c: the CD's music tracks. image: the disc's; the cue sheet is beside it */
void                    pc_cd_open(const char *image);
_Bool                   pc_cd_audio(short *out, int count);

/* pc_wav.c */
#define PC_VBLANKS_A_SECOND 59.826      // the Saturn's: 263 lines of the NTSC timing
_Bool                   pc_wav_open(const char *file);
void                    pc_wav_vblank(void);

/* The buttons of the Saturn's pad, as the SMPC reports them */
#define PC_PAD_RIGHT    (1 << 15)
#define PC_PAD_LEFT     (1 << 14)
#define PC_PAD_DOWN     (1 << 13)
#define PC_PAD_UP       (1 << 12)
#define PC_PAD_START    (1 << 11)
#define PC_PAD_A        (1 << 10)
#define PC_PAD_C        (1 << 9)
#define PC_PAD_B        (1 << 8)
#define PC_PAD_R        (1 << 7)
#define PC_PAD_X        (1 << 6)
#define PC_PAD_Y        (1 << 5)
#define PC_PAD_Z        (1 << 4)
#define PC_PAD_L        (1 << 3)

/* pc_gamepad_map.c: a gamepad as the system gives it (buttons: PC_PAD_xxx; the stick -32768 to 32767, right and up
   positive; the triggers 0 to 255), and what it held the time before (all zeros at first) */
typedef struct { unsigned short buttons; int x, y, left_trigger, right_trigger; } pc_gamepad;
typedef struct { unsigned short stick, triggers; } pc_gamepad_held;
unsigned short          pc_gamepad_buttons(const pc_gamepad *pad, pc_gamepad_held *held);
unsigned short          pc_pad_possible(unsigned short buttons);

/* What a button is called on the screen, by what's played with: the Saturn's own letters (a run with no window), the keys
   of the keyboard, an Xbox gamepad, or one whose bumpers and triggers are L1 R1 L2 R2 (a Steam Deck, a PlayStation's) */
typedef enum { PC_NAMES_SATURN, PC_NAMES_KEYBOARD, PC_NAMES_XBOX, PC_NAMES_L1_R1 } pc_names;
const char              *pc_key_name(unsigned short key, pc_names names);

/* Who plays, and what they press. One player (the game's usual): the gamepad last pressed, or the keyboard; any of them
   plays. Two (jo_input_set_player_count(2)): each keeps their own. The first player goes on with what they played with, and
   the first other gamepad pressed, or the keyboard, joins as the second.
   When a player's gamepad goes, their Saturn's pad is unplugged, until one is plugged back in, or anything that isn't the
   other player's is pressed. Another one going (a spare, its battery empty) changes nothing */
#define PC_KEYBOARD     -1
typedef struct
{
    int                 who;        // a gamepad's number, or PC_KEYBOARD
    _Bool               joined;     // something was pressed: who is really theirs
    _Bool               away;       // their gamepad is gone
    unsigned short      pressed;    // 1: pressed, since pc_players_read()
} pc_player;
typedef struct { pc_player player[2]; _Bool two; } pc_players;
void                    pc_players_count(pc_players *p, int count);
void                    pc_players_read(pc_players *p);         // the buttons are about to be read again: none so far
void                    pc_players_pressed(pc_players *p, int who, unsigned short buttons);
void                    pc_players_gone(pc_players *p, int gamepad);
void                    pc_players_plugged(pc_players *p, int gamepad);
_Bool                   pc_players_there(const pc_players *p, int player);     // their Saturn's pad is plugged in

/* What the two motors play (0: the strong one, 1: the weak one), each 0 to 255, for so many VBLANKs. A weaker one asked
   doesn't cut a stronger one short */
typedef struct { int level[2], left[2]; } pc_rumble;
void                    pc_rumble_ask(pc_rumble *r, int strong, int weak, int vblanks);
unsigned int            pc_rumble_step(pc_rumble *r);   // each VBLANK: the strong motor's speed << 8 | the weak one's

/* pc_window_map.c: where the picture goes in a window of this size; whether Enter, held, is START */
typedef struct { int x, y, width, height; } pc_place;
pc_place                pc_window_fit(int width, int height);
_Bool                   pc_enter_is_start(_Bool enter, _Bool alt, _Bool *used);

/* pc_frames.c */
void                    pc_frame_wait(void);            // until the next one, 60 a second
double                  pc_frame_started(void);         // when the last one did, in pc_milliseconds()
void                    pc_frame_timing(void);          // --timing: how even the frames were, on the console
void                    pc_write_bmp(const char *file, const unsigned int *picture, int width, int height);
void                    pc_rumble_now(unsigned int speeds[2]);  // each player's pc_rumble_step(), of what jo asked for

/* pc_backup.c */
void                    pc_backup_open(const char *in);

/*
** What each system does its own way: pc/windows, or pc/posix (Linux, a Mac) and pc/sdl
*/

/* pc_system.c. Paths: UTF-8 */
#define PC_PATH         1024
_Bool                   pc_system_map(unsigned int address, unsigned int size);     // memory there, all zeros
void                    pc_system_watch(void);          // hidden runs: says where the program is stuck
void                    pc_system_clock(int now[7]);    // year, month, day, day of the week, hour, minute, second
void                    pc_system_saves(const char *asked, char folder[PC_PATH]);   // asked: --saves, or NULL
void                    pc_system_beside(const char *name, char path[PC_PATH]);     // a file in the program's folder
double                  pc_milliseconds(void);
void                    pc_sleep_1ms(void);
FILE                    *pc_file_open(const char *path, const char *mode);
_Bool                   pc_file_to_disk(FILE *f);       // written on the disk itself, not kept for later
_Bool                   pc_file_replace(const char *from, const char *to);          // at once: never half of one
_Bool                   pc_file_delete(const char *path);                           // true: it isn't there any more
void                    pc_folder_make(const char *path);
void                    pc_folder_list(const char *path, void (*each)(const char *name));

/* The sound card */
void                    pc_audio_open(void);
void                    pc_audio_lock(void);
void                    pc_audio_unlock(void);

/* The gamepads */
void                    pc_gamepad_open(void);
void                    pc_gamepad_read(pc_players *players);
void                    pc_gamepad_shake(const pc_players *players, const unsigned int speeds[2]);  // NULL: none
_Bool                   pc_gamepad_shakes(int gamepad);     // it can (PC_KEYBOARD: no)
pc_names                pc_gamepad_names(int gamepad);      // what's printed on it
void                    pc_gamepad_stop(void);      // the motors, as the program ends

/* The window. Full screen: one the size of the screen, with no edges (the screen's own size and rate stay as they are). Also
   Alt + Enter or F11 (a Mac: Command + F too), and Escape out of it */
void                    pc_window_open(void);
void                    pc_window_error(const char *text);  // in a box of its own (the game's window not needed)
void                    pc_window_set_full(_Bool full);
_Bool                   pc_window_is_full(void);
_Bool                   pc_window_show(const unsigned int *picture, int width, int height); // false: the window was closed
_Bool                   pc_window_is_60hz(void);    // its screen: about 60
void                    pc_window_wait_screen(void);                    // until the screen is refreshed
void                    pc_window_keys(pc_players *players);            // what each presses: the keyboard, the gamepads

#endif
