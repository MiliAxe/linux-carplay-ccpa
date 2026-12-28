#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>

#define CP_STATE_NO_BOX        0
#define CP_STATE_HANDSHAKE     1
#define CP_STATE_WAIT_PHONE    2
#define CP_STATE_CONNECTING    3
#define CP_STATE_ACTIVE        4

/* Carlinkit Command IDs (msg_type = 8) */
#define CMD_SIRI               5u
#define CMD_REQUEST_IDR        12u
#define CMD_POST_OPEN_INIT     13u
#define CMD_VIDEO_PAUSE        14u
#define CMD_VIDEO_RESUME       15u
#define CMD_NIGHT_MODE         16u
#define CMD_DAY_MODE           17u
#define CMD_AUDIO_TRANSFER_ON  22u
#define CMD_AUDIO_TRANSFER_OFF 23u
#define CMD_WIFI_5G            25u
#define CMD_NEXT_TRACK         100u
#define CMD_PREV_TRACK         101u
#define CMD_PLAY_PAUSE         104u
#define CMD_HOME               200u
#define CMD_WIFI_ENABLE        1000u
#define CMD_AUTO_CONNECT_EN    1001u
#define CMD_WIFI_CONNECT       1002u

/* Touch actions (msg_type = 5) */
#define TOUCH_DOWN             14u
#define TOUCH_MOVE             15u
#define TOUCH_UP               16u

typedef struct {
    int  width;
    int  height;
    int  fps;
    int  dpi;
    int  bt_direct;     /* 0 = USB PC audio (default on PC), 1 = Direct BT audio */
    int  media_delay;   /* ms (default 300) */
    int  auto_connect;  /* 1 = wireless auto-connect */
    int  verbose;       /* 1 = log control/audio/unknown packets */
    char oem_label[32];
    char oem_icon[256];
} PcConfig;

typedef struct {
    volatile int      state;
    volatile int      is_night;
    volatile int      gps_sim_on;
    volatile uint32_t frame_count;
    volatile uint32_t fps_measured;
    volatile uint32_t fps_peak;
    volatile uint32_t gps_sent;
    char              box_version[64];
} ProtoStatus;

extern PcConfig    g_cfg;
extern ProtoStatus g_proto;

void protocol_start(void);
void protocol_stop(void);

void protocol_send_command(uint32_t cmd_id);
void protocol_send_touch(uint32_t action, int x, int y);
void protocol_toggle_night(void);
void protocol_toggle_audio(void);
void protocol_toggle_gps_sim(void);
void protocol_request_reconnect(void);

const char *protocol_state_name(int st);

#endif /* PROTOCOL_H */
