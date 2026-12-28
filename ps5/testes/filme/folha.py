"""A sheet of a film's frames, each with its number: folha.py <frames folder> <out.jpg> <first> <last> <step> [columns] [scale] [x0,y0,x1,y1]"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw
d, out, a, b, step = Path(sys.argv[1]), sys.argv[2], *map(int, sys.argv[3:6])
cols = int(sys.argv[6]) if len(sys.argv) > 6 else 5
scale = float(sys.argv[7]) if len(sys.argv) > 7 else 0.5
box = tuple(map(int, sys.argv[8].split(","))) if len(sys.argv) > 8 else None
ims = []
for n in range(a, b + 1, step):
    f = d / f"{n:05d}.jpg"
    if not f.exists(): break
    im = Image.open(f)
    if box: im = im.crop(box)
    im = im.resize((round(im.width * scale), round(im.height * scale)), Image.LANCZOS)
    ImageDraw.Draw(im).text((4, 2), str(n), fill="yellow")
    ims.append(im)
w, h = ims[0].size
s = Image.new("RGB", (cols * w, -(-len(ims) // cols) * h))
for i, im in enumerate(ims): s.paste(im, (i % cols * w, i // cols * h))
s.save(out, quality=88); print(len(ims), s.size)
