#!/usr/bin/env python3
"""Turn an Android sparse image on stdin into a raw disk image.

Usage: unsparse.py OUTPUT SHA256 [SIZE_GIB]
Checks the input against SHA256 while reading and leaves runs of zeros as
holes. SIZE_GIB makes the result larger than the image."""
import hashlib
import os
import struct
import sys

out, want = sys.argv[1], sys.argv[2]
size = int(sys.argv[3]) << 30 if len(sys.argv) > 3 else 0
src, digest, done = sys.stdin.buffer, hashlib.sha256(), 0


def read(n):
    global done
    d = src.read(n)
    if len(d) != n:
        sys.exit('\nthe download stopped early')
    digest.update(d)
    done += n
    return d


h = struct.unpack('<IHHHHIIII', read(28))
if h[0] != 0xED26FF3A or h[3] != 28 or h[4] != 12:
    sys.exit('this is not an Android sparse image')
block, blocks, chunks = h[5], h[6], h[7]
zero, pos, shown = bytes(1 << 20), 0, 0
with open(out, 'wb') as f:
    for _ in range(chunks):
        kind, _, n, total = struct.unpack('<HHII', read(12))
        length = n * block
        if kind == 0xCAC1:
            left, at = length, pos
            while left:
                d = read(min(left, 1 << 20))
                if d != zero[:len(d)]:
                    f.seek(at)
                    f.write(d)
                at += len(d)
                left -= len(d)
                if done - shown > 100 << 20:
                    shown = done
                    print(f'\r{done >> 20} MB', end='', file=sys.stderr, flush=True)
        elif kind == 0xCAC2:
            v = read(4)
            if v != b'\0\0\0\0':
                f.seek(pos)
                for _ in range(n):
                    f.write(v * (block // 4))
        elif kind == 0xCAC4:
            read(4)
        elif kind != 0xCAC3:
            sys.exit(f'unknown chunk {kind:x}')
        pos += length
    if src.read(1):
        sys.exit('\nthe download has unexpected data at the end')
    if pos != blocks * block:
        sys.exit('\nthe image has the wrong size')
    f.truncate(max(pos, size))
    f.flush()
    os.fsync(f.fileno())
print(file=sys.stderr)
if digest.hexdigest() != want:
    os.unlink(out)
    sys.exit('the download is damaged, run this again')
