option casemap:none
extern system_root:qword
extern fatal_exception:proc
.data
public trap_table
trap_table label qword
makeptr macro k
    dq exc&k
endm
v = 0
rept 32
    makeptr %v
    v = v + 1
endm
align 16
kernel_fx byte 512 dup (?)
resume_stack dq ?
saved_frame dq ?
saved_fx dq ?
.code
; Every user-mode trap is normalized to UserFrame. Kernel interrupts never switch stacks here.
make_exc macro n
exc&n proc
    if (n ne 8) and (n ne 10) and (n ne 11) and (n ne 12) and (n ne 13) and (n ne 14) and (n ne 17) and (n ne 21) and (n ne 29) and (n ne 30)
        push 0
    endif
    push n
    jmp capture
exc&n endp
endm
v = 0
rept 32
    make_exc %v
    v = v + 1
endm
user_tick proc
    push 0
    push 32
    jmp capture
user_tick endp
user_syscall proc
    push 0
    push 128
capture::
    test byte ptr [rsp+24],3
    jz kernel_fault
    cld
    push rax
    push rcx
    push rdx
    push rbx
    push rbp
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rax,saved_fx
    fxsave64 [rax]
    mov rsi,rsp
    mov rdi,saved_frame
    mov ecx,22
    rep movsq
    mov rax,system_root
    mov cr3,rax
    fxrstor64 [kernel_fx]
    mov rsp,resume_stack
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    popfq
    ret
kernel_fault:
    cld
    and rsp,-16
    sub rsp,32
    call fatal_exception
    ud2
user_syscall endp
user_enter proc
    pushfq
    cli
    push rbx
    push rbp
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    mov resume_stack,rsp
    mov saved_frame,rcx
    mov saved_fx,rdx
    fxsave64 [kernel_fx]
    fxrstor64 [rdx]
    mov cr3,r8
    mov rsp,rcx
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    pop rdx
    pop rcx
    pop rax
    add rsp,16
    iretq
user_enter endp
load_task_register proc
    mov ax,28h
    ltr ax
    ret
load_task_register endp
end
