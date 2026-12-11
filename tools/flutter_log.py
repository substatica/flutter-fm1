#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 flutter contributors
"""Read flutter's debug log over the FM-1's USB serial port (fm1.toml usb_console; app/dbg.c).

    python tools/flutter_log.py [--port COM5] [--seconds N] [--cmd stat] [--cmd saved] ...

Opening the port makes the FM-1 send its whole log (the lines since its start, or since the start before when a crash
or the watchdog restarted it), then each line as it comes. Everything read is also written to local/logs/ (git-ignored),
one file a run. --cmd sends a command once the log has come (help, stat, decks, log, saved, save, clear); --seconds
stops after N seconds (default: until Ctrl+C). Typing a command and Enter works too, when run in a terminal.
Needs pyserial. Exit codes: 0 done, 3 no FM-1 found.
"""
import argparse
import datetime
import os
import sys
import threading
import time

import serial
from serial.tools import list_ports

VID, PID = 0x1209, 0x0001                    # felucca-bsp's USB IDs (pid.codes)


def find_port():
    ports = list(list_ports.comports())
    for p in ports:
        if p.vid == VID and p.pid == PID:
            return p.device
    for p in ports:
        if "FLUTTER" in f"{p.description} {p.product or ''} {p.manufacturer or ''}".upper():
            return p.device
    return None


def main():
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port")
    ap.add_argument("--seconds", type=float)
    ap.add_argument("--cmd", action="append", default=[])
    a = ap.parse_args()
    port = a.port or find_port()
    if not port:
        print("flutter_log: no FM-1 serial port (is flutter running, and the USB cable in?)", file=sys.stderr)
        for p in list_ports.comports():
            print(f"  {p.device}: {p.description} vid={p.vid} pid={p.pid}", file=sys.stderr)
        return 3
    logs = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "local", "logs")
    os.makedirs(logs, exist_ok=True)
    path = os.path.normpath(os.path.join(logs, datetime.datetime.now().strftime("flutter-%Y%m%d-%H%M%S.log")))
    s = serial.Serial(port, 115200, timeout=0.1)   # (USB CDC: the rate is not used)
    s.dtr = True
    print(f"flutter_log: {port}, writing {path}", file=sys.stderr)
    end = time.time() + a.seconds if a.seconds else None
    cmds, quiet_since = list(a.cmd), time.time()
    if sys.stdin.isatty():
        def typed():
            for line in sys.stdin:
                s.write(line.strip().encode("ascii", "replace") + b"\n")
        threading.Thread(target=typed, daemon=True).start()
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        try:
            while end is None or time.time() < end:
                b = s.read(4096)
                if b:
                    t = b.decode("ascii", "replace")
                    sys.stdout.write(t)
                    sys.stdout.flush()
                    f.write(t)
                    f.flush()
                    quiet_since = time.time()
                elif cmds and time.time() - quiet_since > 0.5:   # (the log's dump done: the commands)
                    s.write(cmds.pop(0).encode("ascii") + b"\n")
                    quiet_since = time.time()
        except KeyboardInterrupt:
            pass
        except serial.SerialException as e:
            print(f"\nflutter_log: the port went away ({e})", file=sys.stderr)
    s.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
