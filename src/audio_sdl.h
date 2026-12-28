#ifndef AUDIO_SDL_H
#define AUDIO_SDL_H

#include <stdint.h>

void audio_sdl_init(void);
void audio_sdl_stop(void);
void audio_sdl_handle_packet(const uint8_t *payload, uint32_t len, int verbose);

#endif /* AUDIO_SDL_H */
