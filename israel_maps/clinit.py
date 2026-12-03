import sys, os
from jawa.cf import ClassFile
from jawa.constants import Integer, Long, Float, Double, String as CStr, ConstantClass

class Unk:
    def __init__(self, n='?'): self.n = n
    def __repr__(self): return '<%s>' % self.n

def cval(cf, idx):
    c = cf.constants.get(idx)
    if isinstance(c, (Integer, Long, Float, Double)):
        return c.value
    if isinstance(c, CStr):
        return getattr(c, 'value', getattr(c, 'string', str(c)))
    if isinstance(c, ConstantClass):
        return ('class', c.name.value)
    return Unk(type(c).__name__)

def run(cf, method):
    stack = []
    locals_ = {}
    arrays = {}
    fields = {}
    objs = {}
    nid = [0]
    ins_list = list(method.code.disassemble())
    def pop(): return stack.pop()
    def push(v): stack.append(v)
    for ins in ins_list:
        m = ins.mnemonic
        ops = [o.value for o in ins.operands]
        if m in ('iconst_m1','iconst_0','iconst_1','iconst_2','iconst_3','iconst_4','iconst_5'):
            push(int(m.split('_')[1]))
        elif m == 'bipush':
            push(ops[0])
        elif m == 'sipush':
            push(ops[0])
        elif m in ('ldc','ldc_w'):
            push(cval(cf, ops[0]))
        elif m == 'ldc2_w':
            push(cval(cf, ops[0]))
        elif m == 'aconst_null':
            push(None)
        elif m == 'dup':
            push(stack[-1])
        elif m == 'dup2':
            push(stack[-2]); push(stack[-1])
        elif m == 'pop':
            pop()
        elif m == 'newarray':
            n = pop(); arr = [0]*int(n); arrays[id(arr)] = arr; push(('arr', id(arr)))
        elif m == 'anewarray':
            n = pop(); arr = [None]*int(n); arrays[id(arr)] = arr; push(('arr', id(arr)))
        elif m == 'new':
            nid[0] += 1; objs[nid[0]] = {}; push(('obj', nid[0]))
        elif m == 'astore':
            locals_[ops[0]] = pop()
        elif m == 'astore_0': locals_[0] = pop()
        elif m == 'astore_1': locals_[1] = pop()
        elif m == 'astore_2': locals_[2] = pop()
        elif m == 'astore_3': locals_[3] = pop()
        elif m == 'istore': locals_[ops[0]] = pop()
        elif m == 'istore_0': locals_[0] = pop()
        elif m == 'istore_1': locals_[1] = pop()
        elif m == 'istore_2': locals_[2] = pop()
        elif m == 'istore_3': locals_[3] = pop()
        elif m == 'aload': push(locals_.get(ops[0], Unk('L%d'%ops[0])))
        elif m == 'aload_0': push(locals_.get(0, Unk('L0')))
        elif m == 'aload_1': push(locals_.get(1, Unk('L1')))
        elif m == 'aload_2': push(locals_.get(2, Unk('L2')))
        elif m == 'aload_3': push(locals_.get(3, Unk('L3')))
        elif m == 'iload': push(locals_.get(ops[0], Unk('L%d'%ops[0])))
        elif m == 'iload_0': push(locals_.get(0, Unk('L0')))
        elif m == 'iload_1': push(locals_.get(1, Unk('L1')))
        elif m == 'iload_2': push(locals_.get(2, Unk('L2')))
        elif m == 'iload_3': push(locals_.get(3, Unk('L3')))
        elif m == 'iastore':
            v = pop(); i = pop(); a = pop()
            if isinstance(a, tuple) and a[0] == 'arr':
                arrays[a[1]][int(i)] = v
        elif m == 'aastore':
            v = pop(); i = pop(); a = pop()
            if isinstance(a, tuple) and a[0] == 'arr':
                arrays[a[1]][int(i)] = v
        elif m == 'bastore':
            v = pop(); i = pop(); a = pop()
            if isinstance(a, tuple) and a[0] == 'arr':
                arrays[a[1]][int(i)] = v & 0xFF
        elif m == 'sastore':
            v = pop(); i = pop(); a = pop()
            if isinstance(a, tuple) and a[0] == 'arr':
                arrays[a[1]][int(i)] = v
        elif m == 'iaload':
            i = pop(); a = pop()
            push(arrays[a[1]][int(i)] if isinstance(a, tuple) else Unk())
        elif m == 'baload':
            i = pop(); a = pop()
            push(arrays[a[1]][int(i)] if isinstance(a, tuple) else Unk())
        elif m == 'iadd':
            b = pop(); a = pop(); push((a or 0) + (b or 0))
        elif m == 'isub':
            b = pop(); a = pop(); push((a or 0) - (b or 0))
        elif m == 'imul':
            b = pop(); a = pop(); push((a or 0) * (b or 0))
        elif m == 'idiv':
            b = pop(); a = pop(); push(int((a or 0) / (b or 1)))
        elif m == 'ishl':
            b = pop(); a = pop(); push((a or 0) << (b or 0))
        elif m == 'iand':
            b = pop(); a = pop(); push((a or 0) & (b or 0))
        elif m == 'ior':
            b = pop(); a = pop(); push((a or 0) | (b or 0))
        elif m == 'ixor':
            b = pop(); a = pop(); push((a or 0) ^ (b or 0))
        elif m == 'ineg':
            push(-(pop() or 0))
        elif m == 'i2c':
            v = pop(); push(v & 0xFFFF)
        elif m == 'i2s':
            v = pop() & 0xFFFF
            push(v - 0x10000 if v >= 0x8000 else v)
        elif m == 'i2b':
            v = pop() & 0xFF
            push(v - 0x100 if v >= 0x80 else v)
        elif m == 'putstatic':
            v = pop(); fields[ops[0]] = v
        elif m == 'getstatic':
            push(fields.get(ops[0], Unk('S%d'%ops[0])))
        elif m == 'arraylength':
            a = pop(); push(len(arrays[a[1]]) if isinstance(a, tuple) else 0)
        elif m in ('goto','if_icmplt','if_icmpge','if_icmpeq','if_icmpne','if_icmpgt','if_icmple','ifeq','ifne','iflt','ifge','ifgt','ifle','ifnull','ifnonnull','tableswitch','lookupswitch','goto_w'):
            pass
        elif m == 'return':
            break
        elif m in ('invokestatic','invokevirtual','invokespecial','invokeinterface','invokedynamic'):
            # pop args heuristically: unknown -> assume 1 for known helpers
            pass
        elif m in ('checkcast','instanceof','iinc'):
            pass
        else:
            pass
    return fields, arrays

def dump(cf, method, names):
    fields, arrays = run(cf, method)
    for idx, v in fields.items():
        c = cf.constants.get(idx)
        nm = c.name_and_type.name.value if hasattr(c, 'name_and_type') else str(idx)
        if nm in names:
            if isinstance(v, tuple) and v[0] == 'arr':
                print(nm, '=', arrays[v[1]])
            else:
                print(nm, '=', v)

if __name__ == '__main__':
    cf = ClassFile(open(sys.argv[1], 'rb'))
    names = set(sys.argv[2:])
    for m in cf.methods:
        if m.name.value == '<clinit>':
            dump(cf, m, names)
