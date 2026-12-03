from PIL import Image
import pickle

sc = Image.open("shot_7.png").convert("RGB").resize((240, 320), Image.NEAREST)
rf = Image.open("ref4_jlm.png").convert("RGB").resize((240, 320), Image.NEAREST)

def greenmask(im):
    m = Image.new("L", im.size, 0)
    pm = m.load(); ip = im.load()
    for y in range(320):
        for x in range(240):
            p = ip[x, y]
            if p[1] > p[0] + 15 and p[1] > p[2] + 15 and p[1] > 60:
                pm[x, y] = 255
    return m

mc = greenmask(sc); mr = greenmask(rf)
pd = mc.load(); pr = mr.load()
ov = 0; cc = 0; cr = 0; bothd = 0
for y in range(320):
    for x in range(240):
        a = pd[x, y]; b = pr[x, y]
        cc += a; cr += b
        if a and b: bothd += 1
tot = cc == 0 and cr == 0
ncc = sum(1 for y in range(320) for x in range(240) if pd[x, y])
ncr = sum(1 for y in range(320) for x in range(240) if pr[x, y])
print("C green: %d px   ref green: %d px   overlap: %d (%.1f%% of C)" % (ncc, ncr, bothd, 100.0*bothd/max(ncc,1)))
pickle.dump((mc, mr), open("cmp4.pkl", "wb"))
