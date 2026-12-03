import os,sys,shutil,time; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from emu import *
H=os.path.dirname(os.path.abspath(__file__)); S=os.path.join(H,"simX")
if os.path.exists(S): shutil.rmtree(S)
shutil.copytree(os.path.join(H,"simB"),S)
e=Emu(sys.argv[1],S,fast=True); e.launch()
for k in (0x16,0x16,2,2,0x16,2,2,2): e.texts=[]; e.key(k)
e.icount=0; e.calls={}; t=time.time()
e.texts=[]; e.key(0x16)    # open Big.epub
print("open Big: app instructions %.1fM, LineBreak calls %d, SFS reads %d, host %.0fs" % (e.icount/1e6, e.calls.get('s_linebreak',0), e.calls.get('s_read',0), time.time()-t))
print("lines:", [t['text'] for t in e.texts][-3:])
e.icount=0; e.calls={}
e.texts=[]; e.key(0x0D)
print("next page: instr %.3fM, draws %d" % (e.icount/1e6, e.calls.get('s_draw',0)))
