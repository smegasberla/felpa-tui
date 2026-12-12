"""Renders a pty Session's emulated screen (colours, bold, dim, reverse) to PNG."""
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
DEFAULT_FG = (0xE6, 0xE9, 0xF2)
DEFAULT_BG = (0x0F, 0x11, 0x17)


def _rgb(name, default):
    if not name or name == "default":
        return default
    if len(name) == 6 and all(c in "0123456789abcdefABCDEF" for c in name):
        return tuple(int(name[i:i + 2], 16) for i in (0, 2, 4))
    table = {"black": (0, 0, 0), "red": (205, 49, 49), "green": (13, 188, 121),
             "brown": (229, 229, 16), "blue": (36, 114, 200), "magenta": (188, 63, 188),
             "cyan": (17, 168, 205), "white": (229, 229, 229)}
    return table.get(name, default)


def snapshot(session, path, size=18):
    font = ImageFont.truetype(FONT, size)
    cw = int(font.getlength("M"))
    ch = int(size * 1.35)
    cols, rows = session.cols, session.rows
    img = Image.new("RGB", (cols * cw, rows * ch), DEFAULT_BG)
    d = ImageDraw.Draw(img)
    for y in range(rows):
        for x in range(cols):
            c = session.screen.buffer[y][x]
            fg = _rgb(c.fg, DEFAULT_FG)
            bg = _rgb(c.bg, DEFAULT_BG)
            if c.reverse:
                fg, bg = bg, fg
            if c.bg != "default" or c.reverse:
                d.rectangle([x * cw, y * ch, (x + 1) * cw - 1, (y + 1) * ch - 1], fill=bg)
            if c.data.strip():
                if getattr(c, "dim", False):
                    fg = tuple(int(v * 0.6 + b * 0.4) for v, b in zip(fg, bg))
                d.text((x * cw, y * ch + 2), c.data, font=font, fill=fg)
    img.save(path)
    return path
