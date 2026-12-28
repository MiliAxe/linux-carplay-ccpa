#include "protocol.h"
#include "usb_ccpa.h"
#include "video_ff.h"
#include "audio_sdl.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define USB_RBUF_BYTES 65536u

PcConfig    g_cfg;
ProtoStatus g_proto;

static pthread_t        g_rx_tid;
static pthread_t        g_hb_tid;
static int              g_threads_started = 0;
static volatile int     g_running = 0;
static volatile int     g_handshake_done = 0;
static volatile int     g_need_idr = 0;
static volatile int     g_force_reconnect = 0;
static volatile uint64_t g_last_open_ms = 0;
static volatile uint64_t g_auto_conn_ms = 0;
static volatile int     g_auto_conn_pending = 0;
static uint32_t         g_packet_max = 49152u;
static uint32_t         g_video_flags = 0;

typedef struct {
    uint8_t  buf[USB_RBUF_BYTES];
    uint32_t pos;
    uint32_t len;
} UsbStream;

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

const char *protocol_state_name(int st) {
    switch (st) {
    case CP_STATE_NO_BOX:     return "Waiting for CCPA USB";
    case CP_STATE_HANDSHAKE:  return "Handshaking with CCPA";
    case CP_STATE_WAIT_PHONE: return "Waiting for iPhone";
    case CP_STATE_CONNECTING: return "Connecting CarPlay";
    case CP_STATE_ACTIVE:     return "CarPlay Active";
    default:                  return "Unknown";
    }
}

static void set_state(int st) {
    if (g_proto.state != st) {
        g_proto.state = st;
        printf("[PROTO] State -> %d (%s)\n", st, protocol_state_name(st));
        fflush(stdout);
    }
}

void protocol_send_command(uint32_t cmd_id) {
    if (!usb_ccpa_is_open()) return;
    if (g_cfg.verbose) {
        printf("[PROTO] TX Command id=%u\n", cmd_id);
        fflush(stdout);
    }
    usb_ccpa_send_packet(8u, &cmd_id, 4u);
}

void protocol_send_touch(uint32_t action, int x, int y) {
    if (!usb_ccpa_is_open() || g_proto.state != CP_STATE_ACTIVE) return;
    int w = g_cfg.width  > 0 ? g_cfg.width  : 800;
    int h = g_cfg.height > 0 ? g_cfg.height : 480;
    if (x < 0) x = 0;
    if (x > w) x = w;
    if (y < 0) y = 0;
    if (y > h) y = h;

    uint32_t payload[4];
    payload[0] = action;
    payload[1] = (uint32_t)((x * 10000) / w);
    payload[2] = (uint32_t)((y * 10000) / h);
    payload[3] = ((g_video_flags & 1u) << 16) | 2u;
    usb_ccpa_send_packet(5u, payload, sizeof(payload));
}

static int send_file_mem(const char *box_path, const void *data, uint32_t data_len) {
    uint32_t path_len = (uint32_t)strlen(box_path) + 1u;
    uint32_t total = 4u + path_len + 4u + data_len;
    uint8_t *buf = (uint8_t *)malloc(total);
    if (!buf) return -1;

    uint32_t off = 0;
    memcpy(buf + off, &path_len, 4); off += 4;
    memcpy(buf + off, box_path, path_len); off += path_len;
    memcpy(buf + off, &data_len, 4); off += 4;
    if (data_len > 0 && data) memcpy(buf + off, data, data_len);

    int rc = usb_ccpa_send_packet(0x99u, buf, total);
    free(buf);
    return rc;
}

static void send_icon_file(void) {
    if (!g_cfg.oem_icon[0]) return;
    FILE *f = fopen(g_cfg.oem_icon, "rb");
    if (!f) {
        fprintf(stderr, "[PROTO] Could not open icon file: %s\n", g_cfg.oem_icon);
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz > 0 && sz < 131072L) {
        uint8_t *png = (uint8_t *)malloc((size_t)sz);
        if (png && fread(png, 1, (size_t)sz, f) == (size_t)sz) {
            send_file_mem("/etc/oem_icon.png",     png, (uint32_t)sz);
            send_file_mem("/etc/icon_120x120.png", png, (uint32_t)sz);
            send_file_mem("/etc/icon_180x180.png", png, (uint32_t)sz);
            printf("[PROTO] Sent OEM icon (%ld bytes)\n", sz);
            fflush(stdout);
        }
        free(png);
    }
    fclose(f);
}

static void send_box_settings_json(void) {
    char json[512];
    int n = snprintf(json, sizeof(json),
        "{\"mediaDelay\":%d,\"syncTime\":0,"
        "\"androidAutoSizeW\":%d,\"androidAutoSizeH\":%d,"
        "\"hand\":0,\"wifiType\":\"5ghz\",\"micType\":\"box\","
        "\"audioTransferMode\":%d,\"dpi\":%d,\"fps\":%d,"
        "\"autoConn\":%d,\"gnssCapability\":7,\"oemName\":\"%s\"}",
        g_cfg.media_delay, g_cfg.width, g_cfg.height,
        g_cfg.bt_direct ? 1 : 0, g_cfg.dpi, g_cfg.fps,
        g_cfg.auto_connect ? 1 : 0, g_cfg.oem_label);
    if (n > 0) {
        usb_ccpa_send_packet(0x19u, json, (uint32_t)n);
        if (g_cfg.verbose) {
            printf("[PROTO] TX BoxSettings: %s\n", json);
            fflush(stdout);
        }
    }
}

static void send_airplay_conf(void) {
    char conf[256];
    int n = snprintf(conf, sizeof(conf),
        "oemIconVisible = 1\noemIconLabel = %s\nname = Auto Box\n"
        "model = Magic-Car-Link-1.00\noemIconPath = /etc/oem_icon.png\n",
        g_cfg.oem_label);
    if (n > 0) send_file_mem("/etc/airplay.conf", conf, (uint32_t)n);
}

static void apply_audio_mode(void) {
    if (g_cfg.bt_direct) {
        audio_sdl_stop();
        protocol_send_command(CMD_AUDIO_TRANSFER_ON);
        printf("[PROTO] Audio mode: Direct BT (cmd 22)\n");
    } else {
        protocol_send_command(CMD_AUDIO_TRANSFER_OFF);
        printf("[PROTO] Audio mode: USB PC Audio (cmd 23)\n");
    }
    fflush(stdout);
    send_box_settings_json();
}

static void apply_night_mode(int night) {
    g_proto.is_night = night ? 1 : 0;
    if (!usb_ccpa_is_open() || !g_handshake_done) return;
    protocol_send_command(night ? CMD_NIGHT_MODE : CMD_DAY_MODE);
    printf("[PROTO] Theme -> %s (cmd %u)\n", night ? "NIGHT" : "DAY",
           night ? CMD_NIGHT_MODE : CMD_DAY_MODE);
    fflush(stdout);
}

void protocol_toggle_night(void) {
    apply_night_mode(!g_proto.is_night);
}

void protocol_toggle_audio(void) {
    g_cfg.bt_direct = !g_cfg.bt_direct;
    if (usb_ccpa_is_open()) apply_audio_mode();
}

void protocol_toggle_gps_sim(void) {
    g_proto.gps_sim_on = !g_proto.gps_sim_on;
    printf("[GPS] Mock NMEA 0x29 stream -> %s\n", g_proto.gps_sim_on ? "ON (1 Hz)" : "OFF");
    fflush(stdout);
}

void protocol_request_reconnect(void) {
    g_force_reconnect = 1;
}

static void send_nmea_line(const char *body) {
    uint8_t x = 0;
    for (const char *p = body; *p; p++) x ^= (uint8_t)*p;
    char line[160];
    int n = snprintf(line, sizeof(line), "$%s*%02X\r\n", body, x);
    if (n > 0) {
        usb_ccpa_send_packet(0x29u, line, (uint32_t)n);
        if (g_cfg.verbose) {
            printf("[GPS] TX 0x29: %s", line);
            fflush(stdout);
        }
    }
}

static void send_mock_gps_fix(void) {
    time_t now = time(NULL);
    struct tm ut;
    gmtime_r(&now, &ut);

    /* Slowly drift north from Tehran (35.6892 N, 51.3890 E) so map cursor visibly moves */
    double lat_deg = 35.6892 + (double)(g_proto.gps_sent % 300) * 0.0001;
    double lon_deg = 51.3890;
    int lat_d = (int)lat_deg;
    double lat_m = (lat_deg - lat_d) * 60.0;
    int lon_d = (int)lon_deg;
    double lon_m = (lon_deg - lon_d) * 60.0;

    char gga[128], rmc[128];
    snprintf(gga, sizeof(gga),
             "GPGGA,%02d%02d%02d.00,%02d%07.4f,N,%03d%07.4f,E,1,09,0.9,1180.0,M,0.0,M,,",
             ut.tm_hour, ut.tm_min, ut.tm_sec, lat_d, lat_m, lon_d, lon_m);
    snprintf(rmc, sizeof(rmc),
             "GPRMC,%02d%02d%02d.00,A,%02d%07.4f,N,%03d%07.4f,E,21.6,0.0,%02d%02d%02d,,,A",
             ut.tm_hour, ut.tm_min, ut.tm_sec, lat_d, lat_m, lon_d, lon_m,
             ut.tm_mday, ut.tm_mon + 1, (ut.tm_year + 1900) % 100);

    send_nmea_line(gga);
    send_nmea_line(rmc);
    g_proto.gps_sent++;
}

static void send_open_handshake(void) {
    g_last_open_ms = now_ms();
    uint32_t u1 = 1u, u0 = 0u;
    uint32_t dpi = (uint32_t)g_cfg.dpi;

    send_file_mem("/etc/is_wince",    &u1,  4);
    send_file_mem("/tmp/charge_mode", &u0,  4);
    send_file_mem("/tmp/screen_dpi",  &dpi, 4);
    send_airplay_conf();
    send_icon_file();

    uint32_t open_pkt[7];
    open_pkt[0] = (uint32_t)g_cfg.width;
    open_pkt[1] = (uint32_t)g_cfg.height;
    open_pkt[2] = (uint32_t)g_cfg.fps;
    open_pkt[3] = 5u;
    open_pkt[4] = 49152u;
    open_pkt[5] = 2u;
    open_pkt[6] = 2u;
    usb_ccpa_send_packet(1u, open_pkt, sizeof(open_pkt));

    protocol_send_command(CMD_POST_OPEN_INIT);
    usb_ccpa_send_packet(9u, &u1, 4);
    usb_ccpa_send_packet(12u, "1234", 4);

    send_box_settings_json();
    apply_audio_mode();
    protocol_send_command(CMD_WIFI_5G);
    protocol_send_command(CMD_WIFI_ENABLE);
    if (g_cfg.auto_connect) {
        protocol_send_command(CMD_AUTO_CONNECT_EN);
    }
    printf("[PROTO] Sent Open handshake (%dx%d @ %dfps, DPI %d)\n",
           g_cfg.width, g_cfg.height, g_cfg.fps, g_cfg.dpi);
    fflush(stdout);
}

static int usb_stream_read(UsbStream *st, uint8_t *dst, uint32_t need) {
    uint32_t got = 0;
    while (got < need && g_running && !g_force_reconnect) {
        uint32_t avail = st->len - st->pos;
        if (avail > 0) {
            uint32_t take = need - got;
            if (take > avail) take = avail;
            memcpy(dst + got, st->buf + st->pos, take);
            st->pos += take;
            got += take;
            continue;
        }
        st->pos = 0;
        st->len = 0;

        uint32_t rem = need - got;
        if (rem >= 4096u) {
            uint32_t chunk = rem > g_packet_max ? g_packet_max : rem;
            int rc = usb_ccpa_recv(dst + got, (int)chunk, 500);
            if (rc > 0) { got += (uint32_t)rc; continue; }
            if (rc < 0) return -1;
        } else {
            uint32_t rmax = g_packet_max < USB_RBUF_BYTES ? g_packet_max : USB_RBUF_BYTES;
            int rc = usb_ccpa_recv(st->buf, (int)rmax, 500);
            if (rc > 0) { st->len = (uint32_t)rc; continue; }
            if (rc < 0) return -1;
        }
    }
    return (got == need) ? 0 : -1;
}

static void print_payload_preview(const char *tag, uint32_t msg_type, const uint8_t *payload, uint32_t len) {
    int printable = (len > 0);
    for (uint32_t i = 0; i < len && i < 2048u; i++) {
        uint8_t c = payload[i];
        if (c == 0 && i + 1 == len) continue;
        if (!(c == '\r' || c == '\n' || c == '\t' || (c >= 32 && c < 127))) {
            printable = 0;
            break;
        }
    }
    if (printable) {
        printf("[PROTO] %s (0x%02x, %uB): %.*s\n", tag, msg_type, len, (int)len, (const char *)payload);
    } else {
        uint32_t show = len < 64u ? len : 64u;
        printf("[PROTO] %s (0x%02x, %uB) hex:", tag, msg_type, len);
        for (uint32_t i = 0; i < show; i++) printf(" %02x", payload[i]);
        if (len > show) printf(" ...");
        printf("\n");
    }
    fflush(stdout);
}

static void handle_packet(uint32_t msg_type, const uint8_t *payload, uint32_t len) {
    switch (msg_type) {
    case 1u: /* Open ACK */
        if (len >= 28) {
            uint32_t pmax = 0;
            memcpy(&pmax, payload + 16, 4);
            if (pmax >= 4096u && pmax <= 65536u) g_packet_max = pmax;
            g_handshake_done = 1;
            printf("[PROTO] Open ACK (packet_max=%u)\n", g_packet_max);
            fflush(stdout);
            if (g_proto.state < CP_STATE_WAIT_PHONE) set_state(CP_STATE_WAIT_PHONE);
            apply_audio_mode();
            apply_night_mode(g_proto.is_night);
            protocol_send_command(CMD_WIFI_5G);
            protocol_send_command(CMD_WIFI_ENABLE);
            if (g_cfg.auto_connect) {
                protocol_send_command(CMD_AUTO_CONNECT_EN);
                g_auto_conn_ms = now_ms();
                g_auto_conn_pending = 1;
            }
        } else {
            send_open_handshake();
        }
        break;

    case 2u: /* Phone Plugged */
        printf("[PROTO] Phone plugged (type=%d)\n", len >= 4 ? *(const int32_t *)payload : -1);
        fflush(stdout);
        video_ff_reset();
        set_state(CP_STATE_CONNECTING);
        g_need_idr = 1;
        protocol_send_command(CMD_REQUEST_IDR);
        break;

    case 3u: /* Phase */
        if (len >= 4) {
            uint32_t phase = *(const uint32_t *)payload;
            printf("[PROTO] Phase=%u\n", phase);
            fflush(stdout);
            if ((phase == 7 || phase == 8) && g_proto.state < CP_STATE_CONNECTING) {
                set_state(CP_STATE_CONNECTING);
            }
        }
        break;

    case 4u: /* Phone Unplugged */
        printf("[PROTO] Phone unplugged\n");
        fflush(stdout);
        g_need_idr = 0;
        video_ff_reset();
        audio_sdl_stop();
        g_proto.fps_peak = 0;
        set_state(CP_STATE_WAIT_PHONE);
        break;

    case 6u: /* Video (20B header + Annex-B H.264) */
        if (len > 20u) {
            memcpy(&g_video_flags, payload + 8, 4);
            if (g_proto.state != CP_STATE_ACTIVE) set_state(CP_STATE_ACTIVE);
            if (video_ff_decode(payload + 20, len - 20u)) {
                g_need_idr = 0;
                g_proto.frame_count++;
            }
        }
        break;

    case 7u: /* Audio */
        if (!g_cfg.bt_direct) {
            audio_sdl_handle_packet(payload, len, g_cfg.verbose);
        } else if (g_cfg.verbose && len == 13u) {
            printf("[AUDIO-BT] Control event=%u\n", payload[12]);
            fflush(stdout);
        }
        break;

    case 8u: /* Command RX */
        if (len >= 4) {
            uint32_t cmd = *(const uint32_t *)payload;
            printf("[PROTO] RX Command id=%u\n", cmd);
            fflush(stdout);
            if (cmd == 15u) {
                g_need_idr = 1;
                protocol_send_command(CMD_REQUEST_IDR);
            }
        }
        break;

    case 0x0Au:
        print_payload_preview("BT_ADDR", msg_type, payload, len);
        break;

    case 0x0Cu:
        print_payload_preview("BT_PIN", msg_type, payload, len);
        break;

    case 0x0Du:
        print_payload_preview("BT_NAME", msg_type, payload, len);
        break;

    case 0x0Eu:
        print_payload_preview("WIFI_NAME", msg_type, payload, len);
        break;

    case 0x12u:
        print_payload_preview("BT_PAIRED_LIST", msg_type, payload, len);
        break;

    case 0x14u:
        print_payload_preview("MFG_INFO", msg_type, payload, len);
        break;

    case 0x19u:
        print_payload_preview("BOX_INFO_JSON", msg_type, payload, len);
        break;

    case 0x29u:
        print_payload_preview("GNSS_RX", msg_type, payload, len);
        break;

    case 0x2Au:
        if (len >= 4u) {
            uint32_t sub = 0;
            memcpy(&sub, payload, 4);
            char tag[32];
            snprintf(tag, sizeof(tag), "MEDIA_META_%u", sub);
            print_payload_preview(tag, msg_type, payload + 4, len - 4u);
        } else {
            print_payload_preview("MEDIA_META", msg_type, payload, len);
        }
        break;

    case 0xCCu: {
        uint32_t n = len < sizeof(g_proto.box_version) - 1u ? len : (uint32_t)(sizeof(g_proto.box_version) - 1u);
        memcpy(g_proto.box_version, payload, n);
        g_proto.box_version[n] = '\0';
        printf("[PROTO] Box FW: %s\n", g_proto.box_version);
        fflush(stdout);
        break;
    }

    default:
        if (g_cfg.verbose) {
            print_payload_preview("RX_OTHER", msg_type, payload, len);
        }
        break;
    }
}

static void *rx_thread_fn(void *arg) {
    (void)arg;
    uint8_t  hdr[16];
    uint8_t *rx_buf = NULL;
    uint32_t rx_cap = 0;
    UsbStream *ust = (UsbStream *)calloc(1, sizeof(UsbStream));

    while (g_running) {
        g_handshake_done = 0;
        g_need_idr = 0;
        g_force_reconnect = 0;
        g_last_open_ms = 0;
        g_auto_conn_pending = 0;
        g_packet_max = 49152u;
        ust->pos = ust->len = 0;
        set_state(CP_STATE_NO_BOX);

        while (g_running && !usb_ccpa_open()) {
            usleep(500000);
        }
        if (!g_running) break;

        set_state(CP_STATE_HANDSHAKE);
        send_open_handshake();

        while (g_running && !g_force_reconnect) {
            if (usb_stream_read(ust, hdr, 16) != 0) break;

            int synced = 1;
            while (g_running && !g_force_reconnect) {
                uint32_t magic, plen, mtype, minv;
                memcpy(&magic, hdr + 0,  4);
                memcpy(&plen,  hdr + 4,  4);
                memcpy(&mtype, hdr + 8,  4);
                memcpy(&minv,  hdr + 12, 4);
                if (magic == CCPA_MAGIC && minv == ~mtype && plen <= 2u * 1024u * 1024u) {
                    break;
                }
                memmove(hdr, hdr + 1, 15);
                if (usb_stream_read(ust, hdr + 15, 1) != 0) {
                    synced = 0;
                    break;
                }
            }
            if (!synced) break;

            uint32_t plen, mtype;
            memcpy(&plen,  hdr + 4, 4);
            memcpy(&mtype, hdr + 8, 4);

            if (plen > 0) {
                if (plen > rx_cap) {
                    uint32_t ncap = (plen + 4095u) & ~4095u;
                    uint8_t *nbuf = (uint8_t *)realloc(rx_buf, ncap);
                    if (!nbuf) break;
                    rx_buf = nbuf;
                    rx_cap = ncap;
                }
                if (usb_stream_read(ust, rx_buf, plen) != 0) break;
            }
            handle_packet(mtype, rx_buf, plen);
        }

        printf("[PROTO] USB session closed, reconnecting...\n");
        fflush(stdout);
        g_handshake_done = 0;
        g_need_idr = 0;
        video_ff_reset();
        audio_sdl_stop();
        usb_ccpa_close();
        usleep(500000);
    }

    free(rx_buf);
    free(ust);
    return NULL;
}

static void *hb_thread_fn(void *arg) {
    (void)arg;
    uint64_t last_hb = 0, last_idr = 0, last_fps = now_ms(), last_gps = 0;
    uint32_t last_frames = 0;

    while (g_running) {
        usleep(200000);
        uint64_t now = now_ms();

        if (now - last_fps >= 1000u) {
            uint32_t cur = g_proto.frame_count;
            uint32_t fps = cur - last_frames;
            g_proto.fps_measured = fps;
            if (fps > g_proto.fps_peak) g_proto.fps_peak = fps;
            last_frames = cur;
            last_fps = now;
        }

        if (!usb_ccpa_is_open() || g_force_reconnect) continue;

        if (!g_handshake_done) {
            if (g_last_open_ms != 0 && (now - g_last_open_ms >= 2500u)) {
                send_open_handshake();
            }
            continue;
        }

        if (g_auto_conn_pending && g_cfg.auto_connect) {
            if (g_proto.state != CP_STATE_WAIT_PHONE) {
                g_auto_conn_pending = 0;
            } else if (now - g_auto_conn_ms >= 1000u) {
                g_auto_conn_pending = 0;
                protocol_send_command(CMD_WIFI_CONNECT);
                printf("[PROTO] Sent Auto-Connect trigger (cmd 1002)\n");
                fflush(stdout);
            }
        }

        if (now - last_hb >= 2000u) {
            last_hb = now;
            usb_ccpa_send_packet(0xAAu, NULL, 0);
        }

        if (g_need_idr && (now - last_idr >= 500u)) {
            last_idr = now;
            protocol_send_command(CMD_VIDEO_RESUME);
            protocol_send_command(CMD_REQUEST_IDR);
        }

        if (g_proto.gps_sim_on && g_proto.state == CP_STATE_ACTIVE && (now - last_gps >= 1000u)) {
            last_gps = now;
            send_mock_gps_fix();
        }
    }
    return NULL;
}

void protocol_start(void) {
    memset(&g_proto, 0, sizeof(g_proto));
    g_running = 1;
    audio_sdl_init();
    usb_ccpa_init();
    if (pthread_create(&g_rx_tid, NULL, rx_thread_fn, NULL) == 0 &&
        pthread_create(&g_hb_tid, NULL, hb_thread_fn, NULL) == 0) {
        g_threads_started = 1;
    }
}

void protocol_stop(void) {
    g_running = 0;
    if (g_threads_started) {
        pthread_join(g_rx_tid, NULL);
        pthread_join(g_hb_tid, NULL);
        g_threads_started = 0;
    }
    audio_sdl_stop();
    usb_ccpa_shutdown();
}
