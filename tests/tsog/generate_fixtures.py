"""Recreate the three two-point TSOG test archives. Requires Pillow."""
from io import BytesIO
import json
import math
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile, ZipInfo

from PIL import Image


def image(pixels):
    result = BytesIO()
    im = Image.frombytes("RGBA", (len(pixels), 1), bytes(c for pixel in pixels for c in pixel))
    im.save(result, format="WEBP", lossless=True, exact=True)
    return result.getvalue()


def write(timeline):
    meta = {
        "version": 1,
        "profile": {"id": "org.opsiclear.tsog-playback", "version": 1},
        "count": 2,
        "means": {"mins": [-1, 0, 1], "maxs": [1, 0, 2], "files": ["lo", "hi"]},
        "scales": {"codebook": [math.log(.25), math.log(2)], "files": ["scale"]},
        "quats": {"files": ["quat"]},
        "sh0": {"codebook": [-3, .75, 3], "files": ["color"]},
    }
    images = {
        "lo": [(0, 0, 255, 255), (1, 0, 0, 255)],
        "hi": [(0, 0, 255, 255), (128, 0, 0, 255)],
        "scale": [(0, 1, 0, 255)] * 2,
        "quat": [(128, 128, 128, 255), (255, 128, 0, 252)],
        "color": [(0, 1, 2, 128), (2, 1, 0, 0)],
    }
    if timeline == "discrete":
        meta.pop("profile")
        meta.update(version=4, fps=24, timeline={"type": 0, "N": 3, "delta": 21845,
                                                "files": ["time0", "time1"]})
        images["time0"] = [(0, 0, 0, 255), (255, 0, 0, 255)]
        images["time1"] = [(0, 0, 0, 255), (255, 0, 0, 255)]
    if timeline == "continuous":
        meta.update(timeline={"type": 1, "mins": [-.25, .125], "maxs": [1.5, .25],
                              "files": ["time0", "time1"]},
                    playback={"duration": 2, "fps": 10, "rate": 2, "loop": False},
                    temporal={"means": {"mins": [[-2, -1, 0]], "maxs": [[2, 1, 3]],
                                        "files": ["velocity0", "velocity1"]}})
        images["time0"] = images["time1"] = [(0, 255, 0, 255), (255, 0, 0, 255)]
        images["velocity0"] = images["velocity1"] = [(255, 0, 255, 255), (0, 255, 0, 255)]
    path = Path(__file__).parent / (timeline + ".tsog")
    with ZipFile(path, "w") as archive:
        archive.writestr(ZipInfo("meta.json"), json.dumps(meta).encode(), ZIP_DEFLATED)
        for name, pixels in images.items():
            archive.writestr(ZipInfo(name), image(pixels), ZIP_STORED)


if __name__ == "__main__":
    for kind in ("static", "discrete", "continuous"):
        write(kind)
