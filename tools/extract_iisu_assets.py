#!/usr/bin/env python3
"""
Extract iiSU toolbar icons, status and window graphics, and interface SFX directly from an unpacked iiSU Android APK (iiSU-Alpha-7.5.apk).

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


def extract_window_art(apk_dir: Path, res: dict, ui_dir: Path):
    # Native Vita windows share the Android components. Keep copies small enough
    # to preload alongside the common surfaces at boot.
    drawable = res["drawable"]

    def source(name):
        return apk_dir / drawable[name][-1]

    for mode in ("light", "dark"):
        dark = mode == "dark"
        for key, name, size in (
            ("detail", "detaildarkdots" if dark else "detaildots", (480, 272)),
            ("card", "media_card_dark" if dark else "media_card", (388, 218)),
            ("stack", "media_card_dark_combined" if dark else "media_card_combined", (300, 174)),
            ("platforms", f"customize_platforms_hero_{mode}", (640, 174)),
            ("source", f"iidb_source_dots_{mode}", (480, 150)),
            ("theme", f"theme_reimagined_preview_{mode}", (640, 360)),
            ("layout", f"layout_mode_standard_{mode}", (128, 128)),
        ):
            save_png(source(name), ui_dir / f"iisu_{key}_{mode}.png", size=size)

    for name, size in (("no_rom_icon", 160), ("no_console_icon", 160), ("no_folder_icon", 160),
                       ("scraper_folder", 96), ("bell_icon", 64), ("flat_friends", 80)):
        save_png(source(name), ui_dir / f"iisu_{name}.png", fit_box=size)
    save_png(apk_dir / "assets/iiSu/xmb-controller.png", ui_dir / "iisu_controller.png", fit_box=112)
    for name, key in (("keyboard", "ic_keyboard_black_24dp"), ("back", "ic_arrow_back_black_24"),
                      ("wifi", "ic_wifi_status"), ("camera", "ic_image_widget_camera"),
                      ("clear", "ic_clear_black_24"), ("clock", "ic_clock_black_24dp"),
                      ("play", "expand_circle_right_24")):
        cocoon_ex.rasterize_vector(source(key), ui_dir / f"iisu_{name}.png", size=64, force_white=True)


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

    # White status artwork can be tinted by the launcher in either theme.
    for key in ("battery_10", "battery_20", "battery_50", "battery_80", "battery_100",
                "battery_charging_10", "battery_charging_30", "battery_charging_50",
                "battery_charging_80", "battery_100_charged", "flat_home", "flat_apps",
                "flat_rom", "flat_retro"):
        paths = res["drawable"].get(key)
        if paths:
            save_png(apk_dir / paths[-1], ui_dir / f"iisu_{key}.png", fit_box=80)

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

    # Keep one small collage per screen and theme. Dotted backgrounds are shared.
    for theme in ("light", "dark"):
        for screen in ("apps", "games", "home"):
            paths = res["drawable"].get(f"customize_{screen}_hero_{theme}")
            if paths:
                save_png(apk_dir / paths[-1], ui_dir / f"iisu_{screen}_hero_{theme}.png", size=(960, 204))
        dots = res["drawable"].get("darkdots" if theme == "dark" else "dots")
        if dots:
            save_png(apk_dir / dots[-1], ui_dir / f"iisu_dots_{theme}.png", size=(960, 544))

    extract_window_art(apk_dir, res, ui_dir)

    # 4. Rip iiSU Tile-Switching SFX (Navigation.wav -> navigate.wav) + All Apps & Keyboard SFX!
    iisu_sfx = {
        "navigate.wav":       ("Navigation.wav",          2.0),
        "iisu_open_apps.wav": ("Enter ConsolesApps.wav",  0.0),
        "iisu_exit_apps.wav": ("Exit ConsolesApps.wav",   0.0),
        "iisu_key_click.wav": ("Key Click.wav",           1.0),
        "iisu_menu_nav.wav":  ("Menu Navigate.wav",       0.0),
        "iisu_open.wav":      ("Open.wav",              0.0),
        "iisu_close.wav":     ("Close.wav",             0.0),
        "iisu_friends.wav":   ("Friends Tab.wav",       0.0),
        "iisu_context.wav":   ("Open ContextMenu.wav",  0.0),
        "iisu_app.wav":       ("Open App.wav",          0.0),
        "iisu_rom.wav":       ("Open Rom.wav",          0.0),
        "iisu_game.wav":      ("Open AppRom.wav",       0.0),
    }
    converted = 0
    for dst_name, (src_rel, gain_db) in iisu_sfx.items():
        src = apk_dir / "assets" / src_rel
        if src.exists():
            convert_wav_48k_stereo(src, sfx_dir / dst_name, gain_db=gain_db)
            converted += 1
        else:
            print(f"[WARN] Missing {src}")
    print(f"[iiSU SFX] Converted {converted}/{len(iisu_sfx)} clips to 48 kHz stereo")


if __name__ == "__main__":
    main()
