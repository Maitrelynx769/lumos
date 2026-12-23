.section .multiboot,"a"
.balign 8
multiboot_header:
    .long 0xE85250D6
    .long 0
    .long multiboot_header_end - multiboot_header
    .long -(0xE85250D6 + (multiboot_header_end - multiboot_header))
#ifndef LUMOS_TEXT_MODE
    .short 4
    .short 0
    .long 12
    .long 2
    .balign 8
    .short 5
    .short 0
    .long 20
    .long 1024
    .long 768
    .long 32
#else
    .short 4
    .short 0
    .long 12
    .long 2
#endif
.balign 8
    .short 0
    .short 0
    .long 8
multiboot_header_end:

.section .text
.code32
.globl _start
.type _start, @function
_start:
    cli
    movl %eax, %ebp
    movl %ebx, %esi
    movl $stack_top, %esp
    pushl $0
    popfl
    cld
    lgdt early_gdt_descriptor

    movl $page_tables, %edi
    movl $(5 * 4096 / 4), %ecx
    xorl %eax, %eax
    rep stosl

    movl $pdpt, %eax
    orl $3, %eax
    movl %eax, pml4
    movl $pd0, %eax
    orl $3, %eax
    movl %eax, pdpt
    movl $pd1, %eax
    orl $3, %eax
    movl %eax, pdpt + 8
    movl $pd2, %eax
    orl $3, %eax
    movl %eax, pdpt + 16
    movl $pd3, %eax
    orl $3, %eax
    movl %eax, pdpt + 24

    xorl %ecx, %ecx
.Lpage_loop:
    movl %ecx, %edx
    shrl $9, %edx
    shll $12, %edx
    movl %ecx, %eax
    andl $511, %eax
    shll $3, %eax
    addl %eax, %edx
    movl %ecx, %eax
    shll $21, %eax
    orl $0x83, %eax
    movl %eax, pd0(%edx)
    incl %ecx
    cmpl $2048, %ecx
    jb .Lpage_loop

    movl %cr4, %eax
    orl $0x20, %eax
    movl %eax, %cr4
    movl $pml4, %eax
    movl %eax, %cr3
    movl $0xC0000080, %ecx
    rdmsr
    orl $0x100, %eax
    wrmsr
    movl %cr0, %eax
    orl $0x80000000, %eax
    movl %eax, %cr0
    ljmp $0x08, $long_mode_entry

.code64
long_mode_entry:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movl %ebp, %edi
    movl %esi, %esi
    movl $stack_top, %esp
    andq $-16, %rsp
    call kmain
.Lhalt:
    cli
    hlt
    jmp .Lhalt
.size _start, .-_start

.section .data
.balign 8
early_gdt:
    .quad 0
    .quad 0x00AF9A000000FFFF
    .quad 0x00CF92000000FFFF
early_gdt_end:
early_gdt_descriptor:
    .word early_gdt_end - early_gdt - 1
    .long early_gdt

.section .bss.page_tables,"aw",@nobits
.balign 4096
page_tables:
.globl pml4
pml4:
    .skip 4096
pdpt:
    .skip 4096
pd0:
    .skip 4096
pd1:
    .skip 4096
pd2:
    .skip 4096
pd3:
    .skip 4096

.section .bss,"aw",@nobits
.balign 16
stack_bottom:
    .skip 16384
stack_top:
.section .note.GNU-stack,"",@progbits
