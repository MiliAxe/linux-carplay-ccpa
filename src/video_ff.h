#ifndef VIDEO_FF_H
#define VIDEO_FF_H

#include <stdint.h>
#include <SDL2/SDL.h>

int  video_ff_init(void);
void video_ff_shutdown(void);
void video_ff_reset(void);

/* Called from protocol/video decode thread with Annex-B H.264 NAL buffer */
int  video_ff_decode(const uint8_t *h264, uint32_t len);

/* Called ONLY from main SDL thread: uploads latest decoded YUV frame to texture */
int  video_ff_upload_texture(SDL_Renderer *ren, SDL_Texture **tex, int *out_w, int *out_h);

#endif /* VIDEO_FF_H */
