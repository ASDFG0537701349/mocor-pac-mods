from PIL import Image

def norm(path, size=(240, 320)):
    im = Image.open(path).convert("RGB")
    if im.size != size:
        im = im.resize(size, Image.NEAREST)
    return im, size

sc, _ = norm("shot_7.png")
rf, _ = norm("ref4_jlm.png")

px_s = sc.load()
px_r = rf.load()
diff = 0
total = 0
maxd = 0
bad = {}
for y in range(320):
    for x in range(240):
        rs = px_r[x, y]; ss = px_s[x, y]
        d = sum(abs(rs[i] - ss[i]) for i in range(3))
        total += 1
        if d > 30:
            diff += 1
            maxd = max(maxd, d)
            bad[(x, y)] = (ss, rs)
print("pixels differing beyond tolerance: %d / %d (%.2f%%)" % (diff, total, 100.0 * diff / total))
print("max channel delta:", maxd)

# count near-green / green-ish pixels and their spread to sanity-check fill
g = [(x, y) for y in range(320) for x in range(240)
     if sc.getpixel((x, y))[1] > sc.getpixel((x, y))[0] + 20
     and sc.getpixel((x, y))[1] > sc.getpixel((x, y))[2] + 20]
print("green-ish pixels in C shot:", len(g))
g2 = [(x, y) for y in range(320) for x in range(240)
      if rf.getpixel((x, y))[1] > rf.getpixel((x, y))[0] + 20
      and rf.getpixel((x, y))[1] > rf.getpixel((x, y))[2] + 20]
print("green-ish pixels in ref:", len(g2))
pickle = None
import pickle
pickle.dump((sc, rf), open("cmp2.pkl", "wb"))
