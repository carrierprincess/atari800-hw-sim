;---------------------------------------------------------------------------------------------
; NEW: empty program, no variables. The layout from MEMLO up is
;   lomem   256 byte tokenizing buffer
;   vntp    variable names (just the terminating zero)
; vvtp = stmtab   variable values (none), then the program: only the direct mode line  00 80 03
;   starp = runstk = memtop
;---------------------------------------------------------------------------------------------
new_program
        lda memlo
        sta lomem
        sta vntp
        sta vntd
        lda memlo+1
        sta lomem+1
        clc
        adc #1                  ;the buffer is exactly one page
        sta vntp+1
        sta vntd+1
        ldy #0
        tya
        sta (vntp),y            ;end of the name table
        ; vvtp = stmtab = vntp + 1: one byte of names, no values
        clc
        lda vntd
        adc #1
        sta vvtp
        sta stmtab
        lda vntd+1
        adc #0
        sta vvtp+1
        sta stmtab+1
        ; the direct mode line
        ldy #0
        lda #<DIRECT_LINE
        sta (stmtab),y
        iny
        lda #>DIRECT_LINE
        sta (stmtab),y
        iny
        lda #3
        sta (stmtab),y
        lda stmtab
        sta stmcur
        lda stmtab+1
        sta stmcur+1
        ; starp = runstk = memtop = stmtab + 3
        clc
        lda stmtab
        adc #3
        sta starp
        sta runstk
        sta memtop
        sta appmhi
        lda stmtab+1
        adc #0
        sta starp+1
        sta runstk+1
        sta memtop+1
        sta appmhi+1
        lda #0
        sta loadflg
        rts


;---------------------------------------------------------------------------------------------
; Open a gap of A bytes at the address held in the page zero pointer X. Everything from there
; to memtop moves up and the pointers after X ($82..$90 in order) move with it; X itself stays,
; pointing at the gap.
;---------------------------------------------------------------------------------------------
expand  sta tmp1
        stx tmp2
        clc
        lda memtop
        adc tmp1
        tay
        lda memtop+1
        adc #0
        cmp memtop_os+1
        bcc ex_room
        bne ex_full
        cpy memtop_os
        bcc ex_room
        beq ex_room
ex_full jmp error_memory
ex_room sec                     ;length to move = memtop - gap address
        lda memtop
        sbc 0,x
        sta ptr3
        lda memtop+1
        sbc 1,x
        sta ptr3+1
        clc                     ;ptr1 = source, ptr2 = destination, both at their top page
        lda 0,x
        sta ptr1
        adc tmp1
        sta ptr2
        lda 1,x
        adc #0
        adc ptr3+1
        sta ptr2+1
        clc
        lda 1,x
        adc ptr3+1
        sta ptr1+1
        ldy ptr3                ;the part page first, from the top down
        beq ex_pages
ex_part dey
        lda (ptr1),y
        sta (ptr2),y
        cpy #0
        bne ex_part
ex_pages
        ldx ptr3+1
        beq ex_adj
ex_page dec ptr1+1
        dec ptr2+1
        ldy #0
ex_byte dey
        lda (ptr1),y
        sta (ptr2),y
        cpy #0
        bne ex_byte
        dex
        bne ex_page
ex_adj  ldx tmp2
ex_ptr  inx
        inx
        cpx #memtop+2
        bcs ex_done
        clc
        lda 0,x
        adc tmp1
        sta 0,x
        bcc ex_ptr
        inc 1,x
        bne ex_ptr
ex_done lda memtop
        sta appmhi
        lda memtop+1
        sta appmhi+1
        ldx tmp2
        rts

;---------------------------------------------------------------------------------------------
; Remove A bytes at the address held in the page zero pointer X; the reverse of expand.
;---------------------------------------------------------------------------------------------
contract
        sta tmp1
        stx tmp2
        clc                     ;ptr1 = source = gap address + A, ptr2 = destination
        lda 0,x
        sta ptr2
        adc tmp1
        sta ptr1
        lda 1,x
        sta ptr2+1
        adc #0
        sta ptr1+1
        sec                     ;length = memtop - source
        lda memtop
        sbc ptr1
        sta ptr3
        lda memtop+1
        sbc ptr1+1
        sta ptr3+1
        ldy #0
        ldx ptr3+1
        beq co_part
co_page lda (ptr1),y
        sta (ptr2),y
        iny
        bne co_page
        inc ptr1+1
        inc ptr2+1
        dex
        bne co_page
co_part cpy ptr3
        beq co_adj
        lda (ptr1),y
        sta (ptr2),y
        iny
        bne co_part
co_adj  ldx tmp2
co_ptr  inx
        inx
        cpx #memtop+2
        bcs ex_done
        sec
        lda 0,x
        sbc tmp1
        sta 0,x
        bcs co_ptr
        dec 1,x
        jmp co_ptr
