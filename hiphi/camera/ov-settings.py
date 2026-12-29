#!/usr/bin/env python3
"""ov-settings.py ov50a|ov60a SENSORMODULE.bin OUT.bin
Takes the register settings of a camera out of the phone's own files,
com.qti.sensormodule.mot_hiphi_ov50a_sunny.bin (main) or ..._ov60a_qtech.bin
(selfie) in vendor/lib64/camera, in the form the ov50a driver loads.
The result is Motorola's data: do not publish it."""
import struct
import sys
from camx import Bin

b = Bin(sys.argv[2])
tables = {i: b.regs(i) for i, (n, o, z) in b.e.items() if n == 'regSetting' and z >= 4000}
init = max(tables.values(), key=len)
# The binned mode with 30 pictures a second and its frame length
want = {'ov50a': {(4096, 3072): 6408}, 'ov60a': {(4576, 3296): 3404}}[sys.argv[1]]
modes = []
for regs in tables.values():
    if regs is init:
        continue
    r = {a: v for a, v, *_ in regs}
    word = lambda a: r[a] << 8 | r[a + 1]
    size = word(0x3808), word(0x380a)
    if want.get(size) == word(0x380e):
        modes.append((*size, word(0x380c), word(0x380e), regs))
assert len(modes) == 1 and init[0][0] == 0x103
for regs in (init, modes[0][4]):
    for addr, value, kind, width, op, delay, values in regs:
        assert (kind, width, op, delay) == (2, 1, 0, 0) and value < 256 and len(values) == 1
        assert addr != 0x100, 'the driver starts the stream'
out = sys.argv[1].upper().encode() + b'-1\0' + struct.pack('<2H', len(init), len(modes))
out += b''.join(struct.pack('<5H', *m[:4], len(m[4])) for m in modes)
out += b''.join(struct.pack('<HB', a, v) for regs in [init] + [m[4] for m in modes] for a, v, *_ in regs)
open(sys.argv[3], 'wb').write(out)
print(len(init), 'init registers;', [(*m[:4], len(m[4])) for m in modes], len(out), 'bytes')
