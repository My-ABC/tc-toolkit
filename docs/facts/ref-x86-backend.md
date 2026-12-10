# 事实：原版 x86-64 后端编码器（`compile_real.dll` 静态逆向）

**这个文件管什么**：OO 后端把 Simplex 指令翻成 x86-64 机器码的**完整链路规格** ——
`x8664_intrinsic`（选 opcode + 操作数）→ 指令记录 → `x86_64_assembler::assemble`（opcode → 字节）。
逆向方式：IDA F5 反编译 + `work/symbols_compile_real.txt` / `work/bounds_compile_real.tsv`。

- 地址约定：以下 VA 按**首选 imagebase `0x2FDCF0000`**；运行时地址 = 加载基址 + RVA。
- aarch64 后端同构但 **opcode 编号空间不同**（见文末对照）。
- simplexc 对照实现见 `simplexc/codegen/`；本文件是「ref 到底发了什么字节」的权威记录。

## 函数清单（x86_64 侧）

| 函数 | VA | 大小 | 作用 |
|---|---|---|---|
| `types::x8664_intrinsic` | `0x2FDD60EB0` | 46,573 B | Simplex intrinsic opcode（0x00–0x63+）→ 指令记录，约百 case switch |
| `x86_64_assembler::assemble` | `0x2FDD32160` | 23,927 B | opcode 0–75 → x86-64 字节流，76 个 case |
| `imm8/16/32/64` | 同模块 `_u2677/_u2712/_u2731/_u2610` | 小 | 立即数发射辅助 |
| `modrm / sib / rex_prefix` | `_u2584/_u2597/_u2566` | 小 | 操作数编码辅助（assemble 内大量内联，未全走它们） |

**不存在 `x86_64/base_instructions` 模块** —— x86 的指令编码全部折叠在 `assemble` 里；
aarch64 才有独立的 `base_instructions`（每条 A64 指令 4 字节定长，case 376–465 是别名表）。

## 指令记录格式（`x8664_intrinsic` 产出）

追加到输出 vector（`v617`），单条记录：

- tag byte = 1
- `WORD4` = **目标 opcode**（0–74；`65534` = 另一类记录，不进 assemble）
- `HIDWORD` = 标志/位宽字段（见值 0、1、3、0x100…0x303）
- `+12` = 操作数值 / 表达式 ID

关键 helper：`add_expression__OOZtypes_u8086`（建表达式节点→ID）、
`get_register__OOZtypes_u34449(n)`（寄存器 0–15）、
`add_instruction__OOZtypes_u34472(&out, opcode, &ops, &TM_…)`（发指令）、
`add__OOZtypes_u34481`（追加记录）。`TM__jTv9…` 常量携带 Nim 行号 → 可做 case→源码行映射。
case 0x62/0x63 是多指令展开（div/mod 类），带 `get_register(0..15)` 全保存序列。
泄露的断言串：`intrinsics.nim(635, 11)` —— 源文件名。

## `assemble` 签名与操作数格式

```
assemble(out_seq=a1, opcode=a2(char, 0..75), operands=a3, a4)
```

- `*a3` = 操作数个数；`a3[1]` = 操作数数组指针。最多读 4 个操作数。
- 操作数项 **32 字节步长**。已确认字段（相对数组基址）：
  - 值 qword @ `+32/+64/+96`（即第 1/2/3 项的 +0；第 0 项的值字段未被读取——其类别仍参与判定）
  - 类别字节 @ `+24/+56/+88`（第 0/1/2 项的 +24）
- **值的低 3 位 = 寄存器号**（`v9/v13/v943 = val & 7`）；`val > 7` → 需要 REX 扩展位。
- 类别字节语义（部分确认）：
  - `6` → 立即数（置 `v888/v15/v942` 标志，走 imm8/imm32 路径）
  - `4` → 累加器特判（`v13==4`/`v932==4` → AL/EAX 短形式，如 0x04/0x0C/0x24/0x25/0x3C/0x3D）
  - `1/2/3` → 位宽等级（case 35 按 `operand0.kind ∈ {1,2,3,4}` 选 MOVZX/MOVSX 形态）
- 输出原语：`add__pureZtimes_u2626(out, BYTE, …)` 逐字节追加；第二参数即**字面机器码字节**。

## 编码规则

### REX 前缀
- 字面值 `64–71` = `0x40–0x47`（REX 无 W）；`72–79` = `0x48–0x4F`（REX.W）。
- 按各操作数 `val > 7` 组合 R/X/B 位（代码形如 `(v11 | (4*v807)) | 0x48`）。
- 32 位操作不加 W 位；64 位加 `0x48` 基值。

### ModRM 字节（算出来的模板，不是查表）
- `reg | 0xC0` = mod=11 直接寄存器寻址
- `| 0x40` / `| 0x80` = 配 imm8 / imm32 的 modrm 形态
- `8*reg` = reg 字段左移；`8*reg + 4` 等 = mod=00 变体
- `v10 | 0xF0/0xD0/0xD8/0xE0/0xE8/0xB8/0xC0` = 组字段 `/6,/2,/3,/4,/5,/7,/0`（0xF7/0xFF 组）

### 立即数
- 有符号范围检查：`-128..0x7F` → imm8（`0x83` 组或专用短 opcode）；否则 → imm32（`0x81` 组 + `imm32__` helper）。
- 组 opcode：`128`=0x80 imm8、`129`=0x81 imm32、`131`=0x83 imm8 符号扩展。
- `>0xFF` 的 8 位立即拒绝（case 30–34）。

## opcode 0–75 对照（按发射字节破译）

✓ = 发射字节直接可读；~ = 由结构推断，待核对。

| case | 指令 | 依据 |
|---|---|---|
| 0 | MOV r/m64, imm64 系（REX+0x89+imm 字节流） | ✓ |
| 1 | BSWAP（0x0F 0xC8+rd，按操作数选 REX.W） | ✓ |
| 2,6,10,13,17 等 | MOV/TEST 族（0x88–0x8B、0x84/0x85 + ModRM） | ✓ |
| 5,9,21,27,29,45,53 | ALU 累加器短形式（0x04/0x09/0x0D/0x2D/0x35…） | ✓ |
| 20,28 | 0x81/0x83 组 + imm | ✓ |
| 22 | MOV + ModRM | ✓ |
| 23–26 | DIV/NOT/NEG/MUL/IMUL/IDIR（0xF7 /r，modrm reg 字段选组） | ✓ |
| 30–34 | ROL/ROR/SHL/SHR/SAR（0xC1 imm8 / 0xD1×1 / 0xD3 CL，modrm /0–/7） | ✓ |
| 35 | MOVZX/MOVSX 族（按操作数类别选源位宽，0x0F 0xB6/B7/BE/BF 系） | ~ |
| 36–46 | XCHG rAX 系（0x90+rd、0x91–0x97、0x86/0x87、0x90） | ✓ |
| 47 | JMP rel32（0xE9；disp = 操作数值 − 4） | ✓ |
| 48,49 | JE/JNE rel32 前置检查（0x0F 0x84/0x85，case 50/51 实际发射） | ✓ |
| 50,51 | JE/JNE rel32（0x0F 0x84/0x85 + disp32） | ✓ |
| 52 | SYSCALL（0x0F 0x05） | ✓ |
| 54–60 | **CMOVcc**（REX + 0x0F + 0x43–0x4F + ModRM；0x44=E 0x45=NE 0x47=A 0x43=AE 0x4F=G 0x4D=GE…） | ✓（case 60 的第二字节待核对） |
| 61 | CDQ/CQO（0x99，带 REX.W） | ✓ |
| 62 | LEA r, [rip+disp32]（REX+0x8D+modrm 0x05+reg<<3，disp = 目标−7） | ✓ |
| 63 | RDTSC（0x0F 0x31） | ✓ |
| 64–71 | REX 前缀（0x40–0x47，无 W） | ✓ |
| 65 | CALL rel32（0xE8 + disp32） | ✓ |
| 66 | PUSH r64（0x50+reg，REX.B 扩展 r8+） | ✓ |
| 67 | POP r64（0x58+reg） | ✓ |
| 68 | RET（0xC3） | ✓ |
| 69 | REP MOVSB（0xF3 0xA4） | ✓ |
| 70 | REP STOSB（0xF3 0xAA） | ✓ |
| 71 | CLD（0xFC） | ✓ |
| 72 | STD（0xFD） | ✓ |
| 73 | BSF（REX+0x0F 0xBC+modrm） | ✓ |
| 74 | 位扫描/位操作变体（与 73/75 共享尾部，待核对） | ~ |
| 75 | BSR（REX+0x0F 0xBD+modrm） | ✓ |

另有高频字面量：`136`=0x88、`138`=0x8A、`141`=0x8D LEA、`146–159`=0x92–0x9F
XCHG/PUSHF/POPF 族、`164`=0xA4 MOVSB、`170`=0xAA STOSB、`175`=0xAF IMUL、
`182/183`=0xB6/0xB7 MOVZX、`188/189`=0xBC/0xBD BSF/BSR、`193`=0xC1、
`195`=0xC3 RET、`199`=0xC7 MOV r/m,imm32、`205`=0xCD INT、`209`=0xD1、
`211`=0xD3、`232`=0xE8 CALL、`233`=0xE9 JMP、`243`=0xF3 REP、`247`=0xF7、
`252`=0xFC CLD、`253`=0xFD STD、`255`=0xFF 组。

## 分支 / 调用的地址语义

- case 47/50/51/65 把操作数值当**绝对地址**用，发射 `rel = 值 − 4`（JMP/CALL 为 −4；JE/JNE 同）。
- case 62（LEA）发 `disp = 目标 − 7`，modrm `0x05|reg<<3` = RIP 相对 → **数据访问走 RIP 相对**。
- `值 − 4` 的 −4 与「disp 相对指令末尾」差 1 字节，疑为操作数已含 +1 的约定或基址差一；**语义待核对**。

## `emit_instruction`（`0x2FDD9EB80`，3,651 B）—— 标签解析与发射驱动

签名：`emit_instruction(ctx, pair=a2, record=a3)`；`a2` = 16B 上下文 `{当前偏移 i64[0], 输出缓冲 i64[1]}`（Nim seq，数据起点 `+8`）。`switch (*a3)` 按记录类别字节分发：

| record kind | 含义 |
|---|---|
| 0,3,4,5,6,8,9 | 直接返回（数据/伪记录） |
| 1 | **指令**：`u16 opcode @a3+8`，4×u32 操作数 ID @`a3+12..27` |
| 2 | **标签定义**：`u32 label_id @a3+24`（`== JMP_NULL` 跳过；重复定义 → `emit.nim(55,7) id notin asm_label_offsets`） |
| 7 | 目标相关原始字节（aarch64 侧直连 `add__`，x86 有对称分支） |

### kind=1 发射流程
1. `opcode == 0xFFFE` → 跳过（**`WORD4=65534` = 哨兵空记录**，待办已解）
2. 逐操作数 `kind__OOZtypes_u7381(id)`：**kind 21 = 标签引用**；kind 20 出现成对（`kind==20 && kind==20 && WORD5 相等` → 早退，疑 select/cmov 配对校验）
3. 标签已定义：`操作数值 = desc[opcode].byte@+32 + asm_label_offsets[label] − cur_pos`，写回 u32 操作数槽 → 变纯整数位移
4. 标签未定义：把指令副本（128B 步长）挂入 `awaiting_label_value[label]` 等待链
5. 就绪后：`get_operand_values`（`0x2FDD9E340`）填全局 `operand_values`（`0x2FDE358D0`）→ `current_target->assemble`（fn ptr @`current_target+23`）
6. assemble 返回 0 → assert `emit.nim(120,7) … Assembler cannot encode this instruction (perhaps immediate is out of range?)` + `dollar__u19533` 指令 dump

### kind=2 标签定义 + 回填
`asm_label_offsets[label] = cur_pos`（`0x2FDE358E0`）。随后遍历 `awaiting_label_value`（`0x2FDE358F0`）等待链：每条 = 指令副本 + 记录的输出偏移，用同一公式重算位移、重新 assemble，**把新字节覆写回输出缓冲原位置** → 变长指令的两遍法，前向分支先占位后回填。

### `current_target` 结构（`refptr_…target95types_u418`）—— 已对 `x8664_windows_target` @ `0x2FDDE12C0`（.rdata）逐字段验证

静态模板对象（`x8664_windows_target`/`x8664_linux_target`/`aarch64_macos_target`），
`current_target` 指向其活动实例。已确认字段：

| 偏移 | 内容 |
|---|---|
| +0x08..+0x50 | 标量配置（1/6/-1/4/16/8/16/16…，语义待解） |
| +0x18 等 | `dq → TM__…` Nim 字符串常量（目标/表名） |
| **+88..+176** | **qword 指针数组（12 槽）**——emit 用 `(2*operand_class+11)*8` 索引，取操作数类/寄存器描述符表 |
| **+184** | **assemble 函数指针**（已验证 = `x86_64_assembler::assemble` @ `0x2FDD32160`） |
| +192 | 0（x86 target 的 aarch64 槽） |
| **+200** | **seq 头 {len=128, ptr=TM__…_424}** = opcode 描述符表（128 项，含别名/无效） |
| +216 | 75（= assemble case 上限，疑有效 opcode 数） |
| +224/+232/+240/+248 | 90/19/64/4 等标量（语义待解） |
| +33/+34×8（+264/+272） | aarch64 输出 seq（x86 对象中应为空） |

`TM__T4SHKVUawWbQRkmpkjhZfA_NN` = 静态常量 blob（描述符表/字符串），非 Nim 字符串本体。

## `get_operand_values`（`0x2FDD9E340`，1,485 B）—— 操作数 ID → 32B 操作数项

`get_operand_values(ctx=a1, insn_rec=a2, operand_ids=a3)`：清空全局 `operand_values` seq，
逐 u32 ID 经 `e__OOZtypes_u691` 解析成 80B 对象，按**对象首字节值类别 tag** 分派，
构造 32B 操作数记录（`{16B 值区, qword tag@16, qword payload@24}`）追加。
`add__…aarch64…assembler_u170` 是跨目标共享的泛型 seq-append。

| 值 tag | 处理 | 含义 |
|---|---|---|
| 1 | `{tag=6, value=obj.qword@8}` | 普通值/立即数 |
| 0x10 | `{tag=6, value=obj.qword@8 − *ctx}` | **PC 相对值**（emit 已把标签换成位置差） |
| 0x14 | 查 `current_target` 表 + 24B 表项；属性字节取自**指令记录 `a2+operand_index`**；`{byte0=属性, byte1=obj.byte8, value=表项.byte1}` | 成对/选择类操作数（emit kind==20 配对的另一半）；**仅允许 operand 0–2** |
| 0x16 | `current_target->field[22]`（+176）表项 `+24` 的**字节** → `{tag=7, value=byte}` | 目标相关 8 位值（疑寄存器子码/cc） |
| 0x17 | `current_target->field[20]`（+160）表项 `+24` 的 **qword** → `{tag=8, value=qword}` | 目标相关 64 位值（疑寄存器描述）；**仅允许 operand 0–2** |
| 其他 | assert `emit.nim(?) failed` + 操作数 dump | 未覆盖类别 |

操作数记录 tag：6=立即数值、7=字节值、8=qword 值（与 assemble 侧 kind 字节 6=立即数吻合）。

## 与 `x8664_intrinsic` 的衔接

`x8664_intrinsic` 记录里的 `WORD4`（0–74）= `emit_instruction`/`assemble` 的 case 号；
`WORD4=65534` = 哨兵空记录（emit 直接跳过）。操作数 ID（u32）经 `get_operand_values`
解析成 assemble 的 32B 操作数项——**记录里的操作数不是值，是 ID**。
两份函数合起来 = ref x86-64 后端的完整 ISel + 编码规格。

## aarch64 对照（不要混用）

`add_base_instruction__OOZtargetsZaarch64Zbase95instructions_u2457`：同样是 opcode→编码，
但枚举是 A64 的（case 376–465 含大量别名归并），每条发 **4 字节定长**指令，
常量是预计算的 A64 位模式（如 `889192448`）。操作数记录同为 32 字节步长、
16 字节值 @+8、类别 @+24、标志 @+25、qword @+32 —— **布局相近但字段偏移不同**，
且 `ZR__..._u2473`（零寄存器）、`encode_bitmask`（SIMD 掩码）为 ARM 特有。
**opcode 数字不可跨架构对照。**

## 待办 / 未决

- case 60 第二字节、case 74 的确切指令 —— 回 IDA 核对原始字节。
- ~~`WORD4=65534` 记录的去向~~ → 已解：emit kind=1 里 `opcode==0xFFFE` 直接跳过。
- ~~分支 `值−4` 语义~~ → 已解：emit 侧算 `desc.byte32 + label_pos − insn_pos`（desc = TM_424 表项，byte32 = 基址加成）；assemble 内部再减自身长度。
- ~~操作数类别枚举~~ → 已解：kind = 值对象 byte0，全集 0–0x1A（见下方「操作数模型」节）。
- ~~`get_operand_values` 内部~~ → 已解：五种分派全记录；剩余：0x14 分支属性字节的写入方（指令记录 +28 起，ISel 侧生成）。
- ~~`current_target+200` 描述符表~~ → 已解：即 TM_424，126×0x60B 变体记录（见上方专节）；+88..+176 = 12 槽表，+184 = assemble 指针。
- `assemble` 的 `a4` 参数语义未明（emit 调用点只传了 opcode + operand_values seq）。
- `x8664_intrinsic` 的 `HIDWORD` 标志位（0x100/0x200/0x300 系）逐位含义待整理。
- record kind 枚举全表（0–9 中除 1/2/7 外的含义）。

验证：静态核对（IDA F5 反编译 `assemble`/`x8664_intrinsic`/aarch64 `add_base_instruction` 全文）
最后验证：2026-12-09

## 编码指令表 `TM_424`（x86 指令 → 字节 模板表）— 已离线解码

`current_target+200/+208` 的 seq（len=128 → `TM__T4SHKVUawWbQRkmpkjhZfA_424` @ `0x2FDDE1500`）
是 **x86-64 指令编码表**：不是 Simplex opcode，而是 assembler 可发的每条机器指令的
编码变体。已离线从 `compile_real.dll`（imagebase `0x2FDCF0000`，.rdata va `0xEF000`→raw `0xED400`）
直接解析，不再需要 IDA。

### 布局（字节级验证）

- blob 头 `0x100` 字节；其后 **126 条 × 0x60B 编码变体记录**（rec 0–125 全部结构良好；
  之后同 blob 内是寄存器名/其它表，不属于本表）。
- 每条 12 qword：

| off | 字段 | 含义（部分已确认） |
|---|---|---|
| +0x00 | flags0 | 见过 0 / 0xfe / 0xff / 0x4000000000000000 |
| +0x08 | flags1 | 见过 0 / 3 / 4 |
| +0x10 | blobA | 操作数/编码约束记录链（TM_* blob） |
| +0x18 | lambda | 定制汇编函数指针，可空；已找到 `assembler_u387/u405/u423/u441`（u387/u405 对应无名记录，u423 挂在 rol、u441 挂在 test 上） |
| +0x20 | resv | 恒 0 |
| +0x28 | hash | 编码变体身份 hash（空槽=0） |
| +0x30 | i1 | 编码模板 id（pop=0x58、push=5、syscall=0x51…，疑为模板表下标，非 opcode 字节） |
| +0x38 | i2 | 第二代码（0x40–0x4f 常见，疑 REX/形式码） |
| +0x40 | i3 | == 操作数形态 kind（与 +0x48 名字记录首 qword 低 32 位一致） |
| +0x48 | nameblob | 首条 `{tag=0x4000000000000000\|kind, char name[8]}` = 助记符；空变体指向全零 TM_90 |
| +0x50 | i4 | 显式操作数个数（ret/syscall/cld/std/cqo=0，pop/push/jmp/not/bswap=1，mov/cmp/add 系=2，部分 mov/idiv/div=3） |
| +0x58 | blobB | 第二条约束记录链 |

- 名字/约束 blob 统一为 `{u64 tag, u64 payload}` 16B 记录流：
  tag 高字节 `0x40`、低 32 位 = kind（0–16 见过）；payload 为空小整数、
  内联 `char[8]`（助记符、", word ["、"qword ["、"byte [" 等尺寸前缀片段）、
  或指向子 blob 的指针。blob 长度由下一个 TM 符号界定，未完全解码。
- 75/126 条变体带助记符：mov（多形态）/pop/push/call/ret/jmp/jcc 全家
  (je/jne/jnz/jz)/setcc 全家/cmov 全家/ALU 全家
  (add/sub/and/or/xor/cmp/test/imul/idiv/div/neg/not/lea/shl/shr/sar/rol/ror/
  bsf/bsr/lzcnt/bswap)/movzx/rep movs/rep stos/syscall/rdtsc/cld/std/cqo/Int。
  **无 nop/xchg/leave/cdq/cpuid/movsx/movsxd** —— 编译器不发这些。
- 同一助记符出现多次 = 不同操作数形态（i3/i4/blobA 区分），如 mov 有多个变体。

### 工件

- `tools/decompile/x86_encoding_table.py` — 解析器（PE 节表/ImageBase + COFF 符号表 VA→名；
  输入 `compile_real.dll` + `work/symbols_compile_real.txt`）
- `work/opcodes_full.tsv` — 126 行全字段（rec/slot/var/va/flags/blobA/lambda/hash/i1/i2/kind/mnemonic/i4/blobB）
- DLL：`compile_real.dll`（`tc_common.game_real_dll()`）

## 操作数模型 + emit 主流程（IDA F5 已核，2026-12 补）

### packed operand ref → 80B 值对象：`e__OOZtypes_u691` @ `0x2FDD48140`

入参 a1 是 u32 操作数引用，两种形态：

- `a1 >= 0`：索引**全局操作数池** `qword_2FDE354F8`（.bss 指针），记录 **80B/条**，
  直接 eqcopy 到输出。池子由上游（`add_instruction`/ISel）填充。
- `a1 < 0`：内联立即数，`HIBYTE(a1) & 0x7F` = kind，只出现 3 种：
  - kind 1：`+8`=a1 低 16 位、`+16`=bits__u8(HIWORD) → 立即整数
  - kind 19：`+8`=bits(byte0)、`+16`=v4>>8 → 位段值
  - kind 20：`+8`=byte0、`+10`=byte2(v4)、`+12`=1、`+16`=0、`+24`=0 → 小结构立即数
  - 其它 → assert（`TM__jTv9…_151`）

### kind 判定：`kind__OOZtypes_u7381` @ `0x2FDD48290`

把同一 packed ref 物化成 80B 记录后**返回记录首字节 = kind**；
switch 覆盖 **0–0x1A 共 27 种**，case 2/3/4/5/0xE/0x10/0x18 只是额外做嵌套字段
析构（deallocShared/eqdestroy/alignedDealloc），返回值都是 kind 本身。
即 **operand kind = 值对象 byte0**。

### operand kind → operand_values：`get_operand_values__emit_u25` @ `0x2FDD9E340`

清空 `operand_values`（@ `0x2FDE358D0`），遍历指令记录的 operand ID（u32×4，
v3=0..3 共 **4 个操作数槽**），按值对象 kind 分派产出 `{tag,value}` 条目：

| 操作数 kind | 产出 | 含义 |
|---|---|---|
| 1 | `{tag=6, rec.qword@8}` | 立即数 |
| 0x10 | `{tag=6, rec.qword@8 − *a1}` | **PC 相对**（减当前指令位置；a1 指向位置 qword） |
| 0x14 | `{LOBYTE=属性字节(from a2[24*i+24]), BYTE1=kind, qword=表项}` | 配对/选择操作数：class=值对象 byte8，index=word5，查 `current_target` 的 `[+2*class+11]` 槽（+88 起每 16B 一个，指向 24B 项表） |
| 0x16 | `{tag=7, byte}` | current_target **+176** 槽表（24B 项）的 `+24` 字节 |
| 0x17 | `{tag=8, qword}` | current_target **+160** 槽表（24B 项）的 `+24` qword |
| 其它 | 只 assert `emit.nim(120,7)`（opcode/kind dump），不产条目 | |

`a2` 参数 = 指令记录 `+28` 起的操作数属性字节数组（emit 传 `a3+28`）。

### emit 指令记录布局 + `emit_instruction__emit_u83` @ `0x2FDD9EB80`

记录 a3：

| off | 字段 |
|---|---|
| +0 | byte 类别：1=真指令，2=标签定义，7=附加 target 尾部数据；0/3/4/5/6/8/9 直接跳过 |
| +8 | u16 opcode（0xFFFE=哨兵跳过；即 ISel 记录的 WORD4） |
| +12..+27 | 4×u32 operand ID（kind==21 者为标签引用） |
| +24 | u32 标签 ID（类别 2 用） |
| +28.. | 操作数属性字节 |

类别 1 流程：
1. 逐槽扫 4 个 operand ID，`kind==21` → 标签解析：
   - `asm_label_offsets`(@`0x2FDE358E0`) 已含 → 算 `desc.byte32 + label_offset − insn_pos` 写回该槽（PC 相对）
   - `awaiting_label_value`(@`0x2FDE35900`) 已含 → 登记等待
   - 都没有 → 把 ID 加进 `awaiting_label_value`（newSeqPayload 128 项）
   - （desc = `current_target+200` seq 按 opcode u16 索引的表项，`+32` 字节 = PC 相对基址加成）
2. 全部处理完 → `get_operand_values` → 调 **`current_target+184` 的函数指针 = assemble**
   （签名 `assemble(machine_code_buf, opcode_u16, operand_values)`，返回 bool；
   失败 → assert "Assembler can not encode this instruction (perhaps immediate is out of range?)"）
3. 记录尾部另有 kind==20 配对校验：operand 槽 3/4 同为 kind 20 且 word 字段相等 → 直接返回（配对指令去重）

类别 2（标签定义）：`asm_label_offsets[label_id] = 当前位置`；若 `awaiting_label_value`
有挂起记录（128B 步长），逐条取出指令副本、用 `desc.byte32 + pos − record@120` 重算
操作数、重新 `get_operand_values`+`assemble` 到临时 buffer，再把机器码字节**补丁回**
原指令在 machine_code 中的位置（`record@120`=位置、`@128`=操作数槽、`@124`=?），最后
从 awaiting 表删除。即**前向引用两遍扫描**。

类别 7：向 machine_code 追加 `current_target` 的两个 seq（+256/+264 → TM_425 len4、
+272/+280 → TM_426 len7）的数据（`add__aarch64…u3343`，疑似节/方向数据）。

### current_target（x8664_windows_target @ `0x2FDDE12C0`）qword 槽位更新

| qword idx | 字节 off | 内容 |
|---|---|---|
| 11–22 | +88..+176 | 12 槽表槽（每槽疑 {ptr,len} 或直接指 24B 项表；kind 0x14/0x16/0x17 消费） |
| 23 | +184 | **assemble 函数指针** |
| 25/26 | +200/+208 | seq{len=128 → TM_424} 指令编码表 |
| 32/33 | +256/+264 | seq{len=4 → TM_425} |
| 34/35 | +272/+280 | seq{len=7 → TM_426} |

## `assemble` 本体（IDA F5 已核）—— 手写 76-case 编码器，**不走 TM_424**

`assemble__assembler_u2738` @ `0x2FDD32160` 签名 `(buf, opcode_u8, &operand_values, a4)`。
`a2` = opcode case **0–0x4B（76 个 case）**，与 `x8664_intrinsic` 的 WORD4 同空间。
**函数体内无任何 TM_424/current_target 表访问**——纯逐字节发射，返回 bool。

### operand_values 元素（本函数视角）

- `a3` = seq `{len=*a3, data=a3[1]}`；元素 **32B**，操作数 i 的 (tag,value) 在
  `data + 32i + {24,32}`（即元素内 tag@+16 附近、value@+24 附近，待按
  `get_operand_values` 的 add 元素精确对齐）。
- `tag==6` = 标量操作数；**value 低 3 位 = 寄存器号**，`value>7` → 该寄存器要 REX。
- REX 内联计算：`(B | R<<2 | X<<1) | 0x48`（0x48=REX.W，B/R/X 来自三个操作数的 >7）。
- 操作数个数 = `*a3`（1/2/≥3 分别读 op0/op0+1/op0+1+2）。

### x86 编码特判（从 case 体直接读出）

- `reg ∈ {4,12}`（rsp/r12）→ 必须发 **SIB**；`(reg & 0xF7)==5`（rbp/r13）→ mod=0 需 **disp8=0**
- 立即数：`value+0x80000000)>>32` 非零 → 失败；`-128..0x7F` 走 imm8（ModRM `|0x40`），
  否则 imm32（`|0x80` + `imm32__u2677`）
- 固定 opcode 字节示例：case 0x17/0x18 = `REX,0xF7,modrm`（grp1：not/neg/mul/imul/div/idiv 系）；
  0x44=`C3` ret；0x45=`F3 A4` rep movsb；0x46=`F3 AA` rep stosb；0x47=`FC` cld；
  0x48=`FD` std；0x2F/0x41 = `E9` jmp rel32 系（`value−4` 修正可见）；
  0x25–0x2E 一组 = `REX,0x0F,0x8x/0x9x,modrm`（jcc/setcc 族，第二字节 146–159）
- ModRM mod 选择：reg-reg=`mod3`（`|0xC0`），mem+disp8=`|0x40`，mem+disp32=`|0x80`；
  SIB 字节 `scale<<6|index<<3|base`（index=4 时另有处理）

### TM_424 的真实角色（修正）

不是 assemble 的查表依据，而是**后端 opcode 描述符表**：emit 按 WORD4 索引取
`element+32` 的字节做 PC 相对基址（`desc.byte32`）。字段（kind/i4/hash/blobA/blobB/
mnemonic/lambda）描述每个 opcode 的操作数形态签名——用途待确认（可能是另一条
编码路径的规格、或仅元数据/调试）。**simplexc 编码语义 = 这 76 个 case 的转录**。

### `we__OOZtypes_u1748` @ `0x2FDD48A50`

操作数→字符串（错误信息用）：a1≥0 返回操作数池记录 `+8`；a1<0 走 e__u691 解码 +
`dollar__u1766` 格式化，断言含 "(index.eid and INTERNED_VALUE) == 0" —— 池记录里
有 interned id/eid 字段。

### 发射器原语（x86 assembler 模块，IDA F5 已核）

输出 buffer 追加原语 = `add__pureZtimes_u2626` @ `0x2FDD05780`（seq[byte] 的 add）。
以下函数签名统一 `(buf, 值/字段…, ctx…)`，ctx 是 Nim 环境参数透传：

| 地址 | 符号 | 语义 |
|---|---|---|
| `0x2FDD32000` | `imm64__u2610` | u64 小端 8 字节 |
| `0x2FDD32090` | `imm32__u2677` | u32 小端 4 字节 |
| `0x2FDD32110` | `imm8__u2731` | 1 字节 |
| `0x2FDD32120` | `imm16__u2712` | i16 小端 2 字节 |
| `0x2FDD320E0` | `rex_prefix__u2566` | `0x40 \| w<<3 \| r<<2 \| x<<1 \| b`（纯返回值，不写 buffer） |
| `0x2FDD32100` | `modrm__u2584` | `mod<<6 \| reg<<3 \| rm`（参数序 reg,rm,mod；**无边界检查**，调用方保证 0–7） |
| `0x2FDD32150` | `sib__u2597` | `scale<<6 \| index<<3 \| base`（参数序 scale,index,base；同样无检查） |

含义：寄存器号→3 位编码的映射不在这里，应该在操作数模型（`e__u691`/`kind__u7381`）
或 TM_424 尾部寄存器名表。`rex_prefix`/`modrm`/`sib` 都不写 buffer、只返回字节值，
由 `assemble`（`0x2FDD32160`，约 24KB）决定何时发射。

### 待办（本表方向）

- ~~operand 值 tag 全集~~ → 已解：1/0x10/0x14/0x16/0x17 五种分派，产出 tag 6/7/8
  （见上表）；kind 枚举 = 值对象 byte0，全集 0–0x1A。
- ~~`desc.byte32`~~ → 已解：PC 相对基址加成（`desc.byte32 + label_pos − insn_pos`）。
- blobA/blobB 约束记录流的完整语义（operand 匹配/编码模板）；i1/i2/hash 用途 ——
  关键在 `assemble`（`0x2FDD32160`）内部如何遍历 TM_424 变体。
- 操作数池 `qword_2FDE354F8` 的写入方（`add_instruction__u34472`/`x8664_intrinsic`/
  `backend_add_instruction` 链）—— 池记录 80B 布局、kind 各值的字段含义。
- TM_424 之后的寄存器名表（r15b/r14d… 记录）与 TM_425/TM_426/TM_431 的对应关系；
  current_target 12 槽表（+88..+176）的填充处与 24B 项布局。
- kind==21 标签操作数的值对象布局（e__u691 case 未见 21 —— 21 只在池记录里？待核）。
