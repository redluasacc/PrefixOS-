
section .text
bits 64

global context_switch

context_switch:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    mov [rdi], rsp
    mov rsp, rsi
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret

global task_trampoline
extern task_entry_wrapper
extern task_exit
task_trampoline:
    sti
    call task_entry_wrapper
    call task_exit
.hang:
    cli
    hlt
    jmp .hang

section .note.GNU-stack noalloc noexec nowrite progbits
