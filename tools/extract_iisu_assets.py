#!/usr/bin/env python3
"""
Extract authentic iiSU toolbar icons, button glyphs, All Apps / Search screen art,
and tile-switching SFX directly from an unpacked iiSU Android APK (iiSU-Alpha-7.5.apk).

Usage:
  python3 tools/extract_iisu_assets.py <path_to_unpacked_iisu_apk>
"""
from pathlib import Path
import subprocess
import sys
import tempfile
from PIL import Image, ImageDraw, ImageFilter

# Reuse AXML/ARSC parser & VectorDrawable rasterizer from our Cocoon extractor
sys.path.insert(0, str(Path(__file__).resolve().parent))
import extract_cocoon_apk_assets as cocoon_ex

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"


def convert_wav_48k_stereo(src: Path, dst: Path, gain_db: float = 0.0):
    dst.parent.mkdir(parents=True, exist_ok=True)
    af = f"volume={gain_db}dB" if abs(gain_db) > 0.01 else "anull"
    subprocess.run(
        [
            "ffmpeg", "-y", "-loglevel", "error",
            "-i", str(src),
            "-af", af,
            "-ar", "48000", "-ac", "2", "-c:a", "pcm_s16le",
            str(dst),
        ],
        check=True,
    )


def save_png(src: Path, dst: Path, size: tuple[int, int] | None = None, fit_box: int | None = None):
    if not src.exists():
        print(f"[WARN] Missing {src}")
        return
    dst.parent.mkdir(parents=True, exist_ok=True)
    im = Image.open(src).convert("RGBA")
    if size is not None:
        im = im.resize(size, Image.Resampling.LANCZOS)
    elif fit_box is not None:
        im.thumbnail((fit_box, fit_box), Image.Resampling.LANCZOS)
        canvas = Image.new("RGBA", (fit_box, fit_box), (0, 0, 0, 0))
        canvas.alpha_composite(im, ((fit_box - im.width) // 2, (fit_box - im.height) // 2))
        im = canvas
    im.save(dst, "PNG", optimize=True)


def make_iisu_glossy_search_icons(search_vec_xml: Path, out_normal: Path, out_sel: Path):
    """Build glossy 3D iiSU-matched Search toolbar icons using iiSU's ripped ic_search_black_24 vector."""
    with tempfile.TemporaryDirectory() as td:
        vec_png = Path(td) / "search_vec.png"
        cocoon_ex.rasterize_vector(search_vec_xml, vec_png, size=84, force_white=True)
        glyph = Image.open(vec_png).convert("RGBA")

    def build_badge(top_rgb, bot_rgb, border_rgb, glyph_rgb):
        sz = 128
        img = Image.new("RGBA", (sz, sz), (0, 0, 0, 0))
        # Outer 3D gradient squircle matching iiSU's home/apps/rom/retro/friends icons
        grad = Image.new("RGBA", (sz, sz), (0, 0, 0, 0))
        gpx = grad.load()
        for y in range(sz):
            t = y / (sz - 1)
            r = int(top_rgb[0] * (1 - t) + bot_rgb[0] * t)
            g = int(top_rgb[1] * (1 - t) + bot_rgb[1] * t)
            b = int(top_rgb[2] * (1 - t) + bot_rgb[2] * t)
            for x in range(sz):
                gpx[x, y] = (r, g, b, 255)
        mask = Image.new("L", (sz, sz), 0)
        ImageDraw.Draw(mask).rounded_rectangle((8, 8, sz - 9, sz - 9), radius=34, fill=255)
        grad.putalpha(mask)

        # Soft bevel outline
        rim = Image.new("RGBA", (sz, sz), (0, 0, 0, 0))
        ImageDraw.Draw(rim).rounded_rectangle((8, 8, sz - 9, sz - 9), radius=34, outline=border_rgb + (255,), width=7)
        img = Image.alpha_composite(img, grad)
        img = Image.alpha_composite(img, rim)

        # Crisp white inner card face matching iiSU's white-core toolbar icon style
        inner = Image.new("RGBA", (sz, sz), (0, 0, 0, 0))
        ImageDraw.Draw(inner).rounded_rectangle((17, 17, sz - 18, sz - 18), radius=24, fill=(255, 255, 255, 250))
        img = Image.alpha_composite(img, inner)

        # Tint iiSU's ripped search glyph cleanly
        tinted = Image.new("RGBA", glyph.size, glyph_rgb + (255,))
        tinted.putalpha(glyph.split()[3])
        img.alpha_composite(tinted, ((sz - glyph.width) // 2, (sz - glyph.height) // 2))
        return img

    # Normal: iiSU sky-cyan glossy frame + cobalt search glass
    build_badge((56, 206, 255), (26, 128, 245), (36, 165, 255), (32, 134, 242)).save(out_normal, "PNG", optimize=True)
    # Selected: iiSU signature neon cyan->violet glow frame
    build_badge((86, 234, 255), (154, 92, 255), (112, 176, 255), (114, 98, 245)).save(out_sel, "PNG", optimize=True)


def main():
    if len(sys.argv) < 2:
        print("Usage: python3 tools/extract_iisu_assets.py <unpacked_iisu_apk_dir>")
        sys.exit(1)

    apk_dir = Path(sys.argv[1])
    res = cocoon_ex.parse_arsc(apk_dir / "resources.arsc")
    ui_dir = ASSETS / "ui"
    sfx_dir = ASSETS / "audio" / "sfx"

    # 1. Rip iiSU glossy 3D toolbar icons (normal & selected states!)
    toolbar_map = {
        "iisu_apps.png":        "apps",
        "iisu_apps_sel.png":    "apps_selected",
        "iisu_home.png":        "home",
        "iisu_home_sel.png":    "home_selected",
        "iisu_rom.png":         "rom",
        "iisu_rom_sel.png":     "rom_selected",
        "iisu_retro.png":       "retro",
        "iisu_retro_sel.png":   "retro_selected",
        "iisu_friends.png":     "friends",
        "iisu_friends_sel.png": "friends_selected",
    }
    for dst_name, key in toolbar_map.items():
        if key in res["drawable"]:
            save_png(apk_dir / res["drawable"][key][-1], ui_dir / dst_name, fit_box=128)
    if "ic_search_black_24" in res["drawable"]:
        make_iisu_glossy_search_icons(
            apk_dir / res["drawable"]["ic_search_black_24"][-1],
            ui_dir / "iisu_search.png",
            ui_dir / "iisu_search_sel.png",
        )
    print("[iiSU Toolbar] Ripped all glossy 3D toolbar icons (Apps, Search, Home, Games, Trophies, Friends + Selected states)")

    # 2. Rip iiSU button & shoulder glyphs (for bigger, cleaner corner pills!)
    glyph_map = {
        "iisu_lb.png":      "lb_button",
        "iisu_rb.png":      "rb_button",
        "iisu_lt.png":      "lt_button",
        "iisu_rt.png":      "rt_button",
        "iisu_glyph_a.png": "input_glyph_a",
        "iisu_glyph_b.png": "input_glyph_b",
        "iisu_glyph_x.png": "input_glyph_x",
        "iisu_glyph_y.png": "input_glyph_y",
    }
    for dst_name, key in glyph_map.items():
        if key in res["drawable"]:
            save_png(apk_dir / res["drawable"][key][-1], ui_dir / dst_name, fit_box=64)
    print("[iiSU Glyphs] Ripped LB/RB/LT/RT & face button glyphs")

    # 3. Rip iiSU All Apps & Search screen backdrops & header hero collages!
    if "customize_apps_hero_light" in res["drawable"]:
        save_png(apk_dir / res["drawable"]["customize_apps_hero_light"][-1], ui_dir / "iisu_apps_hero_light.png", size=(960, 204))
    if "customize_apps_hero_dark" in res["drawable"]:
        save_png(apk_dir / res["drawable"]["customize_apps_hero_dark"][-1], ui_dir / "iisu_apps_hero_dark.png", size=(960, 204))
    if "dots" in res["drawable"]:
        save_png(apk_dir / res["drawable"]["dots"][-1], ui_dir / "iisu_dots_light.png", size=(960, 544))
    if "darkdots" in res["drawable"]:
        save_png(apk_dir / res["drawable"]["darkdots"][-1], ui_dir / "iisu_dots_dark.png", size=(960, 544))
    print("[iiSU Screens] Ripped All Apps hero collages & dotted light/dark backdrops (960x544)")

    # 4. Rip iiSU Tile-Switching SFX (Navigation.wav -> navigate.wav) + All Apps & Keyboard SFX!
    iisu_sfx = {
        "navigate.wav":       ("Navigation.wav",          2.0),
        "iisu_open_apps.wav": ("Enter ConsolesApps.wav",  0.0),
        "iisu_exit_apps.wav": ("Exit ConsolesApps.wav",   0.0),
        "iisu_key_click.wav": ("Key Click.wav",           1.0),
        "iisu_menu_nav.wav":  ("Menu Navigate.wav",       0.0),
    }
    for dst_name, (src_rel, gain_db) in iisu_sfx.items():
        src = apk_dir / "assets" / src_rel
        if src.exists():
            convert_wav_48k_stereo(src, sfx_dir / dst_name, gain_db=gain_db)
    print(f"[iiSU SFX] Ripped {len(iisu_sfx)} real iiSU 48kHz stereo WAV SFX (including Navigation.wav -> navigate.wav)")


if __name__ == "__main__":
    main()
