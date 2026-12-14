; BTOS — point d'entrée du noyau (x86, 32 bits, Multiboot 1)
; GRUB nous charge en mode protégé et nous fournit un framebuffer graphique.

MB_MAGIC    equ 0x1BADB002
MB_FLAGS    equ (1 << 0) | (1 << 1) | (1 << 2)   ; alignement, carte mémoire, mode vidéo
MB_CHECKSUM equ -(MB_MAGIC + MB_FLAGS)

section .multiboot
align 4
    dd MB_MAGIC
    dd MB_FLAGS
    dd MB_CHECKSUM
    dd 0, 0, 0, 0, 0        ; champs d'adresse (inutilisés, format ELF)
    dd 0                    ; mode vidéo : linéaire
    dd 1024, 768, 32        ; résolution souhaitée

section .bss
align 16
stack_bottom:
    resb 262144
stack_top:

section .text
global _start
extern kmain
_start:
    cli
    mov esp, stack_top
    push ebx                ; pointeur vers les infos Multiboot
    push eax                ; nombre magique
    call kmain
.hang:
    cli
    hlt
    jmp .hang

; ---------------------------------------------------------------- GDT
global gdt_flush
gdt_flush:
    mov eax, [esp + 4]
    lgdt [eax]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    jmp 0x08:.reload
.reload:
    ret

global idt_load
idt_load:
    mov eax, [esp + 4]
    lidt [eax]
    ret

; ---------------------------------------------------------------- Interruptions
extern isr_dispatch

%macro ISR_NOERR 1
global isr%1
isr%1:
    push dword 0
    push dword %1
    jmp isr_common
%endmacro

%macro ISR_ERR 1
global isr%1
isr%1:
    push dword %1
    jmp isr_common
%endmacro

%assign i 0
%rep 48
  %if i = 8 || (i >= 10 && i <= 14) || i = 17
    ISR_ERR i
  %else
    ISR_NOERR i
  %endif
  %assign i i+1
%endrep

isr_common:
    pusha
    push ds
    push es
    push fs
    push gs
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    cld                         ; le C attend des copies « vers l'avant », même si l'on interrompt un memmove
    push esp
    call isr_dispatch
    add esp, 4
    pop gs
    pop fs
    pop es
    pop ds
    popa
    add esp, 8
    iret

global isr_table
section .data
isr_table:
%assign i 0
%rep 48
    dd isr %+ i
  %assign i i+1
%endrep

section .note.GNU-stack noalloc noexec nowrite progbits

; ---------------------------------------------------------------- exécution sur une autre pile
; void call_on_stack(void (*fn)(void *), void *arg, void *stack_top)
; (le moteur JavaScript est récursif : il tourne sur sa propre grande pile)
section .text
global call_on_stack
call_on_stack:
    push ebp
    mov ebp, esp
    mov eax, [ebp + 8]
    mov ecx, [ebp + 12]
    mov edx, [ebp + 16]
    and edx, 0xFFFFFFF0
    mov esp, edx
    push ecx
    call eax
    mov esp, ebp
    pop ebp
    ret
