; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; TERM: a small terminal for COM1, for modems and bulletin boards. TERM [BAUD], 115200 if it isn't said. Alt+X leaves.
; It knows enough of ANSI's codes for colours and moving about. nasm -f bin -o TERM.COM term.asm
        cpu 8086
        org 100h
BASE    equ 3F8h
RING    equ 16384

        jmp start
hello   db "TERM: Alt+X leaves, Alt+H hangs up, Alt+D dials. Type AT and Enter to see if the modem's there.", 13, 10, 10, "$"
bye     db 13, 10, "$"
dialmsg db "ATDT$"
hang    db "ATH", 13, "$"
head    dw 0                    ; where the next byte goes, and
tail    dw 0                    ; where the next is taken from
old     dd 0
mask    db 0
attr    db 7
state   db 0                    ; 1: after Esc, 2: in a code's numbers
args    times 8 dw 0
nargs   dw 0
saved   dw 0

start:  mov si, 81h             ; the speed
        xor bx, bx
        xor cx, cx
.digit: lodsb
        cmp al, 13
        je .got
        sub al, '0'
        cmp al, 9
        ja .digit
        xor ah, ah
        mov di, ax
        mov ax, 10              ; bx:cx * 10 + digit
        mul cx
        xchg ax, cx
        push dx
        mov ax, 10
        mul bx
        pop dx
        add ax, dx
        mov bx, ax
        add cx, di
        adc bx, 0
        jmp .digit
.got:   mov ax, 1               ; the divisor: 115200 / speed
        mov dx, bx
        or dx, cx
        jz .set
        push cx
        mov dx, 1               ; 115200 is 1C200h
        mov ax, 0C200h
        pop cx
        or bx, bx
        jnz .fast
        cmp cx, 2               ; or the answer wouldn't fit
        jb .fast
        div cx
        jmp .set
.fast:  mov ax, 1
.set:   or ax, ax
        jnz .ok
        inc ax
.ok:    mov bx, ax
        mov dx, BASE + 3
        mov al, 80h
        out dx, al
        mov dx, BASE
        mov al, bl
        out dx, al
        inc dx
        mov al, bh
        out dx, al
        mov dx, BASE + 3
        mov al, 3               ; eight bits, no parity
        out dx, al
        mov dx, BASE + 2
        mov al, 7               ; its queue, if it has one
        out dx, al

        mov ax, 350Ch
        int 21h
        mov [old], bx
        mov [old + 2], es
        push ds
        pop es
        mov dx, arrived
        mov ax, 250Ch
        int 21h
        cli
        in al, 21h
        mov [mask], al
        and al, 0EFh
        out 21h, al
        mov dx, BASE + 1
        mov al, 1
        out dx, al
        mov dx, BASE + 4
        mov al, 0Bh             ; ready, and let its interrupts through
        out dx, al
        mov dx, BASE
        in al, dx
        sti
        mov dx, hello
        mov ah, 9
        int 21h

main:   mov bx, [tail]
        cmp bx, [head]
        je .key
        mov al, [ring + bx]
        inc bx
        and bx, RING - 1
        mov [tail], bx
        call show
        jmp main
.key:   mov ah, 1
        int 16h
        jnz .got
        hlt                     ; nothing to do until something happens
        jmp main
.got:   xor ah, ah
        int 16h
        or al, al
        jz .special
        cmp al, 0E0h
        je .special
        call send
        jmp main
.special:
        cmp ah, 2Dh             ; Alt+X
        je leave_
        cmp ah, 23h             ; Alt+H
        je .hang
        mov si, dialmsg
        cmp ah, 20h             ; Alt+D
        je .say
        mov si, .keys           ; the arrows and so on
.look:  lodsw
        or al, al
        jz main
        cmp al, ah
        jne .look2
        push ax
        mov al, 27
        call send
        mov al, '['
        call send
        pop ax
        mov al, [si - 1]
        call send
        jmp main
.look2: jmp .look
.keys   db 48h, 'A', 50h, 'B', 4Dh, 'C', 4Bh, 'D', 47h, 'H', 4Fh, 'K', 0, 0
.hang:  mov cx, 20              ; a pause, three pluses, and another
        call pause
        mov al, '+'
        call send
        call send
        call send
        mov cx, 24
        call pause
        mov si, hang
.say:   lodsb
        cmp al, '$'
        jne .more
        jmp main
.more:  call send
        jmp .say

leave_: cli
        mov dx, BASE + 1
        xor al, al
        out dx, al
        mov dx, BASE + 4
        out dx, al
        in al, 21h
        or al, 10h
        out 21h, al
        lds dx, [old]
        mov ax, 250Ch
        int 21h
        push cs
        pop ds
        sti
        mov dx, bye
        mov ah, 9
        int 21h
        mov ax, 4C00h
        int 21h

pause:  push ax                 ; CX eighteenths of a second
        push es
        xor ax, ax
        mov es, ax
.tick:  mov ax, [es:46Ch]
.wait:  hlt
        cmp ax, [es:46Ch]
        je .wait
        loop .tick
        pop es
        pop ax
        ret

send:   push ax
        push dx
        mov ah, al
        mov dx, BASE + 5
.full:  in al, dx
        test al, 20h
        jz .full
        mov dx, BASE
        mov al, ah
        out dx, al
        pop dx
        pop ax
        ret

arrived:                        ; IRQ 4
        push ax
        push bx
        push dx
        push ds
        push cs
        pop ds
.again: mov dx, BASE + 5
        in al, dx
        test al, 1
        jz .done
        mov dx, BASE
        in al, dx
        mov bx, [head]
        mov [ring + bx], al
        inc bx
        and bx, RING - 1
        cmp bx, [tail]          ; full: that one's lost
        je .again
        mov [head], bx
        jmp .again
.done:  mov dx, BASE + 2
        in al, dx
        mov al, 20h
        out 20h, al
        pop ds
        pop dx
        pop bx
        pop ax
        iret

; ---- the screen
show:   cmp byte [state], 0
        jne code
        cmp al, 27
        je .esc
        cmp al, 12
        je clear
        cmp al, ' '
        jb .plain
        push ax                 ; the colour, and then the letter over it
        mov ah, 9
        mov bh, 0
        mov bl, [attr]
        mov cx, 1
        int 10h
        pop ax
.plain: cmp al, 9
        je .tab
        or al, al
        jz .ret
        mov ah, 0Eh
        mov bx, 7
        int 10h
.ret:   ret
.tab:   call where
        mov cl, dl
        and cl, 7
        neg cl
        add cl, 8
        add dl, cl
        jmp there
.esc:   mov byte [state], 1
        ret

where:  mov ah, 3               ; the cursor, to DH and DL
        mov bh, 0
        int 10h
        ret
there:  cmp dh, 24
        jbe .r
        mov dh, 24
.r:     cmp dl, 79
        jbe .c
        mov dl, 79
.c:     mov ah, 2
        mov bh, 0
        int 10h
        ret
clear:  mov ax, 600h
        mov bh, [attr]
        xor cx, cx
        mov dx, 184Fh
        int 10h
        xor dx, dx
        jmp there

code:   cmp byte [state], 1
        jne .number
        cmp al, '['
        je .open
        mov byte [state], 0
        ret
.open:  mov byte [state], 2
        mov word [nargs], 0
        push ax
        push di
        mov di, args
        xor ax, ax
        mov cx, 8
        cld
        rep stosw
        pop di
        pop ax
        ret
.number:
        mov bx, [nargs]
        shl bx, 1
        cmp al, ';'
        jne .d
        cmp word [nargs], 7
        jae .r
        inc word [nargs]
.r:     ret
.d:     cmp al, '0'
        jb .r                   ; ? and spaces and the like
        cmp al, '9'
        ja .do
        sub al, '0'
        xor ah, ah
        mov cx, ax
        mov ax, [args + bx]
        mov dx, 10
        mul dx
        add ax, cx
        mov [args + bx], ax
        ret
.do:    cmp al, '?'
        jbe .r
        mov byte [state], 0
        cmp al, 'm'
        je colour
        cmp al, 'n'
        je report
        push ax
        call where
        pop ax
        mov cx, [args]
        cmp al, 'H'
        je .goto
        cmp al, 'f'
        je .goto
        cmp al, 'J'
        je .clearj
        cmp al, 'K'
        je .clearline
        cmp al, 's'
        je .save
        cmp al, 'u'
        je .back
        or cx, cx
        jnz .n
        inc cx
.n:     cmp al, 'A'
        je .up
        cmp al, 'B'
        je .down
        cmp al, 'C'
        je .right
        cmp al, 'D'
        je .left
        ret
.up:    sub dh, cl
        jnc .to
        xor dh, dh
.to:    jmp there
.down:  add dh, cl
        jmp there
.right: add dl, cl
        jmp there
.left:  sub dl, cl
        jnc .to
        xor dl, dl
        jmp there
.goto:  mov dh, cl
        mov dl, [args + 2]
        or dh, dh
        jz .g1
        dec dh
.g1:    or dl, dl
        jz .g2
        dec dl
.g2:    jmp there
.save:  mov [saved], dx
        ret
.back:  mov dx, [saved]
        jmp there
.clearj:
        cmp cl, 2
        jne .below
        jmp clear
.below: push dx                 ; from here to the end
        call .clearline
        pop dx
        cmp dh, 24
        jae .r2
        mov ch, dh
        inc ch
        xor cl, cl
        mov dx, 184Fh
        mov ax, 600h
        mov bh, [attr]
        int 10h
.r2:    ret
.clearline:
        mov cx, 80
        sub cl, dl
        mov ax, 920h
        mov bh, 0
        mov bl, [attr]
        int 10h
        ret

colour: mov si, args
        mov cx, [nargs]
        inc cx
.next:  lodsw
        mov ah, [attr]
        or al, al
        jnz .a
        mov ah, 7
        jmp .set
.a:     cmp al, 1
        jne .b
        or ah, 8
        jmp .set
.b:     cmp al, 7
        jne .c
        mov ah, 70h
        jmp .set
.c:     cmp al, 30
        jb .skip
        cmp al, 37
        ja .back
        sub al, 30
        call cga
        and ah, 0F8h
        or ah, al
        jmp .set
.back:  cmp al, 40
        jb .skip
        cmp al, 47
        ja .skip
        sub al, 40
        call cga
        push cx
        mov cl, 4
        shl al, cl
        pop cx
        and ah, 8Fh
        or ah, al
.set:   mov [attr], ah
.skip:  loop .next
        ret
cga:    push bx                 ; ANSI has red and blue the other way round
        mov bx, .table
        xlat
        pop bx
        ret
.table  db 0, 4, 2, 6, 1, 5, 3, 7

report: cmp word [args], 6      ; "where's the cursor?", which is how they tell that we know these
        jne .r
        call where
        mov al, 27
        call send
        mov al, '['
        call send
        mov al, dh
        call .num
        mov al, ';'
        call send
        mov al, dl
        call .num
        mov al, 'R'
        call send
.r:     ret
.num:   inc al
        aam
        add ax, 3030h
        push ax
        mov al, ah
        call send
        pop ax
        jmp send

ring:                           ; and 16 KB after it
