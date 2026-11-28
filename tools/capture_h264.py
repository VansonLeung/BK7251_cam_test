#!/usr/bin/env python3
"""Record a short hardware H.264 clip over USB, without changing Mac Wi-Fi."""
import argparse,base64,re,time
from pathlib import Path
import serial
from serial.tools import list_ports
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--port');p.add_argument('--frames',type=int,default=12)
p.add_argument('--output',type=Path,default=Path('artifacts/camera.h264'))
p.add_argument('--rtp-loopback',action='store_true',help='Receive four frames through the board RTSP/RTP stack before USB export')
a=p.parse_args()
if a.rtp_loopback:a.frames=4
if not 2<=a.frames<=100:p.error('--frames must be 2..100')
if not a.port:
    ports=[x.device for x in list_ports.comports() if (x.vid,x.pid)==(0x1a86,0x7523)]
    if len(ports)!=1:p.error('Specify --port; expected exactly one CH340 board')
    a.port=ports[0]
a.output.parent.mkdir(parents=True,exist_ok=True)
s=serial.Serial(port=None,baudrate=115200,timeout=.1);s.port=a.port;s.dtr=s.rts=False;s.open()
raw=bytearray()
serial_log=a.output.with_suffix('.serial.log').open('wb')
try:
    print('Requesting H.264 clip; keep camera settings unchanged until export finishes.',flush=True)
    command='ap_cmd cam_rtp_test' if a.rtp_loopback else 'ap_cmd cam_clip %d'%a.frames
    tag=b'Q' if a.rtp_loopback else b'V'
    s.write(('\r\n'+command+'\r\n').encode())
    deadline=time.monotonic()+180
    announced=False
    while time.monotonic()<deadline:
        chunk=s.read(4096);raw.extend(chunk);serial_log.write(chunk);serial_log.flush()
        if (error:=re.search(tag+rb'ERROR ([^\r\n]+)',raw)):
            raise RuntimeError('Camera rejected clip: '+error[1].decode())
        if not announced and (m:=re.search(tag+rb'BEGIN (\d+) (\d+)',raw)):
            print('Receiving %s frames, %s bytes over USB...' % tuple(x.decode() for x in m.groups()),flush=True);announced=True
        if re.search(tag+rb'END \d+',raw):break
    begin=re.search(tag+rb'BEGIN (\d+) (\d+)',raw);end=re.search(tag+rb'END (\d+)',raw)
    if not begin or not end:raise RuntimeError('No complete clip; ensure H.264 mode is active')
    frames,length=map(int,begin.groups())
    if frames!=a.frames or length!=int(end[1]):raise RuntimeError('Incomplete clip or clip memory limit reached')
    parts={int(m[1]):base64.b64decode(m[2],validate=True) for m in re.finditer(tag+rb'64 (\d+) ([A-Za-z0-9+/=]+)',raw)}
    data=b''.join(parts[i] for i in range(0,length,48))
    if len(data)!=length or not data.startswith((b'\0\0\0\1',b'\0\0\1')):raise RuntimeError('Invalid Annex-B transfer')
    a.output.write_bytes(data)
    print(f'Saved {frames} hardware H.264 frames, {length} bytes: {a.output}')
finally:
    s.close();serial_log.close()
