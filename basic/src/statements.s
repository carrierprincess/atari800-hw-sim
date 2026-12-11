;---------------------------------------------------------------------------------------------
; Statements.
;---------------------------------------------------------------------------------------------

; LET, with or without the word: the assignment is an operator, so this is one expression.
x_let   jmp eval

; PRINT: values, commas (to the next column that is a multiple of the tab width) and
; semicolons (nothing); a newline at the end unless the list ended with a separator.
x_print lda #0
        sta psep
xp_item ldy exidx
        lda (stmcur),y
        cmp #TOK_EOS
        beq xp_end
        cmp #TOK_EOL
        beq xp_end
        cmp #TOK_COMMA
        beq xp_tab
        cmp #TOK_SEMI
        beq xp_semi
        cmp #TOK_HASH
        bne xp_value
        lda #17                 ;PRINT to a channel is not written yet
        jmp error
xp_value
        jsr eval
        lda #0
        sta psep
        sec
        lda argsp
        sbc #8
        tay
        lda (lomem),y
        bmi xp_str
        jsr pop_fr0
        jsr fasc
        ldy #0
xp_num  lda (inbuff),y
        pha
        and #$7F
        sty tmp2
        jsr print_char
        ldy tmp2
        iny
        pla
        bpl xp_num
        jmp xp_item
xp_str  iny
        iny
        lda (lomem),y
        sta ptr2
        iny
        lda (lomem),y
        sta ptr2+1
        iny
        lda (lomem),y
        sta count
        ldy #0
xp_chr  cpy count
        beq xp_item
        sty tmp2
        lda (ptr2),y
        jsr print_char
        ldy tmp2
        iny
        bne xp_chr
xp_tab  lda #' '
        jsr print_char
        lda pcol                ;on to the next multiple of the tab width
        sec
xp_mod  sbc ptabw
        bcs xp_mod
        adc ptabw
        bne xp_tab
xp_semi inc exidx
        lda #1
        sta psep
        jmp xp_item
xp_end  lda psep
        bne xp_done
        lda #EOL
        jmp print_char
xp_done rts

; A character of PRINT output, keeping count of the column.
print_char
        inc pcol
        cmp #EOL
        bne pc_out
        ldx #0
        stx pcol
pc_out  jmp put_char

; GOTO line
x_goto  jsr eval_int
goto_line
        sta linenum
        stx linenum+1
        jsr find_line
        bcs xg_none
        jmp exec_line
xg_none lda #12                 ;line not found
        jmp error

; stmcur = the line numbered linenum; carry set if there is no such line (stmcur is then
; unchanged)
find_line
        lda stmtab
        sta ptr1
        lda stmtab+1
        sta ptr1+1
fl_loop ldy #1
        lda (ptr1),y
        cmp linenum+1
        bcc fl_next
        bne fl_no
        dey
        lda (ptr1),y
        cmp linenum
        bcc fl_next
        bne fl_no
        lda ptr1
        sta stmcur
        lda ptr1+1
        sta stmcur+1
        clc
        rts
fl_next ldy #2
        clc
        lda (ptr1),y
        adc ptr1
        sta ptr1
        bcc fl_loop
        inc ptr1+1
        bne fl_loop
fl_no   sec
        rts

; IF exp THEN line / IF exp THEN statements
x_if    jsr eval_num
        lda fr0
        beq xi_false
        inc exidx               ;past THEN
        ldy exidx
        lda (stmcur),y
        cmp #TOK_CNUM
        beq x_goto              ;THEN line number
        cpy linelen             ;(a THEN with nothing after it)
        bcs xi_false
        rts                     ;the statements after THEN run next
xi_false
        jmp exec_next_line

; POKE address, value
x_poke  jsr eval_int
        pha
        txa
        pha
        inc exidx               ;the comma
        jsr eval_int
        cpx #0
        bne xk_bad
        tax
        pla
        sta ptr1+1
        pla
        sta ptr1
        txa
        ldy #0
        sta (ptr1),y
        rts
xk_bad  lda #3
        jmp error

; CLR: every variable back to zero, strings and arrays undimensioned
x_clr   lda vvtp
        sta ptr1
        lda vvtp+1
        sta ptr1+1
xc_var  lda ptr1
        cmp stmtab
        lda ptr1+1
        sbc stmtab+1
        bcs xc_done
        ldy #0
        lda (ptr1),y
        and #$FE                ;no longer dimensioned
        sta (ptr1),y
        ldy #7
        lda #0
xc_zero sta (ptr1),y
        dey
        cpy #1
        bne xc_zero
        clc
        lda ptr1
        adc #8
        sta ptr1
        bcc xc_var
        inc ptr1+1
        bne xc_var
xc_done lda starp
        sta runstk
        sta memtop
        sta appmhi
        lda starp+1
        sta runstk+1
        sta memtop+1
        sta appmhi+1
        rts

; RUN
x_run   jsr x_clr
        lda stmtab
        sta stmcur
        lda stmtab+1
        sta stmcur+1
        ldy #1                  ;an empty program just ends
        lda (stmcur),y
        bmi x_end
        jmp exec_line

; END
x_end   jsr close_channels
        jmp ready

; STOP, and the BREAK key
x_break lda #$80
        sta brkkey
x_stop  ldy #1
        lda (stmcur),y
        bmi xs_ready            ;nothing to say in direct mode
        sta stopln+1
        dey
        lda (stmcur),y
        sta stopln
        lda #<msg_stopped
        ldy #>msg_stopped
        jsr print_msg
        lda stopln+1
        ldx stopln
        jsr print_u16
xs_ready
        jmp ready

msg_stopped
        dta $9B,c'STOPPED AT LINE ',0
