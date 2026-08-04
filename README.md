# TermCDC

USB CDC communication engine for Termux.

## Features

- libusb
- USB CDC
- stdin -> USB
- USB -> stdout
- Debug mode
- Designed for scripting

## Tested

- Raspberry Pi Pico
- TinyUSB CDC
- Android 7
- Termux

## Build

make

## Run

echo i | termux-usb -E -e ./termcdc (Termux-usb)