option casemap:none
extern platform_start:proc
extern ticks:qword
extern fatal_exception:proc
extern apic_eoi:qword
extern x2apic:dword
extern user_tick:proc
.data
align 16
kernel_stack byte 262144 dup (?)
stack_top label byte
align 8
public gdt
gdt dq 0, 00af9a000000ffffh, 00cf92000000ffffh, 00cff2000000ffffh, 00affa000000ffffh, 0, 0
gdtr dw 55
     dq gdt
firmware_cr3 dq ?
.code
irq_enable proc
    sti
    ret
irq_enable endp
enter_kernel proc
    cli
    mov rax,cr3
    mov firmware_cr3,rax
    lea rsp, stack_top
    and rsp, -16
    sub rsp, 32
    lgdt fword ptr [gdtr]
    push 8
    lea rax, reload
    push rax
    retfq
reload:
    mov ax, 16
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov rax,cr0
    and rax,-13
    or rax,2
    mov cr0,rax
    mov rax,cr4
    or rax,600h
    mov cr4,rax
    cld
    call platform_start
    ud2
enter_kernel endp
; The loader never recycles firmware page tables. Use the original UEFI physical
; mappings (including their memory attributes) on the kernel stack for ResetSystem.
firmware_reset_call proc
    pushfq
    cli
    sub rsp,48
    mov r10,rcx
    mov rax,cr3
    mov [rsp+32],rax
    mov rax,firmware_cr3
    mov cr3,rax
    mov ecx,edx
    xor edx,edx
    xor r8d,r8d
    xor r9d,r9d
    call r10
    mov rax,[rsp+32]
    mov cr3,rax
    add rsp,48
    popfq
    ret
firmware_reset_call endp
load_idt proc
    lidt fword ptr [rcx]
    ret
load_idt endp
tick_isr proc
    push rax
    inc qword ptr [ticks]
    cmp dword ptr [x2apic],0
    jne timer_x2
    mov rax,qword ptr [apic_eoi]
    test rax,rax
    jz timer_pic
    mov dword ptr [rax],0
    jmp timer_done
timer_x2:
    push rcx
    push rdx
    mov ecx,80bh
    xor eax,eax
    xor edx,edx
    wrmsr
    pop rdx
    pop rcx
    jmp timer_done
timer_pic:
    mov al,20h
    out 20h,al
timer_done:
    pop rax
    test byte ptr [rsp+8],3
    jnz user_tick
    iretq
tick_isr endp
spurious_isr proc
    iretq
spurious_isr endp
exception_isr proc
    cli
    and rsp,-16
    sub rsp,32
    call fatal_exception
    ud2
exception_isr endp
cpu_idle proc
    sti
    hlt
    ret
cpu_idle endp
end

