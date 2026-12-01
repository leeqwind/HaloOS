; El Torito no-emulation loader. The image builder places real16 at 7C00h
; and flat32 at 8400h. All references are physical offsets, without relocations.
.686p
option casemap:none
real16 segment para use16
origin:
    db 0eah
    dw boot-origin+7c00h, 0
    db 'HALOBIOS'
payload_lba dd 0
payload_blocks dd 0
required_end dd 0
boot:
    cli
    xor ax,ax
    mov ss,ax
    mov sp,7b00h
    mov ds,ax
    mov es,ax
    cld
    sti
    mov byte ptr ds:[cd_drive-origin+7c00h],dl
    int 12h
    cmp ax,192
    jb failed
    ; Save the E820 map at 5000h. Require RAM covering the staging area,
    ; the fixed-address kernel with its BSS and the kernel heap.
    xor ebx,ebx
    mov di,5000h
    mov word ptr ds:[4ff0h],0
map_next:
    mov eax,0e820h
    mov edx,534d4150h
    mov ecx,20
    int 15h
    jc map_done
    cmp eax,534d4150h
    jne failed
    cmp cx,20
    jb failed
    inc word ptr ds:[4ff0h]
    cmp dword ptr [di+16],1
    jne map_skip
    cmp dword ptr [di+4],0
    jne map_skip
    mov eax,[di]
    cmp eax,100000h
    ja map_skip
    add eax,[di+8]
    jc map_ok
    cmp dword ptr [di+12],0
    jne map_ok
    cmp eax,dword ptr ds:[required_end-origin+7c00h]
    jb map_skip
map_ok:
    mov byte ptr ds:[ram_ok-origin+7c00h],1
map_skip:
    add di,20
    test ebx,ebx
    jz map_done
    cmp di,6000h
    jb map_next
    jmp failed
map_done:
    cmp byte ptr ds:[ram_ok-origin+7c00h],1
    jne failed
    ; VBE controller information, mode list and direct-color mode information.
    mov di,4000h
    mov dword ptr [di],32454256h
    mov ax,4f00h
    int 10h
    cmp ax,4fh
    jne failed
    mov si,word ptr ds:[400eh]
    mov ax,word ptr ds:[4010h]
    mov fs,ax
    mov bp,512
mode_next:
    mov cx,fs:[si]
    cmp cx,0ffffh
    je failed
    add si,2
    push si
    push fs
    push bp
    push cx
    mov di,4800h
    mov ax,4f01h
    int 10h
    pop bx
    pop bp
    pop fs
    pop si
    cmp ax,4fh
    jne mode_skip
    mov ax,word ptr ds:[4800h]
    and ax,91h
    cmp ax,91h
    jne mode_skip
    cmp word ptr ds:[4812h],1024
    jne mode_skip
    cmp word ptr ds:[4814h],768
    jne mode_skip
    cmp byte ptr ds:[4819h],32
    jne mode_skip
    cmp byte ptr ds:[481bh],6
    jne mode_skip
    cmp dword ptr ds:[4828h],0
    je mode_skip
    mov di,4810h                      ; VBE 2 pitch and packed pixel masks
    mov dx,481fh
    cmp word ptr ds:[4004h],300h
    jb check_pixels
    mov di,4832h                      ; VBE 3 linear framebuffer fields
    mov dx,4836h
check_pixels:
    cmp word ptr [di],4096
    jb mode_skip
    test byte ptr [di],3
    jnz mode_skip
    mov di,dx
    cmp word ptr [di+2],0808h
    jne mode_skip
    cmp byte ptr [di],8
    jne mode_skip
    cmp byte ptr [di+4],8
    jne mode_skip
    mov al,[di+1]
    mov ah,[di+5]
    cmp ax,0010h
    je set_video
    cmp ax,1000h
    jne mode_skip
set_video:
    or bx,4000h
    mov ax,4f02h
    int 10h
    cmp ax,4fh
    je video_ready
mode_skip:
    dec bp
    jnz mode_next
    jmp failed
video_ready:
    xor ax,ax
    mov ds,ax
    mov es,ax
    mov eax,dword ptr ds:[payload_lba-origin+7c00h]
    mov dword ptr ds:[dap_lba-origin+7c00h],eax
read_next:
    mov eax,dword ptr ds:[payload_blocks-origin+7c00h]
    test eax,eax
    jz loaded
    cmp eax,16
    jbe chunk
    mov ax,16
chunk:
    mov word ptr ds:[dap_count-origin+7c00h],ax
    push ax
    mov dl,byte ptr ds:[cd_drive-origin+7c00h]
    mov si,dap-origin+7c00h
    mov ah,42h
    int 13h
    pop cx
    jc failed
    cmp cx,word ptr ds:[dap_count-origin+7c00h]
    jne failed
    movzx eax,cx
    add dword ptr ds:[dap_lba-origin+7c00h],eax
    sub dword ptr ds:[payload_blocks-origin+7c00h],eax
    shl cx,10                         ; 2048 bytes = 1024 words
    mov si,move_gdt-origin+7c00h
    mov ax,8700h                      ; BIOS extended-memory block move
    int 15h
    jc failed
    mov ax,word ptr ds:[dap_count-origin+7c00h]
    shl ax,11
    add word ptr ds:[destination-origin+7c00h+2],ax
    adc byte ptr ds:[destination-origin+7c00h+4],0
    jmp read_next
loaded:
    cli
    in al,92h
    and al,0feh
    or al,2
    out 92h,al
    lgdt fword ptr ds:[gdtr-origin+7c00h]
    mov eax,cr0
    or al,1
    mov cr0,eax
    db 66h,0eah
    dd 8400h
    dw 8
failed:
    mov ax,3
    int 10h
    xor ax,ax
    mov ds,ax
    mov si,message-origin+7c00h
say:
    lodsb
    test al,al
    jz stopped
    mov ah,0eh
    mov bx,7
    int 10h
    jmp say
stopped:
    cli
    hlt
    jmp stopped
message db 'HaloOS BIOS: need E820 RAM, 1024x768x32 VBE and readable boot CD.',0
ram_ok db 0
cd_drive db 0
align 4
dap db 16,0
dap_count dw 0
    dw 0,2000h
dap_lba dq 0
align 8
move_gdt dq 0,0
    dw 0ffffh,0
    db 2,93h,0,0                     ; bounce buffer at 20000h
destination dw 0ffffh,0
    db 10h,93h,0,0                   ; PE staging at 100000h
    dq 0,0
gdt dq 0,00cf9a000000ffffh,00cf92000000ffffh,00af9a000000ffffh
gdtr dw 31
    dd gdt-origin+7c00h
real16 ends

flat32 segment para use32
protected_entry:
    mov ax,16
    mov ds,ax
    mov es,ax
    mov ss,ax
    mov esp,7b00h
    cld
    mov ebx,100000h
    mov ebp,[ebx+3ch]
    add ebp,ebx
    mov edi,[ebp+48]                  ; PE32+ ImageBase (low dword)
    mov edx,edi
    mov ecx,[ebp+80]                  ; SizeOfImage
    xor eax,eax
    rep stosb
    movzx ecx,word ptr [ebp+6]
    movzx esi,word ptr [ebp+20]
    lea esi,[ebp+esi+24]
section_loop:
    push ecx
    push esi
    mov edi,[esi+12]
    add edi,edx
    mov ecx,[esi+16]
    mov esi,[esi+20]
    add esi,ebx
    rep movsb
    pop esi
    add esi,40
    pop ecx
    loop section_loop
    add edx,[ebp+40]                  ; AddressOfEntryPoint
    push 18h
    push edx
    ; Six 4 KiB tables identity-map the low 4 GiB with 2 MiB leaves.
    mov edi,10000h
    mov ecx,6000h/4
    xor eax,eax
    rep stosd
    mov dword ptr ds:[10000h],11003h
    mov edi,11000h
    mov eax,12003h
    mov ecx,4
pdpt_loop:
    stosd
    add edi,4
    add eax,1000h
    loop pdpt_loop
    mov edi,12000h
    mov eax,83h
    mov ecx,2048
pde_loop:
    stosd
    add edi,4
    add eax,200000h
    loop pde_loop
    mov eax,cr4
    or eax,620h                       ; PAE, OSFXSR, OSXMMEXCPT
    mov cr4,eax
    mov eax,10000h
    mov cr3,eax
    mov ecx,0c0000080h
    rdmsr
    or eax,100h                       ; EFER.LME
    wrmsr
    mov eax,cr0
    and eax,0fffffff3h
    or eax,80000003h
    mov cr0,eax
    retf
flat32 ends
end
