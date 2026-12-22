#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Save Repeater Analyzer USB measurements to CSV on Linux or macOS."""

import argparse
import contextlib
import csv
from datetime import datetime, timezone
import fcntl
import os
from pathlib import Path
import select
import sys
import termios
import time
import tty


PROMPT = b"ch> "
HEADER = b"timestamp,session,frequency_hz,"
CLOSED = b"error Open Receive > Repeater first"
BINS = [f"spectrum_{i:02d}_db" for i in range(1, 81)]


class LinkLost(RuntimeError):
    def __init__(self, cause, saved):
        super().__init__(str(cause))
        self.saved = saved


def find_port():
    ports = list(Path("/dev/serial/by-id").glob("usb-*PortaPack*Mayhem*-if*"))
    if len(ports) != 1:
        raise RuntimeError("Select the Mayhem USB device with --port, for example /dev/ttyACM0")
    return ports[0]


class Shell:
    def __init__(self, fd):
        self.fd = fd
        self.pending = bytearray()

    def send(self, data):
        while data:
            if not select.select([], [self.fd], [], 3)[1]:
                raise TimeoutError("Mayhem USB write timed out")
            sent = os.write(self.fd, data)
            if not sent:
                raise ConnectionError("PortaRF disconnected")
            data = data[sent:]

    def read_until(self, marker, timeout=5):
        deadline = time.monotonic() + timeout
        while True:
            end = self.pending.find(marker)
            if end >= 0:
                data = bytes(self.pending[:end])
                del self.pending[:end + len(marker)]
                return data
            if len(self.pending) > 16384:
                raise RuntimeError("Unexpected data on the Mayhem serial port")
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([self.fd], [], [], remaining)[0]:
                raise TimeoutError("No complete USB response. Check Mayhem mode and the Repeater app")
            chunk = os.read(self.fd, 4096)
            if not chunk:
                raise ConnectionError("PortaRF disconnected")
            self.pending.extend(chunk)

    def start(self, launch):
        # CR also stops a stream left behind by a previous interrupted capture.
        self.send(b"\r")
        self.read_until(PROMPT)
        self.send(b"info\r")
        if b"Mayhem Version:" not in self.read_until(PROMPT):
            raise RuntimeError("Expected the Mayhem USB shell")
        while True:
            self.send(b"rptlog\r")
            if self.read_until(b"\r\n") != b"rptlog":
                raise RuntimeError("Unexpected shell echo. Close other serial clients and retry")
            line = self.read_until(b"\r\n")
            if line.startswith(HEADER):
                return line
            if line == CLOSED and launch:
                self.read_until(PROMPT)
                self.send(b"appstart repeater\r")
                if not self.read_until(PROMPT).endswith(b"ok\r\n"):
                    raise RuntimeError("Could not launch Repeater")
                launch = False
                continue
            if line == CLOSED:
                raise RuntimeError("Open Receive > Repeater or pass --start")
            if line == b"rptlog ?":
                raise RuntimeError("Firmware lacks rptlog. Install rpt-dev7 or a compatible build")
            raise RuntimeError(f"Unexpected reply to rptlog: {line[:100]!r}")

    def stop(self):
        # A carriage return is safe both in streaming mode and at an idle prompt.
        self.send(b"\r")
        self.read_until(PROMPT, timeout=2)


@contextlib.contextmanager
def open_shell(port):
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        old = termios.tcgetattr(fd)
        try:
            tty.setraw(fd)
            settings = termios.tcgetattr(fd)
            settings[4] = settings[5] = termios.B115200
            termios.tcsetattr(fd, termios.TCSANOW, settings)
            time.sleep(0.15)
            termios.tcflush(fd, termios.TCIFLUSH)
            yield Shell(fd)
        finally:
            with contextlib.suppress(termios.error, OSError):
                termios.tcsetattr(fd, termios.TCSANOW, old)
    finally:
        os.close(fd)


def capture(shell, output, launch=False, count=None):
    if output.exists():
        raise FileExistsError(f"File already exists: {output}")
    saved = 0
    previous = None
    streaming = False
    try:
        try:
            raw = shell.start(launch)
        except OSError as exc:
            raise LinkLost(exc, 0) from exc
        streaming = True
        names = raw.decode("ascii").split(",")
        if (len(names) != 136 or len(set(names)) != 136 or names[-80:] != BINS
                or "report_id" not in names or "status" not in names):
            raise RuntimeError("Incomplete or unsupported rptlog CSV header")
        seq = names.index("report_id")
        with output.open("x", encoding="utf-8", newline="") as out:
            writer = csv.writer(out)
            writer.writerow(names + ["received_utc"])
            out.flush()
            print(f"Saving to {output}. Press Ctrl+C to stop.", file=sys.stderr, flush=True)
            while count is None or saved < count:
                try:
                    line = shell.read_until(b"\r\n")
                except OSError as exc:
                    # Preserve completed rows. Never retry a disk write error
                    # or combine a truncated line with a new connection.
                    raise LinkLost(exc, saved) from exc
                if line == b"ok":
                    streaming = False
                    shell.read_until(PROMPT)
                    print("Repeater closed the stream.", file=sys.stderr)
                    break
                values = line.decode("ascii").split(",")
                if len(values) != len(names) or not values[seq].isdigit() or not values[0].isdigit():
                    raise RuntimeError(f"Malformed USB row after {saved} complete reports")
                current = int(values[seq])
                if previous is not None and current != (previous + 1) % (1 << 32):
                    print(f"Report ID gap from {previous} to {current}", file=sys.stderr)
                previous = current
                received = datetime.now(timezone.utc).isoformat(timespec="milliseconds")
                writer.writerow(values + [received])
                out.flush()
                saved += 1
    except KeyboardInterrupt:
        print(file=sys.stderr)
    finally:
        if streaming:
            with contextlib.suppress(OSError, RuntimeError):
                shell.stop()
        if saved:
            print(f"Saved {saved} reports to {output}", file=sys.stderr)
    return saved


def record(args):
    port = args.port or find_port()
    output = args.output
    part = 1
    saved = 0
    reconnecting = False
    while True:
        try:
            with open_shell(port) as shell:
                reconnecting = False
                remaining = None if args.count is None else args.count - saved
                return saved + capture(shell, output, args.start, remaining)
        except LinkLost as exc:
            if not args.reconnect:
                raise
            saved += exc.saved
            if output.exists():
                part += 1
                output = args.output.with_name(f"{args.output.stem}-{part:03d}{args.output.suffix}")
            print(f"{exc}. Waiting for {port} with read/write access. Ctrl+C stops retries.",
                  file=sys.stderr, flush=True)
            reconnecting = True
        except (FileNotFoundError, PermissionError):
            if not reconnecting:
                raise
        time.sleep(2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=Path, help="Mayhem USB serial device (auto-detected on Linux)")
    parser.add_argument("--start", action="store_true", help="open Repeater if it is not already running")
    parser.add_argument("--reconnect", action="store_true", help="retry a lost USB link in a new numbered file")
    parser.add_argument("--count", type=int, help="stop after this many complete reports")
    parser.add_argument("-o", "--output", type=Path, default=Path(time.strftime("repeater-%Y%m%d-%H%M%S.csv")),
                        help="new CSV file (default: time-stamped name in current directory)")
    args = parser.parse_args()
    if args.count is not None and args.count < 1:
        parser.error("--count must be positive")
    try:
        saved = record(args)
        return 0 if saved and (args.count is None or saved == args.count) else 1
    except KeyboardInterrupt:
        return 130
    except (OSError, RuntimeError, ValueError, termios.error) as exc:
        print(f"Capture failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
