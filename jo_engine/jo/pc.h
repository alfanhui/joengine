/** @file pc.h
 *  @brief The PC build of the engine (JO_PC): what stands in for the Saturn's hardware. Included by sega_saturn.h.
 *
 *  The idea: jo and the game stay as they are. They write VDP1 commands, registers and textures at the Saturn's own
 *  addresses, and the PC has real memory there (pc/pc_machine.c reserves it). Only what plain memory can't imitate is
 *  replaced: the division unit, the DMA, the waits, the disc and the pads. The chips are made in software from what jo
 *  wrote in their memory: the VDP1 (pc/pc_vdp1.c), the VDP2 (pc/pc_vdp2.c), the sound (pc/pc_sound.c).
 *  On the Saturn (no JO_PC) all the macros of this file are empty, or their argument: the same program as without them.
 *
 *  Two differences of the machines matter everywhere:
 *   - Pointers: 64 bits here. jo keeps addresses in 32 bits ints, so everything (program, stack, heap) is linked and
 *     reserved under 4 GB: the high half of an address is always 0, nothing is lost by the cast.
 *     (A Mac with Apple's processor has nothing under 4 GB: the high half is another one there, the same everywhere, put
 *     back when the program is compiled: PC_WINDOW, pc/pc_internal.h.)
 *   - Byte order: the SH-2 stores the high byte first, the PC the low one. A value written and read with the same size
 *     doesn't care. It matters for the data of the disc (JO_DISC16(), JO_DISC32()) and where two 16 bits values are
 *     written as one of 32 bits (JO_PAIR()).
 */
#ifndef __JO_PC_H__
# define __JO_PC_H__

#ifdef JO_PC

# ifdef __cplusplus
#  define _Bool bool
extern "C" {
# endif

/* Options of the makefile that are about the SH-2: the functions in the low work RAM (one memory here), and the sort of the
   VDP1 commands in assembly (its C code instead) */
# undef JO_COMPILE_WITH_LOW_WORK_RAM_CODE
# ifndef JO_VDP1_SORT_IN_C
#  define JO_VDP1_SORT_IN_C
# endif

/** @brief The division unit: its operands kept as written, the quotient computed when it is read (JO_SH2_QUOTIENT) */
typedef struct
{
    int                 divisor;
    int                 high;
    int                 low;
}                       __jo_pc_divider_unit;
extern __jo_pc_divider_unit __jo_pc_divider;

/** @brief 64 / 32 bits signed division, saturated when the quotient doesn't fit (as the unit of the SH7604) */
static inline int       __jo_pc_div64(const int high, const int low, const int divisor)
{
    const long long     dividend = (long long)(((unsigned long long)(unsigned int)high << 32) | (unsigned int)low);
    long long           quotient;

    if (divisor == 0 || (divisor == -1 && dividend < -0x7FFFFFFFLL))
        return ((dividend < 0) != (divisor < 0) ? (int)0x80000000 : 0x7FFFFFFF);
    quotient = dividend / divisor;
    if (quotient > 0x7FFFFFFFLL)
        return (0x7FFFFFFF);
    if (quotient < -0x80000000LL)
        return ((int)0x80000000);
    return ((int)quotient);
}

/** @brief High word of a 64 bits product (dmuls.l, sts mach) */
static inline int       __jo_pc_mulh(const int a, const int b)
{
    return ((int)(((long long)a * b) >> 32));
}

/** @brief Sum of n products on 64 bits (mac.l)
 *  @param stride From a value of b to the next
 */
static inline long long __jo_pc_mac(const int *a, const int *b, const int n, const int stride)
{
    unsigned long long  sum = 0;
    int                 i;

    for (i = 0; i < n; ++i)
        sum += (unsigned long long)((long long)a[i] * b[i * stride]);
    return ((long long)sum);
}

/** @brief The program waits for the hardware: the next VBLANK happens (window, pads, interrupt handlers, VDP1) */
void                    __jo_pc_wait_vblank(void);
/** @brief The free running timer of the CPU (clock / 32) */
unsigned short          __jo_pc_frc(void);
/** @brief Do an indirect transfer of the SCU DMA now
 *  @param table Byte count, destination, source, for each transfer
 */
void                    __jo_pc_scu_dma(const unsigned int *table);
/** @brief Do a transfer of the SCU DMA now, direct or by a table (its mode says)
 *  @param level Its registers, just written
 */
void                    __jo_pc_scu_dma_started(int level);
/** @brief Read sectors of the disc image
 *  @return false if there is no disc
 */
_Bool                   __jo_pc_read_sectors(unsigned int sector, void *buffer, unsigned int bytes);
/** @brief The pads of the 2 ports
 *  @param buttons Their buttons, as the SMPC reports them (0: pressed)
 *  @param there false if it is unplugged
 */
void                    __jo_pc_pads(unsigned short buttons[2], _Bool there[2]);
/** @brief See jo_input_set_player_count() */
void                    __jo_pc_set_player_count(int count);
/** @brief Shake the gamepad of a player, 0 or 1 (see jo_input_rumble(), jo_input_has_rumble()) */
_Bool                   __jo_pc_rumble(int player, int strong, int weak, int vblanks);
_Bool                   __jo_pc_has_rumble(int player);
/** @brief What a button of the Saturn's pad is called on what is played with (see jo_input_key_name()) */
const char              *__jo_pc_key_name(int player, unsigned short key);
/** @brief The window as big as the screen or not (see jo_core_set_full_screen()) */
_Bool                   __jo_pc_has_full_screen(void);
_Bool                   __jo_pc_is_full_screen(void);
void                    __jo_pc_set_full_screen(_Bool full);
/** @brief There is a player to quit it (see jo_core_can_quit()) */
_Bool                   __jo_pc_can_quit(void);
/** @brief The end of the program (see jo_core_quit()) */
void                    __jo_pc_quit(void);
/** @brief The date and time, as the SMPC gives them (BCD, but the month)
 *  @param clock Year (2 bytes), day of the week << 4 | month, day, hour, minute, second
 */
void                    __jo_pc_clock(unsigned char clock[7]);
/** @brief The keys of the sound chip executed (a slot's register written with KYONEX): the slots start or stop */
void                    __jo_pc_sound_keys(void);
/** @brief The register of the sound chip that tells where a slot is: up to date, for the slot written in it */
void                    __jo_pc_sound_monitor(void);
/** @brief The driver of the 68000 (JO_COMPILE_WITH_AUDIO_DRIVER_MODULE): it starts; it does now what's in its queues */
void                    __jo_pc_sound_driver_start(void);
void                    __jo_pc_sound_driver(void);
/** @brief The music tracks of the CD
 *  @param fad Where to start (0: at the start of the first track)
 *  @param repeat Times the tracks are played again (15: for ever)
 */
void                    __jo_pc_cd_play(int from, int to, unsigned int fad, int repeat);
void                    __jo_pc_cd_pause(void);
_Bool                   __jo_pc_cd_playing(unsigned int *fad);
/** @brief The DSP of the SCU (jo/dsp.h): its ports, and its program run to its end */
void                    __jo_pc_dsp_program(unsigned int at);
void                    __jo_pc_dsp_instruction(unsigned int word);
void                    __jo_pc_dsp_address(unsigned int at);
unsigned int            *__jo_pc_dsp_data(void);
void                    __jo_pc_dsp_start(unsigned int first);
/** @brief An error of the engine: written on the console too */
void                    __jo_pc_log(const char *message, const char *function);

/** @brief Values of a file made for the Saturn (high byte first), put in the order of this CPU, in place */
void                    __jo_pc_swap16(void *data, unsigned int count);
void                    __jo_pc_swap32(void *data, unsigned int count);
/** @brief The same for a model file (.JOM), and for a texture in it (its header, then its pixels) */
void                    __jo_pc_model(unsigned char *data, const unsigned int size);
void                    __jo_pc_model_texture_header(unsigned char *entry);
void                    __jo_pc_model_texture_pixels(const unsigned char *entry, void *pixels, const unsigned int size);
/** @brief The same for a level file (.JOL): the sections of the engine. Those of the game (a lowercase letter in their name)
 *  are as in the file: the game knows what's in them (JO_DISC16(), JO_DISC32()) */
void                    __jo_pc_level(unsigned char *data, const unsigned int size);
# define JO_DISC16(DATA, COUNT)     __jo_pc_swap16((DATA), (COUNT))
# define JO_DISC32(DATA, COUNT)     __jo_pc_swap32((DATA), (COUNT))
/** @brief A number of 16 bits read from a file made for the Saturn, where it isn't worth changing the file in place */
# define JO_DISC_VALUE16(X)         (__builtin_bswap16((unsigned short)(X)))
/** @brief Two 16 bits values as one word, the first in the high half: ready to be written in the memory (or read) */
static inline unsigned int JO_PAIR(const unsigned int x)    // (not a macro: called with *--pair)
{
    return ((x >> 16) | (x << 16));
}
/** @brief Pixels of 4 or 8 bits packed in a word, the left one in its high bits: to be written in the memory in that order */
static inline unsigned int JO_PIXELS32(const unsigned int x)
{
    return (__builtin_bswap32(x));
}
/** @brief In a loop that waits for a flag of the hardware */
# define JO_HARDWARE_WAIT()         __jo_pc_wait_vblank()
/** @brief After the start of a transfer by the registers of the SCU DMA */
# define JO_SCU_DMA_STARTED(LEVEL)  __jo_pc_scu_dma_started(LEVEL)
/** @brief After a write of KYONEX */
# define JO_SOUND_KEYS()            __jo_pc_sound_keys()
/** @brief Before the monitor of the sound chip is read */
# define JO_SOUND_MONITOR()         __jo_pc_sound_monitor()
/** @brief After a write in the queues of the driver of the 68000 */
# define JO_SOUND_DRIVER()          __jo_pc_sound_driver()
/** @brief Samples to be written in the sound RAM, 16 bits or 2 x 16 bits: the high byte first, as the sound chip reads them */
# define JO_SAMPLE16(X)             (__builtin_bswap16((unsigned short)(X)))
# define JO_SAMPLE32(X)             (__builtin_bswap32(X))

# ifdef __cplusplus
}
# endif

#else

# define JO_DISC16(DATA, COUNT)     ((void)0)
# define JO_DISC32(DATA, COUNT)     ((void)0)
# define JO_DISC_VALUE16(X)         (X)
# define JO_PAIR(X)                 (X)
# define JO_SCU_DMA_STARTED(LEVEL)  ((void)0)
# define JO_PIXELS32(X)             (X)
# define JO_HARDWARE_WAIT()         ((void)0)
# define JO_SOUND_KEYS()            ((void)0)
# define JO_SOUND_MONITOR()         ((void)0)
# define JO_SOUND_DRIVER()          ((void)0)
# define JO_SAMPLE16(X)             (X)
# define JO_SAMPLE32(X)             (X)

#endif

#endif
