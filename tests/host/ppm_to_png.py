"""Turn the tests' PPM pictures into PNGs next to them: python3 ppm_to_png.py out"""
import pathlib
import sys

from PIL import Image

for p in pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "out").glob("*.ppm"):
    Image.open(p).save(p.with_suffix(".png"))
