"""Import official iiSU Starter Pack v1.0.0 platform art from an extracted pack.
https://github.com/iisu-network/iiSU/releases/tag/starter-v1.0.0
"""
from pathlib import Path
import sys
from PIL import Image

def build(source, out):
    for key in "psvita psp psx gba gbc snes nes n64 genesis nds n3ds dreamcast pico8 ports".split():
        for prefix in ("dark_", ""):
            file = source / (prefix + key + ".png")
            if not file.exists() and not prefix:
                continue
            with Image.open(file) as im:
                assert im.width == im.height and im.width >= 160
                im.convert("RGBA").resize((160,160), Image.Resampling.LANCZOS).save(
                    out / ("iisu_system_" + prefix + key + ".png"), optimize=True)

if __name__ == "__main__":
    build(Path(sys.argv[1]) / "platforms", Path(__file__).resolve().parents[1] / "assets/ui")
