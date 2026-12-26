; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; For the tests: pings the other end through INT 60h until it answers. nasm -f bin -o tests/dos/PING.COM tests/net.asm
        cpu 186
        org 100h
        mov ax, 0201h           ; packets of internet type
        mov bx, 0FFFFh
        xor dl, dl
        mov si, type
        mov cx, 2
        mov di, receive
        int 60h
        jc bad
        mov [handle], ax
        mov cx, 400             ; about twenty seconds
.again: push cx
        test cx, 15
        jnz .wait
        mov ah, 4
        mov si, frame
        mov cx, 60
        int 60h
        jc bad
.wait:  hlt
        pop cx
        cmp byte [got], 1
        je good
        loop .again
bad:    mov dx, no
        jmp say
good:   mov dx, yes
say:    mov ah, 9
        int 21h
        mov ah, 3
        mov bx, [handle]
        int 60h
        ret
receive:
        cmp ax, 0
        jne .here
        push cs
        pop es
        mov di, buffer
        cmp cx, 1514
        jbe .r
        xor di, di
        mov es, di
.r:     retf
.here:  cmp byte [si + 23], 1   ; ICMP
        jne .r
        cmp byte [si + 34], 0   ; an answer
        jne .r
        cmp word [si + 42], "pi"
        jne .r
        mov byte [cs:got], 1
        retf
type    db 8, 0
handle  dw 0
got     db 0
yes     db "PING: OK", 13, 10, "$"
no      db "PING: no answer", 13, 10, "$"
frame   db 2,80,111,99,107,2,2,80,111,99,107,1,8,0,69,0,0,44,0,0,0,0,64,1,98,193,10,0,2,15,10,0,2,2,8,0,96,165,0,1,0,1,112,105,110,103,32,102,114,111,109,32,68,79,83,33,33,33,0,0
buffer:
