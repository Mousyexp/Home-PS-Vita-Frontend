#!/usr/bin/env python3
"""
Generate clean, original placeholder art, LiveArea bubble files, OFL/free fonts,
and synthesized PCM WAV UI audio for Cocoon Vita (no ripped APK assets).
"""
import math
import os
import shutil
import struct
import wave
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"
SCE_SYS = ROOT / "sce_sys"


def ensure_dirs():
    for d in [
        ASSETS / "fonts",
        ASSETS / "icons",
        ASSETS / "placeholders",
        ASSETS / "audio" / "sfx",
        SCE_SYS / "livearea" / "contents",
    ]:
        d.mkdir(parents=True, exist_ok=True)


def lerp(a, b, t):
    return int(a + (b - a) * t)


def make_gradient(w, h, top_rgb, bot_rgb, diagonal=False):
    img = Image.new("RGBA", (w, h))
    px = img.load()
    for y in range(h):
        ty = y / max(1, h - 1)
        for x in range(w):
            t = (ty * 0.65 + (x / max(1, w - 1)) * 0.35) if diagonal else ty
            px[x, y] = (
                lerp(top_rgb[0], bot_rgb[0], t),
                lerp(top_rgb[1], bot_rgb[1], t),
                lerp(top_rgb[2], bot_rgb[2], t),
                255,
            )
    return img


def draw_soft_orb(img, cx, cy, r, rgba):
    overlay = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(overlay)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=rgba)
    overlay = overlay.filter(ImageFilter.GaussianBlur(radius=r * 0.45))
    return Image.alpha_composite(img, overlay)


def gen_fonts():
    src_reg = Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")
    src_bold = Path("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf")
    if src_reg.exists():
        shutil.copyfile(src_reg, ASSETS / "fonts" / "ui_regular.ttf")
    if src_bold.exists():
        shutil.copyfile(src_bold, ASSETS / "fonts" / "ui_bold.ttf")


def gen_sce_sys():
    # 128x128 LiveArea bubble icon
    icon = make_gradient(128, 128, (30, 44, 78), (82, 138, 224), diagonal=True)
    icon = draw_soft_orb(icon, 36, 36, 40, (160, 220, 255, 110))
    d = ImageDraw.Draw(icon)
    # Minimalist geometric cocoon/shell rings
    d.rounded_rectangle((24, 24, 104, 104), radius=26, outline=(255, 255, 255, 235), width=6)
    d.rounded_rectangle((42, 42, 86, 86), radius=16, fill=(255, 255, 255, 225))
    d.ellipse((54, 54, 74, 74), fill=(48, 86, 168, 255))
    icon.convert("RGB").save(SCE_SYS / "icon0.png", "PNG")

    # 840x500 LiveArea background
    bg = make_gradient(840, 500, (16, 20, 34), (32, 48, 84), diagonal=True)
    bg = draw_soft_orb(bg, 180, 140, 180, (94, 164, 255, 70))
    bg = draw_soft_orb(bg, 680, 360, 200, (168, 112, 255, 65))
    bg.convert("RGB").save(SCE_SYS / "livearea" / "contents" / "bg.png", "PNG")

    # 280x158 LiveArea startup gate
    st = Image.new("RGBA", (280, 158), (0, 0, 0, 0))
    d = ImageDraw.Draw(st)
    d.rounded_rectangle((14, 34, 266, 124), radius=32, fill=(255, 255, 255, 230), outline=(140, 190, 255, 255), width=4)
    d.ellipse((46, 55, 94, 103), fill=(58, 112, 224, 255))
    d.polygon([(64, 67), (64, 91), (84, 79)], fill=(255, 255, 255, 255))
    d.rounded_rectangle((112, 66, 232, 78), radius=6, fill=(32, 44, 72, 230))
    d.rounded_rectangle((112, 86, 196, 95), radius=4, fill=(96, 114, 148, 200))
    st.save(SCE_SYS / "livearea" / "contents" / "startup.png", "PNG")

    (SCE_SYS / "livearea" / "contents" / "template.xml").write_text(
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<livearea style="a1" format-ver="01.00" content-rev="1">\n'
        '  <livearea-background>\n'
        '    <image>bg.png</image>\n'
        '  </livearea-background>\n'
        '  <gate>\n'
        '    <startup-image>startup.png</startup-image>\n'
        '  </gate>\n'
        '</livearea>\n',
        encoding="utf-8",
    )


def gen_icons():
    # Clean 64x64 white-silhouette geometric placeholder icons (tintable)
    specs = [
        "home", "folder", "settings", "search", "apps", "star",
        "gamepad", "play", "info", "clock", "wifi", "battery",
        "psvita", "psp", "ps1", "gba", "snes", "nes", "n64",
    ]
    for name in specs:
        img = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        w = (255, 255, 255, 245)
        w2 = (255, 255, 255, 160)
        if name == "folder":
            d.rounded_rectangle((8, 18, 56, 52), radius=8, fill=w)
            d.rounded_rectangle((8, 12, 30, 24), radius=5, fill=w)
        elif name == "settings":
            d.ellipse((14, 14, 50, 50), outline=w, width=7)
            d.ellipse((26, 26, 38, 38), fill=w)
        elif name == "search":
            d.ellipse((12, 12, 42, 42), outline=w, width=6)
            d.line((38, 38, 54, 54), fill=w, width=7)
        elif name == "apps":
            for r in range(3):
                for c in range(3):
                    x0, y0 = 12 + c * 15, 12 + r * 15
                    d.rounded_rectangle((x0, y0, x0 + 10, y0 + 10), radius=3, fill=w)
        elif name == "star":
            pts = []
            for i in range(10):
                ang = -math.pi / 2 + i * math.pi / 5
                rad = 24 if i % 2 == 0 else 11
                pts.append((32 + rad * math.cos(ang), 34 + rad * math.sin(ang)))
            d.polygon(pts, fill=w)
        elif name == "play":
            d.polygon([(20, 14), (20, 50), (50, 32)], fill=w)
        elif name == "info":
            d.ellipse((10, 10, 54, 54), outline=w, width=5)
            d.ellipse((29, 20, 35, 26), fill=w)
            d.rounded_rectangle((29, 30, 35, 45), radius=2, fill=w)
        elif name == "clock":
            d.ellipse((10, 10, 54, 54), outline=w, width=5)
            d.line((32, 32, 32, 19), fill=w, width=5)
            d.line((32, 32, 43, 36), fill=w, width=5)
        elif name == "wifi":
            d.arc((8, 14, 56, 62), 225, 315, fill=w, width=5)
            d.arc((18, 24, 46, 52), 225, 315, fill=w, width=5)
            d.ellipse((28, 42, 36, 50), fill=w)
        elif name == "battery":
            d.rounded_rectangle((8, 18, 52, 46), radius=6, outline=w, width=4)
            d.rounded_rectangle((14, 24, 44, 40), radius=3, fill=w)
            d.rectangle((53, 26, 58, 38), fill=w)
        else:
            # Generic rounded handheld/cartridge badge for platforms & gamepad
            d.rounded_rectangle((8, 16, 56, 48), radius=14, outline=w, width=5)
            d.rounded_rectangle((18, 24, 46, 40), radius=4, fill=w2)
            d.ellipse((12, 28, 18, 34), fill=w)
            d.ellipse((46, 28, 52, 34), fill=w)
        img.save(ASSETS / "icons" / f"{name}.png", "PNG")


def gen_placeholders():
    # Platform-themed procedural covers (256x256) and hero backdrops (960x544)
    palettes = [
        ("vita_blue", (34, 72, 152), (96, 178, 255), (210, 238, 255)),
        ("psp_slate", (42, 48, 68), (112, 128, 168), (220, 228, 248)),
        ("ps1_amber", (92, 54, 34), (228, 142, 74), (255, 228, 190)),
        ("gba_violet", (68, 42, 134), (168, 112, 244), (235, 215, 255)),
        ("snes_coral", (128, 44, 78), (238, 112, 146), (255, 215, 228)),
        ("nes_mint", (28, 96, 86), (88, 214, 186), (210, 252, 242)),
        ("n64_gold", (112, 82, 24), (238, 192, 78), (255, 244, 200)),
        ("home_dark", (16, 22, 38), (44, 62, 108), (120, 175, 255)),
    ]
    for idx, (tag, c1, c2, accent) in enumerate(palettes):
        # 256x256 cover tile
        cov = make_gradient(256, 256, c1, c2, diagonal=True)
        cov = draw_soft_orb(cov, 68 + (idx * 17) % 90, 74, 86, (*accent, 95))
        cov = draw_soft_orb(cov, 196, 190, 72, (255, 255, 255, 45))
        d = ImageDraw.Draw(cov)
        d.rounded_rectangle((28, 28, 228, 228), radius=34, outline=(255, 255, 255, 110), width=4)
        d.ellipse((86, 78, 170, 162), fill=(255, 255, 255, 55), outline=(255, 255, 255, 180), width=4)
        d.rounded_rectangle((68, 188, 188, 204), radius=8, fill=(255, 255, 255, 195))
        cov.convert("RGB").save(ASSETS / "placeholders" / f"cover_{tag}.png", "PNG")

        # 960x544 hero backdrop (480x272 saved compactly for fast Vita load)
        hero = make_gradient(480, 272, c1, (c2[0] // 2 + 15, c2[1] // 2 + 15, c2[2] // 2 + 20), diagonal=True)
        hero = draw_soft_orb(hero, 120 + idx * 35, 90, 110, (*accent, 115))
        hero = draw_soft_orb(hero, 360 - idx * 20, 190, 120, (*c2, 105))
        hero.convert("RGB").save(ASSETS / "placeholders" / f"hero_{tag}.png", "PNG")


def write_wav(path, samples, sr=44100):
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        buf = bytearray()
        for s in samples:
            v = max(-32767, min(32767, int(s * 32767.0)))
            buf.extend(struct.pack("<hh", v, v))
        wf.writeframes(buf)


def synth_tone(freq_start, freq_end, dur_s, amp=0.28, sr=44100):
    n = int(sr * dur_s)
    out = []
    phase = 0.0
    for i in range(n):
        t = i / max(1, n - 1)
        f = freq_start + (freq_end - freq_start) * t
        phase += 2.0 * math.pi * f / sr
        env = math.sin(min(1.0, t / 0.08) * math.pi * 0.5) * ((1.0 - t) ** 2.2)
        val = (math.sin(phase) * 0.8 + math.sin(phase * 2.0) * 0.2) * env * amp
        out.append(val)
    return out


def gen_audio():
    sfx_dir = ASSETS / "audio" / "sfx"
    write_wav(sfx_dir / "navigate.wav", synth_tone(520, 620, 0.045, 0.20))
    write_wav(sfx_dir / "select.wav", synth_tone(640, 960, 0.095, 0.24))
    write_wav(sfx_dir / "back.wav", synth_tone(460, 290, 0.085, 0.22))
    write_wav(sfx_dir / "folder_open.wav", synth_tone(420, 760, 0.13, 0.23))
    write_wav(sfx_dir / "zoom_in.wav", synth_tone(360, 680, 0.10, 0.20))
    write_wav(sfx_dir / "zoom_out.wav", synth_tone(680, 360, 0.10, 0.20))
    write_wav(sfx_dir / "toggle.wav", synth_tone(700, 880, 0.055, 0.20))
    # Launch chord
    sr = 44100
    n = int(sr * 0.26)
    chord = []
    for i in range(n):
        t = i / max(1, n - 1)
        env = math.sin(min(1.0, t / 0.1) * math.pi * 0.5) * ((1.0 - t) ** 1.6)
        s = (
            math.sin(2 * math.pi * 440 * i / sr) * 0.4
            + math.sin(2 * math.pi * 659.25 * i / sr) * 0.35
            + math.sin(2 * math.pi * 880 * i / sr) * 0.25
        )
        chord.append(s * env * 0.24)
    write_wav(sfx_dir / "launch.wav", chord)


if __name__ == "__main__":
    ensure_dirs()
    gen_fonts()
    gen_sce_sys()
    gen_icons()
    gen_placeholders()
    gen_audio()
    print("Generated clean placeholder assets in", ASSETS, "and", SCE_SYS)
