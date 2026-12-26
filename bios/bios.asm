; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Kilobyte Pocket's own BIOS for the HP 200LX: written from the documented PC BIOS
; interface, with nothing from HP's ROM. Each service is an OUT to a port that only
; answers this ROM; the work is done in core/lx200_bios.cpp.
; A service that must wait skips the IRET after its OUT and lands on the HLT.
; tools/makebios.sh turns this into core/bios_image.inc.
        cpu 186
        org 0
T       equ 0E0h                ; first service port

%macro  service 2
%1:     out T+%2, al
        iret
%endmacro

start:  cli
        xor ax, ax
        mov ss, ax
        mov sp, 7C00h
        out T+0, al             ; vectors, data area, chips, screen
        sti
        int 19h

        service int10, 1
        service int11, 2
        service int12, 3
        service int13, 4
        service int14, 5
        service int17, 7
        service int1a, 8
        service int5f, 14

; DOS programs' way to a network card, as the packet driver specification has it.
pkt:    jmp short .go
        nop
        db "PKT DRVR", 0
.go:    out T+15, al
        iret

; IRQ 3: packets have come. The program that they're for is asked where each can go, and told when it's there.
pktirq: pusha
        push ds
        push es
        cld
.next:  mov ax, 5A01h
        out T+15, al            ; the receiver is DX:BP, or DX is 0 if that's all
        or dx, dx
        jz .done
        push bx
        push cx
        push dx
        push bp
        xor ax, ax
        call .to                ; and it says ES:DI
        pop bp
        pop dx
        pop cx
        pop bx
        mov ax, 5A02h
        out T+15, al            ; copies it there, and DS:SI is the same; or DX is 0 if it wasn't wanted
        or dx, dx
        jz .next
        mov ax, 1
        call .to
        jmp .next
.to:    push cs
        push .back
        push dx
        push bp
        retf
.back:  ret
.done:  mov al, 20h
        out 20h, al
        pop es
        pop ds
        popa
        iret

int15:  out T+9, al
        iret
        hlt
        jmp int15

int16:  out T+6, al
        iret
        hlt
        jmp int16

int8:   push ax
        push dx
        push ds
        out T+10, al
        int 1Ch
        mov al, 20h
        out 20h, al
        pop ds
        pop dx
        pop ax
        iret

int9:   out T+11, al            ; ordinary key: IRET. Break: skips it. Print Screen: skips three
        iret
        int 1Bh
        iret
        int 5
        iret

irqn:   push ax
        mov al, 20h
        out 20h, al
        pop ax
none:   iret

int19:  out T+12, al            ; reads the boot sector to 0:7C00 and goes there
int18:  out T+13, al            ; or says there is nothing to start
.stop:  sti
        hlt
        jmp .stop

        align 16
table:  dw int10, int11, int12, int13, int14, int15, int16, int17, int18, int19, int1a, int8, int9, irqn, none, int5f, pkt, pktirq

        times 0EFC7h-($-$$) db 0
diskparm: db 0DFh, 02h, 25h, 02h, 18, 1Bh, 0FFh, 54h, 0F6h, 0Fh, 08h

        times 0F0A4h-($-$$) db 0
video:  db 38h,28h,2Dh,0Ah,1Fh,06h,19h,1Ch,02h,07h,06h,07h,0,0,0,0      ; the 6845's settings
        db 71h,50h,5Ah,0Ah,1Fh,06h,19h,1Ch,02h,07h,06h,07h,0,0,0,0
        db 38h,28h,2Dh,0Ah,7Fh,06h,64h,70h,02h,01h,06h,07h,0,0,0,0

        times 0FA6Eh-($-$$) db 0
font:   times 1024 db 0         ; characters 0-127, put here by the emulator

        times 0FFF0h-($-$$) db 0
        jmp 0F000h:start
        db "12/26/26"
        db 0, 0FEh, 0           ; an XT, as far as programs asking are concerned
