from __future__ import annotations

import json
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / ".artifacts" / "mouth-mask-grid"
OUT.mkdir(parents=True, exist_ok=True)

FACE_SCALE = 1.45
FACE_CENTER_X = 160
FACE_CENTER_Y = 120
MOUTH_X = 122
MOUTH_Y = 156
MOUTH_W = 76
MOUTH_H = 58

# Current firmware spans in drawMouthOverflowMaskOn().
# These are pre-scale local mask coordinates; firmware applies faceDelta().
SPANS = [
    (9, 9, 13), (9, 36, 40),
    (8, 7, 15), (8, 34, 42),
    (7, 5, 17), (7, 32, 44),
    (6, 4, 18), (6, 31, 46),
    (5, 4, 19), (5, 30, 46),
    (4, 4, 20), (4, 29, 46),
    (3, 4, 21), (3, 28, 46),
    (2, 4, 21), (2, 28, 46),
    (1, 4, 23), (1, 26, 46),
    (0, 4, 23), (0, 26, 46),
]

CELL = 12
LEFT = 68
TOP = 46
RIGHT = 24
BOTTOM = 40
W = LEFT + MOUTH_W * CELL + RIGHT
H = TOP + MOUTH_H * CELL + BOTTOM

def c_round(v: float) -> int:
    return int(math.floor(v + 0.5)) if v >= 0 else int(math.ceil(v - 0.5))

def face_x(x: int) -> int:
    return c_round(FACE_CENTER_X + ((x - FACE_CENTER_X) * FACE_SCALE))

def face_y(y: int) -> int:
    return c_round(FACE_CENTER_Y + ((y - FACE_CENTER_Y) * FACE_SCALE))

def face_delta(v: int) -> int:
    return c_round(v * FACE_SCALE)

def face_len(v: int) -> int:
    return max(1, c_round(v * FACE_SCALE))

def mx_from_global(x: int) -> int:
    return face_x(x) - MOUTH_X

def my_from_global(y: int) -> int:
    return face_y(y) - MOUTH_Y

def local_rect_to_px(x: int, y: int, w: int = 1, h: int = 1):
    return (LEFT + x * CELL, TOP + y * CELL, LEFT + (x + w) * CELL, TOP + (y + h) * CELL)

def safe_font(size=12):
    for name in ("arial.ttf", "C:/Windows/Fonts/arial.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except Exception:
            pass
    return ImageFont.load_default()

font = safe_font(12)
font_small = safe_font(10)
font_bold = safe_font(14)

mask_pixels: set[tuple[int, int]] = set()
for y, x0, x1 in SPANS:
    sx = face_delta(x0)
    sy = face_delta(y)
    sw = max(1, face_delta(x1 - x0 + 1))
    sh = max(1, face_delta(1))
    for yy in range(sy, min(MOUTH_H, sy + sh)):
        for xx in range(sx, min(MOUTH_W, sx + sw)):
            if 0 <= xx < MOUTH_W and 0 <= yy < MOUTH_H:
                mask_pixels.add((xx, yy))

# Approx current max-mouth geometry.
open_w = face_len(38)
open_h = face_len(24)
open_cx = mx_from_global(160)
open_cy = my_from_global(159)
open_x = open_cx - open_w // 2
open_y = open_cy - open_h // 2

tongue_x = open_x + face_len(3)
tongue_y = open_y + face_len(4)
tongue_w = max(face_len(8), open_w - face_len(6))
tongue_h = max(face_len(5), open_h - face_len(7))

nose_rect = (face_x(148) - MOUTH_X, face_y(136) - MOUTH_Y, face_len(24), face_len(14))
nose_circle = (face_x(160) - MOUTH_X, face_y(143) - MOUTH_Y, face_len(9))

cream_dots = [
    (mx_from_global(138), my_from_global(158), face_len(2)),
    (mx_from_global(182), my_from_global(158), face_len(2)),
]


def draw_base(title: str) -> tuple[Image.Image, ImageDraw.ImageDraw]:
    img = Image.new("RGB", (W, H), "white")
    d = ImageDraw.Draw(img)
    d.rectangle((LEFT, TOP, LEFT + MOUTH_W * CELL, TOP + MOUTH_H * CELL), fill=(247, 238, 204), outline=(20, 20, 20), width=2)
    # Pixel cells
    for y in range(MOUTH_H):
        for x in range(MOUTH_W):
            x0, y0, x1, y1 = local_rect_to_px(x, y)
            if x % 5 == 0 or y % 5 == 0:
                color = (190, 190, 190)
            else:
                color = (224, 224, 224)
            d.rectangle((x0, y0, x1, y1), outline=color)
    # Axes labels
    d.text((8, 8), title, fill=(0, 0, 0), font=font_bold)
    d.text((8, 26), f"local mouthCanvas coords: x=0..{MOUTH_W-1}, y=0..{MOUTH_H-1}; global origin=({MOUTH_X},{MOUTH_Y})", fill=(50, 50, 50), font=font)
    for x in range(0, MOUTH_W, 5):
        px = LEFT + x * CELL
        d.line((px, TOP - 5, px, TOP + MOUTH_H * CELL), fill=(110, 110, 110))
        d.text((px - 5, TOP - 22), str(x), fill=(0, 0, 0), font=font_small)
    for y in range(0, MOUTH_H, 5):
        py = TOP + y * CELL
        d.line((LEFT, py, LEFT + MOUTH_W * CELL + 5, py), fill=(110, 110, 110))
        d.text((LEFT - 34, py - 6), str(y), fill=(0, 0, 0), font=font_small)
    return img, d

img, d = draw_base("Mascobot mouth arena grid")
img.save(OUT / "mouth-arena-grid.png")

img, d = draw_base("Mascobot mouth arena - current shapes and mask")
# Current mask pixels
for x, y in mask_pixels:
    d.rectangle(local_rect_to_px(x, y), fill=(255, 191, 64), outline=(140, 85, 0))
# Max open mouth rough bounds
for rect, color, label in [
    ((open_x, open_y, open_w, open_h), (20, 20, 20), "open mouth max"),
    ((tongue_x, tongue_y, tongue_w, tongue_h), (190, 80, 100), "tongue"),
]:
    x, y, w0, h0 = rect
    d.rectangle(local_rect_to_px(x, y, w0, h0), outline=color, width=3)
    d.text((LEFT + x * CELL + 3, TOP + y * CELL + 3), label, fill=color, font=font_small)
# Nose overlay region
nx, ny, nw, nh = nose_rect
d.rectangle(local_rect_to_px(nx, ny, nw, nh), outline=(0, 0, 0), width=3)
ncx, ncy, nr = nose_circle
d.ellipse(local_rect_to_px(ncx - nr, ncy - nr, nr * 2 + 1, nr * 2 + 1), outline=(0, 0, 0), width=3)
d.text((LEFT + max(0, nx) * CELL + 3, TOP + max(0, ny) * CELL + 3), "nose overlay", fill=(0, 0, 0), font=font_small)
# Cream side masks
for cx, cy, r in cream_dots:
    d.ellipse(local_rect_to_px(cx - r, cy - r, r * 2 + 1, r * 2 + 1), outline=(30, 120, 180), width=2)
# Legend
legend_y = H - 30
d.rectangle((LEFT, legend_y, LEFT + 18, legend_y + 14), fill=(255, 191, 64), outline=(140,85,0))
d.text((LEFT + 24, legend_y), "orange = current drawMouthOverflowMaskOn pixels", fill=(0,0,0), font=font)
d.text((LEFT + 360, legend_y), "black outline = nose overlay footprint", fill=(0,0,0), font=font)
img.save(OUT / "mouth-arena-mask-overlay.png")

metadata = {
    "firmware_file": "firmware/main-face-speaker/src/main.cpp",
    "face_scale": FACE_SCALE,
    "mouth_canvas": {"x": MOUTH_X, "y": MOUTH_Y, "w": MOUTH_W, "h": MOUTH_H},
    "existing_spans_pre_scale": [{"y": y, "x0": x0, "x1": x1} for y, x0, x1 in SPANS],
    "existing_mask_pixels_after_scale": sorted([{"x": x, "y": y} for x, y in mask_pixels], key=lambda p: (p["y"], p["x"])),
    "open_mouth_max_rect_local": {"x": open_x, "y": open_y, "w": open_w, "h": open_h},
    "tongue_rect_local": {"x": tongue_x, "y": tongue_y, "w": tongue_w, "h": tongue_h},
    "nose_rect_local": {"x": nx, "y": ny, "w": nw, "h": nh},
    "nose_circle_local": {"cx": ncx, "cy": ncy, "r": nr},
}
(OUT / "mouth-mask-metadata.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")

# Small interactive editor for manual clicking and C++ span export.
html = f"""<!doctype html>
<html><head><meta charset='utf-8'><title>Mascobot Mouth Mask Editor</title>
<style>
body{{font-family:Arial,sans-serif;margin:16px;background:#111;color:#eee}}
canvas{{image-rendering:pixelated;border:1px solid #555;background:#f7eecc;cursor:crosshair}}
button{{margin:4px;padding:6px 10px}}
pre{{background:#1f1f1f;padding:12px;white-space:pre-wrap}}
</style></head><body>
<h2>Mascobot Mouth Mask Editor</h2>
<p>Click pixels to toggle mask. Orange = existing mask. Export gives compact C++ <code>MaskSpan</code> rows in local mouthCanvas coordinates.</p>
<canvas id='c' width='{MOUTH_W * 10}' height='{MOUTH_H * 10}'></canvas><br>
<button onclick='clearMask()'>Clear</button><button onclick='loadExisting()'>Load existing</button><button onclick='exportSpans()'>Export C++ spans</button>
<pre id='out'></pre>
<script>
const W={MOUTH_W}, H={MOUTH_H}, S=10;
const existing={json.dumps(sorted(list(mask_pixels)))};
let mask=new Set(existing.map(p=>p[0]+','+p[1]));
const c=document.getElementById('c'), ctx=c.getContext('2d');
function draw(){{
 ctx.fillStyle='#f7eecc'; ctx.fillRect(0,0,W*S,H*S);
 for(let y=0;y<H;y++)for(let x=0;x<W;x++){{
   if(mask.has(x+','+y)){{ctx.fillStyle='#ffbf40';ctx.fillRect(x*S,y*S,S,S);}}
   ctx.strokeStyle=(x%5===0||y%5===0)?'#777':'#ccc';ctx.strokeRect(x*S,y*S,S,S);
 }}
 ctx.strokeStyle='#000';ctx.lineWidth=2;ctx.strokeRect({nx}*S,{ny}*S,{nw}*S,{nh}*S);
 ctx.beginPath();ctx.arc({ncx}*S,{ncy}*S,{nr}*S,0,Math.PI*2);ctx.stroke();
 ctx.lineWidth=1;
}}
c.addEventListener('click',e=>{{const r=c.getBoundingClientRect();const x=Math.floor((e.clientX-r.left)/(r.width/W));const y=Math.floor((e.clientY-r.top)/(r.height/H));const k=x+','+y;if(mask.has(k))mask.delete(k);else mask.add(k);draw();}});
function loadExisting(){{mask=new Set(existing.map(p=>p[0]+','+p[1]));draw();}}
function clearMask(){{mask.clear();draw();}}
function exportSpans(){{
 let lines=[];
 for(let y=0;y<H;y++){{let x=0;while(x<W){{while(x<W&&!mask.has(x+','+y))x++;if(x>=W)break;let x0=x;while(x<W&&mask.has(x+','+y))x++;lines.push(`{{${{y}}, ${{x0}}, ${{x-1}}}},`);}}}}
 document.getElementById('out').textContent=lines.join('\n');
}}
draw();exportSpans();
</script></body></html>"""
(OUT / "mouth-mask-editor.html").write_text(html, encoding="utf-8")

print(OUT)
for name in ["mouth-arena-grid.png", "mouth-arena-mask-overlay.png", "mouth-mask-metadata.json", "mouth-mask-editor.html"]:
    print(OUT / name)
