"""SMS auto-signature: runs the firmware's own SMS-editor send paths from the PAC under Unicorn.

  path A  0x880C54F4  "send" with recipients already in the editor (always added the signature)
  path B  0x880C5436  "send" -> choose recipients / MMISMSAPP send (v21: plain copy, no signature)

Stubbed (outside the code under test): NV storage (0x88B50D98 read / 0x88B50E7C write),
the edit box text getter 0x885D1E32, the recipient check 0x880C5326, the final senders
0x880C4284 / 0x880C43CC / 0x880C474C (they capture the content handed to the SMS stack),
and the kernel veneers (memset/memcpy/trace).
Everything else - the signature status hook in the EPUB cave, GetAutoSignature, the
firmware wstr concatenation 0x8860F846 with its 0x396 limit - executes as stored in the PAC.
usage: python -I t_sms_sig.py <pac> [--expect-bug]
"""
import os, sys, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from emu import Emu, Fault, HEAP
from unicorn.arm_const import *

PAC = sys.argv[1]
EXPECT_BUG = "--expect-bug" in sys.argv
NV_LIT = 0x885EEBC0
results = []
def check(name, cond, detail=""):
    results.append((name, bool(cond)))
    print(("PASS " if cond else "FAIL ") + name + ("" if cond else "  :: " + str(detail)))

class SmsEmu:
    def __init__(self, text, sig, enabled, op=0):
        e = self.e = Emu(PAC, os.path.join(os.path.dirname(os.path.abspath(__file__)), "simB"))
        e.align_check = False          # firmware code (not the app) is executed here
        self.text, self.sig, self.enabled = text, sig, enabled
        self.sent = []
        mu = e.mu
        mu.mem_map(0x81AC0000, 0x20000)                    # MMISMS globals (op type at 0x81ACCD44+0xBC8)
        e.w32(0x81ACCD44 + 0xBC8, op)
        self.nv_status = e.rd32(NV_LIT)
        self.nv_sig = self.nv_status + 1
        self.textbuf = HEAP + 0x1F00000
        self.win = HEAP + 0x1F10000
        mu.mem_write(self.win, bytes(0x2000))
        mu.mem_write(self.win + 0x177E, b"\x01")           # skip the SIM chooser UI
        S = e.add_stub
        S(0x88B50D98, self.nv_read); S(0x88B50E7C, self.nv_write)
        S(0x885D1E32, self.get_text); S(0x880C5326, lambda: e.ret(0))
        S(0x880C4284, self.capture); S(0x880C43CC, self.capture); S(0x880C474C, self.capture)
        S(0x880A1D84, self.bzero); S(0x880A1D8C, self.memcpy)
        S(0x880A1D44, lambda: e.ret(0)); S(0x880A1D5C, lambda: e.ret(0))
        self.nv_writes = 0

    def nv_read(self):
        e = self.e; nid, buf = e.r(0), e.r(1)
        if nid == self.nv_status:
            e.mu.mem_write(buf, bytes([1 if self.enabled else 0])); e.ret(0); return
        if nid == self.nv_sig:
            s = self.sig.encode("utf-16le") + b"\0\0"
            e.mu.mem_write(buf, s[:44]); e.ret(0); return
        e.ret(1)
    def nv_write(self): self.nv_writes += 1; self.e.ret(0)
    def get_text(self):
        e = self.e; out = e.r(1)
        b = self.text.encode("utf-16le")
        e.mu.mem_write(self.textbuf, b + b"\0\0")
        e.w32(out, self.textbuf); e.mu.mem_write(out + 4, struct.pack("<H", len(self.text)))
        e.ret(0)
    def capture(self):
        e = self.e; ptr, n = e.r(2), e.r(3)
        raw = bytes(e.mu.mem_read(ptr, 2 * n))
        self.sent.append(raw.decode("utf-16le", "replace")); e.ret(1)
    def bzero(self):
        e = self.e; e.mu.mem_write(e.r(0), bytes(e.r(1))); e.ret(0)
    def memcpy(self):
        e = self.e; d, s, n = e.r(0), e.r(1), e.r(2)
        if n: e.mu.mem_write(d, bytes(e.mu.mem_read(s, n)))
        e.ret(d)

    def send_B(self):   # 0x880C5436 (r0 = editor window data)
        self.e.call(0x880C5436, self.win); return self.sent[-1] if self.sent else None
    def build_A(self):  # 0x880C54F4 builds the content in win+0xC, length at win+0x73C
        e = self.e; e.call(0x880C54F4, self.win)
        n = e.rd32(self.win + 0x73C)
        return bytes(e.mu.mem_read(self.win + 0xC, 2 * n)).decode("utf-16le", "replace")

SIG = "בברכה, דוד"
HEB = "שלום, מה שלומך? נפגש מחר ב-10"
try:
    # --- path A (old flow) for reference
    m = SmsEmu(HEB, SIG, True)
    a = m.build_A()
    check("A: old send path adds '\\n'+signature", a == HEB + "\n" + SIG, repr(a))

    # --- path B (the one without signature in v21)
    m = SmsEmu(HEB, SIG, True)
    b = m.send_B()
    if EXPECT_BUG:
        check("B (v21, before fix): signature is MISSING - reproduces the bug", b == HEB, repr(b))
    else:
        check("B: Hebrew message + signature", b == HEB + "\n" + SIG, repr(b))
        check("B: the same text a second send -> still exactly one signature", m.send_B() == HEB + "\n" + SIG and m.sent[-1].count(SIG) == 1, m.sent)
        m = SmsEmu("Hello there", SIG, False)
        check("B: signature switched OFF -> text unchanged", m.send_B() == "Hello there", m.sent)
        m = SmsEmu("Hello there", "", True)
        check("B: signature ON but empty text -> no stray newline", m.send_B() == "Hello there", m.sent)
        m = SmsEmu("Hello there", "Sent from my phone", True)
        check("B: changed signature text (English) is used", m.send_B() == "Hello there\nSent from my phone", m.sent)
        long_he = ("אבגדהוזחטיכלמנסעפצקרשת " * 40)[:600]          # 600 UCS-2 chars = 9 concatenated SMS
        m = SmsEmu(long_he, SIG, True)
        r = m.send_B()
        check("B: long multi-part Hebrew message (600 chars) keeps all text + signature", r == long_he + "\n" + SIG, (len(r or ""),))
        near = "x" * 910
        m = SmsEmu(near, SIG, True)
        r = m.send_B()
        check("B: text near the 918-char editor limit is never cut; signature trimmed to fit (firmware 0x396 rule)",
              r is not None and r.startswith(near) and len(r) <= 0x396 + 1, (len(r or ""),))
        m = SmsEmu(HEB, SIG, True, op=2)
        check("B: special send modes (op 2/3, e.g. forward/resend of stored SMS) -> no signature added", m.send_B() == HEB, m.sent)
        check("no NV writes during send (settings untouched)", m.nv_writes == 0, m.nv_writes)
except Fault as f:
    check("NO CPU FAULT", False, str(f))

p = sum(1 for _, ok in results if ok)
print(f"RESULT {p}/{len(results)} passed")
sys.exit(0 if p == len(results) else 1)
