; K1 stack-local predicate and frame tests.
OPTION CASEMAP:NONE

EXTERN hook1_decide:PROC
EXTERN ni_after:PROC
EXTERN g_hook1_orig:QWORD

K1_FRAME        EQU 098h
K1_OFF_DEAD     EQU 000h
K1_OFF_SHADOW   EQU 020h
K1_OFF_COPY     EQU 040h
K1_OFF_SELF     EQU 080h
K1_OFF_REC      EQU 088h

K1_P_FLAGS      EQU 020h
K1_P_OUTCOPY    EQU 028h
K1_P_RETPTR     EQU 030h

SENT_DEAD       EQU 0A5A5A5A5A5A5A5A5h
SENT_COPY       EQU 05A5A5A5A5A5A5A5Ah

.code

Hook1Detour PROC
    sub     rsp, K1_FRAME
    mov     qword ptr [rsp+K1_OFF_SELF], rcx
    mov     qword ptr [rsp+K1_OFF_REC],  rdx

    lea     r8, [rsp+K1_OFF_COPY]          ; 第 3 参：64 B 副本缓冲
    call    hook1_decide                   ; -> rax = 要交给原函数的记录指针

    mov     rdx, rax                       ; 记录指针 = decide 的结论
    mov     rcx, qword ptr [rsp+K1_OFF_SELF]

    mov     rax, qword ptr [g_hook1_orig]  ; trampoline（7 B 原字节 + jmp 回 site+7）
    test    rax, rax
    je      k1_no_orig
    lea     r9, [rsp+K1_OFF_COPY]
    cmp     rdx, r9
    je      ni_copied
    call    rax
    jmp     ni_return
ni_copied:
    call    rax
    mov     rdx, rax
    lea     rcx, [rsp+K1_OFF_COPY]
    call    ni_after
ni_return:
    add     rsp, K1_FRAME
    ret

k1_no_orig:
    xor     eax, eax                       ; 未装配：绝不假装成功
    add     rsp, K1_FRAME
    ret
Hook1Detour ENDP

hook1_test_tramp PROC
    mov     rax, rsp
    mov     qword ptr [rax+8], rbx
    mov     qword ptr [rax+010h], rsi
    mov     eax, 02A2Ah
    ret
hook1_test_tramp ENDP

hook1_frame_layout PROC
    mov     dword ptr [rcx+00h], K1_FRAME
    mov     dword ptr [rcx+04h], K1_OFF_DEAD
    mov     dword ptr [rcx+08h], K1_OFF_SHADOW
    mov     dword ptr [rcx+0Ch], K1_OFF_COPY
    mov     dword ptr [rcx+10h], K1_OFF_SELF
    mov     dword ptr [rcx+14h], K1_OFF_REC
    ret
hook1_frame_layout ENDP

hook1_frame_probe PROC
    sub     rsp, K1_FRAME
    mov     qword ptr [rsp+K1_OFF_SELF], rcx
    mov     qword ptr [rsp+K1_OFF_REC],  rdx
    mov     qword ptr [rsp+K1_P_FLAGS],  r8
    mov     qword ptr [rsp+K1_P_OUTCOPY], r9

    lea     r8, [rsp+K1_OFF_COPY]
    mov     rcx, qword ptr [rsp+K1_OFF_SELF]
    mov     rdx, qword ptr [rsp+K1_OFF_REC]
    call    hook1_decide
    mov     qword ptr [rsp+K1_P_RETPTR], rax

    mov     r10, qword ptr [rsp+K1_P_OUTCOPY]
    mov     rax, qword ptr [rsp+K1_OFF_COPY+000h]
    mov     qword ptr [r10+000h], rax
    mov     rax, qword ptr [rsp+K1_OFF_COPY+008h]
    mov     qword ptr [r10+008h], rax
    mov     rax, qword ptr [rsp+K1_OFF_COPY+010h]
    mov     qword ptr [r10+010h], rax
    mov     rax, qword ptr [rsp+K1_OFF_COPY+018h]
    mov     qword ptr [r10+018h], rax
    mov     rax, qword ptr [rsp+K1_OFF_COPY+020h]
    mov     qword ptr [r10+020h], rax
    mov     rax, qword ptr [rsp+K1_OFF_COPY+028h]
    mov     qword ptr [r10+028h], rax
    mov     rax, qword ptr [rsp+K1_OFF_COPY+030h]
    mov     qword ptr [r10+030h], rax
    mov     rax, qword ptr [rsp+K1_OFF_COPY+038h]
    mov     qword ptr [r10+038h], rax

    mov     rax, SENT_DEAD
    mov     qword ptr [rsp+000h], rax
    mov     qword ptr [rsp+008h], rax
    mov     qword ptr [rsp+010h], rax
    mov     qword ptr [rsp+018h], rax

    call    hook1_test_tramp

    mov     r10, qword ptr [rsp+K1_P_FLAGS]
    mov     rax, qword ptr [rsp+000h]
    mov     qword ptr [r10+000h], rax
    mov     rax, qword ptr [rsp+008h]
    mov     qword ptr [r10+008h], rax
    mov     rax, qword ptr [rsp+010h]
    mov     qword ptr [r10+010h], rax
    mov     rax, qword ptr [rsp+018h]
    mov     qword ptr [r10+018h], rax

    xor     r8d, r8d

    mov     r11, SENT_DEAD
    cmp     qword ptr [rsp+000h], r11
    je      k1_f0
    or      r8d, 1
k1_f0:
    cmp     qword ptr [rsp+008h], r11
    je      k1_f1
    or      r8d, 2
k1_f1:
    cmp     qword ptr [rsp+010h], r11
    jne     k1_bad_hi
    cmp     qword ptr [rsp+018h], r11
    je      k1_f2
k1_bad_hi:
    or      r8d, 4
k1_f2:
    mov     r10, qword ptr [rsp+K1_P_OUTCOPY]
    lea     r11, [rsp+K1_OFF_COPY]
    xor     ecx, ecx
k1_cmp_loop:
    mov     al, byte ptr [r11+rcx]
    cmp     al, byte ptr [r10+rcx]
    je      k1_cmp_next
    or      r8d, 8
k1_cmp_next:
    inc     ecx
    cmp     ecx, 040h
    jb      k1_cmp_loop

    lea     r11, [rsp+K1_OFF_COPY]
    cmp     qword ptr [rsp+K1_P_RETPTR], r11
    jne     k1_f4
    or      r8d, 10h
k1_f4:
    cmp     byte ptr [rsp+K1_OFF_COPY+00Bh], 0FFh
    jne     k1_f5
    or      r8d, 20h
k1_f5:
    mov     eax, r8d
    add     rsp, K1_FRAME
    ret
hook1_frame_probe ENDP

END
