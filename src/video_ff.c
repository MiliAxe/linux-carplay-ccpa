#include "video_ff.h"

#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static AVCodecContext *g_dec = NULL;
static AVPacket       *g_pkt = NULL;
static AVFrame        *g_frm = NULL;
static struct SwsContext *g_sws = NULL;
static int             g_sws_w = 0, g_sws_h = 0;
static enum AVPixelFormat g_sws_fmt = AV_PIX_FMT_NONE;

/* Double-buffered I420 staging plane for thread-safe upload to SDL main thread */
static pthread_mutex_t g_fb_mtx = PTHREAD_MUTEX_INITIALIZER;
static uint8_t        *g_y = NULL, *g_u = NULL, *g_v = NULL;
static int             g_fb_w = 0, g_fb_h = 0;
static int             g_fb_dirty = 0;
static int             g_need_idr = 1;

static int alloc_yuv_buffers(int w, int h) {
    if (g_fb_w == w && g_fb_h == h && g_y && g_u && g_v) return 0;
    free(g_y); free(g_u); free(g_v);
    g_y = (uint8_t *)malloc((size_t)w * (size_t)h);
    g_u = (uint8_t *)malloc((size_t)(w / 2) * (size_t)(h / 2));
    g_v = (uint8_t *)malloc((size_t)(w / 2) * (size_t)(h / 2));
    if (!g_y || !g_u || !g_v) {
        free(g_y); free(g_u); free(g_v);
        g_y = g_u = g_v = NULL;
        g_fb_w = g_fb_h = 0;
        return -1;
    }
    g_fb_w = w;
    g_fb_h = h;
    return 0;
}

int video_ff_init(void) {
    if (g_dec) return 0;
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!codec) {
        fprintf(stderr, "[VIDEO] H.264 decoder not found in libavcodec\n");
        return -1;
    }
    g_dec = avcodec_alloc_context3(codec);
    if (!g_dec) return -1;
    g_dec->flags  |= AV_CODEC_FLAG_LOW_DELAY;
    g_dec->flags2 |= AV_CODEC_FLAG2_FAST;
    g_dec->thread_count = 2;

    if (avcodec_open2(g_dec, codec, NULL) < 0) {
        fprintf(stderr, "[VIDEO] avcodec_open2 failed\n");
        avcodec_free_context(&g_dec);
        return -1;
    }
    g_pkt = av_packet_alloc();
    g_frm = av_frame_alloc();
    g_need_idr = 1;
    return 0;
}

void video_ff_shutdown(void) {
    if (g_sws) { sws_freeContext(g_sws); g_sws = NULL; }
    if (g_frm) av_frame_free(&g_frm);
    if (g_pkt) av_packet_free(&g_pkt);
    if (g_dec) avcodec_free_context(&g_dec);

    pthread_mutex_lock(&g_fb_mtx);
    free(g_y); free(g_u); free(g_v);
    g_y = g_u = g_v = NULL;
    g_fb_w = g_fb_h = 0;
    g_fb_dirty = 0;
    pthread_mutex_unlock(&g_fb_mtx);
}

void video_ff_reset(void) {
    if (g_dec) avcodec_flush_buffers(g_dec);
    g_need_idr = 1;
}

static int has_idr_or_sps(const uint8_t *buf, uint32_t len) {
    for (uint32_t i = 0; i + 4 < len; i++) {
        if (buf[i] == 0 && buf[i + 1] == 0) {
            uint8_t nt = 0;
            if (buf[i + 2] == 1) {
                nt = buf[i + 3] & 0x1Fu;
            } else if (buf[i + 2] == 0 && i + 4 < len && buf[i + 3] == 1) {
                nt = buf[i + 4] & 0x1Fu;
            }
            if (nt == 7u || nt == 5u) return 1;
        }
    }
    return 0;
}

int video_ff_decode(const uint8_t *h264, uint32_t len) {
    if (!g_dec || !h264 || len < 5u) return 0;

    if (g_need_idr) {
        if (!has_idr_or_sps(h264, len)) return 0;
        g_need_idr = 0;
    }

    g_pkt->data = (uint8_t *)h264;
    g_pkt->size = (int)len;

    if (avcodec_send_packet(g_dec, g_pkt) < 0) return 0;

    int decoded = 0;
    while (avcodec_receive_frame(g_dec, g_frm) == 0) {
        int w = g_frm->width;
        int h = g_frm->height;
        if (w <= 0 || h <= 0) continue;

        pthread_mutex_lock(&g_fb_mtx);
        if (alloc_yuv_buffers(w, h) == 0) {
            if (g_frm->format == AV_PIX_FMT_YUV420P || g_frm->format == AV_PIX_FMT_YUVJ420P) {
                for (int r = 0; r < h; r++) {
                    memcpy(g_y + r * w, g_frm->data[0] + r * g_frm->linesize[0], (size_t)w);
                }
                int cw = w / 2, ch = h / 2;
                for (int r = 0; r < ch; r++) {
                    memcpy(g_u + r * cw, g_frm->data[1] + r * g_frm->linesize[1], (size_t)cw);
                    memcpy(g_v + r * cw, g_frm->data[2] + r * g_frm->linesize[2], (size_t)cw);
                }
            } else {
                if (!g_sws || g_sws_w != w || g_sws_h != h || g_sws_fmt != (enum AVPixelFormat)g_frm->format) {
                    if (g_sws) sws_freeContext(g_sws);
                    g_sws = sws_getContext(w, h, (enum AVPixelFormat)g_frm->format,
                                           w, h, AV_PIX_FMT_YUV420P,
                                           SWS_BILINEAR, NULL, NULL, NULL);
                    g_sws_w = w; g_sws_h = h; g_sws_fmt = (enum AVPixelFormat)g_frm->format;
                }
                if (g_sws) {
                    uint8_t *dst[3] = { g_y, g_u, g_v };
                    int lines[3]    = { w, w / 2, w / 2 };
                    sws_scale(g_sws, (const uint8_t *const *)g_frm->data, g_frm->linesize,
                              0, h, dst, lines);
                }
            }
            g_fb_dirty = 1;
            decoded = 1;
        }
        pthread_mutex_unlock(&g_fb_mtx);
    }
    return decoded;
}

int video_ff_upload_texture(SDL_Renderer *ren, SDL_Texture **tex, int *out_w, int *out_h) {
    pthread_mutex_lock(&g_fb_mtx);
    if (!g_fb_dirty || !g_y || g_fb_w <= 0 || g_fb_h <= 0) {
        pthread_mutex_unlock(&g_fb_mtx);
        return 0;
    }

    int w = g_fb_w, h = g_fb_h;
    if (!*tex || *out_w != w || *out_h != h) {
        if (*tex) SDL_DestroyTexture(*tex);
        *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, w, h);
        *out_w = w;
        *out_h = h;
    }
    if (*tex) {
        SDL_UpdateYUVTexture(*tex, NULL, g_y, w, g_u, w / 2, g_v, w / 2);
    }
    g_fb_dirty = 0;
    pthread_mutex_unlock(&g_fb_mtx);
    return 1;
}
