/** @file pc_sdl.c
 *  @brief The window, the keyboard, the gamepads and the sound card by SDL2 (Linux, a Mac; pc/windows: Windows' own)
 *
 *  SDL is a library that does these on any system, and Steam has it on each Linux computer and Steam Deck.
 */
#include <SDL.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "../pc_internal.h"

static SDL_Window       *window;
static SDL_Renderer     *renderer;
static SDL_Texture      *screen;        // the game's picture
static bool             closed = false;
static bool             follow = false; // the screen's rhythm (pc_window_is_60hz())

/*
** The gamepads
*/
#define PADS            4
static SDL_GameController *pads[PADS];
static pc_gamepad_held  held[PADS];

static void             plugged_in(pc_players *players, int device)
{
    int                 i = 0;

    while (i < PADS && pads[i] != NULL)
        ++i;
    if (i == PADS || !SDL_IsGameController(device) || (pads[i] = SDL_GameControllerOpen(device)) == NULL)
        return;
    fprintf(stderr, "PC: gamepad %d plugged in: %s, %s\n", i + 1, SDL_GameControllerName(pads[i]),
            SDL_GameControllerHasRumble(pads[i]) ? "with rumble" : "no rumble");
    held[i] = (pc_gamepad_held){0};
    pc_players_plugged(players, i);
}

static void             gone(pc_players *players, SDL_JoystickID which)
{
    for (int i = 0; i < PADS; ++i)
        if (pads[i] != NULL && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[i])) == which)
        {
            fprintf(stderr, "PC: gamepad %d gone\n", i + 1);
            SDL_GameControllerClose(pads[i]);
            pads[i] = NULL;
            pc_players_gone(players, i);
        }
}

/* (the gamepads there at the start: SDL tells of each one as of one just plugged in) */
void                    pc_gamepad_open(void) {}

void                    pc_gamepad_read(pc_players *players)
{
    static const struct { SDL_GameControllerButton theirs; unsigned short ours; } buttons[] = {
        {SDL_CONTROLLER_BUTTON_DPAD_UP, PC_PAD_UP}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, PC_PAD_DOWN},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT, PC_PAD_LEFT}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, PC_PAD_RIGHT},
        {SDL_CONTROLLER_BUTTON_A, PC_PAD_A}, {SDL_CONTROLLER_BUTTON_B, PC_PAD_B}, {SDL_CONTROLLER_BUTTON_X, PC_PAD_X},
        {SDL_CONTROLLER_BUTTON_Y, PC_PAD_Y}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PC_PAD_C},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PC_PAD_Z}, {SDL_CONTROLLER_BUTTON_START, PC_PAD_START}};

    for (int i = 0; i < PADS; ++i)
    {
        SDL_GameController * const c = pads[i];
        pc_gamepad      pad = {0};

        if (c == NULL)
            continue;
        for (size_t b = 0; b < sizeof(buttons) / sizeof(buttons[0]); ++b)
            if (SDL_GameControllerGetButton(c, buttons[b].theirs))
                pad.buttons |= buttons[b].ours;
        /* (SDL's stick: down is positive; its triggers: 0 to 32767) */
        pad.x = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX);
        pad.y = -SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY);
        pad.left_trigger = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) >> 7;
        pad.right_trigger = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) >> 7;
        pc_players_pressed(players, i, pc_gamepad_buttons(&pad, &held[i]));
    }
}

/* A speed is sent with a time, and sent again before it's over: a motor never goes on for long after a program that crashed */
#define SENT_FOR        1000    // ms
void                    pc_gamepad_shake(const pc_players *players, const unsigned int speeds[2])
{
    static unsigned int sent[PADS];
    static Uint32       when[PADS];

    for (int i = 0; i < PADS; ++i)
    {
        unsigned int    now = 0;

        for (int p = 0; players != NULL && p < 2; ++p)
            if (pc_players_there(players, p) && players->player[p].who == i)
                now = speeds[p];
        if (pads[i] == NULL)
            sent[i] = 0;
        else if (now != sent[i] || (now != 0 && SDL_GetTicks() - when[i] > SENT_FOR / 2))
        {
            SDL_GameControllerRumble(pads[i], (Uint16)((now >> 8 & 255) * 257), (Uint16)((now & 255) * 257), SENT_FOR);
            sent[i] = now;
            when[i] = SDL_GetTicks();
        }
    }
}

_Bool                   pc_gamepad_shakes(int gamepad)
{
    return gamepad >= 0 && pads[gamepad] != NULL && SDL_GameControllerHasRumble(pads[gamepad]);
}

pc_names                pc_gamepad_names(int gamepad)
{
    if (gamepad < 0 || pads[gamepad] == NULL)
        return PC_NAMES_KEYBOARD;
    switch (SDL_GameControllerGetType(pads[gamepad]))
    {
    case SDL_CONTROLLER_TYPE_PS3:
    case SDL_CONTROLLER_TYPE_PS4:
    case SDL_CONTROLLER_TYPE_PS5:
        return PC_NAMES_L1_R1;
    default:
        return PC_NAMES_XBOX;
    }
}

/* (closed, a gamepad gets what was still to be sent to it) */
void                    pc_gamepad_stop(void)
{
    for (int i = 0; i < PADS; ++i)
        if (pads[i] != NULL)
        {
            SDL_GameControllerRumble(pads[i], 0, 0, 0);
            SDL_GameControllerClose(pads[i]);
            pads[i] = NULL;
        }
}

/*
** The window
*/
void                    pc_window_error(const char *text)
{
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Error", text, NULL);
}

static void             check(bool ok, const char *what)
{
    if (ok)
        return;
    fprintf(stderr, "PC: %s: %s\n", what, SDL_GetError());
    exit(1);
}

/* (SDL_WINDOW_FULLSCREEN_DESKTOP: a window as big as the screen. The screen's own mode isn't touched) */
void                    pc_window_set_full(_Bool on)
{
    if (on != pc_window_is_full() && SDL_SetWindowFullscreen(window, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) == 0)
        SDL_ShowCursor(on ? SDL_DISABLE : SDL_ENABLE);
}

_Bool                   pc_window_is_full(void)
{
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

/* A key that's the window's own, not the game's */
static void             window_key(const SDL_KeyboardEvent *k)
{
    const SDL_Keycode   key = k->keysym.sym;
    bool                change = key == SDLK_F11 || (key == SDLK_RETURN && (k->keysym.mod & KMOD_ALT));

#ifdef __APPLE__
    change |= key == SDLK_f && (k->keysym.mod & KMOD_GUI);      // (a Mac keeps F11 for itself)
#endif
    if (k->repeat)
        return;
    if (change)
        pc_window_set_full(!pc_window_is_full());
    else if (key == SDLK_ESCAPE)
        pc_window_set_full(false);
}

void                    pc_window_open(void)
{
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) == 0, "no screen");
    window = SDL_CreateWindow(pc_title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, PC_WIDTH * 3, PC_HEIGHT * 3,
                              SDL_WINDOW_RESIZABLE);
    check(window != NULL, "no window");
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
    if (renderer == NULL)
        renderer = SDL_CreateRenderer(window, -1, 0);
    check(renderer != NULL, "no way to draw in the window");
    SDL_RenderSetLogicalSize(renderer, PC_WIDTH, PC_HEIGHT);    // (a TV's shape in any window, black beside it: a Steam Deck's)
    pc_gamepad_open();
    atexit(pc_gamepad_stop);
}

_Bool                   pc_window_is_60hz(void)
{
    SDL_DisplayMode     mode;
    SDL_RendererInfo    info;

    follow = SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(window), &mode) == 0 && mode.refresh_rate >= 59 &&
             mode.refresh_rate <= 61 && SDL_GetRendererInfo(renderer, &info) == 0 && (info.flags & SDL_RENDERER_PRESENTVSYNC);
    if (!follow)
        SDL_RenderSetVSync(renderer, 0);
    return follow;
}

/* Following the screen: SDL shows a picture when the screen is refreshed, and waits for that. So it's asked to here, as the
   next frame is waited for, and not when the picture is drawn: the pad is read after the wait, as late as can be */
void                    pc_window_wait_screen(void)
{
    SDL_RenderPresent(renderer);
}

_Bool                   pc_window_show(const unsigned int *picture, int width, int height)
{
    static int          had_width = 0, had_height = 0;

    if (width != had_width || height != had_height)     // (the first picture, or the game has changed its screen mode)
    {
        if (screen != NULL)
            SDL_DestroyTexture(screen);
        screen = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, width, height);
        check(screen != NULL, "no picture for the window");
        had_width = width;
        had_height = height;
    }
    SDL_UpdateTexture(screen, NULL, picture, width * (int)sizeof(*picture));
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, screen, NULL, NULL);
    if (!follow)
        SDL_RenderPresent(renderer);
    return !closed;
}

void                    pc_window_keys(pc_players *players)
{
    /* Arrows, Enter: START, A S D: A B C, Q W E: X Y Z, 1 and 3: L and R. By their place: the same fingers on any keyboard */
    static const struct { SDL_Scancode key; unsigned short bit; } keys[] = {
        {SDL_SCANCODE_RIGHT, PC_PAD_RIGHT}, {SDL_SCANCODE_LEFT, PC_PAD_LEFT}, {SDL_SCANCODE_DOWN, PC_PAD_DOWN},
        {SDL_SCANCODE_UP, PC_PAD_UP}, {SDL_SCANCODE_A, PC_PAD_A}, {SDL_SCANCODE_D, PC_PAD_C},
        {SDL_SCANCODE_S, PC_PAD_B}, {SDL_SCANCODE_3, PC_PAD_R}, {SDL_SCANCODE_Q, PC_PAD_X}, {SDL_SCANCODE_W, PC_PAD_Y},
        {SDL_SCANCODE_E, PC_PAD_Z}, {SDL_SCANCODE_1, PC_PAD_L}};
    static _Bool        enter_used = false;
    unsigned int        speeds[2];
    const Uint8         *down;
    bool                in_front, start;
    SDL_Event           e;

    pc_rumble_now(speeds);
    pc_players_read(players);
    while (SDL_PollEvent(&e))
        if (e.type == SDL_QUIT)
            closed = true;
        else if (e.type == SDL_KEYDOWN)
            window_key(&e.key);
        else if (e.type == SDL_CONTROLLERDEVICEADDED)
            plugged_in(players, e.cdevice.which);
        else if (e.type == SDL_CONTROLLERDEVICEREMOVED)
            gone(players, e.cdevice.which);
    down = SDL_GetKeyboardState(NULL);
    start = pc_enter_is_start(down[SDL_SCANCODE_RETURN], (SDL_GetModState() & KMOD_ALT) != 0, &enter_used);
    /* (another window in front: what's pressed isn't for the game, nor does the gamepad shake for it) */
    in_front = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    if (in_front)
    {
        pc_gamepad_read(players);
        for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
            if (down[keys[i].key])
                pc_players_pressed(players, PC_KEYBOARD, keys[i].bit);
        if (start)
            pc_players_pressed(players, PC_KEYBOARD, PC_PAD_START);
    }
    pc_gamepad_shake(in_front ? players : NULL, speeds);
}

/*
** The sound card: a thread of SDL's asks for samples whenever it has room, at the card's pace (pc/windows/pc_audio.c says why)
*/
static void             more_sound(void *unused, Uint8 *out, int bytes)
{
    (void)unused;
    pc_sound_render((short *)out, bytes / 4);
}

void                    pc_audio_open(void)
{
    const SDL_AudioSpec asked = {.freq = PC_SOUND_RATE, .format = AUDIO_S16SYS, .channels = 2, .samples = 512,  // (12 ms)
                                 .callback = more_sound};
    SDL_AudioDeviceID   card = 0;

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0)
        card = SDL_OpenAudioDevice(NULL, 0, &asked, NULL, 0);
    if (card == 0)
    {
        fprintf(stderr, "PC: no sound: %s\n", SDL_GetError());  // (the game goes on in silence)
        return;
    }
    SDL_PauseAudioDevice(card, 0);
}
