

# --- Motorola Edge 30 Pro (hiphi), added at boot ---
# Autofocus. libcamera's software image processing has none,
# so this compares how sharp the preview is at different lens positions.
import fcntl as _fcntl
import glob as _glob
import struct as _struct
import threading as _threading

from .camera_backend import sensor_point_from_display as _sensor_point


# Which camera has which lens: part of both names, then lens codes for far, near
# and the start. Motorola uses 1112 to 2750 (wide) and 622 to 3725 (main).
_HIPHI_LENSES = {"cci@ac16000/i2c-bus@0": (950, 2950, 1200),
                 "cci@ac15000/i2c-bus@0": (500, 3800, 1000)}


class _HiphiFocus:
    SETTLE = 4          # frames until a moved lens shows in the preview
    FLAT = 1.05         # less difference than this between positions is noise

    def __init__(self, move, far=950, near=2950, start=1200):
        self.FAR, self.NEAR, self.DEFAULT = far, near, start
        self.STEP = 250 if near - far < 2500 else 300
        self.FINE = self.STEP // 4
        self._move = move
        self.lock = _threading.Lock()
        self.position = self.DEFAULT
        self.centre = (500, 500)
        self.queue = []
        self.scores = {}
        self.wait = 0
        self.fine = False
        self.reference = None
        self.odd = 0
        self.previous = None
        self.cooldown = 0
        self.count = 0
        self.started = False

    @property
    def scanning(self):
        return bool(self.queue)

    def _go(self, position):
        self._move(int(position))
        self.wait = self.SETTLE

    def _scan(self, positions, fine):
        self.queue = [int(p) for p in positions]
        if not fine:
            self.scores = {}
        self.fine = fine
        self._go(self.queue[0])

    def scan(self, centre=None):
        """Look through the whole range, near `centre` (0..1000 on the sensor)."""
        with self.lock:
            self.centre = centre or (500, 500)
            self.started = True
            self._scan(range(self.FAR, self.NEAR + 1, self.STEP), False)

    def settle_now(self):
        """The preview is about to stop: leave the lens somewhere sensible."""
        with self.lock:
            if self.queue:
                if self.scores and not self._flat():
                    self.position = max(self.scores, key=self.scores.get)
                self.queue = []
                self._move(self.position)
            self.reference = None

    def _flat(self):
        return max(self.scores.values()) < self.FLAT * min(self.scores.values())

    def _finish(self):
        best = max(self.scores, key=self.scores.get)
        if self._flat():
            best = self.DEFAULT if self.position is None else self.position
        elif not self.fine:
            around = [p for p in range(best - 3 * self.FINE, best + 3 * self.FINE + 1, self.FINE)
                      if self.FAR <= p <= self.NEAR and p not in self.scores]
            if around:
                self._scan(around, True)
                return
        else:
            # The top of the curve through the best position and its neighbours
            left, top, right = (self.scores.get(best + d * self.FINE) for d in (-1, 0, 1))
            if left and right and left + right < 2 * top:
                best += int(self.FINE * (left - right) / (2 * (left + right - 2 * top)))
        self.position = best
        self._go(best)
        self.reference = None
        self.odd = 0
        self.cooldown = 45

    def wants(self):
        """Whether the next frame is worth measuring. Called for every frame."""
        with self.lock:
            self.count += 1
            if self.wait:
                self.wait -= 1
                return False
            if not self.started:
                return self.count % 5 == 0
            if self.queue:
                return True
            if self.cooldown:
                self.cooldown -= 1
                return False
            return self.count % 5 == 0

    def frame(self, score, light):
        with self.lock:
            if not self.started:
                # Let the exposure settle first
                if self.previous and abs(light - self.previous[1]) < 0.06 * self.previous[1] or self.count > 45:
                    self.started = True
                    self._scan(range(self.FAR, self.NEAR + 1, self.STEP), False)
                self.previous = (score, light)
                return
            if self.queue:
                self.scores[self.queue.pop(0)] = score
                if self.queue:
                    self._go(self.queue[0])
                else:
                    self._finish()
                return
            if self.reference is None:
                self.reference = self.previous = (score, light)
                return
            reference, before = self.reference, self.previous
            self.previous = (score, light)
            changed = (not 0.6 < score / reference[0] < 1.8 or not 0.6 < light / reference[1] < 1.7)
            if not changed:
                self.odd = 0
                self.reference = tuple(0.95 * a + 0.05 * b for a, b in zip(reference, (score, light)))
                return
            # Something else is in view. Wait until it holds still.
            self.odd += 1
            steady = 0.8 < score / before[0] < 1.25 and 0.85 < light / before[1] < 1.18
            if (self.odd >= 4 and steady) or self.odd >= 15:
                self.odd = 0
                self.centre = (500, 500)
                self._scan(range(self.FAR, self.NEAR + 1, self.STEP), False)


def _hiphi_sharpness(data, width, height, stride, centre, channel=1):
    """Detail of a patch of a four byte per pixel picture, and its brightness."""
    from PIL import Image, ImageChops, ImageFilter
    w, h = min(640, width // 2), min(480, height // 2)
    x = max(0, min(width - w, centre[0] * width // 1000 - w // 2))
    y = max(0, min(height - h, centre[1] * height // 1000 - h // 2))
    rows = data(y * stride, h * stride)
    patch = Image.frombuffer("RGBA", (stride // 4, h), rows, "raw", "RGBA", 0, 1)
    patch = patch.crop((x, 0, x + w, h)).getchannel(channel).filter(ImageFilter.BoxBlur(1))
    total = 0
    for dx, dy in ((3, 0), (0, 3)):
        one = patch.crop((0, 0, w - dx, h - dy))
        histogram = ImageChops.difference(one, patch.crop((dx, dy, w, h))).histogram()
        total += sum(value * value * number for value, number in enumerate(histogram)) / (one.width * one.height)
    histogram = patch.histogram()
    light = sum(value * number for value, number in enumerate(histogram)) / (w * h) + 1
    return (total + 0.01) / (light * light), light


class _HiphiLens:
    """The lens node. The kernel parks the lens when this program closes it."""

    def __init__(self, bus):
        self.fd, self.bus = -1, bus
        for name in _glob.glob("/sys/class/video4linux/v4l-subdev*/name"):
            node = os.path.realpath(os.path.dirname(name) + "/device/of_node")
            with open(name) as file:
                if file.read().startswith("ak7375") and bus in node:
                    self.fd = os.open("/dev/" + name.split("/")[-2], os.O_RDWR | os.O_CLOEXEC)

    def move(self, position):
        if self.fd >= 0:
            try:
                # VIDIOC_S_CTRL, V4L2_CID_FOCUS_ABSOLUTE
                _fcntl.ioctl(self.fd, 0xC008561C, _struct.pack("=Ii", 0x009A090A, position))
            except OSError as error:
                print("hiphi: the lens did not move:", error, flush=True)

    def close(self):
        if self.fd >= 0:
            os.close(self.fd)
            self.fd = -1


def _hiphi_bus(window):
    devices = window._devices
    if devices:
        identifier = devices[window.state.source % len(devices)].identifier
        for bus in _HIPHI_LENSES:
            if bus in identifier:
                return bus
    return None


def _hiphi_watch(window, pipeline):
    focus = window._hiphi_focus
    pad = pipeline.get_by_name("mount-rotation").get_static_pad("sink")
    shape = []

    def look(pad, info):
        try:
            if not focus.wants():
                return Gst.PadProbeReturn.OK
            if not shape:
                caps = pad.get_current_caps().get_structure(0)
                order = caps.get_value("format")
                shape.extend((caps.get_value("width"), caps.get_value("height"),
                              1 if order[1] == "G" else 2))
            width, height, channel = shape
            buffer = info.get_buffer()
            stride = buffer.get_size() // height
            focus.frame(*_hiphi_sharpness(buffer.extract_dup, width, height, stride,
                                          focus.centre, channel))
        except Exception as error:
            print("hiphi: autofocus stopped:", repr(error), flush=True)
            return Gst.PadProbeReturn.REMOVE
        return Gst.PadProbeReturn.OK

    pad.add_probe(Gst.PadProbeType.BUFFER, look)


def _hiphi_start_camera(self, index, _start=CameraWindow._start_camera):
    _start(self, index)
    bus = _hiphi_bus(self)
    if self._pipeline is None or bus is None:
        return
    lens = getattr(self, "_hiphi_lens", None)
    if lens is None:
        self._hiphi_unused = 0
        GLib.timeout_add_seconds(1, _hiphi_release, self)
    elif lens.bus != bus:
        lens.close()
    if lens is None or lens.bus != bus:
        self._hiphi_lens = lens = _HiphiLens(bus)
        self._hiphi_focus = _HiphiFocus(lens.move, *_HIPHI_LENSES[bus])
        lens.move(self._hiphi_focus.position)
    if lens.fd >= 0:
        _hiphi_watch(self, self._pipeline)


def _hiphi_release(self):
    """Turn the lens off a few seconds after the last picture."""
    busy = self._pipeline or self._capture_pipeline or self._stopping_pipeline or self._recorder
    self._hiphi_unused = 0 if busy else self._hiphi_unused + 1
    if self._hiphi_unused < 4 and not self._closed:
        return GLib.SOURCE_CONTINUE
    self._hiphi_lens.close()
    self._hiphi_lens = None
    return GLib.SOURCE_REMOVE


def _hiphi_disconnect(self, _disconnect=CameraWindow._disconnect_camera):
    pipeline = _disconnect(self)
    if pipeline is not None and getattr(self, "_hiphi_lens", None) is not None:
        self._hiphi_focus.settle_now()
    return pipeline


def _hiphi_refocus(self, x, y, _refocus=CameraWindow._request_refocus):
    if self._source is None or getattr(self, "_hiphi_lens", None) is None or _hiphi_bus(self) != self._hiphi_lens.bus:
        return _refocus(self, x, y)
    width, height = self._picture.get_width(), self._picture.get_height()
    x, y = min(width * .92, max(width * .08, x)), min(height * .92, max(height * .08, y))
    self.state.reticle = (x / width, y / height)
    self._focus_reticle.set_margin_start(max(0, round(x - 36)))
    self._focus_reticle.set_margin_top(max(0, round(y - 36)))
    self._focus_reticle.set_visible(True)
    GLib.timeout_add(1500, self._hide_focus_reticle)
    self._hiphi_focus.scan(_sensor_point(x, y, width, height, self._devices[self.state.source].rotation))


CameraWindow._start_camera = _hiphi_start_camera
CameraWindow._disconnect_camera = _hiphi_disconnect
CameraWindow._request_refocus = _hiphi_refocus
