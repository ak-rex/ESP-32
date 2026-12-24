import sys

from PIL import Image, ImageDraw, ImageFont

REGULAR = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"
BOLD = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
FONTS = [
	("font_9", REGULAR, 9, None),
	("font_10", REGULAR, 10, None),
	("font_12", REGULAR, 12, None),
	("font_13", REGULAR, 13, None),
	("font_16", REGULAR, 16, None),
	("font_18", REGULAR, 18, None),
	("font_20", REGULAR, 20, None),
	("font_24", REGULAR, 24, None),
	("font_10b", BOLD, 10, None),
	("font_13b", BOLD, 13, None),
	("font_17b", BOLD, 17, None),
	("font_20b", BOLD, 20, None),
	("font_26b", BOLD, 26, None),
	("font_30b", BOLD, 30, "0123456789"),
	("font_40b", BOLD, 40, "0123456789"),
	("font_60b", BOLD, 60, "0123456789"),
]
TALL = "bdfhklgjpqy()0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ%/"
PAD = 32


def render(font, ch):
	im = Image.new("L", (PAD * 3, PAD * 3), 0)
	ImageDraw.Draw(im).text((PAD, PAD * 2), ch, font=font, fill=255, anchor="ls")
	box = im.getbbox()
	if not box:
		return 0, 0, 0, 0, []
	x0, y0, x1, y1 = box
	return x0 - PAD, y0 - PAD * 2, x1 - x0, y1 - y0, list(im.crop(box).getdata())


def emit(out, name, path, size, only):
	font = ImageFont.truetype(path, size)
	shapes = [render(font, chr(c)) if not only or chr(c) in only else (0, 0, 0, 0, []) for c in range(32, 127)]
	tall = [shapes[ord(c) - 32] for c in only or TALL]
	top = min(s[1] for s in tall)
	bottom = max(s[1] + s[3] for s in tall)
	bits = bytearray()
	rows = []
	for c, (x, y, w, h, px) in zip(range(32, 127), shapes):
		rows.append("\t{%d, %d, %d, %d, %d, %d}," % (len(bits), w, h, x, y - top if w else 0, round(font.getlength(chr(c)))))
		nib = [(v * 15 + 127) // 255 for v in px]
		if len(nib) & 1:
			nib.append(0)
		bits += bytes(a << 4 | b for a, b in zip(nib[::2], nib[1::2]))
	out.append("static const uint8_t %s_bits[] = {" % name)
	for i in range(0, len(bits), 16):
		out.append("\t" + " ".join("0x%02x," % b for b in bits[i:i + 16]))
	out.append("};\n")
	out.append("static const glyph_t %s_glyph[] = {" % name)
	out.extend(rows)
	out.append("};\n")
	out.append("const font_t %s = {%s_glyph, %s_bits, %d};\n" % (name, name, name, bottom - top))
	return len(bits)


def main():
	out = ['#include "gfx.h"\n']
	total = sum(emit(out, *f) for f in FONTS)
	with open(sys.argv[1], "w") as f:
		f.write("\n".join(out))
	print("%d bytes of glyphs" % total)


if __name__ == "__main__":
	main()
