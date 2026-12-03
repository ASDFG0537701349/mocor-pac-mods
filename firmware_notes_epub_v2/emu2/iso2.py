import sys
from unicorn import *
from unicorn.arm_const import *
code=open(sys.argv[1],"rb").read()
Z=bytes([0])
def run(nstub, rng, garbage):
    mu=Uc(UC_ARCH_ARM,UC_MODE_THUMB)
    mu.mem_map(0x88EC0000,0x40000); mu.mem_write(0x88EC0100,code)
    mu.mem_map(0x70000000,0x10000); mu.mem_map(0x60000000,0x10000); mu.mem_map(0x6F000000,0x1000)
    if garbage: mu.mem_write(0x70000000, bytes([0x5A])*0x10000)
    mu.mem_write(0x60000000,b"OEBPS/"+Z); mu.mem_write(0x60000100,b"Text/ch1.xhtml"+Z)
    for k in range(nstub): mu.hook_add(UC_HOOK_CODE,lambda *x:None,begin=0x880A0000+2*k,end=0x880A0000+2*k)
    if rng: mu.hook_add(UC_HOOK_CODE,lambda *x:None,begin=0x88EC0100,end=0x88EE0000)
    for r,v in ((UC_ARM_REG_R0,0x60000000),(UC_ARM_REG_R1,0x60000100),(UC_ARM_REG_R2,0x60000200),(UC_ARM_REG_R3,128),(UC_ARM_REG_SP,0x7000F000),(UC_ARM_REG_LR,0x6F000001)):
        mu.reg_write(r,v)
    try:
        mu.emu_start(0x88EC0CF4|1,0x6F000000,timeout=120*1000*1000); res=bytes(mu.mem_read(0x60000200,40)).split(Z)[0]
    except UcError as e: res="FAULT "+str(e)
    print(f"stubs={nstub} range={rng} garbage_stack={garbage} -> {res}")
for args in ((0,0,1),(30,0,0),(30,1,0),(0,1,1)): run(*args)
