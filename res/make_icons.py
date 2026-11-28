# Regenerates on.ico / off.ico (needs Pillow): a refresh wave passing through a gate.
import math, os
from PIL import Image, ImageDraw
here = os.path.dirname(os.path.abspath(__file__))
for name, color in (("on", (22, 163, 103)), ("off", (110, 116, 124))):
    n = 1024
    im = Image.new("RGBA", (n, n)); d = ImageDraw.Draw(im)
    d.rounded_rectangle((32, 32, n - 33, n - 33), 230, fill=color)
    w = (255, 255, 255, 255)
    for i in range(0, 1001):  # wave first, so the gate sits in front of it
        x = 180 + 664 * i / 1000; y = n / 2 + 40 - 150 * math.sin(2 * math.pi * i / 1000)
        d.ellipse((x - 48, y - 48, x + 48, y + 48), fill=w)
    for x0 in (290, 654):  # posts, cut out of the wave by a halo in the tile colour
        d.rounded_rectangle((x0 - 36, 200, x0 + 116, n - 180), 76, fill=color)
        d.rounded_rectangle((x0, 236, x0 + 80, n - 216), 40, fill=w)
    d.rounded_rectangle((250, 196, n - 250, 276), 40, fill=w)  # lintel
    im.save(os.path.join(here, name + ".ico"), sizes=[(s, s) for s in (16, 20, 24, 32, 48, 256)])
    if name == "on": im.save(os.path.join(here, "icon.png"))
