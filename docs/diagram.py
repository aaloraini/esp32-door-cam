# Door Cam v2 hardware diagram (monochrome). Run: python3 diagram.py
F = "Helvetica, Arial, sans-serif"
K = "#000000"
out = []
def a(s): out.append(s)
def rect(x, y, w, h): a(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="none" stroke="{K}" stroke-width="1.5"/>')
def ln(x1, y1, x2, y2, w=1.5, dash=None):
    d = f' stroke-dasharray="{dash}"' if dash else ''
    a(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{K}" stroke-width="{w}"{d}/>')
def t(x, y, s, size=13, anchor="middle"):
    a(f'<text x="{x}" y="{y}" font-family="{F}" font-size="{size}" fill="{K}" text-anchor="{anchor}">{s}</text>')
def dot(x, y): a(f'<circle cx="{x}" cy="{y}" r="3" fill="{K}"/>')
def antenna(x, y):  # y = top of mast
    ln(x, y, x, y + 22); ln(x - 10, y, x, y + 10); ln(x + 10, y, x, y + 10); ln(x - 10, y, x + 10, y)
def cap(x, y1, y2, polar=False):
    m = (y1 + y2) / 2
    ln(x, y1, x, m - 5); ln(x, m + 5, x, y2)
    ln(x - 12, m - 5, x + 12, m - 5, 2)
    if polar:
        a(f'<path d="M {x-12} {m+8} Q {x} {m+2} {x+12} {m+8}" fill="none" stroke="{K}" stroke-width="2"/>')
        t(x - 16, m - 9, "+", 12)
    else:
        ln(x - 12, m + 5, x + 12, m + 5, 2)

W, H = 920, 400
a(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 60 {W} {H-60}" width="{W}" height="{H-60}">')
a(f'<rect y="60" width="{W}" height="{H-60}" fill="#ffffff"/>')

# S1 door sensor (wireless)
rect(40, 150, 150, 100)
t(115, 182, "S1  door sensor"); t(115, 204, "EV1527, 433 MHz", 12); t(115, 222, "CR2032", 12)
antenna(160, 118); ln(160, 140, 160, 150)

# RF link
ln(178, 120, 392, 100, 1, "5 4")
t(285, 100, "433 MHz RF", 12)

# U2 RXB6
rect(300, 120, 160, 160)
t(370, 186, "U2  RXB6"); t(370, 206, "433 MHz receiver", 12)
ln(410, 100, 410, 120); antenna(410, 78); t(418, 116, "ANT", 11, "start")
# DER no-connect
ln(370, 280, 370, 296); ln(364, 290, 376, 302); ln(376, 290, 364, 302); t(378, 276, "DER", 11, "start"); t(382, 300, "NC", 11, "start")
# right side pins
for y, name in [(150, "VCC"), (220, "GND"), (260, "DATA")]:
    ln(460, y, 480, y); t(454, y + 4, name, 11, "end")

# U1 ESP32-S3 board
rect(680, 100, 200, 220)
t(780, 132, "U1  ESP32-S3 WROOM CAM"); t(780, 150, "N16R8", 12)
t(780, 196, "OV5640 camera (FPC)", 12); t(780, 216, "microSD (SD_MMC)", 12); t(780, 236, "RGB LED GPIO48", 12); t(780, 256, "BOOT / RST", 12)
for y, name in [(150, "3V3"), (220, "GND"), (260, "GPIO14")]:
    ln(660, y, 680, y); t(686, y + 4, name, 11, "start")
# 5V input
ln(780, 320, 780, 350); t(788, 316, "5V", 11, "start")
ln(760, 350, 800, 350); t(780, 372, "5V USB-C in", 12); t(780, 388, "(adapter or mini UPS)", 11)

# nets between U2 and U1
ln(480, 150, 660, 150)   # 3V3
ln(480, 220, 660, 220)   # GND
ln(480, 260, 660, 260)   # RF_DATA
t(570, 254, "RF_DATA", 11)
t(570, 144, "+3V3", 11)

# decoupling caps across +3V3 and GND, close to U2
cap(520, 150, 220, polar=True); dot(520, 150); dot(520, 220)
cap(600, 150, 220); dot(600, 150); dot(600, 220)
t(500, 190, "C1", 11, "end"); t(500, 204, "100µF", 11, "end")
t(614, 190, "C2", 11, "start"); t(614, 204, "100nF", 11, "start")
t(570, 214, "GND", 11)

a('</svg>')
open('door_cam_diagram.svg', 'w').write("\n".join(out))
try:
    import cairosvg
    cairosvg.svg2png(url='door_cam_diagram.svg', write_to='door_cam_diagram.png', output_width=1840)
except ImportError:
    print("SVG written. Install cairosvg to also export PNG.")
