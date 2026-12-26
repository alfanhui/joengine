/** @file pc_gamepad.c
 *  @brief The gamepads read by XInput, Windows' own (Windows only; pc/sdl: on the other systems)
 *
 *  XInput knows the Xbox gamepads and those made like them. Steam shows any other (a PlayStation's, a Switch's) to the
 *  game as one of these. Which button is which: pc_gamepad_map.c.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>
#include <stdbool.h>
#include <stdio.h>
#include "../pc_internal.h"

#ifndef JO_PC_XINPUT    // (a test gives its own, to play a gamepad that isn't there)
# define JO_PC_XINPUT   "xinput1_4.dll"
# define FROM           LOAD_LIBRARY_SEARCH_SYSTEM32    // (never a file of that name left beside the game)
#else
# define FROM           0
#endif

typedef DWORD (WINAPI   *get_state)(DWORD, XINPUT_STATE *);
typedef DWORD (WINAPI   *set_state)(DWORD, XINPUT_VIBRATION *);
static get_state        read_pad = NULL;
static set_state        shake_pad = NULL;       // (NULL: no rumble)
static HANDLE           shaken = NULL;          // set when a motor's speed changes
static volatile LONG    speeds_of[XUSER_MAX_COUNT];     // asked: the strong motor's << 8 | the weak one's
static LONG             playing[XUSER_MAX_COUNT];       // sent (the thread's)
static volatile LONG    plugged = 0;            // a bit for each gamepad there
static pc_gamepad_held  held[XUSER_MAX_COUNT];

/* The motors, the thread's work too: sending their speed can take as long as asking for a gamepad */
static void             send_speeds(void)
{
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
    {
        const LONG      now = (plugged & (1 << i)) ? speeds_of[i] : 0;
        XINPUT_VIBRATION v = {(WORD)((now >> 8 & 255) * 257), (WORD)((now & 255) * 257)};

        if (now != playing[i] && shake_pad != NULL)
            shake_pad(i, &v);
        playing[i] = now;
    }
}

/* Asking for a gamepad that isn't there can take milliseconds: Windows looks for it each time. In the game's own loop, a
   picture would come late now and then for whoever plays on the keyboard. So a thread looks for new ones, once a second,
   and the game only asks for those there */
static DWORD WINAPI     look_for_pads(void *unused)
{
    XINPUT_STATE        state;
    ULONGLONG           looked = 0;

    (void)unused;
    for (;;)
    {
        send_speeds();
        if (looked != 0 && GetTickCount64() - looked < 1000)
        {
            WaitForSingleObject(shaken, 1000);
            continue;
        }
        looked = GetTickCount64();
        for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
            if (!(plugged & (1 << i)) && read_pad(i, &state) == ERROR_SUCCESS)
            {
                fprintf(stderr, "PC: gamepad %lu plugged in\n", i + 1);
                InterlockedOr(&plugged, 1 << i);
            }
    }
    return 0;
}

void                    pc_gamepad_open(void)
{
    HMODULE             dll = LoadLibraryExA(JO_PC_XINPUT, NULL, FROM);
    HANDLE              thread;

    if (dll == NULL)
        dll = LoadLibraryExA("xinput9_1_0.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);   // (Windows 7's)
    if (dll == NULL)
        return;     // (the keyboard, then)
    read_pad = (get_state)(void *)GetProcAddress(dll, "XInputGetState");
    if (read_pad == NULL)
        return;
    shake_pad = (set_state)(void *)GetProcAddress(dll, "XInputSetState");
    shaken = CreateEventA(NULL, FALSE, FALSE, NULL);
    thread = CreateThread(NULL, 0, look_for_pads, NULL, 0, NULL);
    if (thread != NULL)
        CloseHandle(thread);
}

void                    pc_gamepad_read(pc_players *players)
{
    static const struct { WORD theirs; unsigned short ours; } buttons[] = {
        {XINPUT_GAMEPAD_DPAD_UP, PC_PAD_UP}, {XINPUT_GAMEPAD_DPAD_DOWN, PC_PAD_DOWN},
        {XINPUT_GAMEPAD_DPAD_LEFT, PC_PAD_LEFT}, {XINPUT_GAMEPAD_DPAD_RIGHT, PC_PAD_RIGHT},
        {XINPUT_GAMEPAD_A, PC_PAD_A}, {XINPUT_GAMEPAD_B, PC_PAD_B}, {XINPUT_GAMEPAD_X, PC_PAD_X}, {XINPUT_GAMEPAD_Y, PC_PAD_Y},
        {XINPUT_GAMEPAD_RIGHT_SHOULDER, PC_PAD_C}, {XINPUT_GAMEPAD_LEFT_SHOULDER, PC_PAD_Z}, {XINPUT_GAMEPAD_START, PC_PAD_START}};
    static LONG         known = 0;      // the ones there the time before
    const LONG          there = plugged;

    for (int i = 0; i < XUSER_MAX_COUNT; ++i)
        if (there & ~known & (1 << i))
            pc_players_plugged(players, i);
    known = there;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
    {
        XINPUT_STATE    state;
        pc_gamepad      pad = {0};

        if (!(there & (1 << i)))
            continue;
        if (read_pad(i, &state) != ERROR_SUCCESS)
        {
            /* Unplugged, or its battery's empty: nothing held any more */
            fprintf(stderr, "PC: gamepad %lu gone\n", i + 1);
            held[i] = (pc_gamepad_held){0};
            InterlockedAnd(&plugged, ~(1 << i));
            known &= ~(1 << i);
            pc_players_gone(players, (int)i);
            continue;
        }
        for (size_t b = 0; b < sizeof(buttons) / sizeof(buttons[0]); ++b)
            if (state.Gamepad.wButtons & buttons[b].theirs)
                pad.buttons |= buttons[b].ours;
        pad.x = state.Gamepad.sThumbLX;
        pad.y = state.Gamepad.sThumbLY;
        pad.left_trigger = state.Gamepad.bLeftTrigger;
        pad.right_trigger = state.Gamepad.bRightTrigger;
        pc_players_pressed(players, (int)i, pc_gamepad_buttons(&pad, &held[i]));
    }
}

void                    pc_gamepad_shake(const pc_players *players, const unsigned int speeds[2])
{
    bool                changed = false;

    for (int i = 0; i < XUSER_MAX_COUNT; ++i)
    {
        LONG            now = 0;

        for (int p = 0; players != NULL && p < 2; ++p)
            if (pc_players_there(players, p) && players->player[p].who == i)
                now = (LONG)speeds[p];
        changed |= InterlockedExchange(&speeds_of[i], now) != now;
    }
    if (changed && shaken != NULL)
        SetEvent(shaken);
}

_Bool                   pc_gamepad_shakes(int gamepad)
{
    return shake_pad != NULL && gamepad >= 0 && (plugged & (1 << gamepad));
}

/* (XInput shows every gamepad as an Xbox one) */
pc_names                pc_gamepad_names(int gamepad)
{
    return gamepad == PC_KEYBOARD ? PC_NAMES_KEYBOARD : PC_NAMES_XBOX;
}

/* A motor goes on with the last speed it was given, whatever becomes of the program that gave it */
void                    pc_gamepad_stop(void)
{
    XINPUT_VIBRATION    none = {0, 0};

    if (shake_pad == NULL)
        return;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
    {
        InterlockedExchange(&speeds_of[i], 0);
        if (plugged & (1 << i))
            shake_pad(i, &none);
    }
}
