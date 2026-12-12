; BTOS — secteur de démarrage du disque (MBR), écrit de zéro.
; Le BIOS le charge en 0x7C00. Il lit, juste derrière lui (secteurs 1 à 62), la table de démarrage de BTOS
; (secteur 1, signature « BTOSBOOT ») et le deuxième étage (secteurs 2 et suivants, chargé en 0x8000).
; L'installateur ajoute la signature du disque et la table des partitions (octets 440 à 511).
bits 16
org 0x7C00

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    cld
    mov [drive], dl
    mov ah, 0x41                    ; lecture par numéro de secteur (LBA) disponible ?
    mov bx, 0x55AA
    int 0x13
    jc .no_ext
    cmp bx, 0xAA55
    jne .no_ext
    mov si, dap
    mov ah, 0x42
    mov dl, [drive]
    int 0x13
    jc .disk
    cmp dword [0x7E00], 'BTOS'
    jne .disk
    mov dl, [drive]
    jmp 0:0x8000
.no_ext:
    mov si, msg_ext
    jmp fail
.disk:
    mov si, msg_disk
fail:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0E
    mov bx, 7
    int 0x10
    jmp fail
.halt:
    hlt
    jmp .halt

dap:    db 0x10, 0
        dw 62                       ; secteurs
        dw 0x7E00, 0                ; destination
        dq 1                        ; premier secteur
drive:  db 0
msg_ext:  db "BTOS : BIOS trop ancien (pas de LBA)", 0
msg_disk: db "BTOS : erreur de lecture du disque", 0

times 440 - ($ - $$) db 0
