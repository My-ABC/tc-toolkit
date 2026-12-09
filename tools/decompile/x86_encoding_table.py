"""Decode the x86-64 instruction encoding table inside compile_real.dll.

`current_target+200/+208` 的 seq（len=128）指向 `TM__T4SHKVUawWbQRkmpkjhZfA_424`
@ 0x2FDDE1500（本构建）。blob 头 0x100 字节，其后 126 条 0x60B 编码变体记录
（= 63 slot x 2；slot 只是我的分组，rec 列才是真下标）。再往后是寄存器名等
其它表，不属于本表。

变体记录 12 qword：
  +0x00 flags0   见过 0 / 0xfe / 0xff / 0x4000000000000000
  +0x08 flags1   见过 0 / 3 / 4
  +0x10 blobA    操作数/编码约束记录链（TM_* blob）
  +0x18 lambda   定制汇编函数指针，可空（u387/u405/u423/u441）
  +0x20 resv     恒 0
  +0x28 hash     编码变体身份 hash（空槽=0）
  +0x30 i1       编码模板 id（疑模板表下标）
  +0x38 i2       第二代码（0x40-0x4f 常见，疑 REX/形式码）
  +0x40 kind     == 操作数形态 kind（与名字记录首 qword 低 32 位一致）
  +0x48 nameblob 首条 {tag=0x4000000000000000|kind, char name[8]} = 助记符；
                  空变体指向全零 TM_90
  +0x50 i4       显式操作数个数
  +0x58 blobB    第二条约束记录链

名字/约束 blob 统一为 {u64 tag, u64 payload} 16B 记录流：tag 高字节 0x40、
低 32 位 = kind；payload 为小整数、内联 char[8]（助记符、", word [" 等尺寸
前缀）、或指向子 blob 的指针。

输入：compile_real.dll + work/symbols_compile_real.txt
  （后者由 nm_from_coff.py 从 DLL 的 COFF 符号表生成）。
输出：work/opcodes_full.tsv
"""
import bisect
import os
import struct
import sys

_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if _ROOT not in sys.path:
    sys.path.insert(0, _ROOT)

from libs import tc_common  # noqa: E402

DLL = tc_common.game_real_dll()
SYM = os.path.join(_ROOT, "work", "symbols_compile_real.txt")
OUT = os.path.join(_ROOT, "work", "opcodes_full.tsv")

TM424 = 0x2FDDE1500  # TM__T4SHKVUawWbQRkmpkjhZfA_424，本构建专用
N_SLOTS = 63         # slot 0..62 解码良好；63 起是其它表
VAR = 0x60
HDR = 0x100

if not os.path.exists(SYM):
    sys.exit(f"缺 {SYM} —— 先跑 tools/decompile/nm_from_coff.py 生成符号表")

data = open(DLL, "rb").read()

# --- PE 节表 + ImageBase ---
pe = struct.unpack("<I", data[0x3C:0x40])[0]
assert data[pe:pe + 4] == b"PE\0\0"
nsec = struct.unpack("<H", data[pe + 6:pe + 8])[0]
opthdr = struct.unpack("<H", data[pe + 20:pe + 22])[0]
opt = pe + 24
magic = struct.unpack("<H", data[opt:opt + 2])[0]
assert magic == 0x20B
IB = struct.unpack("<Q", data[opt + 24:opt + 32])[0]
soff = opt + opthdr
SECS = []
for i in range(nsec):
    o = soff + 40 * i
    vs, va, rs, rp = struct.unpack("<IIII", data[o + 8:o + 24])
    SECS.append((va, max(vs, rs), rp))


def v2r(va):
    rva = va - IB
    for sva, sz, rp in SECS:
        if sva <= rva < sva + sz:
            return rp + (rva - sva)
    return None


def rq(va):
    off = v2r(va)
    return struct.unpack("<Q", data[off:off + 8])[0] if off is not None else 0


syms = {}
for line in open(SYM):
    p = line.split()
    if len(p) >= 3:
        try:
            syms[int(p[0], 16)] = p[2]
        except ValueError:
            pass
saddrs = sorted(syms)


def sym(va):
    if va in syms:
        return syms[va]
    i = bisect.bisect_right(saddrs, va) - 1
    if i >= 0 and va - saddrs[i] < 0x800:
        return syms[saddrs[i]] + "+0x%x" % (va - saddrs[i])
    return ""


def short(va):
    s = sym(va)
    if "T4SHKVUawWbQRkmpkjhZfA_" in s:
        return "TM_" + s.rsplit("_", 1)[1]
    if "assembler_u" in s:
        return "asm_" + s.rsplit("_u", 1)[1]
    return s


def name_of(blob_va):
    off = v2r(blob_va)
    if off is None:
        return "", ""
    tag, payload = struct.unpack("<QQ", data[off:off + 16])
    if (tag >> 56) != 0x40:
        return "", ""
    kind = tag & 0xFFFFFFFF
    nm = struct.pack("<Q", payload).split(b"\x00")[0]
    try:
        s = nm.decode("ascii")
    except UnicodeDecodeError:
        return str(kind), ""
    return str(kind), s if all(32 <= c < 127 for c in nm) else ""


lines = ["\t".join([
    "rec", "slot", "var", "va", "flags0", "flags1", "blobA", "lambda",
    "resv", "hash", "i1", "i2", "kind", "mnemonic", "i4", "blobB"])]
recno = 0
for i in range(N_SLOTS):
    base = TM424 + HDR + i * 2 * VAR
    for v in range(2):
        vb = base + v * VAR
        f0, f1, pa, lam, resv = (rq(vb + k) for k in (0, 8, 0x10, 0x18, 0x20))
        hash_, i1, i2, i3 = (rq(vb + k) for k in (0x28, 0x30, 0x38, 0x40))
        pm, i4, pb = rq(vb + 0x48), rq(vb + 0x50), rq(vb + 0x58)
        kind, mnem = name_of(pm)
        lines.append("\t".join([
            str(recno), str(i), "AB"[v], "%x" % vb,
            "%x" % f0, "%x" % f1, short(pa) if pa else "", short(lam) if lam else "",
            "%x" % resv, "%x" % hash_, "%x" % i1, "%x" % i2, kind, mnem,
            "%x" % i4, short(pb) if pb else ""]))
        recno += 1

with open(OUT, "w") as f:
    f.write("\n".join(lines) + "\n")
named = sum(1 for l in lines[1:] if l.split("\t")[13])
print(f"imagebase={IB:#x}  wrote {OUT}  -  {recno} variant records, {named} named")
