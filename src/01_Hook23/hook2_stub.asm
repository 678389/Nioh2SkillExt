; Read RBX without adjusting the stack.
OPTION CASEMAP:NONE

.code

hook2_read_rbx PROC
    mov     rax, rbx
    ret
hook2_read_rbx ENDP

END
