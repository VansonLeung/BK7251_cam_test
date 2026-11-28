#!/usr/bin/env python3
"""Validate SPS changes against real hardware data and a strict decoder."""
import ctypes as C
from pathlib import Path
import re
import subprocess
import unittest

ROOT=Path(__file__).resolve().parents[1]
ART=ROOT/'artifacts'
AP=ROOT/'projects/ipcam/ap'

class LowDelayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        ART.mkdir(exist_ok=True)
        lib=ART/'h264-low-delay-test.dylib'
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-shared','-fPIC',
                        str(AP/'h264_low_delay.c'),'-o',str(lib)],check=True)
        cls.lib=C.CDLL(str(lib));cls.rewrite=cls.lib.ipcam_h264_low_delay
        cls.rewrite.argtypes=[C.c_void_p,C.POINTER(C.c_uint32),C.c_size_t]
        cls.original=ROOT/'tests/fixtures/fpv-board-rtp-verified.h264'
        cls.fixture=cls.original.read_bytes()

    def patch(self,data,capacity=None):
        capacity=capacity if capacity is not None else len(data)+1024
        b=C.create_string_buffer(data,max(len(data)+1,capacity))
        size=C.c_uint32(len(data));result=self.rewrite(b,C.byref(size),capacity)
        self.assertLessEqual(size.value,capacity)
        return result,b.raw[:size.value]

    def test_zero_reorder_signalling_and_identical_decoded_pixels(self):
        count,patched=self.patch(self.fixture);self.assertGreater(count,0)
        target=ART/'fpv-low-delay-patched.h264';target.write_bytes(patched)
        original=self.original
        args=['ffmpeg','-hide_banner','-loglevel','error','-xerror','-f','h264','-i']
        before=subprocess.check_output(args+[str(original),'-f','framemd5','-'])
        after=subprocess.check_output(args+[str(target),'-f','framemd5','-'])
        self.assertEqual(before,after,'Decoded pictures or timing changed')
        trace=subprocess.run(['ffmpeg','-hide_banner','-loglevel','info','-f','h264',
            '-i',str(target),'-c:v','copy','-bsf:v','trace_headers','-f','null','-'],
            capture_output=True,text=True,check=True).stderr
        self.assertRegex(trace,r'bitstream_restriction_flag\s+1 = 1')
        self.assertRegex(trace,r'max_num_reorder_frames\s+1 = 0')
        self.assertRegex(trace,r'max_dec_frame_buffering\s+010 = 1')
        self.assertRegex(trace,r'motion_vectors_over_pic_boundaries_flag\s+1 = 1')
        (ART/'fpv-low-delay-patched-headers.log').write_text(trace)
        # All PPS and compressed slice NALs must be byte-identical.
        split=lambda b:[n for n in re.split(b'\x00\x00\x00?\x01',b) if n and n[0]&31!=7]
        self.assertEqual(split(self.fixture),split(patched))

    def test_idempotent_and_multiple_sps(self):
        _,patched=self.patch(self.fixture)
        _,twice=self.patch(patched);self.assertEqual(patched,twice)
        count,multiple=self.patch(self.fixture*2)
        self.assertEqual(count,2);self.assertEqual(multiple,patched*2)

    def test_reject_truncated_or_unsupported_sps_without_overrun(self):
        nal=next(n for n in re.split(b'\x00\x00\x00?\x01',self.fixture) if n and n[0]&31==7)
        for length in range(1,len(nal)):
            data=b'\0\0\0\1'+nal[:length]
            result,after=self.patch(data)
            self.assertEqual(result,-1);self.assertEqual(after,data)
        unsupported=b'\0\0\0\1'+nal[:1]+b'\x64'+nal[2:]
        result,after=self.patch(unsupported)
        self.assertEqual(result,-1);self.assertEqual(after,unsupported)
        result,after=self.patch(self.fixture,capacity=len(self.fixture))
        self.assertEqual(result,-1);self.assertEqual(after,self.fixture)

if __name__=='__main__':unittest.main(verbosity=2)
