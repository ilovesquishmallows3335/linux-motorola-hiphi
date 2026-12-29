

# --- Motorola Edge 30 Pro (hiphi), added at boot ---
# This Luma has no "cam" command. The preview is 4:3 like the sensor, libcamera
# scales it on the GPU. Photos use nearly the whole sensor.
class _HiphiShutil:
    @staticmethod
    def which(name, _which=shutil.which):
        found = _which(name)
        return "/run/luma-hiphi/bin/cam" if found is None and name == "cam" else found


shutil = _HiphiShutil
_HIPHI_MAIN = "/base/soc@0/cci@ac15000/i2c-bus@0/camera@10"
_HIPHI_WIDE = "/base/soc@0/cci@ac16000/i2c-bus@0/camera@56"
_HIPHI_FRONT = "/base/soc@0/cci@ac16000/i2c-bus@1/camera@36"
_FP6_CAMERA_PRESENTATION[_HIPHI_MAIN] = ("Main", 0)
_FP6_CAMERA_PRESENTATION[_HIPHI_WIDE] = ("Wide", 1)
_FP6_CAMERA_PRESENTATION[_HIPHI_FRONT] = ("Front", 2)
_FP6_MOUNT_ROTATIONS[_HIPHI_MAIN] = 270
_FP6_MOUNT_ROTATIONS[_HIPHI_WIDE] = 90
_FP6_MOUNT_ROTATIONS[_HIPHI_FRONT] = 90
for _name in (_HIPHI_MAIN, _HIPHI_WIDE, _HIPHI_FRONT):
    _PREVIEW_SOURCE_SIZES[_name] = (1600, 1200)
    _VIEWFINDER_PROFILES[_name] = (1600, 1200, 30)
    _STILL_CAPTURE_PROFILES[_name] = (4032, 3024, None)
