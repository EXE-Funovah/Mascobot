"""Generate pixel-coordinate mouth grids from the current screen firmware geometry.

This intentionally mirrors the current mouthCanvas composition in
firmware/main-face-speaker/src/main.cpp.  The output is an inspection aid, not
firmware rendering code.
"""

from __future__ import annotations

import json
import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


PROJECT_ROOT = Path(__file__).resolve().parents[3]
OUT = PROJECT_ROOT / ".artifacts" / "mouth-grid" / "current-scale"
OUT.mkdir(parents=True, exist_ok=True)

# Current firmware constants.
FACE_SCALE = 1.45
FACE_CENTER_X = 160
FACE_CENTER_Y = 120
MOUTH_X = 122
MOUTH_Y = 156
MOUTH_W = 76
MOUTH_H = 58

BLACK_565 = 0x0000
CREAM_565 = 0xF77C
TONGUE_565 = 0xA24E

MOUTH_CLOSED_OUTLINE_THICKNESS = 5
MOUTH_OPEN_OUTLINE_THICKNESS = 7

# Current firmware drawMouthOverflowMaskOn() spans.
MASK_SPANS = [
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

# User-established closed boundary for the lip-overlap mask. Coordinates are
# mouthCanvas pixels, in (x, y) order. The wall pixels remain visible; only
# the enclosed interior is replaced with CREAM.
MASK_BOUNDARY = [
    (9, 4), (20, 4),
    (21, 4), (22, 5), (23, 6), (24, 6), (25, 6),
    (26, 7), (27, 8), (28, 8),
    (29, 9), (30, 9), (31, 9), (32, 9), (33, 10),
    (32, 11), (31, 12), (30, 13), (29, 14), (28, 15),
    (27, 16), (26, 17), (25, 17), (24, 18), (23, 18),
    (22, 19), (21, 19), (20, 19), (19, 19), (18, 19),
    (17, 19), (16, 19), (15, 19), (14, 19),
    (13, 18), (12, 18), (11, 17), (10, 16), (9, 15),
]

# Keep the same visual density as the original 50x33 grid while fitting the
# current 76x58 canvas on one image.
CELL = 16
LEFT = 78
TOP = 72
RIGHT = 32
BOTTOM = 54
IMAGE_W = LEFT + MOUTH_W * CELL + RIGHT
IMAGE_H = TOP + MOUTH_H * CELL + BOTTOM


def c_round(value: float) -> int:
    return math.floor(value + 0.5) if value >= 0 else math.ceil(value - 0.5)


def face_x(value: int) -> int:
    return c_round(FACE_CENTER_X + ((value - FACE_CENTER_X) * FACE_SCALE))


def face_y(value: int) -> int:
    return c_round(FACE_CENTER_Y + ((value - FACE_CENTER_Y) * FACE_SCALE))


def face_len(value: int) -> int:
    return max(1, c_round(value * FACE_SCALE))


def face_delta(value: int) -> int:
    return c_round(value * FACE_SCALE)


def mouth_x_from_global(value: int) -> int:
    return face_x(value) - MOUTH_X


def mouth_y_from_global(value: int) -> int:
    return face_y(value) - MOUTH_Y


def rgb565(value: int) -> tuple[int, int, int]:
    red = ((value >> 11) & 0x1F) * 255 // 31
    green = ((value >> 5) & 0x3F) * 255 // 63
    blue = (value & 0x1F) * 255 // 31
    return red, green, blue


def safe_font(size: int):
    for name in ("C:/Windows/Fonts/arial.ttf", "arial.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


FONT_TITLE = safe_font(20)
FONT_META = safe_font(13)
FONT_CELL = safe_font(9)
FONT_LEGEND = safe_font(12)


def clip_box(box: tuple[int, int, int, int]) -> tuple[int, int, int, int] | None:
    x0, y0, x1, y1 = box
    x0 = max(0, x0)
    y0 = max(0, y0)
    x1 = min(MOUTH_W - 1, x1)
    y1 = min(MOUTH_H - 1, y1)
    return (x0, y0, x1, y1) if x0 <= x1 and y0 <= y1 else None


def fill_round_rect(draw: ImageDraw.ImageDraw, x: int, y: int, width: int, height: int,
                    radius: int, color: tuple[int, int, int]) -> None:
    # Adafruit_GFX width/height are pixel extents; Pillow's endpoint is inclusive.
    box = clip_box((x, y, x + width - 1, y + height - 1))
    if box is None:
        return
    draw.rounded_rectangle(box, radius=max(0, min(radius, width // 2, height // 2)), fill=color)


def fill_circle(draw: ImageDraw.ImageDraw, cx: int, cy: int, radius: int,
                color: tuple[int, int, int]) -> None:
    box = clip_box((cx - radius, cy - radius, cx + radius, cy + radius))
    if box is not None:
        draw.ellipse(box, fill=color)


def draw_thick_line(draw: ImageDraw.ImageDraw, x0: int, y0: int, x1: int, y1: int,
                    color: tuple[int, int, int], width: int) -> None:
    draw.line((x0, y0, x1, y1), fill=color, width=width)


def draw_mouth_curve(draw: ImageDraw.ImageDraw, points: tuple[int, ...],
                     color: tuple[int, int, int], thickness: int) -> None:
    x0, y0, cx0, cy0, cx1, cy1, x1, y1 = points
    last_x, last_y = x0, y0
    radius = max(1, thickness // 2 - 1)
    for index in range(1, 57):
        t = index / 56.0
        inv = 1.0 - t
        x = int(inv**3 * x0 + 3 * inv**2 * t * cx0 + 3 * inv * t**2 * cx1 + t**3 * x1)
        y = int(inv**3 * y0 + 3 * inv**2 * t * cy0 + 3 * inv * t**2 * cy1 + t**3 * y1)
        draw_thick_line(draw, last_x, last_y, x, y, color, thickness)
        if 4 <= index <= 52:
            fill_circle(draw, x, y, radius, color)
        last_x, last_y = x, y


def draw_closed_mouth(draw: ImageDraw.ImageDraw) -> None:
    left = tuple(
        value
        for pair in (
            (mouth_x_from_global(160), mouth_y_from_global(150)),
            (mouth_x_from_global(154), mouth_y_from_global(160)),
            (mouth_x_from_global(146), mouth_y_from_global(164)),
            (mouth_x_from_global(139), mouth_y_from_global(157)),
        )
        for value in pair
    )
    right = tuple(
        value
        for pair in (
            (mouth_x_from_global(160), mouth_y_from_global(150)),
            (mouth_x_from_global(166), mouth_y_from_global(160)),
            (mouth_x_from_global(174), mouth_y_from_global(164)),
            (mouth_x_from_global(181), mouth_y_from_global(157)),
        )
        for value in pair
    )
    draw_mouth_curve(draw, left, rgb565(BLACK_565), face_len(MOUTH_CLOSED_OUTLINE_THICKNESS))
    draw_mouth_curve(draw, right, rgb565(BLACK_565), face_len(MOUTH_CLOSED_OUTLINE_THICKNESS))


def draw_overflow_mask(draw: ImageDraw.ImageDraw) -> None:
    cream = rgb565(CREAM_565)
    for y, x0, x1 in MASK_SPANS:
        x = face_delta(x0)
        y_scaled = face_delta(y)
        width = max(1, face_delta(x1 - x0 + 1))
        height = max(1, face_delta(1))
        box = clip_box((x, y_scaled, x + width - 1, y_scaled + height - 1))
        if box is not None:
            draw.rectangle(box, fill=cream)


def draw_nose_overlay(draw: ImageDraw.ImageDraw) -> None:
    nose = rgb565(BLACK_565)
    fill_round_rect(draw, face_x(148) - MOUTH_X, face_y(136) - MOUTH_Y,
                    face_len(24), face_len(14), face_len(8), nose)
    fill_circle(draw, face_x(160) - MOUTH_X, face_y(143) - MOUTH_Y,
                face_len(9), nose)


def point_inside_polygon(x: int, y: int, polygon: list[tuple[int, int]]) -> bool:
    """Return whether a pixel-center is strictly inside the user boundary."""
    inside = False
    previous_x, previous_y = polygon[-1]
    for current_x, current_y in polygon:
        crosses = (current_y > y) != (previous_y > y)
        if crosses:
            intersection_x = ((previous_x - current_x) * (y - current_y) /
                              (previous_y - current_y)) + current_x
            if x < intersection_x:
                inside = not inside
        previous_x, previous_y = current_x, current_y
    return inside


def apply_boundary_masks(image: Image.Image,
                         boundaries: list[list[tuple[int, int]]]) -> Image.Image:
    """Mask enclosed interiors while preserving all supplied wall pixels."""
    masked = image.copy()
    draw = ImageDraw.Draw(masked)
    boundary = {point for polygon in boundaries for point in polygon}
    cream = rgb565(CREAM_565)
    for y in range(MOUTH_H):
        for x in range(MOUTH_W):
            inside = any(point_inside_polygon(x, y, polygon) for polygon in boundaries)
            if (x, y) not in boundary and inside:
                draw.point((x, y), fill=cream)
    return masked


def apply_boundary_mask(image: Image.Image) -> Image.Image:
    """Mask only the original enclosed interior."""
    return apply_boundary_masks(image, [MASK_BOUNDARY])


def mirror_left_half_over_x38(image: Image.Image) -> Image.Image:
    """Mirror source columns x=0..37 onto the right half of the 76px canvas."""
    mirrored = image.copy()
    for y in range(MOUTH_H):
        for x in range(38):
            mirrored.putpixel((75 - x, y), image.getpixel((x, y)))
    return mirrored


def mirror_boundary_over_x38(boundary: list[tuple[int, int]]) -> list[tuple[int, int]]:
    """Mirror a boundary from the left side onto x=38's right side."""
    return [(75 - x, y) for x, y in boundary]


def render_mouth(level: int | None) -> Image.Image:
    image = Image.new("RGB", (MOUTH_W, MOUTH_H), rgb565(CREAM_565))
    draw = ImageDraw.Draw(image)
    if level is not None:
        # drawOpenMouthLevelOnCanvas(), at maximum mouth level.
        h = 11 + int((level - 1) * (24 - 11) / (100 - 1))
        w = 24 + int((level - 1) * (38 - 24) / (100 - 1))
        sw, sh = face_len(w), face_len(h)
        cx, cy = mouth_x_from_global(160), mouth_y_from_global(159)
        x, y = cx - sw // 2, cy - sh // 2
        fill_round_rect(draw, x, y, sw, sh, min(sw, sh) // 2, rgb565(BLACK_565))
        tongue_x, tongue_y = x + face_len(3), y + face_len(4)
        tongue_w = max(face_len(8), sw - face_len(6))
        tongue_h = max(face_len(5), sh - face_len(7))
        fill_round_rect(draw, tongue_x, tongue_y, tongue_w, tongue_h,
                        min(tongue_w, tongue_h) // 2, rgb565(TONGUE_565))
        fill_circle(draw, mouth_x_from_global(138), mouth_y_from_global(158), face_len(2), rgb565(CREAM_565))
        fill_circle(draw, mouth_x_from_global(182), mouth_y_from_global(158), face_len(2), rgb565(CREAM_565))
        draw_overflow_mask(draw)
    draw_closed_mouth(draw)
    draw_nose_overlay(draw)
    return image


def draw_grid(rendered: Image.Image, title: str, subtitle: str, legend: str,
              row_start: int = 0, row_end: int = MOUTH_H,
              cell: int = CELL, left: int = LEFT, top: int = TOP,
              right: int = RIGHT, bottom: int = BOTTOM,
              cell_font=None) -> Image.Image:
    row_start = max(0, row_start)
    row_end = min(MOUTH_H, row_end)
    visible_rows = row_end - row_start
    cell_font = cell_font or FONT_CELL
    image_w = left + MOUTH_W * cell + right
    image_h = top + visible_rows * cell + bottom
    image = Image.new("RGB", (image_w, image_h), "white")
    draw = ImageDraw.Draw(image)
    draw.text((12, 10), title, fill="black", font=FONT_TITLE)
    draw.text((12, 40), subtitle, fill=(50, 50, 50), font=FONT_META)

    origin_x, origin_y = left, top
    for y in range(row_start, row_end):
        for x in range(MOUTH_W):
            x0, y0 = origin_x + x * cell, origin_y + (y - row_start) * cell
            x1, y1 = x0 + cell - 1, y0 + cell - 1
            draw.rectangle((x0, y0, x1, y1), fill=rendered.getpixel((x, y)), outline=(185, 185, 185))
            label = f"{x},{y}"
            bbox = draw.textbbox((0, 0), label, font=cell_font)
            tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
            draw.text((x0 + (cell - tw) // 2, y0 + (cell - th) // 2 - 1), label,
                      fill="white" if sum(rendered.getpixel((x, y))) < 300 else "black",
                      font=cell_font)

    # Coordinate rulers match the original grid style.
    for x in range(0, MOUTH_W, 5):
        px = origin_x + x * cell
        draw.line((px, origin_y - 7, px, origin_y + visible_rows * cell), fill=(100, 100, 100))
        draw.text((px + 1, origin_y - 25), str(x), fill="black", font=FONT_META)
    for y in range(row_start, row_end, 5):
        py = origin_y + (y - row_start) * cell
        draw.line((origin_x, py, origin_x + MOUTH_W * cell + 6, py), fill=(100, 100, 100))
        draw.text((origin_x - 34, py - 7), str(y), fill="black", font=FONT_META)

    legend_y = origin_y + visible_rows * cell + 16
    swatches = [(rgb565(CREAM_565), "cream background / muzzle color"),
                (rgb565(TONGUE_565), "tongue render color"),
                (rgb565(BLACK_565), legend)]
    for index, (color, label) in enumerate(swatches):
        y = legend_y + index * 19
        draw.rectangle((origin_x, y, origin_x + 18, y + 14), fill=color, outline=(20, 20, 20))
        draw.text((origin_x + 26, y - 1), label, fill="black", font=FONT_LEGEND)
    return image


def main() -> None:
    closed = render_mouth(None)
    opened = render_mouth(100)
    opened_boundary_masked = apply_boundary_mask(opened)
    mirrored_lips = mirror_left_half_over_x38(opened)
    mirrored_boundary = mirror_boundary_over_x38(MASK_BOUNDARY)
    mirrored_lips_both_masks = apply_boundary_masks(
        mirrored_lips, [MASK_BOUNDARY, mirrored_boundary])

    subtitle = (f"Current mouthCanvas coords x=0..{MOUTH_W - 1}, y=0..{MOUTH_H - 1}; "
                f"global origin=({MOUTH_X},{MOUTH_Y}); FACE_SCALE={FACE_SCALE}")
    draw_grid(closed, "Closed mouth render - current scale - real pixel colors + coordinates",
              subtitle, "mouth line / fill color").save(OUT / "mouth-render-closed-colored-grid.png")
    draw_grid(opened, "Speaking mouth render at max-open - current scale - real pixel colors + coordinates",
              subtitle, "mouth line / fill color").save(OUT / "mouth-render-open-max-colored-grid.png")

    # The firmware mask is already part of the open composition; this explicit
    # copy keeps the same three-file workflow as the original grid set.
    draw_grid(opened, "Speaking mouth render at max-open - current scale - mask reference",
              subtitle, "mouth line / fill / mask color").save(OUT / "mouth-render-open-max-colored-grid-masked.png")
    draw_grid(closed, "Closed mouth render - current scale - mask reference",
              subtitle, "mouth line / fill / mask color").save(OUT / "mouth-render-closed-colored-grid-masked.png")
    draw_grid(opened_boundary_masked,
              "Speaking mouth render at max-open - lip overlap interior mask",
              subtitle + "; boundary pixels preserved", "mouth line / fill / cream mask color").save(
                  OUT / "mouth-render-open-max-colored-grid-lip-mask.png")

    # Zoomed inspection view for manual pixel masking.  Rows 0..40 contain the
    # nose and mouth; omitting the unused lower canvas leaves enough room for
    # each x,y label to remain readable.
    zoom_cell = 30
    zoom_font = safe_font(14)
    zoom_subtitle = subtitle + "; showing rows y=0..40"
    draw_grid(closed, "Closed mouth render - current scale - rows 0..40 zoom",
              zoom_subtitle, "mouth line / fill color", row_end=41,
              cell=zoom_cell, left=90, top=86, right=40, bottom=60,
              cell_font=zoom_font).save(OUT / "mouth-render-closed-colored-grid-row0-40-zoom.png")
    draw_grid(opened, "Speaking mouth render at max-open - current scale - rows 0..40 zoom",
              zoom_subtitle, "mouth line / fill color", row_end=41,
              cell=zoom_cell, left=90, top=86, right=40, bottom=60,
              cell_font=zoom_font).save(OUT / "mouth-render-open-max-colored-grid-row0-40-zoom.png")
    draw_grid(mirrored_lips,
              "Speaking mouth render - left half mirrored over x=38",
              subtitle + "; source x=0..37 mirrored to x=38..75",
              "unmasked mirrored mouth render").save(
                  OUT / "mouth-render-open-max-colored-grid-left-mirrored-x38.png")
    draw_grid(mirrored_lips_both_masks,
              "Speaking mouth render - mirrored lips + both manual masks",
              subtitle + "; x=0..37 mirrored to x=38..75; masks preserved",
              "mirrored lips / both cream masks").save(
                  OUT / "mouth-render-open-max-colored-grid-lip-mask-both-sides-x38.png")
    draw_grid(mirrored_lips_both_masks,
              "Speaking mouth render - mirrored lips + both masks - rows 0..40 zoom",
              zoom_subtitle + "; x=0..37 mirrored to x=38..75; masks preserved",
              "mirrored lips / both cream masks", row_end=41,
              cell=zoom_cell, left=90, top=86, right=40, bottom=60,
              cell_font=zoom_font).save(
                  OUT / "mouth-render-open-max-colored-grid-lip-mask-both-sides-x38-row0-40-zoom.png")
    draw_grid(opened_boundary_masked,
              "Speaking mouth render - lip overlap mask - rows 0..40 zoom",
              zoom_subtitle + "; boundary pixels preserved",
              "mouth line / fill / cream mask color", row_end=41,
              cell=zoom_cell, left=90, top=86, right=40, bottom=60,
              cell_font=zoom_font).save(OUT / "mouth-render-open-max-colored-grid-lip-mask-row0-40-zoom.png")

    metadata = {
        "source": "Mascobot/firmware/main-face-speaker/src/main.cpp",
        "face_scale": FACE_SCALE,
        "mouth_canvas": {"x": MOUTH_X, "y": MOUTH_Y, "w": MOUTH_W, "h": MOUTH_H},
        "outputs": [
            "mouth-render-closed-colored-grid.png",
            "mouth-render-open-max-colored-grid.png",
            "mouth-render-open-max-colored-grid-masked.png",
            "mouth-render-closed-colored-grid-masked.png",
        ],
    }
    (OUT / "metadata.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")
    print(f"Generated current-scale mouth grids in {OUT}")


if __name__ == "__main__":
    main()
