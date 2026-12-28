#include "audio_sdl.h"

#include <SDL2/SDL.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static SDL_AudioDeviceID g_dev = 0;
static int               g_rate = 0;
static int               g_ch   = 0;
static Uint32            g_last_err_ms = 0;
static pthread_mutex_t   g_mtx  = PTHREAD_MUTEX_INITIALIZER;

static void decode_type_to_fmt(uint32_t dt, int *rate, int *ch) {
    switch (dt) {
    case 1: *rate = 44100; *ch = 2; break;
    case 2: *rate = 44100; *ch = 2; break;
    case 3: *rate = 8000;  *ch = 1; break;
    case 4: *rate = 48000; *ch = 2; break;
    case 5: *rate = 16000; *ch = 1; break;
    case 6: *rate = 24000; *ch = 1; break;
    case 7: *rate = 16000; *ch = 2; break;
    default: *rate = 44100; *ch = 2; break;
    }
}

static void open_locked(int rate, int ch) {
    if (g_dev && g_rate == rate && g_ch == ch) return;
    if (g_dev) {
        SDL_CloseAudioDevice(g_dev);
        g_dev = 0;
    }
    SDL_AudioSpec want;
    SDL_zero(want);
    want.freq     = rate;
    want.format   = AUDIO_S16LSB;
    want.channels = (Uint8)ch;
    want.samples  = 1024;
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (g_dev) {
        g_rate = rate;
        g_ch   = ch;
        SDL_PauseAudioDevice(g_dev, 0);
        printf("[AUDIO] Opened SDL audio (%s) %d Hz %d ch\n",
               SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?",
               rate, ch);
        fflush(stdout);
    } else {
        Uint32 now = SDL_GetTicks();
        if (g_last_err_ms == 0 || (now - g_last_err_ms) >= 3000u) {
            g_last_err_ms = now;
            fprintf(stderr, "[AUDIO] SDL_OpenAudioDevice failed (%s): %s\n",
                    SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?",
                    SDL_GetError());
        }
    }
}

void audio_sdl_init(void) {
    /* Device opens lazily on first PCM packet with exact sample rate */
}

void audio_sdl_stop(void) {
    pthread_mutex_lock(&g_mtx);
    if (g_dev) {
        SDL_ClearQueuedAudio(g_dev);
        SDL_CloseAudioDevice(g_dev);
        g_dev = 0;
        g_rate = 0;
        g_ch = 0;
    }
    pthread_mutex_unlock(&g_mtx);
}

void audio_sdl_handle_packet(const uint8_t *payload, uint32_t len, int verbose) {
    if (!payload || len < 12u) return;

    uint32_t decode_type = 0, audio_type = 0;
    float vol = 1.0f;
    memcpy(&decode_type, payload + 0, 4);
    memcpy(&vol,         payload + 4, 4);
    memcpy(&audio_type,  payload + 8, 4);

    if (len == 13u) {
        uint8_t ev = payload[12];
        if (verbose || ev == 1 || ev == 2 || ev == 5 || ev == 6 || ev == 7 || ev == 8 || ev == 9) {
            printf("[AUDIO] Control event=%u decode=%u audioType=%u vol=%.2f\n",
                   ev, decode_type, audio_type, vol);
            fflush(stdout);
        }
        /* Flush queued PCM on Stop/NavStop/SiriStop/CallStop */
        if (ev == 5u || ev == 7u || ev == 9u || ev == 2u) {
            pthread_mutex_lock(&g_mtx);
            if (g_dev) SDL_ClearQueuedAudio(g_dev);
            pthread_mutex_unlock(&g_mtx);
        }
        return;
    }

    if (len <= 12u) return;

    int rate = 44100, ch = 2;
    decode_type_to_fmt(decode_type, &rate, &ch);

    pthread_mutex_lock(&g_mtx);
    open_locked(rate, ch);
    if (g_dev) {
        /* Cap queue to ~500 ms so latency never drifts */
        uint32_t max_bytes = (uint32_t)(rate * ch * 2 / 2);
        if (SDL_GetQueuedAudioSize(g_dev) > max_bytes) {
            SDL_ClearQueuedAudio(g_dev);
        }
        SDL_QueueAudio(g_dev, payload + 12, len - 12u);
    }
    pthread_mutex_unlock(&g_mtx);
}
