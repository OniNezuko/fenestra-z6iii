"""Exercise actual portable EL0 packages at the initial service boundary."""
from pathlib import Path
import struct
import sys
import unittest

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_LITTLE_ENDIAN
from unicorn.arm64_const import UC_ARM64_REG_LR, UC_ARM64_REG_X0, UC_ARM64_REG_PC, UC_ARM64_REG_SP

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'host'))
import module_header

CARD = ROOT / 'build/c201-integrated/card/FENESTRA'
CLIENTS = ('compose', 'false_color', 'gyro_gcsv', 'photo_presets', 'r3d_ne', 'raw_quality')


def replay(path, result):
    data = path.read_bytes()
    h = module_header.validate_package(data, module_header.PORTABLE_IDENTITY, capabilities=0x370000)
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_LITTLE_ENDIAN)
    base, api, exchange, stop = 0x100000, 0x8000000, 0x8001000, 0x8002000
    cpu.mem_map(base, (h['image_bytes']+4095) & ~4095)
    cpu.mem_map(api, 0x20000)
    pos = h['header_bytes']
    for _ in range(h['segments']):
        start, offset, size = struct.unpack_from('<3I', data, pos)
        cpu.mem_write(base+start, data[offset:offset+size])
        pos += 24
    for _ in range(h['relocations']):
        at, kind, value = struct.unpack_from('<IIQ', data, pos)
        assert kind == 1
        cpu.mem_write(base+at, struct.pack('<Q', base+value))
        pos += 16

    def invoke(ms):
        cpu.mem_write(api, struct.pack('<IIQQ4IQQII', 1,64,0,0,1,1,1,h['required'],ms,exchange,0,0))
        for reg, value in [(UC_ARM64_REG_X0, api), (UC_ARM64_REG_SP, api+0x20000), (UC_ARM64_REG_LR, stop)]:
            cpu.reg_write(reg, value)
        cpu.emu_start(base+h['entry_offset'], stop, count=100000)
        assert cpu.reg_read(UC_ARM64_REG_PC) == stop
        return cpu.reg_read(UC_ARM64_REG_X0), struct.unpack('<4IQ', cpu.mem_read(exchange, 24))

    rc, request = invoke(10)
    assert rc == 0 and request == (1,22,1,64,1), (rc, request)
    binding = bytes(cpu.mem_read(exchange+48,64)).split(bytes(1))[0].decode()
    cpu.mem_write(exchange+816, struct.pack('<4IQ',1,result,0,0,0 if result else 71))
    rc, second = invoke(50)
    if rc or result != 3:
        return binding, rc, second, None
    assert invoke(100) == (0,request)
    retry = invoke(5100)
    cpu.mem_write(exchange+816, struct.pack('<4IQ',2,0,0,0,71))
    assert invoke(5150) == (0,(3,22,1,0,3))
    return binding, rc, second, retry


@unittest.skipUnless(CARD.is_dir(), "requires built C2.01 card payload")
class HiddenBindingTest(unittest.TestCase):
    def test_gate_denial_waits_then_retries(self):
        for name in CLIENTS:
            with self.subTest(name=name):
                binding, rc, second, retry = replay(CARD / (name+'.wlm'), 3)
                self.assertEqual(rc, 0, binding)
                self.assertEqual(second, (1,22,1,64,1))
                self.assertEqual(retry, (0,(2,22,1,64,1)))

    def test_success_and_integrity_error(self):
        for name in CLIENTS:
            with self.subTest(name=name):
                path = CARD / (name+'.wlm')
                self.assertEqual(replay(path, 0)[1:3], (0,(2,22,1,0,3)))
                self.assertNotEqual(replay(path, 10)[1], 0)
