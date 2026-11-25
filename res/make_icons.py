# Regenerates on.ico / off.ico (needs Pillow).
import math, os
from PIL import Image, ImageDraw
here = os.path.dirname(os.path.abspath(__file__))
for name, color in (("on", (22, 163, 103)), ("off", (110, 116, 124))):
    n = 1024
    im = Image.new("RGBA", (n, n)); d = ImageDraw.Draw(im)
    d.rounded_rectangle((32, 32, n - 33, n - 33), 230, fill=color)
    for i in range(0, 1001):
        x = 200 + 624 * i / 1000; y = n / 2 - 210 * math.sin(2 * math.pi * i / 1000)
        d.ellipse((x - 58, y - 58, x + 58, y + 58), fill="white")
    im.save(os.path.join(here, name + ".ico"), sizes=[(s, s) for s in (16, 20, 24, 32, 48, 256)])
