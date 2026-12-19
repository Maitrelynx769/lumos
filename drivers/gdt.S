.intel_syntax noprefix
.section .text
.globl gdt_flush
.type gdt_flush, @function
gdt_flush:
    lgdt [rdi]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    push 0x08
    lea rax, [rip + .Lflush]
    push rax
    retfq
.Lflush:
    ret
.size gdt_flush, .-gdt_flush
.section .note.GNU-stack,"",@progbits
