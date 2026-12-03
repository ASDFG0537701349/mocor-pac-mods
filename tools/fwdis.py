import struct, sys
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_ARM

BASE_VA = 0x88000000
USERIMG_OFF = 966872
PAC = r'C:\Users\משתמש\Downloads\TEST_6_holybooks_plus_epub_v16_fixed_all.pac'

data = open(PAC, 'rb').read()


def va2off(va):
    return USERIMG_OFF + (va - BASE_VA)


def read(va, n):
    o = va2off(va)
    return data[o:o + n]


def u32(va):
    return struct.unpack_from('<I', data, va2off(va))[0]


def u16(va):
    return struct.unpack_from('<H', data, va2off(va))[0]


def s32(va):
    return struct.unpack_from('<i', data, va2off(va))[0]


def dis(va, n=200, thumb=True, base=None):
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB if thumb else CS_MODE_ARM)
    md.detail = False
    code = read(va, n)
    start = va if base is None else base
    out = []
    for ins in md.disasm(code, start):
        out.append('%08x  %-8s %s' % (ins.address, ins.mnemonic, ins.op_str))
        if len(out) >= n // 2:
            break
    return '\n'.join(out)


if __name__ == '__main__':
    va = int(sys.argv[1], 0)
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 200
    arm = len(sys.argv) > 3 and sys.argv[3] == 'arm'
    print(dis(va, n, not arm))
