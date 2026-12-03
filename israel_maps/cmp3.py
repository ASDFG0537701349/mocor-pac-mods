from PIL import Image
import pickle

sc, _ = None, None
sc = Image.open("shot_7.png").convert("RGB")
rf = Image.open("ref4_jlm.png").convert("RGB")
sc = sc.resize((240, 320), Image.NEAREST)
rf = rf.resize((240, 320), Image.NEAREST)

LAND = (246, 244, 236)

def mask(im):
    m = Image.new("L", im.size, 0)
    pm = m.load()
    ip = im.load()
    for y in range(320):
        for x in range(240):
            p = ip[x, y]
            pm[x, y] = 255 if (abs(p[0]-LAND[0]) + abs(p[1]-LAND[1]) + abs(p[2]-LAND[2]) > 30) else 0
    return m

mc = mask(sc); mr = mask(rf)
pd = mc.load(); pr = mr.load()
ov = 0; cc = 0; cr = 0; both = 0
for y in range(320):
    for x in range(240):
        a = pd[x, y]; b = pr[x, y]
        cc += a; cr += b
        if a and b: both += 1
        if a and b and a == b: ov += 1
print("C drawn px: %d   ref drawn px: %d   overlap: %d (%.1f%% of C)" % (cc, cr, both, 100.0*both/max(cc,1)))
pickle.dump((mc, mr), open("cmp3.pkl", "wb"))
