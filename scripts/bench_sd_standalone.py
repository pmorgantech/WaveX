#!/usr/bin/env python3
"""Run the SRAM-only SD diagnostic; stop the normal serial loggers first."""

import argparse
import fcntl
import os
import select
import sys
import termios
import time

from serial_ports import DAISY_CDC, find_tty


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--timeout", type=float, default=1200)
    args = parser.parse_args()
    port = None
    enumeration_deadline = time.monotonic() + 10
    while not port and time.monotonic() < enumeration_deadline:
        port = find_tty(*DAISY_CDC)
        if not port:
            time.sleep(0.1)
    if not port:
        parser.error("Daisy USB absent; load the SD diagnostic first")
    print(f"PORT {port}", flush=True)
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        # Exclusivity rejects another reader opening this tty during the run.
        fcntl.ioctl(fd, termios.TIOCEXCL)
        attr = termios.tcgetattr(fd)
        attr[0] = attr[1] = attr[3] = 0
        attr[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        attr[4] = attr[5] = termios.B115200
        attr[6][termios.VMIN] = 0
        attr[6][termios.VTIME] = 0
        termios.tcsetattr(fd, termios.TCSANOW, attr)
        termios.tcflush(fd, termios.TCIFLUSH)
        os.write(fd, b"r\n")
        deadline = time.monotonic() + args.timeout
        pending = b""
        identified = False
        while time.monotonic() < deadline:
            if not select.select([fd], [], [], 1)[0]:
                continue
            data = os.read(fd, 4096)
            if not data:
                raise RuntimeError("Daisy USB console disconnected")
            pending += data
            while b"\n" in pending:
                raw, pending = pending.split(b"\n", 1)
                line = raw.decode(errors="replace").strip()
                print(line, flush=True)
                identified |= line.startswith("SD-STANDALONE v1 ")
                if line.startswith("DONE ") and identified:
                    return 0 if "passed=1 " in line else 1
                startup_failures = ("FAIL phase=mount", "FAIL phase=interface")
                if line.startswith(startup_failures):
                    return 1
            if len(pending) > 4096:
                raise RuntimeError("Unexpected output; wrong firmware?")
        raise TimeoutError("No completion; reload the diagnostic to retry")
    finally:
        os.close(fd)


if __name__ == "__main__":
    sys.exit(main())
