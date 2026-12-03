import sys,os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from emu import *
e=Emu(r"C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_FIXED.pac", os.path.join(os.path.dirname(os.path.abspath(__file__)),"simA"))
e.launch(); print("launched; state paint:", e.texts and [t['text'] for t in e.texts][:3])
print("stack so far", e.stack_used())
e.min_sp=STK+STK_SZ; e.depth_at={}
try:
    e.key(0x16)   # OK -> open browser
    print("browser texts:", len(e.texts))
except Fault as f: print("FAULT:", f)
print("app stack used on browser-open path:", e.stack_used(), "bytes")
print("stack depth at OS calls:", {k:v for k,v in sorted(e.depth_at.items(), key=lambda x:-x[1])[:6]})
print("violations:", e.violations[:5])
