#!/usr/bin/env python3
"""Generate AuroraOS desktop assets into one archive (assets.bin).

Everything here is original artwork drawn by code:
  * fonts:      glyph bitmaps rendered from Inter (SIL Open Font License 1.1)
  * icons:      app icons (RGBA) and monochrome UI glyphs (alpha masks)
  * wallpapers: procedural "aurora" skies, light and dark, plus blurred copies
  * cursor and user avatar

Archive format (little endian):
  "AURA" u32 version=1 u32 count
  count x { char name[40]; u32 type; u32 offset; u32 size; u32 w; u32 h; u32 extra }  (64 bytes)
  data...
Types: 1 = font, 2 = RGBA image, 3 = alpha mask (8-bit), 4 = QOI image.

Font blob: u16 px, u16 ascent, u16 descent, u16 line_height, u32 glyph_count,
  glyph_count x { u32 codepoint; u32 offset; u8 w; u8 h; i8 xoff; i8 yoff; u8 advance; u8 pad[3] } (16 bytes)
  alpha bitmaps. yoff is the bitmap top relative to the baseline (negative = above).
"""
import hashlib, io, math, random, struct, sys, zipfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
DEPS = ROOT / "deps"
INTER_URL = "https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip"
INTER_SHA256 = "9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e"

T_FONT, T_RGBA, T_MASK, T_QOI = 1, 2, 3, 4
SS = 4  # supersampling factor for icons


# ---------------------------------------------------------------- helpers

def fetch_inter():
    z = DEPS / "Inter-4.1.zip"
    if not z.exists():
        import urllib.request
        DEPS.mkdir(exist_ok=True)
        print("Downloading Inter font ...")
        with urllib.request.urlopen(INTER_URL) as r:
            z.write_bytes(r.read())
    if hashlib.sha256(z.read_bytes()).hexdigest() != INTER_SHA256:
        z.unlink()
        sys.exit("error: Inter font checksum mismatch")
    out = {}
    with zipfile.ZipFile(z) as zf:
        for style in ("Regular", "Medium", "SemiBold", "Light"):
            out[style] = zf.read(f"extras/ttf/Inter-{style}.ttf")
        out["LICENSE"] = zf.read("LICENSE.txt")
    return out


def qoi_encode(img):
    """Minimal QOI encoder (RGB)."""
    img = img.convert("RGB")
    w, h = img.size
    px = img.tobytes()
    out = bytearray(b"qoif" + struct.pack(">IIBB", w, h, 3, 0))
    index = [(0, 0, 0, 0)] * 64
    pr, pg, pb, pa = 0, 0, 0, 255
    run = 0
    n = w * h
    for i in range(n):
        r, g, b = px[3 * i], px[3 * i + 1], px[3 * i + 2]
        if r == pr and g == pg and b == pb:
            run += 1
            if run == 62 or i == n - 1:
                out.append(0xC0 | (run - 1)); run = 0
            continue
        if run:
            out.append(0xC0 | (run - 1)); run = 0
        hi = (r * 3 + g * 5 + b * 7 + 255 * 11) % 64
        if index[hi] == (r, g, b, 255):
            out.append(hi)
        else:
            index[hi] = (r, g, b, 255)
            dr, dg, db = (r - pr + 128) % 256 - 128, (g - pg + 128) % 256 - 128, (b - pb + 128) % 256 - 128
            if -2 <= dr <= 1 and -2 <= dg <= 1 and -2 <= db <= 1:
                out.append(0x40 | ((dr + 2) << 4) | ((dg + 2) << 2) | (db + 2))
            else:
                drg, dbg = dr - dg, db - dg
                if -32 <= dg <= 31 and -8 <= drg <= 7 and -8 <= dbg <= 7:
                    out.append(0x80 | (dg + 32)); out.append(((drg + 8) << 4) | (dbg + 8))
                else:
                    out += bytes((0xFE, r, g, b))
        pr, pg, pb = r, g, b
    out += b"\0" * 7 + b"\1"
    return bytes(out)


class Archive:
    def __init__(self):
        self.items = []

    def add(self, name, typ, data, w=0, h=0, extra=0):
        assert len(name) < 40, name
        self.items.append((name, typ, bytes(data), w, h, extra))

    def add_rgba(self, name, img):
        img = img.convert("RGBA")
        self.add(name, T_RGBA, img.tobytes(), *img.size)

    def add_mask(self, name, img):
        img = img.convert("L")
        self.add(name, T_MASK, img.tobytes(), *img.size)

    def bytes(self):
        head = b"AURA" + struct.pack("<II", 1, len(self.items))
        off = len(head) + 64 * len(self.items)
        table, blobs = b"", b""
        for name, typ, data, w, h, extra in self.items:
            pad = (-off) % 16
            blobs += b"\0" * pad
            off += pad
            table += name.encode().ljust(40, b"\0") + struct.pack("<IIIIII", typ, off, len(data), w, h, extra)
            blobs += data
            off += len(data)
        return head + table + blobs


# ---------------------------------------------------------------- fonts

EXTRA = "\u2022\u2026\u00b0\u00b7\u2190\u2192\u00a9\u2013\u2014\u2122\u00b2\u00f7\u00d7\u221a\u00b1"


def font_blob(ttf, px, chars):
    f = ImageFont.truetype(io.BytesIO(ttf), px)
    asc, desc = f.getmetrics()
    glyphs, bitmaps = [], b""
    for ch in chars:
        x0, y0, x1, y1 = f.getbbox(ch, anchor="ls")
        adv = int(round(f.getlength(ch)))
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        data = b""
        if w and h:
            im = Image.new("L", (w, h), 0)
            ImageDraw.Draw(im).text((-x0, -y0), ch, font=f, fill=255, anchor="ls")
            data = im.tobytes()
        glyphs.append((ord(ch), len(bitmaps), w, h, x0, y0, adv))
        bitmaps += data
    head = struct.pack("<HHHHI", px, asc, desc, asc + desc, len(glyphs))
    table = b"".join(struct.pack("<IIBBbbB3x", cp, off, w, h, max(-128, min(127, xo)), max(-128, min(127, yo)), min(255, a))
                     for cp, off, w, h, xo, yo, a in glyphs)
    return head + table + bitmaps


def add_fonts(ar, inter):
    ascii_chars = "".join(chr(c) for c in range(32, 127)) + EXTRA
    digits = "0123456789:"
    specs = [  # name, style, px, charset
        ("font/body", "Regular", 14, ascii_chars),
        ("font/small", "Regular", 12, ascii_chars),
        ("font/large", "Regular", 16, ascii_chars),
        ("font/semibold", "SemiBold", 14, ascii_chars),
        ("font/subtitle", "SemiBold", 20, ascii_chars),
        ("font/title", "SemiBold", 28, ascii_chars),
        ("font/display", "SemiBold", 40, ascii_chars),
        ("font/date", "Medium", 22, ascii_chars),
        ("font/clock", "SemiBold", 112, digits),
    ]
    for name, style, px, chars in specs:
        ar.add(name, T_FONT, font_blob(inter[style], px, chars))


# ---------------------------------------------------------------- icon drawing

def lin_grad(size, c1, c2, angle=90):
    """Linear gradient RGBA image; angle 90 = top->bottom, 45 = top-left->bottom-right."""
    w, h = size
    a = math.radians(angle)
    dx, dy = math.cos(a), math.sin(a)
    yy, xx = np.mgrid[0:h, 0:w]
    t = ((xx / max(1, w - 1)) * dx + (yy / max(1, h - 1)) * dy)
    t = (t - t.min()) / max(1e-6, t.max() - t.min())
    c1, c2 = np.array(c1, float), np.array(c2, float)
    arr = c1[None, None, :] * (1 - t[..., None]) + c2[None, None, :] * t[..., None]
    return Image.fromarray(arr.clip(0, 255).astype(np.uint8), "RGBA" if len(c1) == 4 else "RGB").convert("RGBA")


def hexc(s, a=255):
    s = s.lstrip("#")
    return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16), a)


def shape_mask(n, draw_fn):
    m = Image.new("L", (n, n), 0)
    draw_fn(ImageDraw.Draw(m))
    return m


def paste_grad(base, box_mask, c1, c2, angle=90):
    g = lin_grad(base.size, c1, c2, angle)
    base.alpha_composite(Image.composite(g, Image.new("RGBA", base.size, (0, 0, 0, 0)), box_mask))


def finish(img, size):
    return img.resize((size, size), Image.LANCZOS)


def icon_files(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    back = shape_mask(n, lambda d: (d.rounded_rectangle([2 * u, 5 * u, 15 * u, 12 * u], 2.5 * u, fill=255),
                                    d.rounded_rectangle([2 * u, 8 * u, 30 * u, 27 * u], 3 * u, fill=255)))
    paste_grad(im, back, hexc("e9a200"), hexc("d18a00"))
    front = shape_mask(n, lambda d: d.rounded_rectangle([2 * u, 11 * u, 30 * u, 27 * u], 3 * u, fill=255))
    paste_grad(im, front, hexc("ffd45a"), hexc("f6b41c"))
    return im


def icon_browser(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    circ = shape_mask(n, lambda d: d.ellipse([2 * u, 2 * u, 30 * u, 30 * u], fill=255))
    paste_grad(im, circ, hexc("34e0c0"), hexc("3b6ff6"), 45)
    ring = Image.new("L", (n, n), 0)
    d = ImageDraw.Draw(ring)
    d.ellipse([3 * u, 11 * u, 29 * u, 21 * u], outline=255, width=int(2.2 * u))
    ring = ring.rotate(32, resample=Image.BICUBIC)
    im.alpha_composite(Image.composite(Image.new("RGBA", (n, n), (255, 255, 255, 235)), Image.new("RGBA", (n, n), (0, 0, 0, 0)), ring))
    dot = shape_mask(n, lambda d: d.ellipse([12 * u, 12 * u, 20 * u, 20 * u], fill=255))
    im.alpha_composite(Image.composite(Image.new("RGBA", (n, n), (255, 255, 255, 255)), Image.new("RGBA", (n, n), (0, 0, 0, 0)), dot))
    return im


def icon_notes(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([5 * u, 2 * u, 27 * u, 30 * u], 3 * u, fill=hexc("f5f8fc"))
    d.rounded_rectangle([5 * u, 2 * u, 27 * u, 9 * u], 3 * u, fill=hexc("3b82f6"))
    d.rectangle([5 * u, 6 * u, 27 * u, 9 * u], fill=hexc("3b82f6"))
    for i, wdt in enumerate((16, 13, 15, 10)):
        y = 13 * u + i * 4 * u
        d.rounded_rectangle([9 * u, y, (9 + wdt) * u, y + 1.6 * u], 0.8 * u, fill=hexc("9aa7b8"))
    d.rounded_rectangle([5 * u, 2 * u, 27 * u, 30 * u], 3 * u, outline=hexc("c9d3df"), width=int(0.8 * u))
    return im


def icon_terminal(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([2 * u, 4 * u, 30 * u, 28 * u], 3.5 * u, fill=hexc("1e2533"))
    d.rounded_rectangle([2 * u, 4 * u, 30 * u, 9 * u], 3.5 * u, fill=hexc("3a4458"))
    d.rectangle([2 * u, 7 * u, 30 * u, 9 * u], fill=hexc("3a4458"))
    w = int(2.4 * u)
    d.line([(8 * u, 13 * u), (13 * u, 17.5 * u), (8 * u, 22 * u)], fill=hexc("3ee6a8"), width=w, joint="curve")
    d.rounded_rectangle([15 * u, 21 * u, 23 * u, 23.2 * u], 1 * u, fill=hexc("e8edf5"))
    return im


def icon_calculator(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([5 * u, 2 * u, 27 * u, 30 * u], 3.5 * u, fill=hexc("44506a"))
    d.rounded_rectangle([8 * u, 5 * u, 24 * u, 11 * u], 1.5 * u, fill=hexc("b6f2da"))
    for r in range(3):
        for c in range(3):
            x, y = 8 * u + c * 5.6 * u, 14 * u + r * 5.2 * u
            col = hexc("ff9f43") if (r, c) == (2, 2) else hexc("dfe6f0")
            d.rounded_rectangle([x, y, x + 4.2 * u, y + 3.8 * u], 1 * u, fill=col)
    return im


def icon_photos(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    frame = shape_mask(n, lambda d: d.rounded_rectangle([2 * u, 5 * u, 30 * u, 27 * u], 3.5 * u, fill=255))
    paste_grad(im, frame, hexc("7cc7ff"), hexc("d6f0ff"))
    layer = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.ellipse([20 * u, 8.5 * u, 26 * u, 14.5 * u], fill=hexc("ffd23f"))
    d.polygon([(2 * u, 27 * u), (12 * u, 14 * u), (20 * u, 27 * u)], fill=hexc("23a77a"))
    d.polygon([(11 * u, 27 * u), (21 * u, 17 * u), (30 * u, 27 * u)], fill=hexc("1b7f8f"))
    im.alpha_composite(Image.composite(layer, Image.new("RGBA", (n, n), (0, 0, 0, 0)), frame))
    return im


def icon_media(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    sq = shape_mask(n, lambda d: d.rounded_rectangle([2 * u, 2 * u, 30 * u, 30 * u], 7 * u, fill=255))
    paste_grad(im, sq, hexc("ff6fb5"), hexc("7b5cff"), 45)
    d = ImageDraw.Draw(im)
    d.polygon([(12.5 * u, 9.5 * u), (23 * u, 16 * u), (12.5 * u, 22.5 * u)], fill=(255, 255, 255, 255))
    return im


def gear_points(cx, cy, r_out, r_in, teeth, rot=0.0):
    pts = []
    for i in range(teeth * 4):
        a = rot + i * math.pi * 2 / (teeth * 4)
        r = r_out if (i % 4) in (1, 2) else r_in
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def icon_settings(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    g = shape_mask(n, lambda d: (d.polygon(gear_points(16 * u, 16 * u, 14 * u, 10.5 * u, 8, 0.2), fill=255),
                                 d.ellipse([5.5 * u, 5.5 * u, 26.5 * u, 26.5 * u], fill=255)))
    paste_grad(im, g, hexc("8ea0b8"), hexc("56657d"), 60)
    d = ImageDraw.Draw(im)
    d.ellipse([11 * u, 11 * u, 21 * u, 21 * u], fill=hexc("eef2f7"))
    return im


def icon_store(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    d = ImageDraw.Draw(im)
    d.arc([10 * u, 2.5 * u, 22 * u, 15 * u], 180, 360, fill=hexc("2c5fd6"), width=int(2.2 * u))
    body = shape_mask(n, lambda dd: dd.rounded_rectangle([4 * u, 9 * u, 28 * u, 30 * u], 3.5 * u, fill=255))
    paste_grad(im, body, hexc("62a8ff"), hexc("2f66e0"))
    s, gap = 4.2 * u, 0.9 * u
    x0, y0 = 16 * u - s - gap / 2, 19.5 * u - s - gap / 2
    cols = [hexc("ffffff", 250), hexc("ffffff", 200), hexc("ffffff", 200), hexc("ffffff", 160)]
    k = 0
    for r in range(2):
        for c in range(2):
            x, y = x0 + c * (s + gap), y0 + r * (s + gap)
            d.rounded_rectangle([x, y, x + s, y + s], 0.9 * u, fill=cols[k]); k += 1
    return im


def icon_start(n):
    """The AuroraOS mark (same shape as the boot logo)."""
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    size = n * 0.86
    gap = size / 12
    half = (size - gap) / 2
    r = size / 10
    x0 = (n - size) / 2
    y0 = (n - size) / 2
    d.rounded_rectangle([x0, y0 + gap, x0 + half, y0 + gap + half], r, fill=hexc("3dd6b5"))
    d.rounded_rectangle([x0 + half + gap, y0, x0 + 2 * half + gap, y0 + half], r, fill=hexc("4f9dff"))
    d.rounded_rectangle([x0, y0 + half + 2 * gap, x0 + half, y0 + 2 * half + 2 * gap], r, fill=hexc("26b3e6"))
    d.rounded_rectangle([x0 + half + gap, y0 + half + gap, x0 + 2 * half + gap, y0 + 2 * half + gap], r, fill=hexc("8a6cff"))
    return im


def icon_pc(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([12 * u, 23 * u, 20 * u, 27 * u], 0.5 * u, fill=hexc("8794a8"))
    d.rounded_rectangle([8 * u, 26.5 * u, 24 * u, 28.5 * u], 1 * u, fill=hexc("6b7890"))
    scr = shape_mask(n, lambda dd: dd.rounded_rectangle([2 * u, 4 * u, 30 * u, 23 * u], 2.5 * u, fill=255))
    paste_grad(im, scr, hexc("2a3446"), hexc("1a2130"))
    inner = shape_mask(n, lambda dd: dd.rounded_rectangle([4 * u, 6 * u, 28 * u, 21 * u], 1.5 * u, fill=255))
    paste_grad(im, inner, hexc("4fd1c5"), hexc("5b7cfa"), 30)
    return im


def icon_trash(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    d = ImageDraw.Draw(im)
    body = shape_mask(n, lambda dd: dd.polygon([(7 * u, 9 * u), (25 * u, 9 * u), (23 * u, 30 * u), (9 * u, 30 * u)], fill=255))
    paste_grad(im, body, hexc("e3e9f1"), hexc("b4c0cf"))
    d.rounded_rectangle([5 * u, 5.5 * u, 27 * u, 9.5 * u], 1.5 * u, fill=hexc("8d9bb0"))
    d.rounded_rectangle([12.5 * u, 3 * u, 19.5 * u, 6 * u], 1 * u, fill=hexc("8d9bb0"))
    for x in (12, 16, 20):
        d.rounded_rectangle([(x - 0.8) * u, 13 * u, (x + 0.8) * u, 26 * u], 0.8 * u, fill=hexc("97a4b8"))
    return im


def icon_info(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    c = shape_mask(n, lambda d: d.ellipse([2 * u, 2 * u, 30 * u, 30 * u], fill=255))
    paste_grad(im, c, hexc("4fb6ff"), hexc("3a6ff0"), 45)
    d = ImageDraw.Draw(im)
    d.ellipse([14 * u, 7.5 * u, 18 * u, 11.5 * u], fill=(255, 255, 255, 255))
    d.rounded_rectangle([14.2 * u, 13.5 * u, 17.8 * u, 24.5 * u], 1.6 * u, fill=(255, 255, 255, 255))
    return im


def icon_doc(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    d = ImageDraw.Draw(im)
    d.polygon([(7 * u, 2 * u), (20 * u, 2 * u), (26 * u, 8 * u), (26 * u, 30 * u), (7 * u, 30 * u)], fill=hexc("ffffff"))
    d.polygon([(20 * u, 2 * u), (26 * u, 8 * u), (20 * u, 8 * u)], fill=hexc("c9d3df"))
    d.line([(7 * u, 2 * u), (20 * u, 2 * u), (26 * u, 8 * u), (26 * u, 30 * u), (7 * u, 30 * u), (7 * u, 2 * u)], fill=hexc("aab6c6"), width=max(1, int(0.8 * u)))
    for i, wdt in enumerate((12, 14, 10, 13, 8)):
        y = 12 * u + i * 3.4 * u
        d.rounded_rectangle([10.5 * u, y, (10.5 + wdt) * u, y + 1.4 * u], 0.7 * u, fill=hexc("8fa0b6"))
    return im


def icon_paint(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    pal = shape_mask(n, lambda d: (d.ellipse([2 * u, 4 * u, 30 * u, 28 * u], fill=255), d.ellipse([18 * u, 17 * u, 25 * u, 24 * u], fill=0)))
    paste_grad(im, pal, hexc("fde8c8"), hexc("f1c48e"), 45)
    d = ImageDraw.Draw(im)
    for (x, y), c in zip([(8, 10), (14, 7.5), (21, 9), (7.5, 17)], ["ef4444", "3b82f6", "22c55e", "f59e0b"]):
        d.ellipse([x * u, y * u, (x + 4.2) * u, (y + 4.2) * u], fill=hexc(c))
    return im


def icon_clock(n):
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    u = n / 32
    c = shape_mask(n, lambda d: d.ellipse([2 * u, 2 * u, 30 * u, 30 * u], fill=255))
    paste_grad(im, c, hexc("5b6b85"), hexc("27324a"), 45)
    d = ImageDraw.Draw(im)
    d.ellipse([4.5 * u, 4.5 * u, 27.5 * u, 27.5 * u], fill=hexc("f8fafc"))
    for i in range(12):
        a = i * math.pi / 6
        r0, r1 = (8.6, 10.6) if i % 3 else (7.6, 10.6)
        d.line([(16 * u + r0 * u * math.cos(a), 16 * u + r0 * u * math.sin(a)), (16 * u + r1 * u * math.cos(a), 16 * u + r1 * u * math.sin(a))], fill=hexc("475569"), width=max(1, int(0.9 * u)))
    d.line([(16 * u, 16 * u), (16 * u, 8.5 * u)], fill=hexc("1e293b"), width=max(1, int(1.6 * u)))
    d.line([(16 * u, 16 * u), (21.5 * u, 19 * u)], fill=hexc("1e293b"), width=max(1, int(1.6 * u)))
    d.ellipse([14.6 * u, 14.6 * u, 17.4 * u, 17.4 * u], fill=hexc("3b82f6"))
    return im


ICONS = {
    "files": icon_files, "browser": icon_browser, "notes": icon_notes, "terminal": icon_terminal,
    "calculator": icon_calculator, "photos": icon_photos, "media": icon_media, "settings": icon_settings,
    "store": icon_store, "start": icon_start, "pc": icon_pc, "trash": icon_trash, "info": icon_info,
    "folder": icon_files, "doc": icon_doc, "paint": icon_paint, "clock": icon_clock,
}


# ---------------------------------------------------------------- glyph masks (monochrome UI symbols)

def glyph(name, n):
    S = n * SS
    m = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(m)
    u = S / 16
    w = max(1, int(round(1.35 * u)))
    if name == "search":
        d.ellipse([2 * u, 2 * u, 11 * u, 11 * u], outline=255, width=w)
        d.line([(9.8 * u, 9.8 * u), (14 * u, 14 * u)], fill=255, width=int(1.6 * u))
    elif name == "globe":
        d.ellipse([1.5 * u, 1.5 * u, 14.5 * u, 14.5 * u], outline=255, width=w)
        d.ellipse([5 * u, 1.5 * u, 11 * u, 14.5 * u], outline=255, width=w)
        d.line([(1.5 * u, 8 * u), (14.5 * u, 8 * u)], fill=255, width=w)
    elif name == "wifi":
        for i, r in enumerate((7, 4.8, 2.6)):
            d.arc([8 * u - r * u * 1.6, 12 * u - r * u * 1.6, 8 * u + r * u * 1.6, 12 * u + r * u * 1.6], 225, 315, fill=255, width=w)
        d.ellipse([7 * u, 11 * u, 9 * u, 13 * u], fill=255)
    elif name in ("volume", "mute"):
        d.polygon([(2 * u, 6 * u), (5 * u, 6 * u), (9 * u, 2.5 * u), (9 * u, 13.5 * u), (5 * u, 10 * u), (2 * u, 10 * u)], fill=255)
        if name == "volume":
            d.arc([6 * u, 4.5 * u, 13 * u, 11.5 * u], 300, 60, fill=255, width=w)
            d.arc([5 * u, 1.5 * u, 16 * u, 14.5 * u], 300, 60, fill=255, width=w)
        else:
            d.line([(11 * u, 6 * u), (15 * u, 10 * u)], fill=255, width=w)
            d.line([(15 * u, 6 * u), (11 * u, 10 * u)], fill=255, width=w)
    elif name == "bell":
        d.pieslice([3 * u, 2 * u, 13 * u, 14 * u], 180, 360, fill=255)
        d.rectangle([3 * u, 8 * u, 13 * u, 11.5 * u], fill=255)
        d.polygon([(1.5 * u, 12 * u), (14.5 * u, 12 * u), (13 * u, 10.5 * u), (3 * u, 10.5 * u)], fill=255)
        d.ellipse([6.5 * u, 12.5 * u, 9.5 * u, 15.5 * u], fill=255)
        d.pieslice([4.6 * u, 3.6 * u, 11.4 * u, 12 * u], 180, 360, fill=0)
        d.rectangle([4.6 * u, 7.8 * u, 11.4 * u, 10.4 * u], fill=0)
    elif name == "power":
        d.arc([2 * u, 2.5 * u, 14 * u, 14.5 * u], 300, 240, fill=255, width=w)
        d.line([(8 * u, 1 * u), (8 * u, 8 * u)], fill=255, width=w)
    elif name == "lock":
        d.arc([4.5 * u, 1.5 * u, 11.5 * u, 10 * u], 180, 360, fill=255, width=w)
        d.line([(4.5 * u + w / 2, 5.5 * u), (4.5 * u + w / 2, 7.5 * u)], fill=255, width=w)
        d.line([(11.5 * u - w / 2, 5.5 * u), (11.5 * u - w / 2, 7.5 * u)], fill=255, width=w)
        d.rounded_rectangle([2.5 * u, 7 * u, 13.5 * u, 15 * u], 1.5 * u, fill=255)
    elif name == "restart":
        d.arc([2 * u, 2 * u, 14 * u, 14 * u], 30, 320, fill=255, width=w)
        d.polygon([(13.5 * u, 1.5 * u), (14 * u, 6.5 * u), (9.5 * u, 5 * u)], fill=255)
    elif name == "sun":
        d.ellipse([5 * u, 5 * u, 11 * u, 11 * u], fill=255)
        for i in range(8):
            a = i * math.pi / 4
            d.line([(8 * u + 4.6 * u * math.cos(a), 8 * u + 4.6 * u * math.sin(a)),
                    (8 * u + 6.6 * u * math.cos(a), 8 * u + 6.6 * u * math.sin(a))], fill=255, width=w)
    elif name == "moon":
        d.ellipse([2 * u, 2 * u, 14 * u, 14 * u], fill=255)
        d.ellipse([6 * u, 0 * u, 17 * u, 11 * u], fill=0)
    elif name == "airplane":
        d.polygon([(8 * u, 1 * u), (9.3 * u, 5.5 * u), (15 * u, 9 * u), (15 * u, 10.5 * u), (9.3 * u, 9 * u),
                   (9 * u, 12.5 * u), (11 * u, 14 * u), (11 * u, 15 * u), (8 * u, 14.2 * u), (5 * u, 15 * u),
                   (5 * u, 14 * u), (7 * u, 12.5 * u), (6.7 * u, 9 * u), (1 * u, 10.5 * u), (1 * u, 9 * u),
                   (6.7 * u, 5.5 * u)], fill=255)
    elif name == "nightlight":
        d.ellipse([2 * u, 2 * u, 14 * u, 14 * u], outline=255, width=w)
        d.pieslice([2 * u, 2 * u, 14 * u, 14 * u], 90, 270, fill=255)
    elif name == "focus":
        d.ellipse([1.5 * u, 1.5 * u, 14.5 * u, 14.5 * u], outline=255, width=w)
        d.ellipse([5.5 * u, 5.5 * u, 10.5 * u, 10.5 * u], fill=255)
    elif name == "gear":
        d.polygon(gear_points(8 * u, 8 * u, 7.5 * u, 5.6 * u, 8, 0.2), fill=255)
        d.ellipse([3 * u, 3 * u, 13 * u, 13 * u], fill=255)
        d.ellipse([5.6 * u, 5.6 * u, 10.4 * u, 10.4 * u], fill=0)
    elif name == "chevron_right":
        d.line([(6 * u, 3 * u), (11 * u, 8 * u), (6 * u, 13 * u)], fill=255, width=w, joint="curve")
    elif name == "chevron_left":
        d.line([(10 * u, 3 * u), (5 * u, 8 * u), (10 * u, 13 * u)], fill=255, width=w, joint="curve")
    elif name == "chevron_up":
        d.line([(3 * u, 10.5 * u), (8 * u, 5.5 * u), (13 * u, 10.5 * u)], fill=255, width=w, joint="curve")
    elif name == "close":
        d.line([(3 * u, 3 * u), (13 * u, 13 * u)], fill=255, width=int(u * 1.1))
        d.line([(13 * u, 3 * u), (3 * u, 13 * u)], fill=255, width=int(u * 1.1))
    elif name == "minimize":
        d.line([(3 * u, 8 * u), (13 * u, 8 * u)], fill=255, width=int(u * 1.1))
    elif name == "maximize":
        d.rounded_rectangle([3 * u, 3 * u, 13 * u, 13 * u], 1.5 * u, outline=255, width=int(u * 1.1))
    elif name == "restore":
        d.rounded_rectangle([5 * u, 2.5 * u, 13.5 * u, 11 * u], 1.5 * u, outline=255, width=int(u * 1.1))
        d.rectangle([2.5 * u, 5 * u, 11 * u, 13.5 * u], fill=0)
        d.rounded_rectangle([2.5 * u, 5 * u, 11 * u, 13.5 * u], 1.5 * u, outline=255, width=int(u * 1.1))
    elif name == "user":
        d.ellipse([5 * u, 1.5 * u, 11 * u, 7.5 * u], fill=255)
        d.pieslice([2 * u, 9 * u, 14 * u, 21 * u], 180, 360, fill=255)
    elif name == "check":
        d.line([(3 * u, 8.5 * u), (6.5 * u, 12 * u), (13 * u, 4.5 * u)], fill=255, width=w, joint="curve")
    elif name == "apps":
        for r in range(2):
            for c in range(2):
                d.rounded_rectangle([(2 + c * 6.5) * u, (2 + r * 6.5) * u, (7.5 + c * 6.5) * u, (7.5 + r * 6.5) * u], 1.2 * u, outline=255, width=w)
    elif name == "plus":
        d.line([(8 * u, 3 * u), (8 * u, 13 * u)], fill=255, width=w)
        d.line([(3 * u, 8 * u), (13 * u, 8 * u)], fill=255, width=w)
    elif name == "display":
        d.rounded_rectangle([1.5 * u, 2.5 * u, 14.5 * u, 11.5 * u], 1.5 * u, outline=255, width=w)
        d.line([(8 * u, 11.5 * u), (8 * u, 14 * u)], fill=255, width=w)
        d.line([(5 * u, 14 * u), (11 * u, 14 * u)], fill=255, width=w)
    elif name == "brush":
        d.ellipse([2 * u, 2 * u, 14 * u, 14 * u], outline=255, width=w)
        d.ellipse([4.5 * u, 4.5 * u, 7.5 * u, 7.5 * u], fill=255)
        d.ellipse([8.5 * u, 4 * u, 11.5 * u, 7 * u], fill=255)
        d.ellipse([4 * u, 8.5 * u, 7 * u, 11.5 * u], fill=255)
    elif name == "play":
        d.polygon([(4.5 * u, 2.5 * u), (13.5 * u, 8 * u), (4.5 * u, 13.5 * u)], fill=255)
    elif name == "pause":
        d.rounded_rectangle([3.5 * u, 2.5 * u, 6.5 * u, 13.5 * u], 0.8 * u, fill=255)
        d.rounded_rectangle([9.5 * u, 2.5 * u, 12.5 * u, 13.5 * u], 0.8 * u, fill=255)
    elif name == "next":
        d.polygon([(2.5 * u, 3 * u), (10 * u, 8 * u), (2.5 * u, 13 * u)], fill=255)
        d.rounded_rectangle([11 * u, 3 * u, 13.5 * u, 13 * u], 0.6 * u, fill=255)
    elif name == "prev":
        d.polygon([(13.5 * u, 3 * u), (6 * u, 8 * u), (13.5 * u, 13 * u)], fill=255)
        d.rounded_rectangle([2.5 * u, 3 * u, 5 * u, 13 * u], 0.6 * u, fill=255)
    elif name in ("arrow_left", "arrow_right", "arrow_up"):
        d.line([(2.5 * u, 8 * u), (13.5 * u, 8 * u)], fill=255, width=w)
        d.line([(7 * u, 3.5 * u), (2.5 * u, 8 * u), (7 * u, 12.5 * u)], fill=255, width=w, joint="curve")
        if name == "arrow_right":
            m = m.transpose(Image.FLIP_LEFT_RIGHT)
        elif name == "arrow_up":
            m = m.transpose(Image.ROTATE_270)
    elif name == "refresh":
        d.arc([2.5 * u, 2.5 * u, 13.5 * u, 13.5 * u], 320, 270, fill=255, width=w)
        d.polygon([(8 * u, 0.5 * u), (11.5 * u, 2.9 * u), (8 * u, 5.3 * u)], fill=255)
    elif name == "home":
        d.polygon([(8 * u, 1.5 * u), (15 * u, 8 * u), (13 * u, 8 * u), (13 * u, 14.5 * u), (3 * u, 14.5 * u), (3 * u, 8 * u), (1 * u, 8 * u)], fill=255)
        d.rectangle([6.5 * u, 9.5 * u, 9.5 * u, 14.5 * u], fill=0)
    elif name == "trash":
        d.line([(2 * u, 4 * u), (14 * u, 4 * u)], fill=255, width=w)
        d.line([(6 * u, 4 * u), (6 * u, 2 * u), (10 * u, 2 * u), (10 * u, 4 * u)], fill=255, width=w)
        d.polygon([(3.5 * u, 5 * u), (12.5 * u, 5 * u), (11.7 * u, 14.5 * u), (4.3 * u, 14.5 * u)], outline=255, width=w)
    elif name == "pencil":
        d.polygon([(11 * u, 1.5 * u), (14.5 * u, 5 * u), (5 * u, 14.5 * u), (1.5 * u, 14.5 * u), (1.5 * u, 11 * u)], outline=255, width=w)
        d.line([(9 * u, 3.5 * u), (12.5 * u, 7 * u)], fill=255, width=w)
    elif name == "save":
        d.rounded_rectangle([2 * u, 2 * u, 14 * u, 14 * u], 1.5 * u, outline=255, width=w)
        d.rectangle([5 * u, 2 * u, 11 * u, 6 * u], fill=255)
        d.rounded_rectangle([4.5 * u, 9 * u, 11.5 * u, 14 * u], 0.5 * u, outline=255, width=w)
    elif name == "folder_add":
        d.polygon([(1.5 * u, 3 * u), (6 * u, 3 * u), (7.5 * u, 4.5 * u), (14.5 * u, 4.5 * u), (14.5 * u, 13.5 * u), (1.5 * u, 13.5 * u)], outline=255, width=w)
        d.line([(8 * u, 6.5 * u), (8 * u, 11.5 * u)], fill=255, width=w)
        d.line([(5.5 * u, 9 * u), (10.5 * u, 9 * u)], fill=255, width=w)
    elif name == "doc_add":
        d.polygon([(3 * u, 1.5 * u), (10 * u, 1.5 * u), (13 * u, 4.5 * u), (13 * u, 14.5 * u), (3 * u, 14.5 * u)], outline=255, width=w)
        d.line([(8 * u, 6 * u), (8 * u, 11.5 * u)], fill=255, width=w)
        d.line([(5.3 * u, 8.7 * u), (10.7 * u, 8.7 * u)], fill=255, width=w)
    elif name == "eraser":
        d.polygon([(9 * u, 2 * u), (14.5 * u, 7.5 * u), (8 * u, 14 * u), (5 * u, 14 * u), (1.5 * u, 10.5 * u)], outline=255, width=w)
        d.line([(5.5 * u, 6 * u), (11 * u, 11.5 * u)], fill=255, width=w)
    elif name == "list":
        for i in range(3):
            d.ellipse([1.5 * u, (3 + 4.5 * i) * u - 1, 3.5 * u, (5 + 4.5 * i) * u - 1], fill=255)
            d.line([(5.5 * u, (4 + 4.5 * i) * u), (14.5 * u, (4 + 4.5 * i) * u)], fill=255, width=w)
    elif name == "stopwatch":
        d.ellipse([2.5 * u, 3.5 * u, 13.5 * u, 14.5 * u], outline=255, width=w)
        d.line([(6.5 * u, 1.5 * u), (9.5 * u, 1.5 * u)], fill=255, width=w)
        d.line([(8 * u, 9 * u), (8 * u, 5.5 * u)], fill=255, width=w)
    elif name == "info":
        d.ellipse([1.5 * u, 1.5 * u, 14.5 * u, 14.5 * u], outline=255, width=w)
        d.ellipse([7.1 * u, 4 * u, 8.9 * u, 5.8 * u], fill=255)
        d.line([(8 * u, 7.5 * u), (8 * u, 12 * u)], fill=255, width=w)
    else:
        raise KeyError(name)
    return m.resize((n, n), Image.LANCZOS)


GLYPHS = ["search", "globe", "wifi", "volume", "mute", "bell", "power", "lock", "restart", "sun", "moon",
          "airplane", "nightlight", "focus", "gear", "chevron_right", "chevron_left", "chevron_up", "close",
          "minimize", "maximize", "restore", "user", "check", "apps", "plus", "display", "brush", "info",
          "play", "pause", "next", "prev", "arrow_left", "arrow_right", "arrow_up", "refresh", "home", "trash",
          "pencil", "save", "folder_add", "doc_add", "eraser", "list", "stopwatch"]


# ---------------------------------------------------------------- wallpapers

def wallpaper(dark, W=1920, H=1200, seed=7):
    rng = np.random.default_rng(seed)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    t = yy / H
    if dark:
        stops = [(0.0, (4, 8, 26)), (0.45, (9, 24, 58)), (0.8, (16, 50, 88)), (1.0, (12, 36, 66))]
    else:
        stops = [(0.0, (150, 190, 245)), (0.45, (196, 214, 248)), (0.78, (246, 224, 238)), (1.0, (255, 236, 222))]
    img = np.zeros((H, W, 3), np.float32)
    for (t0, c0), (t1, c1) in zip(stops, stops[1:]):
        m = (t >= t0) & (t <= t1)
        k = ((t - t0) / (t1 - t0))[..., None]
        img = np.where(m[..., None], np.array(c0) * (1 - k) + np.array(c1) * k, img)

    # aurora curtains: bright lower edge that fades upward, with vertical rays
    bands = [  # base y, amplitude, freq, phase, height, colour (dark), colour (light), strength
        (0.42, 0.06, 1.7, 0.3, 0.22, (61, 245, 190), (70, 210, 190), 1.0),
        (0.50, 0.05, 2.3, 2.1, 0.18, (80, 200, 255), (110, 170, 250), 0.8),
        (0.36, 0.05, 1.2, 4.0, 0.25, (150, 110, 255), (175, 140, 245), 0.75),
    ]
    xn = xx / W
    for base, amp, freq, ph, hgt, cd, cl, s in bands:
        edge = H * (base + amp * np.sin(2 * np.pi * freq * xn + ph) + 0.02 * np.sin(2 * np.pi * 7.3 * xn + ph * 2))
        d = (edge - yy) / (H * hgt)            # 0 at the lower edge, grows upward
        below = np.clip((yy - edge) / (H * 0.045), 0, None)
        dp = np.maximum(d, 0)
        prof = np.where(d >= 0, np.exp(-dp * 2.4) * (1 - 0.35 * np.exp(-dp * 30)), 0.65 * np.exp(-np.minimum(below * below, 50) * 2.5))
        rays = 0.55 + 0.45 * np.sin(2 * np.pi * (xn * 38 + 0.6 * np.sin(2 * np.pi * xn * 3 + ph)))
        rays = rays * (0.75 + 0.25 * np.sin(2 * np.pi * xn * 91 + ph))
        inten = prof * (0.55 + 0.45 * rays) * s
        col = np.array(cd if dark else cl, np.float32)
        if dark:
            img += inten[..., None] * col * 0.85
        else:
            a = np.clip(inten * 0.7, 0, 0.85)[..., None]
            img = img * (1 - a) + col * a

    if dark:  # stars in the upper sky
        n = 900
        sx, sy = rng.integers(0, W, n), (rng.random(n) ** 1.6 * H * 0.55).astype(int)
        b = rng.random(n) * 160 + 60
        for x, y, v in zip(sx, sy, b):
            img[y, x] = np.maximum(img[y, x], v)

    # two mountain ridges
    for k, (base, amp, col_d, col_l) in enumerate([(0.86, 0.13, (12, 26, 46), (150, 166, 206)),
                                                   (0.93, 0.08, (5, 12, 24), (112, 128, 176))]):
        def tri(f, ph):  # triangle wave in 0..1: straight slopes, sharp peaks
            v = xn * f + ph
            return 1 - 2 * np.abs(v - np.floor(v) - 0.5)
        p1, p2, p3 = tri(1.6 + 0.9 * k, 0.15 + 0.3 * k), tri(4.1 + 1.3 * k, 0.4), tri(10.7 + 2.9 * k, 0.05)
        ridge = H * (base - amp * (0.62 * p1 + 0.26 * p2 + 0.12 * p3))
        m = yy >= ridge
        img = np.where(m[..., None], np.array(col_d if dark else col_l, np.float32), img)

    im = Image.fromarray(img.clip(0, 255).astype(np.uint8), "RGB")
    im = im.filter(ImageFilter.GaussianBlur(1.2))
    return im


def cursor_arrow():
    S = SS
    pts = [(1, 1), (1, 19), (5.5, 15), (9, 22.5), (12, 21.2), (8.6, 14), (14.5, 14)]
    big = Image.new("RGBA", (18 * S, 26 * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    d.polygon([(x * S, y * S) for x, y in pts], fill=(255, 255, 255, 255), outline=(0, 0, 0, 255), width=int(1.3 * S))
    return big.resize((18, 26), Image.LANCZOS)


def avatar(n):
    im = Image.new("RGBA", (n * SS, n * SS), (0, 0, 0, 0))
    c = shape_mask(n * SS, lambda d: d.ellipse([0, 0, n * SS - 1, n * SS - 1], fill=255))
    paste_grad(im, c, hexc("8fb8ff"), hexc("6a7cf5"), 45)
    d = ImageDraw.Draw(im)
    u = n * SS / 32
    d.ellipse([11 * u, 6 * u, 21 * u, 16 * u], fill=(255, 255, 255, 235))
    sil = shape_mask(n * SS, lambda dd: dd.ellipse([5 * u, 18 * u, 27 * u, 40 * u], fill=255))
    sil = Image.composite(sil, Image.new("L", sil.size, 0), c)
    im.alpha_composite(Image.composite(Image.new("RGBA", im.size, (255, 255, 255, 235)), Image.new("RGBA", im.size, (0, 0, 0, 0)), sil))
    return im.resize((n, n), Image.LANCZOS)


# ---------------------------------------------------------------- sample photos (procedural)

def photo_lake(W=1280, H=800):
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    t = yy / H
    sky = np.stack([255 - 90 * t, 150 - 40 * t, 110 + 60 * t], -1)          # orange to violet
    horizon = 0.56
    hills = horizon - 0.07 * np.exp(-((xx / W - 0.28) ** 2) / 0.02) - 0.05 * np.exp(-((xx / W - 0.75) ** 2) / 0.03)
    img = sky.copy()
    sun = np.exp(-(((xx - W * 0.62) / (W * 0.035)) ** 2 + ((yy - H * 0.47) / (W * 0.035)) ** 2))
    img += sun[..., None] * np.array([60, 70, 40])
    land = (t > hills) & (t < horizon)
    img[land] = np.array([58, 40, 70])
    water = t >= horizon
    my = (2 * horizon * H - yy).clip(0, H - 1).astype(int)
    refl = img[my, xx.astype(int)] * 0.75 + np.array([10, 15, 35])
    ripple = 0.92 + 0.08 * np.sin(yy * 0.9 + np.sin(xx * 0.02) * 3)
    img[water] = (refl * ripple[..., None])[water]
    return Image.fromarray(img.clip(0, 255).astype(np.uint8), "RGB")


def photo_dunes(W=1280, H=800):
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    t = yy / H
    img = np.stack([120 + 100 * t, 170 + 50 * t, 230 - 10 * t], -1)
    for k, (base, amp, freq, col) in enumerate([(0.55, 0.06, 1.3, (226, 170, 110)), (0.68, 0.07, 1.9, (210, 145, 90)), (0.82, 0.05, 2.6, (190, 120, 75))]):
        edge = base + amp * np.sin(2 * np.pi * freq * xx / W + k * 1.7) + 0.02 * np.sin(2 * np.pi * 5.1 * xx / W + k)
        m = t > edge
        shade = 0.82 + 0.18 * np.cos(2 * np.pi * freq * xx / W + k * 1.7 + 0.9)
        img[m] = (np.array(col)[None, None, :] * shade[..., None])[m]
    return Image.fromarray(img.clip(0, 255).astype(np.uint8), "RGB")


def photo_city(W=1280, H=800, seed=3):
    rng = np.random.default_rng(seed)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    t = yy / H
    img = np.stack([20 + 40 * t, 24 + 30 * t, 60 + 50 * t], -1)
    x = 0
    while x < W:
        bw = int(rng.integers(40, 110)); bh = int(rng.integers(int(H * 0.2), int(H * 0.7)))
        top = H - bh
        img[top:, x:x + bw] = np.array([18, 20, 34]) + rng.integers(0, 12)
        for wy in range(top + 12, H - 10, 18):
            for wx in range(x + 8, x + bw - 8, 14):
                if rng.random() < 0.45:
                    c = np.array([255, 214, 140]) if rng.random() < 0.8 else np.array([160, 210, 255])
                    img[wy:wy + 8, wx:wx + 6] = c * (0.6 + 0.4 * rng.random())
        x += bw + int(rng.integers(2, 10))
    stars = rng.random((H, W)) > 0.9993
    img[stars & (t < 0.4)] = 230
    return Image.fromarray(img.clip(0, 255).astype(np.uint8), "RGB")


# ---------------------------------------------------------------- main

def build(out_path):
    inter = fetch_inter()
    ar = Archive()
    add_fonts(ar, inter)
    for name, fn in ICONS.items():
        for size in (16, 24, 32, 48):
            ar.add_rgba(f"icon/{name}/{size}", finish(fn(size * SS), size))
    for g in GLYPHS:
        for size in (16, 20):
            ar.add_mask(f"glyph/{g}/{size}", glyph(g, size))
    ar.add_rgba("cursor/arrow", cursor_arrow())
    ar.add_rgba("avatar/96", avatar(96))
    ar.add_rgba("avatar/32", avatar(32))
    for theme in ("light", "dark"):
        w = wallpaper(theme == "dark")
        ar.add(f"wall/{theme}", T_QOI, qoi_encode(w), *w.size)
        blur = w.resize((480, 300), Image.BILINEAR).filter(ImageFilter.GaussianBlur(10))
        ar.add(f"wallblur/{theme}", T_QOI, qoi_encode(blur), *blur.size)
    for name, fn in (("lake", photo_lake), ("dunes", photo_dunes), ("city", photo_city)):
        ph = fn()
        ar.add(f"photo/{name}", T_QOI, qoi_encode(ph), *ph.size)
    ar.add("license/inter", T_MASK, inter["LICENSE"], len(inter["LICENSE"]), 1)
    data = ar.bytes()
    Path(out_path).write_bytes(data)
    print(f"assets: {len(ar.items)} items, {len(data) / 1e6:.1f} MB -> {out_path}")


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else str(ROOT / "build" / "assets.bin")
    if len(sys.argv) > 2 and sys.argv[2] == "--preview":
        prev = ROOT / "build" / "preview"
        prev.mkdir(parents=True, exist_ok=True)
        wallpaper(True).save(prev / "wall-dark.png")
        wallpaper(False).save(prev / "wall-light.png")
        sheet = Image.new("RGBA", (len(ICONS) * 56 + 8, 64 + 2 * 28), (240, 243, 248, 255))
        for i, (name, fn) in enumerate(ICONS.items()):
            sheet.alpha_composite(finish(fn(48 * SS), 48), (8 + i * 56, 8))
        for i, g in enumerate(GLYPHS):
            m = glyph(g, 20)
            sheet.paste((30, 36, 48, 255), (8 + (i % 40) * 26, 64 + (i // 40) * 28), m)
        sheet.save(prev / "icons.png")
        photo_lake().save(prev / "photo-lake.png"); photo_dunes().save(prev / "photo-dunes.png"); photo_city().save(prev / "photo-city.png")
        print("preview written to", prev)
    else:
        build(out)
