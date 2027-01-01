#!/usr/bin/env python3
"""Patch TermCDC dan pico_mcp.py.

1. pico_exec menunggu penanda akhir (bukan idle 150 ms), dengan parameter timeout.
2. Tool baru pico_interrupt (Ctrl+C, opsional soft reset).

Pemakaian (dari folder ~/termcdc):
    python3 tools/patch_marker.py --dry-run   hanya memeriksa
    python3 tools/patch_marker.py             terapkan (cadangan: *.bak)
Setelah itu: make, lalu restart pico_mcp.py.
"""

import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
USB_C = ROOT / "src" / "usb.c"
MCP_PY = ROOT / "pico_mcp.py"


def replace_once(text, old, new, label):
    count = text.count(old)
    if count != 1:
        raise SystemExit(
            "Patch gagal: %s (ditemukan %d kali, harus tepat 1)" % (label, count)
        )
    return text.replace(old, new)


# ---------------------------------------------------------------- usb.c

USB_NEW = r'''#define WAIT_MARKER_MAX 64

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
'''


def patch_usb(text):
    if "usb_receive_until" in text:
        return text, False

    text = replace_once(
        text,
        "#include <unistd.h>\n\n#include <libusb-1.0/libusb.h>",
        "#include <time.h>\n#include <unistd.h>\n\n#include <libusb-1.0/libusb.h>",
        "usb.c: include <time.h>",
    )

    signature = "int usb_command(const char *command)"
    if text.count(signature) != 1:
        raise SystemExit("Patch gagal: usb.c: usb_command tidak ditemukan tepat 1x")

    index = text.index(signature)
    tail = text[index:]
    if "usb_send_line(command)" not in tail or "usb_receive_all()" not in tail:
        raise SystemExit("Patch gagal: usb.c: isi usb_command tidak sesuai dugaan")
    if tail.count("\n}") != 1:
        raise SystemExit("Patch gagal: usb.c: usb_command bukan fungsi terakhir")

    return text[:index] + USB_NEW, True


# ---------------------------------------------------------- pico_mcp.py

PICO_NEW = r'''DEFAULT_TIMEOUT = 10
MAX_TIMEOUT = 50
WAIT_FILE = Path.home() / ".termcdc" / "wait.txt"
TIMEOUT_NOTICE = "#TERMCDC_TIMEOUT"


def clean_device_output(text, marker=None, wrapper=None):
    lines = []

    for line in text.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        if "DT_FLAGS_1" in line:
            continue
        if line.startswith("#Device") or line.startswith("#CDC ready"):
            continue
        if line.startswith(TIMEOUT_NOTICE):
            continue
        if wrapper and wrapper in line:
            continue
        if marker and marker in line:
            break
        lines.append(line)

    return "\n".join(lines).strip("\n")


def remove_wait_file():
    try:
        WAIT_FILE.unlink()
    except FileNotFoundError:
        pass


def run_termcdc(argument, wait=None, timeout=60):
    # Caller must hold usb_lock.
    remove_wait_file()

    if wait:
        WAIT_FILE.parent.mkdir(parents=True, exist_ok=True)
        WAIT_FILE.write_text(wait[0] + "\n" + str(wait[1]) + "\n")

    try:
        return subprocess.run(
            ["./termcdc", argument],
            cwd=str(BASE_DIR),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors="replace",
            timeout=timeout
        )
    finally:
        remove_wait_file()


def execute_pico(code, timeout=None):
    if not isinstance(code, str) or not code.strip():
        return "Error: code must be a non-empty string."

    if len(code) > 6000:
        return "Error: code exceeds 6000 characters."

    if timeout is None:
        timeout = DEFAULT_TIMEOUT

    try:
        timeout = float(timeout)
    except (TypeError, ValueError):
        return "Error: timeout must be a number of seconds."

    timeout = max(1.0, min(timeout, float(MAX_TIMEOUT)))

    # The marker is assembled on the device, so the REPL echo of the command
    # never contains the finished marker text.
    token = secrets.token_hex(4)
    marker = "@@END@@" + token
    wrapper = '"@@EN"+"D@@"+"' + token
    full_code = code.rstrip() + "\n\nprint(" + wrapper + '")'

    print()
    print("[TOOL] pico_exec (timeout {:.0f}s)".format(timeout))
    print("[HOST -> DEVICE]")
    print(code, flush=True)

    start = time.monotonic()

    try:
        with usb_lock:
            result = run_termcdc(
                full_code,
                (marker, int(timeout * 1000)),
                timeout + 10
            )

        duration = time.monotonic() - start
        raw = result.stdout or ""
        cleaned = clean_device_output(raw, marker, wrapper)

        found = marker in raw
        timed_out = TIMEOUT_NOTICE in raw
        has_traceback = "Traceback (most recent call last):" in cleaned

        note = ""

        if result.returncode != 0:
            header = "Exit code: " + str(result.returncode)
        elif timed_out:
            header = "Exit code: 0 (TIMEOUT)"
            note = (
                "NOTE: program still running after {:.0f}s. "
                "Use pico_interrupt before the next command.\n\n"
            ).format(timeout)
        elif not found:
            header = "Exit code: 0 (INCOMPLETE)"
            note = (
                "NOTE: end marker not seen. termcdc may need to be rebuilt "
                "(make); output may be cut off.\n\n"
            )
        elif has_traceback:
            header = "Exit code: 0 (Python exception)"
        else:
            header = "Exit code: 0"

        print("[DEVICE SESSION OUTPUT]")
        print(cleaned or "(no output)", flush=True)
        print("[PROCESS]", header, "| {:.2f}s".format(duration))
        print(flush=True)

        output = header + "\n\n" + note + "DEVICE OUTPUT:\n" + cleaned
        return output[:16000]

    except subprocess.TimeoutExpired as exc:
        duration = time.monotonic() - start
        partial = exc.stdout or ""

        if isinstance(partial, bytes):
            partial = partial.decode(errors="replace")

        print("[PROCESS] TIMEOUT after {:.2f}s".format(duration), flush=True)

        return (
            "Error: TermCDC execution timed out.\n"
            "Partial output:\n" + clean_device_output(partial)
        )[:16000]

    except Exception as exc:
        print("[PROCESS] Error:", str(exc), flush=True)
        return "Error: " + str(exc)


def execute_interrupt(reset=False):
    if isinstance(reset, str):
        reset = reset.strip().lower() in ("1", "true", "yes")

    sequence = "\x03\x03" + ("\x04" if reset else "")

    print()
    print("[TOOL] pico_interrupt (reset={})".format(bool(reset)), flush=True)

    try:
        with usb_lock:
            result = run_termcdc(sequence, None, 20)

        cleaned = clean_device_output(result.stdout or "")

        print("[DEVICE SESSION OUTPUT]")
        print(cleaned or "(no output)", flush=True)

        if result.returncode != 0:
            return (
                "Error: termcdc exit code " + str(result.returncode) +
                "\n" + cleaned
            )[:16000]

        return ("Exit code: 0\n\nDEVICE OUTPUT:\n" + cleaned)[:16000]

    except subprocess.TimeoutExpired:
        return "Error: interrupt timed out."

    except Exception as exc:
        return "Error: " + str(exc)


'''

INTERRUPT_TOOL = r'''    {
        "name": "pico_interrupt",
        "description": "Interrupt a running program on the Pico (Ctrl+C twice). Set reset=true to also soft reset (Ctrl+D); boot.py/main.py then run again.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "reset": {
                    "type": "boolean",
                    "description": "Also soft reset after interrupting"
                }
            }
        }
    },
'''

TIMEOUT_PROP = r'''"description": "MicroPython code to execute"
            },
            "timeout": {
                "type": "number",
                "description": "Seconds to wait for the code to finish (default 10, max 50)"
            }'''


def patch_mcp(text):
    if "pico_interrupt" in text:
        return text, False

    text = replace_once(
        text,
        "import time\n\nfrom http.server import",
        "import secrets\nimport time\n\nfrom http.server import",
        "pico_mcp.py: import secrets",
    )

    text = replace_once(
        text,
        '"description": "MicroPython code to execute"\n            }',
        TIMEOUT_PROP,
        "pico_mcp.py: parameter timeout",
    )

    text = replace_once(
        text,
        'TOOLS.extend([\n    {\n        "name": "fs_list",',
        "TOOLS.extend([\n" + INTERRUPT_TOOL + '    {\n        "name": "fs_list",',
        "pico_mcp.py: tool pico_interrupt",
    )

    for label in ("def execute_pico(code):", "def execute_tool(name, args):"):
        if text.count(label) != 1:
            raise SystemExit("Patch gagal: pico_mcp.py: %s tidak ditemukan 1x" % label)

    start = text.index("def execute_pico(code):")
    end = text.index("def execute_tool(name, args):")
    if start > end:
        raise SystemExit("Patch gagal: pico_mcp.py: urutan fungsi tidak sesuai")
    text = text[:start] + PICO_NEW + text[end:]

    text = replace_once(
        text,
        '            return execute_pico(args.get("code"))\n',
        '            return execute_pico(args.get("code"), args.get("timeout"))\n'
        "\n"
        '        elif name == "pico_interrupt":\n'
        '            return execute_interrupt(args.get("reset", False))\n',
        "pico_mcp.py: dispatch execute_tool",
    )

    pattern = re.compile(r'and not output\.startswith\("Exit code: 0"\)')
    text, count = pattern.subn('and not output.startswith("Exit code: 0\\n")', text)
    if count != 2:
        raise SystemExit(
            "Patch gagal: pico_mcp.py: pengecekan is_error ditemukan %d kali (harus 2)"
            % count
        )

    return text, True


# ----------------------------------------------------------------- main


def main():
    dry_run = "--dry-run" in sys.argv[1:]

    jobs = [(USB_C, patch_usb), (MCP_PY, patch_mcp)]
    results = []

    for path, patcher in jobs:
        if not path.is_file():
            raise SystemExit("File tidak ditemukan: %s" % path)
        original = path.read_text(encoding="utf-8")
        patched, changed = patcher(original)
        results.append((path, patched, changed))

    for path, patched, changed in results:
        state = "akan diubah" if changed else "sudah dipatch, dilewati"
        print("%-14s %s" % (path.name, state))

    if dry_run:
        print("Dry-run selesai, tidak ada file yang diubah.")
        return

    for path, patched, changed in results:
        if not changed:
            continue
        backup = path.with_name(path.name + ".bak")
        if not backup.exists():
            shutil.copy2(path, backup)
        path.write_text(patched, encoding="utf-8")
        print("Ditulis: %s (cadangan: %s)" % (path.name, backup.name))

    print("Selesai. Jalankan make, lalu restart pico_mcp.py.")


if __name__ == "__main__":
    main()
