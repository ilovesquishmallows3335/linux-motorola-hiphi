#!/usr/bin/env python3
"""Find out which way of moving an image through the GPU scrambles it.

Every pixel holds its own position, so a scrambled result shows where each
one came from. Needs only EGL and GLES 3 (Mesa). With no arguments, runs the
test once for each set of driver options."""
import collections
import ctypes as C
import os
import subprocess
import sys

W = H = 512
if len(sys.argv) < 2:
    for name, env in (('normal', {}), ('noubwc', {'FD_MESA_DEBUG': 'noubwc'}),
                      ('noubwc,notile', {'FD_MESA_DEBUG': 'noubwc,notile'})):
        e = {k: v for k, v in os.environ.items() if k not in ('FD_MESA_DEBUG', 'LIBGL_ALWAYS_SOFTWARE')}
        print(f'== {name}', flush=True)
        r = subprocess.run([sys.executable, __file__, 'run'], env=e | env)
        if r.returncode:
            print('  failed with', r.returncode)
    sys.exit()

egl, gl = C.CDLL('libEGL.so.1'), C.CDLL('libGLESv2.so.2')
P, I, U, F = C.c_void_p, C.c_int, C.c_uint, C.c_float
egl.eglGetPlatformDisplay.restype = egl.eglCreateContext.restype = P
egl.eglGetPlatformDisplay.argtypes = [U, P, P]
dpy = egl.eglGetPlatformDisplay(0x31DD, None, None)
egl.eglInitialize.argtypes = [P, P, P]
if not dpy or not egl.eglInitialize(dpy, None, None):
    sys.exit('no EGL display')
egl.eglBindAPI(0x30A0)
egl.eglCreateContext.argtypes = [P, P, P, P]
ctx = egl.eglCreateContext(dpy, None, None, (I * 3)(0x3098, 3, 0x3038))
egl.eglMakeCurrent.argtypes = [P, P, P, P]
if not ctx or not egl.eglMakeCurrent(dpy, None, None, ctx):
    sys.exit('no GLES 3 context')
gl.glGetString.restype = C.c_char_p
print('  ', gl.glGetString(0x1F01).decode(), '/', gl.glGetString(0x1F02).decode())
gl.glShaderSource.argtypes = [U, I, C.POINTER(C.c_char_p), P]
gl.glTexImage2D.argtypes = [U, I, I, I, I, I, U, U, P]
gl.glReadPixels.argtypes = [I, I, I, I, U, U, P]


def program(frag):
    p = gl.glCreateProgram()
    vert = b'''#version 300 es
    void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}'''
    for kind, src in ((0x8B31, vert), (0x8B30, b'#version 300 es\nprecision highp float;precision highp int;out vec4 c;' + frag)):
        s = gl.glCreateShader(kind)
        gl.glShaderSource(s, 1, C.byref(C.c_char_p(src)), None)
        gl.glCompileShader(s)
        gl.glAttachShader(p, s)
    gl.glLinkProgram(p)
    ok = I()
    gl.glGetProgramiv(p, 0x8B82, C.byref(ok))
    if not ok.value:
        sys.exit('shader does not build')
    return p


draw = program(b'''void main(){ivec2 p=ivec2(gl_FragCoord.xy);
c=vec4(p.x&255,p.y&255,(p.x>>8)|((p.y>>8)<<4),255)/255.;}''')
copy = program(b'''uniform sampler2D t;void main(){c=texelFetch(t,ivec2(gl_FragCoord.xy),0);}''')
want = bytes(b for y in range(H) for x in range(W) for b in (x & 255, y & 255, x >> 8 | (y >> 8) << 4, 255))


def texture(data=None):
    t = U()
    gl.glGenTextures(1, C.byref(t))
    gl.glBindTexture(0x0DE1, t)
    for k, v in ((0x2801, 0x2600), (0x2800, 0x2600), (0x813D, 0)):
        gl.glTexParameteri(0x0DE1, k, v)
    gl.glTexImage2D(0x0DE1, 0, 0x8058, W, H, 0, 0x1908, 0x1401, data)
    return t


def target(t):
    f = U()
    gl.glGenFramebuffers(1, C.byref(f))
    gl.glBindFramebuffer(0x8D40, f)
    gl.glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, t, 0)
    if gl.glCheckFramebufferStatus(0x8D40) != 0x8CD5:
        sys.exit('incomplete framebuffer')
    gl.glViewport(0, 0, W, H)


def render(p, src=None):
    t = texture()
    target(t)
    if src is not None:
        gl.glBindTexture(0x0DE1, src)
    gl.glUseProgram(p)
    gl.glDrawArrays(4, 0, 3)
    gl.glFinish()
    return t


def check(name):
    buf = C.create_string_buffer(W * H * 4)
    gl.glReadPixels(0, 0, W, H, 0x1908, 0x1401, buf)
    got = buf.raw
    if got == want:
        print(f'   ok       {name}')
        return
    moved, junk = collections.Counter(), 0
    for y in range(0, H):
        for x in range(0, W):
            i = (y * W + x) * 4
            if got[i:i + 4] == want[i:i + 4]:
                continue
            b = got[i + 2]
            if got[i + 3] != 255 or b & 0xEE:
                junk += 1
            else:
                moved[(got[i] | (b & 1) << 8) - x, (got[i + 1] | (b >> 4) << 8) - y] += 1
    bad = junk + sum(moved.values())
    print(f'   SCRAMBLED {name}: {bad * 100 // (W * H)}% wrong, {junk} junk, moved by '
          + ' '.join(f'{k[0]},{k[1]}:{n}' for k, n in moved.most_common(8)))
    rows = []
    for y in range(0, H, 64):
        rows.append(' '.join(f'{(got[(y*W+x)*4] | (got[(y*W+x)*4+2] & 1) << 8):3},{(got[(y*W+x)*4+1] | (got[(y*W+x)*4+2] >> 4 & 1) << 8):3}'
                             for x in range(0, W, 64)))
    print('     ' + '\n     '.join(rows[:4]))


up = texture(want)
target(up)
check('upload, read back')
render(copy, up)
check('upload, sample, read back')
d = render(draw)
check('draw, read back')
render(copy, d)
check('draw, sample, read back')
