; ============================================================================
;  label_stub.asm  --  #A2「标签块」detour 的汇编桩（x64 / MASM）  [v2]
;
;  v2 改动（起因：.pdata 证明 0x4548CC 只是 0x454620 函数的 +0x2AC，块头两条指令是
;  `mov [rdi+0x78],esi` / `mov [rdi+0x80],esi`，所以「被传进去的值」是 **esi**，
;  不是 edx —— 上一轮日志里的 0x20007D0 很可能读错了寄存器）：
;    · 除了 edx，还要把 rsi / rdi / rcx / r8 / r9 / rax 和「进入时的 [rsp]」抄出来
;    · 因此必须额外保存 rsi/rdi（原桩没存，观察会破坏调用者）
;
;  C 侧约定：填 g_labelCtx[0..8] 后 call MenuLabelProbe2()；
;    返回非 0  -> rax = 我们的 UTF-16 标签，直接 ret（只在配置 takeover 1 时发生）
;    返回 0    -> 原样恢复全部寄存器，jmp [g_origLabel]（MinHook 的 trampoline）
;
;  ⚠ 两个曾经踩过的坑（都被 test_hook.exe 抓出来了，别改回去）：
;    ① 保存区基址必须存在 **nonvolatile** 寄存器（这里用 rbx）里 —— 一开始用了 r10，
;       而 r10 是 caller-saved，被调的 C 函数把它冲了之后 `mov rsp, r10` 直接把栈掀了。
;    ② 给 call 预留的 0x20 影子空间必须落在保存区**下方**，而且要先退后对齐；
;       先 `and rsp,-16` 再 `sub 0x20` 会压到保存区上，把刚存进去的寄存器冲掉。
; ============================================================================

    .code

EXTERN MenuLabelProbe2:PROC
EXTERN MenuLabelPre:PROC
EXTERN MenuLabelPost:PROC
EXTERN g_nativeRet:QWORD
EXTERN g_origLabel:QWORD          ; Nioh2Menu.c 里定义，MinHook 给的 trampoline
EXTERN g_labelCtx:QWORD           ; Nioh2Menu.c 里的 unsigned long long g_labelCtx[10]

PUBLIC Nioh2Menu_LabelDetour

; 栈上保存区布局（rbx = 进入后的 rsp）：
;   +00 flags   +08 r11   +10 r10   +18 r9   +20 r8   +28 rdi   +30 rsi
;   +38 rdx     +40 rcx   +48 rax   +50 rbx   +58 进入时的 [rsp]
Nioh2Menu_LabelDetour PROC
    push    rbx                   ; rbx 是 nonvolatile，先替调用者存好（必须第一个 push）
    push    rax
    push    rcx
    push    rdx
    push    rsi
    push    rdi
    push    r8
    push    r9
    push    r10
    push    r11
    pushfq                        ; 共 11 * 8 = 0x58 字节

    mov     rbx, rsp              ; 保存区基址放进 nonvolatile 的 rbx

    ; ---- 把进入时的寄存器抄进 g_labelCtx（只读观察用）----
    mov     rax, qword ptr [rbx + 50h]
    mov     qword ptr [g_labelCtx + 08h], rax      ; 原始 rbx
    mov     rax, qword ptr [rbx + 48h]
    mov     qword ptr [g_labelCtx + 00h], rax      ; rax
    mov     rax, qword ptr [rbx + 40h]
    mov     qword ptr [g_labelCtx + 10h], rax      ; rcx
    mov     rax, qword ptr [rbx + 38h]
    mov     qword ptr [g_labelCtx + 18h], rax      ; rdx  (行 id 假设)
    mov     rax, qword ptr [rbx + 30h]
    mov     qword ptr [g_labelCtx + 20h], rax      ; rsi  (块头真正用的值)
    mov     rax, qword ptr [rbx + 28h]
    mov     qword ptr [g_labelCtx + 28h], rax      ; rdi  (对象指针)
    mov     rax, qword ptr [rbx + 20h]
    mov     qword ptr [g_labelCtx + 30h], rax      ; r8
    mov     rax, qword ptr [rbx + 18h]
    mov     qword ptr [g_labelCtx + 38h], rax      ; r9
    mov     rax, qword ptr [rbx + 58h]
    mov     qword ptr [g_labelCtx + 40h], rax      ; 进入时的 [rsp]（调用者栈顶）

    ; ---- 可选：先跑一遍原块，把「原生返回串」取回来（只为 dump，看图标怎么编码）----
    lea     rsp, [rbx - 38h]
    and     rsp, -16
    call    MenuLabelPre
    mov     rsp, rbx
    test    eax, eax
    je      no_pre

    mov     rax, qword ptr [rbx + 48h]      ; 恢复进入时的 rax
    lea     rsp, [rbx - 48h]
    and     rsp, -16
    push    qword ptr [rbx + 58h]           ; 伪造「进入时的栈顶」，让原块读栈参数时看到旧值
    sub     rsp, 8                          ; 再对齐到 call 前 16
    call    qword ptr [g_origLabel]         ; 执行原块（它会 ret 回这里）
    add     rsp, 10h
    mov     qword ptr [g_nativeRet], rax
    mov     rsp, rbx

    ; 原块可能破坏 caller-saved 寄存器，全部从保存区恢复后再叫 C
    mov     rax, qword ptr [rbx + 48h]
    mov     rcx, qword ptr [rbx + 40h]
    mov     rdx, qword ptr [rbx + 38h]
    mov     rsi, qword ptr [rbx + 30h]
    mov     rdi, qword ptr [rbx + 28h]
    mov     r8,  qword ptr [rbx + 20h]
    mov     r9,  qword ptr [rbx + 18h]
    mov     r10, qword ptr [rbx + 10h]
    mov     r11, qword ptr [rbx + 08h]
    lea     rsp, [rbx - 28h]
    and     rsp, -16
    call    MenuLabelPost
    mov     rsp, rbx

no_pre:
    lea     rsp, [rbx - 28h]      ; 先退到保存区下方，再对齐
    and     rsp, -16              ; 进入时的 16 字节对齐未知
    call    MenuLabelProbe2
    mov     rsp, rbx              ; 恢复保存区

    test    rax, rax
    jne     our_label

    popfq
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdi
    pop     rsi
    pop     rdx
    pop     rcx
    pop     rax
    pop     rbx
    jmp     qword ptr [g_origLabel]

our_label:
    add     rsp, 50h              ; 跳过 flags + 9 个通用寄存器（0x50），剩下还没 pop 的 rbx
    pop     rbx                   ; 把调用者的 rbx 还回去（nonvolatile 必须还原）
    ret

Nioh2Menu_LabelDetour ENDP

END
