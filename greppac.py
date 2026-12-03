import os, re
root = r"C:\Users\משתמש\Desktop\PAC"
pat = re.compile(r"GPRS|Gprs|SetGprs|EnableData|MMIAPICONNECTION", re.I)
hits = []
for dirpath, dirnames, filenames in os.walk(root):
    if any(x in dirpath for x in ("scratch", "67885be3", "sim", "tmp", ".local")):
        continue
    for fn in filenames:
        if not fn.endswith((".py", ".c", ".h", ".md", ".txt", ".S")):
            continue
        p = os.path.join(dirpath, fn)
        try:
            s = open(p, encoding="utf-8", errors="ignore").read()
        except Exception:
            continue
        if pat.search(s):
            hits.append(p)
for h in hits:
    print(h)
