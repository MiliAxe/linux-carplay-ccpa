#include "usb_ccpa.h"

#include <libusb-1.0/libusb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static libusb_context       *g_ctx = NULL;
static libusb_device_handle *g_dev = NULL;
static uint8_t               g_ep_in  = 0;
static uint8_t               g_ep_out = 0;
static int                   g_iface  = 0;
static pthread_mutex_t       g_tx_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int          g_open   = 0;

int usb_ccpa_init(void) {
    if (g_ctx) return 0;
    int rc = libusb_init(&g_ctx);
    if (rc < 0) {
        fprintf(stderr, "[USB] libusb_init failed: %s\n", libusb_error_name(rc));
        g_ctx = NULL;
        return -1;
    }
    return 0;
}

void usb_ccpa_shutdown(void) {
    usb_ccpa_close();
    if (g_ctx) {
        libusb_exit(g_ctx);
        g_ctx = NULL;
    }
}

static int find_bulk_endpoints(libusb_device *dev, int *out_iface, uint8_t *ep_in, uint8_t *ep_out) {
    struct libusb_config_descriptor *cfg = NULL;
    if (libusb_get_active_config_descriptor(dev, &cfg) != 0 || !cfg) {
        if (libusb_get_config_descriptor(dev, 0, &cfg) != 0 || !cfg) return -1;
    }

    int found = 0;
    for (int i = 0; i < cfg->bNumInterfaces && !found; i++) {
        const struct libusb_interface *itf = &cfg->interface[i];
        for (int a = 0; a < itf->num_altsetting && !found; a++) {
            const struct libusb_interface_descriptor *alt = &itf->altsetting[a];
            uint8_t in_ep = 0, out_ep = 0;
            for (int e = 0; e < alt->bNumEndpoints; e++) {
                const struct libusb_endpoint_descriptor *ep = &alt->endpoint[e];
                if ((ep->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK) != LIBUSB_TRANSFER_TYPE_BULK)
                    continue;
                if (ep->bEndpointAddress & LIBUSB_ENDPOINT_IN) {
                    if (!in_ep) in_ep = ep->bEndpointAddress;
                } else {
                    if (!out_ep) out_ep = ep->bEndpointAddress;
                }
            }
            if (in_ep && out_ep) {
                *out_iface = alt->bInterfaceNumber;
                *ep_in = in_ep;
                *ep_out = out_ep;
                found = 1;
            }
        }
    }

    libusb_free_config_descriptor(cfg);
    return found ? 0 : -1;
}

int usb_ccpa_open(void) {
    if (!g_ctx && usb_ccpa_init() != 0) return 0;
    if (g_open && g_dev) return 1;

    static int warned_access = 0;
    libusb_device **list = NULL;
    ssize_t cnt = libusb_get_device_list(g_ctx, &list);
    if (cnt < 0 || !list) return 0;

    libusb_device_handle *h = NULL;
    uint16_t matched_pid = 0;
    int saw_device = 0;

    for (ssize_t i = 0; i < cnt; i++) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(list[i], &desc) != 0) continue;
        if (desc.idVendor == CCPA_VID &&
            (desc.idProduct == CCPA_PID_1520 || desc.idProduct == CCPA_PID_1521)) {
            saw_device = 1;
            int rc = libusb_open(list[i], &h);
            if (rc == 0 && h) {
                matched_pid = desc.idProduct;
                warned_access = 0;
                break;
            }
            if (!warned_access) {
                fprintf(stderr,
                        "[USB] Found CCPA 0x%04x:0x%04x (bus %u dev %u) but open failed: %s\n"
                        "[USB] Fix: install 99-carlinkit.rules (udev) or run with sudo.\n",
                        desc.idVendor, desc.idProduct,
                        libusb_get_bus_number(list[i]), libusb_get_device_address(list[i]),
                        libusb_error_name(rc));
                fflush(stderr);
                warned_access = 1;
            }
        }
    }
    libusb_free_device_list(list, 1);

    if (!saw_device) warned_access = 0;
    if (!h) return 0;

    libusb_device *dev = libusb_get_device(h);
    int iface = 0;
    uint8_t ep_in = 0, ep_out = 0;
    if (find_bulk_endpoints(dev, &iface, &ep_in, &ep_out) != 0) {
        fprintf(stderr, "[USB] CCPA 0x%04x:0x%04x has no bulk IN/OUT endpoints\n", CCPA_VID, matched_pid);
        libusb_close(h);
        return 0;
    }

    if (libusb_kernel_driver_active(h, iface) == 1) {
        libusb_detach_kernel_driver(h, iface);
    }

    int rc = libusb_claim_interface(h, iface);
    if (rc < 0) {
        fprintf(stderr, "[USB] claim_interface(%d) failed: %s (check udev rules!)\n",
                iface, libusb_error_name(rc));
        libusb_close(h);
        return 0;
    }

    libusb_clear_halt(h, ep_in);
    libusb_clear_halt(h, ep_out);

    pthread_mutex_lock(&g_tx_mtx);
    g_dev    = h;
    g_iface  = iface;
    g_ep_in  = ep_in;
    g_ep_out = ep_out;
    g_open   = 1;
    pthread_mutex_unlock(&g_tx_mtx);

    printf("[USB] Opened CCPA 0x%04x:0x%04x (iface=%d IN=0x%02x OUT=0x%02x)\n",
           CCPA_VID, matched_pid, iface, ep_in, ep_out);
    fflush(stdout);
    return 1;
}

void usb_ccpa_close(void) {
    pthread_mutex_lock(&g_tx_mtx);
    g_open = 0;
    libusb_device_handle *h = g_dev;
    int iface = g_iface;
    g_dev = NULL;
    pthread_mutex_unlock(&g_tx_mtx);

    if (h) {
        libusb_release_interface(h, iface);
        libusb_close(h);
        printf("[USB] Closed CCPA\n");
        fflush(stdout);
    }
}

int usb_ccpa_is_open(void) {
    return g_open && g_dev != NULL;
}

static int bulk_write_all(libusb_device_handle *h, uint8_t ep, const uint8_t *buf, uint32_t len) {
    uint32_t sent = 0;
    while (sent < len) {
        int xfer = 0;
        int rc = libusb_bulk_transfer(h, ep, (unsigned char *)(buf + sent),
                                      (int)(len - sent), &xfer, 1000);
        if (rc == LIBUSB_ERROR_TIMEOUT) {
            if (xfer > 0) { sent += (uint32_t)xfer; continue; }
            return -1;
        }
        if (rc < 0) return -1;
        sent += (uint32_t)xfer;
    }
    return 0;
}

int usb_ccpa_send_packet(uint32_t msg_type, const void *payload, uint32_t len) {
    uint32_t hdr[4];
    hdr[0] = CCPA_MAGIC;
    hdr[1] = len;
    hdr[2] = msg_type;
    hdr[3] = ~msg_type;

    pthread_mutex_lock(&g_tx_mtx);
    if (!g_open || !g_dev) {
        pthread_mutex_unlock(&g_tx_mtx);
        return -1;
    }
    int rc = bulk_write_all(g_dev, g_ep_out, (const uint8_t *)hdr, sizeof(hdr));
    if (rc == 0 && len > 0 && payload) {
        rc = bulk_write_all(g_dev, g_ep_out, (const uint8_t *)payload, len);
    }
    pthread_mutex_unlock(&g_tx_mtx);
    return rc;
}

int usb_ccpa_recv(uint8_t *buf, int max_len, int timeout_ms) {
    if (!g_open || !g_dev) return -1;
    int xfer = 0;
    int rc = libusb_bulk_transfer(g_dev, g_ep_in, buf, max_len, &xfer, timeout_ms);
    if (rc == 0) return xfer;
    if (rc == LIBUSB_ERROR_TIMEOUT) return xfer; /* 0 on pure timeout, >0 if partial */
    if (rc == LIBUSB_ERROR_PIPE) {
        libusb_clear_halt(g_dev, g_ep_in);
        return 0;
    }
    return -1;
}
