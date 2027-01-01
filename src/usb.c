#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <libusb-1.0/libusb.h>

#include "usb.h"

#define USB_WRITE_TIMEOUT_MS 2000
#define USB_CONTROL_TIMEOUT_MS 1000
#define CDC_COMMUNICATION_CLASS 0x02
#define CDC_ACM_SUBCLASS 0x02
#define CDC_DATA_CLASS 0x0A
#define CDC_CS_INTERFACE 0x24
#define CDC_UNION_SUBTYPE 0x06

static libusb_context *g_context;
static libusb_device_handle *g_handle;
static int g_control_interface = -1;
static int g_data_interface = -1;
static int g_control_altsetting;
static int g_data_altsetting;
static unsigned char g_bulk_in;
static unsigned char g_bulk_out;
static int g_control_claimed;
static int g_data_claimed;
static usb_line_coding_t g_line_coding = {115200, 0, 0, 8};

static void usb_reset_state(void)
{
    g_control_interface = -1;
    g_data_interface = -1;
    g_control_altsetting = 0;
    g_data_altsetting = 0;
    g_bulk_in = 0;
    g_bulk_out = 0;
    g_control_claimed = 0;
    g_data_claimed = 0;
}

static int find_bulk_endpoints(const struct libusb_interface_descriptor *alt,
                               unsigned char *endpoint_in,
                               unsigned char *endpoint_out)
{
    int found_in = 0;
    int found_out = 0;

    for (int i = 0; i < alt->bNumEndpoints; ++i) {
        const struct libusb_endpoint_descriptor *ep = &alt->endpoint[i];
        unsigned char transfer_type =
            (unsigned char)(ep->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK);

        if (transfer_type != LIBUSB_TRANSFER_TYPE_BULK)
            continue;

        if ((ep->bEndpointAddress & LIBUSB_ENDPOINT_DIR_MASK) ==
            LIBUSB_ENDPOINT_IN) {
            *endpoint_in = ep->bEndpointAddress;
            found_in = 1;
        } else {
            *endpoint_out = ep->bEndpointAddress;
            found_out = 1;
        }
    }

    return found_in && found_out;
}

static int find_data_altsetting(const struct libusb_config_descriptor *config,
                                int interface_number,
                                int require_data_class,
                                int *altsetting,
                                unsigned char *endpoint_in,
                                unsigned char *endpoint_out)
{
    for (int i = 0; i < config->bNumInterfaces; ++i) {
        const struct libusb_interface *iface = &config->interface[i];

        for (int j = 0; j < iface->num_altsetting; ++j) {
            const struct libusb_interface_descriptor *alt =
                &iface->altsetting[j];

            if (alt->bInterfaceNumber != interface_number)
                continue;
            if (require_data_class && alt->bInterfaceClass != CDC_DATA_CLASS)
                continue;

            unsigned char ep_in = 0;
            unsigned char ep_out = 0;
            if (find_bulk_endpoints(alt, &ep_in, &ep_out)) {
                *altsetting = alt->bAlternateSetting;
                *endpoint_in = ep_in;
                *endpoint_out = ep_out;
                return 0;
            }
        }
    }

    return -1;
}

static int find_union_slave(const struct libusb_interface_descriptor *alt,
                            int master_interface)
{
    if (!alt || !alt->extra || alt->extra_length < 5)
        return -1;

    int offset = 0;

    while (offset + 2 <= alt->extra_length) {
        const unsigned char *desc = alt->extra + offset;
        unsigned int length = desc[0];

        if (length < 2 || offset + (int)length > alt->extra_length)
            break;

        if (desc[1] == CDC_CS_INTERFACE && length >= 5 &&
            desc[2] == CDC_UNION_SUBTYPE && desc[3] == master_interface) {
            return desc[4]; /* First slave interface in the union descriptor. */
        }

        offset += (int)length;
    }

    return -1;
}

static int discover_cdc_interfaces(libusb_device *device)
{
    struct libusb_config_descriptor *config = NULL;
    int result = libusb_get_active_config_descriptor(device, &config);

    if (result == 0 && !config) {
        fprintf(stderr, "USB: active configuration descriptor is empty.\n");
        return LIBUSB_ERROR_IO;
    }

    if (result != 0) {
        int current_configuration = 0;
        result = libusb_get_configuration(g_handle, &current_configuration);
        if (result != 0) {
            fprintf(stderr, "USB: cannot read active configuration: %s\n",
                    libusb_error_name(result));
            return result;
        }

        result = libusb_get_config_descriptor(device, 0, &config);
        if (result != 0 || !config) {
            fprintf(stderr, "USB: cannot read configuration descriptor: %s\n",
                    result != 0 ? libusb_error_name(result) : "empty descriptor");
            return result != 0 ? result : LIBUSB_ERROR_IO;
        }

        if (current_configuration != config->bConfigurationValue) {
            result = libusb_set_configuration(g_handle,
                                               config->bConfigurationValue);
            if (result != 0) {
                fprintf(stderr, "USB: cannot select configuration: %s\n",
                        libusb_error_name(result));
                libusb_free_config_descriptor(config);
                return result;
            }
        }
    }

    int found = 0;

    /* Prefer a CDC ACM control interface and its Union Functional Descriptor. */
    for (int i = 0; i < config->bNumInterfaces && !found; ++i) {
        const struct libusb_interface *iface = &config->interface[i];

        for (int j = 0; j < iface->num_altsetting && !found; ++j) {
            const struct libusb_interface_descriptor *control =
                &iface->altsetting[j];

            if (control->bInterfaceClass != CDC_COMMUNICATION_CLASS ||
                control->bInterfaceSubClass != CDC_ACM_SUBCLASS)
                continue;

            int data_number = find_union_slave(
                control, control->bInterfaceNumber);
            int data_alt = 0;
            unsigned char ep_in = 0;
            unsigned char ep_out = 0;

            if (data_number >= 0 &&
                find_data_altsetting(config, data_number, 1, &data_alt,
                                     &ep_in, &ep_out) == 0) {
                g_control_interface = control->bInterfaceNumber;
                g_control_altsetting = control->bAlternateSetting;
                g_data_interface = data_number;
                g_data_altsetting = data_alt;
                g_bulk_in = ep_in;
                g_bulk_out = ep_out;
                found = 1;
                break;
            }

            /* Some valid devices omit the Union descriptor. */
            for (int k = 0; k < config->bNumInterfaces && !found; ++k) {
                const struct libusb_interface *candidate =
                    &config->interface[k];

                for (int m = 0; m < candidate->num_altsetting && !found; ++m) {
                    const struct libusb_interface_descriptor *data =
                        &candidate->altsetting[m];
                    if (data->bInterfaceClass != CDC_DATA_CLASS)
                        continue;

                    if (find_data_altsetting(config, data->bInterfaceNumber,
                                             1, &data_alt, &ep_in,
                                             &ep_out) == 0) {
                        g_control_interface = control->bInterfaceNumber;
                        g_control_altsetting = control->bAlternateSetting;
                        g_data_interface = data->bInterfaceNumber;
                        g_data_altsetting = data_alt;
                        g_bulk_in = ep_in;
                        g_bulk_out = ep_out;
                        found = 1;
                    }
                }
            }

            /* Non-standard single-interface CDC implementations. */
            if (!found) {
                unsigned char same_in = 0;
                unsigned char same_out = 0;
                if (find_bulk_endpoints(control, &same_in, &same_out)) {
                    g_control_interface = control->bInterfaceNumber;
                    g_control_altsetting = control->bAlternateSetting;
                    g_data_interface = control->bInterfaceNumber;
                    g_data_altsetting = control->bAlternateSetting;
                    g_bulk_in = same_in;
                    g_bulk_out = same_out;
                    found = 1;
                }
            }
        }
    }

    libusb_free_config_descriptor(config);

    if (!found) {
        fprintf(stderr,
                "USB: no CDC ACM interface with bulk IN/OUT endpoints found.\n"
                "     Vendor-specific USB-to-UART adapters are not supported\n"
                "     by the CDC-only transport yet.\n");
        return LIBUSB_ERROR_NOT_FOUND;
    }

    return 0;
}

static int claim_interface(int interface_number)
{
    int active = libusb_kernel_driver_active(g_handle, interface_number);
    if (active == 1) {
        int detach_result =
            libusb_detach_kernel_driver(g_handle, interface_number);
        if (detach_result != 0 && detach_result != LIBUSB_ERROR_NOT_SUPPORTED) {
            fprintf(stderr, "USB: cannot detach kernel driver on interface %d: %s\n",
                    interface_number, libusb_error_name(detach_result));
        }
    }

    int result = libusb_claim_interface(g_handle, interface_number);
    if (result == LIBUSB_ERROR_BUSY) {
        (void)libusb_detach_kernel_driver(g_handle, interface_number);
        result = libusb_claim_interface(g_handle, interface_number);
    }

    if (result != 0) {
        fprintf(stderr, "USB: cannot claim interface %d: %s\n",
                interface_number, libusb_error_name(result));

        if (result == LIBUSB_ERROR_BUSY) {
            fprintf(stderr,
                    "Another application may currently own this USB device.\n"
                    "Close its USB connection and retry.\n");
        }
    }

    return result;
}

int usb_set_line_coding(const usb_line_coding_t *coding)
{
    if (!coding || coding->baud_rate == 0 ||
        coding->data_bits < 5 || coding->data_bits > 8 ||
        coding->stop_bits > 2 || coding->parity > 2)
        return LIBUSB_ERROR_INVALID_PARAM;

    g_line_coding = *coding;

    if (!g_handle || g_control_interface < 0)
        return 0;

    unsigned char bytes[7];
    bytes[0] = (unsigned char)(coding->baud_rate & 0xFFu);
    bytes[1] = (unsigned char)((coding->baud_rate >> 8) & 0xFFu);
    bytes[2] = (unsigned char)((coding->baud_rate >> 16) & 0xFFu);
    bytes[3] = (unsigned char)((coding->baud_rate >> 24) & 0xFFu);
    bytes[4] = coding->stop_bits;
    bytes[5] = coding->parity;
    bytes[6] = coding->data_bits;

    int result = libusb_control_transfer(
        g_handle, 0x21, 0x20, 0,
        (uint16_t)g_control_interface,
        bytes, sizeof(bytes), USB_CONTROL_TIMEOUT_MS);

    if (result < 0) {
        fprintf(stderr, "USB: CDC SET_LINE_CODING not accepted: %s\n",
                libusb_error_name(result));
        return result;
    }
    if (result != (int)sizeof(bytes)) {
        fprintf(stderr, "USB: CDC SET_LINE_CODING returned a short response.\n");
        return LIBUSB_ERROR_IO;
    }

    return 0;
}

int usb_open(void)
{
    if (g_handle)
        return 0;

    usb_reset_state();

    const char *fd_text = getenv("TERMUX_USB_FD");
    if (!fd_text || !*fd_text) {
        fprintf(stderr,
                "USB: TERMUX_USB_FD is missing. Start TermCDC using its registered USB device and Termux:API.\n");
        return LIBUSB_ERROR_INVALID_PARAM;
    }

    errno = 0;
    char *end = NULL;
    long fd_value = strtol(fd_text, &end, 10);
    if (errno != 0 || end == fd_text || *end != '\0' ||
        fd_value < 0 || fd_value > INT_MAX) {
        fprintf(stderr, "USB: invalid TERMUX_USB_FD value.\n");
        return LIBUSB_ERROR_INVALID_PARAM;
    }

    int result = libusb_init(&g_context);
    if (result != 0) {
        fprintf(stderr, "USB: libusb_init failed: %s\n",
                libusb_error_name(result));
        g_context = NULL;
        return result;
    }

    result = libusb_wrap_sys_device(g_context, (intptr_t)fd_value, &g_handle);
    if (result != 0) {
        fprintf(stderr, "USB: cannot wrap Termux USB descriptor: %s\n",
                libusb_error_name(result));
        usb_close();
        return result;
    }

    libusb_device *device = libusb_get_device(g_handle);
    if (!device) {
        fprintf(stderr, "USB: libusb did not return a device handle.\n");
        usb_close();
        return LIBUSB_ERROR_NO_DEVICE;
    }

    struct libusb_device_descriptor device_desc;
    result = libusb_get_device_descriptor(device, &device_desc);
    if (result == 0) {
        fprintf(stdout, "#Device %04x:%04x\n",
                device_desc.idVendor, device_desc.idProduct);
        fflush(stdout);
    }

    result = discover_cdc_interfaces(device);
    if (result != 0) {
        usb_close();
        return result;
    }

    result = claim_interface(g_control_interface);
    if (result != 0) {
        usb_close();
        return result;
    }
    g_control_claimed = 1;

    if (g_data_interface != g_control_interface) {
        result = claim_interface(g_data_interface);
        if (result != 0) {
            usb_close();
            return result;
        }
        g_data_claimed = 1;
    } else {
        g_data_claimed = 1;
    }

    if (g_control_altsetting != 0) {
        result = libusb_set_interface_alt_setting(
            g_handle, g_control_interface, g_control_altsetting);
        if (result != 0) {
            fprintf(stderr, "USB: cannot select control alternate setting: %s\n",
                    libusb_error_name(result));
            usb_close();
            return result;
        }
    }

    if (g_data_interface != g_control_interface && g_data_altsetting != 0) {
        result = libusb_set_interface_alt_setting(
            g_handle, g_data_interface, g_data_altsetting);
        if (result != 0) {
            fprintf(stderr, "USB: cannot select data alternate setting: %s\n",
                    libusb_error_name(result));
            usb_close();
            return result;
        }
    }

    fprintf(stdout, "#CDC ready (IN 0x%02X, OUT 0x%02X)\n",
            g_bulk_in, g_bulk_out);
    fflush(stdout);

    /* CDC line coding and DTR are optional for devices that ignore them. */
    result = usb_set_line_coding(&g_line_coding);
    if (result != 0)
        fprintf(stderr, "USB: continuing with device-default line settings.\n");

    result = libusb_control_transfer(
        g_handle, 0x21, 0x22, 0x0003,
        (uint16_t)g_control_interface,
        NULL, 0, USB_CONTROL_TIMEOUT_MS);
    if (result < 0) {
        fprintf(stderr, "USB: CDC DTR/RTS request not accepted: %s\n",
                libusb_error_name(result));
    }

    return 0;
}

void usb_close(void)
{
    if (g_handle) {
        if (g_data_claimed && g_data_interface >= 0)
            (void)libusb_release_interface(g_handle, g_data_interface);
        if (g_control_claimed && g_control_interface >= 0 &&
            g_control_interface != g_data_interface)
            (void)libusb_release_interface(g_handle, g_control_interface);
        libusb_close(g_handle);
        g_handle = NULL;
    }

    if (g_context) {
        libusb_exit(g_context);
        g_context = NULL;
    }

    usb_reset_state();
}

int usb_is_open(void)
{
    return g_handle != NULL;
}

int usb_write(const uint8_t *data, size_t length, size_t *written)
{
    if (written)
        *written = 0;
    if (!g_handle || (!data && length != 0))
        return LIBUSB_ERROR_INVALID_PARAM;

    size_t offset = 0;
    while (offset < length) {
        size_t remaining = length - offset;
        int chunk = remaining > (size_t)INT_MAX ? INT_MAX : (int)remaining;
        int transferred = 0;

        int result = libusb_bulk_transfer(
            g_handle, g_bulk_out, (unsigned char *)(data + offset),
            chunk, &transferred, USB_WRITE_TIMEOUT_MS);

        if (transferred > 0)
            offset += (size_t)transferred;
        if (written)
            *written = offset;

        if (result != 0)
            return result;
        if (transferred <= 0)
            return LIBUSB_ERROR_IO;
    }

    return 0;
}

int usb_read(uint8_t *buffer, size_t capacity,
             unsigned int timeout_ms, size_t *received)
{
    if (received)
        *received = 0;
    if (!g_handle || !buffer || capacity == 0 || capacity > (size_t)INT_MAX)
        return LIBUSB_ERROR_INVALID_PARAM;

    int transferred = 0;
    int result = libusb_bulk_transfer(
        g_handle, g_bulk_in, buffer, (int)capacity,
        &transferred, timeout_ms);

    if (transferred > 0 && received)
        *received = (size_t)transferred;

    return result;
}

/* Legacy API retained for compatibility with the original source. */
int usb_init(void)
{
    return usb_open();
}

int usb_send_line(const char *line)
{
    if (!line)
        return LIBUSB_ERROR_INVALID_PARAM;

    size_t length = strlen(line);
    if (length > (size_t)INT_MAX - 1)
        return LIBUSB_ERROR_INVALID_PARAM;

    unsigned char *buffer = malloc(length + 1);
    if (!buffer)
        return LIBUSB_ERROR_NO_MEM;

    memcpy(buffer, line, length);
    buffer[length] = '\r';

    int result = usb_write(buffer, length + 1, NULL);
    free(buffer);
    return result;
}

int usb_receive_all(void)
{
    unsigned char buffer[512];

    for (;;) {
        size_t received = 0;
        int result = usb_read(buffer, sizeof(buffer), 150, &received);

        if (received > 0) {
            size_t offset = 0;
            while (offset < received) {
                ssize_t count = write(STDOUT_FILENO, buffer + offset,
                                      received - offset);
                if (count < 0) {
                    if (errno == EINTR)
                        continue;
                    return LIBUSB_ERROR_IO;
                }
                if (count == 0)
                    return LIBUSB_ERROR_IO;
                offset += (size_t)count;
            }
        }

        if (result == LIBUSB_ERROR_TIMEOUT)
            return 0;
        if (result != 0)
            return result;
    }
}

#define WAIT_MARKER_MAX 64

static int write_all_stdout(const unsigned char *data, size_t length)
{
    size_t offset = 0;

    while (offset < length) {
        ssize_t count = write(STDOUT_FILENO, data + offset, length - offset);
        if (count < 0) {
            if (errno == EINTR)
                continue;
            return LIBUSB_ERROR_IO;
        }
        if (count == 0)
            return LIBUSB_ERROR_IO;
        offset += (size_t)count;
    }

    return 0;
}

/* Optional ~/.termcdc/wait.txt: line 1 = end marker, line 2 = timeout (ms).
 * The file is consumed (deleted) so it only affects one command. */
static int load_wait_spec(char *marker, size_t capacity,
                          unsigned long *timeout_ms)
{
    const char *home = getenv("HOME");
    char path[PATH_MAX];

    if (!home || !*home)
        return 0;

    int written = snprintf(path, sizeof(path), "%s/.termcdc/wait.txt", home);
    if (written < 0 || (size_t)written >= sizeof(path))
        return 0;

    FILE *file = fopen(path, "r");
    if (!file)
        return 0;

    char line[32];
    int ok = 0;

    if (fgets(marker, (int)capacity, file)) {
        marker[strcspn(marker, "\r\n")] = '\0';
        if (fgets(line, sizeof(line), file)) {
            *timeout_ms = strtoul(line, NULL, 10);
            ok = marker[0] != '\0' && *timeout_ms > 0;
        }
    }

    fclose(file);
    (void)unlink(path);
    return ok;
}

static long elapsed_ms(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    return (long)(now.tv_sec - start->tv_sec) * 1000L +
           (long)((now.tv_nsec - start->tv_nsec) / 1000000L);
}

static int contains_marker(const unsigned char *data, size_t length,
                           const char *marker, size_t marker_length)
{
    if (length < marker_length)
        return 0;

    for (size_t i = 0; i + marker_length <= length; ++i) {
        if (memcmp(data + i, marker, marker_length) == 0)
            return 1;
    }

    return 0;
}

static int usb_receive_until(const char *marker, unsigned long timeout_ms)
{
    size_t marker_length = strlen(marker);
    unsigned char buffer[512];
    unsigned char window[WAIT_MARKER_MAX + sizeof(buffer)];
    size_t tail_length = 0;
    struct timespec start;

    clock_gettime(CLOCK_MONOTONIC, &start);

    for (;;) {
        size_t received = 0;
        int result = usb_read(buffer, sizeof(buffer), 100, &received);

        if (received > 0) {
            int status = write_all_stdout(buffer, received);
            if (status != 0)
                return status;

            memcpy(window + tail_length, buffer, received);
            size_t total = tail_length + received;

            if (contains_marker(window, total, marker, marker_length)) {
                /* Pick up the prompt that usually follows the marker. */
                size_t extra = 0;
                (void)usb_read(buffer, sizeof(buffer), 50, &extra);
                if (extra > 0)
                    (void)write_all_stdout(buffer, extra);
                return 0;
            }

            size_t keep = marker_length > 1 ? marker_length - 1 : 0;
            if (keep > total)
                keep = total;
            memmove(window, window + (total - keep), keep);
            tail_length = keep;
        }

        if (result != 0 && result != LIBUSB_ERROR_TIMEOUT)
            return result;

        if (elapsed_ms(&start) >= (long)timeout_ms) {
            static const char notice[] = "\n#TERMCDC_TIMEOUT\n";
            (void)write_all_stdout((const unsigned char *)notice,
                                   sizeof(notice) - 1);
            return 0;
        }
    }
}

int usb_command(const char *command)
{
    char marker[WAIT_MARKER_MAX + 1];
    unsigned long timeout_ms = 0;
    int wait = load_wait_spec(marker, sizeof(marker), &timeout_ms);

    int result = usb_send_line(command);
    if (result != 0)
        return result;

    if (wait)
        return usb_receive_until(marker, timeout_ms);

    return usb_receive_all();
}
