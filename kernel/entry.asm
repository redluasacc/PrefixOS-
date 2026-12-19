





%define E820_COUNT 0x5000
%define E820_BASE  0x5010
%define E820_MAX   128
%define BOOTINFO   0x4000

section .text.entry
bits 16
global entry16
extern kmain
extern __bss_start
extern __bss_end
extern __kernel_start
extern __kernel_image_end
extern stack_top

%define BOOTINFO_MAGIC 0x544F4F42

entry16:
    jmp short start16

    times 6 db 0x90



global entry64_uefi_stub
entry64_uefi_stub:
    db 0x48, 0xB8
    dq entry64_uefi
    db 0xFF, 0xE0
    times 4 db 0x90

start16:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x9000


    mov di, BOOTINFO
    mov cx, 32
    xor ax, ax
    cld
    rep stosw
    mov dword [BOOTINFO], BOOTINFO_MAGIC
    mov dword [BOOTINFO + 4], 0


    mov dword [E820_COUNT], 0
    xor ebx, ebx
    mov di, E820_BASE
.e820_loop:
    mov eax, 0xE820
    mov edx, 0x534D4150
    mov ecx, 24
    mov dword [di + 20], 1
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    inc dword [E820_COUNT]
    add di, 24
    test ebx, ebx
    jz .e820_done
    cmp di, E820_BASE + 24 * E820_MAX
    jb .e820_loop
.e820_done:


    mov word [0x6000], gdt_end - gdt - 1
    mov eax, gdt
    mov [0x6002], eax
    lgdt [0x6000]


    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:pm32

[bits 32]
pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    lgdt [gdt_desc32]


    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    cld
    rep stosb


    mov dword [pml4], pdpt + 3
    mov dword [pml4 + 4], 0

    mov edi, pdpt
    mov eax, pd0 + 3
    mov ecx, 4
.pdpt_loop:
    mov [edi], eax
    mov dword [edi + 4], 0
    add edi, 8
    add eax, 4096
    loop .pdpt_loop

    mov edi, pd0
    mov eax, 0x83
    mov ecx, 2048
.pde_loop:
    mov [edi], eax
    mov dword [edi + 4], 0
    add edi, 8
    add eax, 0x200000
    loop .pde_loop


    call map_high_fb


    cmp dword [BOOTINFO], BOOTINFO_MAGIC
    jne .fbwc_done
    mov eax, [BOOTINFO + 8]
    or eax, [BOOTINFO + 12]
    or eax, [BOOTINFO + 56]
    or eax, [BOOTINFO + 60]
    jz .fbwc_done
    mov edx, [BOOTINFO + 56 + 4]
    test edx, edx
    jnz .fbwc_done
    mov eax, [BOOTINFO + 56]
    test eax, eax
    jnz .have_fbphys_low
    mov eax, [BOOTINFO + 8]
.have_fbphys_low:
    mov ecx, eax
    shr ecx, 21
    mov ebx, [BOOTINFO + 48]
    add ebx, 0x1FFFFF
    shr ebx, 21
    test ebx, ebx
    jnz .have_fbpages_low
    mov ebx, 1
.have_fbpages_low:
    mov esi, 2048
    sub esi, ecx
    cmp ebx, esi
    jb .fbpages_ok_low
    mov ebx, esi
.fbpages_ok_low:
    test ebx, ebx
    jle .fbwc_done
    mov edi, pd0
    shl ecx, 3
    add edi, ecx
    mov ecx, ebx
.fbwc_loop_low:
    or dword [edi], 8
    add edi, 8
    loop .fbwc_loop_low
.fbwc_done:


    mov eax, cr4
    or eax, (1 << 5)
    mov cr4, eax


    mov eax, pml4
    mov cr3, eax


    mov ecx, 0xC0000080
    rdmsr
    or eax, (1 << 8)
    wrmsr


    mov eax, cr0
    or eax, (1 << 31) | (1 << 0)
    mov cr0, eax

    jmp 0x18:lm64



map_high_fb:
    cmp dword [BOOTINFO], BOOTINFO_MAGIC
    jne .done
    mov eax, [BOOTINFO + 8]
    mov edx, [BOOTINFO + 12]
    test edx, edx
    jnz .high
    cmp eax, 0x10000000
    jb .done
    jmp .done
.high:

    mov dword [pml4 + 8], pdpt_hi + 3
    mov dword [pml4 + 12], 0
    mov dword [pdpt_hi], pd_fb + 3
    mov dword [pdpt_hi + 4], 0
    mov eax, [BOOTINFO + 8]
    mov edx, [BOOTINFO + 12]
    or eax, 0
    and eax, 0xFFE00000

    mov ecx, [BOOTINFO + 48]
    add ecx, 0x1FFFFF
    shr ecx, 21
    test ecx, ecx
    jnz .have_pages
    mov ecx, 1
.have_pages:
    mov edi, pd_fb
    or eax, 0x8B
.map_loop:
    mov [edi], eax
    mov [edi + 4], edx
    add edi, 8
    add eax, 0x200000
    adc edx, 0
    loop .map_loop

    mov eax, [BOOTINFO + 8]
    and eax, 0x001FFFFF
    add eax, 0x00000000
    mov dword [BOOTINFO + 8], eax
    mov dword [BOOTINFO + 12], 0x00000080
.done:
    ret

[bits 64]


global entry64_uefi
entry64_uefi:
    cli
    cld

    mov rdi, __bss_start
    mov rcx, __bss_end
    sub rcx, rdi
    xor eax, eax
    rep stosb


    mov rax, pdpt
    or rax, 3
    mov [pml4], rax

    mov rdi, pdpt
    mov rax, pd0
    or rax, 3
    mov ecx, 4
.uefi_pdpt_loop:
    mov [rdi], rax
    add rdi, 8
    add rax, 4096
    loop .uefi_pdpt_loop

    mov rdi, pd0
    mov rax, 0x83
    mov ecx, 2048
.uefi_pde_loop:
    mov [rdi], rax
    add rdi, 8
    add rax, 0x200000
    loop .uefi_pde_loop


    cmp dword [BOOTINFO], BOOTINFO_MAGIC
    jne .fbwc_uefi_done
    mov rax, [BOOTINFO + 8]
    or rax, [BOOTINFO + 56]
    jz .fbwc_uefi_done
    mov rax, [BOOTINFO + 56]
    mov rdx, 0xFFFFFFFF00000000
    test rax, rdx
    jnz .fbwc_uefi_done
    test rax, rax
    jnz .have_fbphys_uefi
    mov rax, [BOOTINFO + 8]
.have_fbphys_uefi:
    mov rdx, 0xFFFFFFFF00000000
    test rax, rdx
    jnz .fbwc_uefi_done
    mov rcx, rax
    shr rcx, 21
    mov rdx, [BOOTINFO + 48]
    add rdx, 0x1FFFFF
    shr rdx, 21
    test rdx, rdx
    jnz .have_fbpages_uefi
    mov rdx, 1
.have_fbpages_uefi:
    mov rsi, 2048
    sub rsi, rcx
    cmp rdx, rsi
    jb .fbpages_ok_uefi
    mov rdx, rsi
.fbpages_ok_uefi:
    test rdx, rdx
    jle .fbwc_uefi_done
    mov rdi, pd0
    shl rcx, 3
    add rdi, rcx
    mov rcx, rdx
.fbwc_uefi_loop:
    or dword [rdi], 8
    add rdi, 8
    loop .fbwc_uefi_loop
.fbwc_uefi_done:


    cmp dword [BOOTINFO], BOOTINFO_MAGIC
    jne .fb_done
    mov rax, [BOOTINFO + 8]
    mov rdx, 0xFFFFFFFF00000000
    test rax, rdx
    jz .fb_done
    mov rax, pdpt_hi
    or rax, 3
    mov [pml4 + 8], rax
    mov rax, pd_fb
    or rax, 3
    mov [pdpt_hi], rax
    mov rax, [BOOTINFO + 8]
    mov rdx, 0xFFFFFFFFFFE00000
    and rax, rdx
    or rax, 0x8B
    mov rdi, pd_fb
    mov rcx, [BOOTINFO + 48]
    add rcx, 0x1FFFFF
    shr rcx, 21
    test rcx, rcx
    jnz .fb_have
    mov rcx, 1
.fb_have:
    mov [rdi], rax
    add rdi, 8
    add rax, 0x200000
    loop .fb_have
    mov rax, [BOOTINFO + 8]
    and rax, 0x1FFFFF
    mov rdx, 0x8000000000
    add rax, rdx
    mov [BOOTINFO + 8], rax
.fb_done:


    mov rax, cr4
    or rax, (1 << 5)
    mov cr4, rax


    mov rax, pml4
    mov cr3, rax


    mov ecx, 0xC0000080
    rdmsr
    or eax, (1 << 8)
    wrmsr


    mov rax, cr0
    bts rax, 31
    or rax, 1
    mov cr0, rax


    lgdt [rel gdt_desc64]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    push 0x18
    lea rax, [rel lm64]
    push rax
    retfq

lm64:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    cld


    lea rsi, [rel __kernel_start]
    lea rdi, [rel pristine_image]
    mov rcx, __kernel_image_end
    sub rcx, rsi
    rep movsb
    mov rsp, stack_top
    xor rbp, rbp
    call kmain

.hang:
    cli
    hlt
    jmp .hang




align 8
gdt:
    dq 0x0000000000000000
    dq 0x00CF9A000000FFFF
    dq 0x00CF92000000FFFF
    dq 0x00AF9A000000FFFF
    dq 0x00CF92000000FFFF
gdt_end:

gdt_desc32:
    dw gdt_end - gdt - 1
    dd gdt
    dd 0

align 8
gdt_desc64:
    dw gdt_end - gdt - 1
    dq gdt




section .bss
align 4096
global pml4, pdpt, pd0
pml4: resb 4096
pdpt: resb 4096
pd0:  resb 4096
      resb 4096 * 3
pdpt_hi: resb 4096
pd_fb:   resb 4096

align 16
global pristine_image
pristine_image:
    resb 512 * 1024

align 16
stack_bottom:
    resb 65536
stack_top:
