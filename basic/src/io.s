;---------------------------------------------------------------------------------------------
; Close channels 1-7. Channel 0 is the editor and stays open.
;---------------------------------------------------------------------------------------------
close_channels
        ldx #$10
cc_loop lda #CIO_CLOSE
        sta iccom,x
        txa
        pha
        jsr ciov
        pla
        clc
        adc #$10
        tax
        bpl cc_loop             ;$10..$70
        rts

;---------------------------------------------------------------------------------------------
; Print the zero-terminated text at A (low) / Y (high) on the editor.
;---------------------------------------------------------------------------------------------
print_msg
        sta ptr1
        sty ptr1+1
        ldy #0
pm_loop lda (ptr1),y
        beq pm_done
        sty tmp1
        jsr put_char
        ldy tmp1
        iny
        bne pm_loop
pm_done rts

; One character to the editor. Returns with the CIO status in Y.
put_char
        ldx #0
        stx icbll
        stx icblh
        ldy #CIO_PUTCHR
        sty iccom
        jmp ciov

;---------------------------------------------------------------------------------------------
; Read one line from the editor into lbuff. Carry set if it failed (BREAK, end of file).
;---------------------------------------------------------------------------------------------
read_line
        ldx #0
        lda #CIO_GETREC
        sta iccom
        lda #<lbuff
        sta icbal
        lda #>lbuff
        sta icbah
        lda #$7F                ;the editor's logical line is at most 120 characters
        sta icbll
        stx icblh
        jsr ciov
        cpy #$80
        rts

;---------------------------------------------------------------------------------------------
; Print the unsigned number A (high) / X (low) in decimal.
;---------------------------------------------------------------------------------------------
print_u16
        sta ptr3+1
        stx ptr3
        lda #0
        sta count               ;nonzero once a digit has been printed
        ldx #8
pu_digit
        ldy #'0'-1
pu_sub  iny
        sec
        lda ptr3
        sbc pu_pow,x
        pha
        lda ptr3+1
        sbc pu_pow+1,x
        bcc pu_out
        sta ptr3+1
        pla
        sta ptr3
        jmp pu_sub
pu_out  pla
        cpy #'0'
        bne pu_show
        lda count
        bne pu_show
        cpx #0
        bne pu_next             ;leading zero, but always print the units digit
pu_show sty count
        tya
        stx tmp2
        jsr put_char
        ldx tmp2
pu_next dex
        dex
        bpl pu_digit
        rts
pu_pow  dta a(1),a(10),a(100),a(1000),a(10000)
