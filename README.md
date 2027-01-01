# TermCDC v2.1.0

TermCDC is a lightweight USB CDC-ACM terminal for Termux. It has two operating
modes:

1. **Single-command mode** — sends one command with a carriage-return terminator,
   then prints received data until the device is idle.
2. **Interactive terminal mode** — keeps one USB connection open and forwards
   terminal input and device output as raw bytes.

The communication engine does not assume MicroPython, AT commands, or another
application protocol. Those protocols belong in separate tools. The current USB
transport discovers standard CDC ACM control/data interfaces and bulk endpoints
from the device descriptors.

This is a source release, not a precompiled Android binary. Build it on the
Termux device so it links against the installed Termux `libusb` package.

> Scope note: this version targets standard USB CDC ACM devices. USB-to-UART
> bridge chips that expose vendor-specific interfaces (for example, many CH340
> or CP210x boards) are not yet supported by this CDC-only transport.

## Requirements in Termux

Install the Termux:API application and the matching Termux package, then install
the compiler and libusb development package:

```sh
pkg update
pkg install clang make pkg-config libusb termux-api
```

Connect the device using USB OTG and check that Android can see it:

```sh
termux-usb -l
```

## Build

From the project directory:

```sh
make clean
make
```

The resulting executable is `./termcdc`. Rebuild after updating the source so the executable includes the new CLI behavior and version.

## Register a device

Register the first device reported by `termux-usb -l`:

```sh
./termcdc register
```

Or provide a device path explicitly:

```sh
./termcdc register /dev/bus/usb/001/002
```

TermCDC stores the selected device path in `~/.termcdc/device.conf` only after
Android grants USB permission. A denied request does not leave a registered-device
record behind. TermCDC checks permission again before opening each connection,
but it does not run registration automatically.

After updating from v2.0.0, run `./termcdc register` once again. The registration
record format changed so an old record created before a successful permission
request is not mistaken for a valid registration.

## Mode 1: single command

```sh
./termcdc 'AT'
./termcdc 'print("Hello Pico")'
```

The command must be passed as one quoted shell argument. Single-command mode
retains the original TermCDC behavior: a carriage return (`\r`) is appended to
the command, then incoming bytes are printed until the serial input is idle for
150 ms.

## Mode 2: interactive terminal

```sh
./termcdc terminal
```

The terminal keeps the USB connection open. Input bytes are sent unchanged and
received bytes are printed as they arrive. No newline, CR, or character
conversion is added by TermCDC in this mode.

The terminal startup line identifies raw-byte output and the **Ctrl+]** exit key.
Press **Ctrl+]** to close the terminal and return to the shell. Ctrl+C is sent
to the connected device as byte `0x03`; it is not used as the TermCDC exit key.

## CLI behavior

Run `./termcdc --help` for the built-in usage summary and `./termcdc --version`
for the version. The `register` command is the only mode that searches for a USB
device and requests registration permission. `terminal` and single-command mode
require a previously registered device and never register one automatically.

A typo close to a reserved command name (for example, `registwr`) is reported as
an unknown command instead of being sent to the connected device. Arbitrary CDC
payloads remain supported; use `./termcdc -- <command>` to force a payload that
resembles a TermCDC command name.

## Serial line settings

Defaults are 115200 baud, 8 data bits, no parity, and 1 stop bit (115200 8N1).
Settings can be supplied before the command or `terminal` keyword:

```sh
./termcdc --baud 9600 'AT'
./termcdc --baud 115200 --data 8 --parity none --stop 1 terminal
```

Supported values:

- `--baud`: 1 to 4,000,000
- `--data`: 5, 6, 7, or 8
- `--parity`: `none`, `odd`, or `even`
- `--stop`: `1` or `2`

The settings are sent using the CDC ACM `SET_LINE_CODING` request. Some USB
CDC implementations ignore line coding; TermCDC warns and continues in that
case. A baud rate displayed by the device firmware may therefore not correspond
to a physical UART clock on native-USB devices.

## Architecture

```text
./termcdc CLI
   ├── command mode ─────┐
   └── terminal mode ────┤
                         v
             Termux API helper (Usb open)
                         |
             TERMUX_CALLBACK / USB FD
                         |
                  TERMUX_USB_FD
                         |
                  usb.c / usb.h
                         |
                  USB CDC ACM device
```

- `src/main.c`: CLI, device registration, Termux:API worker launch. For an
  interactive session it invokes the Termux API helper directly, avoiding the
  `termux-usb` shell wrapper's command-substitution output capture.
- `src/usb.c`, `src/usb.h`: CDC discovery, connection lifecycle, raw byte I/O,
  and legacy command helpers.
- `src/terminal.c`, `src/terminal.h`: interactive terminal input/output.
- `src/backend.c`: retained legacy worker source; it is not part of the default
  v2.1 build path.
- `tools/`: existing project utilities and assets, retained from the previous
  archive.

The `.termcdc` directory remains in the Termux home directory. The single
command worker uses `~/.termcdc/cmd.txt` to pass the command safely from the
frontend to the Termux USB callback process. The callback executable path must
not contain spaces or shell glob characters; `~/termcdc` is a suitable project
location.

## Notes and limitations

- This version uses synchronous libusb bulk transfers with short read timeouts;
  it is a simple terminal transport, not a high-throughput asynchronous engine.
- Standard CDC ACM interfaces are supported. Vendor-specific serial protocols,
  USB HID, JTAG, and other device classes are out of scope for this transport.
- A real device test is required to validate descriptor variations, Android USB
  permissions, and terminal input/output behavior on the target phone.
