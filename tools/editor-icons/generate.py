#!/usr/bin/env python3
"""Builds the editor icon font and its header from IBM Carbon and gamepad SVGs.

    pip install fonttools
    python tools/editor-icons/generate.py

The SVGs in use are vendored in ./svg. After adding a row to ICONS, pull the new
file from an unpacked @carbon/icons package (`npm pack @carbon/icons` runs no
install scripts, hence no telemetry):

    python tools/editor-icons/generate.py --carbon <unpacked>/package

Controller buttons (ICON_FG_PAD_*) come from ./gamepad, see extract_gamepad.py.
"""

import argparse
import math
import re
import shutil
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.misc.transform import Identity
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import SVGPath

TOOL_DIR = Path(__file__).resolve().parent
REPO = TOOL_DIR.parents[1]
SVG_DIR = TOOL_DIR / "svg"
GAMEPAD_DIR = TOOL_DIR / "gamepad"
FONT_PATH = REPO / "src/Editor/Resources/Fonts/CarbonIcons.ttf"
HEADER_PATH = REPO / "src/Editor/Theme/CarbonIconsFont.hpp"

FIRST_CODEPOINT = 0xE900
GAMEPAD_CODEPOINT = 0xEA00
# Same box as ImGui expects from the text fonts: one em, baseline 1/16 above the bottom.
EM = 1024
ASCENT = 960
DESCENT = EM - ASCENT

# (macro suffix, Carbon icon). Codepoints follow the order, so only append.
# The first three are repeated in include/Frigga/Editor/EditorIconBillboard.hpp.
ICONS = [
    ("VIDEO", "video"),
    ("VOLUME_UP", "volume--up"),
    ("MICROPHONE", "microphone"),
    ("ACTIVITY", "activity"),
    ("ARROW_LEFT", "arrow--left"),
    ("BELL", "notification"),
    ("BOUNDING_BOX", "select--01"),
    ("BUILD", "tool-kit"),
    ("CHECK_CIRCLE", "checkmark--outline"),
    ("CHEVRON_DOWN", "chevron--down"),
    ("CHEVRON_LEFT", "chevron--left"),
    ("CHEVRON_RIGHT", "chevron--right"),
    ("CLOSE_CIRCLE", "close--outline"),
    ("CODE", "code"),
    ("PREFAB", "copy"),
    ("CUBE", "cube"),
    ("CURSOR", "cursor--1"),
    ("DIRECTIONAL_LIGHT", "sun"),
    ("DOCUMENT", "document--blank"),
    ("DOWNLOAD", "download"),
    ("FIT", "maximize"),
    ("FOLDER", "folder"),
    ("FOLDER_ADD", "folder--add"),
    ("FOLDER_OPEN", "folder--open"),
    ("GAME_CONTROLLER", "game--console"),
    ("GRID", "grid"),
    ("IMAGE", "image"),
    ("LAYERS", "layers"),
    ("LIGHT", "idea"),
    ("LIST", "list"),
    ("LOCATION", "location"),
    ("METER", "meter"),
    ("MUSIC", "music"),
    ("SHAPES", "shapes"),
    ("PAUSE", "pause"),
    ("PLAY", "play"),
    ("POINT_LIGHT", "light--filled"),
    ("POWER", "power"),
    ("RENEW", "renew"),
    ("SAVE", "save"),
    ("SEARCH", "search"),
    ("SETTINGS", "settings"),
    ("SETTINGS_ADJUST", "settings--adjust"),
    ("STAR", "star"),
    ("STEP", "skip--forward"),
    ("STOP", "stop"),
    ("TRASH", "trash-can"),
    ("VIEW", "view"),
    ("VIEW_OFF", "view--off"),
    ("LOCKED", "locked"),
    ("UNLOCKED", "unlocked"),
    ("SKIP_BACK", "skip--back"),
    ("REPEAT", "repeat"),
]

# (macro suffix, file in ./gamepad)
GAMEPAD = [
    (f"PAD_{name.upper().replace('-', '_')}", name)
    for name in (
        "a b x y lb rb lt rt view menu ls rs dpad-up dpad-down dpad-left dpad-right "
        "stick-left-x stick-left-y stick-right-x stick-right-y "
        "ps-cross ps-circle ps-square ps-triangle ps-l1 ps-r1 ps-l2 ps-r2 ps-share "
        "ps-options ps-home ps-l3 ps-r3 ps-dpad-up ps-dpad-down ps-dpad-left ps-dpad-right "
        "ps-stick-left-x ps-stick-left-y ps-stick-right-x ps-stick-right-y"
    ).split()
]


def glyphs_in_font() -> list[tuple[int, str, Path]]:
    """(codepoint, macro suffix, SVG file) for every glyph."""
    ui = [(FIRST_CODEPOINT + i, s, SVG_DIR / f"{n}.svg") for i, (s, n) in enumerate(ICONS)]
    pad = [(GAMEPAD_CODEPOINT + i, s, GAMEPAD_DIR / f"{n}.svg") for i, (s, n) in enumerate(GAMEPAD)]
    return ui + pad


def vendor(package: Path) -> None:
    """Copies the listed icons, preferring the drawing hinted for 16 px."""
    SVG_DIR.mkdir(exist_ok=True)
    for _, name in ICONS:
        candidates = [package / "svg" / size / f"{name}.svg" for size in ("16", "32")]
        source = next((path for path in candidates if path.is_file()), None)
        if source is None:
            sys.exit(f"Carbon has no 16 or 32 px icon named '{name}'")
        shutil.copyfile(source, SVG_DIR / f"{name}.svg")
    shutil.copyfile(package / "LICENSE", FONT_PATH.with_name("CarbonIcons-LICENSE.txt"))


def as_matrix(path: Path, value: str) -> str:
    """Rewrites translate() and rotate(), since fontTools only parses matrix()."""
    match = re.fullmatch(r"\s*(translate|rotate|matrix)\(([^)]*)\)\s*", value)
    if match is None:
        sys.exit(f"{path.name}: unsupported transform '{value}'")
    kind, args = match[1], [float(v) for v in re.split(r"[\s,]+", match[2].strip())]
    if kind == "matrix":
        return value
    if kind == "translate":
        matrix = Identity.translate(args[0], args[1] if len(args) > 1 else 0)
    else:
        angle, cx, cy = args if len(args) == 3 else (args[0], 0, 0)
        matrix = Identity.translate(cx, cy).rotate(math.radians(angle)).translate(-cx, -cy)
    return f"matrix({' '.join(f'{v:.8f}' for v in matrix)})"


def visible_svg(path: Path) -> tuple[bytes, float, float]:
    """Returns the SVG without its unpainted shapes, and its viewBox width and height."""
    root = ET.parse(path).getroot()
    css = "".join(node.text or "" for node in root.iter() if node.tag.endswith("style"))
    hidden = set(re.findall(r"\.([\w-]+)\s*\{[^}]*fill:\s*none", css))

    def prune(parent: ET.Element) -> None:
        for child in list(parent):
            tag = child.tag.rsplit("}", 1)[-1]
            if (
                tag in ("defs", "title", "style")
                or child.get("fill") == "none"
                or child.get("class") in hidden
            ):
                parent.remove(child)
                continue
            if tag == "g" and child.get("transform"):
                sys.exit(f"{path.name}: group transforms are not supported")
            if child.get("transform"):
                child.set("transform", as_matrix(path, child.get("transform")))
            prune(child)

    prune(root)
    width, height = (float(v) for v in root.get("viewBox").split()[2:])
    return ET.tostring(root), width, height


def build_glyph(path: Path):
    """Returns the glyph and its advance: one em tall, as wide as the viewBox asks."""
    svg, width, height = visible_svg(path)
    pen = TTGlyphPen(None)
    scale = EM / height
    flipped = TransformPen(Cu2QuPen(pen, max_err=1.0), (scale, 0, 0, -scale, 0, ASCENT))
    SVGPath.fromstring(svg).draw(flipped)
    glyph = pen.glyph()
    if glyph.numberOfContours == 0:
        sys.exit(f"{path.name}: nothing to draw")
    return glyph, round(width * scale)


def build_font() -> None:
    entries = glyphs_in_font()
    glyphs = {".notdef": TTGlyphPen(None).glyph()}
    advances = {".notdef": EM}
    # Named by macro suffix: both directories may hold a file with the same name.
    for _, suffix, path in entries:
        glyphs[suffix], advances[suffix] = build_glyph(path)
    names = list(glyphs)

    builder = FontBuilder(EM, isTTF=True)
    builder.setupGlyphOrder(names)
    builder.setupCharacterMap({codepoint: suffix for codepoint, suffix, _ in entries})
    builder.setupGlyf(glyphs)
    table = builder.font["glyf"]
    metrics = {}
    for name in names:
        table[name].recalcBounds(table)
        metrics[name] = (advances[name], getattr(table[name], "xMin", 0))
    builder.setupHorizontalMetrics(metrics)
    builder.setupHorizontalHeader(ascent=ASCENT, descent=-DESCENT)
    builder.setupNameTable({"familyName": "Carbon Icons Frigga", "styleName": "Regular"})
    builder.setupOS2(sTypoAscender=ASCENT, sTypoDescender=-DESCENT,
                     usWinAscent=ASCENT, usWinDescent=DESCENT)
    builder.setupPost()
    # Fixed timestamps keep regeneration byte-identical.
    builder.updateHead(created=0, modified=0)
    builder.font.recalcTimestamp = False
    builder.save(FONT_PATH)


def utf8_literal(codepoint: int) -> str:
    return f'"\\u{codepoint:04x}"'


def build_header() -> None:
    entries = glyphs_in_font()
    width = max(len(suffix) for _, suffix, _ in entries)
    lines = [
        "// Generated by tools/editor-icons/generate.py. Do not edit.",
        "// Glyphs from IBM Carbon Icons (Apache-2.0); ICON_FG_PAD_* from tools/editor-icons/gamepad.",
        "",
        "#pragma once",
        "",
        f"#define ICON_MIN_FG 0x{FIRST_CODEPOINT:04x}",
        f"#define ICON_MAX_FG 0x{entries[-1][0]:04x}",
        "",
    ]
    lines += [
        f"#define ICON_FG_{suffix:<{width}} {utf8_literal(codepoint)}"
        for codepoint, suffix, _ in entries
    ]
    HEADER_PATH.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--carbon", type=Path, help="unpacked @carbon/icons package directory")
    args = parser.parse_args()
    if args.carbon:
        vendor(args.carbon)
    build_font()
    build_header()
    print(f"{len(glyphs_in_font())} glyphs -> {FONT_PATH.relative_to(REPO)}")


if __name__ == "__main__":
    main()
