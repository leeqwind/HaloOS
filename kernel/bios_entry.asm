option casemap:none
extern bios_main:proc
.code
bios_entry proc
    mov esp,7b00h
    sub rsp,32
    call bios_main
    ud2
bios_entry endp
end
