"""从 exe overlay 的 COFF 符号表生成 work/symbols_raw.txt（nm 格式）。

用途
----
`find_sym.py` / `nim_demangle.py` 的数据源 `work/symbols_raw.txt` 原本要手工
`nm` 才能得到；Turing Complete.exe 在最后一个节之后附加了完整的 COFF 符号表
+ 字符串表（见 `pe_overlay.py`），这里直接把它转成 nm 行格式：

    <16 位十六进制 VA> <T|D> <符号名>

VA = ImageBase + 所在节 VirtualAddress + 符号 value（节内偏移）。
函数（DT_FCN）记 T，对象/数据记 D —— 与 nm 的类型列约定一致。

用法
----
    python tools/decompile/nm_from_coff.py                  # 生成 work/symbols_raw.txt
    python tools/decompile/nm_from_coff.py --exe X:\\a.exe  # 指定其它二进制
"""
from __future__ import annotations

import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))  # tc-toolkit/
if ROOT not in sys.path:
    sys.path.insert(0, ROOT)

from libs import tc_common  # noqa: E402

DEFAULT_EXE = str(tc_common.game_exe())
DEFAULT_OUT = os.path.join(ROOT, "work", "symbols_raw.txt")

IMAGE_SYM_CLASS_EXTERNAL = 2
IMAGE_SYM_CLASS_STATIC = 3
IMAGE_SYM_TYPE_FUNCTION = 0x20  # DT_FCN << 4


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", default=DEFAULT_EXE)
    ap.add_argument("--out", default=DEFAULT_OUT)
    args = ap.parse_args()

    data = open(args.exe, "rb").read()
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[e_lfanew:e_lfanew + 4] == b"PE\0\0"
    coff = e_lfanew + 4
    _, nsec, _, symtab_off, num_syms, opt_size, _ = struct.unpack_from(
        "<HHIIIHH", data, coff)
    opt = coff + 20
    assert struct.unpack_from("<H", data, opt)[0] == 0x20B  # PE32+
    image_base = struct.unpack_from("<Q", data, opt + 24)[0]

    sec_off = opt + opt_size
    sections = []
    for i in range(nsec):
        o = sec_off + i * 40
        vaddr = struct.unpack_from("<I", data, o + 12)[0]
        sections.append(vaddr)

    strtab_off = symtab_off + num_syms * 18
    strtab_len = struct.unpack_from("<I", data, strtab_off)[0]
    # strtab_len 含 4 字节长度头；符号里的字符串偏移是从表头算起的，
    # 所以切片必须从 strtab_off 开始（跳过长度头会让所有名字偏移 +4）。
    strtab = data[strtab_off:strtab_off + strtab_len]

    def get_name(nb):
        if nb[:4] == b"\0" * 4:
            o = struct.unpack_from("<I", nb, 4)[0]
            end = strtab.find(b"\0", o)
            return strtab[o:end].decode("utf-8", "replace")
        return nb.rstrip(b"\0").decode("utf-8", "replace")

    n_fn = n_var = 0
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        i = 0
        while i < num_syms:
            off = symtab_off + i * 18
            nb, value, sec, typ, scl, naux = struct.unpack_from(
                "<8sIHHBB", data[off:off + 18])
            name = get_name(nb)
            if (scl in (IMAGE_SYM_CLASS_EXTERNAL, IMAGE_SYM_CLASS_STATIC)
                    and sec > 0 and sec <= len(sections)
                    and name and not name.startswith(".")):
                va = image_base + sections[sec - 1] + value
                if typ & 0xF0 == IMAGE_SYM_TYPE_FUNCTION:
                    f.write(f"{va:016x} T {name}\n")
                    n_fn += 1
                else:
                    f.write(f"{va:016x} D {name}\n")
                    n_var += 1
            i += 1 + naux

    print(f"image_base=0x{image_base:x} sections={nsec} syms={num_syms}")
    print(f"写出 {args.out}: {n_fn} 函数, {n_var} 对象")


if __name__ == "__main__":
    main()
