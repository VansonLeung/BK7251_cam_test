#!/usr/bin/env python3
"""Packet-level tests and real H.264 decoding through the firmware RTSP server."""
import ctypes as C
import os
from pathlib import Path
import re
import socket
import struct
import subprocess
import time
import unittest

ROOT=Path(__file__).resolve().parents[1]
AP=ROOT/'projects/ipcam/ap'
ART=ROOT/'artifacts'
PORT=18554
URI=f'rtsp://127.0.0.1:{PORT}/live'

class Stream(C.Structure):
    _fields_=[('ssrc',C.c_uint32),('timestamp',C.c_uint32),('packets',C.c_uint32),
              ('octets',C.c_uint32),('sequence',C.c_uint16)]

CALLBACK=C.CFUNCTYPE(C.c_int,C.c_void_p,C.POINTER(C.c_uint8),C.c_size_t)

def nals(data):
    return [n for n in re.split(b'\x00\x00\x00?\x01',data) if n]

def frames(data):
    result=[]; current=[]; sliced=False
    for nal in nals(data):
        kind=nal[0]&31
        # This hardware clip has one slice per frame, verified by its decoder.
        if kind in (1,5) and sliced:
            result.append(b''.join(b'\0\0\0\1'+n for n in current))
            current=[]; sliced=False
        if kind in (7,8) and sliced:
            result.append(b''.join(b'\0\0\0\1'+n for n in current))
            current=[]; sliced=False
        current.append(nal)
        sliced|=kind in (1,5)
    if sliced: result.append(b''.join(b'\0\0\0\1'+n for n in current))
    return result

class PacketTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        ART.mkdir(exist_ok=True)
        lib=ART/'rtp-test.dylib'
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-shared','-fPIC',
                        str(AP/'rtp_h264.c'),'-o',str(lib)],check=True)
        cls.lib=C.CDLL(str(lib))
        cls.lib.rtp_h264_send.argtypes=[C.POINTER(Stream),C.c_void_p,C.c_size_t,C.c_uint32,CALLBACK,C.c_void_p]
        cls.lib.rtp_h264_report.argtypes=[C.POINTER(Stream),C.c_uint32,C.c_uint32,C.c_void_p]
        cls.lib.rtp_h264_report.restype=C.c_size_t

    def packetize(self,data,seq=65535,fail_at=-1):
        stream=Stream(ssrc=0x12345678,sequence=seq); packets=[]
        @CALLBACK
        def send(_,p,n):
            if len(packets)==fail_at: return -1
            packets.append(C.string_at(p,n)); return 0
        rc=self.lib.rtp_h264_send(C.byref(stream),data,len(data),0xffffffe0,send,None)
        return rc,stream,packets

    def test_fu_a_roundtrip_marker_sequence_wrap_and_clock(self):
        nal=b'\x65'+bytes(range(1,256))*30
        small=b'\x67\x42\x00\x1f\x80'
        rc,s,packets=self.packetize(b'\0\0\1'+small+b'\0\0\0\1'+nal)
        self.assertEqual(rc,0); self.assertGreater(len(packets),4)
        rebuilt=bytes([(packets[1][12]&0xe0)|(packets[1][13]&31)])
        for i,p in enumerate(packets):
            self.assertLessEqual(len(p),1200)
            self.assertEqual(p[0],0x80); self.assertEqual(p[1]&127,96)
            self.assertEqual(struct.unpack('!H',p[2:4])[0],(65535+i)&65535)
            self.assertEqual(struct.unpack('!I',p[4:8])[0],0xffffffe0)
            self.assertEqual(bool(p[1]&128),i==len(packets)-1)
            if i: rebuilt+=p[14:]
        self.assertEqual(packets[0][12:],small)
        self.assertEqual(rebuilt,nal)
        self.assertTrue(packets[1][13]&128); self.assertTrue(packets[-1][13]&64)
        self.assertEqual(s.packets,len(packets))
        self.assertEqual(s.octets,sum(len(p)-12 for p in packets))

    def test_local_send_failure_stops_immediately(self):
        rc,s,p=self.packetize(b'\0\0\1\x65'+b'x'*8000,fail_at=1)
        self.assertEqual(rc,-1); self.assertEqual(len(p),1)
        self.assertEqual(s.packets,1); self.assertEqual(s.sequence,1)

    def test_invalid_and_trailing_zero(self):
        self.assertEqual(self.packetize(b'invalid')[0],-1)
        self.assertEqual(self.packetize(b'\0\0\1\xe5x')[0],-1)
        self.assertEqual(self.packetize(b'\0\0\1\x7cx')[0],-1)
        self.assertEqual(self.packetize(b'\0\0\1\x65x\0\0')[2][0][12:],b'\x65x')

    def test_rtcp_report_lengths_and_sender_counts(self):
        s=Stream(ssrc=0x12345678,sequence=7,packets=32,octets=5000); out=C.create_string_buffer(56)
        self.assertEqual(self.lib.rtp_h264_report(C.byref(s),1250,90000,out),56)
        b=out.raw
        self.assertEqual(b[:4],b'\x80\xc8\0\x06')
        self.assertEqual(struct.unpack('!6I',b[4:28]),(s.ssrc,1,0x40000000,90000,32,5000))
        self.assertEqual(b[28:32],b'\x81\xca\0\x06')
        self.assertEqual(b[38:53],b'bk7258@camera-1')

class RTSPTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        fixture=frames((ROOT/'tests/fixtures/h264-release-clip.h264').read_bytes())
        assert len(fixture)==4
        cls.fixture=ART/'rtsp-clip-frames.bin'
        cls.fixture.write_bytes(b''.join(struct.pack('!I',len(f))+f for f in fixture))
        cls.binary=ART/'host-rtsp-test'
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-pthread',
            '-DIPCAM_HOST_TEST',f'-DIPCAM_RTSP_PORT={PORT}','-DIPCAM_RTP_PORT=15004',
            '-I'+str(ROOT/'tests'),'-I'+str(AP),str(AP/'rtsp_server.c'),str(AP/'rtp_h264.c'),
            str(AP/'rtp_send_budget.c'),str(ROOT/'tests/host_rtsp.c'),'-o',str(cls.binary)],check=True)

    def setUp(self):
        self.proc=subprocess.Popen([str(self.binary),str(self.fixture)])
        for _ in range(100):
            try:
                self.sock=socket.create_connection(('127.0.0.1',PORT),.1); break
            except OSError: time.sleep(.02)
        else: self.fail('Server did not start')
        self.sock.settimeout(2); self.pending=b''; self.cseq=0

    def tearDown(self):
        self.sock.close(); self.proc.terminate(); self.proc.wait(timeout=3)

    def request(self,method,path=URI,headers='',fragment=False):
        self.cseq+=1
        data=f'{method} {path} RTSP/1.0\r\nCSeq: {self.cseq}\r\n{headers}\r\n'.encode()
        if fragment:
            self.sock.sendall(data[:8]); time.sleep(.01); self.sock.sendall(data[8:])
        else: self.sock.sendall(data)
        while b'\r\n\r\n' not in self.pending: self.pending+=self.sock.recv(4096)
        head,self.pending=self.pending.split(b'\r\n\r\n',1)
        lines=head.decode().split('\r\n'); status=int(lines[0].split()[1])
        h=dict(line.split(': ',1) for line in lines[1:])
        length=int(h['Content-Length'])
        while len(self.pending)<length: self.pending+=self.sock.recv(4096)
        body,self.pending=self.pending[:length],self.pending[length:]
        self.assertEqual(h['CSeq'],str(self.cseq))
        return status,h,body

    def setup_udp(self):
        for port in range(21000,22000,2):
            a=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
            b=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
            try: a.bind(('127.0.0.1',port)); b.bind(('127.0.0.1',port+1)); break
            except OSError: a.close(); b.close()
        self.addCleanup(a.close); self.addCleanup(b.close); a.settimeout(2); b.settimeout(2)
        status,h,_=self.request('SETUP',URI+'/trackID=0',f'Transport: RTP/AVP;unicast;client_port={port}-{port+1}\r\n')
        self.assertEqual(status,200)
        return a,b,h['Session'].split(';')[0],h

    def test_rtsp_transport_session_fragmentation_teardown(self):
        self.assertEqual(self.request('OPTIONS',fragment=True)[0],200)
        status,_,sdp=self.request('DESCRIBE'); self.assertEqual(status,200)
        self.assertIn(b'H264/90000',sdp); self.assertIn(b'packetization-mode=1',sdp)
        self.assertEqual(self.request('DESCRIBE',URI+'/missing')[0],404)
        self.assertEqual(self.request('SETUP',URI+'/trackID=0','Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n')[0],461)
        self.assertEqual(self.request('SETUP',URI+'/trackID=0','Transport: RTP/AVP;unicast;client_port=21000-21001;destination=1.2.3.4\r\n')[0],461)
        a,b,session,h=self.setup_udp()
        self.assertIn('server_port=15004-15005',h['Transport'])
        self.assertEqual(self.request('PLAY',headers='Session: wrong\r\n')[0],454)
        self.assertEqual(self.request('PLAY',headers=f'Session: {session}\r\n')[0],200)
        packet,source=a.recvfrom(1500)
        self.assertEqual(source[1],15004); self.assertEqual(packet[0],0x80)
        report,_=b.recvfrom(1500); self.assertEqual(report[1],200)
        self.assertEqual(self.request('GET_PARAMETER',headers=f'Session: {session}\r\n')[0],200)
        self.assertEqual(self.request('TEARDOWN',headers=f'Session: {session}\r\n')[0],200)

    def test_real_h264_ffmpeg_udp_decode(self):
        self.sock.close(); time.sleep(.05)
        clip=ART/'rtsp-host-decoded.mp4'
        result=subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-xerror',
            '-rtsp_transport','udp','-max_delay','0','-reorder_queue_size','0',
            '-i',URI,'-frames:v','12','-an','-c:v','libx264','-y',str(clip)],
            capture_output=True,text=True,timeout=15)
        self.assertEqual(result.returncode,0,result.stderr)
        probe=subprocess.check_output(['ffprobe','-v','error','-select_streams','v:0',
            '-count_frames','-show_entries','stream=width,height,nb_read_frames','-of','csv=p=0',str(clip)],text=True)
        self.assertEqual(probe.strip(),'640,480,12')

if __name__=='__main__': unittest.main(verbosity=2)
