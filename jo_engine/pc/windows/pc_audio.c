/** @file pc_audio.c
 *  @brief The sound card, on Windows (WASAPI; pc/sdl: on the other systems).
 *
 *  A thread of its own asks pc_sound.c for samples whenever the card has room, at the card's pace. So a picture that's late
 *  doesn't make the sound stutter, and the two clocks (the card's, the screen's) don't have to agree. About 20 ms of sound
 *  is waiting at most: more would be heard late, after what it goes with.
 *
 *  No card, or its headphones pulled out: the game goes on in silence, and looks for one again every half second. Another
 *  one chosen in Windows (or plugged in, and Windows takes it): the sound moves there.
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include "../pc_internal.h"

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
# define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM         0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
# define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY    0x08000000
#endif
#define BUFFER_100NS    200000      // 20 ms

static SRWLOCK          lock = SRWLOCK_INIT;

/* The game writes the keys while the thread makes the sound */
void                    pc_audio_lock(void) { AcquireSRWLockExclusive(&lock); }
void                    pc_audio_unlock(void) { ReleaseSRWLockExclusive(&lock); }

/* Windows says when it uses another card (on a thread of its own). An object with 5 functions to give it, one of use */
static volatile LONG    card_changed = 0;

static HRESULT WINAPI   query(IMMNotificationClient *me, REFIID id, void **object)
{
    *object = IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IMMNotificationClient) ? me : NULL;
    return *object ? S_OK : E_NOINTERFACE;
}

/* (it's never freed: nothing to count) */
static ULONG WINAPI     count(IMMNotificationClient *me) { (void)me; return 1; }
static HRESULT WINAPI   state(IMMNotificationClient *me, LPCWSTR id, DWORD now) { (void)me; (void)id; (void)now; return S_OK; }
static HRESULT WINAPI   added(IMMNotificationClient *me, LPCWSTR id) { (void)me; (void)id; return S_OK; }
static HRESULT WINAPI   value(IMMNotificationClient *me, LPCWSTR id, const PROPERTYKEY key)
{
    (void)me; (void)id; (void)key;
    return S_OK;
}

static HRESULT WINAPI   changed(IMMNotificationClient *me, EDataFlow flow, ERole role, LPCWSTR id)
{
    (void)me; (void)id;
    if (flow == eRender && role == eConsole)
        InterlockedExchange(&card_changed, 1);
    return S_OK;
}

/* Plays on the card that Windows uses now, until it uses another one, or this one fails (unplugged...) */
static void             play_until_lost(IMMDeviceEnumerator *all, HANDLE room)
{
    WAVEFORMATEX        format = {WAVE_FORMAT_PCM, 2, PC_SOUND_RATE, PC_SOUND_RATE * 4, 4, 16, 0};
    IMMDevice           *card = NULL;
    IAudioClient        *client = NULL;
    IAudioRenderClient  *render = NULL;
    BYTE                *out;
    UINT32              size, waiting;

    InterlockedExchange(&card_changed, 0);
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(all, eRender, eConsole, &card)) &&
        SUCCEEDED(IMMDevice_Activate(card, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&client)) &&
        SUCCEEDED(IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED,
                                          AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                          AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, BUFFER_100NS, 0, &format, NULL)) &&
        SUCCEEDED(IAudioClient_SetEventHandle(client, room)) && SUCCEEDED(IAudioClient_GetBufferSize(client, &size)) &&
        SUCCEEDED(IAudioClient_GetService(client, &IID_IAudioRenderClient, (void **)&render)) &&
        SUCCEEDED(IAudioClient_Start(client)))
        while (!card_changed && WaitForSingleObject(room, 2000) == WAIT_OBJECT_0 && SUCCEEDED(IAudioClient_GetCurrentPadding(client, &waiting)))
        {
            if (waiting >= size)
                continue;
            if (FAILED(IAudioRenderClient_GetBuffer(render, size - waiting, &out)))
                break;
            pc_sound_render((short *)out, (int)(size - waiting));
            IAudioRenderClient_ReleaseBuffer(render, size - waiting, 0);
        }
    if (render)
        IAudioRenderClient_Release(render);
    if (client)
        IAudioClient_Release(client);
    if (card)
        IMMDevice_Release(card);
}

static DWORD WINAPI     audio_thread(void *unused)
{
    static IMMNotificationClientVtbl functions = {query, count, count, state, added, added, changed, value};
    static IMMNotificationClient told = {&functions};
    IMMDeviceEnumerator *all = NULL;
    HANDLE              room = CreateEventA(NULL, FALSE, FALSE, NULL);

    (void)unused;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED)) ||
        FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&all)))
        return 0;
    IMMDeviceEnumerator_RegisterEndpointNotificationCallback(all, &told);
    for (;;)
    {
        play_until_lost(all, room);
        if (!card_changed)
            Sleep(500);
    }
}

void                    pc_audio_open(void)
{
    CreateThread(NULL, 0, audio_thread, NULL, 0, NULL);
}
