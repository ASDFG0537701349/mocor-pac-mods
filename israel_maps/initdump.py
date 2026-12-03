import sys
exec(open('clinit.py').read().split('if __name__')[0])

cf = ClassFile(open(r'jar_extracted\mp\Ui.class', 'rb'))

def run_init(cf, method):
    # reuse run() but pre-seed locals via a patched copy
    stack = []
    locals_ = {0: ('obj', 1)}
    arrays = {}
    fields = {}
    objs = {1: {}}
    import jawa
    for ins in method.code.disassemble():
        m = ins.mnemonic
        ops = [o.value for o in ins.operands]
        if m == 'iconst_0': stack.append(0)
        elif m == 'iconst_1': stack.append(1)
        elif m == 'iconst_2': stack.append(2)
        elif m == 'iconst_3': stack.append(3)
        elif m == 'iconst_4': stack.append(4)
        elif m == 'iconst_5': stack.append(5)
        elif m == 'bipush': stack.append(ops[0])
        elif m == 'sipush': stack.append(ops[0])
        elif m in ('ldc','ldc_w'): stack.append(cval(cf, ops[0]))
        elif m == 'aload_0': stack.append(locals_.get(0))
        elif m == 'iload': stack.append(locals_.get(ops[0], 0))
        elif m == 'iload_1': stack.append(locals_.get(1, 0))
        elif m == 'putfield':
            v = stack.pop(); o = stack.pop()
            c = cf.constants.get(ops[0])
            nm = c.name_and_type.name.value
            if isinstance(o, tuple) and o[0] == 'obj':
                objs[o[1]][nm] = v
        elif m == 'getfield':
            o = stack.pop()
            c = cf.constants.get(ops[0])
            nm = c.name_and_type.name.value
            stack.append(objs.get(o[1], {}).get(nm) if isinstance(o, tuple) else 0)
        elif m == 'getstatic':
            stack.append(fields.get(ops[0]))
        elif m == 'putstatic':
            fields[ops[0]] = stack.pop()
        elif m == 'iadd': b=stack.pop(); a=stack.pop(); stack.append((a or 0)+(b or 0))
        elif m == 'isub': b=stack.pop(); a=stack.pop(); stack.append((a or 0)-(b or 0))
        elif m == 'imul': b=stack.pop(); a=stack.pop(); stack.append((a or 0)*(b or 0))
        elif m == 'ishl': b=stack.pop(); a=stack.pop(); stack.append((a or 0)<<(b or 0))
        elif m == 'iand': b=stack.pop(); a=stack.pop(); stack.append((a or 0)&(b or 0))
        elif m == 'ior': b=stack.pop(); a=stack.pop(); stack.append((a or 0)|(b or 0))
        elif m == 'dup': stack.append(stack[-1])
        elif m == 'pop': stack.pop()
        elif m == 'newarray': n=stack.pop(); arr=[0]*int(n); arrays[id(arr)]=arr; stack.append(('arr',id(arr)))
        elif m == 'anewarray': n=stack.pop(); arr=[None]*int(n); arrays[id(arr)]=arr; stack.append(('arr',id(arr)))
        elif m == 'iastore': v=stack.pop(); i=stack.pop(); a=stack.pop(); arrays[a[1]][int(i)]=v
        elif m == 'iaload': i=stack.pop(); a=stack.pop(); stack.append(arrays[a[1]][int(i)] if isinstance(a,tuple) else 0)
        elif m == 'arraylength': a=stack.pop(); stack.append(len(arrays[a[1]]))
        elif m in ('invokespecial','invokestatic','invokevirtual','invokeinterface'):
            # pop args per descriptor
            c = cf.constants.get(ops[0])
            desc = c.name_and_type.descriptor.value
            args = desc.split(')')[0].count(';') + desc.split(')')[0].count('I') + desc.split(')')[0].count('[')
            # crude: count params
            inner = desc[1:desc.index(')')]
            nargs = 0; i = 0
            while i < len(inner):
                ch = inner[i]
                if ch == 'L':
                    nargs += 1; i = inner.index(';', i) + 1
                elif ch == '[':
                    nargs += 1
                    i += 1
                    while i < len(inner) and inner[i] == '[': i += 1
                    if i < len(inner) and inner[i] == 'L': i = inner.index(';', i) + 1
                    else: i += 1
                else:
                    nargs += 1; i += 1
            for _ in range(nargs): stack.pop()
            if m != 'invokestatic': stack.pop()
            stack.append(0)
    return objs

for m in cf.methods:
    if m.name.value == '<init>':
        objs = run_init(cf, m)
        for k, v in objs.items():
            for name, val in v.items():
                print('%-14s = %s' % (name, hex(val) if isinstance(val, int) else val))
        break
