r"""Open real-world EPUBs (copied to sim E:\R\bNN.epub) through the full UI path; print faults,
stack depth, peak heap, leaks immediately.  usage: python -I t_real.py <pac> <epub> [<epub> ...]"""
import os, sys, shutil, struct, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from emu import *
HERE = os.path.dirname(os.path.abspath(__file__))
PAC, files = sys.argv[1], sys.argv[2:]
SIM = os.path.join(HERE, "simR")
OK, DOWN = 0x16, 0x02
if os.path.exists(SIM): shutil.rmtree(SIM)
os.makedirs(os.path.join(SIM, "D")); os.makedirs(os.path.join(SIM, "E", "R"))
for i, f in enumerate(files): shutil.copy(f, os.path.join(SIM, "E", "R", "b%02d.epub" % i))
OFF_SEL, OFF_SCROLL = 0xE68, 0xE6C
def scr(e): return [t["text"] for t in e.texts]
def press(e, k): e.texts = []; e.key(k); return scr(e)
def select_row(e, label, maxn=200):
    for _ in range(maxn):
        ctx = e.wins[e.wid][1]
        sel = struct.unpack("<i", e.mu.mem_read(ctx + OFF_SEL, 4))[0]
        sc = struct.unpack("<i", e.mu.mem_read(ctx + OFF_SCROLL, 4))[0]
        y = 44 + (sel - sc) * 26
        if any(label in t["text"] for t in e.texts if t["rect"][1] == y): return press(e, OK)
        press(e, DOWN)
    raise AssertionError("row not found " + label)
bad = 0
for i, f in enumerate(files):
    name = "b%02d" % i
    for dd in ("D", "E"):
        shutil.rmtree(os.path.join(SIM, dd, "EPUBdata"), ignore_errors=True)
    e = Emu(PAC, SIM, log=lambda *a: None)
    t0 = time.time()
    try:
        e.launch()
        select_row(e, "פתח ספר"); select_row(e, "כרטיס זיכרון"); select_row(e, "R")
        e.depth_at = {}; e.min_sp = STK + STK_SZ; e.peak_heap = e.cur_heap; e.calls = {}; e.lb_units = 0; e.max_alloc = 0
        s = select_row(e, name)
        err = any("שגיאה" in x for x in s)
        st = e.stack_used(); osd = max(e.depth_at.values()) if e.depth_at else 0
        if e.wid in e.wins: e.msg(0xF022)
        print(f"{'ERR ' if err else 'OK  '} {name} {os.path.getsize(f)//1024:5}K stack={st} os_call_max={osd} "
              f"peak_heap={e.peak_heap//1024}K allocs={e.allocs} frees={e.frees} open_files={e.open_files()} "
              f"{time.time()-t0:.0f}s", flush=True)
        print(f"      LineBreak calls={e.calls.get('s_linebreak',0)} units={e.lb_units} SFS reads={e.calls.get('s_read',0)} max_single_alloc={e.max_alloc//1024}K", flush=True)
        if err: print("     ", s[:6], flush=True); bad += 1
    except Exception as ex:
        bad += 1
        print(f"FAULT {name}: {str(ex)[:400]}", flush=True)
print("done, problems:", bad)
