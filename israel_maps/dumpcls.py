import os, sys
from jawa.cf import ClassFile

def resolve(cf, ins):
    out = []
    for op in ins.operands:
        try:
            c = cf.constants.get(op.value)
        except Exception:
            out.append(str(op.value))
            continue
        if c is None:
            out.append(str(op.value)); continue
        name = getattr(c, 'name', None)
        desc = getattr(c, 'descriptor', None)
        if name is not None:
            out.append('%s:%s' % (name.value, desc.value if desc else ''))
        else:
            val = getattr(c, 'value', None)
            out.append(repr(val) if val is not None else repr(c))
    return out

def dump(path, methods=None, maxins=400):
    cf = ClassFile(open(path, 'rb'))
    print('=' * 25, os.path.basename(path))
    for m in cf.methods:
        n = m.name.value; d = m.descriptor.value
        if methods and n not in methods:
            continue
        print('--- %s %s' % (n, d))
        if not m.code:
            print('    <no code>'); continue
        for i, ins in enumerate(m.code.disassemble()):
            if i > maxins:
                print('    ...'); break
            ops = resolve(cf, ins)
            print(('  %4d %-14s %s' % (ins.pos, ins.mnemonic, ' '.join(ops))).encode('ascii', 'replace').decode('ascii'))

if __name__ == '__main__':
    dump(sys.argv[1], sys.argv[2:] or None)
