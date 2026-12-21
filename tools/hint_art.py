# 0.6.39: cuts the game's own hints "A Accept" (Video Options) and "A Select" (Select Team) from the player's 2400x1080
# screenshots into app/src/main/assets/touch/h_accept.png and h_select.png (paper kept, edge feathered), which native/touch.cpp
# draws where the main menu and the pause menu have no such hint. Usage: python tools/hint_art.py <video_options.png> <select_team.png>
import sys
import numpy as np
from PIL import Image

def patch(src, box, out, feather=9):
    im = Image.open(src).convert('RGB').crop(box)
    w, h = im.size
    a = np.ones((h, w), dtype=np.float32)
    for y in range(h):
        for x in range(w):
            a[y, x] = min(1.0, (min(x, y, w - 1 - x, h - 1 - y) + 0.5) / feather)
    a = a * a * (3 - 2 * a)
    Image.fromarray(np.dstack([np.array(im), (a * 255).astype(np.uint8)]), 'RGBA').save(out)

d = 'app/src/main/assets/touch/'
patch(sys.argv[1], (1010, 862, 1272, 922), d + 'h_accept.png')
