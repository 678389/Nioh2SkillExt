; ============================================================================
;  test_hook.asm  --  离线测试用的「假原生块」+ 一个诊断桩，用来在**没有游戏**的
;                     情况下验证 MinHook trampoline + label_stub.asm 这条链路。
;
;  合成标签块的三个约束：
;    ① 入口第一条指令是 RIP 相对寻址 —— 逼 MinHook 做重定位
;    ② 只吃 edx（行 id），其它 volatile 寄存器（此处 rcx / r8 当哨兵）必须原样保留，
;       因为 trampoline 跑完还要回到块中间继续用它们
;    ③ 在 rax 中放入结果后用 ret 返回
; ============================================================================

    .code

EXTERN g_sentinel_rcx:QWORD
EXTERN g_sentinel_r8:QWORD
EXTERN g_corrupt:QWORD
EXTERN g_nativeHits:QWORD
EXTERN g_nativeLabel:WORD          ; C 侧 WCHAR g_nativeLabel[16]
EXTERN g_origLabel2:QWORD

PUBLIC FakeNativeBlock

FakeNativeBlock PROC
    cmp     rcx, qword ptr [g_sentinel_rcx]     ; 7 字节 RIP 相对 —— 会被偷走并重定位
    jne     corrupt
    cmp     r8, qword ptr [g_sentinel_r8]
    jne     corrupt
    inc     qword ptr [g_nativeHits]
    cmp     edx, 1234h
    jne     other
    lea     rax, g_nativeLabel
    ret
other:
    xor     eax, eax
    ret
corrupt:
    mov     qword ptr [g_corrupt], 1
    xor     eax, eax
    ret
FakeNativeBlock ENDP

; ---------------------------------------------------------------------------
;  诊断桩：只做「保存 -> 恢复 -> jmp trampoline」，不调 probe。
;  用来把「栈操作 + 回跳」与「probe 调用」两件事分开定位。
; ---------------------------------------------------------------------------
PUBLIC FakeDetour_NoCall

FakeDetour_NoCall PROC
    push    rax
    push    rcx
    push    rdx
    push    r8
    push    r9
    push    r10
    push    r11
    pushfq
    popfq
    pop     r11
    pop     r10
    pop     r9
    pop     r8
    pop     rdx
    pop     rcx
    pop     rax
    jmp     qword ptr [g_origLabel2]
FakeDetour_NoCall ENDP
; ---------------------------------------------------------------------------
;  假「jcc 开头」块：合成分支（jcc rel8 落在 head 内），
;  用来证明 MinHook 能把 jcc rel8 重定位进 trampoline（这条路径原桩没覆盖）。
;  契约：ecx != 0 -> 返回 0xFFFFFFFC 且不写 out；ecx == 0 -> *out = 0，返回 0
; ---------------------------------------------------------------------------
EXTERN g_jccOut:QWORD

PUBLIC FakeJccBlock

FakeJccBlock PROC
    test    ecx, ecx                    ; 2 字节
    jne     short jfail                 ; 2 字节（rel8，合计 4 < 5 => 会被复制进 head）
    mov     rax, qword ptr [g_jccOut]   ; 7 字节 RIP 相对
    mov     qword ptr [rax], 0
    xor     eax, eax
    jmp     short jdone
jfail:
    mov     eax, 0FFFFFFFCh
jdone:
    ret
FakeJccBlock ENDP

END