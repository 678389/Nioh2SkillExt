; Windows x64, ordinary equipment description only. The original frame
; is 16-byte aligned here. R14=-1 and CMP follow via the trampoline.
EXTERN ShouldHide:PROC
EXTERN HintResume:QWORD
PUBLIC HintGate
.code
HintGate PROC
    cmp     r12d, -1
    je      resumeText
    sub     rsp, 0C0h
    mov     [rsp+028h], rax
    mov     [rsp+030h], rcx
    mov     [rsp+038h], rdx
    mov     [rsp+040h], r8
    mov     [rsp+048h], r9
    mov     [rsp+050h], r10
    mov     [rsp+058h], r11
    movaps  [rsp+060h], xmm0
    movaps  [rsp+070h], xmm1
    movaps  [rsp+080h], xmm2
    movaps  [rsp+090h], xmm3
    movaps  [rsp+0A0h], xmm4
    movaps  [rsp+0B0h], xmm5
    lea     rcx, [rsp+0C0h]
    mov     edx, r12d
    movzx   r8d, r13w
    mov     r9, r15
    mov     [rsp+020h], rsi
    call    ShouldHide
    test    eax, eax
    jz      keepText
    mov     r12d, -1
keepText:
    movaps  xmm5, [rsp+0B0h]
    movaps  xmm4, [rsp+0A0h]
    movaps  xmm3, [rsp+090h]
    movaps  xmm2, [rsp+080h]
    movaps  xmm1, [rsp+070h]
    movaps  xmm0, [rsp+060h]
    mov     r11, [rsp+058h]
    mov     r10, [rsp+050h]
    mov     r9, [rsp+048h]
    mov     r8, [rsp+040h]
    mov     rdx, [rsp+038h]
    mov     rcx, [rsp+030h]
    mov     rax, [rsp+028h]
    add     rsp, 0C0h
resumeText:
    jmp     qword ptr [HintResume]
HintGate ENDP
END
