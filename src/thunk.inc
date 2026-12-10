; Export forwarding. Each export jumps through a pointer table; the first call to an
; export asks the C++ side for the real address, keeping every argument register intact.
; EXPORT_COUNT is defined by the generated file that includes this one.

EXTERN ViceResolve:PROC

.data
PUBLIC g_real
g_real QWORD EXPORT_COUNT DUP(0)

.code

; In: eax = export index. Arguments are still in rcx, rdx, r8, r9, xmm0-3 and on the stack.
ResolveThenJump PROC FRAME
    push rcx
    .pushreg rcx
    push rdx
    .pushreg rdx
    push r8
    .pushreg r8
    push r9
    .pushreg r9
    sub rsp, 68h                ; shadow space + 4 XMM registers, stack 16-byte aligned
    .allocstack 68h
    .endprolog
    movdqu [rsp+20h], xmm0
    movdqu [rsp+30h], xmm1
    movdqu [rsp+40h], xmm2
    movdqu [rsp+50h], xmm3
    mov ecx, eax
    call ViceResolve
    movdqu xmm0, [rsp+20h]
    movdqu xmm1, [rsp+30h]
    movdqu xmm2, [rsp+40h]
    movdqu xmm3, [rsp+50h]
    add rsp, 68h
    pop r9
    pop r8
    pop rdx
    pop rcx
    jmp rax
ResolveThenJump ENDP

THUNK MACRO index
    LOCAL unresolved
Thunk&index PROC
    mov rax, qword ptr [g_real + index * 8]
    test rax, rax
    jz unresolved
    jmp rax
unresolved:
    mov eax, index
    jmp ResolveThenJump
Thunk&index ENDP
ENDM
