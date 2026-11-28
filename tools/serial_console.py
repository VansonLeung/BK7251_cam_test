#!/usr/bin/env python3
"""Bounded serial capture, with optional RTS reset; never writes flash."""
import argparse
from pathlib import Path
import sys
import time
import serial
from serial.tools import list_ports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--list', action='store_true')
    parser.add_argument('--port', default='/dev/cu.usbserial-110')
    parser.add_argument('--baud', type=int, default=115200)
    parser.add_argument('--seconds', type=float, default=30)
    parser.add_argument('--command', help='Optional CLI command, followed by CRLF')
    parser.add_argument('--reset', action='store_true', help='Pulse RTS for 300 ms after opening the port')
    parser.add_argument('--output', type=Path, default=Path('artifacts/serial.log'))
    args = parser.parse_args()
    if args.list:
        for port in list_ports.comports():
            print(f'{port.device}: {port.description} [{port.hwid}]')
        return
    args.output.parent.mkdir(parents=True, exist_ok=True)
    device = serial.Serial(port=None, baudrate=args.baud, timeout=0.2)
    device.port = args.port
    device.dtr = device.rts = False
    device.open()
    try:
        with args.output.open('ab') as log:
            if args.reset:
                device.rts = True
                time.sleep(.3)
                device.rts = False
            if args.command:
                device.write(('\r\n' + args.command + '\r\n').encode())
            deadline = time.monotonic() + args.seconds
            while time.monotonic() < deadline:
                data = device.read(4096)
                if data:
                    log.write(data)
                    log.flush()
                    sys.stdout.buffer.write(data)
                    sys.stdout.buffer.flush()
    except KeyboardInterrupt:
        pass
    finally:
        device.close()


if __name__ == '__main__':
    main()
