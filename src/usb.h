#ifndef TERMCDC_USB_H
#define TERMCDC_USB_H

#include <stddef.h>
#include <stdint.h>

/* Serial line coding used by the CDC ACM class requests. */
typedef struct {
    uint32_t baud_rate;
    uint8_t stop_bits; /* 0 = 1 stop bit, 2 = 2 stop bits */
    uint8_t parity;    /* 0 = none, 1 = odd, 2 = even */
    uint8_t data_bits; /* normally 7 or 8 */
} usb_line_coding_t;

/* Open/close the USB device whose descriptor is in TERMUX_USB_FD. */
int usb_open(void);
void usb_close(void);
int usb_is_open(void);

/* Configure CDC line coding. Unsupported requests are reported but are
 * non-fatal because some CDC devices ignore these settings. */
int usb_set_line_coding(const usb_line_coding_t *coding);

/* Raw byte transport. No newline or other byte is added or modified. */
int usb_write(const uint8_t *data, size_t length, size_t *written);
int usb_read(uint8_t *buffer, size_t capacity,
             unsigned int timeout_ms, size_t *received);

/* Compatibility helpers for the original TermCDC command mode. */
int usb_init(void);
int usb_send_line(const char *line);
int usb_receive_all(void);
int usb_command(const char *command);

#endif
