
import sys
import subprocess
import json
from pathlib import Path

CHUNK_SIZE = 400
5
# Lokasi project
ROOT = Path(__file__).resolve().parent.parent
TERMCDC = ROOT / "termcdc"

# Periksa argumen
if len(sys.argv) != 2:
    print("Usage: python3 tools/write.py <file>")
    sys.exit(1)

source = Path(sys.argv[1])

if not source.is_file():
    print("Error: File tidak ditemukan!")
    sys.exit(1)

if not TERMCDC.is_file():
    print("Error: termcdc tidak ditemukan!")
    sys.exit(1)

# Baca file sebagai bytes
try:
    data = source.read_bytes()
except OSError as e:
    print(f"Error membaca file: {e}")
    sys.exit(1)

filename = json.dumps(source.name)

# Pecah data menjadi beberapa bagian
chunks = [
    data[i:i + CHUNK_SIZE]
    for i in range(0, len(data), CHUNK_SIZE)
]

# Tetap buat file jika kosong
if not chunks:
    chunks = [b""]

print(f"File     : {source.name}")
print(f"Size     : {len(data)} bytes")
print(f"Chunks   : {len(chunks)}")
print("")

# Kirim data ke Pico
for index, chunk in enumerate(chunks):

    mode = "wb" if index == 0 else "ab"

    hex_data = chunk.hex()

    marker = f"SBAL_WRITE_OK_{index}"

    command = (
        f"f=open({filename},'{mode}');"
        f"f.write(bytes.fromhex('{hex_data}'));"
        f"f.close();"
        f"print('{marker}')"
    )

    print(
        f"\rSending: {index + 1}/{len(chunks)}",
        end="",
        flush=True
    )

    try:
        result = subprocess.run(
            ["./termcdc", command],
            cwd=ROOT,
            capture_output=True,
            text=True,
            timeout=20
        )

    except subprocess.TimeoutExpired:
        print(f"\nError: Timeout pada chunk {index + 1}")
        sys.exit(1)

    except OSError as e:
        print(f"\nError: {e}")
        sys.exit(1)

    # Periksa respons dari Pico
    if marker not in result.stdout:
        print(f"\nError: Tidak menerima konfirmasi chunk {index + 1}")

        if result.stdout:
            print(result.stdout)

        if result.stderr:
            print(result.stderr)

        sys.exit(1)

print("")
print("")
print(f"Success: {source.name} berhasil dikirim ke Pico!")
