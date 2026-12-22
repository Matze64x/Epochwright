"""Makes epochwright.ico out of the two SVG files: make_ico.py <Chrome or Edge> <temporary directory>"""
import pathlib
import struct
import subprocess
import sys
import zlib

directory = pathlib.Path(__file__).resolve().parent
browser, work = sys.argv[1], pathlib.Path(sys.argv[2]).resolve()
sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
largest_small = 24


def read_png(data):
	"""the rows of an RGBA image with 8 bits per channel"""
	position, compressed = 8, b""
	while position < len(data):
		length, kind = struct.unpack(">I4s", data[position:position + 8])
		content = data[position + 8:position + 8 + length]
		if kind == b"IHDR":
			width, height, depth, color = struct.unpack(">IIBB", content[:10])
			assert (depth, color) == (8, 6)
		elif kind == b"IDAT":
			compressed += content
		position += length + 12
	raw, stride = zlib.decompress(compressed), width * 4
	rows, above = [], bytearray(stride)
	for y in range(height):
		start = y * (stride + 1)
		filter_type, row = raw[start], bytearray(raw[start + 1:start + 1 + stride])
		for x in range(stride):
			left = row[x - 4] if x >= 4 else 0
			corner = above[x - 4] if x >= 4 else 0
			estimate = left + above[x] - corner
			paeth = min((abs(estimate - left), 0, left), (abs(estimate - above[x]), 1, above[x]), (abs(estimate - corner), 2, corner))[2]
			row[x] = (row[x] + (0, left, above[x], (left + above[x]) // 2, paeth)[filter_type]) & 255
		rows.append(row)
		above = row
	return rows


def write_png(rows):
	def chunk(kind, content):
		return struct.pack(">I", len(content)) + kind + content + struct.pack(">I", zlib.crc32(kind + content))
	header = struct.pack(">IIBBBBB", len(rows[0]) // 4, len(rows), 8, 6, 0, 0, 0)
	return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(b"".join(b"\0" + row for row in rows), 9)) + chunk(b"IEND", b"")


def write_bitmap(rows):
	size = len(rows)
	pixels = b"".join(bytes(row[x + c] for x in range(0, size * 4, 4) for c in (2, 1, 0, 3)) for row in reversed(rows))
	# the alpha channel replaces the mask, which still has to be there
	mask = bytes((size + 31) // 32 * 4 * size)
	return struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(pixels) + len(mask), 0, 0, 0, 0) + pixels + mask


page = "<style>body{margin:0}img{position:absolute;top:0}</style>"
left = {}
position = 0
for size in sizes:
	name = "epochwright-small.svg" if size <= largest_small else "epochwright.svg"
	page += f'<img src="{(directory / name).as_uri()}" style="left:{position}px" width="{size}" height="{size}">'
	left[size] = position
	position += size
(work / "icon.html").write_text(page)
subprocess.run([browser, "--headless", "--disable-gpu", "--hide-scrollbars", "--force-device-scale-factor=1", "--default-background-color=00000000", f"--user-data-dir={work / 'browser'}", f"--window-size={position},400", f"--screenshot={work / 'icon.png'}", (work / "icon.html").as_uri()], check=True, capture_output=True, timeout=60)
sheet = read_png((work / "icon.png").read_bytes())
images = []
for size in sizes:
	rows = [row[left[size] * 4:(left[size] + size) * 4] for row in sheet[:size]]
	images.append(write_png(rows) if size == 256 else write_bitmap(rows))
entries, offset = b"", 6 + 16 * len(sizes)
for size, image in zip(sizes, images):
	entries += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(image), offset)
	offset += len(image)
(directory / "epochwright.ico").write_bytes(struct.pack("<HHH", 0, 1, len(sizes)) + entries + b"".join(images))
