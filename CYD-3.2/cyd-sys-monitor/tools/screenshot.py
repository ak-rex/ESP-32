import struct
import subprocess
import sys
import threading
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


def checksum(body):
	total = 0
	for c in body:
		total ^= c
	return b"%02X" % total


def unwrap(line):
	i = line.rfind(b"$")
	body, star, given = line[i + 1:].strip().rpartition(b"*")
	return body.decode() if i >= 0 and star and given == checksum(body) else None


def rgb(v):
	return bytes((((v >> 11) * 255 + 15) // 31, ((v >> 5 & 63) * 255 + 31) // 63, ((v & 31) * 255 + 15) // 31))


class Panel:
	def __init__(self, port):
		self.lock = threading.Lock()
		self.s = serial.Serial()
		self.s.port = port
		self.s.baudrate = 115200
		self.s.timeout = 0.5
		self.s.dtr = False
		self.s.rts = False
		self.s.open()
		self.feed = None

	def send(self, body):
		body = body.encode()
		with self.lock:
			self.s.write(b"$" + body + b"*" + checksum(body) + b"\n")

	def read(self, seconds):
		end = time.time() + seconds
		while time.time() < end:
			body = unwrap(self.s.readline())
			if body:
				yield body
				end = time.time() + seconds

	def start_feed(self, program="cyd-sys-monitor"):
		self.feed = subprocess.Popen([program, "-"], stdout=subprocess.PIPE)
		threading.Thread(target=self.forward, daemon=True).start()

	def forward(self):
		for line in self.feed.stdout:
			with self.lock:
				self.s.write(line)

	def picture(self):
		for attempt in range(3):
			w = h = 0
			rows = {}
			self.send("S")
			for body in self.read(10):
				part = body.split(",")
				if part[0] == "S":
					w, h = int(part[1]), int(part[2])
					rows = {}
				elif part[0] == "R":
					run = part[2]
					rows[int(part[1])] = b"".join(rgb(int(run[i + 2:i + 6], 16)) * int(run[i:i + 2], 16) for i in range(0, len(run), 6))
				elif part[0] == "E":
					break
			if h and len(rows) == h and all(len(r) == 3 * w for r in rows.values()):
				return w, h, [rows[y] for y in range(h)]
		sys.exit("could not get a clean picture")

	def close(self):
		if self.feed:
			self.feed.terminate()
			self.feed.wait()
		self.s.close()


def main():
	port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"
	out = sys.argv[2] if len(sys.argv) > 2 else "cyd-sys-monitor.png"
	settle = int(sys.argv[3]) if len(sys.argv) > 3 else 62

	panel = Panel(port)
	panel.start_feed()
	print("filling the graphs for %d s" % settle)
	time.sleep(settle)
	for tap in sys.argv[4:]:
		panel.send("X," + tap)
		time.sleep(1.2)
	w, h, rows = panel.picture()
	png(out, w, h, rows)
	print("saved %s (%dx%d)" % (out, w, h))
	panel.close()


if __name__ == "__main__":
	main()
