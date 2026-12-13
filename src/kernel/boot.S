/* KestrelOS 0.3.0 — Multiboot2 header and 32-to-64-bit bootstrap.
   Works identically when entered from GRUB BIOS (i386-pc) or GRUB UEFI (x86_64-efi):
   GRUB always enters in 32-bit protected mode with paging off; nothing here touches BIOS. */

.section .multiboot, "a"
.align 8
mb2_header_start:
    .long 0xE85250D6
    .long 0
    .long mb2_header_end - mb2_header_start
    .long -(0xE85250D6 + 0 + (mb2_header_end - mb2_header_start))

    /* Tag 1: information request (optional): fb, mmap, ACPI old/new RSDP, EFI64 systab, loader */
    .align 8
    .short 1
    .short 1
    .long 8 + 4 * 6
    .long 8
    .long 6
    .long 14
    .long 15
    .long 12
    .long 2

    /* Tag 4: console flags - we require a linear framebuffer (EGA text not supported) */
    .align 8
    .short 4
    .short 0
    .long 12
    .long 2

    /* Tag 5: preferred framebuffer 1024x768x32; GRUB may hand us any GOP/VBE mode
       (gfxpayload=keep), the kernel reads the real geometry from the mb2 fb tag. */
    .align 8
    .short 5
    .short 0
    .long 20
    .long 1024
    .long 768
    .long 32

    .align 8
    .short 0
    .short 0
    .long 8
mb2_header_end:

.section .bss
.align 16
.lcomm stack_space, 65536
stack_top:

.section .bss
.align 4096
.global boot_pml4
boot_pml4:
pml4: .skip 4096
.global boot_pdpt
boot_pdpt:
pdpt: .skip 4096
pd0: .skip 4096
pd1: .skip 4096
pd2: .skip 4096
pd3: .skip 4096

.section .data
.align 8
mb_magic: .quad 0
mb_info:  .quad 0

.align 16
gdt64:
    .quad 0x0000000000000000
    .quad 0x00209A0000000000 /* 0x08: 64-bit code, L=1, P, DPL0 */
    .quad 0x0000920000000000 /* 0x10: data, P, DPL0, W */
gdt64_end:

gdt64_ptr:
    .word gdt64_end - gdt64 - 1
    .quad gdt64

.section .text
.code32
.global _start
.type _start, @function
_start:
    cli
    cld
    movl $stack_top, %esp

    movl %eax, mb_magic
    movl %ebx, mb_info

    /* Zero the 6 page-table pages */
    xorl %eax, %eax
    movl $pml4, %edi
    movl $(4096 * 6 / 4), %ecx
    rep stosl

    /* PML4[0] -> PDPT (present | rw) */
    movl $pdpt, %eax
    orl $0x03, %eax
    movl %eax, pml4

    /* PDPT[0..3] -> PD0..PD3, each covering 1 GiB */
    movl $pd0, %eax
    orl $0x03, %eax
    movl %eax, pdpt

    movl $pd1, %eax
    orl $0x03, %eax
    movl %eax, pdpt + 8

    movl $pd2, %eax
    orl $0x03, %eax
    movl %eax, pdpt + 16

    movl $pd3, %eax
    orl $0x03, %eax
    movl %eax, pdpt + 24

    /* Identity-map 4 GiB with 2 MiB pages (PS bit) */
    movl $pd0, %edi
    xorl %ecx, %ecx
.fill_pd0:
    movl %ecx, %eax
    shll $21, %eax
    orl $0x83, %eax
    movl %eax, (%edi)
    movl $0, 4(%edi)
    addl $8, %edi
    incl %ecx
    cmpl $512, %ecx
    jne .fill_pd0

    movl $pd1, %edi
    xorl %ecx, %ecx
.fill_pd1:
    movl %ecx, %eax
    shll $21, %eax
    addl $0x40000000, %eax
    orl $0x83, %eax
    movl %eax, (%edi)
    movl $0, 4(%edi)
    addl $8, %edi
    incl %ecx
    cmpl $512, %ecx
    jne .fill_pd1

    movl $pd2, %edi
    xorl %ecx, %ecx
.fill_pd2:
    movl %ecx, %eax
    shll $21, %eax
    addl $0x80000000, %eax
    orl $0x83, %eax
    movl %eax, (%edi)
    movl $0, 4(%edi)
    addl $8, %edi
    incl %ecx
    cmpl $512, %ecx
    jne .fill_pd2

    movl $pd3, %edi
    xorl %ecx, %ecx
.fill_pd3:
    movl %ecx, %eax
    shll $21, %eax
    addl $0xC0000000, %eax
    orl $0x83, %eax
    movl %eax, (%edi)
    movl $0, 4(%edi)
    addl $8, %edi
    incl %ecx
    cmpl $512, %ecx
    jne .fill_pd3

    /* CR4.PAE */
    movl %cr4, %eax
    orl $0x20, %eax
    movl %eax, %cr4

    /* EFER.LME */
    movl $0xC0000080, %ecx
    rdmsr
    orl $0x100, %eax
    wrmsr

    movl $pml4, %eax
    movl %eax, %cr3

    /* CR0.PG */
    movl %cr0, %eax
    orl $0x80000000, %eax
    movl %eax, %cr0

    lgdt gdt64_ptr
    ljmp $0x08, $start64

.code64
start64:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs

    lgdt gdt64_ptr(%rip)

    movq $stack_top, %rsp
    andq $~0xF, %rsp
    xorq %rbp, %rbp

    movq mb_magic(%rip), %rdi
    movq mb_info(%rip), %rsi
    call kmain

.hang:
    hlt
    jmp .hang

.size _start, . - _start
