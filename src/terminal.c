#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#include <libusb-1.0/libusb.h>

#include "terminal.h"
#include "usb.h"

#define TERMINAL_BUFFER_SIZE 512
#define TERMINAL_READ_TIMEOUT_MS 20
#define TERMINAL_EXIT_KEY 0x1D /* Ctrl+] */

static volatile sig_atomic_t g_terminal_stop;

static void handle_stop_signal(int signal_number)
{
    (void)signal_number;
    g_terminal_stop = 1;
}

static int write_stdout(const unsigned char *data, size_t length)
{
    size_t offset = 0;

    while (offset < length) {
        ssize_t count = write(STDOUT_FILENO, data + offset, length - offset);
        if (count < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (count == 0)
            return -1;
        offset += (size_t)count;
    }

    return 0;
}

int terminal_run(void)
{
    struct termios original_termios;
    int have_termios = 0;
    struct sigaction old_int;
    struct sigaction old_term;
    struct sigaction action;
    int have_old_int = 0;
    int have_old_term = 0;

    memset(&action, 0, sizeof(action));
    action.sa_handler = handle_stop_signal;
    sigemptyset(&action.sa_mask);

    if (sigaction(SIGINT, &action, &old_int) == 0)
        have_old_int = 1;
    if (sigaction(SIGTERM, &action, &old_term) == 0)
        have_old_term = 1;

    g_terminal_stop = 0;

    if (isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &original_termios) == 0) {
        struct termios raw = original_termios;
        raw.c_lflag &= (tcflag_t)~(ICANON | ECHO | ISIG);
        raw.c_iflag &= (tcflag_t)~(IXON | ICRNL | INLCR | IGNCR);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;

        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0)
            have_termios = 1;
    }

    unsigned char input[TERMINAL_BUFFER_SIZE];
    unsigned char output[TERMINAL_BUFFER_SIZE];
    int status = 0;

    while (!g_terminal_stop) {
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(STDIN_FILENO, &read_set);

        struct timeval wait_time;
        wait_time.tv_sec = 0;
        wait_time.tv_usec = TERMINAL_READ_TIMEOUT_MS * 1000;

        int ready = select(STDIN_FILENO + 1, &read_set, NULL, NULL, &wait_time);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            perror("Terminal input");
            status = 1;
            break;
        }

        if (ready > 0 && FD_ISSET(STDIN_FILENO, &read_set)) {
            ssize_t count = read(STDIN_FILENO, input, sizeof(input));
            if (count < 0) {
                if (errno != EINTR) {
                    perror("Terminal input");
                    status = 1;
                    break;
                }
            } else if (count == 0) {
                /* stdin closed (for example, piped input reached EOF). */
                break;
            } else {
                size_t start = 0;
                size_t end = (size_t)count;
                int exit_requested = 0;

                for (size_t i = 0; i < (size_t)count; ++i) {
                    if (input[i] == TERMINAL_EXIT_KEY) {
                        end = i;
                        exit_requested = 1;
                        break;
                    }
                }

                if (end > start) {
                    size_t written = 0;
                    int result = usb_write(input + start, end - start, &written);
                    if (result != 0 || written != end - start) {
                        fprintf(stderr, "\nUSB write failed: %d (%zu/%zu bytes)\n",
                                result, written, end - start);
                        status = 1;
                        break;
                    }
                }

                if (exit_requested)
                    break;
            }
        }

        size_t received = 0;
        int result = usb_read(output, sizeof(output),
                              TERMINAL_READ_TIMEOUT_MS, &received);
        if (received > 0 && write_stdout(output, received) != 0) {
            perror("Terminal output");
            status = 1;
            break;
        }

        if (result != 0 && result != LIBUSB_ERROR_TIMEOUT) {
            fprintf(stderr, "\nUSB read failed: %d\n", result);
            status = 1;
            break;
        }
    }

    if (have_termios)
        (void)tcsetattr(STDIN_FILENO, TCSANOW, &original_termios);
    if (have_old_int)
        (void)sigaction(SIGINT, &old_int, NULL);
    if (have_old_term)
        (void)sigaction(SIGTERM, &old_term, NULL);

    fputc('\n', stdout);
    fflush(stdout);
    return status;
}
