/* PS5: SDL's "dummy" audio driver, played for real through sceAudioOut.
 * Replaces src/audio/dummy/SDL_dummyaudio.c in this build's copy of SDL.
 * sceAudioOutOutput returns once the buffer before it has begun to play, which
 * is what paces SDL's audio thread. */
#include "SDL_internal.h"

#include "../SDL_sysaudio.h"
#include "SDL_dummyaudio.h"

int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, unsigned int len, unsigned int freq, unsigned int param);
int sceAudioOutOutput(int handle, const void *ptr);
int sceAudioOutClose(int handle);

static int s_port = -1;
static Uint8 *s_buffers[2];
static int s_next;

static bool PS5AUDIO_WaitDevice(SDL_AudioDevice *device)
{
    (void)device;
    return true;
}

static bool PS5AUDIO_PlayDevice(SDL_AudioDevice *device, const Uint8 *buffer, int buflen)
{
    (void)device; (void)buflen;
    const int result = sceAudioOutOutput(s_port, buffer);
    s_next ^= 1;
    if (result < 0) {
        /* (never a thread spinning on an output that refuses) */
        SDL_Delay(10);
    }
    return true;
}

static Uint8 *PS5AUDIO_GetDeviceBuf(SDL_AudioDevice *device, int *buffer_size)
{
    (void)device; (void)buffer_size;
    return s_buffers[s_next];
}

static void PS5AUDIO_CloseDevice(SDL_AudioDevice *device)
{
    if (device->hidden) {
        if (s_port >= 0) {
            sceAudioOutOutput(s_port, NULL);
            sceAudioOutClose(s_port);
            s_port = -1;
        }
        for (int i = 0; i < 2; ++i) {
            SDL_aligned_free(s_buffers[i]);
            s_buffers[i] = NULL;
        }
        SDL_free(device->hidden);
        device->hidden = NULL;
    }
}

static bool PS5AUDIO_OpenDevice(SDL_AudioDevice *device)
{
    if (device->recording) {
        return SDL_SetError("no recording on the PS5");
    }
    device->hidden = (struct SDL_PrivateAudioData *)SDL_calloc(1, sizeof(*device->hidden));
    if (!device->hidden) {
        return false;
    }
    device->spec.format = SDL_AUDIO_S16LE;
    device->spec.channels = 2;
    device->spec.freq = 48000;
    /* The console takes multiples of 256 frames, up to 2048. */
    device->sample_frames = SDL_clamp((device->sample_frames + 255) & ~255, 256, 2048);
    SDL_UpdatedAudioDeviceFormat(device);

    for (int i = 0; i < 2; ++i) {
        s_buffers[i] = (Uint8 *)SDL_aligned_alloc(64, (size_t)device->buffer_size);
        if (!s_buffers[i]) {
            return false;
        }
        SDL_memset(s_buffers[i], 0, (size_t)device->buffer_size);
    }
    /* 0xFF the system's user, 0 the main output, 1 stereo S16. */
    s_port = sceAudioOutOpen(0xFF, 0, 0, (unsigned int)device->sample_frames, 48000, 1);
    if (s_port < 0) {
        return SDL_SetError("sceAudioOutOpen: 0x%x", (unsigned int)s_port);
    }
    return true;
}

static bool PS5AUDIO_Init(SDL_AudioDriverImpl *impl)
{
    sceAudioOutInit(); /* (an error when it already was: harmless) */
    impl->OpenDevice = PS5AUDIO_OpenDevice;
    impl->CloseDevice = PS5AUDIO_CloseDevice;
    impl->WaitDevice = PS5AUDIO_WaitDevice;
    impl->PlayDevice = PS5AUDIO_PlayDevice;
    impl->GetDeviceBuf = PS5AUDIO_GetDeviceBuf;
    impl->OnlyHasDefaultPlaybackDevice = true;
    return true;
}

AudioBootStrap DUMMYAUDIO_bootstrap = {
    "dummy", "PS5 audio output", PS5AUDIO_Init, true, false
};
