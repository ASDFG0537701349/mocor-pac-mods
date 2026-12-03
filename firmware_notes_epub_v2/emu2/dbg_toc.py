import os,sys,shutil; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from emu import *
H=os.path.dirname(os.path.abspath(__file__)); S=os.path.join(H,"simD")
if os.path.exists(S): shutil.rmtree(S)
shutil.copytree(os.path.join(H,"simB"),S)
# write settings? simpler: set last_book via browsing is long; call epub_open directly through app: use Emu + navigate
e=Emu(sys.argv[1],S); e.launch()
ctx=e.wins[e.wid][1]
def key(k): e.texts=[]; e.key(k)
def sel(): return e.rd32(ctx+0xE68)
# open browser -> E -> Books -> עברית -> book : rows order known
key(0x16)                 # home row0 = open
key(0x16)                 # drives row0 = E
for _ in range(2): key(0x02)
key(0x16)                 # Books (row2: .., Bad, Books)
for _ in range(2): key(0x02)
key(0x16)                 # עברית (.., English, עברית)
key(0x02); key(0x16)      # book
print([t['text'] for t in e.texts][:4])
chp=e.rd32(ctx+0xBAC+0x68); cnt=struct.unpack('<H',e.mu.mem_read(ctx+0xBAC+0x6C,2))[0]
print("chapters",cnt)
for i in range(cnt):
    b=bytes(e.mu.mem_read(chp+i*0x50,0x50)); print(hex(int.from_bytes(b[:4],'little')), b[20:80].split(b'\0')[0].decode('utf-8','replace'))
