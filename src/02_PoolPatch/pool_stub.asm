; PoolBlobBase 保存三个内核地址和六个出口地址。
; 先保存武器与段位上下文，再调用对应的键判定内核。
    .code

PUBLIC PoolBlobBase, PoolBlobEnd
PUBLIC PoolStub0, PoolStub1, PoolStub2
PUBLIC PoolSlotK0, PoolSlotK1, PoolSlotK2, PoolSlotA0, PoolSlotR0
PUBLIC PoolSlotA1, PoolSlotR1, PoolSlotA2, PoolSlotR2
PUBLIC Nioh2Pool_KernelScoped, Nioh2Pool_KernelPlain, Nioh2Pool_KernelEntry
PUBLIC Nioh2Pool_KernelEntryTest

EXTERN Nioh2Inp_HandlerCScoped:PROC      ; 4 参内核（handler.c）
EXTERN Nioh2Inp_HandlerC:PROC            ; 2 参内核（= v1 逐值行为）

SAVE MACRO
    push    rax
    push    rcx
    push    rdx
    push    r8
    push    r9
    pushfq
    sub     rsp, 20h            ; call 的影子空间（先 push 后 sub，别写反）
ENDM

RESTORE MACRO
    mov     r10d, eax           ; 判决（r10 宿主不持有活值）
    add     rsp, 20h
    popfq
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx                 ; ★ site2 出口要用 rcx = 行指针
    pop     rax
    test    r10d, r10d          ; 最后一条改 flags 的指令
ENDM

ALIGN 8
PoolBlobBase LABEL BYTE
PoolSlotK0   DQ 0        ; site0 内核入口（scope 档 = Scoped，list/off 档 = Plain）
PoolSlotK1   DQ 0        ; site1 内核入口（同上）
PoolSlotK2   DQ 0        ; scope uses all three scoped kernels.
PoolSlotA0   DQ 0        ; game_base + 0xEA8DD1   (site0 accept)
PoolSlotR0   DQ 0        ; game_base + 0xEA8ED4   (site0 reject)
PoolSlotA1   DQ 0        ; game_base + 0x10203E4  (site1 accept)
PoolSlotR1   DQ 0        ; game_base + 0x102044D  (site1 reject)
PoolSlotA2   DQ 0        ; game_base + 0x1030BDC  (site2 accept)
PoolSlotR2   DQ 0        ; game_base + 0x1030BEC  (site2 reject)

; NI28 - included between the original pool slots and PoolBlobEnd.
; Use the real weapon and stance in the unchanged NI27 kernels. Never change
; arguments before the kernel, or COMMON/SECRET logic and scoped masks drift.
EXTENSION MACRO keyreg, weaponreg, stancereg, legacy
    mov     r10d, keyreg
    and     r10d, -2
    cmp     r10d, 10
    jne     legacy
    cmp     weaponreg, 10
    ja      legacy
    mov     r10d, stancereg
    sub     r10d, 2
    cmp     r10d, 2
    ja      legacy
ENDM

PoolStub0 PROC
    SAVE
    mov     r8d, dword ptr [rcx+4A60h]
    mov     r9d, r15d
    lea     rcx, [rbx+r13+8]
    mov     edx, edi
    call    qword ptr [PoolSlotK0]
    RESTORE
    jz      reject0
    EXTENSION edi, dword ptr [rcx+4A60h], r15d, native0
    ; EA8E46 replaces EDI, [rsp+20h] and EAX. EDX=0 seeds both
    ; counters in the learned replacement scan at EA8E59.
    xor     edx, edx
    mov     r10, qword ptr [PoolSlotA0]
    add     r10, 075h             ; EA8DD1 + 75h = EA8E46
    jmp     r10
native0:
    jmp     qword ptr [PoolSlotA0]
reject0:
    jmp     qword ptr [PoolSlotR0]
PoolStub0 ENDP

PoolStub1 PROC
    SAVE
    mov     r8d, r12d
    mov     r9d, esi
    lea     rcx, [rdi+8]
    mov     edx, r15d
    call    qword ptr [PoolSlotK1]
    RESTORE
    jz      next1
    EXTENSION r15d, r12d, esi, native1
    inc     ebx                  ; 102044B, then loop at 102044D
next1:
    jmp     qword ptr [PoolSlotR1]
native1:
    jmp     qword ptr [PoolSlotA1]
PoolStub1 ENDP

; Enter after weapon at 1030B95, before stance can prematurely discard a
; whitelisted row. Both original and virtual paths still call the same
; key filter and continue at 1030BDC to ask whether the skill was learned.
PoolStub2 PROC
    EXTENSION r14d, r13d, esi, original2
    jmp     filter2
original2:
    test    esi, esi
    jz      common2
    cmp     esi, 1
    je      secret2
    cmp     esi, 4
    ja      filter2             ; original BAD -> BCE with ZF=0
    mov     r10d, esi
    cmp     byte ptr [rcx+r10+6Eh], 0
    je      reject2
    jmp     filter2
secret2:
    cmp     byte ptr [rcx+98h], 0
    je      reject2
    jmp     filter2
common2:
    cmp     word ptr [rcx+70h], 0
    jne     filter2
    cmp     byte ptr [rcx+72h], 0
    je      reject2
filter2:
    SAVE
    mov     r8d, r13d
    mov     r9d, esi
    add     rcx, 8
    mov     edx, r14d
    call    qword ptr [PoolSlotK2]
    RESTORE
    jz      reject2
    jmp     qword ptr [PoolSlotA2]
reject2:
    jmp     qword ptr [PoolSlotR2]
PoolStub2 ENDP

ALIGN 8
PoolBlobEnd LABEL BYTE

; ===========================================================================
;  以下**不在 blob 内**（随 asi 的 .text 一起加载）
; ===========================================================================

;  Nioh2Pool_KernelScoped —— scope 档：转 4 参内核
;   入：rcx = 行+8, edx = key, r8d = weapon, r9d = stance；出：eax ∈ {0,1}
Nioh2Pool_KernelScoped PROC
    push    rbp
    mov     rbp, rsp
    and     rsp, -16
    sub     rsp, 20h
    call    Nioh2Inp_HandlerCScoped
    cmp     al, 1
    sete    al
    movzx   eax, al
    mov     rsp, rbp
    pop     rbp
    ret
Nioh2Pool_KernelScoped ENDP

;  Nioh2Pool_KernelPlain —— off/list 档：**丢弃** r8/r9，转 2 参内核（= v1 逐值行为）
Nioh2Pool_KernelPlain PROC
    push    rbp
    mov     rbp, rsp
    and     rsp, -16
    sub     rsp, 20h
    call    Nioh2Inp_HandlerC
    cmp     al, 1
    sete    al
    movzx   eax, al
    mov     rsp, rbp
    pop     rbp
    ret
Nioh2Pool_KernelPlain ENDP

;  兼容别名（v1 自检/脚本引用过这个名字）
Nioh2Pool_KernelEntry EQU Nioh2Pool_KernelPlain

;  Nioh2Pool_KernelEntryTest —— 自检入口：内核由 g_poolTestKernel 决定
Nioh2Pool_KernelEntryTest PROC
    push    rbp
    mov     rbp, rsp
    and     rsp, -16
    sub     rsp, 20h
    call    qword ptr [g_poolTestKernel]
    cmp     al, 1
    sete    al
    movzx   eax, al
    mov     rsp, rbp
    pop     rbp
    ret
Nioh2Pool_KernelEntryTest ENDP

; ---------------------------------------------------------------------------
;  自检用数据槽（不是 blob 的一部分）
; ---------------------------------------------------------------------------
_DATA SEGMENT
PUBLIC g_poolTestKernel
g_poolTestKernel DQ 0
_DATA ENDS

    END
