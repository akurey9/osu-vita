"""Bakes osu!droid's UI font into bitmap atlases for the Vita (M2.6c).

Android draws legacy UI text with AndEngine Fonts rasterised at runtime from
a Typeface; the Vita has no FreeType, so the glyphs are rasterised here, at
build time, with PIL (FreeType underneath), for the sizes ResourceManager
loads: xs 16, smallFont 21, middleFont 24, font 28, CaptionFont 35, bigFont 36.

Upstream's legacy scenes use Typeface.DEFAULT (Roboto on Android). Roboto is
not in the repository, so the bundled assets/fonts/nunito-medium.ttf (the new
UI's font, SIL OFL) stands in.

Output per size: nunito-<size>.png (white glyphs, alpha = coverage) and
nunito-<size>.json with line metrics and per-glyph boxes:
    {"size", "ascent", "descent", "lineHeight", "glyphs": {"<codepoint>": [x, y, w, h, xoff, yoff, advance]}}
xoff/yoff place the glyph box relative to the pen position at the top of the
line (ascender), so a line is drawn by advancing x with "advance".

Usage: python -I tools/bake_font.py <font.ttf> <out dir>
"""
import json
import os
import sys

from PIL import Image, ImageDraw, ImageFont

SIZES = [16, 21, 24, 28, 35, 36]
CODEPOINTS = list(range(32, 127)) + list(range(160, 256)) + [
    0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x201E, 0x2022, 0x2026, 0x2605, 0x2606, 0x00AB, 0x00BB,
]
# The translations (assets/lang): Latin Extended-A and the Latin Extended-B letters European languages use
# (Polish, Turkish, Romanian, Czech, ...), Vietnamese (Latin Extended Additional), and Cyrillic (Russian,
# Ukrainian). Nunito has all of them; it has no Greek, CJK, Thai or Arabic glyphs.
CODEPOINTS += list(range(0x0100, 0x0180)) + [0x018F, 0x01A0, 0x01A1, 0x01AF, 0x01B0, 0x0218, 0x0219, 0x021A, 0x021B, 0x0259]
CODEPOINTS += list(range(0x0300, 0x0305)) + [0x0309, 0x0323]  # Vietnamese combining tones
CODEPOINTS += list(range(0x1EA0, 0x1EFA))
CODEPOINTS += list(range(0x0400, 0x0460)) + [0x0490, 0x0491]
CODEPOINTS += [0x2116, 0x20AB]
PAD = 2


# Characters Nunito lacks (the translations' Chinese, Japanese, Korean, Thai, Arabic, Greek): codepoint ->
# fallback font file, from tools/i18n (fallback.json). They are drawn on Nunito's baseline.
FALLBACK = {}
_fallback_fonts = {}


def fallback_font(path, size):
    key = (path, size)
    if key not in _fallback_fonts:
        # CJK glyphs fill their em box: slightly smaller so they sit with Nunito's letters.
        cjk = any(k in os.path.basename(path) for k in ("SC", "TC", "JP", "KR"))
        f = ImageFont.truetype(path, round(size * (0.92 if cjk else 1.0)))
        try:
            names = [n.decode() if isinstance(n, bytes) else n for n in f.get_variation_names()]
            for want in ("Medium", "Regular"):
                if want in names:
                    f.set_variation_by_name(want)
                    break
        except Exception:
            pass  # not a variable font
        _fallback_fonts[key] = f
    return _fallback_fonts[key]


def bake(font_path, size, out_dir):
    font = ImageFont.truetype(font_path, size)
    ascent, descent = font.getmetrics()
    boxes = {}
    fonts = {}
    for cp, path in FALLBACK.items():
        if cp in CODEPOINTS:
            continue
        f2 = fallback_font(path, size)
        ch = chr(cp)
        if f2.getmask(ch).getbbox() is None and cp != 0x3000:
            continue
        l, t, r, b = f2.getbbox(ch, anchor="ls")
        boxes[cp] = (l, ascent + t, max(0, r - l), max(0, b - t), f2.getlength(ch))
        fonts[cp] = (f2, t)
    for cp in CODEPOINTS:
        ch = chr(cp)
        # Skip characters the font does not have (they would render as .notdef).
        if cp != 32 and font.getmask(ch).getbbox() is None and cp not in (160,):
            continue
        l, t, r, b = font.getbbox(ch, anchor="la")
        advance = font.getlength(ch)
        boxes[cp] = (l, t, max(0, r - l), max(0, b - t), advance)

    # Shelf packing into a page 512 wide, wider when it would grow past 2048 high (GPU texture limits).
    width = 512
    while True:
        x, y, shelf = PAD, PAD, 0
        placed = {}
        for cp, (l, t, w, h, adv) in sorted(boxes.items(), key=lambda kv: -kv[1][3]):
            if x + w + PAD > width:
                x, y, shelf = PAD, y + shelf + PAD, 0
            placed[cp] = (x, y)
            x += w + PAD
            shelf = max(shelf, h)
        if y + shelf + PAD <= 2048 or width >= 4096:
            break
        width *= 2
    # Any height works on the Vita (vitaGL takes non-power-of-two textures): a multiple of 16, no waste.
    height = (y + shelf + PAD + 15) // 16 * 16

    mask = Image.new("L", (width, height), 0)
    draw = ImageDraw.Draw(mask)
    glyphs = {}
    for cp, (l, t, w, h, adv) in boxes.items():
        px, py = placed[cp]
        if w > 0 and h > 0:
            if cp in fonts:
                f2, t2 = fonts[cp]
                draw.text((px - l, py - t2), chr(cp), font=f2, fill=255, anchor="ls")
            else:
                draw.text((px - l, py - t), chr(cp), font=font, fill=255, anchor="la")
        glyphs[str(cp)] = [px, py, w, h, l, t, round(adv, 4)]

    rgba = Image.new("RGBA", (width, height), (255, 255, 255, 0))
    rgba.putalpha(mask)
    base = os.path.join(out_dir, "nunito-%d" % size)
    rgba.save(base + ".png", optimize=True)
    with open(base + ".json", "w", encoding="utf-8") as f:
        json.dump({"size": size, "ascent": ascent, "descent": descent, "lineHeight": ascent + descent,
                   "width": width, "height": height, "glyphs": glyphs}, f, separators=(",", ":"))
    return base


def main():
    font_path, out_dir = sys.argv[1], sys.argv[2]
    if len(sys.argv) > 3:  # fallback_<code>.json: {"<codepoint>": "<font file>"}
        with open(sys.argv[3], encoding="utf-8") as f:
            FALLBACK.update({int(k): v for k, v in json.load(f).items()})
    if "--supplement" in sys.argv:  # a language's extra page only: no base characters
        CODEPOINTS.clear()
        SIZES.remove(35)  # the game uses size 36's supplement for 35 (they are 3% apart)
    os.makedirs(out_dir, exist_ok=True)
    for size in SIZES:
        print(bake(font_path, size, out_dir))


if __name__ == "__main__":
    main()
