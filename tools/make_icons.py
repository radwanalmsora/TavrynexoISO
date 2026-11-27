#!/usr/bin/env python3
"""Generates the colourful Tavrynexo ISO icon set (.ico, BMP-encoded, multi-size).
Run:  python3 tools/make_icons.py   (needs Pillow)"""
import os, struct
from PIL import Image, ImageDraw, ImageFilter

S = 512
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "res", "icons")


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))


def vgrad(w, h, c1, c2):
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        c = lerp(c1 + (255,) if len(c1) == 3 else c1, c2 + (255,) if len(c2) == 3 else c2, y / max(1, h - 1))
        for x in range(w):
            px[x, y] = c
    return im


def shape_grad(canvas, drawfn, c1, c2):
    m = Image.new("L", (S, S), 0)
    drawfn(ImageDraw.Draw(m))
    canvas.paste(vgrad(S, S, c1, c2), (0, 0), m)


def shadow(canvas, drawfn, off=10, blur=10, alpha=90):
    m = Image.new("L", (S, S), 0)
    drawfn(ImageDraw.Draw(m))
    m = m.filter(ImageFilter.GaussianBlur(blur)).point(lambda v: v * alpha // 255)
    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    layer.paste(Image.new("RGBA", (S, S), (20, 20, 40, 255)), (0, off), m)
    canvas.alpha_composite(layer)


def new_canvas():
    return Image.new("RGBA", (S, S), (0, 0, 0, 0))


def disc(cv, cx, cy, r, hole=0.18):
    shape_grad(cv, lambda d: d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=255), (238, 243, 252), (150, 165, 192))
    d = ImageDraw.Draw(cv)
    cols = [(255, 90, 120), (255, 190, 60), (90, 220, 140), (70, 170, 255), (170, 110, 255)]
    for i, c in enumerate(cols):
        rr = r * (0.88 - i * 0.075)
        d.arc((cx - rr, cy - rr, cx + rr, cy + rr), 200, 330, fill=c + (200,), width=max(2, int(r * 0.05)))
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=(110, 125, 155, 255), width=max(2, int(r * 0.03)))
    hr = r * hole
    d.ellipse((cx - hr * 1.7, cy - hr * 1.7, cx + hr * 1.7, cy + hr * 1.7), fill=(205, 214, 232, 255))
    m = Image.new("L", (S, S), 255)
    ImageDraw.Draw(m).ellipse((cx - hr, cy - hr, cx + hr, cy + hr), fill=0)
    cv.putalpha(Image.composite(cv.getchannel("A"), Image.new("L", (S, S), 0), m))


def badge(cv, cx, cy, r, c1, c2, glyph):
    f = lambda d: d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)
    shadow(cv, f, 8, 8, 110)
    shape_grad(cv, f, c1, c2)
    d = ImageDraw.Draw(cv)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=(255, 255, 255, 235), width=int(r * 0.10))
    glyph(d, cx, cy, r)


def plus(d, cx, cy, r):
    t = r * 0.20
    l = r * 0.52
    d.rounded_rectangle((cx - l, cy - t, cx + l, cy + t), t * .5, fill="white")
    d.rounded_rectangle((cx - t, cy - l, cx + t, cy + l), t * .5, fill="white")


def cross(d, cx, cy, r):
    l = r * 0.46
    w = int(r * 0.26)
    d.line((cx - l, cy - l, cx + l, cy + l), fill="white", width=w)
    d.line((cx - l, cy + l, cx + l, cy - l), fill="white", width=w)
    for sx in (-1, 1):
        for sy in (-1, 1):
            d.ellipse((cx + sx * l - w / 2, cy + sy * l - w / 2, cx + sx * l + w / 2, cy + sy * l + w / 2), fill="white")


def folder(cv, x0, y0, x1, y1, c_back, c_front):
    h = y1 - y0
    shadow(cv, lambda d: d.rounded_rectangle((x0, y0 + h * .12, x1, y1), 34, fill=255), 10, 10, 100)

    def back(d):
        d.rounded_rectangle((x0, y0, x0 + (x1 - x0) * .45, y0 + h * .35), 26, fill=255)
        d.rounded_rectangle((x0, y0 + h * .12, x1, y1), 30, fill=255)

    shape_grad(cv, back, c_back[0], c_back[1])
    shape_grad(cv, lambda d: d.rounded_rectangle((x0, y0 + h * .30, x1, y1), 30, fill=255), c_front[0], c_front[1])
    ImageDraw.Draw(cv).line((x0 + 30, y0 + h * .33, x1 - 30, y0 + h * .33), fill=(255, 255, 255, 120), width=6)


YEL_B = ((255, 196, 60), (240, 150, 20))
YEL_F = ((255, 222, 110), (255, 176, 40))


def ic_new():
    cv = new_canvas()
    pts = [(120, 40), (320, 40), (420, 140), (420, 472), (120, 472)]
    shadow(cv, lambda d: d.polygon(pts, fill=255))
    shape_grad(cv, lambda d: d.polygon(pts, fill=255), (255, 255, 255), (210, 224, 245))
    d = ImageDraw.Draw(cv)
    d.line(pts + [pts[0]], fill=(70, 120, 210, 255), width=16, joint="curve")
    d.polygon([(320, 40), (320, 140), (420, 140)], fill=(120, 170, 255, 255), outline=(70, 120, 210, 255))
    for i, y in enumerate((220, 270, 320)):
        d.rounded_rectangle((170, y, 300 + (i % 2) * 40, y + 20), 10, fill=(150, 175, 215, 255))
    badge(cv, 390, 400, 96, (90, 220, 120), (20, 160, 70), plus)
    return cv


def ic_open():
    cv = new_canvas()
    folder(cv, 40, 110, 430, 420, ((235, 140, 20), (200, 100, 10)), ((255, 205, 80), (250, 160, 30)))
    pts = [(110, 250), (480, 250), (410, 440), (40, 440)]
    shadow(cv, lambda d: d.polygon(pts, fill=255), 8, 8, 100)
    shape_grad(cv, lambda d: d.polygon(pts, fill=255), (255, 232, 130), (255, 180, 50))
    ImageDraw.Draw(cv).line(pts + [pts[0]], fill=(220, 130, 10, 255), width=10, joint="curve")
    return cv


def ic_save():
    cv = new_canvas()
    body = lambda d: d.polygon([(60, 60), (370, 60), (452, 142), (452, 452), (60, 452)], fill=255)
    shadow(cv, body)
    shape_grad(cv, body, (70, 150, 255), (20, 80, 200))
    d = ImageDraw.Draw(cv)
    d.rounded_rectangle((130, 60, 370, 190), 14, fill=(235, 240, 250, 255))
    d.rounded_rectangle((300, 82, 346, 168), 8, fill=(60, 100, 190, 255))
    d.rounded_rectangle((110, 260, 402, 452), 18, fill=(250, 252, 255, 255))
    for y in (310, 360, 410):
        d.rounded_rectangle((150, y, 362, y + 18), 9, fill=(170, 190, 225, 255))
    return cv


def ic_add():
    cv = new_canvas()
    disc(cv, 230, 250, 190)
    badge(cv, 366, 366, 124, (80, 225, 120), (15, 150, 65), plus)
    return cv


def ic_newdir():
    cv = new_canvas()
    folder(cv, 30, 100, 440, 410, YEL_B, YEL_F)
    badge(cv, 382, 380, 100, (90, 160, 255), (40, 90, 220), plus)
    return cv


def ic_delete():
    cv = new_canvas()
    badge(cv, 256, 256, 215, (255, 110, 110), (205, 30, 45), cross)
    return cv


def ic_extract():
    cv = new_canvas()
    body = lambda d: d.rounded_rectangle((50, 230, 462, 450), 36, fill=255)
    shadow(cv, body)
    shape_grad(cv, body, (90, 170, 255), (30, 90, 210))
    ImageDraw.Draw(cv).rounded_rectangle((90, 262, 422, 290), 14, fill=(255, 255, 255, 110))
    arrow = lambda dd: dd.polygon([(256, 30), (400, 175), (320, 175), (320, 300), (192, 300), (192, 175), (112, 175)], fill=255)
    shadow(cv, arrow, 6, 8, 110)
    shape_grad(cv, arrow, (255, 200, 70), (245, 120, 20))
    return cv


def ic_boot():
    cv = new_canvas()

    def bolt(d, cx, cy, r):
        d.polygon([(cx + 20, cy - r * .62), (cx - r * .42, cy + 14), (cx - 6, cy + 14), (cx - 24, cy + r * .62),
                   (cx + r * .42, cy - 22), (cx + 4, cy - 22)], fill="white")

    badge(cv, 256, 256, 215, (255, 150, 60), (215, 60, 40), bolt)
    return cv


def ic_mount():
    cv = new_canvas()
    disc(cv, 256, 200, 160)
    body = lambda d: d.rounded_rectangle((40, 330, 472, 460), 34, fill=255)
    shadow(cv, body)
    shape_grad(cv, body, (170, 120, 255), (100, 50, 200))
    d = ImageDraw.Draw(cv)
    d.rounded_rectangle((90, 372, 330, 396), 12, fill=(40, 20, 90, 255))
    d.ellipse((384, 368, 420, 404), fill=(110, 240, 150, 255))
    return cv


def ic_burn():
    cv = new_canvas()
    disc(cv, 256, 300, 190)
    flame = lambda d: d.polygon([(256, 20), (330, 120), (360, 190), (340, 270), (256, 300), (172, 270), (152, 190),
                                 (185, 140), (210, 175), (230, 110)], fill=255)
    shadow(cv, flame, 6, 8, 120)
    shape_grad(cv, flame, (255, 220, 60), (240, 60, 30))
    inner = lambda d: d.polygon([(256, 130), (305, 200), (295, 260), (256, 285), (217, 260), (207, 205)], fill=255)
    shape_grad(cv, inner, (255, 250, 190), (255, 170, 40))
    return cv


def ic_props():
    cv = new_canvas()

    def g(d, cx, cy, r):
        d.ellipse((cx - 28, cy - r * .62 - 28, cx + 28, cy - r * .62 + 28), fill="white")
        d.rounded_rectangle((cx - 28, cy - r * .22, cx + 28, cy + r * .6), 14, fill="white")
        d.rounded_rectangle((cx - 52, cy - r * .22, cx + 28, cy - r * .22 + 30), 12, fill="white")
        d.rounded_rectangle((cx - 52, cy + r * .6 - 30, cx + 52, cy + r * .6), 12, fill="white")

    badge(cv, 256, 256, 215, (90, 190, 255), (30, 100, 215), g)
    return cv


def ic_hash():
    cv = new_canvas()
    sh = lambda d: d.polygon([(256, 40), (440, 105), (430, 270), (256, 470), (82, 270), (72, 105)], fill=255)
    shadow(cv, sh)
    shape_grad(cv, sh, (60, 225, 200), (10, 130, 140))
    d = ImageDraw.Draw(cv)
    d.line([(256, 40), (440, 105), (430, 270), (256, 470), (82, 270), (72, 105), (256, 40)], fill=(255, 255, 255, 220), width=14, joint="curve")
    d.line([(165, 250), (232, 320), (355, 175)], fill="white", width=44, joint="curve")
    for p in ((165, 250), (232, 320), (355, 175)):
        d.ellipse((p[0] - 22, p[1] - 22, p[0] + 22, p[1] + 22), fill="white")
    return cv


def ic_app():
    cv = new_canvas()
    shape_grad(cv, lambda d: d.rounded_rectangle((16, 16, 496, 496), 110, fill=255), (60, 70, 220), (10, 160, 190))
    hl = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(hl).rounded_rectangle((16, 16, 496, 250), 110, fill=(255, 255, 255, 36))
    base_a = cv.getchannel("A")
    hl.putalpha(Image.composite(hl.getchannel("A"), Image.new("L", (S, S), 0), base_a))
    cv.alpha_composite(hl)
    disc(cv, 256, 262, 178)
    d = ImageDraw.Draw(cv)
    d.rounded_rectangle((200, 205, 312, 235), 14, fill=(40, 60, 170, 255))
    d.rounded_rectangle((241, 205, 271, 330), 14, fill=(40, 60, 170, 255))
    return cv


ICONS = dict(app=ic_app, new=ic_new, open=ic_open, save=ic_save, add=ic_add, newdir=ic_newdir, delete=ic_delete,
             extract=ic_extract, boot=ic_boot, mount=ic_mount, burn=ic_burn, props=ic_props, hash=ic_hash)


def bmp_entry(im):
    w, h = im.size
    px = im.convert("RGBA").load()
    hdr = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, w * h * 4, 0, 0, 0, 0)
    xor = bytearray()
    for y in range(h - 1, -1, -1):
        for x in range(w):
            r, g, b, a = px[x, y]
            xor += bytes((b, g, r, a))
    andm = bytes((((w + 31) // 32) * 4) * h)
    return hdr + bytes(xor) + andm


def write_ico(path, base, sizes):
    ents = [(s, bmp_entry(base.resize((s, s), Image.LANCZOS))) for s in sizes]
    out = struct.pack("<HHH", 0, 1, len(ents))
    off = 6 + 16 * len(ents)
    body = b""
    for s, data in ents:
        wb = s if s < 256 else 0
        out += struct.pack("<BBBBHHII", wb, wb, 0, 0, 1, 32, len(data), off + len(body))
        body += data
    with open(path, "wb") as f:
        f.write(out + body)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    sheet = Image.new("RGBA", (len(ICONS) * 140, 150), (240, 242, 247, 255))
    for i, (name, fn) in enumerate(ICONS.items()):
        base = fn()
        sizes = (16, 24, 32, 48, 64, 128) if name == "app" else (24, 32, 48, 64)
        write_ico(os.path.join(OUT, name + ".ico"), base, sizes)
        sheet.alpha_composite(base.resize((128, 128), Image.LANCZOS), (i * 140 + 6, 10))
    sheet.save(os.path.join(HERE, "icons_preview.png"))
    print("ok")
