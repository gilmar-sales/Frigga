#!/usr/bin/env python3
"""Cuts the controller sheets (gamepad/*-sheet.svg) into one single-color SVG per glyph.

    pip install fonttools skia-pathops
    python tools/editor-icons/extract_gamepad.py

Only needed when a sheet or a glyph table changes; generate.py reads the results.

The sheets paint shapes over a dark background: light and colored shapes add to a
glyph, shapes in the background color cut it out.
"""

import xml.etree.ElementTree as ET
from pathlib import Path

import pathops
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.svgLib.path import SVGPath

OUT_DIR = Path(__file__).resolve().parent / "gamepad"
BACKGROUNDS = ("#1C212A", "#1C1F2A")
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


def outline(element: ET.Element, width: float) -> pathops.Path:
    """The area a stroke of @p element covers."""
    path = parse(element)
    path.stroke(width, pathops.LineCap.BUTT_CAP, pathops.LineJoin.MITER_JOIN, 4)
    path.convertConicsToQuads()
    path.simplify(fix_winding=True)
    return path


def painted_shapes(sheet: Path):
    """Yields (path, cuts) in paint order."""
    root = ET.parse(sheet).getroot()
    defs = {p.get("id"): p for p in root.iter(f"{SVG}path") if p.get("id")}

    def resolve(element: ET.Element) -> ET.Element:
        if element.tag != f"{SVG}use":
            return element
        return ET.Element(f"{SVG}path", d=defs[element.get(HREF)[1:]].get("d"))

    masks = {m.get("id"): parse(resolve(m[0])) for m in root.iter(f"{SVG}mask")}

    def walk(parent: ET.Element):
        for element in parent:
            tag = element.tag.removeprefix(SVG)
            if tag == "g":
                yield from walk(element)
                continue
            if tag in ("defs", "mask") or element.get("width") == "800":
                continue  # definitions and the backdrop
            shape = resolve(element)
            fill = element.get("fill")
            # Unpainted by default: the root sets fill="none".
            if fill not in (None, "none"):
                yield parse(shape), fill in BACKGROUNDS
            # Hairline strokes only thin the letters; the wider ones are part of the drawing.
            width = float(element.get("stroke-width", 1))
            stroke = element.get("stroke")
            if stroke is None or width < 0.5:
                continue
            covered = outline(shape, width)
            if mask := element.get("mask"):
                clip = masks[mask[len("url(#"):-1]]
                covered = pathops.op(covered, clip, pathops.PathOp.INTERSECTION,
                                     fix_winding=True)
            yield covered, stroke in BACKGROUNDS

    yield from walk(root)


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
    scale = min(1.0, HEIGHT / (y1 - y0))
    width = max((x1 - x0) * scale + MARGIN, 20.0)
    pen = SVGPathPen(None, lambda v: f"{v:.4f}".rstrip("0").rstrip("."))
    path.draw(TransformPen(pen, (scale, 0, 0, scale, width / 2 - cx * scale,
                                 HEIGHT / 2 - cy * scale)))
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width:g} {HEIGHT:g}">'
           f'<path d="{pen.getCommands()}"/></svg>\n')
    (OUT_DIR / f"{name}.svg").write_text(svg, encoding="utf-8", newline="\n")


def xbox_glyphs() -> dict[str, pathops.Path]:
    shapes = list(painted_shapes(OUT_DIR / "xbox-sheet.svg"))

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

    return glyphs


def playstation_glyphs() -> dict[str, pathops.Path]:
    shapes = list(painted_shapes(OUT_DIR / "playstation-sheet.svg"))

    def at(x, y, half_width=13.0, half_height=None):
        return compose(shapes, (x, y, half_width, half_height or half_width))

    glyphs = {
        "cross": at(130, 76),
        "circle": at(74, 76),
        "square": at(186, 76),
        "triangle": at(18, 76),
        "l1": at(186, 188, 18),
        "l2": at(242, 188, 18),
        "r1": at(466, 188, 18),
        "r2": at(522, 188, 18),
        "l3": at(74, 243, 19),
        "r3": at(356, 243, 19),
        "dpad-up": at(242, 132),
        "dpad-right": at(298, 132),
        "dpad-down": at(354, 132),
        "dpad-left": at(410, 132),
        # Only the pills: their captions are unreadable at icon size.
        "share": at(578, 134.5, 10, 9),
        "options": at(578, 78, 10, 9),
        "home": at(466, 77, 11),
    }

    # The sheet has left/right arrows only; turn them and the ring for the Y axis.
    for side, cx in (("left", 18), ("right", 300)):
        cy = 244
        glyphs[f"stick-{side}-x"] = at(cx, cy, 20)

        turned = []
        for path, cuts in shapes:
            x0, y0, x1, y1 = path.bounds
            x, y = center(path)
            near = abs(x - cx) <= 20 and abs(y - cy) <= 20
            if near and (x1 - x0 > 23 or abs(x - cx) > 9):
                rotated = pathops.Path()
                # A quarter turn about (cx, cy).
                path.draw(TransformPen(rotated.getPen(), (0, 1, -1, 0, cx + cy, cy - cx)))
                path = rotated
            turned.append((path, cuts))
        glyphs[f"stick-{side}-y"] = compose(turned, (cx, cy, 20, 20))

    return glyphs


def main() -> None:
    glyphs = xbox_glyphs()
    glyphs.update({f"ps-{name}": path for name, path in playstation_glyphs().items()})
    for name, path in glyphs.items():
        write(name, path)
    print(f"{len(glyphs)} glyphs -> {OUT_DIR}")


if __name__ == "__main__":
    main()
