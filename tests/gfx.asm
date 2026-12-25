; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks HP's graphics calls. nasm -f bin tests/gfx.asm -o tests/dos/GFX.COM
        org 100h
        mov ax, 0006h
        int 5Fh
        mov ax, 0800h           ; a line from 10,10 to 20,10, then on to 20,20
        mov cx, 10
        mov dx, 10
        int 5Fh
        mov ah, 6
        mov cx, 20
        int 5Fh
        mov ah, 6
        mov dx, 20
        int 5Fh
        mov cx, 15
        mov dx, 10
        call on
        mov cx, 20
        mov dx, 15
        call on
        mov cx, 15
        mov dx, 11
        call off
        mov ax, 0A03h           ; XOR a filled box over part of it
        int 5Fh
        mov ah, 8
        mov cx, 14
        mov dx, 9
        int 5Fh
        mov ax, 0501h
        mov cx, 17
        mov dx, 12
        int 5Fh
        mov cx, 15
        mov dx, 10
        call off
        mov dx, 11
        call on
        push ds                 ; copy a piece and put it back somewhere else, inverted
        pop es
        mov di, buf
        mov ah, 0Dh
        mov cx, 14
        mov dx, 9
        mov si, 17
        mov bp, 12
        int 5Fh
        mov ax, 0E04h
        mov cx, 101
        mov dx, 51
        int 5Fh
        mov cx, 102
        mov dx, 52
        call on
        mov dx, 53
        call off
        mov ax, 3
        int 10h
        mov dx, good
        cmp byte [bad], 0
        je .say
        mov dx, wrong
.say:   mov ah, 9
        int 21h
        ret
on:     mov ah, 0Ch
        int 5Fh
        xor al, 1
        or [bad], al
        ret
off:    mov ah, 0Ch
        int 5Fh
        or [bad], al
        ret
good:   db "INT 5F: OK$"
wrong:  db "INT 5F: wrong$"
bad:    db 0
buf:
