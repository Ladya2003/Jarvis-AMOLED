""" Side by side: the reference (scaled to 466) and the stand screenshot's glass crop.
    Run (from the project root): python -I tools/preview/compare.py <shot.png> <x> <y> <shot_css_w> [ref.png] [out.png] """
import sys
from PIL import Image

shot = Image.open(sys.argv[1]).convert('RGB')
x, y, w = float(sys.argv[2]), float(sys.argv[3]), float(sys.argv[4])
s = shot.size[0] / w                                  # device px per CSS px
box = (round(x * s), round(y * s), round((x + 466) * s), round((y + 466) * s))
mine = shot.crop(box).resize((466, 466), Image.LANCZOS)
ref = Image.open(sys.argv[5] if len(sys.argv) > 5 else 'sketch/img/heart ref/heart-final.png').convert('RGB')
ref = ref.resize((466, round(ref.size[1] * 466 / ref.size[0])), Image.BICUBIC)
sheet = Image.new('RGB', (950, 480), (255, 0, 255))
sheet.paste(ref, (0, 0)); sheet.paste(mine, (484, 0))
out = sys.argv[6] if len(sys.argv) > 6 else 'tools/preview/compare.png'
sheet.save(out)
mine.save('tools/preview/stand.png')
print('shot', shot.size, 'scale', round(s, 3), 'crop', box, '->', out)
