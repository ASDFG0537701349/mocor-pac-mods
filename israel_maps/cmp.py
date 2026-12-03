from PIL import Image
import collections

for name in ("shot_12.png", "ref4_match.png"):
    im = Image.open(name).convert("RGB")
    W, H = im.size
    px = im.load()
    hist = collections.Counter()
    for y in range(H):
        for x in range(W):
            hist[px[x, y]] += 1
    print(name, im.size, "distinct", len(hist))
    for c, n in hist.most_common(8):
        print("   #%02x%02x%02x %6d" % (c[0], c[1], c[2], n))
