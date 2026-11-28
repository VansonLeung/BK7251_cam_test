#!/usr/bin/env python3
"""Retrieve one camera JPEG over USB serial without changing the Mac's Wi-Fi."""
import argparse
import base64
from pathlib import Path
import re
import time

import serial
from serial.tools import list_ports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port')
    parser.add_argument('--clock', type=int, choices=(24, 20, 16, 15))
    parser.add_argument('--sync', type=lambda value: int(value, 16))
    parser.add_argument('--wait', type=float, default=3)
    parser.add_argument('--output', type=Path, default=Path('artifacts/camera-captured.jpg'))
    args = parser.parse_args()
    if args.sync is not None and not 0 <= args.sync <= 255:
        parser.error('--sync must be a one-byte hexadecimal value')
    if not args.port:
        ports = [p.device for p in list_ports.comports() if p.vid == 0x1a86 and p.pid == 0x7523]
        if len(ports) != 1:
            parser.error('Specify --port; expected exactly one CH340/CH341 board')
        args.port = ports[0]
    args.output.parent.mkdir(parents=True, exist_ok=True)
    raw = bytearray()
    device = serial.Serial(port=None, baudrate=115200, timeout=.1)
    device.port = args.port
    device.dtr = device.rts = False
    device.open()

    def read_for(seconds, stop_on_end=False):
        start = len(raw)
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            data = device.read(4096)
            raw.extend(data)
            if stop_on_end and re.search(rb'JEND \d+\r?\n', raw[start:]):
                break
        return bytes(raw[start:])

    def command(text, seconds):
        device.write(('\r\nap_cmd ' + text + '\r\n').encode())
        return read_for(seconds)

    try:
        before = command('cam_diag', .7)
        counts = re.findall(rb'Capture totals: frames=(\d+)', before)
        if not counts:
            raise RuntimeError('No diagnostic response; check the installed firmware and serial port')
        baseline = int(counts[-1])
        if args.clock is not None:
            command('cam_clock %d' % args.clock, .5)
        if args.sync is not None:
            command('cam_diag %02x' % args.sync, .5)
        read_for(args.wait)
        command('cam_diag', .5)
        print('Retrieving JPEG over USB serial...', flush=True)
        device.write(b'\r\nap_cmd cam_dump\r\n')
        dump = read_for(55, stop_on_end=True)
        begin = re.search(rb'JBEGIN (\d+) (\d+)', dump)
        if not begin or not re.search(rb'JEND \d+', dump):
            raise RuntimeError('Camera dump did not complete; no frame or a serial transfer error')
        sequence, length = map(int, begin.groups())
        if sequence <= baseline:
            raise RuntimeError('No fresh frame arrived; refusing to save a stale cached image')
        parts = {int(m[1]): base64.b64decode(m[2], validate=True)
                 for m in re.finditer(rb'J64 (\d+) ([A-Za-z0-9+/=]+)', dump)}
        result = bytearray()
        for offset in range(0, length, 48):
            if offset not in parts:
                raise RuntimeError('Missing serial image data at byte %d' % offset)
            result.extend(parts[offset])
        if len(result) != length or result[:2] != b'\xff\xd8' or result[-2:] != b'\xff\xd9':
            raise RuntimeError('JPEG transfer length/markers are invalid')
        args.output.write_bytes(result)
        print('Saved frame %d: %d bytes to %s' % (sequence, length, args.output))
    finally:
        device.close()
        args.output.with_suffix('.serial.log').write_bytes(raw)


if __name__ == '__main__':
    main()
