option casemap:none
.code
; Stackful cooperative worker. Nonvolatile GPRs and XMM6..15 follow the x64 ABI.
fiber_switch proc
    push rbx
    push rbp
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp,160
    movdqu [rsp],xmm6
    movdqu [rsp+16],xmm7
    movdqu [rsp+32],xmm8
    movdqu [rsp+48],xmm9
    movdqu [rsp+64],xmm10
    movdqu [rsp+80],xmm11
    movdqu [rsp+96],xmm12
    movdqu [rsp+112],xmm13
    movdqu [rsp+128],xmm14
    movdqu [rsp+144],xmm15
    mov [rcx],rsp
    mov rsp,rdx
    movdqu xmm6,[rsp]
    movdqu xmm7,[rsp+16]
    movdqu xmm8,[rsp+32]
    movdqu xmm9,[rsp+48]
    movdqu xmm10,[rsp+64]
    movdqu xmm11,[rsp+80]
    movdqu xmm12,[rsp+96]
    movdqu xmm13,[rsp+112]
    movdqu xmm14,[rsp+128]
    movdqu xmm15,[rsp+144]
    add rsp,160
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    ret
fiber_switch endp
end

