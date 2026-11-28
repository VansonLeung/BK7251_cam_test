#!/usr/bin/env python3
"""Exercise the firmware's C HTTP implementation with synthetic camera frames."""
import http.client
import json
import os
from pathlib import Path
import socket
import subprocess
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
PORT = 18080


class HTTPTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        binary = ROOT / 'artifacts/host-http-test'
        binary.parent.mkdir(exist_ok=True)
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pthread',
                        '-DIPCAM_HOST_TEST', f'-DIPCAM_HTTP_PORT={PORT}',
                        '-I' + str(ROOT/'tests'), '-I' + str(ROOT/'projects/ipcam/ap'),
                        str(ROOT/'projects/ipcam/ap/http_server.c'),
                        str(ROOT/'tests/host_server.c'), str(ROOT/'projects/ipcam/ap/config_values.c'), '-o', str(binary)], check=True)
        cls.binary = binary
        cls.start_server()

    @classmethod
    def start_server(cls, no_frames=False, h264=False):
        env = dict(os.environ)
        if h264:
            env['IPCAM_TEST_H264'] = '1'
        if no_frames:
            env['IPCAM_TEST_NO_FRAMES'] = '1'
        cls.proc = subprocess.Popen([str(cls.binary)], env=env)
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            try:
                with socket.create_connection(('127.0.0.1', PORT), timeout=.1):
                    pass
                time.sleep(.05)
                return
            except OSError:
                time.sleep(.05)
        raise RuntimeError('Host HTTP server did not start')

    @classmethod
    def tearDownClass(cls):
        cls.proc.terminate()
        cls.proc.wait(timeout=5)

    def request(self, path, method='GET'):
        conn = http.client.HTTPConnection('127.0.0.1', PORT, timeout=8)
        conn.request(method, path)
        response = conn.getresponse()
        body = response.read()
        result = response.status, dict(response.getheaders()), body
        conn.close()
        return result

    def test_page_status_and_routes(self):
        status, headers, body = self.request('/')
        self.assertEqual(status, 200)
        self.assertEqual(len(body), int(headers['Content-Length']))
        self.assertIn(b'/stream', body)
        self.assertEqual(json.loads(self.request('/status')[2])['camera_error'], 0)
        self.assertEqual(self.request('/missing')[0], 404)
        self.assertEqual(self.request('/', 'POST')[0], 405)

    def test_snapshot(self):
        status, headers, data = self.request('/snapshot.jpg?t=1')
        self.assertEqual(status, 200)
        self.assertEqual(headers['Content-Type'], 'image/jpeg')
        self.assertEqual(len(data), int(headers['Content-Length']))
        self.assertEqual(data[:2], b'\xff\xd8')
        self.assertEqual(data[-2:], b'\xff\xd9')

    def test_connection_limit_recovers(self):
        held = []
        try:
            for _ in range(3):
                conn = http.client.HTTPConnection('127.0.0.1', PORT, timeout=5)
                conn.request('GET', '/stream')
                response = conn.getresponse()
                self.assertEqual(response.status, 200)
                held.append((conn, response))
            self.assertEqual(self.request('/status')[0], 503)
        finally:
            for conn, response in held:
                response.close()
                conn.close()
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            if self.request('/status')[0] == 200:
                break
            time.sleep(.1)
        else:
            self.fail('Client slots were not released after disconnection')

    def test_fragmented_request(self):
        with socket.create_connection(('127.0.0.1', PORT), timeout=3) as s:
            s.sendall(b'GET /sta')
            time.sleep(.05)
            s.sendall(b'tus HTTP/1.1\r\nHost: localhost\r\n\r\n')
            response = http.client.HTTPResponse(s)
            response.begin()
            self.assertEqual(response.status, 200)
            self.assertEqual(json.loads(response.read())['camera_error'], 0)

    def test_multipart_and_concurrent_status(self):
        conn = http.client.HTTPConnection('127.0.0.1', PORT, timeout=5)
        try:
            conn.request('GET', '/stream')
            response = conn.getresponse()
            self.assertEqual(response.status, 200)
            self.assertIn('boundary=bkframe', response.getheader('Content-Type'))
            for _ in range(3):
                self.assertEqual(response.readline(), b'--bkframe\r\n')
                self.assertEqual(response.readline(), b'Content-Type: image/jpeg\r\n')
                size = int(response.readline().split(b':')[1])
                self.assertEqual(response.readline(), b'\r\n')
                data = response.read(size)
                self.assertEqual(len(data), size)
                self.assertEqual(data[-2:], b'\xff\xd9')
                self.assertEqual(response.read(2), b'\r\n')
            self.assertEqual(self.request('/status')[0], 200)
        finally:
            conn.close()

    def test_stream_has_no_old_twenty_fps_cap(self):
        c=http.client.HTTPConnection('127.0.0.1',PORT,timeout=3)
        try:
            c.request('GET','/stream');r=c.getresponse()
            started=time.monotonic()
            for _ in range(30):
                self.assertEqual(r.readline(),b'--bkframe\r\n')
                self.assertEqual(r.readline(),b'Content-Type: image/jpeg\r\n')
                size=int(r.readline().split(b':')[1])
                self.assertEqual(r.readline(),b'\r\n')
                self.assertEqual(len(r.read(size)),size)
                self.assertEqual(r.read(2),b'\r\n')
            # The synthetic source runs at 60 FPS. The previous 50 ms sleep
            # requires at least 1.45 seconds for these frames.
            self.assertLess(time.monotonic()-started,1.2)
        finally:c.close()

    def test_settings_validation_and_player(self):
        for query in ['codec=mjpeg&fps=0','codec=mjpeg&fps=24','codec=h264&fps=31',
                      'codec=invalid&fps=25','codec=h264&fps=25extra','codec=h264&fps=25&x=1']:
            c=http.client.HTTPConnection('127.0.0.1',PORT,timeout=3)
            c.request('POST','/config?'+query)
            self.assertEqual(c.getresponse().status,400,query)
            c.close()
        for codec in ('mjpeg','h264'):
            for fps in (10,15,20,25,30):
                c=http.client.HTTPConnection('127.0.0.1',PORT,timeout=3)
                c.request('POST',f'/config?codec={codec}&fps={fps}')
                r=c.getresponse()
                self.assertEqual(r.status,202)
                self.assertTrue(json.loads(r.read())['saved'])
                c.close()
        c=http.client.HTTPConnection('127.0.0.1',PORT,timeout=3)
        c.request('GET','/player.js');r=c.getresponse()
        self.assertEqual(r.status,200)
        self.assertIn(b'AvcMux',r.read());c.close()

    def test_y_h264_transport_and_codec_conflicts(self):
        self.proc.terminate();self.proc.wait(timeout=5)
        self.start_server(h264=True)
        try:
            for path in ('/snapshot.jpg','/stream'):
                c=http.client.HTTPConnection('127.0.0.1',PORT,timeout=3)
                c.request('GET',path);self.assertEqual(c.getresponse().status,409);c.close()
            for path in ('/stream.h264','/stream.avc'):
                c=http.client.HTTPConnection('127.0.0.1',PORT,timeout=3)
                c.request('GET',path);r=c.getresponse();self.assertEqual(r.status,200)
                if path.endswith('.avc'):
                    import struct
                    size,timestamp,key=struct.unpack('!III',r.read(12))
                    self.assertEqual(size,7);self.assertTrue(timestamp);self.assertEqual(key,1)
                self.assertEqual(r.read(7),bytes([0,0,0,1,0x65,0x42,0x80]))
                c.close()
        finally:
            self.proc.terminate();self.proc.wait(timeout=5);self.start_server()

    def test_z_no_camera_returns_503_and_status_survives(self):
        self.proc.terminate()
        self.proc.wait(timeout=5)
        self.start_server(no_frames=True)
        self.assertEqual(self.request('/snapshot.jpg')[0], 503)
        self.assertEqual(json.loads(self.request('/status')[2])['camera_error'], -1)


if __name__ == '__main__':
    unittest.main(verbosity=2)
