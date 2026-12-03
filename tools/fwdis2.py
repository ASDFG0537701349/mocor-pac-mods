import struct, sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

BASE_VA = 0x88000000
USERIMG_OFF = 966872
PAC = r'C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v16_fixed_all.pac'
data = open(PAC, 'rb').read()


def va2off(va):
    return USERIMG_OFF + (va - BASE_VA)


def rd(va, n):
    return data[va2off(va):va2off(va) + n]


def u32(va):
    return struct.unpack_from('<I', data, va2off(va))[0]


def main():
    va = int(sys.argv[1], 0)
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 200
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    code = rd(va, n)
    for ins in md.disasm(code, va):
        line = '%08x  %-10s %s' % (ins.address, ins.mnemonic, ins.op_str)
        if ins.mnemonic == 'ldr' and '[pc,' in ins.op_str:
            # compute literal address: align(pc+4,4) + imm
            try:
                imm = int(ins.op_str.split('#')[1].rstrip(']'), 0)
                lit = ((ins.address + 4) & ~3) + imm
                val = u32(lit)
                extra = '   ; [%08x]=%08x' % (lit, val)
                if 0x88000000 <= val < 0x8C000000:
                    extra += ' -> ' + rd(val, 24).hex()
                line += extra
            except Exception:
                pass
        print(line)


main()
