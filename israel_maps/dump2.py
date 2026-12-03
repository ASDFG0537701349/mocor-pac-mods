import sys
from jawa.cf import ClassFile


def cstr(cf, idx):
    try:
        c = cf.constants.get(idx)
    except Exception:
        return None
    return c


def show(cf, ins):
    m = ins.mnemonic
    out = []
    for o in ins.operands:
        v = o.value
        if m in ('ldc', 'ldc_w', 'ldc2_w'):
            c = cstr(cf, v)
            if c is None:
                out.append(str(v))
            else:
                t = type(c).__name__
                if t == 'String':
                    out.append(repr(getattr(c, 'value', getattr(c, 'string', c))))
                elif t == 'Integer':
                    out.append(str(c.value))
                else:
                    out.append(str(getattr(c, 'value', v)))
        elif m in ('getstatic', 'putstatic', 'getfield', 'putfield'):
            c = cstr(cf, v)
            try:
                cls = cf.constants.get(c.class_.index).name.value
                nm = c.name_and_type.name.value
                out.append('%s.%s' % (cls.split('/')[-1], nm))
            except Exception:
                out.append(str(v))
        elif m.startswith('invoke'):
            c = cstr(cf, v)
            try:
                cls = cf.constants.get(c.class_.index).name.value
                nt = c.name_and_type
                out.append('%s.%s%s' % (cls.split('/')[-1], nt.name.value,
                                        nt.descriptor.value))
            except Exception:
                out.append(str(v))
        elif m == 'new':
            c = cstr(cf, v)
            out.append(c.name.value.split('/')[-1] if c else str(v))
        elif m in ('goto', 'if_icmpeq', 'if_icmpne', 'if_icmplt', 'if_icmpge',
                   'if_icmpgt', 'if_icmple', 'ifeq', 'ifne', 'iflt', 'ifge',
                   'ifgt', 'ifle', 'ifnull', 'ifnonnull', 'jsr'):
            out.append('->%d' % v)
        else:
            out.append(str(v))
    return '%-14s %s' % (m, ' '.join(out))


if __name__ == '__main__':
    cls = sys.argv[1]
    names = sys.argv[2:]
    cf = ClassFile(open(cls, 'rb'))
    for mth in cf.methods:
        if names and mth.name.value not in names:
            continue
        print('==== %s%s' % (mth.name.value, mth.descriptor.value))
        for ins in mth.code.disassemble():
            print(('%5d %s' % (ins.pos, show(cf, ins))).encode(
                'ascii', 'replace').decode('ascii'))
