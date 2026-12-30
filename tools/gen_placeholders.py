#!/usr/bin/env python3
"""
Generate clean, 100% original procedural placeholder art, LiveArea bubble files,
tactile Cocoon-style vector icons, subtle geometric wallpapers, OFL/free fonts,
and synthesized PCM WAV UI audio for Cocoon Vita (no ripped APK assets).
"""
import math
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
            t = (ty * 0.62 + (x / max(1, w - 1)) * 0.38) if diagonal else ty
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
    # 128x128 LiveArea bubble icon (fresh Cocoon mint-emerald gradient)
    icon = make_gradient(128, 128, (32, 214, 152), (22, 166, 134), diagonal=True)
    icon = draw_soft_orb(icon, 34, 34, 42, (190, 255, 232, 120))
    d = ImageDraw.Draw(icon)
    # Minimalist organic cocoon oval emblem
    d.ellipse((34, 22, 94, 106), fill=(255, 255, 255, 240))
    d.arc((28, 44, 100, 92), 18, 162, fill=(32, 188, 140, 255), width=6)
    d.arc((32, 62, 96, 104), 22, 158, fill=(32, 188, 140, 255), width=6)
    # PS Vita LiveArea SceShell strictly requires 8-bit indexed palette (PNG8) for icon0/bg/startup!
    icon.convert("RGB").quantize(colors=256, method=Image.Quantize.MEDIANCUT).save(
        SCE_SYS / "icon0.png", "PNG", optimize=True
    )

    # 840x500 LiveArea background (soft Cocoon mint + diagonal diamonds, PNG8)
    bg = make_gradient(840, 500, (36, 212, 154), (24, 174, 138), diagonal=True)
    ov = Image.new("RGBA", (840, 500), (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    for row in range(-1, 6):
        for col in range(-1, 9):
            ox = col * 124 + (row % 2) * 42
            oy = row * 108
            pts = [(ox + 22, oy), (ox + 96, oy), (ox + 74, oy + 72), (ox, oy + 72)]
            od.polygon(pts, fill=(255, 255, 255, 24))
    bg = Image.alpha_composite(bg, ov)
    bg.convert("RGB").quantize(colors=256, method=Image.Quantize.MEDIANCUT).save(
        SCE_SYS / "livearea" / "contents" / "bg.png", "PNG", optimize=True
    )

    # 280x158 LiveArea startup gate (PNG8 with indexed alpha via FASTOCTREE)
    st = Image.new("RGBA", (280, 158), (0, 0, 0, 0))
    d = ImageDraw.Draw(st)
    d.rounded_rectangle((14, 34, 266, 124), radius=32, fill=(255, 255, 255, 242), outline=(42, 216, 154, 255), width=4)
    d.ellipse((46, 55, 94, 103), fill=(36, 206, 148, 255))
    d.polygon([(64, 67), (64, 91), (84, 79)], fill=(255, 255, 255, 255))
    d.rounded_rectangle((112, 66, 232, 78), radius=6, fill=(28, 36, 50, 235))
    d.rounded_rectangle((112, 86, 196, 95), radius=4, fill=(104, 120, 142, 200))
    st.quantize(colors=256, method=Image.Quantize.FASTOCTREE).save(
        SCE_SYS / "livearea" / "contents" / "startup.png", "PNG", optimize=True
    )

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
    # Crisp 128x128 supersampled -> 64x64 anti-aliased white tintable UI & platform icons
    specs = [
        "home", "folder", "settings", "search", "apps", "star",
        "gamepad", "play", "info", "clock", "wifi", "battery",
        "logpod", "picnic", "trophy", "back", "sort", "zoom", "edit",
        "psvita", "psp", "ps1", "gba", "snes", "nes", "n64",
        "nds", "n3ds", "dreamcast", "pico8",
    ]
    for name in specs:
        img = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        w = (255, 255, 255, 250)
        w2 = (255, 255, 255, 130)
        if name == "folder":
            d.rounded_rectangle((14, 34, 114, 104), radius=16, fill=w)
            d.rounded_rectangle((14, 22, 58, 48), radius=10, fill=w)
        elif name == "settings":
            # 8-petal Cocoon daisy flower icon
            for i in range(8):
                ang = i * math.pi / 4.0
                px = 64 + 28 * math.cos(ang)
                py = 64 + 28 * math.sin(ang)
                d.ellipse((px - 16, py - 16, px + 16, py + 16), fill=w)
            d.ellipse((46, 46, 82, 82), fill=(0, 0, 0, 0))
            d.ellipse((50, 50, 78, 78), outline=w, width=10)
        elif name == "search":
            d.ellipse((20, 20, 84, 84), outline=w, width=12)
            d.line((76, 76, 108, 108), fill=w, width=14)
        elif name == "apps":
            # Cocoon 2x2 soft rounded tiles
            for r in range(2):
                for c in range(2):
                    x0, y0 = 24 + c * 44, 24 + r * 44
                    d.rounded_rectangle((x0, y0, x0 + 34, y0 + 34), radius=12, fill=w)
        elif name == "star":
            pts = []
            for i in range(10):
                ang = -math.pi / 2 + i * math.pi / 5
                rad = 48 if i % 2 == 0 else 23
                pts.append((64 + rad * math.cos(ang), 68 + rad * math.sin(ang)))
            d.polygon(pts, fill=w)
        elif name == "play":
            d.polygon([(38, 26), (38, 102), (102, 64)], fill=w)
        elif name == "info":
            d.ellipse((18, 18, 110, 110), outline=w, width=10)
            d.ellipse((56, 38, 72, 54), fill=w)
            d.rounded_rectangle((57, 62, 71, 92), radius=5, fill=w)
        elif name == "clock":
            d.ellipse((18, 18, 110, 110), outline=w, width=10)
            d.line((64, 64, 64, 38), fill=w, width=10)
            d.line((64, 64, 86, 74), fill=w, width=10)
        elif name == "logpod":
            # Cocoon leaf / playtime log emblem
            d.ellipse((30, 18, 98, 106), outline=w, width=10)
            d.line((64, 32, 64, 106), fill=w, width=9)
            d.line((64, 58, 84, 44), fill=w, width=8)
            d.line((64, 76, 44, 62), fill=w, width=8)
        elif name == "picnic":
            # Framed photo gallery icon
            d.rounded_rectangle((18, 24, 110, 104), radius=16, outline=w, width=10)
            d.ellipse((36, 40, 54, 58), fill=w)
            d.polygon([(28, 92), (56, 62), (76, 80), (92, 66), (102, 92)], fill=w)
        elif name == "trophy":
            d.rounded_rectangle((36, 22, 92, 68), radius=14, fill=w)
            d.arc((18, 28, 46, 60), 90, 270, fill=w, width=8)
            d.arc((82, 28, 110, 60), 270, 90, fill=w, width=8)
            d.rectangle((56, 66, 72, 92), fill=w)
            d.rounded_rectangle((38, 90, 90, 104), radius=6, fill=w)
        elif name == "back":
            d.line((34, 64, 98, 64), fill=w, width=12)
            d.line((34, 64, 60, 38), fill=w, width=12)
            d.line((34, 64, 60, 90), fill=w, width=12)
        elif name == "sort":
            d.rounded_rectangle((22, 32, 106, 44), radius=6, fill=w)
            d.rounded_rectangle((34, 58, 94, 70), radius=6, fill=w)
            d.rounded_rectangle((48, 84, 80, 96), radius=6, fill=w)
        elif name == "zoom":
            d.line((44, 24, 44, 88), fill=w, width=10)
            d.polygon([(44, 16), (26, 40), (62, 40)], fill=w)
            d.line((84, 40, 84, 104), fill=w, width=10)
            d.polygon([(84, 112), (66, 88), (102, 88)], fill=w)
        elif name == "edit":
            d.rounded_rectangle((20, 24, 100, 104), radius=16, outline=w, width=10)
            d.line((54, 74, 102, 26), fill=w, width=12)
        elif name == "wifi":
            d.arc((14, 26, 114, 126), 224, 316, fill=w, width=11)
            d.arc((34, 46, 94, 106), 224, 316, fill=w, width=11)
            d.ellipse((55, 84, 73, 102), fill=w)
        elif name == "battery":
            d.rounded_rectangle((14, 36, 102, 92), radius=14, outline=w, width=9)
            d.rounded_rectangle((26, 48, 86, 80), radius=6, fill=w)
            d.rounded_rectangle((104, 52, 114, 76), radius=4, fill=w)
        elif name == "psvita":
            d.rounded_rectangle((10, 32, 118, 96), radius=30, outline=w, width=9)
            d.rounded_rectangle((36, 44, 92, 84), radius=8, fill=w)
            d.ellipse((19, 64, 31, 76), fill=w)
            d.ellipse((97, 64, 109, 76), fill=w)
        elif name == "psp":
            d.rounded_rectangle((10, 34, 118, 94), radius=26, outline=w, width=9)
            d.rounded_rectangle((34, 44, 94, 84), radius=6, fill=w2)
            d.ellipse((18, 56, 30, 68), fill=w)
            d.ellipse((98, 56, 110, 68), fill=w)
        elif name == "ps1":
            d.ellipse((20, 20, 108, 108), outline=w, width=10)
            d.ellipse((48, 48, 80, 80), outline=w, width=8)
            d.ellipse((58, 58, 70, 70), fill=w)
        elif name == "gba":
            d.rounded_rectangle((12, 34, 116, 94), radius=24, outline=w, width=9)
            d.rounded_rectangle((38, 44, 90, 84), radius=6, fill=w)
            d.line((20, 64, 32, 64), fill=w, width=6)
            d.line((26, 58, 26, 70), fill=w, width=6)
            d.ellipse((96, 54, 106, 64), fill=w)
            d.ellipse((100, 68, 110, 78), fill=w)
        elif name == "snes":
            d.rounded_rectangle((14, 38, 114, 90), radius=26, outline=w, width=9)
            d.line((28, 64, 48, 64), fill=w, width=7)
            d.line((38, 54, 38, 74), fill=w, width=7)
            d.ellipse((86, 50, 96, 60), fill=w)
            d.ellipse((96, 60, 106, 70), fill=w)
            d.ellipse((76, 60, 86, 70), fill=w)
            d.ellipse((86, 70, 96, 80), fill=w)
        elif name == "nes":
            d.rounded_rectangle((12, 38, 116, 90), radius=10, outline=w, width=9)
            d.line((24, 64, 46, 64), fill=w, width=7)
            d.line((35, 53, 35, 75), fill=w, width=7)
            d.ellipse((78, 62, 92, 76), fill=w)
            d.ellipse((96, 62, 110, 76), fill=w)
        elif name == "n64":
            d.rounded_rectangle((18, 28, 110, 68), radius=18, outline=w, width=9)
            d.rounded_rectangle((22, 58, 42, 104), radius=10, fill=w)
            d.rounded_rectangle((54, 60, 74, 106), radius=10, fill=w)
            d.rounded_rectangle((86, 58, 106, 104), radius=10, fill=w)
        elif name == "nds":
            # Dual-screen DS clamshell glyph
            d.rounded_rectangle((22, 16, 106, 60), radius=10, outline=w, width=8)
            d.rounded_rectangle((36, 24, 92, 52), radius=4, fill=w)
            d.rounded_rectangle((22, 68, 106, 112), radius=10, outline=w, width=8)
            d.rounded_rectangle((38, 76, 90, 104), radius=4, fill=w2)
        elif name == "n3ds":
            # Wide top screen + bottom screen 3DS glyph
            d.rounded_rectangle((16, 16, 112, 62), radius=12, outline=w, width=8)
            d.rounded_rectangle((28, 24, 100, 54), radius=5, fill=w)
            d.rounded_rectangle((22, 68, 106, 112), radius=12, outline=w, width=8)
            d.rounded_rectangle((40, 76, 88, 104), radius=4, fill=w2)
            d.ellipse((27, 82, 36, 91), fill=w)
        elif name == "dreamcast":
            d.arc((20, 20, 108, 108), 20, 320, fill=w, width=10)
            d.arc((36, 36, 92, 92), 60, 330, fill=w, width=9)
            d.ellipse((56, 56, 72, 72), fill=w)
        elif name == "pico8":
            # 4-pixel diamond cluster
            for dx, dy in [(0, -24), (-24, 0), (24, 0), (0, 24)]:
                d.rounded_rectangle((52 + dx, 52 + dy, 76 + dx, 76 + dy), radius=5, fill=w)
        else:
            d.rounded_rectangle((14, 34, 114, 94), radius=26, outline=w, width=9)
            d.line((28, 64, 48, 64), fill=w, width=7)
            d.line((38, 54, 38, 74), fill=w, width=7)
            d.ellipse((84, 52, 96, 64), fill=w)
            d.ellipse((96, 66, 108, 78), fill=w)

        img = img.resize((64, 64), Image.LANCZOS)
        img.save(ASSETS / "icons" / f"{name}.png", "PNG")


def gen_wallpapers():
    # Subtle Cocoon geometric diagonal-parallelogram wallpaper tiles (Light & Dark)
    for name, top_c, bot_c, tile_rgba in [
        ("wallpaper_light", (236, 241, 248), (223, 231, 242), (255, 255, 255, 95)),
        ("wallpaper_dark",  (22, 26, 36),    (30, 38, 54),    (255, 255, 255, 14)),
    ]:
        bg = make_gradient(480, 272, top_c, bot_c, diagonal=False)
        ov = Image.new("RGBA", (480, 272), (0, 0, 0, 0))
        d = ImageDraw.Draw(ov)
        for row in range(-1, 6):
            for col in range(-1, 8):
                ox = col * 84 + (row % 2) * 28
                oy = row * 72
                pts = [(ox + 16, oy), (ox + 68, oy), (ox + 52, oy + 50), (ox, oy + 50)]
                d.polygon(pts, fill=tile_rgba)
        bg = Image.alpha_composite(bg, ov)
        bg.convert("RGB").save(ASSETS / "placeholders" / f"{name}.png", "PNG")


def gen_placeholders():
    # Vibrant, playful, 100% original square placeholder game covers (256x256) and rich hero art (480x272)
    palettes = [
        ("vita_blue",  (44, 118, 245),  (110, 202, 255), (218, 244, 255), "horizon"),
        ("psp_slate",  (76, 98, 198),   (148, 166, 242), (232, 236, 255), "stripes"),
        ("ps1_amber",  (242, 126, 46),  (255, 198, 92),  (255, 240, 204), "sun"),
        ("gba_violet", (128, 76, 242),  (196, 134, 255), (242, 224, 255), "orbit"),
        ("snes_coral", (245, 76, 114),  (255, 152, 168), (255, 228, 234), "diamonds"),
        ("nes_mint",   (26, 198, 146),  (102, 238, 196), (222, 255, 244), "blocks"),
        ("n64_gold",   (238, 164, 34),  (255, 218, 98),  (255, 246, 208), "prism"),
        ("home_dark",  (24, 30, 44),    (50, 68, 110),   (120, 195, 255), "horizon"),
    ]
    for idx, (tag, c1, c2, accent, motif) in enumerate(palettes):
        # 256x256 crisp square art tile (NO generic grey silhouette!)
        cov = make_gradient(256, 256, c1, c2, diagonal=True)
        cov = draw_soft_orb(cov, 64 + (idx * 23) % 100, 68, 92, (*accent, 110))
        cov = draw_soft_orb(cov, 200, 204, 84, (255, 255, 255, 58))
        ov = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
        d = ImageDraw.Draw(ov)
        if motif == "horizon":
            d.polygon([(0, 196), (84, 118), (156, 178), (206, 134), (256, 186), (256, 256), (0, 256)], fill=(255, 255, 255, 72))
            d.ellipse((158, 44, 214, 100), fill=(255, 255, 255, 220))
        elif motif == "stripes":
            for k in range(4):
                y0 = 44 + k * 44
                d.polygon([(20, y0 + 28), (236, y0 - 8), (236, y0 + 18), (20, y0 + 54)], fill=(255, 255, 255, 55 + k * 20))
        elif motif == "sun":
            d.ellipse((58, 58, 198, 198), fill=(255, 255, 255, 80))
            d.ellipse((86, 86, 170, 170), fill=(255, 255, 255, 215))
            d.rectangle((0, 182, 256, 256), fill=(255, 255, 255, 56))
        elif motif == "orbit":
            d.arc((28, 72, 228, 184), 0, 360, fill=(255, 255, 255, 195), width=10)
            d.ellipse((88, 88, 168, 168), fill=(255, 255, 255, 225))
            d.ellipse((188, 82, 212, 106), fill=(255, 255, 255, 240))
        elif motif == "diamonds":
            for cx, cy, r, a in [(128, 128, 78, 70), (128, 128, 48, 210)]:
                d.polygon([(cx, cy - r), (cx + r, cy), (cx, cy + r), (cx - r, cy)], fill=(255, 255, 255, a))
        elif motif == "blocks":
            for rx, ry, sz, a in [(44, 52, 64, 180), (124, 52, 64, 95), (84, 132, 64, 215), (164, 132, 52, 130)]:
                d.rounded_rectangle((rx, ry, rx + sz, ry + sz), radius=16, fill=(255, 255, 255, a))
        else:
            d.polygon([(128, 38), (218, 196), (38, 196)], fill=(255, 255, 255, 95))
            d.polygon([(128, 72), (186, 178), (70, 178)], fill=(255, 255, 255, 215))
        cov = Image.alpha_composite(cov, ov)
        cov.convert("RGB").save(ASSETS / "placeholders" / f"cover_{tag}.png", "PNG")

        # 480x272 rich scenic hero backdrop
        hero = make_gradient(480, 272, c1, c2, diagonal=True)
        hero = draw_soft_orb(hero, 110 + idx * 32, 82, 124, (*accent, 135))
        hero = draw_soft_orb(hero, 372 - idx * 18, 190, 136, (255, 255, 255, 75))
        hov = Image.new("RGBA", (480, 272), (0, 0, 0, 0))
        hd = ImageDraw.Draw(hov)
        hd.polygon([(0, 224), (132, 144), (242, 206), (356, 126), (480, 204), (480, 272), (0, 272)], fill=(255, 255, 255, 42))
        hero = Image.alpha_composite(hero, hov)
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
    gen_wallpapers()
    gen_placeholders()
    gen_audio()
    print("Generated Cocoon-styled procedural placeholder assets, icons, wallpapers, and SFX.")
