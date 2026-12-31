#!/usr/bin/env python3
"""
Extract real Cocoon UI assets, VectorDrawable icons, Nunito fonts, OGG->WAV SFX,
tile frames, shadows, pod artwork, and wallpapers directly from an unpacked
Cocoon Android APK (cocoon-beta-3-13.apk).

Usage:
  python3 tools/extract_cocoon_apk_assets.py <path_to_unpacked_apk>
"""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from PIL import Image, ImageDraw, ImageEnhance

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"
SCE_SYS = ROOT / "sce_sys"


def read_string_pool(data: bytes, off: int):
    _, hdr_size, chunk_size = struct.unpack_from("<HHI", data, off)
    str_cnt, _, flags, str_start, _ = struct.unpack_from("<IIIII", data, off + 8)
    utf8 = bool(flags & (1 << 8))
    out = []
    for i in range(str_cnt):
        so = struct.unpack_from("<I", data, off + hdr_size + i * 4)[0]
        p = off + str_start + so
        if utf8:
            c1 = data[p]; p += 1
            if c1 & 0x80: p += 1
            b1 = data[p]; p += 1
            if b1 & 0x80:
                b1 = ((b1 & 0x7F) << 8) | data[p]; p += 1
            out.append(data[p:p + b1].decode("utf-8", errors="replace"))
        else:
            c1 = struct.unpack_from("<H", data, p)[0]; p += 2
            if c1 & 0x8000:
                c1 = ((c1 & 0x7FFF) << 16) | struct.unpack_from("<H", data, p)[0]; p += 2
            out.append(data[p:p + c1 * 2].decode("utf-16-le", errors="replace"))
    return out, off + chunk_size


def parse_arsc(arsc_path: Path):
    data = arsc_path.read_bytes()
    gs, pos = read_string_pool(data, 12)
    _, hs, cs = struct.unpack_from("<HHI", data, pos)
    ts_off, _, ks_off = struct.unpack_from("<III", data, pos + 268)
    ts, _ = read_string_pool(data, pos + ts_off)
    ks, _ = read_string_pool(data, pos + ks_off)
    p = pos + hs
    end = pos + cs
    res = {"drawable": {}, "raw": {}, "font": {}, "mipmap": {}}
    while p < end:
        ct, chs, csz = struct.unpack_from("<HHI", data, p)
        if csz == 0:
            break
        if ct == 0x0201:
            tid = data[p + 8]
            ec, es = struct.unpack_from("<II", data, p + 12)
            tname = ts[tid - 1] if 0 < tid <= len(ts) else ""
            if tname in res:
                for i in range(ec):
                    eo = struct.unpack_from("<I", data, p + chs + i * 4)[0]
                    if eo == 0xFFFFFFFF:
                        continue
                    ep = p + es + eo
                    esz, ef, ki = struct.unpack_from("<HHI", data, ep)
                    if not (ef & 1):
                        _, _, vt, vd = struct.unpack_from("<HBBI", data, ep + esz)
                        if vt == 3 and vd < len(gs) and gs[vd].startswith("res/"):
                            res[tname].setdefault(ks[ki], []).append(gs[vd])
        p += csz
    return res


def decode_axml_vector_to_svg(xml_bytes: bytes, force_white: bool = True) -> str:
    """Decode Android Binary AXML VectorDrawable into clean SVG text."""
    pos = 8
    strings = []
    vw, vh = 24.0, 24.0
    svg_elems = []
    group_stack = []

    def f32(raw_u32: int) -> float:
        return struct.unpack("<f", struct.pack("<I", raw_u32))[0]

    def hex_color(raw_u32: int) -> tuple[str, float]:
        a = ((raw_u32 >> 24) & 0xFF) / 255.0
        r = (raw_u32 >> 16) & 0xFF
        g = (raw_u32 >> 8) & 0xFF
        b = raw_u32 & 0xFF
        return f"#{r:02x}{g:02x}{b:02x}", a

    while pos + 8 <= len(xml_bytes):
        ct, chs, csz = struct.unpack_from("<HHI", xml_bytes, pos)
        if csz == 0:
            break
        if ct == 0x0001:  # RES_STRING_POOL_TYPE
            strings, _ = read_string_pool(xml_bytes, pos)
        elif ct == 0x0102:  # START_ELEMENT
            name_idx = struct.unpack_from("<I", xml_bytes, pos + 20)[0]
            attr_start, attr_size, attr_cnt = struct.unpack_from("<HHH", xml_bytes, pos + 24)
            tag = strings[name_idx] if name_idx < len(strings) else ""
            attrs = {}
            ap = pos + 16 + attr_start
            for _ in range(attr_cnt):
                _, aname_idx, raw_val_idx, _, vtype, vdata = struct.unpack_from("<IIIHBB", xml_bytes, ap)
                # Note: attribute struct is 20 bytes: ns(4), name(4), rawVal(4), size(2), res0(1), dataType(1), data(4)
                _, aname_idx, raw_val_idx, _, _, vtype, vdata = struct.unpack_from("<IIIHBBI", xml_bytes, ap)
                aname = strings[aname_idx] if aname_idx < len(strings) else ""
                if vtype == 3 and vdata < len(strings):
                    attrs[aname] = ("str", strings[vdata])
                elif raw_val_idx != 0xFFFFFFFF and raw_val_idx < len(strings):
                    attrs[aname] = ("str", strings[raw_val_idx])
                elif vtype == 4:  # TYPE_FLOAT
                    attrs[aname] = ("float", f32(vdata))
                elif vtype in (0x1C, 0x1D, 0x1E, 0x1F):  # COLOR
                    attrs[aname] = ("color", vdata)
                elif vtype in (0x10, 0x11):  # INT
                    attrs[aname] = ("int", vdata)
                ap += attr_size

            if tag == "vector":
                if "viewportWidth" in attrs and attrs["viewportWidth"][0] == "float":
                    vw = attrs["viewportWidth"][1]
                if "viewportHeight" in attrs and attrs["viewportHeight"][0] == "float":
                    vh = attrs["viewportHeight"][1]
            elif tag == "group":
                tx = attrs.get("translateX", ("float", 0.0))[1]
                ty = attrs.get("translateY", ("float", 0.0))[1]
                sx = attrs.get("scaleX", ("float", 1.0))[1]
                sy = attrs.get("scaleY", ("float", 1.0))[1]
                rot = attrs.get("rotation", ("float", 0.0))[1]
                px = attrs.get("pivotX", ("float", 0.0))[1]
                py = attrs.get("pivotY", ("float", 0.0))[1]
                tf = []
                if tx or ty: tf.append(f"translate({tx},{ty})")
                if rot: tf.append(f"rotate({rot},{px},{py})")
                if sx != 1.0 or sy != 1.0:
                    if px or py: tf.append(f"translate({px},{py}) scale({sx},{sy}) translate({-px},{-py})")
                    else: tf.append(f"scale({sx},{sy})")
                svg_elems.append(f'<g transform="{" ".join(tf)}">' if tf else "<g>")
                group_stack.append("g")
            elif tag == "path":
                pdata = attrs.get("pathData", ("str", ""))[1]
                if pdata:
                    fill_attr = 'fill="none"'
                    if "fillColor" in attrs:
                        if force_white:
                            _, a = hex_color(attrs["fillColor"][1]) if attrs["fillColor"][0] == "color" else ("#ffffff", 1.0)
                            if a > 0.01:
                                fill_attr = f'fill="#ffffff" fill-opacity="{a:.3f}"'
                        else:
                            if attrs["fillColor"][0] == "color":
                                col, a = hex_color(attrs["fillColor"][1])
                                fill_attr = f'fill="{col}" fill-opacity="{a:.3f}"'
                            else:
                                fill_attr = 'fill="#ffffff"'
                    if "fillAlpha" in attrs and attrs["fillAlpha"][0] == "float":
                        fill_attr += f' opacity="{attrs["fillAlpha"][1]:.3f}"'
                    if "fillType" in attrs and attrs["fillType"][1] == 1:
                        fill_attr += ' fill-rule="evenodd"'

                    stroke_attr = ""
                    if "strokeColor" in attrs or "strokeWidth" in attrs:
                        sw = attrs.get("strokeWidth", ("float", 1.0))[1]
                        if sw > 0.001:
                            sa = 1.0
                            scol = "#ffffff"
                            if "strokeColor" in attrs and attrs["strokeColor"][0] == "color":
                                scol, sa = hex_color(attrs["strokeColor"][1])
                                if force_white:
                                    scol = "#ffffff"
                            if sa > 0.01:
                                cap_map = {0: "butt", 1: "round", 2: "square"}
                                join_map = {0: "miter", 1: "round", 2: "bevel"}
                                cap = cap_map.get(attrs.get("strokeLineCap", ("int", 0))[1], "round")
                                join = join_map.get(attrs.get("strokeLineJoin", ("int", 0))[1], "round")
                                stroke_attr = (
                                    f' stroke="{scol}" stroke-opacity="{sa:.3f}"'
                                    f' stroke-width="{sw:.3f}" stroke-linecap="{cap}" stroke-linejoin="{join}"'
                                )
                    svg_elems.append(f'<path d="{pdata}" {fill_attr}{stroke_attr}/>')
        elif ct == 0x0103:  # END_ELEMENT
            name_idx = struct.unpack_from("<I", xml_bytes, pos + 20)[0]
            tag = strings[name_idx] if name_idx < len(strings) else ""
            if tag == "group" and group_stack:
                group_stack.pop()
                svg_elems.append("</g>")
        pos += csz

    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {vw} {vh}" width="128" height="128">\n'
        + "\n".join(svg_elems)
        + "\n</svg>\n"
    )


def rasterize_vector(xml_path: Path, out_png: Path, size: int = 128, force_white: bool = True):
    svg = decode_axml_vector_to_svg(xml_path.read_bytes(), force_white=force_white)
    with tempfile.NamedTemporaryFile("w", suffix=".svg", delete=False) as tf:
        tf.write(svg)
        tmp_svg = Path(tf.name)
    try:
        subprocess.run(
            ["rsvg-convert", "-w", str(size), "-h", str(size), str(tmp_svg), "-o", str(out_png)],
            check=True,
        )
    finally:
        tmp_svg.unlink(missing_ok=True)


def convert_ogg_to_wav(ogg_path: Path, wav_path: Path, gain_db: float = 0.0):
    cmd = [
        "ffmpeg", "-y", "-loglevel", "error",
        "-i", str(ogg_path),
    ]
    if abs(gain_db) > 0.01:
        cmd += ["-af", f"volume={gain_db:.1f}dB"]
    cmd += [
        "-ar", "48000", "-ac", "2", "-sample_fmt", "s16",
        "-fflags", "+bitexact",
        str(wav_path),
    ]
    subprocess.run(cmd, check=True)


def generate_cocoon_cursor_textures(out_dir: Path):
    """Generate crisp 256x256 SDF-antialiased Cocoon cursor textures matching ref_previews/cursor.png.
    Pure white RGB with subtle vertical luminance gradient (bright top -> rich bottom) and smooth
    Gaussian outer glow halo so tinting by any accent renders Cocoon's exact cursor in 1 GPU quad!
    """
    import math
    from PIL import ImageFilter

    N = 256
    # Tile region sits inside [pad .. N-pad] so outer glow halo fits with zero clipping!
    # When drawing around a tile rect `tile`, draw cursor texture at:
    #   x = tile.x - tile.w * 0.18, y = tile.y - tile.h * 0.18, w = tile.w * 1.36, h = tile.h * 1.36
    # -> inner tile spans 1 / 1.36 = 73.53% of N -> half-size = 94.1 px around center 128.
    cx = cy = N * 0.5
    half_tile = N * (0.5 / 1.36)  # ~94.12px (exact tile outer edge)
    tile_rad = half_tile * 0.42   # matches tile.w * 0.21 corner radius!

    def sd_rounded_box(px, py, bx, by, r):
        qx = abs(px) - bx + r
        qy = abs(py) - by + r
        return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - r

    # 1. Outlined / Animated Cursor (thick lush glowing rounded ring hugging the tile!)
    stroke_w = 10.5
    ring_expand = 3.0  # center of ring sits slightly outside tile edge
    bx = half_tile + ring_expand
    by = half_tile + ring_expand
    rr = tile_rad + ring_expand

    ring_mask = Image.new("L", (N, N), 0)
    glow_mask = Image.new("L", (N, N), 0)
    rp = ring_mask.load()
    gp = glow_mask.load()

    for y in range(N):
        dy = y + 0.5 - cy
        for x in range(N):
            dx = x + 0.5 - cx
            d = abs(sd_rounded_box(dx, dy, bx, by, rr))
            # Crisp AA ring alpha
            a = max(0.0, min(1.0, (stroke_w * 0.5 + 0.8 - d) / 1.6))
            if a > 0.0:
                rp[x, y] = int(a * 255)
            # Soft outer glow seed
            ga = max(0.0, min(1.0, (stroke_w * 0.5 + 2.5 - d) / 3.0))
            if ga > 0.0:
                gp[x, y] = int(ga * 255)

    glow_blur = glow_mask.filter(ImageFilter.GaussianBlur(radius=9.0))
    out_outlined = Image.new("RGBA", (N, N), (255, 255, 255, 0))
    op = out_outlined.load()
    gbp = glow_blur.load()
    for y in range(N):
        # Subtle vertical luminance shading (brighter top -> richer bottom, matching cursor.png!)
        vshade = 1.0 - 0.14 * (y / float(N - 1))
        rgb = int(255 * vshade)
        for x in range(N):
            ra = rp[x, y] / 255.0
            ga = (gbp[x, y] / 255.0) * 0.62
            alpha = min(1.0, ra + ga * (1.0 - ra))
            if alpha > 0.002:
                # Top highlight slightly brighter white on the core ring
                c = int(min(255, rgb + ra * 14 * (1.0 - y / float(N))))
                op[x, y] = (c, c, c, int(alpha * 255))
    out_outlined.save(out_dir / "cursor_outlined.png", "PNG", optimize=True)

    # 2. Corner Arcs Cursor (4 smooth thick curved quarter-circle arcs with rounded pill caps!)
    cmask = Image.new("L", (N, N), 0)
    cglow = Image.new("L", (N, N), 0)
    cp = cmask.load()
    cgp = cglow.load()

    # Gap half-width along straight edges so each corner arc spans ~28% of side length with pill caps!
    gap_half = bx * 0.34
    for y in range(N):
        dy = y + 0.5 - cy
        for x in range(N):
            dx = x + 0.5 - cx
            adx = abs(dx)
            ady = abs(dy)
            # Distance to the rounded box perimeter
            d_ring = abs(sd_rounded_box(dx, dy, bx, by, rr))
            # Distance to the 4 corner regions (outside central cross gap)
            if adx >= gap_half and ady >= gap_half:
                d = d_ring
            else:
                # Round pill caps at the 8 arc endpoints!
                # Endpoints are at (±gap_half, ±by) and (±bx, ±gap_half)
                d_cap1 = math.hypot(adx - gap_half, ady - by)
                d_cap2 = math.hypot(adx - bx, ady - gap_half)
                d = min(d_cap1, d_cap2)

            a = max(0.0, min(1.0, (stroke_w * 0.52 + 0.8 - d) / 1.6))
            if a > 0.0:
                cp[x, y] = int(a * 255)
            ga = max(0.0, min(1.0, (stroke_w * 0.52 + 2.5 - d) / 3.0))
            if ga > 0.0:
                cgp[x, y] = int(ga * 255)

    cglow_blur = cglow.filter(ImageFilter.GaussianBlur(radius=9.0))
    out_corners = Image.new("RGBA", (N, N), (255, 255, 255, 0))
    cop = out_corners.load()
    cgbp = cglow_blur.load()
    for y in range(N):
        vshade = 1.0 - 0.14 * (y / float(N - 1))
        rgb = int(255 * vshade)
        for x in range(N):
            ra = cp[x, y] / 255.0
            ga = (cgbp[x, y] / 255.0) * 0.62
            alpha = min(1.0, ra + ga * (1.0 - ra))
            if alpha > 0.002:
                c = int(min(255, rgb + ra * 14 * (1.0 - y / float(N))))
                cop[x, y] = (c, c, c, int(alpha * 255))
    out_corners.save(out_dir / "cursor_corners.png", "PNG", optimize=True)


def pick_largest(apk_dir: Path, candidates: list[str]) -> Path:
    best = None
    best_sz = -1
    for rel in candidates:
        p = apk_dir / rel
        if p.exists() and p.stat().st_size > best_sz:
            best = p
            best_sz = p.stat().st_size
    return best


def main():
    if len(sys.argv) < 2:
        print("Usage: extract_cocoon_apk_assets.py <unpacked_apk_dir>", file=sys.stderr)
        sys.exit(1)
    apk_dir = Path(sys.argv[1])
    res = parse_arsc(apk_dir / "resources.arsc")

    for d in [ASSETS / "fonts", ASSETS / "icons", ASSETS / "ui", ASSETS / "ui" / "folders", ASSETS / "placeholders", ASSETS / "audio" / "sfx", SCE_SYS / "livearea" / "contents"]:
        d.mkdir(parents=True, exist_ok=True)

    # 1. Real Cocoon Fonts (Nunito Semibold + Nunito ExtraBold)
    reg_font = apk_dir / res["font"]["nunito_semibold"][0]
    bold_font = apk_dir / res["font"]["nunito_extrabold"][0]
    (ASSETS / "fonts" / "ui_regular.ttf").write_bytes(reg_font.read_bytes())
    (ASSETS / "fonts" / "ui_bold.ttf").write_bytes(bold_font.read_bytes())
    print(f"[Fonts] Extracted Nunito Semibold ({reg_font.name}) & ExtraBold ({bold_font.name})")

    # 2. Real Cocoon Audio SFX (OGG -> native PS Vita 48kHz stereo 16-bit PCM WAV)
    sfx_map = {
        "navigate":               ("sfx_navigate",               4.5),  # crisp cursor tick (+4.5dB lift from -14.2dB)
        "pop":                    ("sfx_pop",                    0.0),
        "select":                 ("sfx_select",                 0.0),
        "back":                   ("sfx_back",                   0.0),
        "folder_open":            ("sfx_folder_open",            0.0),
        "launch":                 ("sfx_game_launch",            0.0),
        "zoom_in":                ("sfx_grid_zoom_in",           0.0),
        "zoom_out":               ("sfx_grid_zoom_out",          0.0),
        "toggle":                 ("sfx_toggle_on",              0.0),
        "toggle_off":             ("sfx_toggle_off",             0.0),
        "context_menu":           ("sfx_context_menu",           0.0),
        "start_modal_open":       ("sfx_start_modal_open",       1.5),
        "status_open":            ("sfx_status_open",            0.0),
        "status_close":           ("sfx_status_close",           0.0),
        "open_edit":              ("sfx_open_edit",              0.0),
        "favorite":               ("sfx_favorite",               0.0),
        "hero_info_on":           ("sfx_hero_info_on",           0.0),
        "hero_info_off":          ("sfx_hero_info_off",          0.0),
        "hero_info_tab":          ("sfx_hero_info_change_tab",   3.0),
        "page_change":            ("sfx_page_change",            0.0),
        "pickup":                 ("sfx_reorder_pickup",         0.0),
        "place":                  ("sfx_reorder_place",          0.0),
        "slider_up":              ("sfx_slider_increase",        0.0),
        "slider_down":            ("sfx_slider_decrease",        0.0),
        "saving":                 ("sfx_saving",                 0.0),
        "saving_end":             ("sfx_saving_end",             0.0),
        "download_complete":      ("sfx_download_complete",      0.0),
        "window_item_pop":        ("sfx_window_item_pop",        0.0),
        # Silk Pod authentic SFX!
        "silk_cursor":            ("sfx_silk_cursor",            2.0),
        "silk_select":            ("sfx_silk_select",            0.0),
        "silk_back":              ("sfx_silk_back",              0.0),
        "silk_carousel":          ("sfx_silk_carousel_move",     0.0),
        "silk_downloading":       ("sfx_silk_downloading",       0.0),
        "silk_download_complete": ("sfx_silk_download_complete", 0.0),
        "silk_like":              ("sfx_silk_like",              0.0),
        "silk_search":            ("sfx_silk_open_search",       0.0),
        # Boot / Loading / Pod-specific authentic SFX!
        "load":                   ("sfx_load",                   0.0),
        "source_loading":         ("sfx_source_loading",         0.0),
        "source_loading_complete":("sfx_source_loading_complete",0.0),
        "item_animate_in":        ("sfx_item_animate_in",        0.0),
        "log_cursor":             ("log_cursor",                 2.0),
        "log_select":             ("log_select",                 0.0),
        "log_back":               ("log_back",                   0.0),
        "picnic_cursor":          ("picnic_cursor",              2.0),
        "picnic_select":          ("picnic_select",              0.0),
        "picnic_back":            ("picnic_back",                0.0),
        "grub_hi":                ("grub_hi",                    0.0),
        "grub_bye":               ("grub_bye",                   0.0),
    }
    for dst_name, (raw_key, gain_db) in sfx_map.items():
        if raw_key in res["raw"]:
            src = apk_dir / res["raw"][raw_key][0]
            convert_ogg_to_wav(src, ASSETS / "audio" / "sfx" / f"{dst_name}.wav", gain_db=gain_db)
    print(f"[Audio] Extracted & converted {len(sfx_map)} real Cocoon SFX clips to 48kHz stereo WAV")

    generate_cocoon_cursor_textures(ASSETS / "ui")

    # 2b. Rip REAL Cocoon highlightselection.png directly from APK and normalize to tintable white RGBA!
    hl_src = pick_largest(apk_dir, res["drawable"]["highlightselection"])
    if hl_src and hl_src.exists():
        hl_im = Image.open(hl_src).convert("RGBA").resize((256, 256), Image.Resampling.LANCZOS)
        # Preserve exact bevel luminance & smooth outer glow alpha from real Cocoon highlightselection.png,
        # neutralizing the sky-blue tint into pure white/luminance so GPU vertex tinting reproduces ANY accent!
        hl_px = hl_im.load()
        for y in range(256):
            for x in range(256):
                r, g, b, a = hl_px[x, y]
                if a == 0:
                    hl_px[x, y] = (255, 255, 255, 0)
                else:
                    # Extract highlight sheen (inner white bevel vs colored ring)
                    mx = max(r, g, b)
                    mn = min(r, g, b)
                    lum = int(min(255, 215 + (mn / 255.0) * 40)) if mx > 0 else 255
                    hl_px[x, y] = (lum, lum, lum, a)
        hl_im.save(ASSETS / "ui" / "cursor_outlined.png", "PNG", optimize=True)
        print(f"[UI] Ripped real Cocoon highlightselection.png ({hl_src.name}) -> assets/ui/cursor_outlined.png (256x256)")

    # 3. Real Cocoon VectorDrawable UI & Platform Icons -> crisp white PNGs
    ui_icon_map = {
        # Navigation & Dock
        "home":             "ic_cocoon_home",
        "apps":             "ic_cocoon_app_drawer",
        "search":           "ic_cocoon_search",
        "settings":         "ic_cocoon_settings",
        "folder":           "ic_cocoon_folder",
        "sub_folder":       "ic_cocoon_sub_folder",
        "star":             "ic_cocoon_star",
        "star_outline":     "ic_cocoon_star_outline",
        "heart":            "ic_cocoon_heart",
        "play":             "ic_cocoon_play",
        "playcircle":       "ic_cocoon_playcircle",
        "info":             "ic_cocoon_info",
        "clock":            "ic_cocoon_clock",
        "stopwatch":        "ic_cocoon_stopwatch",
        "trophy":           "ic_cocoon_trophy",
        "logpod":           "ic_cocoon_bar_graph",
        "picnic":           "ic_cocoon_screenshot",
        "silk_store":       "ic_cocoon_silk_store",
        "pods":             "ic_cocoon_pods",
        "back":             "ic_cocoon_back",
        "close":            "ic_cocoon_close",
        "check":            "ic_cocoon_check",
        "add":              "ic_cocoon_add",
        "sort":             "ic_cocoon_filter",
        "alphabetical":     "ic_cocoon_alphabetical",
        "zoom":             "ic_cocoon_resize",
        "zoom_in":          "ic_cocoon_zoom_in",
        "zoom_out":         "ic_cocoon_zoom_out",
        "edit":             "ic_cocoon_edit",
        "trash":            "ic_cocoon_trash",
        "hide":             "ic_cocoon_hide",
        "show":             "ic_cocoon_show",
        "lock":             "ic_cocoon_lock",
        "save":             "ic_cocoon_save",
        "refresh":          "ic_cocoon_refresh",
        "reload":           "ic_cocoon_reload",
        "download":         "ic_cocoon_download",
        "scrape":           "ic_cocoon_scrape",
        "grub":             "ic_cocoon_grub",
        "scrub_silk":       "ic_cocoon_scrub_silk",
        "thumbs_up":        "ic_cocoon_thumbs_up",
        "share":            "ic_cocoon_share",
        "menu":             "ic_cocoon_menu",
        "list":             "ic_cocoon_list",
        "grid":             "ic_cocoon_grid",
        "grid_layout":      "ic_cocoon_grid_layout",
        "rows":             "ic_cocoon_rows",
        "single_row":       "ic_cocoon_single_row",
        "carousel":         "ic_cocoon_carousel",
        "cover_flow":       "ic_cocoon_cover_flow",
        "hero":             "ic_cocoon_hero",
        "dock":             "ic_cocoon_dock",
        "theme":            "ic_cocoon_theme",
        "palette":          "ic_cocoon_palette",
        "appearance":       "ic_cocoon_appearance",
        "surface_material": "ic_cocoon_surface_material",
        "cursor":           "ic_cocoon_cursor",
        "cursor_pickup":    "ic_cocoon_cursor_pickup",
        "cursor_place":     "ic_cocoon_cursor_place",
        "sun":              "ic_cocoon_sun",
        "moon":             "ic_cocoon_moon",
        "cloud":            "ic_cocoon_cloud",
        "cloud_done":       "ic_cocoon_cloud_done",
        "warning":          "ic_cocoon_warning",
        "config":           "ic_cocoon_config",
        "gamepad":          "ic_cocoon_gamepad",
        "handheld":         "ic_cocoon_handheld",
        "emulator":         "ic_cocoon_emulator",
        "retroarch":        "ic_cocoon_retroarch",
        "igdb":             "ic_cocoon_igdb",
        "launchbox":        "ic_cocoon_launchbox",
        "steamgriddb":      "ic_cocoon_steamgriddb",
        "retroachievements":"ic_cocoon_retroachievements",
        "cocoon":           "ic_cocoon_cocoon",
        # Status bar (battery / wifi / volume)
        "wifi":             "ic_cocoon_wifi",
        "wifi_medium":      "ic_cocoon_wifi_medium",
        "wifi_low":         "ic_cocoon_wifi_low",
        "no_internet":      "ic_cocoon_no_internet",
        "battery":          "ic_cocoon_battery_100",
        "battery_75":       "ic_cocoon_battery_75",
        "battery_50":       "ic_cocoon_battery_50",
        "battery_25":       "ic_cocoon_battery_25",
        "battery_charging": "ic_cocoon_battery_charging",
        "volume":           "ic_cocoon_volume",
        "volume_medium":    "ic_cocoon_volume_medium",
        "volume_low":       "ic_cocoon_volume_low",
        "volume_mute":      "ic_cocoon_volume_mute",
        "arrow_left":       "ic_cocoon_arrow_left",
        "arrow_right":      "ic_cocoon_arrow_right",
        "fullscreen":       "ic_cocoon_fullscreen",
        "wallpaper":        "ic_cocoon_wallpaper",
    }
    platform_icon_map = {
        "psvita":    "ic_platform_psvita",
        "psp":       "ic_platform_psp",
        "ps1":       "ic_platform_ps",
        "gba":       "ic_platform_gba",
        "gb":        "ic_platform_gb",
        "gbc":       "ic_platform_gbc",
        "snes":      "ic_platform_snes",
        "nes":       "ic_platform_nes",
        "n64":       "ic_platform_n64",
        "genesis":   "ic_platform_genesis",
        "nds":       "ic_platform_nds",
        "n3ds":      "ic_platform_3ds",
        "dreamcast": "ic_platform_dc",
        "pico8":     "ic_platform_pico_8",
    }
    ripped_icons = 0
    for dst_name, dr_key in ui_icon_map.items():
        if dr_key in res["drawable"]:
            src = apk_dir / res["drawable"][dr_key][0]
            if src.suffix == ".xml":
                rasterize_vector(src, ASSETS / "icons" / f"{dst_name}.png", size=64, force_white=True)
                ripped_icons += 1
    for dst_name, dr_key in platform_icon_map.items():
        if dr_key in res["drawable"]:
            src = apk_dir / res["drawable"][dr_key][0]
            if src.suffix == ".xml":
                rasterize_vector(src, ASSETS / "icons" / f"{dst_name}.png", size=128, force_white=True)
                ripped_icons += 1
    print(f"[Icons] Ripped & rasterized {ripped_icons} real Cocoon VectorDrawable icons")

    # 4. Real Cocoon Raster UI Art (iconbg, iconshadow, 10 real 3D folders, pod icons & backdrops, slider, badge)
    def save_resized(src_path: Path, dst_path: Path, size: tuple[int, int]):
        if not src_path or not src_path.exists():
            return
        im = Image.open(src_path).convert("RGBA")
        im = im.resize(size, Image.Resampling.LANCZOS)
        im.save(dst_path, "PNG", optimize=True)

    save_resized(pick_largest(apk_dir, res["drawable"]["iconbg"]), ASSETS / "ui" / "iconbg.png", (192, 192))
    save_resized(pick_largest(apk_dir, res["drawable"]["iconshadow"]), ASSETS / "ui" / "iconshadow.png", (224, 224))
    save_resized(pick_largest(apk_dir, res["drawable"]["cocoonsettings"]), ASSETS / "ui" / "pod_settings.png", (128, 128))
    save_resized(apk_dir / res["drawable"]["log"][0], ASSETS / "ui" / "pod_log.png", (128, 128))
    save_resized(apk_dir / res["drawable"]["picnic"][0], ASSETS / "ui" / "pod_picnic.png", (128, 128))
    save_resized(apk_dir / res["drawable"]["silk"][0], ASSETS / "ui" / "pod_silk.png", (128, 128))
    save_resized(pick_largest(apk_dir, res["drawable"]["newfolder"]), ASSETS / "ui" / "newfolder.png", (160, 160))
    save_resized(pick_largest(apk_dir, res["drawable"]["sliderhandle"]), ASSETS / "ui" / "sliderhandle.png", (48, 48))
    save_resized(pick_largest(apk_dir, res["drawable"]["editbadge"]), ASSETS / "ui" / "editbadge.png", (64, 64))
    save_resized(apk_dir / res["drawable"]["emptydock"][0], ASSETS / "ui" / "emptydock.png", (128, 128))
    save_resized(apk_dir / res["drawable"]["flutter"][0], ASSETS / "ui" / "pod_flutter.png", (128, 128))
    save_resized(apk_dir / res["drawable"]["leaflet"][0], ASSETS / "ui" / "pod_leaflet.png", (128, 128))

    # Real 5-frame animated Grub walking caterpillar (grubwalk.webp -> grubwalk_0..4.png!)
    if "grubwalk" in res["drawable"]:
        gw = Image.open(apk_dir / res["drawable"]["grubwalk"][0])
        n_frames = getattr(gw, "n_frames", 1)
        for fi in range(n_frames):
            gw.seek(fi)
            fr = gw.convert("RGBA").resize((96, 96), Image.Resampling.NEAREST)
            fr.save(ASSETS / "ui" / f"grubwalk_{fi}.png", "PNG", optimize=True)
        print(f"[Grub] Ripped {n_frames} real animated grubwalk frames (96x96)")

    # Real Cocoon 3D puffy folders (all 11 official Cocoon folder themes including Cloud!)
    folder_themes = [
        "mint", "coral", "breeze", "dawn", "obsidian",
        "orchid", "slate", "stormy", "sunflower", "wisteria", "cloud",
    ]
    for ft in folder_themes:
        key = f"folder{ft}"
        if key in res["drawable"]:
            save_resized(pick_largest(apk_dir, res["drawable"][key]), ASSETS / "ui" / "folders" / f"folder_{ft}.png", (160, 160))
    print(f"[Folders] Ripped all {len(folder_themes)} real 3D Cocoon folder textures (160x160)")

    # Real Cocoon Pod Backdrops & Pod Logos (960x544 exact Vita resolution!)
    save_resized(apk_dir / res["drawable"]["shopbg"][0], ASSETS / "ui" / "silk_bg.png", (960, 544))
    save_resized(apk_dir / res["drawable"]["loghero"][0], ASSETS / "ui" / "log_bg.png", (960, 544))
    save_resized(apk_dir / res["drawable"]["picnichero"][0], ASSETS / "ui" / "picnic_bg.png", (960, 544))
    save_resized(apk_dir / res["drawable"]["settingshero"][0], ASSETS / "ui" / "settings_bg.png", (960, 544))
    for dst_logo, dr_key in [
        ("silk_logo.png", "silklogo"),
        ("log_logo.png", "loglogo"),
        ("picnic_logo.png", "picniclogo"),
        ("settings_logo.png", "settingslogo"),
    ]:
        if dr_key in res["drawable"]:
            lg = Image.open(apk_dir / res["drawable"][dr_key][0]).convert("RGBA")
            lg.thumbnail((200, 90), Image.Resampling.LANCZOS)
            lg.save(ASSETS / "ui" / dst_logo, "PNG", optimize=True)
    print("[Pods] Ripped Silk, Log, Picnic, and Settings backdrops & pod logos")

    logo_im = Image.open(apk_dir / res["drawable"]["logo"][0]).convert("RGBA")
    logo_im.thumbnail((320, 142), Image.Resampling.LANCZOS)
    logo_im.save(ASSETS / "ui" / "cocoon_logo.png", "PNG", optimize=True)

    # Real Cocoon Wallpapers (960x544 exact Vita resolution!)
    wp_light = Image.open(apk_dir / res["drawable"]["bg"][0]).convert("RGBA").resize((960, 544), Image.Resampling.LANCZOS)
    wp_light.save(ASSETS / "placeholders" / "wallpaper_light.png", "PNG", optimize=True)

    wp_mint = Image.open(apk_dir / res["drawable"]["bg2"][0]).convert("RGBA").resize((960, 544), Image.Resampling.LANCZOS)
    wp_mint.save(ASSETS / "placeholders" / "wallpaper_mint.png", "PNG", optimize=True)

    # Dark mode wallpaper derived directly from real Cocoon bg.png (preserving exact rounded diamond pattern!)
    wp_dark = wp_light.convert("RGB")
    px = wp_dark.load()
    for y in range(544):
        for x in range(960):
            r, g, b = px[x, y]
            # Map light 218..244 luminance smoothly into Cocoon dark slate 22..38
            t = max(0.0, min(1.0, (r - 200) / 48.0))
            px[x, y] = (int(20 + t * 15), int(24 + t * 17), int(34 + t * 22))
    wp_dark.save(ASSETS / "placeholders" / "wallpaper_dark.png", "PNG", optimize=True)

    # 5. Real Cocoon LiveArea PNG8 (strict 8-bit indexed colormap for real Vita SceShell!)
    # icon0.png (128x128 PNG8) from real Cocoon mipmap ic_launcher
    ic_src = pick_largest(apk_dir, res["mipmap"]["ic_launcher"])
    ic_im = Image.open(ic_src).convert("RGBA").resize((128, 128), Image.Resampling.LANCZOS)
    ic_bg = Image.new("RGBA", (128, 128), (44, 212, 152, 255))
    ic_comp = Image.alpha_composite(ic_bg, ic_im).convert("RGB")
    ic_comp.quantize(colors=256, method=Image.Quantize.MEDIANCUT).save(SCE_SYS / "icon0.png", "PNG", optimize=True)

    # LiveArea bg.png (840x500 PNG8) using real Cocoon bg2.png + real Cocoon logo
    la_bg = Image.open(apk_dir / res["drawable"]["bg2"][0]).convert("RGBA").resize((840, 500), Image.Resampling.LANCZOS)
    la_logo = Image.open(apk_dir / res["drawable"]["logo"][0]).convert("RGBA")
    la_logo.thumbnail((420, 190), Image.Resampling.LANCZOS)
    la_bg.alpha_composite(la_logo, ((840 - la_logo.width) // 2, 72))
    la_bg.convert("RGB").quantize(colors=256, method=Image.Quantize.MEDIANCUT).save(
        SCE_SYS / "livearea" / "contents" / "bg.png", "PNG", optimize=True
    )

    # LiveArea startup.png (280x158 PNG8)
    st = Image.new("RGBA", (280, 158), (0, 0, 0, 0))
    sd = ImageDraw.Draw(st)
    sd.rounded_rectangle((14, 34, 266, 124), radius=34, fill=(255, 255, 255, 245), outline=(42, 216, 154, 255), width=4)
    st_ic = Image.open(ic_src).convert("RGBA").resize((56, 56), Image.Resampling.LANCZOS)
    st.alpha_composite(st_ic, (34, 51))
    st_logo = Image.open(apk_dir / res["drawable"]["logo"][0]).convert("RGBA")
    st_logo.thumbnail((148, 60), Image.Resampling.LANCZOS)
    st.alpha_composite(st_logo, (102, (158 - st_logo.height) // 2))
    st.quantize(colors=256, method=Image.Quantize.FASTOCTREE).save(
        SCE_SYS / "livearea" / "contents" / "startup.png", "PNG", optimize=True
    )
    print("[LiveArea] Built real Cocoon PNG8 icon0.png, bg.png, and startup.png")


if __name__ == "__main__":
    main()
