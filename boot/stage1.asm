






org 0x7C00
bits 16

start:
    jmp short entry
    nop
    times 5 db 0


boot_pvd:   dd 0
boot_lba:   dd 0
boot_len:   dd 0
boot_cksum: dd 0
media_flag: db 0
            times 39 db 0

entry:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [boot_drive], dl

    mov si, dap
    cmp byte [media_flag], 1
    je .disk


    mov eax, [boot_lba]
    mov word [dap_count], 1
    mov word [src_off], 512
    jmp .go
.disk:

    mov eax, 1
    mov word [dap_count], 3
    mov word [src_off], 0
.go:
    mov [dap_lba], eax
    mov dword [dap_lba + 4], 0
    mov word [dap_seg], 0x8000
    mov word [dap_off], 0
    mov ah, 0x42
    mov dl, [boot_drive]
    int 0x13
    jc fail


    mov si, [src_off]
    mov ax, 0x8000
    mov ds, ax
    mov ax, 0x07E0
    mov es, ax
    xor di, di
    mov cx, 768
    cld
    rep movsw
    xor ax, ax
    mov ds, ax
    mov es, ax
    jmp 0x0000:0x7E00

fail:
    mov si, msg_fail
.next:
    lodsb
    test al, al
    jz .hang
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    jmp .next
.hang:
    cli
    hlt
    jmp .hang

boot_drive: db 0
src_off:    dw 0
msg_fail:   db "Boot error", 13, 10, 0

align 4
dap:
    db 0x10
    db 0
dap_count:  dw 0
dap_off:    dw 0
dap_seg:    dw 0
dap_lba:    dq 0

    times 446 - ($ - $$) db 0
    times 64 db 0
    dw 0xAA55
