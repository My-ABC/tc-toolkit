# x86-64 `assemble` 76-case 转录

来源：`assemble__assembler_u2738` @ `0x2FDD32160`（compile_real.dll，imagebase `0x2FDCF0000`）。
签名：`bool assemble(buf_seq, u8 opcode_case, &operand_values_seq, a4)`；返回 1=编码成功，0=失败。
`opcode_case` = `x8664_intrinsic` WORD4（0–0x4B 共 76 个 case）。**不走 TM_424**，纯逐字节发射。

## 记号与通用规则

- `opN` = operand_values 第 N 个元素（N=0,1,2；preamble 最多读 3 个）。
  - `opN.tag` = 字节 @ `data + 32*N + 24`；`opN.val` = qword @ `data + 32*N + 32`（元素 32B，偏移待与 `get_operand_values` 的 add 元素再对一次）。
  - `tag==6` → 立即数/标量（文中记 `immN`）；`tag==4` 在 case1 出现；case0x23 按 `op0.tag∈{1,2,3,4}` 分派操作数尺寸。
- `opN.val` 低 3 位 = 寄存器号（0–15）；`val>7` → 该寄存器需 REX 扩展位。
  - **字节寄存器特例**：`val>3` 需 REX（4–7=AH..BH 与 REX 共存语义不同，8–15=SPL/BPL/SIL/DIL/R8B+）。
- REX 前缀：各 case 按操作数扩展位选常量字节——`0x48`=REX.W，`0x41`=B，`0x44`=R，`0x45`=RB，`0x48–0x4F` 全组合；公式等价 `0x40|W<<3|R<<2|X<<1|B`。
- ModRM 通用模板：`modrm = mod<<6 | reg<<3 | rm`；reg-reg 形式 `(op1.low3<<3 | op0.low3) | 0xC0`（reg 字段=op1，rm 字段=op0）。
- 特判：`rm∈{4,12}`（rsp/r12）→ 必须 SIB；`(rm&0xF7)==5`（rbp/r13）→ mod=0 需 disp8=0。
- 立即数：`[-128,0x7F]` → imm8（grp 用 `0x83`）；s32 → imm32（`0x81`）；ALU 族 rax 累加器特例 → `05/0D/15/1D/25/2D/35/3D + imm32`。
- `nimInErrorMode` 置位时失败路径走 assert；否则静默 return 0。

## case 转录

格式：`case` — 猜测指令 — 发射字节序列 — 操作数角色 — 备注。

### 0x00 — MOV r64 族（imm/寄存器）
- op1 非 imm：`REX(0x48|B|R<<2)` `0x89` `modrm=(op1<<3|op0)|0xC0` → `mov op0, op1`（r/m64←r64，mod=3）
- op1 imm：范围检查 s32；`0xC7` `modrm=op0|0xC0`(/0) + imm32/imm64（HIDWORD 非零发 8 字节）→ `mov op0, imm`
- 备注：imm64 路径 REX 选 0x48/0x49；负 s32 也走 C7。

### 0x01 — **未知**（疑似 movzx/movsx/movsxd 族）
- `REX?` `0x0F` `modrm=op0|0xC8`（mod3, reg=1, rm=op0）
- 备注：0x0F 后缺第二 opcode 字节（0xB6/B7/BE/BF/63/0F AF 等），F5 可能合并或取自操作数；tag==4 时 REX 选 0x48/0x49。待核。

### 0x02 — MOVZX r32, r/m8
- `REX{0x48,0x49,0x4C,0x4D}`（按 op0/op1 扩展位）`0x0F 0xB6` `modrm=(op1<<3|op0)|0xC0`
- → `movzx op1, op0.byte`（mod=3）

### 0x03 — MOVZX r32, m8（带 mem/imm 操作数）
- op2 imm：s32 范围检查 → REX + `0x0F 0xB6` + ModRM/SIB/disp 逻辑（disp 由 op2 值驱动，含 reg4/5 特判）
- op2 非 imm：REX 变体（`0x48|bits`）+ `0x0F 0xB6` + 完整 ModRM/SIB/disp8/disp32
- 备注：op2 = 内存描述操作数（base/index/disp 分量）；`(op1&0xF7)==5`→disp0，`op1==4/12`→SIB。细节待逐指令核对。

### 0x04 — MOVZX r32, r/m16
- 同 0x03 结构，第二 opcode 字节 `0xB7` → `movzx op1, op0.word`

### 0x05 — MOV r64 完整形式（0x89 / 0xC7）
- op1 imm：`REX.W|B` 变体 + `0xC7` + ModRM/SIB/disp + imm32 → `mov r/m64, imm32`
- op1 非 imm：`REX.W|B|R` + `0x89` + 完整 ModRM/SIB/disp → `mov r/m64, r64`
- 备注：含 `(v13&0xF7)==5` disp0、`v13==4` SIB、imm8(`|0x40`)/imm32(`|0x80`) 分支；疑为 `mov [mem], reg` 与 `mov [mem], imm`。

### 0x06 — MOV r64, r/m64（load，完整 mem）
- op2 imm 路径：s32 检查 + `0x89`(137) + ModRM/SIB/disp + imm → 形态同 0x05（方向待核）
- 非 imm：`REX` + `0x89` + ModRM/SIB/disp8/disp32
- 备注：`v9==4` 时与 `v13==4` 组合 return 0（双 SIB 冲突?）；imm 特判含 `==5`→disp0+imm8=0 序列。待核。

### 0x07 — MOV r64, r/m64（load）
- op1 imm：`REX.W` + `0x8B`(139) + modrm + imm 尾随（语义待核）
- 非 imm：`REX.W|B|R` + `0x8B` + modrm → `mov op0, op1/mem`

### 0x08 — MOV r64, r/m64（load，全 mem 形式）
- op2 imm：`REX` 变体 + `0x8B`(139) + ModRM/SIB/disp + imm 尾随
- 非 imm：`REX` + `0x8B` + 完整 ModRM/SIB/disp（含大量 reg4/5/12 特判、`0x66` 无）

### 0x09 — MOV r/m64, r64（store）
- `REX.W` + `0x89`(137) + ModRM/SIB/disp；op0 imm 特例路径另有 `0x45/0x41` REX 变体
- 备注：modrm 方向 `(op1<<3|op0)` 见通用规则。

### 0x0A — MOV r/m64 系（imm 尾随）
- op2 imm：s32 检查 + REX 变体 + `0x89` + ModRM/SIB + imm8/imm32
- 非 imm：`REX` + `0x89` + ModRM/SIB/disp
- 备注：0x89 不带 imm，imm 尾随疑为 disp 或语义待核。

### 0x0B — MOV r64, r/m64（load）
- `REX.W` + `0x8B`(139) + ModRM/SIB/disp；imm 路径同 0x0A 结构

### 0x0C — MOV r/m32, r32（0x66 前缀）
- op0.tag!=1 → `REX.W|B|R` + `0x66` + `0x89` + modrm；tag==1 → `0x66`+`0x89` 直发
- 备注：`0x66` 在 REX 之后发射（合法）；32 位操作数尺寸。

### 0x0D — MOV r/m32, r32
- `REX` 变体 + `0x66` + `0x89`(137) + modrm/SIB/disp + imm 尾随路径

### 0x0E — MOV r32, r/m32
- `REX` 变体 + `0x66` + `0x8B`(139) + modrm/SIB/disp

### 0x0F — MOV r32, r/m32
- `REX` 变体 + `0x66` + `0x8B`(139) + 完整 ModRM/SIB/disp + imm 尾随路径

### 0x10 — MOV r/m8, r8
- op0 imm：`REX` 变体 + `0x88`(136) + modrm/SIB/disp
- 非 imm：`REX`（`>3`/`>7` 字节寄存器规则）+ `0x88` + modrm
- 备注：v13>3 触发 REX（AH..BH 语义）；modrm `(op1<<3|op0)|0xC0` 或 disp 形式。

### 0x11 — MOV r/m8, imm8（**opcode 字节待核**）
- op1 imm：s32 检查 → `REX` 变体 + `0x88`(136，疑应为 `0xC6 /0`) + modrm `|0x40`(imm8)/`|0x80`(imm32) + imm
- 非 imm：`REX` + `0x88` + modrm
- 备注：decompile 显示 136=0x88 与 imm 尾随矛盾，疑 F5 常量误读或应为 0xC6；汇编级核对。

### 0x12 — MOV r8, r/m8
- `REX`（`>3`/`>7` 规则）+ `0x8A`(138) + modrm/SIB/disp；op0 imm 特例另有 REX 变体

### 0x13 — MOV r8, r/m8（mem/imm 形式）
- op2 imm：s32 检查 + `REX` + `0x8A` + ModRM/SIB/disp + imm 尾随
- 非 imm：`REX` + `0x8A` + 完整 ModRM/SIB/disp；含 `(op0|op1)&0xF7==5`、`>3`/`>7` 分支

### 0x14 — ADD r/m64, imm / ADD rax, imm32
- op1 imm：s8 内 → `REX.W` + `0x83`(131) + `modrm=(0<<3|op0)|0xC0`(/0) + imm8
  - 超 s8 → `REX.W` + `0x81`(129) + 同 modrm + imm32
  - op0==rax(v9==0) → `REX.W` + `0x05` + imm32（累加器特例）
- 非 imm：`REX.W` + `0x05`?? —— decompile 显示 `add(1)`=0x01? 待核（应为 0x03/0x01 ADD r,r/m）

### 0x15 — SUB r/m64, imm / SUB rax, imm32
- 同 0x14 结构：`0x83`/`0x81` /5 + imm；rax → `0x2D`(45) + imm32
- 非 imm：`REX.W` + `0x2B`(43)? decompile 显示 `add(41)`=0x29 待核（应为 0x2B SUB r,r/m）

### 0x16 — IMUL（reg / mem / imm 三形态）
- 非 imm：`REX.W`(B/R/X 按位) + `0x0F 0xAF`(175) + `modrm=(op1<<3|op0)|0xC0` → `imul op1, op0`
- imm：`0x69`(105, imm32) 或 `0x6B`(107, imm8) + modrm `/r` + imm → `imul op1, op0, imm`

### 0x17 — DIV r/m64
- `REX.W`(仅 B 位 `v11|0x48`) + `0xF7` + `modrm=(0<<3|op0)|0xF0`(/6) → `div op0`
- 备注：只见 mod=3 形式，mem 形式待核。

### 0x18 — IDIV r/m64
- 同上，modrm `/7`（`op0|0xF8`）→ `idiv op0`

### 0x19 — NOT r/m64
- `REX.W` + `0xF7` + `modrm=op0|0xD0`(/2) → `not op0`

### 0x1A — NEG r/m64
- `REX.W` + `0xF7` + `modrm=op0|0xD8`(/3) → `neg op0`

### 0x1B — AND（reg / imm）
- 非 imm：`REX.W` + `0x21`(33) + `modrm=(op1<<3|op0)|0xC0` → `and op0, op1`
- imm：`0x83`/`0x81` /4 + imm8/32；rax → `0x25`(37) + imm32

### 0x1C — OR（reg / imm）
- 非 imm：`REX.W` + `0x09`(9) + modrm → `or op0, op1`
- imm：`0x83`/`0x81` /1；rax → `0x0D`(13) + imm32

### 0x1D — XOR（reg / imm）
- 非 imm：`REX.W` + `0x31`(49) + modrm → `xor op0, op1`
- imm：`0x83`/`0x81` /6；rax → `0x35`(53) + imm32

### 0x1E — ROL r/m64, imm8/1
- op1 imm：`v12≤0xFF` 检查；`v12==1` → `REX.W` + `0xD1`(209) + `modrm=op0|0xC0`(/0)；否则 `0xC1`(193) + modrm + imm8
- 非 imm：`REX.W` + `0xD3`(211) + `modrm=op0|0xC0`(/0) → `rol op0, cl`
- 备注：/0 = ROL（C1/D1/D3 grp2）。

### 0x1F — ROR r/m64
- 同 0x1E，modrm `/1`（`op0|0xC8`）→ `ror`

### 0x20 — SHL r/m64
- 同上，modrm `/4`（`op0|0xE0`）→ `shl`（/4=SHL/SAL）

### 0x21 — SHR r/m64
- 同上，modrm `/5`（`op0|0xE8`）→ `shr`

### 0x22 — SAR r/m64
- 非 imm：`REX.W` + `0xD3` + `modrm=op0|0xF8`(/7) → `sar op0, cl`
- imm：`0xC1`/`0xD1` /7 + imm8/1（`v12≤0xFF` 检查）

### 0x23 — CMP（多尺寸，按 op0.tag 分派）
- `op0.tag==3`（imm 形）：`0x3D`(61, rax) / `0x80`(128) / `0x81`(129) / `0x83`(131) + modrm `/7` + imm → `cmp rax/rm, imm`
- `op0.tag==1`（byte）：`REX?` + `0x38`(56) + modrm → `cmp r/m8, r8`
- `op0.tag==2`：`0x66`(102) + `0x39`(57) + modrm → `cmp r/m16, r16`
- `op0.tag==4`：`REX.W` + `0x39`(57) + modrm → `cmp r/m64, r64`
- 其他 tag → assert（`failedAssertImpl`）
- 备注：tag = 操作数尺寸/形式类（1=8bit,2=16bit,4=64bit?,3=imm）；非 imm reg 形另有 `0x3B`/`0x39` 路径待核。

### 0x24 — TEST（reg / imm）
- `op0.tag==1`：`REX?`(仅 >7) + `0x84`(132) + `modrm=(op1<<3|op0)|0xC0` → `test r/m8, r8`
- 否则：`REX.W` + `0x85`(133) + modrm → `test r/m64, r64`
- op1 imm：`REX.W` + `0xF7`(247) + `modrm=op0|0xC0`(/0) + imm32 → `test r/m64, imm32`；op0==rax → `0xA9`(169) + imm32

### 0x25 — SETE r/m8
- `REX?` + `0x0F` + `0x94`(148) + `modrm=(op1<<3|op0)|0xC0` → `sete op0`（reg 字段应为 /0，op1 角色待核）

### 0x26 — SETNE r/m8
- 同上，`0x95`(149) → `setne`

### 0x27 — SETcc（第二字节 0x9C）
- `REX?` + `0x0F` + `156`=0x9C + modrm → `0F 9C` = SETL（signed less）
- 备注：10 个 case 覆盖 setcc 子集，映射见汇总表。

### 0x28 — SETcc（0x9E）
- `0x0F` + `158`=0x9E → SETLE

### 0x29 — SETcc（0x9F）
- `0x0F` + `159`=0x9F → SETG

### 0x2A — SETcc（0x9D）
- `0x0F` + `157`=0x9D → SETGE

### 0x2B — SETcc（0x97）
- `0x0F` + `151`=0x97 → SETA（above, CF=0&ZF=0）

### 0x2C — SETcc（0x93）
- `0x0F` + `147`=0x93 → SETAE（CF=0）

### 0x2D — SETcc（0x92）
- `0x0F` + `146`=0x92 → SETB/SETC（CF=1）

### 0x2E — SETcc（0x96）
- `0x0F` + `150`=0x96 → SETBE（CF=1|ZF=1）

### 0x2F — JMP（direct / indirect）
- op0 imm：`REX?`(v9>7→0x41) + `0xE9`(233) + imm32(op0.val−4) → `jmp rel32`
- 非 imm：`REX?` + `0xFF`(255) + `modrm=op0|0xE0`(/4) → `jmp r/m64`

### 0x30 — JE/JZ rel32（**待核**）
- op1 imm s32 检查 → `REX.W` + `0x0F` + `0x84`(132) + imm32(op0.val−4) → `jz rel32`
- 非 imm 路径未见（可能 return 0 或死代码）

### 0x31 — JNE rel32（**待核**）
- 同上，`0x85`(133) → `jnz rel32`

### 0x32 — JE/JZ 或 JMP 变体（**待核**）
- op0 imm → LABEL_159：`0x0F 0x84` + rel32（同 0x30）
- 非 imm → `0xFF` + `modrm=op0|0xE0`(/4)（同 0x2F indirect jmp）
- 备注：可能是 "jcc rel32 但允许间接" 的合并形态，或 case 编号与 cc 的映射待 `x8664_intrinsic` 表确认。

### 0x33 — JNE 或 JMP 变体（**待核**）
- op0 imm → LABEL_162：`0x0F 0x85` + rel32（同 0x31）
- 非 imm → `0xFF` + `modrm=op0|0xE0`（/4）

### 0x34 — SYSCALL
- `REX.W` + `0x0F` + `0x05`(5) → `syscall`

### 0x35 — INT imm8
- `REX.W` + `0xCD`(205) + imm8(op0.val 低字节) → `int N`（如 `int 0x80`）

### 0x36 — CMOVZ r64, r/m64
- `REX{0x48,0x49,0x4C,0x4D}` + `0x0F` + `0x44`(68) + `modrm=(op1<<3|op0)|0xC0` → `cmovz`

### 0x37 — CMOVNZ
- 同上，`0x45`(69) → `cmovnz`

### 0x38 — CMOVA
- 同上，`0x47`(71) → `cmova`

### 0x39 — CMOVAE
- 同上，`0x43`(67) → `cmovae`

### 0x3A — CMOVG
- 同上，`0x4F`(79) → `cmovg`

### 0x3B — CMOVGE
- 同上，`0x4D`(77) → `cmovge`

### 0x3C — CMOVcc（第二字节 0x44，**与 0x36 重复待核**）
- 同上结构，`add(68)`=0x44 → 疑为 CMOVB(0x42) 或 CMOVZ 变体；decompile 常量复用，待核。

### 0x3D — CQO
- `REX.W`(0x48 固定) + `0x99`(153) → `cqo`（REX.W+99；无 REX 时为 cdq）

### 0x3E — LEA r64, [rip+disp32]
- op1 imm：`v12+2147483641` 范围检查（≈s32+7）→ `REX{0x48,0x4C}` + `0x8D`(141) + `modrm=(op0<<3|5)|mod0`(rm=5=RIP-rel) + disp32(op1.val−7) → `lea op0, [rip+disp]`
- 非 imm：`REX` + `0x8D` + modrm/SIB/disp（常规 LEA）

### 0x3F — RDTSC
- `REX.W` + `0x0F` + `0x31`(49) → `rdtsc`（rdtscp 应为 0x01 后缀，未见）

### 0x40 — CALL r/m64
- `REX?`(v9>7→0x41) + `0xFF` + `modrm=op0|0xD0`(/2) → `call r/m64`

### 0x41 — CALL rel32
- `REX?` + `0xE8`(232) + imm32(op0.val−4) → `call rel32`

### 0x42 — PUSH r64
- op0.val>7 → `REX.B`(0x41) + `0x50|op0.low3`；否则 `0x50|op0.val` → `push op0`
- 备注：无独立 opcode 字节，`0x50+rd` 单字节编码。

### 0x43 — POP r64
- 同上，`0x58|reg` → `pop op0`

### 0x44 — RET
- `0xC3`(195) → `ret`

### 0x45 — REP MOVSB
- `0xF3`(243) + `0xA4`(164) → `rep movsb`

### 0x46 — REP STOSB
- `0xF3` + `0xAA`(170) → `rep stosb`

### 0x47 — CLD
- `0xFC`(252) → `cld`

### 0x48 — STD
- `0xFD`(253) → `std`

### 0x49 — BSF r64, r/m64
- `REX{0x48,0x49,0x4C,0x4D}` + `0x0F` + `0xBC`(188) + `modrm=(op1<<3|op0)|0xC0` → `bsf op1, op0`

### 0x4A — BSR r64, r/m64（**待核**）
- 经共享 label 进入：`REX{0x48,0x49,0x4C,0x4D}` + `0x0F` + `0xBD`(189) + modrm
- 跳过 0x4B 的 `0xF3` 前缀 → 无 F3 = `bsr`（F3 0F BD = LZCNT/rep-bsr 语义）

### 0x4B — LZCNT / F3+BSR（**待核**）
- `0xF3`(243) + `REX` 变体 + `0x0F` + `0xBD`(189) + `modrm=(op1<<3|op0)|0xC0`
- F3 0F BD = LZCNT（AMD）/ rep-bsr；对应 TZCNT 应为 F3 0F BC（未见独立 case，待核）

## 汇总表（case → 指令，置信度）

| case | 指令 | 置信度 |
|---|---|---|
| 0x00 | mov r64, r/m64 / mov r64, imm | 高 |
| 0x01 | movzx/movsx/movsxd? | 低（缺第二 opcode 字节） |
| 0x02 | movzx r32, r/m8 | 高 |
| 0x03 | movzx r32, m8（mem 形式） | 中 |
| 0x04 | movzx r32, r/m16 | 高 |
| 0x05–0x0F | mov r64/r32 族（89/8B/66 前缀，load/store/acc 变体） | 中（逐 case 方向待核） |
| 0x10–0x13 | mov r/m8, r8 / mov r8, r/m8（88/8A） | 高 |
| 0x11 | mov r/m8, imm8（opcode 疑 C6） | 中 |
| 0x14/0x15 | add / sub r/m64, imm（含 rax 特例） | 高 |
| 0x16 | imul（0F AF / 69 / 6B） | 高 |
| 0x17/0x18 | div / idiv | 高 |
| 0x19/0x1A | not / neg | 高 |
| 0x1B/0x1C/0x1D | and / or / xor（21/09/31 + 83/81 imm + rax 特例） | 高 |
| 0x1E–0x22 | rol/ror/shl/shr/sar（C1/D1/D3 /0–/7） | 高 |
| 0x23 | cmp（按 op0.tag 分派 38/66 39/39/3D+80/81/83） | 中高 |
| 0x24 | test（84/85/F7 /0/A9） | 高 |
| 0x25–0x2E | setcc 子集：sete/setne/setl/setle/setg/setge/seta/setae/setb/setbe | 高 |
| 0x2F | jmp（E9 rel32 / FF /4） | 高 |
| 0x30/0x31 | jz / jnz rel32（0F 84/85） | 中 |
| 0x32/0x33 | jcc 或 jmp 变体（待核） | 低 |
| 0x34 | syscall | 高 |
| 0x35 | int imm8 | 高 |
| 0x36–0x3C | cmovcc 子集（0F 44/45/47/43/4F/4D/44?） | 中 |
| 0x3D | cqo | 高 |
| 0x3E | lea r64, [rip+disp32] / lea 常规 | 高 |
| 0x3F | rdtsc | 高 |
| 0x40/0x41 | call r/m64 / call rel32 | 高 |
| 0x42/0x43 | push / pop r64 | 高 |
| 0x44 | ret | 高 |
| 0x45/0x46 | rep movsb / rep stosb | 高 |
| 0x47/0x48 | cld / std | 高 |
| 0x49/0x4A/0x4B | bsf / bsr / lzcnt(F3 0F BD) | 中高 |

## `x8664_intrinsic` @ `0x2FDD60EB0` —— intrinsic-ID → 后端记录序列

`bool x8664_intrinsic(out_seq, i8 intrinsic_id, a3, a4, a5, a6)`：switch(intrinsic_id) 0–99。
每个 case 通过 `add__OOZtypes_u34481(&seq, &record32)` 追加指令记录，
`add_expression__OOZtypes_u8086` 构造 label/expr 操作数，`add_instruction__OOZtypes_u34472`
追加伪指令（prologue/epilogue 用）。

### 记录 32B 布局（`add_instruction__u34472` @ `0x2FDD60D60` 确认）

`add_instruction(out_seq, i16 opcode_case, const __m128i *ops, _DWORD *attr)`：
栈上拼 32B 记录后 `add__u34481` 追加：

| 偏移 | 类型 | 内容 |
|---|---|---|
| +0 | u8 | kind（恒 1=指令） |
| +8 | i16 | **opcode_case**（emit→assemble 的 a2；0xFFFE/-2=哨兵数据） |
| +12 | 16B | **4×u32 操作数槽**（intrinsic 的 a3/a4/a5/a6 参数即操作数表索引） |
| +28 | u32 | **4×u8 operand attr**（模式码 0–3，`get_operand_values` 的 a2 输入） |

**mov 恒等消除**：`opcode==0 && ops.u32[0]==ops.u32[1]` → 不发射（`mov x,x` elide）；
非零 opcode 无条件发射。`x8664_intrinsic` 内的 `eqeq__u1751` 预检查的是操作数**值对**，
此处查的是记录里的操作数 **ID 对**，两层消除。

kind 取值：1=指令记录（本函数）；20=expr 构造参数（`LOBYTE=20`+`WORD5`=子类型）；
65534=0xFFFE 哨兵（emit 跳过，kind7=尾部数据追加）。

### intrinsic case → WORD4 序列（已确认映射）

| intrinsic | 发射的 WORD4(case) 序列 | 推测语义 |
|---|---|---|
| 0 | 0 | mov |
| 1–4 | 35(CMP)+0+37(SETE) | `==`（4 种操作数形态） |
| 5–8 | 35+0+38(SETNE) | `!=` |
| 9 | 0, expr, 36(TEST), 54(CMOVZ) | 选择/条件传送 |
| 10 | 47(JMP) | 无条件跳转 |
| 11 | 36(TEST)+50(0x32) | 条件跳转（jz 系） |
| 12 | 36(TEST)+51(0x33) | 条件跳转（jnz 系） |
| 13 | kind 检查 → 64(CALL r/m) 或 65(CALL rel) | call（`_bittest64(0x100040, kind)` 二选一） |
| 14 | 68(RET) | ret |
| 15/16 | 3/4（movzx m8/m16） | 字节/字扩展 |
| 17/18 | 8（mov，attr 1/0） | mov 变体 |
| 19–22 | 17/13/10/6（mov imm 形态） | mov 立即数 |
| 23–25 | 20/21/22（ADD/SUB/IMUL imm） | 算术立即数 |
| 26–29 | expr+36+60+23(DIV)/24(IDIV)+61(CQO)+expr+-2 | **div/mod 四种**（26/28 vs 27/29 常数 -1 vs 0x7FFF.. 区分符号性） |
| 30 | 31(ROR) | ror |
| 32/34/36/37 | 30(ROL)/32(SHL)/33(SHR)/34(SAR)（attr 0x300） | 移位族 |
| 38–41 | 25(NOT)/28(OR)/27(AND)/29(XOR) | 逻辑 reg 形态 |
| 42–44 | — | assert 未实现 |
| 45–48 | 46(SETBE) | 无符号 ≤ 系（4 形态） |
| 49–52 | 40(SETLE) | 有符号 ≤ 系 |
| 53–56 | 44(SETAE) | 无符号 ≥ 系 |
| 57–60 | 42(SETGE) | 有符号 ≥ 系 |
| 61–64 | 45(SETB) | 无符号 < 系 |
| 65–68 | 39(SETL) | 有符号 < 系 |
| 69–72 | 43(SETA) | 无符号 > 系 |
| 73–76 | 41(SETG) | 有符号 > 系 |
| 77 | 26(NEG) | neg |
| 78–81 | 35(CMP)+56(CMOVcc 0x38) | 无符号比较选择 |
| 82–85 | 35+58(CMOVcc 0x3A) | 有符号比较选择 |
| 86–89 | 35+56 | cmova 组（attr 变体） |
| 90–93 | 35+58 | cmovg 组 |
| 94 | 74(BSR)+26(NEG)+expr+20(ADD)+36+60+expr | 位扫描复杂序列（clz/ctz?） |
| 95 | 73(BSF)+36+expr+60 | bsf 序列 |
| 96 | 62(LEA) | lea |
| 97 | 52(SYSCALL) | syscall |
| 98 | push×5(66)+mov(0)+sub(21)+and(27)+pop(67)×N+ret(68)+0xFFFE 数据 | **函数 prologue**（r11–r15 保存） |
| 99 | expr+67(POP)×11+68(RET)+0xFFFE 数据 | **函数 epilogue** |

- `get_register__OOZtypes_u34449(n)` = 按索引取寄存器操作数（0–15，x86 编码序）。
- `eqeq__OOZtypes_u1751(a,b)` = 判断两个操作数槽是否相等（"mov x,x" 恒等优化跳过）。
- WORD4=65534 与 -2 同为 0xFFFE 哨兵（emit 跳过，kind7=尾部数据追加）。

## 未决问题

1. **operand_values 元素精确布局**：tag/value 偏移（32B 元素内 +24/+32）需按 `get_operand_values` 的 add 元素大小对齐；tag 枚举全集（已见 1,2,3,4,6,7,8）待从 `get_operand_values`/`kind__u7381` 对照。
2. **case 0x01**：0x0F 后第二 opcode 字节来源不明。
3. **case 0x11**：imm 路径 opcode 应为 0xC6 而非 0x88？需汇编级核对。
4. **case 0x30–0x33**：jcc 覆盖面极少（仅 jz/jnz?），其余 cc 可能由 setcc+test 组合或未实现；0x32/0x33 语义待 `x8664_intrinsic` 表确认。
5. **case 0x05–0x0F**：MOV 各 case 的操作数方向（load vs store、acc 特例）需逐一对照 decompile 分支核对。
6. **cmovcc 缺失项**：cmovb/cmovbe/cmovl/cmovle/cmovs/cmovns/cmovp/cmovnp/cmovno/cmovnp 未见独立 case（0x3C 疑似其中之一，待核）。
7. **setcc 缺失项**：seto/setno/sets/setns/setp/setnp 未见。
8. **mem 操作数模型**：op2（第三操作数）作为内存描述的编码规则（base/index/scale/disp 分量如何塞进 operand_values）需从 `get_operand_values` kind 分派 + `current_target+88..176` 表结构对照。
9. **opcode_case ↔ 助记符映射**：需 `x8664_intrinsic` @ `0x2FDD60EB0` 的 WORD4 表来确认每个 case 对应的 Simplex 指令。


