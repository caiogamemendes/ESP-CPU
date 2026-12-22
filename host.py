import serial
import struct
import time

PORT = "COM3"
BAUD = 921600
PROG_PATH = "prog.txt"
W, H = 108, 108

pygame = None
screen = None
scale = 1

def init_pygame():
    global pygame, screen, scale
    if pygame is not None:
        return
    import pygame as pg
    pygame = pg
    pygame.init()
    screen = pygame.display.set_mode((320, 320))
    pygame.display.set_caption("ESP32 CPU Video Out")
    scale = min(screen.get_width() // W, screen.get_height() // H)

def pump_events():
    if pygame is None:
        return True
    for event in pygame.event.get():
        if event.type == pygame.QUIT:
            return False
    return True

def render_rgb565(raw_bytes):
    init_pygame()
    pixels = struct.unpack(f"<{W * H}H", raw_bytes)
    rgb_bytes = bytearray(W * H * 3)
    idx = 0
    for v in pixels:
        if v == 65535:
            rgb_bytes[idx] = 255
            rgb_bytes[idx + 1] = 255
            rgb_bytes[idx + 2] = 255
        else:
            rgb_bytes[idx] = ((v >> 11) & 31) * 8
            rgb_bytes[idx + 1] = ((v >> 5) & 63) * 4
            rgb_bytes[idx + 2] = (v & 31) * 8
        idx += 3

    surf = pygame.image.frombuffer(bytes(rgb_bytes), (W, H), "RGB")
    big = pygame.transform.scale(surf, (W * scale, H * scale))
    screen.fill((0, 0, 0))
    screen.blit(big, ((screen.get_width() - W * scale) // 2, 0))
    pygame.display.flip()

ser = serial.Serial(PORT, BAUD, timeout=0.1)
time.sleep(1.5)

print("Connecting to ESP32...")
while True:
    ser.write(b"PING\n")
    ser.flush()
    raw = ser.readline()
    if raw and b"READY_FOR_FILE" in raw:
        break
    time.sleep(0.2)

with open(PROG_PATH, "r", encoding="utf-8") as f:
    raw_lines = [line.strip() for line in f if line.strip() and not line.strip().startswith(("#", "//"))]

labels = {}
clean_lines = []
for line in raw_lines:
    if line.endswith(":"):
        labels[line[:-1]] = len(clean_lines)
    else:
        clean_lines.append(line)

compiled_lines = []
for line in clean_lines:
    parts = line.split()
    if parts[0] == "JMP" and len(parts) >= 2 and parts[1] in labels:
        parts[1] = str(labels[parts[1]])
    compiled_lines.append(" ".join(parts))

for line in compiled_lines:
    ser.write((line + "\n").encode("utf-8"))
    ser.flush()
    time.sleep(0.005)

ser.write(b"\x04")
ser.flush()
print(f"Sent {PROG_PATH}. Running on ESP32...\n")

running = True
while running:
    if pump_events() is False:
        break

    raw = ser.readline()
    if len(raw) == 0:
        continue

    line = raw.decode(errors="ignore").strip()
    if line.startswith("OUT:"):
        print(line[5:])
    elif line == "FRAME":
        buf = bytearray()
        while len(buf) < W * H * 2:
            if pump_events() is False:
                running = False
                break
            chunk = ser.read(W * H * 2 - len(buf))
            if chunk:
                buf.extend(chunk)
        if len(buf) == W * H * 2:
            render_rgb565(bytes(buf))
            ser.write(b"OK\n")
            ser.flush()
    elif line.startswith("REQ_IMG "):
        init_pygame()
        img_path = line[8:]
        try:
            img = pygame.image.load(img_path).convert()
            img = pygame.transform.scale(img, (W, H))
            buf = bytearray()
            for y in range(H):
                for x in range(W):
                    r, g, b = img.get_at((x, y))[:3]
                    pixel = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
                    buf += struct.pack("<H", pixel)
            ser.write(buf)
        except Exception as e:
            print("Image loading error:", e)
            ser.write(b"\x00" * (W * H * 2))
        ser.flush()
    elif line == "HALTED":
        print("\nCPU Halted.")
        break

while pygame is not None and running:
    running = pump_events()
    time.sleep(0.05)

ser.close()
if pygame is not None:
    pygame.quit()
