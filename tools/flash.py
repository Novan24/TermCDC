#!/usr/bin/env python3
#Telink SWS Flasher By: Novan24
#Tested on TLSR8232

import subprocess
import os
import sys
import re

def handshake():

    try:
        result = subprocess.run(
            ["./termcdc", "i"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            timeout=3
        )

    except subprocess.TimeoutExpired:
        print("USB unknown or disconnected.")
        sys.exit(1)

    response = result.stdout.strip()
    
    # USB belum terhubung
    if response == "" or response == "No such device.":
        print("USB unknown or disconnected.")
        sys.exit(1)

    # Izin belum diberikan
    if response == "Permission denied.":
        print("USB permission denied.")
        print("Run : ./termcdc register")
        sys.exit(1)

    # Cari SoC ID dari hasil init
    match = re.search(
        r"# socid = 0x([0-9A-Fa-f]+)",
        response
    )

    if match:
        soc_id = match.group(1).upper()

        # Pastikan initialization benar-benar selesai
        if "# init failed" not in response and response.endswith("S"):
            return soc_id

    # Slave gagal
    if "# init failed" in response or response.endswith("E"):
        print("Pico connected.")
        print("Err : Slave might be disconnected,")
        print("Ensure proper SWS and RST pin wiring.")
        sys.exit(1)

    # Respon lain
    print("Unexpected response from programmer.")
    print()
    print(response)
    sys.exit(1)

def erase_flash():

    result = subprocess.run(
        ["./termcdc", "C"],
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        text=True,
        timeout=30
    )

    response = result.stdout.strip()

    if "# WARNING: CHIP ERASE" in response:
        return True

    if response.endswith("E"):
        print()
        print("ERROR: Flash erase failed.")
        sys.exit(1)

    print()
    print("ERROR: Unexpected response from programmer.")
    sys.exit(1)

print()
print("SWS Flash Programmer V2.0")
print("----------------------------------------")

soc_id = handshake()
print(f"Slave and Pico Connected. SoC ID : {soc_id}")

if len(sys.argv) < 2:
    print("Usage:")
    print("    python tools/flash3.py <firmware.bin>")
    sys.exit(1)

filename = sys.argv[1]

if not os.path.isfile(filename):
    print("ERROR: File not found.")
    print()
    print("Path:")
    print(filename)
    sys.exit(1)

with open(filename, "rb") as f:
    firmware = f.read()

size = len(firmware)

BLOCK_SIZE = 256
total_blocks = (size + BLOCK_SIZE - 1) // BLOCK_SIZE
print()
print("CAUTION. Ensure selecting the correct .bin file/firmware,")
print("to avoid soft-brick.")
print()

print(f"Selected     : {filename}")
print(f"Size         : {size} bytes ({size / 1024:.1f} KB)")
print(f"Block Size   : {BLOCK_SIZE} bytes")
print(f"Total Blocks : {total_blocks}")
print()
print("The existing firmware will be erased before programming.")
print("Make sure you have a backup of the original flash if needed.")
print()
print("Start flashing?")
answer = input("(Y/N) ").strip()

if answer not in ("Y", "y", "N", "n"):
    print("Invalid command. (exit)")
    sys.exit(1)

if answer in ("N", "n"):
    print("Cancelled.")
    sys.exit(0)
    

def program_block(address, data):
        
    hex_data = data.hex().upper()

    command = (
        f"A"
        f"{address:06X}"
        f"{len(data):08X}"
        f"{hex_data}"
    )

    try:
        result = subprocess.run(
            ["./termcdc", command],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=30
        )

    except subprocess.TimeoutExpired:
        print()
        print("ERROR: Programming timeout.")
        sys.exit(1)

    response = result.stdout.strip()

    if response.endswith("S"):
        return True

    if response.endswith("E"):
        return False
    print()
    print("ERROR: USB suddenly disconnected mid transfer!")
    sys.exit(1)

print("Erasing flash...")
erase_flash()
print("Erase OK.")

#Maximum block flash in number. Ex: (for block in range(10):
#For full flashing : (total_blocks):
print("programming..")
for block in range(total_blocks):

    address = block * BLOCK_SIZE
    chunk = firmware[address:address + BLOCK_SIZE]

    success = program_block(address, chunk)

    if not success:
        print()
        print("ERROR: Flash programming failed.")
        print(f"Address 0x{address:06X}")
        sys.exit(1)

    completed_blocks = block + 1
    percent = completed_blocks * 100 / total_blocks
    completed_bytes = completed_blocks * BLOCK_SIZE

    bar_length = 20
    filled = int(bar_length * percent / 100)
    bar = "█" * filled + "░" * (bar_length - filled)
    
    print(
        f"\r[{bar}] "
        f" {percent:.2f}% | "
        f"{completed_bytes / 1024:.1f} / {size / 1024:.1f} KB",
        end="",
        flush=True
)

print()
print("Programming complete.")
