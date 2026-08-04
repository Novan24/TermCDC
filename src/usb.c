#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libusb-1.0/libusb.h>

#include "usb.h"

//disable or enable debug mode by 1/0
#define USB_DEBUG 0

#if USB_DEBUG
#define DBG(...)                  \
    do {                          \
        printf(__VA_ARGS__);      \
        fflush(stdout);           \
    } while (0)
#else
#define DBG(...)
#endif

static libusb_context *ctx = NULL;
static libusb_device_handle *handle = NULL;

static int usb_bulk_out(const void *buf, int len)
{
    int transferred = 0;

    int r = libusb_bulk_transfer(
        handle,
        0x01,   // CDC Port 1 OUT
        (unsigned char *)buf,
        len,
        &transferred,
        1000);

    DBG("bulk OUT = %d\n", r);
    DBG("transferred = %d\n", transferred);

    return r;
}

static int usb_bulk_in(unsigned char *buf, int len, int timeout_ms)
{
    int transferred = 0;

    int r = libusb_bulk_transfer(
        handle,
        0x82,   // CDC Port 1 IN
        buf,
        len,
        &transferred,
        timeout_ms);

    DBG("bulk IN = %d\n", r);
    DBG("received = %d\n", transferred);

    if (transferred > 0)
        fwrite(buf, 1, transferred, stdout);

    return r;
}

int usb_receive_all(void)
{
    while (1)
    {
        unsigned char buf[128];
        int r = usb_bulk_in(buf, sizeof(buf), 150);

        if (r == LIBUSB_ERROR_TIMEOUT)
            return 0;

        if (r != 0)
            return r;
    }
}

int usb_command(const char *cmd)
{
    int r;

    r = usb_send_line(cmd);
    if (r != 0)
        return r;

    return usb_receive_all();
}

int usb_send_line(const char *line)
{
    size_t len = strlen(line);

    DBG("Sending %zu bytes: ", len + 1);

    char *tx = malloc(len + 1);
    if (!tx)
        return -1;

    memcpy(tx, line, len);
    tx[len] = '\r';

    for (size_t i = 0; i < len + 1; i++)
        DBG("%02X ", (unsigned char)tx[i]);

    DBG("\n");

    int r = usb_bulk_out(tx, (int)len + 1);

    free(tx);

    return r;
}

int usb_init(void)
{
    DBG("usb_init start\n");
    fflush(stdout);

    const char *fd_str = getenv("TERMUX_USB_FD");
    DBG("1 getenv\n");
    fflush(stdout);

    if (!fd_str)
    {
        printf("TERMUX_USB_FD not found\n");
        fflush(stdout);
        return -1;
    }

    int fd = atoi(fd_str);
    DBG("2 fd=%d\n", fd);
    fflush(stdout);

    int r = libusb_init(&ctx);
    DBG("3 libusb_init=%d\n", r);
    fflush(stdout);

    if (r != 0)
        return -1;

    r = libusb_wrap_sys_device(ctx, fd, &handle);
    DBG("4 wrap=%d\n", r);
    fflush(stdout);

    if (r != 0)
        return -1;

    int config;
    r = libusb_get_configuration(handle, &config);
    DBG("5 get_configuration=%d config=%d\n", r, config);
    fflush(stdout);

    libusb_device *dev = libusb_get_device(handle);
    DBG("6 get_device=%p\n", (void *)dev);
    fflush(stdout);

    struct libusb_device_descriptor desc;
    r = libusb_get_device_descriptor(dev, &desc);
    DBG("7 descriptor=%d\n", r);
    fflush(stdout);

    r = libusb_detach_kernel_driver(handle, 1);
    DBG("8 detach=%d\n", r);
    fflush(stdout);

    r = libusb_claim_interface(handle, 1);
    DBG("9 claim=%d\n", r);
    fflush(stdout);

    unsigned char lc[7] = {
        0x00, 0xC2, 0x01, 0x00,
        0x00,
        0x00,
        0x08
    };

    r = libusb_control_transfer(
        handle,
        0x21,
        0x20,
        0,
        0,
        lc,
        sizeof(lc),
        1000);

    DBG("10 SET_LINE_CODING=%d\n", r);
    fflush(stdout);

    r = libusb_control_transfer(
        handle,
        0x21,
        0x22,
        0x0001,
        0,
        NULL,
        0,
        1000);

    DBG("11 SET_CONTROL_LINE_STATE=%d\n", r) ;
    fflush(stdout);

    DBG("12 receive banner\n");
    fflush(stdout);

    usb_receive_all();

    DBG("13 usb_init done\n");
    fflush(stdout);

    return 0;
}