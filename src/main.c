#include "protocol.h"
#include "video_ff.h"

#include <SDL2/SDL.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile int g_quit = 0;

static void on_sigint(int sig) {
    (void)sig;
    g_quit = 1;
}

typedef struct {
    int   keep_aspect;
    int   fullscreen;
    float win_scale;
} DisplayOpts;

static DisplayOpts g_disp = { 1, 0, 1.0f };

static const int k_dpi_list[] = { 120, 140, 160, 180, 200, 240 };

static void print_usage(const char *argv0) {
    printf("Usage: %s [options]\n"
           "  --res WxH        Display resolution (e.g. 800x480, 1280x720, 1600x900)\n"
           "  --width N        Display width  (default 800)\n"
           "  --height N       Display height (default 480)\n"
           "  --fps N          Target FPS     (default 60)\n"
           "  --dpi N          CarPlay DPI    (default 160)\n"
           "  --scale F        Initial window scale factor (default 1.0)\n"
           "  --fullscreen     Start in fullscreen mode\n"
           "  --stretch        Stretch video to window (default: keep aspect ratio)\n"
           "  --delay N        mediaDelay ms  (default 300)\n"
           "  --usb-audio      USB PC audio mode (default)\n"
           "  --bt-audio       Direct BT audio mode (cmd 22)\n"
           "  --no-autoconnect Disable wireless auto-connect\n"
           "  --icon FILE      OEM icon PNG path\n"
           "  --label TEXT     OEM icon label (default CarPlayPC)\n"
           "  -v, --verbose    Verbose packet inspector\n", argv0);
}

static void parse_args(int argc, char **argv) {
    memset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.width        = 800;
    g_cfg.height       = 480;
    g_cfg.fps          = 60;
    g_cfg.dpi          = 160;
    g_cfg.bt_direct    = 0;
    g_cfg.media_delay  = 300;
    g_cfg.auto_connect = 1;
    g_cfg.verbose      = 0;
    snprintf(g_cfg.oem_label, sizeof(g_cfg.oem_label), "CarPlayPC");

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--res") && i + 1 < argc) {
            int rw = 0, rh = 0;
            if (sscanf(argv[++i], "%dx%d", &rw, &rh) == 2 && rw >= 320 && rh >= 240) {
                g_cfg.width = rw;
                g_cfg.height = rh;
            }
        } else if (!strcmp(argv[i], "--width") && i + 1 < argc) {
            g_cfg.width = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--height") && i + 1 < argc) {
            g_cfg.height = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--fps") && i + 1 < argc) {
            g_cfg.fps = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--dpi") && i + 1 < argc) {
            g_cfg.dpi = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--scale") && i + 1 < argc) {
            float sc = (float)atof(argv[++i]);
            if (sc >= 0.5f && sc <= 4.0f) g_disp.win_scale = sc;
        } else if (!strcmp(argv[i], "--fullscreen")) {
            g_disp.fullscreen = 1;
        } else if (!strcmp(argv[i], "--stretch")) {
            g_disp.keep_aspect = 0;
        } else if (!strcmp(argv[i], "--delay") && i + 1 < argc) {
            g_cfg.media_delay = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--bt-audio")) {
            g_cfg.bt_direct = 1;
        } else if (!strcmp(argv[i], "--usb-audio")) {
            g_cfg.bt_direct = 0;
        } else if (!strcmp(argv[i], "--no-autoconnect")) {
            g_cfg.auto_connect = 0;
        } else if (!strcmp(argv[i], "--icon") && i + 1 < argc) {
            snprintf(g_cfg.oem_icon, sizeof(g_cfg.oem_icon), "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--label") && i + 1 < argc) {
            snprintf(g_cfg.oem_label, sizeof(g_cfg.oem_label), "%s", argv[++i]);
        } else if (!strcmp(argv[i], "-v") || !strcmp(argv[i], "--verbose")) {
            g_cfg.verbose = 1;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            print_usage(argv[0]);
            exit(0);
        }
    }
    if (g_cfg.width < 320)  g_cfg.width = 800;
    if (g_cfg.height < 240) g_cfg.height = 480;
    if (g_cfg.fps < 15 || g_cfg.fps > 60) g_cfg.fps = 60;
    if (g_cfg.dpi < 80 || g_cfg.dpi > 480) g_cfg.dpi = 160;
}

static SDL_Rect compute_video_rect(SDL_Window *win, int src_w, int src_h) {
    int ww = 1, wh = 1;
    SDL_GetWindowSize(win, &ww, &wh);
    if (ww <= 0) ww = 1;
    if (wh <= 0) wh = 1;

    SDL_Rect r = { 0, 0, ww, wh };
    if (!g_disp.keep_aspect || src_w <= 0 || src_h <= 0) return r;

    double sx = (double)ww / (double)src_w;
    double sy = (double)wh / (double)src_h;
    double s  = sx < sy ? sx : sy;
    r.w = (int)(src_w * s + 0.5);
    r.h = (int)(src_h * s + 0.5);
    r.x = (ww - r.w) / 2;
    r.y = (wh - r.h) / 2;
    return r;
}

static int map_mouse_to_carplay(SDL_Window *win, int src_w, int src_h, int mx, int my, int *cx, int *cy) {
    SDL_Rect r = compute_video_rect(win, src_w > 0 ? src_w : g_cfg.width,
                                         src_h > 0 ? src_h : g_cfg.height);
    if (r.w <= 0 || r.h <= 0) return 0;
    int rx = mx - r.x;
    int ry = my - r.y;
    if (rx < 0) rx = 0;
    if (rx > r.w) rx = r.w;
    if (ry < 0) ry = 0;
    if (ry > r.h) ry = r.h;
    *cx = (rx * g_cfg.width)  / r.w;
    *cy = (ry * g_cfg.height) / r.h;
    return 1;
}

static void apply_window_scale(SDL_Window *win) {
    if (g_disp.fullscreen) return;
    int w = (int)(g_cfg.width  * g_disp.win_scale + 0.5f);
    int h = (int)(g_cfg.height * g_disp.win_scale + 0.5f);
    SDL_SetWindowSize(win, w, h);
    printf("[DISP] Window scale %.2fx (%dx%d)\n", g_disp.win_scale, w, h);
    fflush(stdout);
}

static void set_resolution_preset(SDL_Window *win, int w, int h) {
    g_cfg.width = w;
    g_cfg.height = h;
    printf("[DISP] Resolution -> %dx%d (reconnecting CarPlay)\n", w, h);
    fflush(stdout);
    apply_window_scale(win);
    protocol_request_reconnect();
}

static void step_dpi(int dir) {
    int n = (int)(sizeof(k_dpi_list) / sizeof(k_dpi_list[0]));
    int idx = 2; /* default 160 */
    for (int i = 0; i < n; i++) {
        if (k_dpi_list[i] >= g_cfg.dpi) { idx = i; break; }
    }
    idx += dir;
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    if (k_dpi_list[idx] != g_cfg.dpi) {
        g_cfg.dpi = k_dpi_list[idx];
        printf("[DISP] DPI -> %d (reconnecting CarPlay)\n", g_cfg.dpi);
        fflush(stdout);
        protocol_request_reconnect();
    }
}

int main(int argc, char **argv) {
    parse_args(argc, argv);
    signal(SIGINT, on_sigint);
    signal(SIGTERM, on_sigint);

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "[SDL] SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");

    if (video_ff_init() != 0) {
        SDL_Quit();
        return 1;
    }

    int init_w = (int)(g_cfg.width  * g_disp.win_scale + 0.5f);
    int init_h = (int)(g_cfg.height * g_disp.win_scale + 0.5f);
    Uint32 win_flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
    if (g_disp.fullscreen) win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

    SDL_Window *win = SDL_CreateWindow("CarPlay PC",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       init_w, init_h, win_flags);
    if (!win) {
        fprintf(stderr, "[SDL] SDL_CreateWindow failed: %s\n", SDL_GetError());
        video_ff_shutdown();
        SDL_Quit();
        return 1;
    }

    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);

    printf("=== CarPlay PC (%dx%d @ %dfps, DPI %d, %s) ===\n",
           g_cfg.width, g_cfg.height, g_cfg.fps, g_cfg.dpi,
           g_disp.keep_aspect ? "aspect-fit" : "stretch");
    printf("Display: [F] Fullscreen  [K] Aspect/Stretch  [-/+] Scale  [[/]] DPI  [1] 800x480 [2] 1024x600 [3] 1280x720 [4] 1600x900\n");
    printf("CarPlay: [N] Day/Night  [A] USB/BT Audio  [G] Mock GPS 0x29  [S] Siri  [H] Home\n");
    printf("Media:   [Space] Play/Pause  [Left/Right] Prev/Next  [I] IDR  [R] Reconnect  [V] Verbose  [Q/Esc] Quit\n");
    fflush(stdout);

    protocol_start();

    SDL_Texture *tex = NULL;
    int tex_w = 0, tex_h = 0;
    int mouse_down = 0;
    int need_redraw = 0;
    Uint32 last_title_ms = 0;

    while (!g_quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT:
                g_quit = 1;
                break;

            case SDL_WINDOWEVENT:
                if (ev.window.event == SDL_WINDOWEVENT_EXPOSED ||
                    ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    need_redraw = 1;
                }
                break;

            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    int cx, cy;
                    if (map_mouse_to_carplay(win, tex_w, tex_h, ev.button.x, ev.button.y, &cx, &cy)) {
                        mouse_down = 1;
                        protocol_send_touch(TOUCH_DOWN, cx, cy);
                    }
                }
                break;

            case SDL_MOUSEMOTION:
                if (mouse_down) {
                    int cx, cy;
                    if (map_mouse_to_carplay(win, tex_w, tex_h, ev.motion.x, ev.motion.y, &cx, &cy)) {
                        protocol_send_touch(TOUCH_MOVE, cx, cy);
                    }
                }
                break;

            case SDL_MOUSEBUTTONUP:
                if (ev.button.button == SDL_BUTTON_LEFT && mouse_down) {
                    int cx, cy;
                    mouse_down = 0;
                    if (map_mouse_to_carplay(win, tex_w, tex_h, ev.button.x, ev.button.y, &cx, &cy)) {
                        protocol_send_touch(TOUCH_UP, cx, cy);
                    }
                }
                break;

            case SDL_KEYDOWN:
                if (ev.key.repeat) break;
                switch (ev.key.keysym.sym) {
                case SDLK_ESCAPE:
                case SDLK_q:
                    g_quit = 1;
                    break;
                case SDLK_f:
                    g_disp.fullscreen = !g_disp.fullscreen;
                    SDL_SetWindowFullscreen(win, g_disp.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    need_redraw = 1;
                    break;
                case SDLK_k:
                    g_disp.keep_aspect = !g_disp.keep_aspect;
                    printf("[DISP] Fit mode -> %s\n", g_disp.keep_aspect ? "Keep Aspect" : "Stretch");
                    fflush(stdout);
                    need_redraw = 1;
                    break;
                case SDLK_MINUS:
                    if (g_disp.win_scale > 0.75f) {
                        g_disp.win_scale -= 0.25f;
                        apply_window_scale(win);
                        need_redraw = 1;
                    }
                    break;
                case SDLK_EQUALS:
                    if (g_disp.win_scale < 3.0f) {
                        g_disp.win_scale += 0.25f;
                        apply_window_scale(win);
                        need_redraw = 1;
                    }
                    break;
                case SDLK_LEFTBRACKET:
                    step_dpi(-1);
                    break;
                case SDLK_RIGHTBRACKET:
                    step_dpi(1);
                    break;
                case SDLK_1:
                    set_resolution_preset(win, 800, 480);
                    break;
                case SDLK_2:
                    set_resolution_preset(win, 1024, 600);
                    break;
                case SDLK_3:
                    set_resolution_preset(win, 1280, 720);
                    break;
                case SDLK_4:
                    set_resolution_preset(win, 1600, 900);
                    break;
                case SDLK_n:
                    protocol_toggle_night();
                    break;
                case SDLK_a:
                    protocol_toggle_audio();
                    break;
                case SDLK_g:
                    protocol_toggle_gps_sim();
                    break;
                case SDLK_s:
                    protocol_send_command(CMD_SIRI);
                    break;
                case SDLK_h:
                    protocol_send_command(CMD_HOME);
                    break;
                case SDLK_SPACE:
                    protocol_send_command(CMD_PLAY_PAUSE);
                    break;
                case SDLK_LEFT:
                    protocol_send_command(CMD_PREV_TRACK);
                    break;
                case SDLK_RIGHT:
                    protocol_send_command(CMD_NEXT_TRACK);
                    break;
                case SDLK_i:
                    protocol_send_command(CMD_REQUEST_IDR);
                    break;
                case SDLK_r:
                    protocol_request_reconnect();
                    break;
                case SDLK_v:
                    g_cfg.verbose = !g_cfg.verbose;
                    printf("[MAIN] Verbose logging -> %s\n", g_cfg.verbose ? "ON" : "OFF");
                    fflush(stdout);
                    break;
                default:
                    break;
                }
                break;
            default:
                break;
            }
        }

        int updated = video_ff_upload_texture(ren, &tex, &tex_w, &tex_h);

        Uint32 now = SDL_GetTicks();
        if (now - last_title_ms >= 500u) {
            last_title_ms = now;
            char title[240];
            snprintf(title, sizeof(title),
                     "CarPlay PC | %s | %dx%d DPI:%d | %u FPS (peak %u) | %s | %s%s%s",
                     protocol_state_name(g_proto.state),
                     g_cfg.width, g_cfg.height, g_cfg.dpi,
                     g_proto.fps_measured, g_proto.fps_peak,
                     g_cfg.bt_direct ? "BT" : "USB",
                     g_proto.is_night ? "NIGHT" : "DAY",
                     g_proto.box_version[0] ? " | " : "",
                     g_proto.box_version);
            SDL_SetWindowTitle(win, title);
        }

        if (g_proto.state == CP_STATE_ACTIVE && tex) {
            if (updated || need_redraw) {
                need_redraw = 0;
                SDL_Rect dst = compute_video_rect(win, tex_w, tex_h);
                SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
                SDL_RenderClear(ren);
                SDL_RenderCopy(ren, tex, NULL, &dst);
                SDL_RenderPresent(ren);
            } else {
                SDL_Delay(4);
            }
        } else {
            SDL_SetRenderDrawColor(ren, 18, 22, 30, 255);
            SDL_RenderClear(ren);
            if (g_proto.state == CP_STATE_NO_BOX) {
                SDL_SetRenderDrawColor(ren, 210, 140, 30, 255);
            } else if (g_proto.state == CP_STATE_WAIT_PHONE) {
                SDL_SetRenderDrawColor(ren, 40, 170, 230, 255);
            } else {
                SDL_SetRenderDrawColor(ren, 60, 210, 110, 255);
            }
            int ww = 0, wh = 0;
            SDL_GetWindowSize(win, &ww, &wh);
            SDL_Rect bar = { 0, wh - 6, ww, 6 };
            SDL_RenderFillRect(ren, &bar);
            SDL_RenderPresent(ren);
            SDL_Delay(50);
        }
    }

    printf("\nShutting down...\n");
    protocol_stop();
    if (tex) SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    video_ff_shutdown();
    SDL_Quit();
    return 0;
}
