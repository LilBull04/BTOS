; BTOS — chargeur de démarrage, deuxième étage (écrit de zéro, d'après les documentations publiques :
; Multiboot 1, VESA BIOS Extensions 2.0, format ELF, appels BIOS int 13h/15h).
; Chargé en 0x8000 par le MBR. Il :
;   1. active la ligne A20 et passe en « mode réel étendu » (adresses 32 bits avec les appels du BIOS) ;
;   2. lit le noyau (fichier ELF) et l'archive des fichiers (initrd) aux secteurs indiqués par la table ;
;   3. choisit un mode graphique VESA (1024 x 768 en 32 bits de préférence) ;
;   4. prépare les informations Multiboot et lance le noyau en mode protégé, comme le ferait GRUB.
bits 16
org 0x8000

TABLE     equ 0x7E00                ; table de démarrage écrite par l'installateur (secteur 1)
BUF       equ 0x10000               ; tampon de lecture (segment 0x1000), 64 secteurs
BUF_SECT  equ 64
STAGE     equ 0x1000000             ; le fichier ELF est d'abord copié ici (16 Mo)
MBI       equ 0x6000                ; informations Multiboot
MODS      equ 0x6100
VBEC      equ 0x6400                ; informations du contrôleur VESA (512 octets)
VBEM      equ 0x6600                ; informations d'un mode VESA (256 octets)

start:
    mov [drive], dl
    mov si, msg_start
    call print
    call a20
    call unreal
    call memory

    ; ---- noyau (ELF) -> 16 Mo
    mov eax, [TABLE + 12]
    mov [lba], eax
    mov eax, [TABLE + 16]
    mov [left], eax
    mov dword [dest], STAGE
    call load
    cmp dword [dword STAGE], 0x464C457F         ; « \x7FELF »
    jne bad_elf
    mov eax, [dword STAGE + 24]
    mov [entry], eax
    movzx ecx, word [dword STAGE + 44]          ; nombre d'en-têtes de programme
    mov esi, [dword STAGE + 28]
    add esi, STAGE
    xor ebp, ebp                                ; plus haute adresse occupée par le noyau
.ph:
    test ecx, ecx
    jz .ph_done
    cmp dword [esi], 1                          ; PT_LOAD
    jne .next
    push ecx
    push esi
    mov edi, [esi + 12]                         ; adresse physique
    mov ecx, [esi + 16]                         ; taille dans le fichier
    mov edx, [esi + 20]                         ; taille en mémoire
    mov ebx, edi
    add ebx, edx
    mov esi, [esi + 4]                          ; position dans le fichier
    add esi, STAGE
    sub edx, ecx
    cld
    a32 rep movsb
    mov ecx, edx                                ; .bss : mis à zéro
    xor al, al
    a32 rep stosb
    cmp ebx, ebp
    jbe .lower
    mov ebp, ebx
.lower:
    pop esi
    pop ecx
.next:
    movzx eax, word [dword STAGE + 42]
    add esi, eax
    dec ecx
    jmp .ph
.ph_done:
    add ebp, 0xFFF
    and ebp, 0xFFFFF000
    mov [initrd], ebp

    ; ---- archive des fichiers, juste après le noyau
    mov eax, [TABLE + 20]
    mov [lba], eax
    mov eax, [TABLE + 24]
    mov [left], eax
    mov [dest], ebp
    call load

    ; ---- informations Multiboot
    xor ax, ax
    mov es, ax
    mov di, MBI
    mov cx, 128
    xor ax, ax
    rep stosw
    mov dword [MBI], (1 << 0) | (1 << 3) | (1 << 9) | (1 << 12)
    mov dword [MBI + 4], 640
    mov eax, [mem_upper]
    mov [MBI + 8], eax
    mov eax, [TABLE + 24]
    test eax, eax
    jz .nomod
    mov dword [MBI + 20], 1
    mov dword [MBI + 24], MODS
    mov eax, [initrd]
    mov [MODS], eax
    add eax, [TABLE + 24]
    mov [MODS + 4], eax
    mov dword [MODS + 8], 0
.nomod:
    mov dword [MBI + 64], loader_name

    ; ---- mode graphique (en dernier : plus de texte possible ensuite)
    mov si, msg_video
    call print
    mov ax, [TABLE + 28]
    mov bx, [TABLE + 32]
    call try_mode
    jnc .video
    mov ax, 1024
    mov bx, 768
    call try_mode
    jnc .video
    mov ax, 800
    mov bx, 600
    call try_mode
    jnc .video
    mov si, msg_novideo
    jmp fail
.video:
    mov eax, [VBEM + 40]
    mov [MBI + 88], eax
    movzx eax, word [VBEM + 16]
    mov [MBI + 96], eax
    movzx eax, word [VBEM + 18]
    mov [MBI + 100], eax
    movzx eax, word [VBEM + 20]
    mov [MBI + 104], eax
    mov al, [VBEM + 25]
    mov [MBI + 108], al
    mov byte [MBI + 109], 1                     ; couleurs directes (RVB)
    mov al, [VBEM + 32]
    mov [MBI + 110], al
    mov al, [VBEM + 31]
    mov [MBI + 111], al
    mov al, [VBEM + 34]
    mov [MBI + 112], al
    mov al, [VBEM + 33]
    mov [MBI + 113], al
    mov al, [VBEM + 36]
    mov [MBI + 114], al
    mov al, [VBEM + 35]
    mov [MBI + 115], al

    ; ---- mode protégé, puis le noyau
    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:pm32

bits 32
pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x7C00
    mov eax, 0x2BADB002
    mov ebx, MBI
    jmp [entry]
bits 16

; ---------------------------------------------------------------- lecture : [lba], [left] octets -> [dest]
load:
.loop:
    mov eax, [left]
    test eax, eax
    jz .done
    add eax, 511
    shr eax, 9
    cmp eax, BUF_SECT
    jbe .n
    mov eax, BUF_SECT
.n:
    mov [dap_count], ax
    mov eax, [lba]
    mov [dap_lba], eax
    mov dword [dap_lba + 4], 0
    mov word [dap_off], 0
    mov word [dap_seg], BUF >> 4
    mov si, dap
    mov ah, 0x42
    mov dl, [drive]
    int 0x13
    jc disk_error
    call unreal                                 ; le BIOS a pu recharger les segments
    movzx ecx, word [dap_count]
    add [lba], ecx
    shl ecx, 9
    cmp ecx, [left]
    jbe .c
    mov ecx, [left]
.c:
    sub [left], ecx
    mov esi, BUF
    mov edi, [dest]
    cld
    a32 rep movsb
    mov [dest], edi
    mov al, '.'
    call putc
    jmp .loop
.done:
    ret

; ---------------------------------------------------------------- mode VESA de ax x bx (32 ou 24 bits)
try_mode:
    test ax, ax
    jz .fail
    mov [want_w], ax
    mov [want_h], bx
    xor ax, ax
    mov es, ax
    mov dword [VBEC], 'VBE2'
    mov ax, 0x4F00
    mov di, VBEC
    int 0x10
    cmp ax, 0x004F
    jne .fail
    mov si, [VBEC + 14]
    mov ax, [VBEC + 16]
    mov fs, ax
    mov word [best], 0xFFFF
.scan:
    mov cx, [fs:si]
    add si, 2
    cmp cx, 0xFFFF
    je .chosen
    push cx
    push si
    mov ax, 0x4F01
    mov di, VBEM
    int 0x10
    pop si
    pop cx
    cmp ax, 0x004F
    jne .scan
    mov al, [VBEM]
    and al, 0x81                                ; mode utilisable + mémoire linéaire
    cmp al, 0x81
    jne .scan
    cmp byte [VBEM + 27], 6                     ; couleurs directes
    jne .scan
    mov ax, [VBEM + 18]
    cmp ax, [want_w]
    jne .scan
    mov ax, [VBEM + 20]
    cmp ax, [want_h]
    jne .scan
    cmp byte [VBEM + 25], 32
    je .take
    cmp byte [VBEM + 25], 24
    jne .scan
    cmp word [best], 0xFFFF
    jne .scan
    mov [best], cx
    jmp .scan
.take:
    mov [best], cx
.chosen:
    mov cx, [best]
    cmp cx, 0xFFFF
    je .fail
    mov ax, 0x4F01
    mov di, VBEM
    int 0x10
    mov ax, 0x4F02
    mov bx, cx
    or bx, 0x4000                               ; mémoire linéaire
    int 0x10
    cmp ax, 0x004F
    jne .fail
    clc
    ret
.fail:
    stc
    ret

; ---------------------------------------------------------------- outils
a20:
    mov ax, 0x2401
    int 0x15
    in al, 0x92
    test al, 2
    jnz .ok
    or al, 2
    and al, 0xFE
    out 0x92, al
.ok:
    ret

; mode réel étendu : on passe un instant en mode protégé pour donner à DS et ES une limite de 4 Go
unreal:
    cli
    push ds
    push es
    lgdt [gdt_desc]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp short .pm
.pm:
    mov bx, 0x10
    mov ds, bx
    mov es, bx
    and al, 0xFE
    mov cr0, eax
    jmp short .rm
.rm:
    pop es
    pop ds
    sti
    ret

; mémoire au-dessus de 1 Mo, en Ko (int 15h E801, sinon 88h)
memory:
    xor cx, cx
    xor dx, dx
    mov ax, 0xE801
    int 0x15
    jc .old
    test cx, cx
    jnz .cx
    mov cx, ax
    mov dx, bx
.cx:
    movzx eax, cx
    movzx ebx, dx
    shl ebx, 6
    add eax, ebx
    mov [mem_upper], eax
    ret
.old:
    mov ah, 0x88
    int 0x15
    movzx eax, ax
    mov [mem_upper], eax
    ret

putc:
    pusha
    mov ah, 0x0E
    mov bx, 7
    int 0x10
    popa
    ret

print:
    lodsb
    test al, al
    jz .end
    call putc
    jmp print
.end:
    ret

disk_error:
    mov si, msg_disk
    jmp fail
bad_elf:
    mov si, msg_elf
fail:
    call print
.halt:
    hlt
    jmp .halt

; ---------------------------------------------------------------- données
align 8
gdt:
    dq 0
    dq 0x00CF9A000000FFFF                       ; code 32 bits, 0 à 4 Go
    dq 0x00CF92000000FFFF                       ; données 32 bits, 0 à 4 Go
gdt_desc:
    dw gdt_desc - gdt - 1
    dd gdt

dap:        db 0x10, 0
dap_count:  dw 0
dap_off:    dw 0
dap_seg:    dw 0
dap_lba:    dq 0

drive:      db 0
lba:        dd 0
left:       dd 0
dest:       dd 0
entry:      dd 0
initrd:     dd 0
mem_upper:  dd 0
want_w:     dw 0
want_h:     dw 0
best:       dw 0

loader_name: db "BTOS (chargeur maison)", 0
msg_start:   db "BTOS : chargement", 0
msg_video:   db 13, 10, "BTOS : mode graphique...", 0
msg_novideo: db 13, 10, "BTOS : aucun mode graphique VESA compatible", 0
msg_disk:    db 13, 10, "BTOS : erreur de lecture du disque", 0
msg_elf:     db 13, 10, "BTOS : noyau invalide", 0
