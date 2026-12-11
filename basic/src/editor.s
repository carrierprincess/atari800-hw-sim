;---------------------------------------------------------------------------------------------
; A line has arrived in lbuff: tokenize it and put it in the program. A numbered line replaces
; or deletes the line with that number. A line without a number becomes line 32768, which is
; always the last line of the program.
;---------------------------------------------------------------------------------------------
enter_line
        jsr tokenize
        bcs el_done             ;nothing to store
        ; find the first line whose number is not below ours
        lda stmtab
        sta stmcur
        lda stmtab+1
        sta stmcur+1
el_find ldy #1
        lda (stmcur),y
        cmp linenum+1
        bcc el_next
        bne el_here
        dey
        lda (stmcur),y
        cmp linenum
        bcs el_here
el_next ldy #2
        clc
        lda (stmcur),y
        adc stmcur
        sta stmcur
        bcc el_find
        inc stmcur+1
        bne el_find
el_here ; the old line's length, if it is the same line
        lda #0
        sta count
        ldy #0
        lda (stmcur),y
        cmp linenum
        bne el_size
        iny
        lda (stmcur),y
        cmp linenum+1
        bne el_size
        iny
        lda (stmcur),y
        sta count
el_size ldx #stmcur
        sec
        lda cox
        sbc count
        beq el_copy
        bcc el_less
        jsr expand
        jmp el_copy
el_less eor #$FF
        adc #1
        jsr contract
el_copy ldy cox
        beq el_stored
el_byte dey
        lda (lomem),y
        sta (stmcur),y
        cpy #0
        bne el_byte
el_stored
        clc
el_done rts

;---------------------------------------------------------------------------------------------
; Errors found while a line is being entered.
;---------------------------------------------------------------------------------------------
error_memory
        lda #2
        dta $2C                 ;BIT abs: skip the next instruction
error_too_many_vars
        lda #4
        dta $2C
error_line_too_long
        lda #14
; A run-time error, number in A: say where, and go back to direct mode.
error   sta errsav
        lda #EOL
        jsr put_char
        lda #<msg_error
        ldy #>msg_error
        jsr print_msg
        lda #0
        ldx errsav
        jsr print_u16
        ldy #1
        lda (stmcur),y
        bmi er_done             ;a direct line has no line number to report
        sta stopln+1
        dey
        lda (stmcur),y
        sta stopln
        lda #<msg_at_line
        ldy #>msg_at_line
        jsr print_msg
        lda stopln+1
        ldx stopln
        jsr print_u16
er_done lda #EOL
        jsr put_char
        jmp ready

msg_at_line
        dta c' AT LINE ',0

msg_error
        dta c'ERROR-  ',0
