"""Strict Unicorn harness for the MOCOR EPUB app.
- Runs app code exactly as stored in the PAC (or an overlay .bin at 0x88EC0100)
- ARM veneers for SCI_ALLOCA/SCI_FREE execute for real (mode-faithful)
- Heap: redzoned blocks, detects OOB writes, double/invalid free, leaks
- Detects writes into the firmware image (code/ROM)
- Measures app stack depth at every OS call
- SFS backed by host dirs: <sim>/D and <sim>/E
"""
import os, sys, struct, fnmatch
from unicorn import *
from unicorn.arm_const import *

ROM = 0x88000000; ROM_SZ = 0x01000000
CAVE = 0x88EC0100
HEAP = 0x60000000; HEAP_SZ = 0x02000000
STK = 0x70000000; STK_SZ = 0x00040000
FB = 0x64000000
SCR = 0x66000000
STOP = 0x6F000000

class Fault(Exception): pass
RZB = bytes([0xFD]) * 32

class Emu:
    def __init__(self, pac, sim_root, overlay=None, lang_heb=True, bpp32=False, log=print, fast=False):
        self.log = log
        img = bytearray(open(pac, "rb").read()[966872:17739992])
        if overlay:
            b = open(overlay, "rb").read()
            img[CAVE - ROM:CAVE - ROM + len(b)] = b
            self.code_end = CAVE + len(b)
        else:
            self.code_end = CAVE + 0x23000
        self.sim = sim_root
        self.lang_heb = lang_heb; self.bpp32 = bpp32
        mu = self.mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        mu.mem_map(ROM, ROM_SZ); mu.mem_write(ROM, bytes(img))
        mu.mem_map(0x810E0000, 0x10000)
        mu.mem_map(HEAP, HEAP_SZ); mu.mem_map(STK, STK_SZ)
        mu.mem_map(FB, 0x100000); mu.mem_map(SCR, 0x10000); mu.mem_map(STOP, 0x1000)
        self.heap_ptr = HEAP + 0x100; self.blocks = {}; self._bases = []; self.violations = []
        self.allocs = 0; self.frees = 0; self.peak_heap = 0; self.cur_heap = 0
        self.files = {}; self.next_h = 0x100; self.finds = {}
        self.wins = {}; self.pending = []; self.posted = []; self.texts = []; self.flushes = 0
        self.min_sp = STK + STK_SZ; self.depth_at = {}; self.timers = {}
        self.stubs = {
            0x810E35A8: self.s_alloc, 0x810E3706: self.s_free,
            0x88364010: self.s_createwin, 0x8836674E: self.s_closewin,
            0x883652D8: self.s_getadd,
            0x885F449C: self.s_nop, 0x885F44EE: self.s_nop,
            0x88B4A60C: self.s_nop, 0x88B4A610: self.s_nop, 0x88B4A670: self.s_nop,
            0x88B50CE8: self.s_label,
            0x88090C18: self.s_pixfmt, 0x88B4BD2C: self.s_layer, 0x882EC080: self.s_inval,
            0x8833C680: self.s_style, 0x880B6E96: self.s_draw, 0x880B7202: self.s_linebreak,
            0x885D4402: self.s_create, 0x885D4E1C: self.s_close, 0x885D5006: self.s_size,
            0x885D45B4: self.s_mkdir, 0x8835B4F0: self.s_post, 0x88365236: self.s_isfocus,
            0x885D4E4E: self.s_read, 0x885D4EA6: self.s_write, 0x885D4F3A: self.s_seek,
            0x885D4696: self.s_delete, 0x885D5040: self.s_ffirst, 0x885D5340: self.s_fnext,
            0x885D537E: self.s_fclose,
        }
        self.extra_stubs = {}
        for a in self.stubs:
            mu.hook_add(UC_HOOK_CODE, self._stub_hook, begin=a, end=a)
        self.icount = 0; self.calls = {}
        if fast:
            def _blk(uc, addr, size, ud): self.icount += size // 2
            mu.hook_add(UC_HOOK_BLOCK, _blk, begin=CAVE, end=self.code_end)
        else:
            mu.hook_add(UC_HOOK_CODE, self._sp_hook, begin=CAVE, end=self.code_end)
        # NOTE: no UC_HOOK_MEM_WRITE: Unicorn 2.1.4 mis-executes Thumb-2 IT-block stores when any
        # memory-write hook is installed. Heap safety = redzone canaries; ROM safety = checksum.
        import hashlib
        self._rom_hash = hashlib.sha1(bytes(img)).hexdigest()
        self.stub_ranges = set(self.stubs)
        self.lang_str = SCR + 0x100
        s = ("עברית" if lang_heb else "English").encode("utf-16le")
        mu.mem_write(self.lang_str, s + b"\0\0")
        self.lang_len = len(s) // 2

    def add_stub(self, addr, fn):
        self.stubs[addr] = fn
        self.mu.hook_add(UC_HOOK_CODE, self._stub_hook, begin=addr, end=addr)

    # ---------- infrastructure ----------
    def r(self, n): return self.mu.reg_read([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3][n])
    def stk(self, n):
        sp = self.mu.reg_read(UC_ARM_REG_SP)
        return struct.unpack("<I", self.mu.mem_read(sp + 4 * n, 4))[0]
    def ret(self, v=0):
        self.mu.reg_write(UC_ARM_REG_R0, v & 0xFFFFFFFF)
        self.mu.reg_write(UC_ARM_REG_PC, self.mu.reg_read(UC_ARM_REG_LR))
    def w32(self, a, v): self.mu.mem_write(a, struct.pack("<I", v & 0xFFFFFFFF))
    def w16(self, a, v): self.mu.mem_write(a, struct.pack("<H", v & 0xFFFF))
    def rd32(self, a): return struct.unpack("<I", self.mu.mem_read(a, 4))[0]
    def rwstr(self, a, maxn=600):
        out = []
        for i in range(maxn):
            c = struct.unpack("<H", self.mu.mem_read(a + 2 * i, 2))[0]
            if c == 0: break
            out.append(chr(c))
        return "".join(out)

    def _stub_hook(self, uc, addr, size, ud):
        fn = self.stubs.get(addr)
        if not fn: return
        self.calls[fn.__name__] = self.calls.get(fn.__name__, 0) + 1
        sp = uc.reg_read(UC_ARM_REG_SP)
        used = STK + STK_SZ - 0x100 - sp
        name = fn.__name__
        if used > self.depth_at.get(name, 0): self.depth_at[name] = used
        fn()

    def _sp_hook(self, uc, addr, size, ud):
        sp = uc.reg_read(UC_ARM_REG_SP)
        if sp < self.min_sp: self.min_sp = sp
        if self.align_check: self._align(uc, addr, size)

    # ---- ARM alignment enforcement (device: kernel MMU init sets SCTLR.A=1 at 0x814CC6A0,
    #      Unicorn 2.1.4 ignores SCTLR.A, so every app load/store is checked here) ----
    align_check = True
    _MEMREQ = None
    def _decode(self, uc, addr, size):
        from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
        from capstone.arm import ARM_OP_MEM, ARM_OP_IMM, ARM_OP_REG
        if self._md is None:
            self._md = Cs(CS_ARCH_ARM, CS_MODE_THUMB); self._md.detail = True
        code = bytes(uc.mem_read(addr, size))
        ins = next(self._md.disasm(code, addr), None)
        if ins is None: return None
        m = ins.mnemonic.split(".")[0]
        # strip condition suffix for IT blocks
        for cc in ("eq","ne","cs","hs","cc","lo","mi","pl","vs","vc","hi","ls","ge","lt","gt","le","al"):
            if len(m) > 3 and m.endswith(cc) and m[:-2] in ("ldr","str","ldrh","strh","ldrsh","ldrd","strd","ldrb","strb","ldrsb","ldm","stm","ldmia","stmia","ldmdb","stmdb","push","pop"):
                m = m[:-2]; break
        if m in ("ldrb","strb","ldrsb","ldrbt","strbt"): return None
        if m in ("push","pop"): return ("sp", 4, None)
        if m.startswith(("ldm","stm")):
            return ("reg", 4, ins.operands[0].reg)
        if m in ("ldr","str","ldrex","strex","ldrt","strt"): req = 4
        elif m in ("ldrh","strh","ldrsh","ldrht","strht","ldrsht"): req = 2
        elif m in ("ldrd","strd"): req = 4
        else: return None
        mem = [o for o in ins.operands if o.type == ARM_OP_MEM]
        if not mem: return None
        mo = mem[0].mem
        post = bool(getattr(ins, "post_index", False))
        if mo.base == 0 or ins.reg_name(mo.base) == "pc": return None
        sh = 0
        try: sh = mem[0].shift.value
        except Exception: sh = 0
        return ("mem", req, (mo.base, mo.index, mo.disp, sh, post, f"{ins.mnemonic} {ins.op_str}"))
    _md = None
    _dcache = None
    def _align(self, uc, addr, size):
        if self._dcache is None: self._dcache = {}
        d = self._dcache.get(addr, 0)
        if d == 0:
            d = self._decode(uc, addr, size); self._dcache[addr] = d
        if d is None: return
        kind, req, info = d
        if kind == "sp": ea = uc.reg_read(UC_ARM_REG_SP); txt = "push/pop"
        elif kind == "reg": ea = uc.reg_read(info); txt = "ldm/stm"
        else:
            base, idx, disp, sh, post, txt = info
            ea = uc.reg_read(base)
            if not post:
                if idx: ea += uc.reg_read(idx) << sh
                ea += disp
            ea &= 0xFFFFFFFF
        if ea % req:
            if not self._cond_true(uc, addr): return    # inside an IT block whose condition is false
            self.violations.append(f"UNALIGNED ACCESS (data abort on device, SCTLR.A=1): pc={addr:#x} '{txt}' ea={ea:#x} needs {req}-byte alignment")
            uc.emu_stop()

    def _cond_true(self, uc, addr):
        """Evaluate the IT-block condition of the instruction at addr (AL if not in an IT block)."""
        from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
        md = Cs(CS_ARCH_ARM, CS_MODE_THUMB); md.detail = True
        cc = 15
        for back in (2, 4, 6, 8, 10):
            st = addr - back
            hw = struct.unpack("<H", bytes(uc.mem_read(st, 2)))[0]
            if (hw & 0xFF00) == 0xBF00 and (hw & 0xF):
                for ins in md.disasm(bytes(uc.mem_read(st, back + 4)), st):
                    if ins.address == addr: cc = ins.cc; break
                break
        if cc in (0, 15): return True
        f = uc.reg_read(UC_ARM_REG_CPSR); N, Z, C, V = (f >> 31) & 1, (f >> 30) & 1, (f >> 29) & 1, (f >> 28) & 1
        return {1: Z, 2: not Z, 3: C, 4: not C, 5: N, 6: not N, 7: V, 8: not V, 9: C and not Z, 10: (not C) or Z,
                11: N == V, 12: N != V, 13: (not Z) and N == V, 14: Z or N != V}.get(cc, True)

    def chk_ptr(self, p, al, what):
        if p and p % al:
            self.violations.append(f"misaligned pointer passed to OS ({what}): {p:#x} needs {al}")

    def _heap_w(self, uc, access, addr, size, value, ud):
        if self.in_stub: return
        if self.in_block(addr, size): return
        self.violations.append(f"OOB heap write {addr:#x} size={size} pc={uc.reg_read(UC_ARM_REG_PC):#x}")
        if len(self.violations) > 20: uc.emu_stop()

    def _rom_w(self, uc, access, addr, size, value, ud):
        self.violations.append(f"WRITE INTO FIRMWARE IMAGE {addr:#x} pc={uc.reg_read(UC_ARM_REG_PC):#x}")
        uc.emu_stop()

    in_stub = False
    timeout_us = 900 * 1000 * 1000
    def in_block(self, addr, size):
        import bisect
        bases = self._bases
        i = bisect.bisect_right(bases, addr) - 1
        if i < 0: return False
        b = bases[i]; return addr + size <= b + self.blocks[b]

    def call(self, addr, *args):
        mu = self.mu
        sp = STK + STK_SZ - 0x100
        regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
        for i, a in enumerate(args[:4]): mu.reg_write(regs[i], a & 0xFFFFFFFF)
        mu.reg_write(UC_ARM_REG_SP, sp)
        mu.reg_write(UC_ARM_REG_LR, STOP | 1)
        try:
            mu.emu_start(addr | 1, STOP, timeout=self.timeout_us)
        except UcError as e:
            pc = mu.reg_read(UC_ARM_REG_PC)
            raise Fault(f"CPU fault {e} pc={pc:#x} lr={mu.reg_read(UC_ARM_REG_LR):#x} r0={self.r(0):#x} r1={self.r(1):#x} r2={self.r(2):#x} r3={self.r(3):#x} sp={mu.reg_read(UC_ARM_REG_SP):#x}")
        if mu.reg_read(UC_ARM_REG_PC) != STOP:
            raise Fault(f"did not return (timeout/stop) pc={mu.reg_read(UC_ARM_REG_PC):#x}; violations={self.violations[:3]}")
        self.check_heap()
        if self.violations:
            raise Fault("; ".join(self.violations[:5]))
        r0 = mu.reg_read(UC_ARM_REG_R0)
        # deliver deferred messages (close etc.)
        while self.pending:
            w, m, p = self.pending.pop(0)
            if w in self.wins:
                proc, add = self.wins[w]
                self.call(proc, w, m, p)
                if m == 0xF022: del self.wins[w]
        return r0

    RZ = 32
    def check_heap(self):
        for b, sz in self.blocks.items():
            if bytes(self.mu.mem_read(b - self.RZ, self.RZ)) != RZB:
                self.violations.append(f"heap UNDERFLOW before block {b:#x} (size {sz})"); break
            if bytes(self.mu.mem_read(b + sz, self.RZ)) != RZB:
                self.violations.append(f"heap OVERFLOW after block {b:#x} (size {sz})"); break
    def check_rom(self):
        import hashlib
        return hashlib.sha1(bytes(self.mu.mem_read(ROM, ROM_SZ))).hexdigest() == self._rom_hash
    def stack_used(self): return STK + STK_SZ - 0x100 - self.min_sp

    # ---------- heap ----------
    def s_alloc(self):
        size = self.r(0)
        self.max_alloc = max(getattr(self, 'max_alloc', 0), size)
        if size == 0 or size > 0x400000: self.ret(0); return
        base = (self.heap_ptr + self.RZ + 7) & ~7
        self.heap_ptr = base + size + self.RZ
        if self.heap_ptr >= HEAP + HEAP_SZ: self.ret(0); return
        self.in_stub = True
        self.mu.mem_write(base - self.RZ, RZB + bytes([0xA5]) * size + RZB)
        self.in_stub = False
        self.blocks[base] = size; self.allocs += 1; import bisect; bisect.insort(self._bases, base)
        self.cur_heap += size; self.peak_heap = max(self.peak_heap, self.cur_heap)
        self.ret(base)
    def s_free(self):
        p = self.r(0)
        if p == 0: self.ret(0); return
        if p not in self.blocks:
            self.violations.append(f"INVALID/DOUBLE FREE {p:#x} lr={self.mu.reg_read(UC_ARM_REG_LR):#x}")
            self.mu.emu_stop(); return
        self.check_heap()
        sz = self.blocks.pop(p)
        self.mu.mem_write(p, bytes([0xDD]) * sz)          # poison freed memory
        self.cur_heap -= sz; self.frees += 1; self._bases.remove(p)
        self.ret(0)

    # ---------- windows ----------
    def s_createwin(self):
        tab, add = self.r(0), self.r(1)
        proc = wid = None
        for i in range(16):
            k, v = self.rd32(tab + 8 * i), self.rd32(tab + 8 * i + 4)
            if k == 0xF001: proc = v
            elif k == 0xF002: wid = v
            elif k == 0xF030: break
        if wid in self.wins: self.ret(0); return
        self.wins[wid] = (proc, add)
        self.pending.append((wid, 0xF021, 0)); self.pending.append((wid, 0xF024, 0))
        self.ret(wid)
    def s_closewin(self):
        w = self.r(0)
        self.pending.append((w, 0xF022, 0)); self.ret(1)
    def s_getadd(self):
        w = self.r(0); self.ret(self.wins.get(w, (0, 0))[1])
    def s_nop(self): self.ret(0)
    def s_label(self):
        lid, out = self.r(0), self.r(1)
        if lid == 0x40000019:
            self.w32(out, self.lang_str); self.w16(out + 4, self.lang_len); self.w16(out + 6, 0)
            self.ret(1)
        else: self.ret(0)

    # ---------- LCD / text ----------
    def s_pixfmt(self): self.ret(9 if self.bpp32 else 1)
    def s_layer(self):
        dev, ps, pw, ph, = self.r(0), self.r(1), self.r(2), self.r(3)
        pfb = self.stk(0)
        self.w32(ps, 240); self.w32(pw, 240); self.w32(ph, 320); self.w32(pfb, FB); self.ret(1)
    def s_inval(self): self.flushes += 1; self.ret(0)
    def s_style(self):
        st, al, font, col = self.r(0), self.r(1), self.r(2), self.r(3)
        if st:
            self.in_stub = True
            self.w32(st, font); self.w16(st + 4, col); self.w32(st + 8, al); self.w16(st + 0x18, 0)
            self.in_stub = False
        self.ret(0)
    @staticmethod
    def char_w(ch, font):
        if ch == ' ': return max(3, font * 3 // 10)
        if '֑' <= ch <= 'ׇ': return 0
        if ch.isupper() or ch in 'mwMW': return font * 7 // 10
        return font * 55 // 100
    def s_draw(self):
        dev, disp, clip, mstr = self.r(0), self.r(1), self.r(2), self.r(3)
        style = self.stk(0)
        l, t, rr, b = struct.unpack("<hhhh", self.mu.mem_read(disp, 8))
        wp = self.rd32(mstr); wl = struct.unpack("<H", self.mu.mem_read(mstr + 4, 2))[0]
        self.chk_ptr(wp, 2, 'DrawText wstr'); self.chk_ptr(style, 4, 'DrawText style'); self.chk_ptr(mstr, 4, 'DrawText MMI_STRING'); self.chk_ptr(disp, 2, 'DrawText rect')
        txt = self.mu.mem_read(wp, wl * 2).decode("utf-16le", "replace") if wp and wl else ""
        font = self.rd32(style); col = struct.unpack("<H", self.mu.mem_read(style + 4, 2))[0]
        al = self.rd32(style + 8)
        self.texts.append(dict(rect=(l, t, rr, b), text=txt, font=font, color=col, align=al))
        self.ret(0)
    def s_linebreak(self):
        st, ws, wl, state = self.r(0), self.r(1), self.r(2), self.r(3)
        maxpx, pch, ppx, flag = self.stk(0), self.stk(1), self.stk(2), self.stk(3)
        font = self.rd32(st) or 16
        self.chk_ptr(ws, 2, 'LineBreak wstr'); self.chk_ptr(pch, 2, 'LineBreak &chars'); self.chk_ptr(ppx, 2, 'LineBreak &px'); self.chk_ptr(st, 4, 'LineBreak style')
        self.lb_units = getattr(self, 'lb_units', 0) + wl
        self.max_alloc = getattr(self, 'max_alloc', 0)
        txt = self.mu.mem_read(ws, wl * 2).decode("utf-16le", "replace")
        px = 0; n = 0; last_sp = -1
        for i, ch in enumerate(txt):
            cw = self.char_w(ch, font)
            if px + cw > maxpx: break
            px += cw; n = i + 1
            if ch == ' ': last_sp = i + 1
        if n < len(txt) and last_sp > 0: n = last_sp
        self.in_stub = True
        if pch: self.w16(pch, n)
        if ppx: self.w16(ppx, px)
        self.in_stub = False
        self.ret(1)

    # ---------- SFS ----------
    def host(self, wpath):
        p = wpath.replace("/", "\\")
        if len(p) >= 2 and p[1] == ":":
            return os.path.join(self.sim, p[0].upper(), *[x for x in p[2:].split("\\") if x])
        return None
    def s_create(self):
        self.chk_ptr(self.r(0), 2, 'CreateFile path')
        path = self.rwstr(self.r(0)); mode = self.r(1)
        hp = self.host(path)
        try:
            if mode & 0x02:
                if not os.path.isdir(os.path.dirname(hp)): self.ret(0); return
                f = open(hp, "r+b" if (os.path.exists(hp) and (mode & 0x30) == 0x30) else "w+b")
            else:
                if not os.path.isfile(hp): self.ret(0); return
                f = open(hp, "rb")
        except OSError:
            self.ret(0); return
        h = self.next_h; self.next_h += 1; self.files[h] = f; self.ret(h)
    def s_close(self):
        h = self.r(0); f = self.files.pop(h, None)
        if f: f.close(); self.ret(0)
        else: self.violations.append(f"close of bad handle {h:#x}"); self.ret(1)
    def s_size(self):
        h, p = self.r(0), self.r(1); f = self.files.get(h)
        self.chk_ptr(p, 4, 'GetFileSize &size')
        if not f: self.ret(1); return
        cur = f.tell(); f.seek(0, 2); sz = f.tell(); f.seek(cur)
        self.in_stub = True; self.w32(p, sz); self.in_stub = False; self.ret(0)
    def s_read(self):
        h, buf, n, pread = self.r(0), self.r(1), self.r(2), self.r(3)
        self.chk_ptr(pread, 4, 'ReadFile &read')
        f = self.files.get(h)
        if not f: self.ret(1); return
        d = f.read(n)
        if d and not (self.in_block(buf, len(d)) or STK <= buf < STK + STK_SZ):
            self.violations.append(f"SFS_ReadFile overflows buffer {buf:#x} len={len(d)}"); self.mu.emu_stop(); return
        if d: self.mu.mem_write(buf, d)   # checked by heap hook (not in_stub)
        if pread:
            self.in_stub = True; self.w32(pread, len(d)); self.in_stub = False
        self.ret(0)
    def s_write(self):
        h, buf, n, pw = self.r(0), self.r(1), self.r(2), self.r(3)
        f = self.files.get(h)
        if not f: self.ret(1); return
        f.write(bytes(self.mu.mem_read(buf, n)))
        if pw:
            self.in_stub = True; self.w32(pw, n); self.in_stub = False
        self.ret(0)
    def s_seek(self):
        h = self.r(0); off = self.r(2) | (self.r(3) << 32); origin = self.stk(0)
        f = self.files.get(h)
        if not f: self.ret(1); return
        f.seek(off, {0: 0, 1: 1, 2: 2}.get(origin, 0)); self.ret(0)
    def s_mkdir(self):
        hp = self.host(self.rwstr(self.r(0)))
        if hp and os.path.isdir(os.path.dirname(hp.rstrip("\/")) or hp):
            try: os.makedirs(hp, exist_ok=True); self.ret(0)
            except OSError: self.ret(1)
        else: self.ret(1)
    def s_post(self):
        w, m = self.r(0), self.r(1)
        self.posted.append((w, m)); self.pending.append((w, m, self.r(2))); self.ret(1)
    focus = True
    def s_isfocus(self): self.ret(1 if self.focus else 0)
    def s_delete(self):
        hp = self.host(self.rwstr(self.r(0)))
        try: os.remove(hp); self.ret(0)
        except OSError: self.ret(1)
    def _fill_fd(self, fd, name, isdir, size):
        self.in_stub = True
        self.mu.mem_write(fd, b"\0" * 0x1C)            # write exactly the real 0x22C struct
        self.w16(fd + 0x14, 0x10 if isdir else 0x20); self.w32(fd + 0x18, size)
        nb = name.encode("utf-16le")[:0x1FE] + b"\0\0"
        self.mu.mem_write(fd + 0x1C, nb + b"\0" * (0x200 - len(nb)))
        self.mu.mem_write(fd + 0x21C, b"\0" * 0x10)
        self.in_stub = False
        # the real FS writes 0x22C bytes: verify the app's buffer can hold them
        ok = self.in_block(fd, 0x22C) or (STK <= fd < STK + STK_SZ)
        if not ok: self.violations.append(f"find-data buffer {fd:#x} smaller than 0x22C")
    def s_ffirst(self):
        pat = self.rwstr(self.r(0)); fd = self.r(1)
        self.chk_ptr(self.r(0), 2, 'FindFirst pattern'); self.chk_ptr(fd, 4, 'FindFirst fd')
        i = pat.rfind("\\")
        d, wc = pat[:i + 1], pat[i + 1:]
        hd = self.host(d)
        if not hd or not os.path.isdir(hd): self.ret(0); return
        ents = sorted(os.listdir(hd))
        ents = [e for e in ents if fnmatch.fnmatch(e.lower(), wc.lower())]
        if not ents: self.ret(0); return
        h = 0x5000 + len(self.finds) + 1
        self.finds[h] = [ents, 0, hd]
        e = ents[0]; fp = os.path.join(hd, e)
        self._fill_fd(fd, e, os.path.isdir(fp), 0 if os.path.isdir(fp) else os.path.getsize(fp))
        self.ret(h)
    def s_fnext(self):
        h, fd = self.r(0), self.r(1)
        st = self.finds.get(h)
        if not st: self.ret(1); return
        st[1] += 1
        if st[1] >= len(st[0]): self.ret(1); return
        e = st[0][st[1]]; fp = os.path.join(st[2], e)
        self._fill_fd(fd, e, os.path.isdir(fp), 0 if os.path.isdir(fp) else os.path.getsize(fp))
        self.ret(0)
    def s_fclose(self):
        h = self.r(0)
        if self.finds.pop(h, None) is None: self.violations.append(f"FindClose bad handle {h:#x}")
        self.ret(0)

    # ---------- app driving ----------
    def launch(self):
        self.call(0x88EC0100, 0, 0, 0x000B0B00)
        assert self.wins, "window not created"
        self.wid = list(self.wins)[0]
    def msg(self, m, p=0):
        if self.wid not in self.wins: raise Fault("window already closed")
        proc, add = self.wins[self.wid]
        return self.call(proc, self.wid, m, p)
    def key(self, k, long=False):
        return self.msg((0xFE00 if long else 0xFA00) | k)
    def paint(self):
        self.texts = []; self.msg(0xF024); return [t["text"] for t in self.texts]
    def open_files(self): return len(self.files)
