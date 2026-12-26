/** @file pc_system.c
 *  @brief What the program asks of Windows: memory at given addresses, a crash told, the clock, the files of the saves
 *  (pc/posix/pc_system.c: the same, of Linux and of a Mac)
 *
 *  Paths are UTF-8 between the files of pc/, and Windows' own 16 bits characters only here.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <io.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../pc_internal.h"

_Bool                   pc_system_map(unsigned int address, unsigned int size)
{
    void * const        at = (void *)(size_t)address;

    return VirtualAlloc(at, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == at;
}

/* A crash: where, for addr2line (the program is always at the same address) */
static LONG WINAPI      on_crash(EXCEPTION_POINTERS *e)
{
    const EXCEPTION_RECORD *r = e->ExceptionRecord;

    fprintf(stderr, "PC: CRASH %08lX at %p", r->ExceptionCode, r->ExceptionAddress);
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
        fprintf(stderr, ", %s %p", r->ExceptionInformation[0] ? "writing" : "reading", (void *)r->ExceptionInformation[1]);
    fprintf(stderr, " (VBLANK %u)\n", pc_vblanks);
    pc_gamepad_stop();
    ExitProcess(3);
}

/* Hidden runs: no VBLANK for 3 seconds, so a loop waits for hardware that isn't imitated. Says where: the program's
   counter, and what looks like return addresses on its stack (for addr2line) */
static HANDLE           program_thread;
static DWORD WINAPI     watch(void *unused)
{
    extern char __ImageBase[], etext[];
    unsigned int before;

    (void)unused;
    for (;;)
    {
        CONTEXT c = {.ContextFlags = CONTEXT_CONTROL};

        before = pc_vblanks;
        Sleep(3000);
        if (pc_vblanks != before)
            continue;
        SuspendThread(program_thread);
        GetThreadContext(program_thread, &c);
#ifdef _WIN64
        const size_t *stack = (const size_t *)c.Rsp, at = c.Rip;
#else
        const size_t *stack = (const size_t *)c.Esp, at = c.Eip;
#endif
        fprintf(stderr, "PC: STUCK after VBLANK %u: %p", pc_vblanks, (void *)at);
        for (int i = 0, n = 0; i < 400 && n < 12; ++i)
            if (stack[i] > (size_t)__ImageBase + 0x1000 && stack[i] < (size_t)etext && ++n)
                fprintf(stderr, " %p", (void *)stack[i]);
        fprintf(stderr, "\n");
        ExitProcess(4);
    }
}

void                    pc_system_watch(void)
{
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &program_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CreateThread(NULL, 0, watch, NULL, 0, NULL);
}

/* The program has no console of its own (linked with -mwindows): a player would have a black window beside the game.
   Started from one, what it writes goes there; written to a file or read by another program, it goes there already */
static void             use_console(void)
{
    if (GetFileType(GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_UNKNOWN || !AttachConsole(ATTACH_PARENT_PROCESS))
        return;
    freopen("CONOUT$", "w", stdout);
    freopen("CONOUT$", "w", stderr);
}

/* Before main() */
static void __attribute__((constructor(101))) start(void)   // (101: the first ones, before a C++ game's global objects)
{
    pc_machine_memories();
    use_console();
    SetUnhandledExceptionFilter(on_crash);
    pc_machine_start(__argc, __argv);
}

void                    pc_system_clock(int now[7])
{
    SYSTEMTIME          t;

    GetLocalTime(&t);
    now[0] = t.wYear;
    now[1] = t.wMonth;
    now[2] = t.wDay;
    now[3] = t.wDayOfWeek;
    now[4] = t.wHour;
    now[5] = t.wMinute;
    now[6] = t.wSecond;
}

double                  pc_milliseconds(void)
{
    LARGE_INTEGER       now, second;

    QueryPerformanceFrequency(&second);
    QueryPerformanceCounter(&now);
    return now.QuadPart * 1000.0 / second.QuadPart;
}

void                    pc_sleep_1ms(void)
{
    Sleep(1);
}

/*
** The saves
*/
static bool             wide(const char *path, wchar_t *out, int room)
{
    return MultiByteToWideChar(CP_UTF8, 0, path, -1, out, room) != 0;
}

void                    pc_system_beside(const char *name, char path[PC_PATH])
{
    wchar_t             program[PC_PATH];
    const DWORD         n = GetModuleFileNameW(NULL, program, PC_PATH);
    size_t              length;

    path[0] = 0;
    if (n == 0 || n >= PC_PATH)
        return;
    wcsrchr(program, L'\\')[1] = 0;
    if (WideCharToMultiByte(CP_UTF8, 0, program, -1, path, PC_PATH, NULL, NULL) == 0)
        path[0] = 0;
    length = strlen(path);
    if (snprintf(path + length, PC_PATH - length, "%s", name) >= (int)(PC_PATH - length))
        path[0] = 0;
}

/* Windows' folder for them, then the program's name (not its folder: Steam deletes that one with the game) */
void                    pc_system_saves(const char *asked, char folder[PC_PATH])
{
    static const GUID   saved_games = {0x4C5C32FF, 0xBB9D, 0x43B0, {0xB5, 0xB4, 0x2D, 0x72, 0xE5, 0x4E, 0xAA, 0xA4}};
    wchar_t             path[MAX_PATH] = L"", program[MAX_PATH], *name, *dot;
    PWSTR               games = NULL;

    if (asked != NULL)
        MultiByteToWideChar(CP_ACP, 0, asked, -1, path, MAX_PATH);
    else if (SUCCEEDED(SHGetKnownFolderPath(&saved_games, KF_FLAG_CREATE, NULL, &games)))
    {
        GetModuleFileNameW(NULL, program, MAX_PATH);
        name = wcsrchr(program, L'\\') + 1;
        dot = wcsrchr(name, L'.');
        if (dot != NULL)
            *dot = 0;
        if (wcslen(games) + wcslen(name) < MAX_PATH - 60)   // (room for the save's name after it)
            swprintf(path, MAX_PATH, L"%ls\\%ls", games, name);
        CoTaskMemFree(games);
    }
    if (WideCharToMultiByte(CP_UTF8, 0, path, -1, folder, PC_PATH, NULL, NULL) == 0)
        folder[0] = 0;
}

FILE                    *pc_file_open(const char *path, const char *mode)
{
    wchar_t             w[PC_PATH], m[8];

    return wide(path, w, PC_PATH) && wide(mode, m, 8) ? _wfopen(w, m) : NULL;
}

_Bool                   pc_file_to_disk(FILE *f)
{
    return fflush(f) == 0 && _commit(_fileno(f)) == 0;
}

_Bool                   pc_file_replace(const char *from, const char *to)
{
    wchar_t             f[PC_PATH], t[PC_PATH];

    return wide(from, f, PC_PATH) && wide(to, t, PC_PATH) &&
           MoveFileExW(f, t, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

_Bool                   pc_file_delete(const char *path)
{
    wchar_t             w[PC_PATH];

    return wide(path, w, PC_PATH) &&
           (DeleteFileW(w) || GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND);
}

void                    pc_folder_make(const char *path)
{
    wchar_t             w[PC_PATH];

    if (wide(path, w, PC_PATH))
        CreateDirectoryW(w, NULL);
}

void                    pc_folder_list(const char *path, void (*each)(const char *name))
{
    char                all[PC_PATH + 2], name[MAX_PATH * 3];
    wchar_t             w[PC_PATH];
    WIN32_FIND_DATAW    found;
    HANDLE              h;

    snprintf(all, sizeof(all), "%s/*", path);
    if (!wide(all, w, PC_PATH) || (h = FindFirstFileW(w, &found)) == INVALID_HANDLE_VALUE)
        return;     // (none yet)
    do
        if (WideCharToMultiByte(CP_UTF8, 0, found.cFileName, -1, name, sizeof(name), NULL, NULL) != 0)
            each(name);
    while (FindNextFileW(h, &found));
    FindClose(h);
}
