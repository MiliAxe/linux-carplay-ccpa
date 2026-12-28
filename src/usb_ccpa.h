#ifndef USB_CCPA_H
#define USB_CCPA_H

#include <stdint.h>

#define CCPA_VID       0x1314u
#define CCPA_PID_1520  0x1520u
#define CCPA_PID_1521  0x1521u
#define CCPA_MAGIC     0x55AA55AAu

int  usb_ccpa_init(void);
void usb_ccpa_shutdown(void);

int  usb_ccpa_open(void);
void usb_ccpa_close(void);
int  usb_ccpa_is_open(void);

int  usb_ccpa_send_packet(uint32_t msg_type, const void *payload, uint32_t len);
int  usb_ccpa_recv(uint8_t *buf, int max_len, int timeout_ms);

#endif /* USB_CCPA_H */
