#!/usr/bin/env python3
"""Cuts the controller sheet (gamepad/sheet.svg) into one single-color SVG per glyph.

    pip install fonttools skia-pathops
    python tools/editor-icons/extract_gamepad.py

Only needed when the sheet or GLYPHS change; generate.py reads the results.

The sheet paints shapes over a dark background: light and colored shapes add to a
glyph, shapes in the background color cut it out.
"""

import xml.etree.ElementTree as ET
from pathlib import Path

import pathops
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.svgLib.path import SVGPath

OUT_DIR = Path(__file__).resolve().parent / "gamepad"
BACKGROUND = "#1C212A"
SVG = "{http://www.w3.org/2000/svg}"
HREF = "{http://www.w3.org/1999/xlink}href"
# One height for all, so the buttons keep their relative sizes in the font.
HEIGHT = 26.0
MARGIN = 2.0


def parse(element: ET.Element) -> pathops.Path:
    wrapper = ET.Element(f"{SVG}svg")
    wrapper.append(element)
    path = pathops.Path()
    SVGPath.fromstring(ET.tostring(wrapper)).draw(path.getPen())
    if element.get("fill-rule") == "evenodd":
        path.fillType = pathops.FillType.EVEN_ODD
        path.simplify(fix_winding=True)
    return path


def rect_path(x: float, y: float, width: float, height: float) -> pathops.Path:
    return parse(ET.Element(f"{SVG}rect", x=str(x), y=str(y),
                            width=str(width), height=str(height)))


def painted_shapes(sheet: Path):
    """Yields (path, cuts) in paint order."""
    root = ET.parse(sheet).getroot()
    defs = {p.get("id"): p for p in root.iter(f"{SVG}path") if p.get("id")}
    for element in root:
        tag = element.tag.removeprefix(SVG)
        if tag in ("defs", "mask"):
            continue
        if element.get("width") == "800":
            continue  # the backdrop
        if element.get("stroke"):
            # One stroke matters: the gap around the front window of the View button,
            # masked to the inside of its rect. The rest only thins letters by a hair.
            if tag == "rect" and element.get("stroke-width") == "2.25":
                x, y, w, h = (float(element.get(k)) for k in ("x", "y", "width", "height"))
                inset = float(element.get("stroke-width")) / 2
                ring = pathops.op(
                    rect_path(x, y, w, h),
                    rect_path(x + inset, y + inset, w - 2 * inset, h - 2 * inset),
                    pathops.PathOp.DIFFERENCE,
                )
                yield ring, True
            continue
        fill = element.get("fill")
        if tag == "use":
            element = ET.Element(f"{SVG}path", d=defs[element.get(HREF)[1:]].get("d"))
        yield parse(element), fill == BACKGROUND


def center(path: pathops.Path) -> tuple[float, float]:
    x0, y0, x1, y1 = path.bounds
    return (x0 + x1) / 2, (y0 + y1) / 2


def compose(shapes, box) -> pathops.Path:
    """Paints the shapes centered inside box = (x, y, half width, half height)."""
    cx, cy, hw, hh = box
    result = pathops.Path()
    for path, cuts in shapes:
        x, y = center(path)
        if abs(x - cx) <= hw and abs(y - cy) <= hh:
            operation = pathops.PathOp.DIFFERENCE if cuts else pathops.PathOp.UNION
            result = pathops.op(result, path, operation, fix_winding=True)
    assert result.bounds != (0, 0, 0, 0), f"nothing at {box}"
    return result


def moved(path: pathops.Path, dx: float, dy: float) -> pathops.Path:
    result = pathops.Path()
    path.draw(TransformPen(result.getPen(), (1, 0, 0, 1, dx, dy)))
    return result


def union(*paths: pathops.Path) -> pathops.Path:
    result = paths[0]
    for path in paths[1:]:
        result = pathops.op(result, path, pathops.PathOp.UNION, fix_winding=True)
    return result


def write(name: str, path: pathops.Path) -> None:
    x0, y0, x1, y1 = path.bounds
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    width = max(x1 - x0 + MARGIN, 20.0)
    pen = SVGPathPen(None, lambda v: f"{v:.4f}".rstrip("0").rstrip("."))
    path.draw(TransformPen(pen, (1, 0, 0, 1, width / 2 - cx, HEIGHT / 2 - cy)))
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width:g} {HEIGHT:g}">'
           f'<path d="{pen.getCommands()}"/></svg>\n')
    (OUT_DIR / f"{name}.svg").write_text(svg, encoding="utf-8", newline="\n")


def main() -> None:
    shapes = list(painted_shapes(OUT_DIR / "sheet.svg"))

    def at(x, y, half=13.0):
        return compose(shapes, (x, y, half, half))

    glyphs = {
        # Face buttons (the colored row).
        "a": at(178, 98),
        "b": at(218, 98),
        "x": at(258, 98),
        "y": at(298, 98),
        "lb": at(180.75, 138),
        "rb": at(225.75, 138),
        "lt": at(270.5, 138),
        "rt": at(307.75, 138),
        "dpad-left": at(218, 178),
        "dpad-up": at(258, 178),
        "dpad-right": at(298, 178),
        "dpad-down": at(338, 178),
        # Stick clicks: the cap with the arrow pushing down on it.
        "ls": at(261.75, 260.5),
        "rs": at(303.25, 260.5),
        "view": at(218, 301),
        "menu": at(178, 301),
    }

    # The sheet draws one arrow per stick glyph; an axis needs the opposite pair.
    # Each stick glyph is (circle center x, y), arrow 9 to 13 units off it.
    def arrow(x, y, dx, dy):
        return compose(shapes, (x + dx, y + dy, 3, 3))

    for side, up, down, right, left in (
        ("left", (341, 221), (421, 217.25), (498.75, 218.75), (582.875, 218.75)),
        ("right", (381, 221), (461, 217.25), (538.75, 218.75), (622.875, 218.75)),
    ):
        glyphs[f"stick-{side}-x"] = union(
            at(*right),
            moved(arrow(*left, -11, 0), right[0] - left[0], right[1] - left[1]),
        )
        glyphs[f"stick-{side}-y"] = union(
            at(*up),
            moved(arrow(*down, 0, 11), up[0] - down[0], up[1] - down[1]),
        )

    for name, path in glyphs.items():
        write(name, path)
    print(f"{len(glyphs)} glyphs -> {OUT_DIR}")


if __name__ == "__main__":
    main()
