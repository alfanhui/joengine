/** @file pc_window.c
 *  @brief The window, its keyboard and the rhythm of its screen, on Windows (pc/sdl: on the other systems)
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <dwmapi.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "../pc_internal.h"

static HWND             window;
static bool             closed = false;
static bool             full = false;

/* Full screen the way Windows' own programs do it: the window loses its edges and covers its screen, the taskbar too. The
   screen's own mode isn't touched: it's at once, and other windows, or a second screen, stay as they were */
void                    pc_window_set_full(_Bool on)
{
    static WINDOWPLACEMENT before = {.length = sizeof(before)};
    MONITORINFO         screen = {.cbSize = sizeof(screen)};

    if (on == full)
        return;
    if (on)
    {
        if (!GetWindowPlacement(window, &before) ||
            !GetMonitorInfoA(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &screen))
            return;
        full = true;
        SetWindowLongPtrA(window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(window, HWND_TOP, screen.rcMonitor.left, screen.rcMonitor.top, screen.rcMonitor.right - screen.rcMonitor.left,
                     screen.rcMonitor.bottom - screen.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    else
    {
        full = false;
        SetWindowLongPtrA(window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPlacement(window, &before);
        SetWindowPos(window, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
}

_Bool                   pc_window_is_full(void)
{
    return full;
}

static LRESULT CALLBACK on_message(HWND w, UINT message, WPARAM a, LPARAM b)
{
    const bool          again = (b & (1 << 30)) != 0;   // (a key: held, Windows sends it again and again)

    if (message == WM_CLOSE)
    {
        closed = true;
        return 0;
    }
    if ((message == WM_SYSKEYDOWN && a == VK_RETURN) || (message == WM_KEYDOWN && a == VK_F11))
    {
        if (!again)
            pc_window_set_full(!full);
        return 0;
    }
    if (message == WM_SYSCHAR && a == VK_RETURN)
        return 0;       // (else Windows beeps: no menu has that key)
    if (message == WM_KEYDOWN && a == VK_ESCAPE)
    {
        pc_window_set_full(false);
        return 0;
    }
    if (message == WM_SETCURSOR && LOWORD(b) == HTCLIENT && full)
    {
        SetCursor(NULL);
        return TRUE;
    }
    return DefWindowProcA(w, message, a, b);
}

void                    pc_window_error(const char *text)
{
    wchar_t     w[PC_PATH + 100];

    if (MultiByteToWideChar(CP_UTF8, 0, text, -1, w, PC_PATH + 100) != 0)
        MessageBoxW(NULL, w, NULL, MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

void                    pc_window_open(void)
{
    WNDCLASSA   c = {0};
    RECT        r = {0}, free;
    HDC         dc;
    int         dots;
    pc_place    p;

    /* Else on a screen set to 125% and so on, Windows enlarges the window's picture itself, blurred. So it's made that much
       bigger here instead (96 dots an inch: 100%) */
    SetProcessDPIAware();
    dc = GetDC(NULL);
    dots = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(NULL, dc);
    r.right = PC_WIDTH * 3 * dots / 96;
    r.bottom = PC_HEIGHT * 3 * dots / 96;
    /* (and no bigger than 9/10 of the screen without its taskbar: a laptop's at 150% has 1080 lines, and that asks for 1080) */
    if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &free, 0))
    {
        p = pc_window_fit((free.right - free.left) * 9 / 10, (free.bottom - free.top) * 9 / 10);
        if (p.height < r.bottom)
        {
            r.right = p.width;
            r.bottom = p.height;
        }
    }
    c.lpfnWndProc = on_message;
    c.hInstance = GetModuleHandleA(NULL);
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.lpszClassName = "jo_pc";
    RegisterClassA(&c);
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    window = CreateWindowA("jo_pc", pc_title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
                           r.right - r.left, r.bottom - r.top, NULL, NULL, c.hInstance, NULL);
    pc_gamepad_open();
    atexit(pc_gamepad_stop);
}

_Bool                   pc_window_show(const unsigned int *picture, int width, int height)
{
    BITMAPINFO  info = {{sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0}, {{0, 0, 0, 0}}};
    MSG         m;
    RECT        r;
    HDC         dc;
    pc_place    p;

    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    GetClientRect(window, &r);
    dc = GetDC(window);
    p = pc_window_fit(r.right, r.bottom);
    if (p.x > 0 || p.y > 0)     // (black on both sides, or above and below: only there, or the picture would flicker)
    {
        PatBlt(dc, 0, 0, p.x ? p.x : r.right, p.x ? r.bottom : p.y, BLACKNESS);
        PatBlt(dc, p.x ? p.x + p.width : 0, p.x ? 0 : p.y + p.height, r.right, r.bottom, BLACKNESS);
    }
    StretchDIBits(dc, p.x, p.y, p.width, p.height, 0, 0, width, height, picture, &info, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(window, dc);
    return !closed;
}

_Bool                   pc_window_is_60hz(void)
{
    DWM_TIMING_INFO     t = {.cbSize = sizeof(t)};
    double              hz;

    /* Else Sleep(1) sleeps until the next tick of Windows' clock: up to 15.6 ms */
    timeBeginPeriod(1);
    if (FAILED(DwmGetCompositionTimingInfo(NULL, &t)) || t.rateRefresh.uiDenominator == 0)
        return false;
    hz = (double)t.rateRefresh.uiNumerator / t.rateRefresh.uiDenominator;
    return hz > 59 && hz < 61;
}

void                    pc_window_wait_screen(void)
{
    DwmFlush();
}

void                    pc_window_keys(pc_players *players)
{
    /* Arrows, Enter: START, A S D: A B C, Q W E: X Y Z, 1 and 3: L and R */
    static const struct { int key; unsigned short bit; } keys[] = {
        {VK_RIGHT, PC_PAD_RIGHT}, {VK_LEFT, PC_PAD_LEFT}, {VK_DOWN, PC_PAD_DOWN}, {VK_UP, PC_PAD_UP},
        {'A', PC_PAD_A}, {'D', PC_PAD_C}, {'S', PC_PAD_B}, {'3', PC_PAD_R}, {'Q', PC_PAD_X}, {'W', PC_PAD_Y}, {'E', PC_PAD_Z},
        {'1', PC_PAD_L}};
    static _Bool enter_used = false;
    const bool in_front = GetForegroundWindow() == window;
    const bool enter = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0, alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool start = pc_enter_is_start(enter, alt, &enter_used);
    unsigned int speeds[2];

    pc_rumble_now(speeds);
    pc_players_read(players);
    /* (another window in front: what's pressed isn't for the game. A gamepad is heard by all of them) */
    if (in_front)
    {
        pc_gamepad_read(players);
        for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
            if (GetAsyncKeyState(keys[i].key) & 0x8000)
                pc_players_pressed(players, PC_KEYBOARD, keys[i].bit);
        if (start)
            pc_players_pressed(players, PC_KEYBOARD, PC_PAD_START);
    }
    /* (nor does the gamepad shake for a game that isn't in front) */
    pc_gamepad_shake(in_front ? players : NULL, speeds);
}
