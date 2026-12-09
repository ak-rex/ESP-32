import struct
import sys
import time
import zlib

import serial


def png(path, w, h, rows):
	def chunk(kind, data):
		c = struct.pack(">I", len(data)) + kind + data
		return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

	raw = b"".join(b"\x00" + r for r in rows)
	with open(path, "wb") as f:
		f.write(b"\x89PNG\r\n\x1a\n")
		f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
		f.write(chunk(b"IDAT", zlib.compress(raw, 9)))
		f.write(chunk(b"IEND", b""))


def rgb565_rows(data, w, h, stride):
	r5 = bytes(((v * 255 + 15) // 31) for v in range(32))
	g6 = bytes(((v * 255 + 31) // 63) for v in range(64))
	rows = []
	for y in range(h):
		px = struct.unpack_from("<%dH" % w, data, y * stride)
		out = bytearray(w * 3)
		for x, v in enumerate(px):
			out[3 * x] = r5[v >> 11]
			out[3 * x + 1] = g6[(v >> 5) & 0x3F]
			out[3 * x + 2] = r5[v & 0x1F]
		rows.append(bytes(out))
	return rows


def request(s):
	deadline = time.time() + 40
	while time.time() < deadline:
		s.baudrate = 115200
		s.timeout = 0.5
		s.reset_input_buffer()
		s.write(b"\nshot\n")
		wait = time.time() + 3
		while time.time() < wait:
			line = s.readline()
			if line.startswith(b"SHOTBAUD"):
				return int(line.split()[1])
			if line.startswith(b"SHOTFAIL"):
				sys.exit("the panel could not take the snapshot")
	sys.exit("no answer from the panel")


def receive(s, fast):
	s.baudrate = fast
	s.reset_input_buffer()
	s.timeout = 5
	head = None
	wait = time.time() + 5
	while time.time() < wait:
		line = s.readline()
		i = line.find(b"SHOT ")
		if i >= 0:
			head = line[i:].split()
			break
	if not head or len(head) < 6:
		return None, "no picture header"
	w, h, stride, length = (int(v) for v in head[1:5])
	crc = int(head[5], 16)
	data = bytearray()
	wait = time.time() + 120
	while len(data) < length and time.time() < wait:
		data += s.read(length - len(data))
	s.read(8)
	time.sleep(0.5)
	s.baudrate = 115200
	if len(data) < length:
		return None, "cut short (%d of %d bytes)" % (len(data), length)
	if zlib.crc32(bytes(data)) & 0xFFFFFFFF != crc:
		return None, "damaged in transfer"
	return (w, h, stride, bytes(data)), None


def main():
	port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"
	out = sys.argv[2] if len(sys.argv) > 2 else "adsb-radar.png"
	settle = int(sys.argv[3]) if len(sys.argv) > 3 else 25

	s = serial.Serial()
	s.port = port
	s.baudrate = 115200
	s.timeout = 0.2
	s.dtr = False
	s.rts = False
	s.open()

	seen = b""
	wait = time.time() + 2
	while time.time() < wait:
		seen += s.read(4096)
	if b"ESP-ROM" in seen or b"rst:" in seen:
		print("the panel restarted when the port opened, waiting %d s for planes" % settle)
		time.sleep(settle)

	for attempt in range(3):
		fast = request(s)
		print("snapshot taken, transferring (about 30 s)")
		pic, err = receive(s, fast)
		if pic:
			w, h, stride, data = pic
			png(out, w, h, rgb565_rows(data, w, h, stride))
			print("saved %s (%dx%d)" % (out, w, h))
			s.close()
			return
		print("picture %s, trying again" % err)
		time.sleep(1)
	s.close()
	sys.exit("could not get a clean picture")


if __name__ == "__main__":
	main()
